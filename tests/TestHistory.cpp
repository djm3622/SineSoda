#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "TestSupport.h"
#include "sinesoda/ui/SpectrogramHistory.h"
#include "sinesoda/ui/SpectrogramRaster.h"

namespace {

using sinesoda::ui::SpectrogramHistory;

sinesoda::dsp::SpectralFrame makeFrame(std::uint64_t endSample, float magnitude = 0.1F) {
  sinesoda::dsp::SpectralFrame frame;
  frame.endSample = endSample;
  frame.hopSamples = 100;
  frame.sampleRate = 1000.0;
  frame.centerFrequencies = {100.0F, 200.0F, 300.0F, 400.0F};
  frame.magnitudes.assign(4, magnitude);
  return frame;
}

std::size_t gapCount(const SpectrogramHistory& history) {
  return static_cast<std::size_t>(
      std::count_if(history.columns().begin(), history.columns().end(),
                    [](const auto& column) { return column.decibels.empty(); }));
}

sinesoda::ui::RasterStyle testStyle() {
  sinesoda::ui::RasterStyle style;
  for (std::size_t index = 0; index < style.palette.size(); ++index) {
    style.palette[index] = static_cast<std::uint32_t>(index);
  }
  style.background = 5000;
  style.floorDb = -100.0F;
  style.ceilingDb = 0.0F;
  return style;
}

constexpr std::array kPositions{0.125F, 0.375F, 0.625F, 0.875F};

}  // namespace

SINESODA_TEST(HistoryStoresLevelsAndTrimsTheOldestColumns) {
  SpectrogramHistory history;
  for (std::uint64_t index = 1; index <= 10; ++index) {
    history.append(makeFrame(index * 100), 8);
  }
  SINESODA_EXPECT_EQ(history.columns().size(), 8U);
  SINESODA_EXPECT_EQ(history.columns().front().endSample, 300U);
  SINESODA_EXPECT_EQ(history.columns().back().endSample, 1000U);
  SINESODA_EXPECT_NEAR(history.columns().back().decibels[2], -20.0F, 1.0e-4);
  SINESODA_EXPECT_NEAR(history.secondsPerColumn(), 0.1, 1.0e-12);
  SINESODA_EXPECT_EQ(history.totalColumns(), 10U);
  SINESODA_EXPECT_EQ(gapCount(history), 0U);
}

SINESODA_TEST(HistoryClearsOnlyWhenItsAxesChange) {
  SpectrogramHistory history;
  history.append(makeFrame(100), 50);
  history.append(makeFrame(200), 50);
  std::uint64_t generation = history.generation();

  auto frame = makeFrame(300);
  frame.analysisWindowSamples = 4096;
  frame.bandwidths.assign(4, 3.0F);
  history.append(frame, 50);
  SINESODA_EXPECT_EQ(history.columns().size(), 3U);
  SINESODA_EXPECT_EQ(history.generation(), generation);

  const auto expectCleared = [&](const sinesoda::dsp::SpectralFrame& changed) {
    history.append(changed, 50);
    SINESODA_EXPECT_EQ(history.columns().size(), 1U);
    SINESODA_EXPECT_TRUE(history.generation() != generation);
    generation = history.generation();
  };
  frame.centerFrequencies[1] = 210.0F;  // same count, same ends
  expectCleared(frame);
  SINESODA_EXPECT_TRUE(history.centerFrequencies() == frame.centerFrequencies);
  frame.transform = sinesoda::dsp::TransformKind::Mel;
  expectCleared(frame);
  SINESODA_EXPECT_TRUE(history.transform() == sinesoda::dsp::TransformKind::Mel);
  frame.hopSamples = 50;
  expectCleared(frame);
  frame.sampleRate = 2000.0;
  expectCleared(frame);
  SINESODA_EXPECT_NEAR(history.secondsPerColumn(), 0.025, 1.0e-12);
}

SINESODA_TEST(HistoryShowsSkippedTimeAsGaps) {
  SpectrogramHistory history;
  history.append(makeFrame(1000), 50);
  history.append(makeFrame(1430), 50);  // 4.3 hops later
  SINESODA_EXPECT_EQ(history.columns().size(), 5U);
  SINESODA_EXPECT_EQ(gapCount(history), 3U);
  SINESODA_EXPECT_TRUE(!history.columns().front().decibels.empty());
  SINESODA_EXPECT_TRUE(!history.columns().back().decibels.empty());
  SINESODA_EXPECT_EQ(history.columns()[1].endSample, 1100U);
  SINESODA_EXPECT_EQ(history.columns()[3].endSample, 1300U);
  SINESODA_EXPECT_EQ(history.totalColumns(), 5U);

  history.append(makeFrame(1'000'000'000'000U), 50);
  SINESODA_EXPECT_EQ(history.columns().size(), 50U);
  SINESODA_EXPECT_EQ(gapCount(history), 49U);
  SINESODA_EXPECT_EQ(history.totalColumns(), 56U);
}

SINESODA_TEST(HistoryTimeDoesNotDriftOverManyUnevenGaps) {
  SpectrogramHistory history;
  std::uint64_t sample = 100;
  history.append(makeFrame(sample), 1024);
  for (int index = 0; index < 400; ++index) {
    sample += index % 2 == 0 ? 140 : 100;
    history.append(makeFrame(sample), 1024);
  }
  const double trueSeconds = static_cast<double>(sample - 100) / 1000.0;
  const double drawnSeconds =
      static_cast<double>(history.columns().size() - 1) * history.secondsPerColumn();
  SINESODA_EXPECT_NEAR(drawnSeconds, trueSeconds, 0.051);
}

SINESODA_TEST(HistoryKeepsGoingWhenTimeStepsBack) {
  SpectrogramHistory history;
  history.append(makeFrame(5000), 50);
  history.append(makeFrame(100), 50);
  history.append(makeFrame(200), 50);
  SINESODA_EXPECT_EQ(history.columns().size(), 3U);
  SINESODA_EXPECT_EQ(gapCount(history), 0U);
}

SINESODA_TEST(HistoryAndRasterSurviveNonFiniteLevels) {
  constexpr float infinity = std::numeric_limits<float>::infinity();
  constexpr float nan = std::numeric_limits<float>::quiet_NaN();
  SpectrogramHistory history;
  auto frame = makeFrame(100);
  frame.magnitudes = {nan, infinity, -infinity, 0.0F};
  history.append(frame, 4);
  for (const float decibels : history.columns().back().decibels) {
    SINESODA_EXPECT_TRUE(std::isfinite(decibels));
  }

  const auto style = testStyle();
  SINESODA_EXPECT_EQ(style.color(nan), 0U);
  SINESODA_EXPECT_EQ(style.color(-infinity), 0U);
  SINESODA_EXPECT_EQ(style.color(infinity), 1023U);
  SINESODA_EXPECT_EQ(style.color(-100.0F), 0U);
  SINESODA_EXPECT_EQ(style.color(-50.0F), 512U);
  SINESODA_EXPECT_EQ(style.color(0.0F), 1023U);
}

SINESODA_TEST(RasterPutsTheNewestColumnRightAndLowBandsAtTheBottom) {
  SpectrogramHistory history;
  auto frame = makeFrame(100, 0.0F);
  frame.magnitudes[0] = 1.0F;
  history.append(frame, 8);
  history.append(makeFrame(300, 0.0F), 8);

  sinesoda::ui::SpectrogramRaster raster;
  raster.reset({4, 4}, kPositions, testStyle());
  SINESODA_EXPECT_TRUE(raster.update(history));
  const std::vector<std::uint32_t> expected{
      5000, 0,    5000, 0,  //
      5000, 0,    5000, 0,  //
      5000, 0,    5000, 0,  //
      5000, 1023, 5000, 0,
  };
  SINESODA_EXPECT_TRUE(raster.pixels() == expected);
  SINESODA_EXPECT_TRUE(!raster.update(history));
}

SINESODA_TEST(ScrolledRasterMatchesACompleteRedraw) {
  constexpr sinesoda::ui::RasterDimensions dimensions{50, 9};
  SpectrogramHistory history;
  sinesoda::ui::SpectrogramRaster scrolled;
  scrolled.reset(dimensions, kPositions, testStyle());
  std::uint64_t sample = 0;
  std::uint32_t random = 1;
  for (int tick = 0; tick < 200; ++tick) {
    for (int count = tick % 40; count >= 0; count -= 7) {
      random = random * 1664525U + 1013904223U;
      sample += (random >> 16U) % 9U == 0U ? 100U * ((random >> 20U) % 70U + 1U) : 100U;
      auto frame = makeFrame(sample);
      for (float& magnitude : frame.magnitudes) {
        random = random * 1664525U + 1013904223U;
        magnitude = static_cast<float>(random >> 16U) / 65536.0F;
      }
      history.append(frame, 64);
    }
    scrolled.update(history);

    sinesoda::ui::SpectrogramRaster complete;
    complete.reset(dimensions, kPositions, testStyle());
    complete.update(history);
    SINESODA_EXPECT_TRUE(scrolled.pixels() == complete.pixels());
  }
}
