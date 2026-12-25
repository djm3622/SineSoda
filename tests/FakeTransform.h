#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "sinesoda/dsp/AnalysisSettings.h"
#include "sinesoda/dsp/SpectralFrame.h"
#include "sinesoda/dsp/Transforms.h"

namespace sinesoda::test {

// Returns its input window as the magnitudes, so a test can see exactly which
// samples reached a frame.
class EchoTransform final : public dsp::IFrameTransform {
 public:
  static constexpr std::size_t kWindow = 8;

  explicit EchoTransform(const dsp::AnalysisSettings& settings,
                         std::function<void()> onAnalyze = {})
      : transform_(settings.transform), onAnalyze_(std::move(onAnalyze)) {}

  [[nodiscard]] std::size_t requiredSamples() const noexcept override { return kWindow; }

  void analyze(std::span<const float> input, dsp::SpectralFrame& output) override {
    if (onAnalyze_) {
      onAnalyze_();
    }
    output.transform = transform_;
    output.centerFrequencies.assign(kWindow, 100.0F);
    output.bandwidths.assign(kWindow, 10.0F);
    output.magnitudes.assign(input.begin(), input.end());
  }

 private:
  dsp::TransformKind transform_;
  std::function<void()> onAnalyze_;
};

inline std::unique_ptr<dsp::IFrameTransform> echoTransform(const dsp::AnalysisSettings& settings,
                                                           const std::atomic<bool>*) {
  return std::make_unique<EchoTransform>(settings);
}

// Sample n of the stream, counted from one, has the value n.
inline std::vector<float> countingSignal(std::size_t position, std::size_t count) {
  std::vector<float> signal(count);
  std::generate(signal.begin(), signal.end(),
                [&position] { return static_cast<float>(++position); });
  return signal;
}

}  // namespace sinesoda::test
