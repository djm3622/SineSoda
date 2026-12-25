#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <vector>

#include "sinesoda/dsp/SpectralFrame.h"

namespace sinesoda::ui {

struct HistoryColumn {
  std::vector<float> decibels;  // empty for a gap
  std::uint64_t endSample = 0;
};

// The visible past. The plug-in owns it, so it outlives the editor. Consecutive
// columns are always one hop apart: skipped audio or frames appear as gap columns.
class SpectrogramHistory {
 public:
  void append(const dsp::SpectralFrame& frame, std::size_t maximumColumns);
  void clear();

  [[nodiscard]] const std::deque<HistoryColumn>& columns() const noexcept { return columns_; }
  [[nodiscard]] const std::vector<float>& centerFrequencies() const noexcept { return centers_; }
  [[nodiscard]] dsp::TransformKind transform() const noexcept { return transform_; }
  [[nodiscard]] double secondsPerColumn() const noexcept;
  // Columns ever appended, gaps included; tells a renderer how far to scroll.
  [[nodiscard]] std::uint64_t totalColumns() const noexcept { return totalColumns_; }
  // Changes whenever the history was cleared.
  [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }

  // The note the user scrolled to; NaN until then.
  [[nodiscard]] double viewportCenterNote() const noexcept { return viewportCenterNote_; }
  void setViewportCenterNote(double note) noexcept { viewportCenterNote_ = note; }

 private:
  std::deque<HistoryColumn> columns_;
  std::vector<float> centers_;
  dsp::TransformKind transform_ = dsp::TransformKind::Stft;
  std::size_t hopSamples_ = 0;
  double sampleRate_ = 0.0;
  std::uint64_t gridSample_ = 0;
  std::uint64_t totalColumns_ = 0;
  std::uint64_t generation_ = 0;
  double viewportCenterNote_ = std::numeric_limits<double>::quiet_NaN();
};

}  // namespace sinesoda::ui
