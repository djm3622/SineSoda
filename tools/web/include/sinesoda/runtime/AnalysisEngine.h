#pragma once

// Stands in for the plug-in's threaded engine on the product page, where the
// player feeds the analyzer itself. See tools/web/player.cpp.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>

#include "sinesoda/dsp/SpectralFrame.h"

namespace sinesoda::runtime {

class AnalysisEngine {
 public:
  void push(const dsp::SpectralFrame& frame) { frames_.push_back(frame); }
  void discardFrames() { frames_.clear(); }

  bool tryPopFrame(dsp::SpectralFrame& destination) {
    if (frames_.empty()) {
      return false;
    }
    destination = std::move(frames_.front());
    frames_.pop_front();
    return true;
  }
  void setDisplayConsumerActive(bool) noexcept {}
  [[nodiscard]] std::uint64_t droppedSamples() const noexcept { return 0; }
  [[nodiscard]] std::uint64_t droppedFrames() const noexcept { return 0; }
  [[nodiscard]] std::string statusMessage() const { return {}; }

 private:
  std::deque<dsp::SpectralFrame> frames_;
};

}  // namespace sinesoda::runtime
