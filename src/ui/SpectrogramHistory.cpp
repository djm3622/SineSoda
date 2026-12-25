#include "sinesoda/ui/SpectrogramHistory.h"

#include <algorithm>
#include <utility>

namespace sinesoda::ui {

void SpectrogramHistory::append(const dsp::SpectralFrame& frame, std::size_t maximumColumns) {
  if (frame.transform != transform_ || frame.hopSamples != hopSamples_ ||
      frame.sampleRate != sampleRate_ || frame.centerFrequencies != centers_) {
    clear();
    transform_ = frame.transform;
    centers_ = frame.centerFrequencies;
    hopSamples_ = frame.hopSamples;
    sampleRate_ = frame.sampleRate;
  }

  const std::uint64_t hop = std::max<std::uint64_t>(hopSamples_, 1);
  if (columns_.empty() || frame.endSample <= columns_.back().endSample) {
    gridSample_ = frame.endSample;
  } else {
    // Counting from the column grid instead of the previous frame keeps the
    // rounding of many uneven gaps from adding up.
    const std::uint64_t elapsed = frame.endSample - std::min(gridSample_, frame.endSample);
    const std::uint64_t steps = std::max<std::uint64_t>((elapsed + hop / 2) / hop, 1);
    const std::uint64_t gaps = std::min<std::uint64_t>(steps - 1, maximumColumns);
    gridSample_ += steps * hop;
    for (std::uint64_t gap = gaps; gap > 0; --gap) {
      columns_.push_back({{}, gridSample_ - gap * hop});
    }
    totalColumns_ += gaps;
  }

  HistoryColumn column;
  column.endSample = frame.endSample;
  column.decibels.resize(frame.magnitudes.size());
  std::transform(frame.magnitudes.begin(), frame.magnitudes.end(), column.decibels.begin(),
                 [](float magnitude) { return dsp::amplitudeToDb(magnitude); });
  columns_.push_back(std::move(column));
  ++totalColumns_;
  while (columns_.size() > maximumColumns) {
    columns_.pop_front();
  }
}

void SpectrogramHistory::clear() {
  columns_.clear();
  centers_.clear();
  ++generation_;
}

double SpectrogramHistory::secondsPerColumn() const noexcept {
  return sampleRate_ > 0.0 ? static_cast<double>(hopSamples_) / sampleRate_ : 0.0;
}

}  // namespace sinesoda::ui
