#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

#include "FakeTransform.h"
#include "TestSupport.h"
#include "sinesoda/dsp/AnalysisSettings.h"
#include "sinesoda/dsp/SpectralFrame.h"
#include "sinesoda/dsp/StreamingAnalyzer.h"

namespace {

std::vector<float> makeSignal(std::size_t size, double sampleRate) {
  std::vector<float> signal(size);
  constexpr double twoPi = 2.0 * std::numbers::pi_v<double>;
  for (std::size_t index = 0; index < size; ++index) {
    const double time = static_cast<double>(index) / sampleRate;
    signal[index] = static_cast<float>(0.6 * std::sin(twoPi * 440.0 * time) +
                                       0.2 * std::sin(twoPi * 1700.0 * time));
  }
  return signal;
}

sinesoda::dsp::AnalysisSettings echoSettings(std::size_t hop) {
  sinesoda::dsp::AnalysisSettings settings;
  settings.fftSize = 32;
  settings.hopSize = hop;
  return settings;
}

}  // namespace

SINESODA_TEST(StreamingAnalyzerEmitsAtExactHopBoundaries) {
  sinesoda::dsp::AnalysisSettings settings;
  settings.fftSize = 1024;
  settings.hopSize = 256;
  sinesoda::dsp::StreamingAnalyzer analyzer(settings);
  const auto signal = makeSignal(4096, settings.sampleRate);
  std::vector<std::uint64_t> positions;
  analyzer.push(signal, [&](const sinesoda::dsp::SpectralFrame& frame) {
    positions.push_back(frame.endSample);
  });
  SINESODA_EXPECT_EQ(positions.size(), 16U);
  for (std::size_t index = 0; index < positions.size(); ++index) {
    SINESODA_EXPECT_EQ(positions[index], static_cast<std::uint64_t>((index + 1) * 256));
  }
}

SINESODA_TEST(StreamingResultDoesNotDependOnHostBlockSizes) {
  sinesoda::dsp::AnalysisSettings settings;
  settings.fftSize = 2048;
  settings.hopSize = 512;
  const auto signal = makeSignal(8192, settings.sampleRate);

  sinesoda::dsp::StreamingAnalyzer contiguous(settings);
  sinesoda::dsp::SpectralFrame contiguousLast;
  contiguous.push(signal,
                  [&](const sinesoda::dsp::SpectralFrame& frame) { contiguousLast = frame; });

  sinesoda::dsp::StreamingAnalyzer chunked(settings);
  sinesoda::dsp::SpectralFrame chunkedLast;
  constexpr std::size_t chunkPattern[]{1, 17, 64, 511, 3, 1024, 29};
  std::size_t offset = 0;
  std::size_t patternIndex = 0;
  while (offset < signal.size()) {
    const std::size_t count =
        std::min(chunkPattern[patternIndex % std::size(chunkPattern)], signal.size() - offset);
    chunked.push(std::span<const float>(signal).subspan(offset, count),
                 [&](const sinesoda::dsp::SpectralFrame& frame) { chunkedLast = frame; });
    offset += count;
    ++patternIndex;
  }

  SINESODA_EXPECT_EQ(chunkedLast.endSample, contiguousLast.endSample);
  SINESODA_EXPECT_EQ(chunkedLast.magnitudes.size(), contiguousLast.magnitudes.size());
  for (std::size_t index = 0; index < chunkedLast.magnitudes.size(); ++index) {
    SINESODA_EXPECT_NEAR(chunkedLast.magnitudes[index], contiguousLast.magnitudes[index], 1.0e-7);
  }
}

SINESODA_TEST(StreamingAnalyzerPassesTheNewestSamplesInTimeOrder) {
  auto settings = echoSettings(3);
  sinesoda::dsp::StreamingAnalyzer analyzer(settings, sinesoda::test::echoTransform);
  std::vector<sinesoda::dsp::SpectralFrame> frames;
  analyzer.push(sinesoda::test::countingSignal(0, 20),
                [&](const auto& frame) { frames.push_back(frame); });
  SINESODA_EXPECT_EQ(frames.size(), 6U);
  // The signal counts samples, so sample n of the stream has the value n.
  SINESODA_EXPECT_EQ(frames[0].magnitudes, (std::vector<float>{0, 0, 0, 0, 0, 1, 2, 3}));
  SINESODA_EXPECT_EQ(frames[5].magnitudes, (std::vector<float>{11, 12, 13, 14, 15, 16, 17, 18}));
}

SINESODA_TEST(StreamingResetClearsHistoryAndKeepsPosition) {
  sinesoda::dsp::StreamingAnalyzer analyzer(echoSettings(4), sinesoda::test::echoTransform);
  analyzer.push(sinesoda::test::countingSignal(0, 16), [](const auto&) {});
  analyzer.reset();
  SINESODA_EXPECT_EQ(analyzer.samplesProcessed(), 16U);

  sinesoda::dsp::SpectralFrame frame;
  analyzer.push(sinesoda::test::countingSignal(16, 4), [&](const auto& next) { frame = next; });
  SINESODA_EXPECT_EQ(frame.endSample, 20U);
  SINESODA_EXPECT_EQ(frame.magnitudes, (std::vector<float>{0, 0, 0, 0, 17, 18, 19, 20}));
}

SINESODA_TEST(StreamingSkipLeavesAGapOnTheSameGrid) {
  sinesoda::dsp::StreamingAnalyzer analyzer(echoSettings(4), sinesoda::test::echoTransform);
  std::vector<sinesoda::dsp::SpectralFrame> frames;
  const auto keep = [&](const auto& frame) { frames.push_back(frame); };
  analyzer.push(sinesoda::test::countingSignal(0, 8), keep);
  analyzer.skip(10);
  analyzer.push(sinesoda::test::countingSignal(18, 6), keep);
  SINESODA_EXPECT_EQ(frames.size(), 4U);
  SINESODA_EXPECT_EQ(frames[1].endSample, 8U);
  SINESODA_EXPECT_EQ(frames[2].endSample, 20U);
  SINESODA_EXPECT_EQ(frames[2].magnitudes, (std::vector<float>{0, 0, 0, 0, 0, 0, 19, 20}));
  SINESODA_EXPECT_EQ(frames[3].endSample, 24U);
}

SINESODA_TEST(StreamingReconfigurationKeepsPosition) {
  auto settings = echoSettings(4);
  sinesoda::dsp::StreamingAnalyzer analyzer(settings, sinesoda::test::echoTransform);
  analyzer.push(sinesoda::test::countingSignal(0, 8), [](const auto&) {});
  settings.sampleRate = 96000.0;
  settings.hopSize = 2;
  analyzer.configure(settings);
  sinesoda::dsp::SpectralFrame frame;
  analyzer.push(sinesoda::test::countingSignal(8, 2), [&](const auto& next) { frame = next; });
  SINESODA_EXPECT_EQ(frame.endSample, 10U);
  SINESODA_EXPECT_EQ(frame.hopSamples, 2U);
  SINESODA_EXPECT_EQ(frame.sampleRate, 96000.0);
}

SINESODA_TEST(StreamingFrameIntervalMayExceedTheLargestHop) {
  sinesoda::dsp::StreamingAnalyzer analyzer(echoSettings(4), sinesoda::test::echoTransform);
  analyzer.setFrameInterval(2000);
  std::vector<sinesoda::dsp::SpectralFrame> frames;
  analyzer.push(sinesoda::test::countingSignal(0, 5000),
                [&](const auto& frame) { frames.push_back(frame); });
  SINESODA_EXPECT_EQ(frames.size(), 2U);
  SINESODA_EXPECT_EQ(frames[1].endSample, 4000U);
  SINESODA_EXPECT_EQ(frames[1].hopSamples, 2000U);
}
