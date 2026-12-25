// Runs the real plug-in class inside iPlug2's real VST3 wrapper, the way a host would.

#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <random>
#include <thread>
#include <type_traits>
#include <vector>

#include "IControls.h"
#include "TestSupport.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "src/plugin/SineSoda.h"
#include "src/plugin/SpectrogramControl.h"

namespace iplug {
Timer* Timer::Create(ITimerFunction function, uint32_t) {
  return new ManualTimer(std::move(function));
}
EResourceLocation LocateResource(const char*, const char*, WDL_String&, const char*, void*,
                                 const char*) {
  return kNotFound;
}
}  // namespace iplug

namespace {

using namespace iplug;
using namespace igraphics;
using namespace Steinberg;
using namespace Steinberg::Vst;

constexpr int kOldParameterCount = 15;

// A host window that follows the plug-in's resize requests, as hosts do.
class HostWindow final : public IPlugFrame {
 public:
  explicit HostWindow(SineSoda& plugin) : view_(plugin.createView("editor")), plugin_(plugin) {
    view_->setFrame(this);
    ViewRect size;
    view_->getSize(&size);
    width = size.getWidth();
    height = size.getHeight();
    plugin.OpenWindow(this);
  }
  ~HostWindow() {
    view_->removed();
    view_->release();
  }

  void drag(int newWidth, int newHeight) {
    ViewRect size(0, 0, newWidth, newHeight);
    view_->checkSizeConstraint(&size);
    resize(size);
  }
  void resize(ViewRect size) {
    width = size.getWidth();
    height = size.getHeight();
    view_->onSize(&size);
  }
  ViewRect reportedSize() {
    ViewRect size;
    view_->getSize(&size);
    return size;
  }
  IGraphicsLinux& graphics() { return *static_cast<IGraphicsLinux*>(plugin_.GetUI()); }

  tresult PLUGIN_API resizeView(IPlugView*, ViewRect* size) override {
    ++requests;
    if (stubborn) {
      ViewRect unchanged(0, 0, width, height);
      view_->onSize(&unchanged);
    } else if (size->getWidth() != width || size->getHeight() != height) {
      resize(*size);
    }
    return kResultTrue;
  }
  tresult PLUGIN_API queryInterface(const TUID, void**) override { return kNoInterface; }
  uint32 PLUGIN_API addRef() override { return 1; }
  uint32 PLUGIN_API release() override { return 1; }

  int width = 0;
  int height = 0;
  int requests = 0;
  bool stubborn = false;

 private:
  IPlugView* view_;
  SineSoda& plugin_;
};

struct Release {
  void operator()(SineSoda* plugin) const {
    plugin->terminate();
    plugin->release();
  }
};
using PluginPointer = std::unique_ptr<SineSoda, Release>;

PluginPointer makePlugin(int32 sampleSize = kSample32,
                         SpeakerArrangement speakers = SpeakerArr::kStereo) {
  PluginPointer plugin(static_cast<SineSoda*>(MakePlug(InstanceInfo())));
  plugin->initialize(nullptr);
  SINESODA_EXPECT_EQ(plugin->setBusArrangements(&speakers, 1, &speakers, 1), kResultTrue);
  ProcessSetup setup{kRealtime, sampleSize, 4096, 48000.0};
  plugin->setupProcessing(setup);
  plugin->activateBus(kAudio, Steinberg::Vst::kInput, 0, true);
  plugin->activateBus(kAudio, Steinberg::Vst::kOutput, 0, true);
  plugin->setActive(true);
  plugin->setProcessing(true);
  return plugin;
}

template <typename Sample>
void process(SineSoda& plugin, int channels, int frames, Sample** inputs, Sample** outputs,
             ParameterChanges* changes = nullptr) {
  AudioBusBuffers in;
  AudioBusBuffers out;
  in.numChannels = out.numChannels = channels;
  ProcessData data;
  if constexpr (std::is_same_v<Sample, float>) {
    data.symbolicSampleSize = kSample32;
    in.channelBuffers32 = inputs;
    out.channelBuffers32 = outputs;
  } else {
    data.symbolicSampleSize = kSample64;
    in.channelBuffers64 = inputs;
    out.channelBuffers64 = outputs;
  }
  data.numSamples = frames;
  data.numInputs = data.numOutputs = 1;
  data.inputs = &in;
  data.outputs = &out;
  data.inputParameterChanges = changes;
  plugin.process(data);
}

void playTone(SineSoda& plugin, int milliseconds, ParameterChanges* firstBlockChanges = nullptr) {
  static double phase = 0.0;
  std::array<float, 480> left{};
  std::array<float, 480> right{};
  float* channels[]{left.data(), right.data()};
  for (int block = 0; block < milliseconds / 10; ++block) {
    for (std::size_t index = 0; index < left.size(); ++index) {
      left[index] = right[index] = static_cast<float>(0.5 * std::sin(phase));
      phase = std::fmod(phase + 2.0 * PI * 1000.0 / 48000.0, 2.0 * PI);
    }
    process<float>(plugin, 2, 480, channels, channels, block == 0 ? firstBlockChanges : nullptr);
    ManualTimer::fireAll();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}

void addChange(ParameterChanges& changes, ParamID parameter, double normalized) {
  int32 index = 0;
  changes.addParameterData(parameter, index)->addPoint(0, normalized, index);
}

void rewind(MemoryStream& stream) { stream.seek(0, IBStream::kIBSeekSet, nullptr); }

template <typename Value>
void write(MemoryStream& stream, Value value) {
  stream.write(&value, sizeof(value), nullptr);
}

std::int32_t savedBypassFlag(SineSoda& plugin) {
  MemoryStream state;
  plugin.getState(&state);
  std::int32_t flag = -1;
  std::memcpy(&flag, state.getData() + state.getSize() - sizeof(flag), sizeof(flag));
  return flag;
}

template <typename Sample>
void checkPassThrough() {
  using Bits = std::conditional_t<sizeof(Sample) == 4, std::uint32_t, std::uint64_t>;
  std::mt19937_64 random(1);
  for (const int channels : {1, 2}) {
    for (const bool inPlace : {false, true}) {
      for (const bool bypassed : {false, true}) {
        auto plugin = makePlugin(sizeof(Sample) == 4 ? kSample32 : kSample64,
                                 channels == 1 ? SpeakerArr::kMono : SpeakerArr::kStereo);
        plugin->SetBypassed(bypassed);
        for (const int frames : {0, 1, 17, 64, 511, 4096, 3}) {
          std::array<std::vector<Sample>, 2> input;
          std::array<std::vector<Sample>, 2> output;
          Sample* in[2];
          Sample* out[2];
          for (int channel = 0; channel < 2; ++channel) {
            input[channel].resize(frames + 1);
            output[channel].assign(frames + 1, Sample{7});
            for (Sample& sample : input[channel]) {
              do {
                sample = std::bit_cast<Sample>(static_cast<Bits>(random()));
              } while (std::isnan(sample));
            }
            in[channel] = input[channel].data();
            out[channel] = inPlace ? in[channel] : output[channel].data();
          }
          const auto expected = input;
          process<Sample>(*plugin, channels, frames, in, out);
          for (int channel = 0; channel < channels; ++channel) {
            SINESODA_EXPECT_EQ(
                std::memcmp(out[channel], expected[channel].data(), frames * sizeof(Sample)), 0);
            if (!inPlace) {
              SINESODA_EXPECT_EQ(output[channel][frames], Sample{7});
            }
          }
        }
      }
    }
  }
}

}  // namespace

SINESODA_TEST(audioPassesThroughBitForBit) {
  checkPassThrough<float>();
  checkPassThrough<double>();
}

SINESODA_TEST(statesFromVersionOneLoadExactly) {
  const std::array<double, kOldParameterCount> values{5,    3,   1,    1,   300, 2,  123, 4567,
                                                      1.37, 42., -101, -3., 4,   2., 1.};
  for (const std::int32_t bypass : {0, 1}) {
    MemoryStream state;
    for (const double value : values) {
      write(state, value);
    }
    write(state, bypass);
    rewind(state);

    auto plugin = makePlugin();
    plugin->GetParam(kTuning)->Set(25.0);
    SINESODA_EXPECT_EQ(plugin->setState(&state), kResultOk);
    for (int index = 0; index < kOldParameterCount; ++index) {
      SINESODA_EXPECT_EQ(plugin->GetParam(index)->Value(), values[index]);
      SINESODA_EXPECT_NEAR(plugin->getParamNormalized(index),
                           plugin->GetParam(index)->GetNormalized(), 1e-12);
    }
    SINESODA_EXPECT_EQ(plugin->GetParam(kTuning)->Value(), 0.0);
    SINESODA_EXPECT_EQ(plugin->getParamNormalized(kBypassParam), static_cast<double>(bypass));
    SINESODA_EXPECT_EQ(plugin->GetBypassed(), bypass == 1);
  }
}

SINESODA_TEST(stateRoundTripKeepsParametersBypassAndEditorSize) {
  MemoryStream state;
  {
    auto plugin = makePlugin();
    HostWindow window(*plugin);
    window.drag(1500, 900);
    plugin->GetParam(kTransform)->Set(5);
    plugin->GetParam(kTuning)->Set(-31.8);
    plugin->SetBypassed(true);
    plugin->getState(&state);
  }
  rewind(state);
  auto plugin = makePlugin();
  SINESODA_EXPECT_EQ(plugin->setState(&state), kResultOk);
  SINESODA_EXPECT_EQ(plugin->GetParam(kTransform)->Int(), 5);
  SINESODA_EXPECT_NEAR(plugin->GetParam(kTuning)->Value(), -31.8, 1e-9);
  SINESODA_EXPECT_EQ(plugin->getParamNormalized(kBypassParam), 1.0);
  SINESODA_EXPECT_TRUE(plugin->GetBypassed());
  SINESODA_EXPECT_EQ(savedBypassFlag(*plugin), 1);

  HostWindow window(*plugin);
  SINESODA_EXPECT_EQ(window.width, 1500);
  SINESODA_EXPECT_EQ(window.height, 900);
  SINESODA_EXPECT_EQ(window.graphics().Width(), 1500);
  SINESODA_EXPECT_EQ(window.requests, 0);
}

SINESODA_TEST(statesFromLaterVersionsLoadWhatIsKnown) {
  auto original = makePlugin();
  original->GetParam(kTransform)->Set(6);
  original->GetParam(kTuning)->Set(12.0);
  MemoryStream current;
  original->getState(&current);

  // Same layout with two more parameters and an extra field after the editor size.
  constexpr std::int32_t count = kNumParams + 2;
  constexpr int headerBytes = 3 * sizeof(std::int32_t);
  constexpr int knownBytes = kNumParams * sizeof(double);
  MemoryStream later;
  later.write(current.getData(), sizeof(std::int32_t), nullptr);
  write(later, std::int32_t{99});
  write(later, static_cast<std::int32_t>(sizeof(count) + count * sizeof(double) + 12 + 5));
  write(later, count);
  later.write(current.getData() + headerBytes + sizeof(count), knownBytes, nullptr);
  write(later, 0.7);
  write(later, 0.7);
  write(later, 1300);
  write(later, 800);
  write(later, 1.0F);
  later.write(const_cast<char*>("extra"), 5, nullptr);
  write(later, std::int32_t{1});
  rewind(later);

  auto plugin = makePlugin();
  SINESODA_EXPECT_EQ(plugin->setState(&later), kResultOk);
  SINESODA_EXPECT_EQ(plugin->GetParam(kTransform)->Int(), 6);
  SINESODA_EXPECT_NEAR(plugin->GetParam(kTuning)->Value(), 12.0, 1e-9);
  SINESODA_EXPECT_TRUE(plugin->GetBypassed());
  HostWindow window(*plugin);
  SINESODA_EXPECT_EQ(window.width, 1300);
}

SINESODA_TEST(unfreezingWhileTheEditorOpensStartsTheDisplay) {
  auto plugin = makePlugin();
  plugin->GetParam(kPaused)->Set(1);
  HostWindow window(*plugin);
  plugin->GetParam(kPaused)->Set(0);
  playTone(*plugin, 800);
  SINESODA_EXPECT_TRUE(plugin->spectrogramHistory_.columns().size() > 40);
}

SINESODA_TEST(damagedStatesLeaveSettingsAlone) {
  auto plugin = makePlugin();
  MemoryStream good;
  plugin->getState(&good);
  plugin->GetParam(kTransform)->Set(7);
  const auto expectUntouched = [&](const char* data, int size) {
    IByteChunk chunk;
    chunk.PutBytes(data, size);
    SINESODA_EXPECT_EQ(plugin->UnserializeState(chunk, 0), chunk.Size());
    SINESODA_EXPECT_EQ(plugin->GetParam(kTransform)->Int(), 7);
  };
  const int bodyEnd = static_cast<int>(good.getSize()) - static_cast<int>(sizeof(std::int32_t));
  for (int size = 0; size < bodyEnd; ++size) {
    expectUntouched(good.getData(), size);
  }
  MemoryStream truncated(good.getData(), good.getSize() / 2);
  plugin->setState(&truncated);
  SINESODA_EXPECT_EQ(plugin->GetParam(kTransform)->Int(), 7);
  SINESODA_EXPECT_TRUE(!plugin->GetBypassed());
  std::vector<char> bytes(good.getData(), good.getData() + good.getSize());
  for (const std::int32_t bad : {-1, 1 << 30, 0x7FFFFFFF}) {
    for (const int offset : {8, 12}) {
      auto damaged = bytes;
      std::memcpy(damaged.data() + offset, &bad, sizeof(bad));
      expectUntouched(damaged.data(), static_cast<int>(damaged.size()));
    }
  }
}

SINESODA_TEST(savedOrderOfParametersIsFixed) {
  SINESODA_EXPECT_EQ(static_cast<int>(kPaused), kOldParameterCount - 1);
  SINESODA_EXPECT_EQ(static_cast<int>(kTuning), kOldParameterCount);
}

SINESODA_TEST(highCutoffSliderGivesEachOctaveTheSameTravel) {
  auto plugin = makePlugin();
  const auto* high = plugin->GetParam(kMaxFrequency);
  SINESODA_EXPECT_NEAR(high->FromNormalized(0.0), 1000.0, 1e-6);
  SINESODA_EXPECT_NEAR(high->FromNormalized(1.0), 24000.0, 1e-6);
  const double octave = high->ToNormalized(2000.0);
  SINESODA_EXPECT_NEAR(octave, 0.218, 0.001);
  SINESODA_EXPECT_NEAR(high->ToNormalized(16000.0) - high->ToNormalized(8000.0), octave, 1e-9);
}

SINESODA_TEST(cutoffsAndTuningReachTheAnalysis) {
  auto plugin = makePlugin();
  const auto analysed = [&](double low, double high) {
    plugin->GetParam(kMinFrequency)->Set(low);
    plugin->GetParam(kMaxFrequency)->Set(high);
    return plugin->currentAnalysisSettings();
  };
  SINESODA_EXPECT_EQ(analysed(1000.0, 1500.0).minFrequency, 1000.0);
  SINESODA_EXPECT_EQ(analysed(2000.0, 3000.0).minFrequency, 2000.0);
  for (const double high : {1000.0, 2000.0}) {
    const auto settings = analysed(2000.0, high);
    SINESODA_EXPECT_NEAR(std::log2(settings.maxFrequency / settings.minFrequency), 1.0 / 3.0, 1e-9);
    settings.validate();
  }
  plugin->GetParam(kTuning)->Set(-31.8);
  SINESODA_EXPECT_NEAR(plugin->currentAnalysisSettings().tuningCents, -31.8, 1e-9);
}

SINESODA_TEST(settingsReachTheEngineFromTheTimerWithoutAnEditor) {
  auto plugin = makePlugin();
  ManualTimer::fireAll();
  std::array<float, 64> silence{};
  float* channels[]{silence.data(), silence.data()};
  ParameterChanges changes;
  addChange(changes, kTuning, 1.0);
  process<float>(*plugin, 2, 64, channels, channels, &changes);
  SINESODA_EXPECT_EQ(plugin->publishedSettings_.tuningCents, 0.0);
  SINESODA_EXPECT_TRUE(plugin->GetUI() == nullptr);
  ManualTimer::fireAll();
  SINESODA_EXPECT_EQ(plugin->publishedSettings_.tuningCents, 100.0);
}

SINESODA_TEST(editorFillsTheHostWindowAtEveryDisplayScale) {
  for (const bool windows : {false, true}) {
    for (const float scale : {1.0F, 1.25F, 1.5F, 1.75F, 2.0F}) {
      fakeDisplay = {windows, scale, true};
      auto plugin = makePlugin();
      HostWindow window(*plugin);
      const float pixels = windows ? scale : 1.0F;
      const auto expectFilled = [&] {
        SINESODA_EXPECT_NEAR(window.graphics().childWidth, window.width, 2);
        SINESODA_EXPECT_NEAR(window.graphics().childHeight, window.height, 2);
        SINESODA_EXPECT_EQ(window.reportedSize().getWidth(), window.width);
      };
      expectFilled();
      SINESODA_EXPECT_EQ(window.graphics().Width(), PLUG_WIDTH);
      SINESODA_EXPECT_EQ(window.width, static_cast<int>(PLUG_WIDTH * pixels));
      window.drag(window.width + 10, window.height + 10);
      expectFilled();
      // Twice, because the second drag starts with the editor already at its minimum.
      for (int attempt = 0; attempt < 2; ++attempt) {
        window.drag(100, 100);
        expectFilled();
        SINESODA_EXPECT_EQ(window.graphics().Width(), PLUG_MIN_WIDTH);
        SINESODA_EXPECT_EQ(window.graphics().Height(), PLUG_MIN_HEIGHT);
      }
      window.stubborn = true;
      window.requests = 0;
      window.resize(ViewRect(0, 0, 100, 100));
      SINESODA_EXPECT_EQ(window.requests, 1);
    }
  }
  fakeDisplay = {};
}

SINESODA_TEST(editorReopensAtItsLastSize) {
  auto plugin = makePlugin();
  { HostWindow(*plugin).drag(1500, 900); }
  HostWindow window(*plugin);
  SINESODA_EXPECT_EQ(window.width, 1500);
  SINESODA_EXPECT_EQ(window.graphics().Width(), 1500);
  SINESODA_EXPECT_EQ(window.requests, 0);
}

SINESODA_TEST(controlsNeverOverlap) {
  auto plugin = makePlugin();
  HostWindow window(*plugin);
  for (int width = PLUG_MIN_WIDTH; width <= PLUG_MAX_WIDTH; width += 230) {
    for (int height = PLUG_MIN_HEIGHT; height <= PLUG_MAX_HEIGHT; height += 236) {
      window.resize(ViewRect(0, 0, width, height));
      std::vector<IRECT> bounds;
      for (int tag = kSpectrogramTag; tag <= kTuningTag; ++tag) {
        const IRECT rect = window.graphics().GetControlWithTag(tag)->GetRECT();
        SINESODA_EXPECT_TRUE(rect.L >= 0 && rect.T >= 0 && rect.R <= width && rect.B <= height);
        SINESODA_EXPECT_TRUE(rect.W() >= 100 && rect.H() >= 40);
        for (const IRECT& other : bounds) {
          SINESODA_EXPECT_TRUE(!rect.Intersects(other));
        }
        bounds.push_back(rect);
      }
    }
  }
}

SINESODA_TEST(sliderValuesAreOnlyEditableWithTheFont) {
  for (const bool fontAvailable : {true, false}) {
    fakeDisplay.fontAvailable = fontAvailable;
    auto plugin = makePlugin();
    HostWindow window(*plugin);
    for (const int tag : {kMaxFrequencyTag, kTuningTag, kDbFloorTag}) {
      auto* slider = dynamic_cast<IVSliderControl*>(window.graphics().GetControlWithTag(tag));
      window.graphics().textEntriesOpened = 0;
      slider->OnMouseDown(slider->mValueBounds.MW(), slider->mValueBounds.MH(), IMouseMod(true));
      SINESODA_EXPECT_EQ(window.graphics().textEntriesOpened, fontAvailable ? 1 : 0);
    }
  }
  fakeDisplay = {};
}

SINESODA_TEST(repeatedValuesAndTransportStopsKeepThePicture) {
  auto plugin = makePlugin();
  HostWindow window(*plugin);
  const auto& columns = plugin->spectrogramHistory_.columns();
  playTone(*plugin, 1000);
  const auto first = columns.front().endSample;
  const auto before = columns.size();
  SINESODA_EXPECT_TRUE(before > 100);

  ParameterChanges same;
  for (int index = 0; index < kNumParams; ++index) {
    addChange(same, index, plugin->GetParam(index)->GetNormalized());
  }
  playTone(*plugin, 100, &same);
  plugin->setProcessing(false);
  plugin->setProcessing(true);
  playTone(*plugin, 100);
  ParameterChanges unusedByStft;
  addChange(unusedByStft, kGamma, 0.5);
  playTone(*plugin, 200, &unusedByStft);
  SINESODA_EXPECT_EQ(columns.front().endSample, first);
  SINESODA_EXPECT_TRUE(columns.size() > before);
}

SINESODA_TEST(frozenPictureSurvivesClosingTheEditor) {
  auto plugin = makePlugin();
  const auto& columns = plugin->spectrogramHistory_.columns();
  std::size_t frozen = 0;
  {
    HostWindow window(*plugin);
    playTone(*plugin, 500);
    plugin->GetParam(kPaused)->Set(1);
    playTone(*plugin, 50);
    frozen = columns.size();
    SINESODA_EXPECT_TRUE(frozen > 40);
    plugin->setParamNormalized(kTransform, 5.0 / 14.0);
    playTone(*plugin, 200);
    SINESODA_EXPECT_EQ(columns.size(), frozen);
  }
  HostWindow window(*plugin);
  playTone(*plugin, 200);
  SINESODA_EXPECT_EQ(columns.size(), frozen);
}
