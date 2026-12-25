#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <numbers>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "FakeTransform.h"
#include "TestSupport.h"
#include "sinesoda/dsp/AnalysisSettings.h"
#include "sinesoda/dsp/SpectralFrame.h"
#include "sinesoda/runtime/AnalysisEngine.h"
#include "sinesoda/runtime/SpscRing.h"

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using sinesoda::dsp::AnalysisSettings;
using sinesoda::dsp::SpectralFrame;
using sinesoda::dsp::TransformKind;
using sinesoda::runtime::AnalysisEngine;
using sinesoda::test::countingSignal;
using sinesoda::test::EchoTransform;
using sinesoda::test::echoTransform;

bool waitUntil(const std::function<bool()>& condition) {
  const auto deadline = Clock::now() + 10s;
  while (!condition()) {
    if (Clock::now() > deadline) {
      return false;
    }
    std::this_thread::sleep_for(1ms);
  }
  return true;
}

AnalysisSettings echoSettings() {
  AnalysisSettings settings;
  settings.fftSize = 32;
  settings.hopSize = 4;
  return settings;
}

// An echo engine that is fed the counting signal, where every frame shows which
// samples it was computed from.
struct CountingStream {
  AnalysisEngine& engine;
  std::uint64_t pushed = 0;
  std::vector<SpectralFrame> frames;

  void push(std::size_t count) {
    const auto signal = countingSignal(pushed, count);
    engine.pushMono(signal.data(), signal.size());
    pushed += count;
  }

  void collect() {
    SpectralFrame frame;
    while (engine.tryPopFrame(frame)) {
      frames.push_back(frame);
    }
  }

  [[nodiscard]] bool collectUntil(std::uint64_t endSample) {
    return waitUntil([&] {
      collect();
      return !frames.empty() && frames.back().endSample >= endSample;
    });
  }

  // Positions grow, and each frame holds the samples that end at its position,
  // after zeros if the audio before them was skipped.
  void expectConsistent() const {
    std::uint64_t previous = 0;
    for (const auto& frame : frames) {
      SINESODA_EXPECT_TRUE(frame.endSample > previous);
      previous = frame.endSample;
      SINESODA_EXPECT_EQ(frame.magnitudes.back(), static_cast<float>(frame.endSample));
      bool started = false;
      for (std::size_t index = 0; index < frame.magnitudes.size(); ++index) {
        started = started || frame.magnitudes[index] != 0.0F;
        if (started) {
          SINESODA_EXPECT_EQ(
              frame.magnitudes[index],
              static_cast<float>(frame.endSample + index + 1 - frame.magnitudes.size()));
        }
      }
    }
  }
};

// Holds the worker inside a transform until opened.
struct Gate {
  std::atomic<bool> open{true};
  std::atomic<bool> waiting{false};

  void pass() {
    while (!open) {
      waiting = true;
      std::this_thread::sleep_for(1ms);
    }
    waiting = false;
  }

  [[nodiscard]] sinesoda::dsp::TransformFactory factory() {
    return [this](const AnalysisSettings& settings, const std::atomic<bool>*) {
      return std::make_unique<EchoTransform>(settings, [this] { pass(); });
    };
  }
};

}  // namespace

SINESODA_TEST(SpscRingPreservesOrderAcrossWraparound) {
  sinesoda::runtime::SpscRing<int> ring(4);
  SINESODA_EXPECT_TRUE(ring.tryPush(10));
  SINESODA_EXPECT_TRUE(ring.tryPush(20));
  SINESODA_EXPECT_TRUE(ring.tryPush(30));
  SINESODA_EXPECT_TRUE(ring.tryPush(40));
  SINESODA_EXPECT_TRUE(!ring.tryPush(50));

  int value = 0;
  SINESODA_EXPECT_TRUE(ring.tryPop(value));
  SINESODA_EXPECT_EQ(value, 10);
  SINESODA_EXPECT_TRUE(ring.tryPop(value));
  SINESODA_EXPECT_EQ(value, 20);
  SINESODA_EXPECT_TRUE(ring.tryPush(50));
  SINESODA_EXPECT_TRUE(ring.tryPush(60));

  for (const int expected : {30, 40, 50, 60}) {
    SINESODA_EXPECT_TRUE(ring.tryPop(value));
    SINESODA_EXPECT_EQ(value, expected);
  }
  SINESODA_EXPECT_TRUE(!ring.tryPop(value));
}

SINESODA_TEST(SpscRingCanDiscardOldestValues) {
  sinesoda::runtime::SpscRing<int> ring(8);
  for (int value = 0; value < 6; ++value) {
    SINESODA_EXPECT_TRUE(ring.tryPush(value));
  }
  SINESODA_EXPECT_EQ(ring.discard(4), 4U);
  SINESODA_EXPECT_EQ(ring.size(), 2U);
  int value = 0;
  SINESODA_EXPECT_TRUE(ring.tryPop(value));
  SINESODA_EXPECT_EQ(value, 4);
  SINESODA_EXPECT_EQ(ring.discard(10), 1U);
  SINESODA_EXPECT_EQ(ring.size(), 0U);
}

SINESODA_TEST(SpscRingRejectsInvalidCapacity) {
  SINESODA_EXPECT_THROW(sinesoda::runtime::SpscRing<float>(3), std::invalid_argument);
}

SINESODA_TEST(AnalysisEngineProducesFramesOffTheCallingThread) {
  using namespace std::chrono_literals;
  sinesoda::dsp::AnalysisSettings settings;
  settings.sampleRate = 48000.0;
  settings.fftSize = 512;
  settings.hopSize = 128;
  settings.minFrequency = 50.0;
  settings.maxFrequency = 8000.0;
  sinesoda::runtime::AnalysisEngine engine(settings);

  std::vector<float> signal(4096);
  for (std::size_t index = 0; index < signal.size(); ++index) {
    signal[index] =
        static_cast<float>(0.7 * std::sin(2.0 * std::numbers::pi_v<double> * 1000.0 *
                                          static_cast<double>(index) / settings.sampleRate));
  }
  engine.pushMono(signal.data(), signal.size());

  sinesoda::dsp::SpectralFrame frame;
  std::uint64_t sequence = 0;
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (!engine.copyLatestFrame(frame, sequence) && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(2ms);
  }

  SINESODA_EXPECT_TRUE(sequence != 0);
  SINESODA_EXPECT_TRUE(!frame.magnitudes.empty());
  SINESODA_EXPECT_EQ(engine.droppedSamples(), 0U);
  SINESODA_EXPECT_TRUE(engine.statusMessage().empty());
}

SINESODA_TEST(AnalysisEngineQueuesEveryHopWithoutDrops) {
  using namespace std::chrono_literals;
  sinesoda::dsp::AnalysisSettings settings;
  settings.sampleRate = 48000.0;
  settings.fftSize = 256;
  settings.hopSize = 128;
  settings.minFrequency = 100.0;
  settings.maxFrequency = 8000.0;
  sinesoda::runtime::AnalysisEngine engine(settings);

  constexpr std::size_t sampleCount = 4096;
  std::vector<float> signal(sampleCount, 0.25F);
  engine.pushMono(signal.data(), signal.size());

  sinesoda::dsp::SpectralFrame latest;
  std::uint64_t sequence = 0;
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (sequence < sampleCount / settings.hopSize && std::chrono::steady_clock::now() < deadline) {
    static_cast<void>(engine.copyLatestFrame(latest, sequence));
    std::this_thread::sleep_for(2ms);
  }

  std::size_t queuedFrames = 0;
  while (engine.tryPopFrame(latest)) {
    ++queuedFrames;
  }
  SINESODA_EXPECT_EQ(sequence, sampleCount / settings.hopSize);
  SINESODA_EXPECT_EQ(queuedFrames, sampleCount / settings.hopSize);
  SINESODA_EXPECT_EQ(engine.droppedSamples(), 0U);
  SINESODA_EXPECT_EQ(engine.droppedFrames(), 0U);
}

SINESODA_TEST(AnalysisEngineAcceptsRuntimeReconfiguration) {
  using namespace std::chrono_literals;
  sinesoda::dsp::AnalysisSettings settings;
  settings.fftSize = 256;
  settings.hopSize = 64;
  settings.minFrequency = 100.0;
  settings.maxFrequency = 10000.0;
  sinesoda::runtime::AnalysisEngine engine(settings);

  settings.transform = sinesoda::dsp::TransformKind::Mel;
  settings.bandCount = 32;
  engine.requestSettings(settings);
  // The worker may use up any one block of audio before it applies the change,
  // so keep the audio coming as a host does.
  const std::vector<float> signal(256, 0.25F);
  sinesoda::dsp::SpectralFrame frame;
  std::uint64_t sequence = 0;
  SINESODA_EXPECT_TRUE(waitUntil([&] {
    engine.pushMono(signal.data(), signal.size());
    static_cast<void>(engine.copyLatestFrame(frame, sequence));
    return frame.transform == sinesoda::dsp::TransformKind::Mel;
  }));
  SINESODA_EXPECT_EQ(frame.transform, sinesoda::dsp::TransformKind::Mel);
  SINESODA_EXPECT_EQ(frame.magnitudes.size(), 32U);
}

SINESODA_TEST(AnalysisEngineDoesNotRetainFramesWhileDisplayIsClosed) {
  using namespace std::chrono_literals;
  sinesoda::dsp::AnalysisSettings settings;
  settings.fftSize = 8192;
  settings.hopSize = 128;
  settings.minFrequency = 20.0;
  settings.maxFrequency = 20000.0;
  sinesoda::runtime::AnalysisEngine engine(settings);
  engine.setDisplayConsumerActive(false);

  constexpr std::size_t frameCount = sinesoda::runtime::AnalysisEngine::kFrameQueueCapacity * 3;
  std::vector<float> signal(frameCount * settings.hopSize, 0.25F);
  engine.pushMono(signal.data(), signal.size());

  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (engine.queuedAudioSamples() != 0 && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(2ms);
  }

  SINESODA_EXPECT_EQ(engine.queuedAudioSamples(), 0U);
  SINESODA_EXPECT_EQ(engine.queuedFrames(), 0U);
  SINESODA_EXPECT_EQ(engine.droppedFrames(), 0U);
}

SINESODA_TEST(AnalysisEngineBoundsHighResolutionDisplayBacklog) {
  using namespace std::chrono_literals;
  sinesoda::dsp::AnalysisSettings settings;
  settings.fftSize = 8192;
  settings.hopSize = 128;
  // The burst stays below the half second of audio at which the engine skips
  // ahead, and the transform is cheap enough to keep the requested hop.
  settings.sampleRate = 192000.0;
  sinesoda::runtime::AnalysisEngine engine(settings, echoTransform);

  constexpr std::size_t frameCount = sinesoda::runtime::AnalysisEngine::kFrameQueueCapacity * 2;
  std::vector<float> signal(frameCount * settings.hopSize, 0.25F);
  engine.pushMono(signal.data(), signal.size());

  sinesoda::dsp::SpectralFrame latest;
  std::uint64_t sequence = 0;
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (sequence < frameCount && std::chrono::steady_clock::now() < deadline) {
    static_cast<void>(engine.copyLatestFrame(latest, sequence));
    std::this_thread::sleep_for(2ms);
  }

  SINESODA_EXPECT_EQ(sequence, frameCount);
  SINESODA_EXPECT_EQ(engine.queuedFrames(), sinesoda::runtime::AnalysisEngine::kFrameQueueCapacity);
  SINESODA_EXPECT_EQ(engine.droppedFrames(),
                     frameCount - sinesoda::runtime::AnalysisEngine::kFrameQueueCapacity);
}

SINESODA_TEST(AnalysisEngineHoldsTheFramesOfOneSlowDisplayTick) {
  AnalysisSettings settings;
  settings.sampleRate = 192000.0;
  settings.fftSize = 1024;
  settings.hopSize = 64;
  AnalysisEngine engine(settings, echoTransform);
  CountingStream stream{engine, 0, {}};
  // 30 ms of audio plus one 4096-sample host block.
  stream.push(5760 + 4096);
  SpectralFrame latest;
  std::uint64_t sequence = 0;
  SINESODA_EXPECT_TRUE(waitUntil([&] {
    static_cast<void>(engine.copyLatestFrame(latest, sequence));
    return latest.endSample == stream.pushed;
  }));
  stream.collect();
  SINESODA_EXPECT_EQ(stream.frames.size(), 154U);
  SINESODA_EXPECT_EQ(engine.droppedFrames(), 0U);
  stream.expectConsistent();
}

SINESODA_TEST(AnalysisEngineKeepsFrameGeometry) {
  AnalysisEngine engine(echoSettings(), echoTransform);
  CountingStream stream{engine, 0, {}};
  stream.push(12);
  SINESODA_EXPECT_TRUE(stream.collectUntil(12));
  SINESODA_EXPECT_EQ(stream.frames.size(), 3U);
  for (const auto& frame : stream.frames) {
    SINESODA_EXPECT_EQ(frame.centerFrequencies, std::vector<float>(8, 100.0F));
    SINESODA_EXPECT_EQ(frame.bandwidths, std::vector<float>(8, 10.0F));
    SINESODA_EXPECT_EQ(frame.hopSamples, 4U);
    SINESODA_EXPECT_EQ(frame.sampleRate, 48000.0);
    SINESODA_EXPECT_EQ(frame.analysisWindowSamples, 8U);
  }
}

SINESODA_TEST(AnalysisEngineMixesBothChannelsAtHalfLevel) {
  const std::vector<float> left(8, 0.5F);
  const std::vector<float> right(8, 0.25F);
  const std::vector<double> leftDouble(left.begin(), left.end());
  const std::vector<double> rightDouble(right.begin(), right.end());
  const auto expectLevel = [](float level, const std::function<void(AnalysisEngine&)>& push) {
    AnalysisEngine engine(echoSettings(), echoTransform);
    push(engine);
    SpectralFrame frame;
    SINESODA_EXPECT_TRUE(waitUntil([&] {
      while (engine.tryPopFrame(frame)) {
      }
      return frame.endSample == 8;
    }));
    SINESODA_EXPECT_EQ(frame.magnitudes, std::vector<float>(8, level));
  };
  expectLevel(0.375F, [&](auto& engine) { engine.pushStereo(left.data(), right.data(), 8); });
  expectLevel(0.375F,
              [&](auto& engine) { engine.pushStereo(leftDouble.data(), rightDouble.data(), 8); });
  expectLevel(0.5F, [&](auto& engine) { engine.pushMono(left.data(), 8); });
  expectLevel(0.5F, [&](auto& engine) { engine.pushMono(leftDouble.data(), 8); });
}

SINESODA_TEST(AnalysisEngineOverloadLeavesAGap) {
  Gate gate;
  AnalysisEngine engine(echoSettings(), gate.factory());
  CountingStream stream{engine, 0, {}};
  stream.push(8);
  SINESODA_EXPECT_TRUE(stream.collectUntil(8));

  gate.open = false;
  stream.push(4);
  SINESODA_EXPECT_TRUE(waitUntil([&] { return gate.waiting.load(); }));
  stream.push(40000);
  gate.open = true;
  SINESODA_EXPECT_TRUE(waitUntil([&] {
    stream.collect();
    return engine.queuedAudioSamples() == 0 && engine.droppedSamples() != 0;
  }));
  stream.push(4);
  SINESODA_EXPECT_TRUE(stream.collectUntil(stream.pushed));
  stream.expectConsistent();
  SINESODA_EXPECT_TRUE(engine.droppedSamples() < 40000U);
  // The first frame after the gap must not contain audio from before it.
  bool sawGap = false;
  for (std::size_t index = 1; index < stream.frames.size(); ++index) {
    if (stream.frames[index].endSample - stream.frames[index - 1].endSample >
        engine.droppedSamples()) {
      sawGap = true;
      SINESODA_EXPECT_EQ(stream.frames[index].magnitudes.front(), 0.0F);
    }
  }
  SINESODA_EXPECT_TRUE(sawGap);
}

SINESODA_TEST(AnalysisEngineCountsSamplesThatDidNotFitTheQueue) {
  Gate gate;
  AnalysisEngine engine(echoSettings(), gate.factory());
  CountingStream stream{engine, 0, {}};
  gate.open = false;
  SINESODA_EXPECT_TRUE(waitUntil([&] {
    stream.push(4);
    return gate.waiting.load();
  }));
  stream.push(AnalysisEngine::kAudioQueueCapacity + 10000);
  gate.open = true;
  SINESODA_EXPECT_TRUE(waitUntil([&] { return engine.queuedAudioSamples() == 0; }));
  stream.push(4 - stream.pushed % 4 + 4);
  SINESODA_EXPECT_TRUE(stream.collectUntil(stream.pushed));
  stream.expectConsistent();
}

SINESODA_TEST(AnalysisEngineResumesAfterTheDisplayReopens) {
  AnalysisEngine engine(echoSettings(), echoTransform);
  CountingStream stream{engine, 0, {}};
  stream.push(100);
  SINESODA_EXPECT_TRUE(stream.collectUntil(100));

  engine.setDisplayConsumerActive(false);
  stream.push(1000);
  SINESODA_EXPECT_TRUE(waitUntil([&] { return engine.queuedAudioSamples() == 0; }));
  SINESODA_EXPECT_EQ(engine.queuedFrames(), 0U);

  engine.setDisplayConsumerActive(true);
  stream.push(100);
  SINESODA_EXPECT_TRUE(stream.collectUntil(stream.pushed));
  stream.expectConsistent();
  SINESODA_EXPECT_EQ(engine.droppedSamples(), 0U);
}

SINESODA_TEST(AnalysisEngineKeepsPositionAcrossSettingsChanges) {
  auto settings = echoSettings();
  AnalysisEngine engine(settings, echoTransform);
  CountingStream stream{engine, 0, {}};
  stream.push(100);
  SINESODA_EXPECT_TRUE(stream.collectUntil(100));
  settings.transform = TransformKind::Mel;
  settings.sampleRate = 96000.0;
  engine.requestSettings(settings);
  SINESODA_EXPECT_TRUE(waitUntil([&] {
    stream.push(4);
    stream.collect();
    return stream.frames.back().transform == TransformKind::Mel;
  }));
  SINESODA_EXPECT_EQ(stream.frames.back().sampleRate, 96000.0);
  stream.expectConsistent();
}

SINESODA_TEST(AnalysisEngineAppliesSettingsDuringAutomation) {
  std::atomic<bool> melBuilt{false};
  auto settings = echoSettings();
  AnalysisEngine engine(settings, [&](const AnalysisSettings& requested, const auto* cancel) {
    melBuilt = melBuilt || requested.transform == TransformKind::Mel;
    return echoTransform(requested, cancel);
  });
  CountingStream stream{engine, 0, {}};
  stream.push(4);
  SINESODA_EXPECT_TRUE(stream.collectUntil(4));
  settings.transform = TransformKind::Mel;
  // Changes arrive well within the settling time and never pause.
  const auto start = Clock::now();
  while (!melBuilt && Clock::now() - start < 2s) {
    settings.bandCount = settings.bandCount % 400 + 1;
    engine.requestSettings(settings);
    std::this_thread::sleep_for(2ms);
  }
  SINESODA_EXPECT_TRUE(melBuilt);
  SINESODA_EXPECT_TRUE(Clock::now() - start < 1s);
}

SINESODA_TEST(AnalysisEngineIgnoresSettingsThatChangeNothing) {
  std::atomic<int> builds{0};
  Gate gate;
  const auto settings = echoSettings();
  AnalysisEngine engine(settings, [&](const AnalysisSettings& requested, const auto* cancel) {
    ++builds;
    return gate.factory()(requested, cancel);
  });
  CountingStream stream{engine, 0, {}};
  stream.push(4);
  SINESODA_EXPECT_TRUE(stream.collectUntil(4));

  // Settings that differ only in what the transform does not use.
  auto unused = settings;
  unused.gamma = 20.0;
  if (sinesoda::dsp::canonicalSettings(unused) == sinesoda::dsp::canonicalSettings(settings)) {
    engine.requestSettings(unused);
  }
  // A change that is taken back before the worker gets to see it.
  gate.open = false;
  stream.push(4);
  SINESODA_EXPECT_TRUE(waitUntil([&] { return gate.waiting.load(); }));
  auto other = settings;
  other.window = sinesoda::dsp::WindowKind::Hamming;
  engine.requestSettings(other);
  engine.requestSettings(settings);
  gate.open = true;
  std::this_thread::sleep_for(200ms);
  SINESODA_EXPECT_EQ(builds.load(), 1);

  engine.requestSettings(other);
  SINESODA_EXPECT_TRUE(waitUntil([&] { return builds == 2; }));
}

SINESODA_TEST(AnalysisEnginePassesEverySettingToTheTransform) {
  std::mutex mutex;
  AnalysisSettings built;
  AnalysisEngine engine(echoSettings(), [&](const AnalysisSettings& requested, const auto* cancel) {
    std::scoped_lock lock(mutex);
    built = requested;
    return echoTransform(requested, cancel);
  });
  AnalysisSettings settings;
  settings.transform = TransformKind::Vqt;
  settings.window = sinesoda::dsp::WindowKind::FlatTop;
  settings.sampleRate = 88200.0;
  settings.fftSize = 4096;
  settings.hopSize = 256;
  settings.bandCount = 77;
  settings.minFrequency = 55.0;
  settings.maxFrequency = 12345.0;
  settings.binsPerOctave = 36;
  settings.tuningCents = -17.0;
  settings.qScale = 1.7;
  settings.gamma = 3.5;
  settings.maximumWindowSeconds = 2.5;
  engine.requestSettings(settings);
  SINESODA_EXPECT_TRUE(waitUntil([&] {
    std::scoped_lock lock(mutex);
    return built == settings;
  }));
}

SINESODA_TEST(AnalysisEngineSpacesFramesOfASlowTransform) {
  auto settings = echoSettings();
  // 20 ms per frame needs at least 1600 samples between frames, more than the
  // largest hop that these settings may ask for.
  AnalysisEngine engine(settings, [](const AnalysisSettings& requested, const auto*) {
    return std::make_unique<EchoTransform>(requested, [] { std::this_thread::sleep_for(20ms); });
  });
  CountingStream stream{engine, 0, {}};
  SINESODA_EXPECT_TRUE(waitUntil([&] {
    stream.push(480);
    stream.collect();
    return stream.frames.size() >= 3;
  }));
  stream.expectConsistent();
  const std::size_t hop = stream.frames.front().hopSamples;
  SINESODA_EXPECT_TRUE(hop >= 1600U);
  SINESODA_EXPECT_EQ(hop % settings.hopSize, 0U);
  SINESODA_EXPECT_TRUE(!engine.statusMessage().empty());
}

SINESODA_TEST(AnalysisEngineSpacesFramesWhenTheLoadGrows) {
  std::atomic<bool> slow{false};
  auto settings = echoSettings();
  settings.fftSize = 512;
  settings.hopSize = 4800;
  AnalysisEngine engine(settings, [&](const AnalysisSettings& requested, const auto*) {
    return std::make_unique<EchoTransform>(requested, [&] {
      if (slow) {
        std::this_thread::sleep_for(120ms);
      }
    });
  });
  CountingStream stream{engine, 0, {}};
  stream.push(4800);
  SINESODA_EXPECT_TRUE(stream.collectUntil(4800));
  SINESODA_EXPECT_EQ(stream.frames.back().hopSamples, 4800U);
  slow = true;
  SINESODA_EXPECT_TRUE(waitUntil([&] {
    if (engine.queuedAudioSamples() < 4800) {
      stream.push(4800);
    }
    stream.collect();
    return stream.frames.back().hopSamples > 4800;
  }));
  SINESODA_EXPECT_TRUE(stream.frames.back().hopSamples >= 9600U);
  stream.expectConsistent();
}

SINESODA_TEST(AnalysisEngineRecoversItsRateAfterAnOverload) {
  std::atomic<bool> slow{true};
  auto settings = echoSettings();
  settings.fftSize = 512;
  settings.hopSize = 4800;
  AnalysisEngine engine(settings, [&](const AnalysisSettings& requested, const auto*) {
    return std::make_unique<EchoTransform>(requested, [&] {
      if (slow) {
        std::this_thread::sleep_for(120ms);
      }
    });
  });
  CountingStream stream{engine, 0, {}};
  const auto feedUntil = [&](const std::function<bool(std::size_t)>& reached) {
    return waitUntil([&] {
      if (engine.queuedAudioSamples() < 4800) {
        stream.push(4800);
      }
      stream.collect();
      return !stream.frames.empty() && reached(stream.frames.back().hopSamples);
    });
  };
  SINESODA_EXPECT_TRUE(feedUntil([](std::size_t hop) { return hop >= 9600; }));
  slow = false;
  SINESODA_EXPECT_TRUE(feedUntil([](std::size_t hop) { return hop == 4800; }));
  SINESODA_EXPECT_TRUE(engine.statusMessage().empty());
}

SINESODA_TEST(AnalysisEngineClearsTheErrorOfAnUndoneChange) {
  auto settings = echoSettings();
  AnalysisEngine engine(settings, [](const AnalysisSettings& requested, const auto* cancel) {
    if (requested.transform == TransformKind::Mel) {
      throw std::runtime_error("no such transform");
    }
    return echoTransform(requested, cancel);
  });
  CountingStream stream{engine, 0, {}};
  stream.push(8);
  SINESODA_EXPECT_TRUE(stream.collectUntil(8));
  auto broken = settings;
  broken.transform = TransformKind::Mel;
  engine.requestSettings(broken);
  SINESODA_EXPECT_TRUE(waitUntil([&] { return !engine.statusMessage().empty(); }));
  engine.requestSettings(settings);
  SINESODA_EXPECT_TRUE(waitUntil([&] { return engine.statusMessage().empty(); }));
}

SINESODA_TEST(AnalysisEngineAbandonsKernelsNobodyNeeds) {
  std::atomic<int> slowBuilds{0};
  std::atomic<int> cancelled{0};
  auto settings = echoSettings();
  // Mel stands for a transform that takes 30 s to build.
  const auto factory = [&](const AnalysisSettings& requested, const std::atomic<bool>* cancel) {
    if (requested.transform == TransformKind::Mel) {
      ++slowBuilds;
      const auto start = Clock::now();
      while (Clock::now() - start < 30s) {
        if (*cancel) {
          ++cancelled;
          throw sinesoda::dsp::TransformCancelled();
        }
        std::this_thread::sleep_for(1ms);
      }
    }
    return echoTransform(requested, cancel);
  };
  auto start = Clock::now();
  {
    AnalysisEngine engine(settings, factory);
    CountingStream stream{engine, 0, {}};
    auto slow = settings;
    slow.transform = TransformKind::Mel;
    engine.requestSettings(slow);
    SINESODA_EXPECT_TRUE(waitUntil([&] { return slowBuilds == 1; }));
    settings.transform = TransformKind::Bark;
    engine.requestSettings(settings);
    SINESODA_EXPECT_TRUE(waitUntil([&] {
      stream.push(4);
      stream.collect();
      return !stream.frames.empty() && stream.frames.back().transform == TransformKind::Bark;
    }));

    // Closing the display stops a build and reopening starts it again.
    engine.requestSettings(slow);
    SINESODA_EXPECT_TRUE(waitUntil([&] { return slowBuilds == 2; }));
    engine.requestSettings(slow);  // the same again must not restart it
    std::this_thread::sleep_for(50ms);
    SINESODA_EXPECT_EQ(cancelled.load(), 1);
    engine.setDisplayConsumerActive(false);
    SINESODA_EXPECT_TRUE(waitUntil([&] { return cancelled == 2; }));
    engine.setDisplayConsumerActive(true);
    SINESODA_EXPECT_TRUE(waitUntil([&] { return slowBuilds == 3; }));
  }
  SINESODA_EXPECT_EQ(cancelled.load(), 3);
  SINESODA_EXPECT_TRUE(Clock::now() - start < 25s);
}

SINESODA_TEST(AnalysisEngineReleasesTheTransformWhileTheDisplayIsClosed) {
  const auto token = std::make_shared<int>(0);
  AnalysisEngine engine(echoSettings(), [&](const AnalysisSettings& requested, const auto*) {
    return std::make_unique<EchoTransform>(requested, [copy = token] {});
  });
  SINESODA_EXPECT_TRUE(waitUntil([&] { return token.use_count() > 1; }));
  engine.setDisplayConsumerActive(false);
  SINESODA_EXPECT_TRUE(waitUntil([&] { return token.use_count() == 1; }));
}

SINESODA_TEST(AnalysisEngineRestartsDropCountersWhenTheDisplayOpens) {
  Gate gate;
  AnalysisEngine engine(echoSettings(), gate.factory());
  gate.open = false;
  const auto signal = countingSignal(0, 60000);
  engine.pushMono(signal.data(), signal.size());
  SINESODA_EXPECT_TRUE(waitUntil([&] { return gate.waiting.load(); }));
  engine.pushMono(signal.data(), signal.size());
  gate.open = true;
  SINESODA_EXPECT_TRUE(waitUntil([&] { return engine.queuedAudioSamples() == 0; }));
  SINESODA_EXPECT_TRUE(waitUntil([&] { return engine.droppedFrames() != 0; }));
  SINESODA_EXPECT_TRUE(engine.droppedSamples() != 0);
  engine.setDisplayConsumerActive(false);
  engine.setDisplayConsumerActive(true);
  SINESODA_EXPECT_EQ(engine.droppedSamples(), 0U);
}

SINESODA_TEST(AnalysisEngineSurvivesATransformThatCannotBeBuilt) {
  auto settings = echoSettings();
  AnalysisEngine engine(settings, [](const AnalysisSettings& requested, const auto* cancel) {
    if (requested.transform == TransformKind::Stft) {
      throw std::runtime_error("no such transform");
    }
    return echoTransform(requested, cancel);
  });
  SINESODA_EXPECT_TRUE(waitUntil([&] { return engine.statusMessage() == "no such transform"; }));
  settings.transform = TransformKind::Mel;
  engine.requestSettings(settings);
  CountingStream stream{engine, 0, {}};
  SINESODA_EXPECT_TRUE(waitUntil([&] {
    stream.push(4);
    stream.collect();
    return !stream.frames.empty();
  }));
  stream.expectConsistent();
  SINESODA_EXPECT_TRUE(engine.statusMessage().empty());
}

SINESODA_TEST(AnalysisEngineFlushesDenormalsOnTheWorker) {
  std::atomic<float> half{1.0F};
  AnalysisEngine engine(echoSettings(), [&](const AnalysisSettings& requested, const auto*) {
    volatile float smallest = std::numeric_limits<float>::min();
    half = smallest * 0.5F;
    return std::make_unique<EchoTransform>(requested);
  });
  SINESODA_EXPECT_TRUE(waitUntil([&] { return half != 1.0F; }));
  SINESODA_EXPECT_EQ(half.load(), 0.0F);
}
