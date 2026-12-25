#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

#include "sinesoda/dsp/AnalysisSettings.h"
#include "sinesoda/dsp/SpectralFrame.h"
#include "sinesoda/dsp/Transforms.h"

namespace sinesoda::dsp {

using TransformFactory = std::function<std::unique_ptr<IFrameTransform>(
    const AnalysisSettings&, const std::atomic<bool>* cancel)>;

// The sample position only ever grows: configure() and reset() clear the audio
// history but keep the position, and skip() moves it forward.
class StreamingAnalyzer {
 public:
  using FrameCallback = std::function<void(const SpectralFrame&)>;

  explicit StreamingAnalyzer(const AnalysisSettings& settings,
                             TransformFactory factory = makeTransform,
                             const std::atomic<bool>* cancel = nullptr);

  // Leaves the current analysis untouched when it throws.
  void configure(const AnalysisSettings& settings, const std::atomic<bool>* cancel = nullptr);
  void reset();
  void push(std::span<const float> samples, const FrameCallback& callback);

  // Accounts for samples that were never pushed. The history is cleared, since
  // joining the audio on both sides would show a click that is not there.
  void skip(std::uint64_t count);

  // Emits a frame every `samples` samples. Defaults to settings().hopSize and is
  // not limited by AnalysisSettings::validate().
  void setFrameInterval(std::size_t samples);
  [[nodiscard]] std::size_t frameInterval() const noexcept { return frameInterval_; }

  // Runs the transform once on noise. Does not affect the stream.
  void analyzeProbe();

  [[nodiscard]] const AnalysisSettings& settings() const noexcept { return settings_; }
  [[nodiscard]] std::uint64_t samplesProcessed() const noexcept { return samplesProcessed_; }

 private:
  void emitFrame(const FrameCallback& callback);

  TransformFactory factory_;
  AnalysisSettings settings_;
  std::unique_ptr<IFrameTransform> transform_;
  std::vector<float> history_;
  std::vector<float> contiguousFrame_;
  std::size_t writeIndex_ = 0;
  std::size_t frameInterval_ = 0;
  std::uint64_t samplesProcessed_ = 0;
  SpectralFrame outputFrame_;
};

}  // namespace sinesoda::dsp
