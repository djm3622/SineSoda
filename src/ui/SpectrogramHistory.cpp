#include "sinesoda/ui/SpectrogramHistory.h"

namespace sinesoda::ui {

void SpectrogramHistory::append(const dsp::SpectralFrame& frame, std::size_t maximumColumns) {
  static_cast<void>(frame);
  static_cast<void>(maximumColumns);
}

void SpectrogramHistory::clear() {
  columns_.clear();
  centers_.clear();
}

double SpectrogramHistory::secondsPerColumn() const noexcept {
  return sampleRate_ > 0.0 ? static_cast<double>(hopSamples_) / sampleRate_ : 0.0;
}

}  // namespace sinesoda::ui
