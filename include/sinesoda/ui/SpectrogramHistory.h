#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "sinesoda/dsp/SpectralFrame.h"

namespace sinesoda::ui {

struct HistoryColumn {
  std::vector<float> decibels;  // empty for a gap
  std::uint64_t endSample = 0;
};

// The visible past. The plug-in owns it, so it outlives the editor.
class SpectrogramHistory {
 public:
  void append(const dsp::SpectralFrame& frame, std::size_t maximumColumns);
  void clear();

  [[nodiscard]] const std::deque<HistoryColumn>& columns() const noexcept { return columns_; }
  [[nodiscard]] const std::vector<float>& centerFrequencies() const noexcept { return centers_; }
  [[nodiscard]] dsp::TransformKind transform() const noexcept { return transform_; }
  [[nodiscard]] double secondsPerColumn() const noexcept;

 private:
  std::deque<HistoryColumn> columns_;
  std::vector<float> centers_;
  dsp::TransformKind transform_ = dsp::TransformKind::Stft;
  std::size_t hopSamples_ = 0;
  double sampleRate_ = 0.0;
};

}  // namespace sinesoda::ui
