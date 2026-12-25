#pragma once

#include <atomic>
#include <cstddef>
#include <exception>
#include <memory>
#include <span>
#include <vector>

#include "sinesoda/dsp/AnalysisSettings.h"
#include "sinesoda/dsp/SpectralFrame.h"

namespace sinesoda::dsp {

class IFrameTransform {
 public:
  virtual ~IFrameTransform() = default;

  [[nodiscard]] virtual std::size_t requiredSamples() const noexcept = 0;
  virtual void analyze(std::span<const float> input, SpectralFrame& output) = 0;
};

// Construction can be abandoned by setting `cancel`; makeTransform then throws
// TransformCancelled.
class TransformCancelled final : public std::exception {
 public:
  [[nodiscard]] const char* what() const noexcept override { return "transform cancelled"; }
};

[[nodiscard]] std::unique_ptr<IFrameTransform> makeTransform(
    const AnalysisSettings& settings, const std::atomic<bool>* cancel = nullptr);

// Row centers used by CQT, VQT, and the wavelet banks.
[[nodiscard]] std::vector<double> geometricCenters(const AnalysisSettings& settings);

// Window length in samples of every CQT or VQT row. Their sum is the cost of one
// frame in multiply-adds.
[[nodiscard]] std::vector<std::size_t> constantQWindowLengths(const AnalysisSettings& settings);

// Resets every field that the selected transform does not use to its default,
// so two settings that would produce the same analysis compare equal.
[[nodiscard]] AnalysisSettings canonicalSettings(const AnalysisSettings& settings);

}  // namespace sinesoda::dsp
