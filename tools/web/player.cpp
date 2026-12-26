// Runs the plug-in's analysis and display code on the product page, on a
// looping phrase instead of a host's audio. worker.js calls the exported
// functions; the menus and sliders are HTML (site/site.js).

#include <emscripten.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "sinesoda/dsp/AnalysisSettings.h"
#include "sinesoda/dsp/SpectralFrame.h"
#include "sinesoda/dsp/StreamingAnalyzer.h"
#include "src/plugin/SpectrogramControl.h"
#include "tools/SitePhrases.h"

namespace {

using sinesoda::dsp::AnalysisSettings;
using sinesoda::dsp::SpectralFrame;
using sinesoda::dsp::StreamingAnalyzer;
using sinesoda::site::kSampleRate;
using sinesoda::site::SignalKind;

// The order of ESineSodaParams in src/plugin/SineSoda.h.
enum Parameter {
  kTransform = 0,
  kFftSize,
  kWindow,
  kHopRatio,
  kBandCount,
  kBinsPerOctave,
  kMinFrequency,
  kMaxFrequency,
  kQScale,
  kGamma,
  kDbFloor,
  kDbCeiling,
  kPalette,
  kDisplayScale,
  kPaused,
  kTuning,
  kNumParams,
};

constexpr std::size_t kLoopSamples = 245760;  // 5.12 seconds
constexpr std::size_t kNever = std::numeric_limits<std::size_t>::max();
constexpr double kTargetLoad = 0.5;             // of the worker's time, for live frames
constexpr double kProbeMilliseconds = 20;       // lets the browser optimize the code first
constexpr double kFirstPassMilliseconds = 200;  // until a changed setting shows
constexpr double kSliceMilliseconds = 8;        // of each display frame, for refining
constexpr std::size_t kRefinement = 6;          // how much finer each later pass is

// The middle one of three passes, so that notes ring on across the seam.
std::vector<float> makeLoop(SignalKind kind) {
  constexpr double seconds = static_cast<double>(kLoopSamples) / kSampleRate;
  std::vector<sinesoda::site::NoteEvent> events;
  for (int cycle = 0; cycle < 3; ++cycle) {
    for (auto event : sinesoda::site::makeNoteEvents(kind, seconds)) {
      event.start += cycle * seconds;
      events.push_back(event);
    }
  }
  const auto signal = sinesoda::site::synthesizeEvents(3 * kLoopSamples, events);
  return {signal.begin() + kLoopSamples, signal.begin() + 2 * kLoopSamples};
}

// The analyzer for one choice of settings, on its way to the present.
struct Pass {
  std::unique_ptr<StreamingAnalyzer> analyzer;
  std::size_t interval = 0;  // samples per column
  std::size_t stride = 1;    // columns per analysed frame
  std::uint64_t firstColumn = 0;
  std::vector<SpectralFrame> frames;
};

class Player {
 public:
  void setParameter(int index, double value) { values_[static_cast<std::size_t>(index)] = value; }

  void setPhrase(int kind) {
    loop_ = makeLoop(static_cast<SignalKind>(kind));
    shown_.reset();
  }

  void resize(float width, float height) {
    control_.SetRECT({0.0F, 0.0F, width, height});
    const auto columns = static_cast<std::size_t>(
        std::clamp(width, 1.0F, static_cast<float>(sinesoda::ui::kMaximumRasterWidth)));
    if (columns > columns_) {
      shown_.reset();
    }
    columns_ = columns;
  }

  void pointer(float x, float y, bool inside) {
    if (inside) {
      control_.OnMouseOver(x, y, {});
    } else {
      control_.OnMouseOut();
    }
  }

  void wheel(float x, float y, float delta, bool fine) {
    control_.OnMouseWheel(x, y, {fine}, delta);
  }

  // Returns whether the picture has to be drawn again.
  bool tick(double seconds) {
    const bool paused = values_[kPaused] != 0.0;
    const AnalysisSettings settings = currentSettings();
    const auto canonical = sinesoda::dsp::canonicalSettings(settings);
    if (canonical != shown_) {
      start(settings);
      shown_ = canonical;
    }
    if (!paused) {
      clock_ += seconds * kSampleRate;
    }
    const auto now = static_cast<std::uint64_t>(clock_);

    if (!paused && live_ != nullptr) {
      advance(*live_, now, std::numeric_limits<double>::infinity(),
              [this](const SpectralFrame& frame) { engine_.push(frame); });
    }
    if (refining_.analyzer != nullptr && run(refining_, now, kSliceMilliseconds)) {
      Pass finished = std::exchange(refining_, {});
      planRefinement(finished);
      show(std::move(finished));
    }

    control_.SetDisplaySettings(static_cast<SineSodaPalette>(values_[kPalette]),
                                static_cast<SineSodaDisplayScale>(values_[kDisplayScale]),
                                static_cast<float>(values_[kDbFloor]),
                                static_cast<float>(values_[kDbCeiling]), paused, settings.transform,
                                settings.sampleRate, settings.hopSize, settings.minFrequency,
                                settings.maxFrequency);
    control_.Tick();
    return control_.TakeDirty();
  }

  void draw() {
    iplug::igraphics::IGraphics graphics;
    control_.Draw(graphics);
  }

 private:
  // As SineSoda::currentAnalysisSettings() does it.
  [[nodiscard]] AnalysisSettings currentSettings() const {
    const auto choice = [this](Parameter parameter) {
      return static_cast<int>(values_[parameter]);
    };
    AnalysisSettings settings;
    settings.transform = static_cast<sinesoda::dsp::TransformKind>(choice(kTransform));
    settings.window = static_cast<sinesoda::dsp::WindowKind>(choice(kWindow));
    settings.sampleRate = kSampleRate;
    settings.fftSize = std::size_t{1024} << choice(kFftSize);
    settings.hopSize = settings.fftSize >> (choice(kHopRatio) + 1);
    settings.bandCount = static_cast<std::size_t>(values_[kBandCount]);
    settings.binsPerOctave = 12 * (choice(kBinsPerOctave) + 1);
    settings.maxFrequency = std::min(values_[kMaxFrequency], kSampleRate * 0.5);
    settings.minFrequency =
        std::min(values_[kMinFrequency], settings.maxFrequency * std::exp2(-1.0 / 3.0));
    settings.tuningCents = values_[kTuning];
    settings.qScale = values_[kQScale];
    settings.gamma = values_[kGamma];
    return settings;
  }

  // The plug-in clears its picture after a change and fills it at the speed of
  // the audio. Here the audio is known, so its past is analysed again at once. If
  // the transform is slow, the first pass skips columns and later passes fill them.
  void start(const AnalysisSettings& settings) {
    Pass first;
    first.analyzer = std::make_unique<StreamingAnalyzer>(settings);
    const double begin = emscripten_get_now();
    double previous = begin;
    double shortest = std::numeric_limits<double>::infinity();
    for (int probe = 0; probe < 3 || previous - begin < kProbeMilliseconds; ++probe) {
      first.analyzer->analyzeProbe();
      const double now = emscripten_get_now();
      shortest = std::min(shortest, now - previous);
      previous = now;
    }
    const double hopMilliseconds =
        1000.0 * static_cast<double>(settings.hopSize) / settings.sampleRate;
    const double hops = std::ceil(shortest / (kTargetLoad * hopMilliseconds));
    const double stride =
        std::ceil(shortest * static_cast<double>(columns_) / kFirstPassMilliseconds);
    first.interval = settings.hopSize * static_cast<std::size_t>(std::max(1.0, hops));
    first.stride = static_cast<std::size_t>(std::max(1.0, stride));

    planRefinement(first);
    rewind(first);
    run(first, static_cast<std::uint64_t>(clock_), std::numeric_limits<double>::infinity());
    show(std::move(first));
  }

  void planRefinement(const Pass& pass) {
    refining_ = {};
    if (pass.stride > 1) {
      refining_.analyzer = std::make_unique<StreamingAnalyzer>(pass.analyzer->settings());
      refining_.interval = pass.interval;
      refining_.stride = (pass.stride + kRefinement - 1) / kRefinement;
      rewind(refining_);
    }
  }

  // Moves a new analyzer to where the picture begins, with a full window of
  // audio behind it.
  void rewind(Pass& pass) const {
    const std::uint64_t step = pass.interval * pass.stride;
    const std::uint64_t span = pass.interval * columns_ + 2 * step;
    pass.firstColumn = (static_cast<std::uint64_t>(clock_) - span) / step * step;
    pass.analyzer->setFrameInterval(kNever);
    const std::uint64_t window =
        static_cast<std::uint64_t>(pass.analyzer->settings().maximumWindowSeconds * kSampleRate);
    pass.analyzer->skip(pass.firstColumn - window);
  }

  // Works for the given time and returns whether the pass has reached its last
  // frame before `now`. It stops there, so that no column goes missing after it.
  bool run(Pass& pass, std::uint64_t now, double milliseconds) {
    const std::uint64_t last = now - now % (pass.interval * pass.stride);
    const double end = emscripten_get_now() + milliseconds;
    if (pass.analyzer->samplesProcessed() < pass.firstColumn) {
      advance(*pass.analyzer, pass.firstColumn, end, [](const SpectralFrame&) {});
      if (pass.analyzer->samplesProcessed() < pass.firstColumn) {
        return false;
      }
      pass.analyzer->setFrameInterval(pass.interval * pass.stride);
    }
    advance(*pass.analyzer, last, end,
            [&pass](const SpectralFrame& frame) { pass.frames.push_back(frame); });
    return pass.analyzer->samplesProcessed() >= last;
  }

  // Replaces the picture. Columns a pass skipped are blended from their neighbours.
  void show(Pass pass) {
    history_.clear();
    engine_.discardFrames();
    for (std::size_t index = 1; index < pass.frames.size(); ++index) {
      const auto& before = pass.frames[index - 1];
      const auto& after = pass.frames[index];
      for (std::size_t column = 1; column <= pass.stride; ++column) {
        const float weight = static_cast<float>(column) / static_cast<float>(pass.stride);
        SpectralFrame frame = after;
        frame.hopSamples = pass.interval;
        frame.endSample = before.endSample + column * pass.interval;
        for (std::size_t band = 0; band < frame.magnitudes.size(); ++band) {
          frame.magnitudes[band] =
              std::lerp(before.magnitudes[band], after.magnitudes[band], weight);
        }
        history_.append(frame, sinesoda::ui::kMaximumRasterWidth);
      }
    }
    live_ = std::move(pass.analyzer);
    live_->setFrameInterval(pass.interval);
    control_.SetDirty(false);
  }

  template <typename Callback>
  void advance(StreamingAnalyzer& analyzer, std::uint64_t target, double end, Callback callback) {
    constexpr std::size_t blockSamples = 512;
    while (analyzer.samplesProcessed() < target && emscripten_get_now() < end) {
      const std::size_t offset = analyzer.samplesProcessed() % kLoopSamples;
      const std::size_t count = std::min<std::uint64_t>(
          {blockSamples, kLoopSamples - offset, target - analyzer.samplesProcessed()});
      analyzer.push(std::span<const float>(loop_).subspan(offset, count), callback);
    }
  }

  std::array<double, kNumParams> values_{};
  std::vector<float> loop_ = std::vector<float>(kLoopSamples);
  // Far enough from zero that the longest picture has a past.
  double clock_ = 100.0 * kLoopSamples;
  std::optional<AnalysisSettings> shown_;
  std::unique_ptr<StreamingAnalyzer> live_;
  std::size_t columns_ = 0;
  Pass refining_;
  sinesoda::runtime::AnalysisEngine engine_;
  sinesoda::ui::SpectrogramHistory history_;
  SpectrogramControl control_{{}, engine_, history_};
};

Player& player() {
  static Player instance;
  return instance;
}

}  // namespace

extern "C" {
EMSCRIPTEN_KEEPALIVE void setParameter(int index, double value) {
  player().setParameter(index, value);
}
EMSCRIPTEN_KEEPALIVE void setPhrase(int kind) { player().setPhrase(kind); }
EMSCRIPTEN_KEEPALIVE void resize(float width, float height) { player().resize(width, height); }
EMSCRIPTEN_KEEPALIVE void pointer(float x, float y, int inside) {
  player().pointer(x, y, inside != 0);
}
EMSCRIPTEN_KEEPALIVE void wheel(float x, float y, float delta, int fine) {
  player().wheel(x, y, delta, fine != 0);
}
EMSCRIPTEN_KEEPALIVE int tick(double seconds) { return player().tick(seconds) ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE void draw() { player().draw(); }
}
