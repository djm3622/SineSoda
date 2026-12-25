#include "sinesoda/dsp/StreamingAnalyzer.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace sinesoda::dsp {

StreamingAnalyzer::StreamingAnalyzer(const AnalysisSettings& settings, TransformFactory factory,
                                     const std::atomic<bool>* cancel)
    : factory_(std::move(factory)) {
  configure(settings, cancel);
}

void StreamingAnalyzer::configure(const AnalysisSettings& settings,
                                  const std::atomic<bool>* cancel) {
  settings.validate();
  auto transform = factory_(settings, cancel);
  const auto required = transform->requiredSamples();
  if (required == 0) {
    throw std::logic_error("transform requested an empty analysis window");
  }
  std::vector<float> history(required, 0.0F);
  std::vector<float> contiguousFrame(required, 0.0F);
  settings_ = settings;
  transform_ = std::move(transform);
  history_ = std::move(history);
  contiguousFrame_ = std::move(contiguousFrame);
  frameInterval_ = settings.hopSize;
  reset();
}

void StreamingAnalyzer::reset() {
  std::fill(history_.begin(), history_.end(), 0.0F);
  writeIndex_ = 0;
  outputFrame_ = {};
}

void StreamingAnalyzer::skip(std::uint64_t count) {
  if (count == 0) {
    return;
  }
  samplesProcessed_ += count;
  reset();
}

void StreamingAnalyzer::setFrameInterval(std::size_t samples) {
  if (samples == 0) {
    throw std::invalid_argument("frame interval must be positive");
  }
  frameInterval_ = samples;
}

void StreamingAnalyzer::push(std::span<const float> samples, const FrameCallback& callback) {
  if (!callback) {
    throw std::invalid_argument("frame callback must be valid");
  }
  for (const float sample : samples) {
    history_[writeIndex_] = sample;
    writeIndex_ = (writeIndex_ + 1) % history_.size();
    ++samplesProcessed_;
    // Frames stay on one grid of positions, so a gap is always a whole number
    // of frames.
    if (samplesProcessed_ % frameInterval_ == 0) {
      emitFrame(callback);
    }
  }
}

void StreamingAnalyzer::analyzeProbe() {
  std::uint32_t state = 1;
  for (float& sample : contiguousFrame_) {
    state = state * 1664525U + 1013904223U;
    sample = static_cast<float>(state >> 16U) / 327680.0F - 0.1F;
  }
  transform_->analyze(contiguousFrame_, outputFrame_);
}

void StreamingAnalyzer::emitFrame(const FrameCallback& callback) {
  const std::size_t tail = history_.size() - writeIndex_;
  std::copy(history_.begin() + static_cast<std::ptrdiff_t>(writeIndex_), history_.end(),
            contiguousFrame_.begin());
  std::copy(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(writeIndex_),
            contiguousFrame_.begin() + static_cast<std::ptrdiff_t>(tail));

  transform_->analyze(contiguousFrame_, outputFrame_);
  outputFrame_.endSample = samplesProcessed_;
  outputFrame_.hopSamples = frameInterval_;
  outputFrame_.sampleRate = settings_.sampleRate;
  outputFrame_.analysisWindowSamples = transform_->requiredSamples();
  callback(outputFrame_);
}

}  // namespace sinesoda::dsp
