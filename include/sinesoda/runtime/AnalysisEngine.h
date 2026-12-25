#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "sinesoda/dsp/AnalysisSettings.h"
#include "sinesoda/dsp/SpectralFrame.h"
#include "sinesoda/dsp/StreamingAnalyzer.h"
#include "sinesoda/runtime/SpscRing.h"

namespace sinesoda::runtime {

class AnalysisEngine {
 public:
  static constexpr std::size_t kAudioQueueCapacity = 1U << 19U;
  // 85 ms of frames at the fastest hop (64 samples at 192 kHz), enough for a
  // 30 ms display timer fed by 4096-sample host blocks.
  static constexpr std::size_t kFrameQueueCapacity = 256;

  explicit AnalysisEngine(const dsp::AnalysisSettings& settings = {},
                          dsp::TransformFactory factory = dsp::makeTransform);
  ~AnalysisEngine();

  AnalysisEngine(const AnalysisEngine&) = delete;
  AnalysisEngine& operator=(const AnalysisEngine&) = delete;

  // Called by the audio thread. This path never locks or allocates.
  void pushMono(const float* samples, std::size_t count) noexcept;
  void pushMono(const double* samples, std::size_t count) noexcept;
  void pushStereo(const float* left, const float* right, std::size_t count) noexcept;
  void pushStereo(const double* left, const double* right, std::size_t count) noexcept;

  // Takes a lock, so call it from the UI or idle thread, not the audio thread.
  // The worker applies a change once settings have been still for 30 ms, or
  // 80 ms after the first change if they keep moving.
  void requestSettings(const dsp::AnalysisSettings& settings);

  // Returns true only when a frame newer than lastSequence was copied.
  [[nodiscard]] bool copyLatestFrame(dsp::SpectralFrame& destination,
                                     std::uint64_t& lastSequence) const;

  // The next two are for the one thread that reads frames. While the display is
  // inactive the audio is discarded and the transform's memory is released.
  // Activating the display restarts both drop counters.
  [[nodiscard]] bool tryPopFrame(dsp::SpectralFrame& destination);
  void setDisplayConsumerActive(bool active) noexcept;

  [[nodiscard]] std::size_t queuedAudioSamples() const noexcept;
  [[nodiscard]] std::size_t queuedFrames() const noexcept;
  // Totals since the display was last activated. A drop is recent if the total
  // has grown since the caller last looked.
  [[nodiscard]] std::uint64_t droppedSamples() const noexcept;
  [[nodiscard]] std::uint64_t droppedFrames() const noexcept;
  [[nodiscard]] std::string statusMessage() const;

 private:
  class Worker;
  using Clock = std::chrono::steady_clock;

  struct Geometry {
    std::vector<float> centerFrequencies;
    std::vector<float> bandwidths;
  };
  // Consecutive frames share their geometry, which would otherwise make up two
  // thirds of the queue's memory. The vectors inside `frame` stay empty.
  struct StoredFrame {
    dsp::SpectralFrame frame;
    std::shared_ptr<const Geometry> geometry;
  };

  template <typename SampleAt>
  void pushSamples(std::size_t count, SampleAt sampleAt) noexcept;
  void setStatus(std::string message);

  const dsp::TransformFactory transformFactory_;
  SpscRing<float> audioQueue_{kAudioQueueCapacity};
  SpscRing<StoredFrame> frameQueue_{kFrameQueueCapacity};
  StoredFrame poppedFrame_;  // used only by tryPopFrame()
  std::atomic<std::uint64_t> rejectedSamples_{0};
  std::atomic<std::uint64_t> droppedSamples_{0};
  std::atomic<std::uint64_t> droppedFrames_{0};

  // The atomics are written under the mutex and may be read without it.
  std::mutex settingsMutex_;
  dsp::AnalysisSettings requestedSettings_;
  Clock::time_point firstChange_;
  Clock::time_point lastChange_;
  bool buildYieldsToChanges_ = false;
  std::atomic<bool> settingsPending_{false};
  std::atomic<bool> displayConsumerActive_{true};
  std::atomic<bool> stopRequested_{false};
  std::atomic<bool> cancelBuild_{false};

  mutable std::mutex frameMutex_;
  StoredFrame latestFrame_;
  std::uint64_t latestSequence_ = 0;

  mutable std::mutex statusMutex_;
  std::string statusMessage_;

  std::thread worker_;
};

}  // namespace sinesoda::runtime
