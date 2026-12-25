#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "TestSupport.h"
#include "sinesoda/ui/AxisLayout.h"
#include "sinesoda/ui/SpectrogramRaster.h"

SINESODA_TEST(TimeAxisTickSpacingTracksAnalyzerSpeed) {
  struct Expectation {
    std::size_t hopSamples;
    double tickSeconds;
  };
  constexpr std::array expectations{
      Expectation{1024, 2.0},
      Expectation{512, 1.0},
      Expectation{256, 0.5},
      Expectation{128, 0.25},
  };

  for (const auto& expectation : expectations) {
    const auto scale = sinesoda::ui::makeTimeAxisScale(48000.0, expectation.hopSamples);
    SINESODA_EXPECT_NEAR(scale.secondsPerColumn,
                         static_cast<double>(expectation.hopSamples) / 48000.0, 1.0e-12);
    SINESODA_EXPECT_NEAR(scale.majorTickSeconds, expectation.tickSeconds, 1.0e-12);
    SINESODA_EXPECT_NEAR(scale.majorTickSeconds / scale.secondsPerColumn, 93.75, 1.0e-12);
  }
}

SINESODA_TEST(TimeAxisUsesReadableNiceNumberIntervals) {
  SINESODA_EXPECT_NEAR(sinesoda::ui::chooseTimeTickSeconds(0.021), 0.025, 1.0e-12);
  SINESODA_EXPECT_NEAR(sinesoda::ui::chooseTimeTickSeconds(0.28), 0.5, 1.0e-12);
  SINESODA_EXPECT_NEAR(sinesoda::ui::chooseTimeTickSeconds(2.1), 2.5, 1.0e-12);
  SINESODA_EXPECT_NEAR(sinesoda::ui::chooseTimeTickSeconds(6.0), 10.0, 1.0e-12);
}

SINESODA_TEST(TimeAxisRemainsReadableAcrossQASampleRatesAndSpeeds) {
  constexpr std::array sampleRates{22050.0, 32000.0,  44100.0,  48000.0, 88200.0,
                                   96000.0, 176400.0, 192000.0, 384000.0};
  constexpr std::array<std::size_t, 4> hopSamples{1024, 512, 256, 128};

  for (const double sampleRate : sampleRates) {
    for (const std::size_t hop : hopSamples) {
      const auto scale = sinesoda::ui::makeTimeAxisScale(sampleRate, hop);
      const double majorTickPixels = scale.majorTickSeconds / scale.secondsPerColumn;
      SINESODA_EXPECT_TRUE(std::isfinite(majorTickPixels));
      SINESODA_EXPECT_TRUE(majorTickPixels >= 90.0);
      SINESODA_EXPECT_TRUE(majorTickPixels <= 180.0);
    }
  }
}

SINESODA_TEST(TimeAxisFallsBackForInvalidHostValues) {
  const auto scale = sinesoda::ui::makeTimeAxisScale(0.0, 0);
  SINESODA_EXPECT_NEAR(scale.secondsPerColumn, 0.01, 1.0e-12);
  SINESODA_EXPECT_NEAR(scale.majorTickSeconds, 1.0, 1.0e-12);
}

SINESODA_TEST(LogFrequencyViewportFitsTheCompletePianoRange) {
  const auto viewport = sinesoda::ui::makeFrequencyViewport(20.0, 20000.0, 180.0, true, 90.0);
  SINESODA_EXPECT_NEAR(viewport.lowHertz, 20.0, 1.0e-12);
  SINESODA_EXPECT_NEAR(viewport.highHertz, 20000.0, 1.0e-9);
  SINESODA_EXPECT_TRUE(!viewport.scrollable);
}

SINESODA_TEST(ScrollableFrequencyViewportKeepsPianoKeysReadableAndClamped) {
  const auto centered = sinesoda::ui::makeFrequencyViewport(20.0, 20000.0, 180.0, false);
  SINESODA_EXPECT_NEAR(centered.visibleMidiNotes, 30.0, 1.0e-12);
  SINESODA_EXPECT_TRUE(centered.scrollable);

  const auto highest = sinesoda::ui::makeFrequencyViewport(20.0, 20000.0, 180.0, false, 1000.0);
  SINESODA_EXPECT_NEAR(highest.highHertz, 20000.0, 1.0e-8);
  SINESODA_EXPECT_TRUE(highest.lowHertz > 20.0);

  const auto lowest = sinesoda::ui::makeFrequencyViewport(20.0, 20000.0, 180.0, false, -1000.0);
  SINESODA_EXPECT_NEAR(lowest.lowHertz, 20.0, 1.0e-10);
  SINESODA_EXPECT_TRUE(lowest.highHertz < 20000.0);
}

SINESODA_TEST(RasterGeometryRemainsAlignedWhenTheDisplayExceedsTheTextureCap) {
  const auto dimensions = sinesoda::ui::makeRasterDimensions(1600.0F, 900.0F);
  SINESODA_EXPECT_EQ(dimensions.width, 1024);
  SINESODA_EXPECT_EQ(dimensions.height, 720);
  SINESODA_EXPECT_NEAR(sinesoda::ui::rasterSecondsPerDisplayPixel(0.02, 1600.0F, 1024), 0.0128,
                       1.0e-12);
  SINESODA_EXPECT_EQ(sinesoda::ui::rasterColumnAge(800.0F, 0.0F, 1600.0F, 1024), 511U);
}

SINESODA_TEST(MidiNotesAreAnchoredAtConcertPitch) {
  SINESODA_EXPECT_NEAR(sinesoda::ui::midiNoteFromHertz(440.0), 69.0, 1.0e-12);
  SINESODA_EXPECT_NEAR(sinesoda::ui::midiNoteFromHertz(261.6255653), 60.0, 1.0e-6);
  SINESODA_EXPECT_NEAR(sinesoda::ui::hertzFromMidiNote(57.0), 220.0, 1.0e-9);
}

SINESODA_TEST(TimeLabelsKeepTheDecimalsTheyNeed) {
  using sinesoda::ui::formatSeconds;
  SINESODA_EXPECT_EQ(formatSeconds(12.5), "12.5 s");
  SINESODA_EXPECT_EQ(formatSeconds(17.5), "17.5 s");
  SINESODA_EXPECT_EQ(formatSeconds(1.25), "1.25 s");
  SINESODA_EXPECT_EQ(formatSeconds(20.0), "20 s");
  SINESODA_EXPECT_EQ(formatSeconds(100.0), "100 s");
  SINESODA_EXPECT_EQ(formatSeconds(0.5), "500 ms");
  SINESODA_EXPECT_EQ(formatSeconds(0.0125), "12.5 ms");
  SINESODA_EXPECT_EQ(formatSeconds(0.99999), "1 s");

  // Every tick a ruler can choose must read back as the value it stands for.
  for (const double minimum : {0.02, 0.08, 0.3, 0.7, 1.6, 2.1, 4.0, 7.0, 15.0, 22.0}) {
    const double tick = sinesoda::ui::chooseTimeTickSeconds(minimum);
    for (int index = 1; index <= 9; ++index) {
      const std::string label = formatSeconds(tick * index);
      const double unit = label.ends_with(" ms") ? 0.001 : 1.0;
      SINESODA_EXPECT_NEAR(std::stod(label) * unit, tick * index, 1.0e-9);
    }
  }
}

SINESODA_TEST(DropWarningsExpireAfterTheLastIncrease) {
  sinesoda::ui::RecentDrops drops(100);  // counted before this editor opened
  drops.update(100, 1000.0);
  SINESODA_EXPECT_EQ(drops.amount(1000.0), 0U);
  drops.update(130, 1001.0);
  SINESODA_EXPECT_EQ(drops.amount(1001.0), 30U);
  drops.update(150, 1003.0);
  SINESODA_EXPECT_EQ(drops.amount(1005.9), 50U);
  drops.update(150, 1006.1);
  SINESODA_EXPECT_EQ(drops.amount(1006.1), 0U);
  drops.update(151, 1010.0);
  SINESODA_EXPECT_EQ(drops.amount(1010.0), 1U);

  // The engine starts again from zero when the display is reactivated.
  drops.update(0, 1020.0);
  SINESODA_EXPECT_EQ(drops.amount(1020.0), 0U);
  drops.update(5, 1021.0);
  SINESODA_EXPECT_EQ(drops.amount(1021.0), 5U);
  drops.update(3, 1030.0);  // restarted and counted again between two looks
  SINESODA_EXPECT_EQ(drops.amount(1030.0), 3U);
}

SINESODA_TEST(HoverFindsTheColumnAndRowUnderThePointer) {
  using namespace sinesoda::ui;
  SINESODA_EXPECT_EQ(rasterColumnAge(1200.0F, 0.0F, 1600.0F, 1024), 255U);
  // One raster column per pixel: whole mouse coordinates sit on a column's left edge.
  for (int column = 0; column < 100; ++column) {
    const float left = 20.0F + static_cast<float>(column);
    SINESODA_EXPECT_EQ(rasterColumnAge(left, 20.0F, 120.0F, 100),
                       static_cast<std::size_t>(99 - column));
    SINESODA_EXPECT_EQ(rasterColumnAge(left + 0.5F, 20.0F, 120.0F, 100),
                       static_cast<std::size_t>(99 - column));
    SINESODA_EXPECT_EQ(rasterPixelAt(left, 20.0F, 120.0F, 100), static_cast<std::size_t>(column));
  }
  SINESODA_EXPECT_EQ(rasterColumnAge(120.0F, 20.0F, 120.0F, 100), 0U);
  SINESODA_EXPECT_EQ(rasterPixelAt(120.0F, 20.0F, 120.0F, 100), 99U);
  SINESODA_EXPECT_EQ(rasterPixelAt(0.0F, 20.0F, 120.0F, 100), 0U);
}

SINESODA_TEST(SpectrogramRowsInterpolateWhereBandsAreSparse) {
  constexpr std::array normalizedBands{0.0F, 0.5F, 1.0F};
  constexpr std::array decibels{-100.0F, -50.0F, 0.0F};
  std::array<sinesoda::ui::RowBands, 5> rows{};
  sinesoda::ui::makeRowBands(normalizedBands, rows);

  // Rows holding a band show it exactly; the others blend at their centre.
  constexpr std::array expected{0.0F, -30.0F, -50.0F, -70.0F, -100.0F};
  constexpr std::array<std::size_t, 5> nearest{2, 1, 1, 1, 0};
  for (std::size_t row = 0; row < rows.size(); ++row) {
    const auto reading = sinesoda::ui::readRow(decibels, rows[row]);
    SINESODA_EXPECT_NEAR(reading.decibels, expected[row], 1.0e-5);
    SINESODA_EXPECT_EQ(reading.band, nearest[row]);
  }
}

SINESODA_TEST(EveryBandPeakReachesARowInEveryDisplayScale) {
  using namespace sinesoda::ui;
  std::vector<float> centers;  // STFT 8192 at 44.1 kHz
  for (int bin = 4; bin < 3716; ++bin) {
    centers.push_back(static_cast<float>(bin) * 44100.0F / 8192.0F);
  }
  for (const auto scale : {DisplayScale::Native, DisplayScale::Logarithmic, DisplayScale::Linear}) {
    for (const int height : {120, 416, 720}) {
      for (const double centerNote : {30.0, 90.0, 130.0}) {
        const FrequencyAxis axis{
            scale, false,
            makeFrequencyViewport(centers.front(), centers.back(), height,
                                  scale == DisplayScale::Logarithmic, centerNote),
            centers};
        std::vector<float> positions(centers.size());
        for (std::size_t band = 0; band < centers.size(); ++band) {
          positions[band] = axis.bandPosition(band);
          SINESODA_EXPECT_NEAR(positions[band], axis.frequencyPosition(centers[band]), 1.0e-4);
        }
        std::vector<RowBands> rows(static_cast<std::size_t>(height));
        makeRowBands(positions, rows);

        std::vector<float> decibels(centers.size(), -160.0F);
        std::size_t visible = 0;
        for (std::size_t band = 0; band < centers.size(); ++band) {
          if (positions[band] < 0.0F || positions[band] > 1.0F) {
            continue;
          }
          ++visible;
          decibels[band] = -20.0F;
          const float y = (1.0F - positions[band]) * 1000.0F;
          const auto reading = readRow(decibels, rows[rasterPixelAt(y, 0.0F, 1000.0F, height)]);
          SINESODA_EXPECT_NEAR(reading.decibels, -20.0F, 1.0e-6);
          SINESODA_EXPECT_EQ(reading.band, band);
          decibels[band] = -160.0F;
        }
        SINESODA_EXPECT_TRUE(visible > 5);
      }
    }
  }
}

SINESODA_TEST(ChromaRowsPeakAtTheirKeyCentres) {
  using namespace sinesoda::ui;
  std::vector<float> centers(12);
  for (std::size_t note = 0; note < centers.size(); ++note) {
    centers[note] = static_cast<float>(hertzFromMidiNote(60.0 + static_cast<double>(note)));
  }
  const FrequencyAxis axis{DisplayScale::Logarithmic, true, {}, centers};
  std::vector<float> positions(12);
  for (std::size_t note = 0; note < positions.size(); ++note) {
    positions[note] = axis.bandPosition(note);
    SINESODA_EXPECT_NEAR(positions[note], (static_cast<double>(note) + 0.5) / 12.0, 1.0e-6);
  }
  std::vector<RowBands> rows(240);
  makeRowBands(positions, rows);
  const std::vector<float> decibels(12, -10.0F);
  for (std::size_t row = 0; row < rows.size(); ++row) {
    SINESODA_EXPECT_EQ(readRow(decibels, rows[row]).band, 11 - row / 20);
  }
}
