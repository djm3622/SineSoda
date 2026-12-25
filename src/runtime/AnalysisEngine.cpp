#include "sinesoda/runtime/AnalysisEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <optional>
#include <span>
#include <system_error>
#include <utility>

#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#elif defined(_MSC_VER) && defined(_M_ARM64)
#include <intrin.h>
#endif

namespace sinesoda::runtime {
namespace {

using namespace std::chrono_literals;

constexpr auto kSettlingTime = 30ms;
constexpr auto kMaximumSettlingTime = 80ms;

// Shares of one core. Frames are spaced to stay under the target. Every later
// change of the spacing clears the picture, so it takes a load above the limit,
// or many calm windows of half a second in a row.
constexpr double kTargetLoad = 0.6;
constexpr double kLoadLimit = 0.9;
constexpr int kCalmWindows = 20;

// Decaying tails after the audio stops would otherwise reach denormals, which
// are many times slower to compute.
void flushDenormalsToZero() noexcept {
#if defined(__SSE__) || defined(_M_X64)
  constexpr unsigned int flushToZero = 0x8000U;
  constexpr unsigned int denormalsAreZero = 0x0040U;
  _mm_setcsr(_mm_getcsr() | flushToZero | denormalsAreZero);
#elif defined(_MSC_VER) && defined(_M_ARM64)
  _WriteStatusReg(ARM64_FPCR, _ReadStatusReg(ARM64_FPCR) | (1LL << 24));
#elif defined(__aarch64__)
  std::uint64_t control = 0;
  __asm__ volatile("mrs %0, fpcr" : "=r"(control));
  control |= std::uint64_t{1} << 24U;
  __asm__ volatile("msr fpcr, %0" : : "r"(control));
#endif
}

double secondsSince(std::chrono::steady_clock::time_point start) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// The shortest multiple of the requested hop that keeps the target load.
std::size_t affordableInterval(const dsp::AnalysisSettings& settings, double secondsPerFrame) {
  const double hop = static_cast<double>(settings.hopSize);
  const double steps = std::ceil(secondsPerFrame * settings.sampleRate / (kTargetLoad * hop));
  return settings.hopSize * static_cast<std::size_t>(std::max(1.0, steps));
}

double workerLoad(const dsp::AnalysisSettings& settings, double secondsPerFrame,
                  std::size_t interval) {
  return secondsPerFrame * settings.sampleRate / static_cast<double>(interval);
}

}  // namespace

// Everything that belongs to the analysis thread.
class AnalysisEngine::Worker {
 public:
  explicit Worker(AnalysisEngine& engine) : engine_(engine) {}

  void run() {
    flushDenormalsToZero();
    while (!engine_.stopRequested_.load(std::memory_order_acquire)) {
      try {
        if (!engine_.displayConsumerActive_.load(std::memory_order_acquire)) {
          suspend();
          std::this_thread::sleep_for(10ms);
          continue;
        }
        applySettings();
        if (skipStaleAudio()) {
          continue;
        }
        if (!analyzeBlock()) {
          std::this_thread::sleep_for(1ms);
        }
      } catch (const std::exception& error) {
        report(error.what());
      } catch (...) {
        report("Analysis failed");
      }
    }
  }

 private:
  void report(const char* message) noexcept {
    try {
      engine_.setStatus(message);
    } catch (...) {
      // Out of memory; there is nothing left to report with.
    }
  }

  void suspend() {
    analyzer_.reset();
    buildFailed_ = false;
    position_ += takeRejectedSamples() + engine_.audioQueue_.discard(engine_.audioQueue_.size());
  }

  std::uint64_t takeRejectedSamples() {
    const std::uint64_t total = engine_.rejectedSamples_.load(std::memory_order_acquire);
    return total - std::exchange(seenRejectedSamples_, total);
  }

  void applySettings() {
    const bool pending = engine_.settingsPending_.load(std::memory_order_acquire);
    if (!pending && (analyzer_ != nullptr || buildFailed_)) {
      return;
    }

    dsp::AnalysisSettings settings;
    {
      std::scoped_lock lock(engine_.settingsMutex_);
      const auto now = Clock::now();
      const bool settled = analyzer_ == nullptr || now - engine_.lastChange_ >= kSettlingTime;
      if (!settled && now - engine_.firstChange_ < kMaximumSettlingTime) {
        return;
      }
      settings = engine_.requestedSettings_;
      engine_.settingsPending_.store(false, std::memory_order_release);
      // Newer settings may interrupt one build, but not the next one or a build
      // forced by continuous automation, or the display would never update.
      engine_.buildYieldsToChanges_ = settled && !buildInterrupted_;
      engine_.cancelBuild_.store(
          engine_.stopRequested_.load(std::memory_order_relaxed) ||
              !engine_.displayConsumerActive_.load(std::memory_order_relaxed),
          std::memory_order_relaxed);
    }
    buildFailed_ = false;
    if (analyzer_ != nullptr &&
        dsp::canonicalSettings(settings) == dsp::canonicalSettings(analyzer_->settings())) {
      reportSpacing();  // replaces the error of a failed change that was undone
      return;
    }

    try {
      build(settings);
      buildInterrupted_ = false;
    } catch (const dsp::TransformCancelled&) {
      buildInterrupted_ = true;
      std::scoped_lock lock(engine_.settingsMutex_);
      engine_.settingsPending_.store(true, std::memory_order_release);
    } catch (...) {
      // Keep the last valid analysis. The next settings change retries.
      buildFailed_ = true;
      throw;
    }
  }

  void build(const dsp::AnalysisSettings& settings) {
    auto next = std::make_unique<dsp::StreamingAnalyzer>(settings, engine_.transformFactory_,
                                                         &engine_.cancelBuild_);
    // The shortest of three runs is the one least disturbed by other threads.
    double secondsPerFrame = 0.0;
    for (int run = 0; run < 3; ++run) {
      if (engine_.cancelBuild_.load(std::memory_order_relaxed)) {
        throw dsp::TransformCancelled();
      }
      const auto start = Clock::now();
      next->analyzeProbe();
      const double seconds = secondsSince(start);
      secondsPerFrame = run == 0 ? seconds : std::min(secondsPerFrame, seconds);
    }

    // Keep a spacing that still fits, so that noise in the measurement does not
    // clear a picture that could continue.
    std::size_t interval = affordableInterval(settings, secondsPerFrame);
    const auto canonical = dsp::canonicalSettings(settings);
    const bool sameSettings = canonical == measuredSettings_;
    const bool sameTiming = measuredSettings_ &&
                            canonical.transform == measuredSettings_->transform &&
                            canonical.sampleRate == measuredSettings_->sampleRate &&
                            canonical.hopSize == measuredSettings_->hopSize;
    if ((sameSettings ? interval_ <= interval * 2 : sameTiming && interval_ * 3 <= interval * 4) &&
        workerLoad(settings, secondsPerFrame, interval_) <= kLoadLimit) {
      interval = interval_;
    }
    next->skip(position_);
    analyzer_ = std::move(next);
    measuredSettings_ = canonical;
    calmWindowsNeeded_ = kCalmWindows;
    setInterval(interval);
  }

  void setInterval(std::size_t interval) {
    interval_ = interval;
    analyzer_->setFrameInterval(interval);
    busySeconds_ = 0.0;
    busyFrames_ = 0;
    busyWindows_ = 0;
    calmWindows_ = 0;
    calmSecondsPerFrame_ = 0.0;
    reportSpacing();
  }

  void reportSpacing() {
    engine_.setStatus(interval_ > analyzer_->settings().hopSize
                          ? "Update rate limited to keep up in real time (effective " +
                                std::to_string(interval_) + "-sample hop)"
                          : std::string());
  }

  // Bounds the latency after an overload. Returns true if audio was skipped.
  bool skipStaleAudio() {
    std::uint64_t skipped = takeRejectedSamples();
    const std::size_t backlog = engine_.audioQueue_.size();
    if (skipped != 0) {
      // The queue overflowed, so everything in it comes from before the hole.
      skipped += engine_.audioQueue_.discard(backlog);
    } else if (analyzer_ != nullptr) {
      const double sampleRate = analyzer_->settings().sampleRate;
      const auto latencyLimit = std::min(
          kAudioQueueCapacity / 4 * 3,
          std::max({std::size_t{4096}, static_cast<std::size_t>(sampleRate * 0.5), interval_ * 2}));
      if (backlog > latencyLimit) {
        skipped = engine_.audioQueue_.discard(backlog - latencyLimit / 2);
      }
    }
    if (skipped == 0) {
      return false;
    }
    position_ += skipped;
    if (analyzer_ != nullptr) {
      analyzer_->skip(skipped);
    }
    engine_.droppedSamples_.fetch_add(skipped, std::memory_order_relaxed);
    return true;
  }

  bool analyzeBlock() {
    std::size_t count = 0;
    while (count < block_.size() && engine_.audioQueue_.tryPop(block_[count])) {
      ++count;
    }
    if (count == 0) {
      return false;
    }
    position_ += count;
    if (analyzer_ == nullptr) {
      return true;
    }
    const auto start = Clock::now();
    std::size_t frames = 0;
    try {
      analyzer_->push(std::span<const float>(block_).first(count),
                      [this, &frames](const dsp::SpectralFrame& frame) {
                        ++frames;
                        publish(frame);
                      });
    } catch (...) {
      analyzer_->skip(position_ - analyzer_->samplesProcessed());
      throw;
    }
    if (frames != 0) {
      trackLoad(secondsSince(start), frames);
    }
    return true;
  }

  // The cost measured in build() can turn out wrong on a busy machine. Two
  // overloaded windows in a row are needed, so one long stall changes nothing.
  void trackLoad(double seconds, std::size_t frames) {
    busySeconds_ += seconds;
    busyFrames_ += frames;
    const auto& settings = analyzer_->settings();
    const double audioSeconds = static_cast<double>(busyFrames_ * interval_) / settings.sampleRate;
    if (busyFrames_ < 4 || audioSeconds < 0.5) {
      return;
    }
    const double secondsPerFrame = busySeconds_ / static_cast<double>(busyFrames_);
    busySeconds_ = 0.0;
    busyFrames_ = 0;
    if (workerLoad(settings, secondsPerFrame, interval_) > kLoadLimit) {
      calmWindows_ = 0;
      calmSecondsPerFrame_ = 0.0;
      if (++busyWindows_ == 2) {
        // Load that comes back makes the next attempt to speed up wait longer.
        calmWindowsNeeded_ = std::min(calmWindowsNeeded_ * 2, kCalmWindows * 32);
        setInterval(affordableInterval(settings, secondsPerFrame));
      }
      return;
    }
    busyWindows_ = 0;
    calmSecondsPerFrame_ = std::max(calmSecondsPerFrame_, secondsPerFrame);
    if (++calmWindows_ < calmWindowsNeeded_) {
      return;
    }
    const std::size_t shorter = affordableInterval(settings, calmSecondsPerFrame_);
    calmWindows_ = 0;
    calmSecondsPerFrame_ = 0.0;
    if (shorter * 4 <= interval_ * 3) {
      setInterval(shorter);
    }
  }

  void publish(const dsp::SpectralFrame& frame) {
    if (stored_.geometry == nullptr ||
        stored_.geometry->centerFrequencies != frame.centerFrequencies ||
        stored_.geometry->bandwidths != frame.bandwidths) {
      stored_.geometry =
          std::make_shared<const Geometry>(Geometry{frame.centerFrequencies, frame.bandwidths});
    }
    stored_.frame.transform = frame.transform;
    stored_.frame.endSample = frame.endSample;
    stored_.frame.hopSamples = frame.hopSamples;
    stored_.frame.sampleRate = frame.sampleRate;
    stored_.frame.analysisWindowSamples = frame.analysisWindowSamples;
    stored_.frame.magnitudes = frame.magnitudes;
    stored_.frame.timeOffsetsSeconds = frame.timeOffsetsSeconds;
    if (!engine_.frameQueue_.tryPush(stored_)) {
      engine_.droppedFrames_.fetch_add(1, std::memory_order_relaxed);
    }
    std::scoped_lock lock(engine_.frameMutex_);
    engine_.latestFrame_ = stored_;
    ++engine_.latestSequence_;
  }

  AnalysisEngine& engine_;
  std::unique_ptr<dsp::StreamingAnalyzer> analyzer_;
  std::uint64_t position_ = 0;  // stream position of the next sample in the queue
  std::uint64_t seenRejectedSamples_ = 0;
  bool buildFailed_ = false;
  bool buildInterrupted_ = false;
  std::optional<dsp::AnalysisSettings> measuredSettings_;
  std::size_t interval_ = 0;
  double busySeconds_ = 0.0;
  std::size_t busyFrames_ = 0;
  int busyWindows_ = 0;
  int calmWindows_ = 0;
  int calmWindowsNeeded_ = kCalmWindows;
  double calmSecondsPerFrame_ = 0.0;  // the slowest of the calm windows
  StoredFrame stored_;
  // Small, because the destructor and new settings wait for a block to finish.
  std::array<float, 1024> block_{};
};

AnalysisEngine::AnalysisEngine(const dsp::AnalysisSettings& settings, dsp::TransformFactory factory)
    : transformFactory_(std::move(factory)), requestedSettings_(settings) {
  settings.validate();
  try {
    worker_ = std::thread([this] { Worker(*this).run(); });
  } catch (const std::system_error&) {
    // The plug-in still passes audio through without its display.
    setStatus("The analysis thread could not be started");
  }
}

AnalysisEngine::~AnalysisEngine() {
  {
    std::scoped_lock lock(settingsMutex_);
    stopRequested_.store(true, std::memory_order_release);
    cancelBuild_.store(true, std::memory_order_relaxed);
  }
  if (worker_.joinable()) {
    worker_.join();
  }
}

template <typename SampleAt>
void AnalysisEngine::pushSamples(std::size_t count, SampleAt sampleAt) noexcept {
  std::size_t accepted = 0;
  while (accepted < count && audioQueue_.tryPush(sampleAt(accepted))) {
    ++accepted;
  }
  if (accepted != count) {
    rejectedSamples_.fetch_add(count - accepted, std::memory_order_release);
  }
}

void AnalysisEngine::pushMono(const float* samples, std::size_t count) noexcept {
  if (samples != nullptr) {
    pushSamples(count, [=](std::size_t index) { return samples[index]; });
  }
}

void AnalysisEngine::pushMono(const double* samples, std::size_t count) noexcept {
  if (samples != nullptr) {
    pushSamples(count, [=](std::size_t index) { return static_cast<float>(samples[index]); });
  }
}

void AnalysisEngine::pushStereo(const float* left, const float* right, std::size_t count) noexcept {
  if (left != nullptr && right != nullptr) {
    pushSamples(count, [=](std::size_t index) { return 0.5F * (left[index] + right[index]); });
  }
}

void AnalysisEngine::pushStereo(const double* left, const double* right,
                                std::size_t count) noexcept {
  if (left != nullptr && right != nullptr) {
    pushSamples(count, [=](std::size_t index) {
      return static_cast<float>(0.5 * (left[index] + right[index]));
    });
  }
}

void AnalysisEngine::requestSettings(const dsp::AnalysisSettings& settings) {
  settings.validate();
  std::scoped_lock lock(settingsMutex_);
  if (dsp::canonicalSettings(settings) == dsp::canonicalSettings(requestedSettings_)) {
    return;
  }
  requestedSettings_ = settings;
  lastChange_ = Clock::now();
  if (!settingsPending_.load(std::memory_order_relaxed)) {
    firstChange_ = lastChange_;
    settingsPending_.store(true, std::memory_order_release);
  }
  if (buildYieldsToChanges_) {
    cancelBuild_.store(true, std::memory_order_relaxed);
  }
}

bool AnalysisEngine::copyLatestFrame(dsp::SpectralFrame& destination,
                                     std::uint64_t& lastSequence) const {
  std::scoped_lock lock(frameMutex_);
  if (latestSequence_ == 0 || latestSequence_ == lastSequence) {
    return false;
  }
  destination = latestFrame_.frame;
  destination.centerFrequencies = latestFrame_.geometry->centerFrequencies;
  destination.bandwidths = latestFrame_.geometry->bandwidths;
  lastSequence = latestSequence_;
  return true;
}

bool AnalysisEngine::tryPopFrame(dsp::SpectralFrame& destination) {
  if (!frameQueue_.tryPop(poppedFrame_)) {
    return false;
  }
  // Swapping keeps both sides' buffers for the next call.
  std::swap(destination, poppedFrame_.frame);
  destination.centerFrequencies = poppedFrame_.geometry->centerFrequencies;
  destination.bandwidths = poppedFrame_.geometry->bandwidths;
  return true;
}

void AnalysisEngine::setDisplayConsumerActive(bool active) noexcept {
  {
    std::scoped_lock lock(settingsMutex_);
    displayConsumerActive_.store(active, std::memory_order_release);
    if (!active) {
      cancelBuild_.store(true, std::memory_order_relaxed);
    }
  }
  frameQueue_.discard(frameQueue_.size());
  if (active) {
    droppedSamples_.store(0, std::memory_order_relaxed);
    droppedFrames_.store(0, std::memory_order_relaxed);
  }
}

std::size_t AnalysisEngine::queuedAudioSamples() const noexcept { return audioQueue_.size(); }

std::size_t AnalysisEngine::queuedFrames() const noexcept { return frameQueue_.size(); }

std::uint64_t AnalysisEngine::droppedSamples() const noexcept {
  return droppedSamples_.load(std::memory_order_relaxed);
}

std::uint64_t AnalysisEngine::droppedFrames() const noexcept {
  return droppedFrames_.load(std::memory_order_relaxed);
}

std::string AnalysisEngine::statusMessage() const {
  std::scoped_lock lock(statusMutex_);
  return statusMessage_;
}

void AnalysisEngine::setStatus(std::string message) {
  std::scoped_lock lock(statusMutex_);
  statusMessage_ = std::move(message);
}

}  // namespace sinesoda::runtime
