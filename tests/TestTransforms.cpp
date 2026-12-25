#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <numbers>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

#include "TestSupport.h"
#include "sinesoda/dsp/AnalysisSettings.h"
#include "sinesoda/dsp/SpectralFrame.h"
#include "sinesoda/dsp/Transforms.h"

namespace {

std::vector<float> makeSine(double frequency, double sampleRate, std::size_t size,
                            float amplitude = 1.0F) {
  std::vector<float> signal(size);
  constexpr double twoPi = 2.0 * std::numbers::pi_v<double>;
  for (std::size_t index = 0; index < size; ++index) {
    signal[index] =
        amplitude *
        static_cast<float>(std::sin(twoPi * frequency * static_cast<double>(index) / sampleRate));
  }
  return signal;
}

std::size_t maximumIndex(const std::vector<float>& values) {
  return static_cast<std::size_t>(
      std::distance(values.begin(), std::max_element(values.begin(), values.end())));
}

using sinesoda::dsp::AnalysisSettings;
using sinesoda::dsp::SpectralFrame;
using sinesoda::dsp::TransformKind;
using sinesoda::dsp::WindowKind;

constexpr std::array kAllTransforms{TransformKind::Stft,
                                    TransformKind::LogFilterbank,
                                    TransformKind::Mel,
                                    TransformKind::Bark,
                                    TransformKind::Erb,
                                    TransformKind::Cqt,
                                    TransformKind::Vqt,
                                    TransformKind::MorletCwt,
                                    TransformKind::MorseCwt,
                                    TransformKind::Stockwell,
                                    TransformKind::ReassignedStft,
                                    TransformKind::SynchrosqueezedCwt,
                                    TransformKind::Chroma,
                                    TransformKind::HaarWaveletPacket,
                                    TransformKind::SmoothedPseudoWignerVille};
constexpr std::array kAllWindows{WindowKind::Hann, WindowKind::BlackmanHarris, WindowKind::Hamming,
                                 WindowKind::FlatTop, WindowKind::Rectangular};
constexpr std::array kWavelets{TransformKind::MorletCwt, TransformKind::MorseCwt,
                               TransformKind::Stockwell, TransformKind::SynchrosqueezedCwt};
constexpr std::array kFilterbanks{TransformKind::LogFilterbank, TransformKind::Mel,
                                  TransformKind::Bark, TransformKind::Erb};

AnalysisSettings settingsFor(TransformKind kind) {
  AnalysisSettings settings;
  settings.transform = kind;
  return settings;
}

double noteFrequency(double midiNote) { return 440.0 * std::exp2((midiNote - 69.0) / 12.0); }

double decibels(double amplitude) { return 20.0 * std::log10(std::max(amplitude, 1.0e-12)); }

SpectralFrame analyzeSignal(sinesoda::dsp::IFrameTransform& transform,
                            const std::vector<float>& signal) {
  SpectralFrame frame;
  transform.analyze(signal, frame);
  return frame;
}

// Full-scale sine at an arbitrary phase.
SpectralFrame analyzeTone(sinesoda::dsp::IFrameTransform& transform, double frequency,
                          double sampleRate, double phase = 0.4, double amplitude = 1.0) {
  std::vector<float> signal(transform.requiredSamples());
  const double step = 2.0 * std::numbers::pi_v<double> * frequency / sampleRate;
  for (std::size_t index = 0; index < signal.size(); ++index) {
    signal[index] =
        static_cast<float>(amplitude * std::sin(step * static_cast<double>(index) + phase));
  }
  return analyzeSignal(transform, signal);
}

SpectralFrame analyzeTone(const AnalysisSettings& settings, double frequency) {
  return analyzeTone(*sinesoda::dsp::makeTransform(settings), frequency, settings.sampleRate);
}

std::size_t nearestRow(const SpectralFrame& frame, double frequency) {
  std::size_t best = 0;
  for (std::size_t row = 1; row < frame.centerFrequencies.size(); ++row) {
    if (std::abs(std::log(static_cast<double>(frame.centerFrequencies[row]) / frequency)) <
        std::abs(std::log(static_cast<double>(frame.centerFrequencies[best]) / frequency))) {
      best = row;
    }
  }
  return best;
}

std::ptrdiff_t rowsAbove(const SpectralFrame& frame, double level) {
  const double peak = *std::max_element(frame.magnitudes.begin(), frame.magnitudes.end());
  return std::count_if(frame.magnitudes.begin(), frame.magnitudes.end(),
                       [&](float value) { return static_cast<double>(value) > level * peak; });
}

// Reports which case failed, for expectations inside loops.
void expect(bool condition, const std::string& what, int line) {
  if (!condition) {
    sinesoda::test::fail("reference check", __FILE__, line, what);
  }
}

std::string describe(const AnalysisSettings& settings, double value) {
  return std::string(sinesoda::dsp::transformName(settings.transform)) + ", " +
         std::string(sinesoda::dsp::windowName(settings.window)) + ", FFT " +
         std::to_string(settings.fftSize) + ", Q " + std::to_string(settings.qScale) + ": " +
         std::to_string(value);
}

}  // namespace

SINESODA_TEST(StftFindsBinCenteredSineWithCalibratedAmplitude) {
  sinesoda::dsp::AnalysisSettings settings;
  settings.fftSize = 4096;
  settings.hopSize = settings.fftSize;
  const std::size_t targetBin = 85;
  const double frequency =
      static_cast<double>(targetBin) * settings.sampleRate / static_cast<double>(settings.fftSize);
  const auto signal = makeSine(frequency, settings.sampleRate, settings.fftSize, 0.75F);
  auto transform = sinesoda::dsp::makeTransform(settings);
  sinesoda::dsp::SpectralFrame frame;
  transform->analyze(signal, frame);

  const auto peak = maximumIndex(frame.magnitudes);
  SINESODA_EXPECT_NEAR(frame.centerFrequencies[peak], frequency, 1.0e-4);
  SINESODA_EXPECT_NEAR(frame.magnitudes[peak], 0.75, 2.0e-3);
  SINESODA_EXPECT_EQ(frame.centerFrequencies.size(), frame.magnitudes.size());
}

SINESODA_TEST(FilterbanksAreOrderedAndLocalizeTone) {
  constexpr std::array kinds{sinesoda::dsp::TransformKind::LogFilterbank,
                             sinesoda::dsp::TransformKind::Mel, sinesoda::dsp::TransformKind::Bark,
                             sinesoda::dsp::TransformKind::Erb};
  for (const auto kind : kinds) {
    sinesoda::dsp::AnalysisSettings settings;
    settings.transform = kind;
    settings.fftSize = 4096;
    settings.bandCount = 64;
    auto transform = sinesoda::dsp::makeTransform(settings);
    const auto signal = makeSine(1000.0, settings.sampleRate, settings.fftSize);
    sinesoda::dsp::SpectralFrame frame;
    transform->analyze(signal, frame);

    SINESODA_EXPECT_EQ(frame.magnitudes.size(), settings.bandCount);
    SINESODA_EXPECT_TRUE(
        std::is_sorted(frame.centerFrequencies.begin(), frame.centerFrequencies.end()));
    const auto peak = maximumIndex(frame.magnitudes);
    const double error = std::abs(static_cast<double>(frame.centerFrequencies[peak]) - 1000.0);
    SINESODA_EXPECT_TRUE(error <= static_cast<double>(frame.bandwidths[peak]) * 1.5);
  }
}

SINESODA_TEST(CqtFindsA4AndPreservesSineAmplitude) {
  sinesoda::dsp::AnalysisSettings settings;
  settings.transform = sinesoda::dsp::TransformKind::Cqt;
  settings.minFrequency = 55.0;
  settings.maxFrequency = 1760.0;
  settings.binsPerOctave = 12;
  settings.bandCount = 61;
  auto transform = sinesoda::dsp::makeTransform(settings);
  const auto signal = makeSine(440.0, settings.sampleRate, transform->requiredSamples(), 0.5F);
  sinesoda::dsp::SpectralFrame frame;
  transform->analyze(signal, frame);

  const auto peak = maximumIndex(frame.magnitudes);
  SINESODA_EXPECT_NEAR(frame.centerFrequencies[peak], 440.0, 1.0e-3);
  SINESODA_EXPECT_NEAR(frame.magnitudes[peak], 0.5, 2.0e-3);
}

SINESODA_TEST(VqtGammaShortensTheLongestAnalysisWindow) {
  sinesoda::dsp::AnalysisSettings cqtSettings;
  cqtSettings.transform = sinesoda::dsp::TransformKind::Cqt;
  cqtSettings.minFrequency = 55.0;
  cqtSettings.maxFrequency = 1760.0;
  cqtSettings.bandCount = 61;
  const auto cqt = sinesoda::dsp::makeTransform(cqtSettings);

  auto vqtSettings = cqtSettings;
  vqtSettings.transform = sinesoda::dsp::TransformKind::Vqt;
  vqtSettings.gamma = 20.0;
  const auto vqt = sinesoda::dsp::makeTransform(vqtSettings);
  SINESODA_EXPECT_TRUE(vqt->requiredSamples() < cqt->requiredSamples());
}

SINESODA_TEST(AnalyticWaveletFamiliesLocalizeAStationaryTone) {
  constexpr std::array kinds{
      sinesoda::dsp::TransformKind::MorletCwt,
      sinesoda::dsp::TransformKind::MorseCwt,
      sinesoda::dsp::TransformKind::Stockwell,
      sinesoda::dsp::TransformKind::SynchrosqueezedCwt,
  };
  for (const auto kind : kinds) {
    sinesoda::dsp::AnalysisSettings settings;
    settings.transform = kind;
    settings.fftSize = 4096;
    settings.minFrequency = 110.0;
    settings.maxFrequency = 3520.0;
    settings.binsPerOctave = 24;
    settings.bandCount = 128;
    const auto transform = sinesoda::dsp::makeTransform(settings);
    const auto signal = makeSine(880.0, settings.sampleRate, transform->requiredSamples(), 0.6F);
    sinesoda::dsp::SpectralFrame frame;
    transform->analyze(signal, frame);

    const auto peak = maximumIndex(frame.magnitudes);
    SINESODA_EXPECT_TRUE(!frame.magnitudes.empty());
    if (std::abs(frame.centerFrequencies[peak] - 880.0F) > 30.0F) {
      sinesoda::test::fail("wavelet peak near 880 Hz", __FILE__, __LINE__,
                           std::string(sinesoda::dsp::transformName(kind)));
    }
    SINESODA_EXPECT_TRUE(frame.magnitudes[peak] > 0.35F);
    SINESODA_EXPECT_EQ(frame.transform, kind);
  }
}

SINESODA_TEST(ReassignedStftProducesFiniteFrequencyAndTimeCoordinates) {
  sinesoda::dsp::AnalysisSettings settings;
  settings.transform = sinesoda::dsp::TransformKind::ReassignedStft;
  settings.fftSize = 4096;
  settings.minFrequency = 100.0;
  settings.maxFrequency = 4000.0;
  const auto transform = sinesoda::dsp::makeTransform(settings);
  const auto signal = makeSine(997.0, settings.sampleRate, settings.fftSize, 0.7F);
  sinesoda::dsp::SpectralFrame frame;
  transform->analyze(signal, frame);

  const auto peak = maximumIndex(frame.magnitudes);
  const double binWidth = settings.sampleRate / static_cast<double>(settings.fftSize);
  SINESODA_EXPECT_NEAR(frame.centerFrequencies[peak], 997.0, binWidth * 1.1);
  SINESODA_EXPECT_EQ(frame.timeOffsetsSeconds.size(), frame.magnitudes.size());
  SINESODA_EXPECT_TRUE(std::isfinite(frame.timeOffsetsSeconds[peak]));
}

SINESODA_TEST(ChromaFindsThePitchClassesOfCMajor) {
  sinesoda::dsp::AnalysisSettings settings;
  settings.transform = sinesoda::dsp::TransformKind::Chroma;
  settings.fftSize = 8192;
  settings.minFrequency = 60.0;
  settings.maxFrequency = 5000.0;
  std::vector<float> signal(settings.fftSize, 0.0F);
  for (const double frequency : {261.625565, 329.627557, 391.995436}) {
    const auto tone = makeSine(frequency, settings.sampleRate, settings.fftSize, 0.3F);
    for (std::size_t index = 0; index < signal.size(); ++index) {
      signal[index] += tone[index];
    }
  }
  const auto transform = sinesoda::dsp::makeTransform(settings);
  sinesoda::dsp::SpectralFrame frame;
  transform->analyze(signal, frame);

  SINESODA_EXPECT_EQ(frame.magnitudes.size(), 12U);
  SINESODA_EXPECT_TRUE(frame.magnitudes[0] > frame.magnitudes[1]);  // C over C#
  SINESODA_EXPECT_TRUE(frame.magnitudes[4] > frame.magnitudes[3]);  // E over D#
  SINESODA_EXPECT_TRUE(frame.magnitudes[7] > frame.magnitudes[6]);  // G over F#
}

SINESODA_TEST(HaarWaveletPacketPreservesSignalEnergy) {
  sinesoda::dsp::AnalysisSettings settings;
  settings.transform = sinesoda::dsp::TransformKind::HaarWaveletPacket;
  settings.fftSize = 1024;
  settings.bandCount = 64;
  settings.minFrequency = 1.0;
  settings.maxFrequency = 24000.0;
  const auto signal = makeSine(1700.0, settings.sampleRate, settings.fftSize, 0.8F);
  const auto transform = sinesoda::dsp::makeTransform(settings);
  sinesoda::dsp::SpectralFrame frame;
  transform->analyze(signal, frame);

  double inputEnergy = 0.0;
  for (const float sample : signal) {
    inputEnergy += static_cast<double>(sample) * sample;
  }
  double packetEnergy = 0.0;
  for (const float magnitude : frame.magnitudes) {
    // A row reads A for a sine of amplitude A, whose energy is A^2 / 2 per sample.
    packetEnergy +=
        static_cast<double>(magnitude) * magnitude * 0.5 * static_cast<double>(settings.fftSize);
  }
  SINESODA_EXPECT_NEAR(packetEnergy, inputEnergy, inputEnergy * 2.0e-6);
}

SINESODA_TEST(SmoothedPseudoWignerVilleLocalizesSingleTone) {
  sinesoda::dsp::AnalysisSettings settings;
  settings.transform = sinesoda::dsp::TransformKind::SmoothedPseudoWignerVille;
  settings.fftSize = 2048;
  settings.bandCount = 256;
  settings.minFrequency = 100.0;
  settings.maxFrequency = 6000.0;
  const auto transform = sinesoda::dsp::makeTransform(settings);
  const auto signal = makeSine(1200.0, settings.sampleRate, settings.fftSize, 0.5F);
  sinesoda::dsp::SpectralFrame frame;
  transform->analyze(signal, frame);

  const auto peak = maximumIndex(frame.magnitudes);
  SINESODA_EXPECT_NEAR(frame.centerFrequencies[peak], 1200.0, frame.bandwidths[peak] * 2.0);
  SINESODA_EXPECT_TRUE(frame.magnitudes[peak] > 0.05F);
}

SINESODA_TEST(EveryNotePeaksAtItsRowAtFullScale) {
  constexpr std::array kinds{TransformKind::Cqt,       TransformKind::Vqt,
                             TransformKind::MorletCwt, TransformKind::MorseCwt,
                             TransformKind::Stockwell, TransformKind::SynchrosqueezedCwt};
  for (const auto kind : kinds) {
    for (const std::size_t fftSize : {1024U, 2048U, 4096U, 8192U}) {
      auto settings = settingsFor(kind);
      const bool constantQ = kind == TransformKind::Cqt || kind == TransformKind::Vqt;
      if (constantQ && fftSize != 2048) {
        continue;
      }
      settings.fftSize = fftSize;
      settings.minFrequency = 60.0;
      const auto transform = sinesoda::dsp::makeTransform(settings);
      for (int note = 36; note <= 108; ++note) {
        const double frequency = noteFrequency(note);
        if (!constantQ && frequency * static_cast<double>(fftSize) / settings.sampleRate < 2.5) {
          continue;  // Fewer than two and a half cycles in the frame.
        }
        for (const double phase : {0.0, 1.0, 2.2}) {
          const auto frame = analyzeTone(*transform, frequency, settings.sampleRate, phase);
          const auto peak = maximumIndex(frame.magnitudes);
          expect(peak == nearestRow(frame, frequency), describe(settings, frequency), __LINE__);
          expect(std::abs(decibels(frame.magnitudes[peak])) < 0.1, describe(settings, frequency),
                 __LINE__);
        }
      }
    }
  }
}

SINESODA_TEST(GeometricRowsFollowTheTunedNoteGrid) {
  AnalysisSettings settings;
  settings.binsPerOctave = 12;
  settings.minFrequency = 55.0;
  settings.maxFrequency = 1760.0;
  settings.bandCount = 1;
  const auto centers = sinesoda::dsp::geometricCenters(settings);
  SINESODA_EXPECT_EQ(centers.size(), 61U);
  for (std::size_t row = 0; row < centers.size(); ++row) {
    SINESODA_EXPECT_NEAR(centers[row], noteFrequency(33.0 + static_cast<double>(row)), 1.0e-6);
  }

  settings.tuningCents = 30.0;
  const auto tuned = sinesoda::dsp::geometricCenters(settings);
  SINESODA_EXPECT_NEAR(tuned.front(), noteFrequency(33.3), 1.0e-6);
  SINESODA_EXPECT_NEAR(tuned.back(), noteFrequency(92.3), 1.0e-6);

  settings.tuningCents = 0.0;
  settings.minFrequency = 450.0;
  settings.maxFrequency = 455.0;
  const auto narrow = sinesoda::dsp::geometricCenters(settings);
  SINESODA_EXPECT_EQ(narrow.size(), 1U);
  SINESODA_EXPECT_NEAR(narrow.front(), 440.0, 1.0e-6);

  settings.minFrequency = 20.0;
  settings.maxFrequency = settings.sampleRate / 2.0;
  settings.tuningCents = 40.0;
  SINESODA_EXPECT_TRUE(sinesoda::dsp::geometricCenters(settings).back() <
                       settings.sampleRate / 2.0);
}

SINESODA_TEST(RowsCoverTheWholeRangeWhateverTheBandCount) {
  for (const auto kind :
       {TransformKind::Cqt, TransformKind::Vqt, TransformKind::MorletCwt, TransformKind::MorseCwt,
        TransformKind::Stockwell, TransformKind::SynchrosqueezedCwt}) {
    for (const int binsPerOctave : {12, 48}) {
      auto settings = settingsFor(kind);
      settings.binsPerOctave = binsPerOctave;
      settings.bandCount = 24;
      settings.minFrequency = 200.0;
      const auto frame = analyzeTone(settings, 440.0);
      const double step = std::exp2(1.0 / binsPerOctave);
      SINESODA_EXPECT_TRUE(frame.centerFrequencies.front() < settings.minFrequency * step);
      SINESODA_EXPECT_TRUE(frame.centerFrequencies.back() > settings.maxFrequency / step);
      const auto expected = sinesoda::dsp::geometricCenters(settings);
      SINESODA_EXPECT_EQ(frame.centerFrequencies.size(), expected.size());
      SINESODA_EXPECT_NEAR(frame.centerFrequencies.front(), expected.front(), 1.0e-3);
    }
  }
}

SINESODA_TEST(TuningMovesRowsAndKeepsTunedNotesAtFullScale) {
  for (const auto kind : {TransformKind::Cqt, TransformKind::Vqt, TransformKind::MorletCwt,
                          TransformKind::SynchrosqueezedCwt}) {
    auto settings = settingsFor(kind);
    settings.binsPerOctave = 12;
    settings.minFrequency = 200.0;
    settings.tuningCents = 40.0;
    const double frequency = noteFrequency(69.4);
    const auto frame = analyzeTone(settings, frequency);
    const auto peak = maximumIndex(frame.magnitudes);
    SINESODA_EXPECT_NEAR(frame.centerFrequencies[peak], frequency, 1.0e-3);
    SINESODA_EXPECT_NEAR(decibels(frame.magnitudes[peak]), 0.0, 0.1);
  }
}

SINESODA_TEST(StftWindowsMatchTheirReferenceLeakage) {
  struct Reference {
    WindowKind window;
    double halfBin;      // dB, tone halfway between two bins
    double twoAndAHalf;  // dB, 2.5 bins away
  };
  // From the closed form of each cosine-sum window.
  constexpr std::array references{Reference{WindowKind::Hann, -1.42, -32.30},
                                  Reference{WindowKind::BlackmanHarris, -0.83, -23.13},
                                  Reference{WindowKind::Hamming, -1.75, -54.91},
                                  Reference{WindowKind::FlatTop, -0.01, -7.98},
                                  Reference{WindowKind::Rectangular, -3.92, -17.90}};
  for (const auto& reference : references) {
    AnalysisSettings settings;
    settings.window = reference.window;
    const double binWidth = settings.sampleRate / static_cast<double>(settings.fftSize);
    const auto frame = analyzeTone(settings, 200.5 * binWidth);
    const auto row = nearestRow(frame, 200.0 * binWidth);
    SINESODA_EXPECT_NEAR(decibels(frame.magnitudes[row]), reference.halfBin, 0.05);
    SINESODA_EXPECT_NEAR(decibels(frame.magnitudes[row - 2]), reference.twoAndAHalf, 0.6);
  }
}

SINESODA_TEST(NarrowRangesStillReturnTheNearestBins) {
  for (const auto kind : {TransformKind::Stft, TransformKind::ReassignedStft}) {
    auto settings = settingsFor(kind);
    settings.fftSize = 1024;
    settings.minFrequency = 445.0;
    settings.maxFrequency = 450.0;
    const auto frame = analyzeTone(settings, 447.0);
    SINESODA_EXPECT_EQ(frame.magnitudes.size(), 2U);
    SINESODA_EXPECT_NEAR(frame.centerFrequencies[0], 421.875, 1.0e-3);
    SINESODA_EXPECT_NEAR(frame.centerFrequencies[1], 468.75, 1.0e-3);
    SINESODA_EXPECT_TRUE(
        decibels(*std::max_element(frame.magnitudes.begin(), frame.magnitudes.end())) > -3.1);
    settings.minFrequency = 1.0;
    settings.maxFrequency = 2.0;
    SINESODA_EXPECT_TRUE(analyzeTone(settings, 47.0).centerFrequencies.front() > 0.0F);
    settings.minFrequency = 23999.0;
    settings.maxFrequency = 23999.5;
    SINESODA_EXPECT_TRUE(!analyzeTone(settings, 1000.0).magnitudes.empty());
  }
}

SINESODA_TEST(FilterbankCentersFollowTheirScale) {
  // Middle of two equal steps between 100 Hz and 10 kHz, computed by hand.
  constexpr std::array<double, 4> expected{1000.0, 2225.75, 1554.64, 1605.17};
  for (std::size_t index = 0; index < kFilterbanks.size(); ++index) {
    auto settings = settingsFor(kFilterbanks[index]);
    settings.minFrequency = 100.0;
    settings.maxFrequency = 10000.0;
    settings.bandCount = 1;
    const auto frame = analyzeTone(settings, 1000.0);
    SINESODA_EXPECT_NEAR(frame.centerFrequencies.front(), expected[index], 0.5);
  }
}

SINESODA_TEST(FilterbanksReadFullScaleInEveryBand) {
  for (const auto kind : kFilterbanks) {
    for (const auto window : kAllWindows) {
      auto settings = settingsFor(kind);
      settings.window = window;
      settings.fftSize = window == WindowKind::Hann ? 2048 : 8192;
      settings.bandCount = 96;
      const auto transform = sinesoda::dsp::makeTransform(settings);
      const auto centers = analyzeTone(*transform, 1000.0, settings.sampleRate).centerFrequencies;
      const double binWidth = settings.sampleRate / static_cast<double>(settings.fftSize);
      for (std::size_t row = 0; row < centers.size(); ++row) {
        const double center = centers[row];
        if (center < (window == WindowKind::Rectangular ? 24.0 : 6.0) * binWidth) {
          continue;  // The tone overlaps its own mirror image below 0 Hz.
        }
        const auto frame = analyzeTone(*transform, center, settings.sampleRate);
        expect(std::abs(decibels(frame.magnitudes[row])) <
                   (window == WindowKind::Rectangular ? 0.5 : 0.1),
               describe(settings, center), __LINE__);
        if (row + 1 < centers.size()) {
          // A tone between two bands never drops more than 3 dB.
          const double between = 0.5 * (center + static_cast<double>(centers[row + 1]));
          const auto middle = analyzeTone(*transform, between, settings.sampleRate);
          const double level =
              decibels(std::max(middle.magnitudes[row], middle.magnitudes[row + 1]));
          expect(level > -3.3 && level < 0.8, describe(settings, between), __LINE__);
        }
      }
    }
  }
}

SINESODA_TEST(FilterbankWeightsAreTriangular) {
  auto settings = settingsFor(TransformKind::Mel);
  settings.fftSize = 8192;
  settings.bandCount = 12;
  const auto transform = sinesoda::dsp::makeTransform(settings);
  const auto centers = analyzeTone(*transform, 1000.0, settings.sampleRate).centerFrequencies;
  const double low = centers[8];
  const double high = centers[9];
  // Power falls linearly from one center to the next.
  for (const double fraction : {0.25, 0.5, 0.75}) {
    const auto frame = analyzeTone(*transform, low + fraction * (high - low), settings.sampleRate);
    SINESODA_EXPECT_NEAR(std::pow(frame.magnitudes[8], 2.0), 1.0 - fraction, 0.02);
    SINESODA_EXPECT_NEAR(std::pow(frame.magnitudes[9], 2.0), fraction, 0.02);
  }
}

SINESODA_TEST(FilterbanksHaveNoHolesAtTheRangeLimitsOrInTheBass) {
  for (const auto kind : kFilterbanks) {
    auto settings = settingsFor(kind);
    settings.bandCount = 24;
    settings.minFrequency = 500.0;
    settings.maxFrequency = 10000.0;
    SINESODA_EXPECT_TRUE(decibels(analyzeTone(settings, 505.0).magnitudes.front()) > -3.1);
    SINESODA_EXPECT_TRUE(decibels(analyzeTone(settings, 9950.0).magnitudes.back()) > -3.1);

    settings.minFrequency = 20.0;
    settings.bandCount = 512;
    const auto transform = sinesoda::dsp::makeTransform(settings);
    for (double note = 34.0; note < 60.0; note += 0.7) {
      const double frequency = noteFrequency(note);
      const auto frame = analyzeTone(*transform, frequency, settings.sampleRate);
      expect(std::abs(decibels(frame.magnitudes[nearestRow(frame, frequency)])) < 0.6,
             describe(settings, frequency), __LINE__);
    }
  }
}

SINESODA_TEST(ConstantQBandwidthFollowsQAndGamma) {
  // One nominal bandwidth away, a Hann window leaves half the amplitude.
  const double nominalQ = 1.0 / (std::exp2(1.0 / 24.0) - 1.0);
  struct Case {
    TransformKind kind;
    double qScale;
    double gamma;
  };
  for (const auto& test :
       {Case{TransformKind::Cqt, 1.0, 50.0}, Case{TransformKind::Cqt, 0.5, 0.0},
        Case{TransformKind::Vqt, 1.0, 0.0}, Case{TransformKind::Vqt, 1.0, 30.0}}) {
    auto settings = settingsFor(test.kind);
    settings.qScale = test.qScale;
    settings.gamma = test.gamma;
    settings.minFrequency = 200.0;
    const double bandwidth =
        880.0 / (nominalQ * test.qScale) + (test.kind == TransformKind::Vqt ? test.gamma : 0.0);
    const auto frame = analyzeTone(settings, 880.0 + bandwidth);
    const auto row = nearestRow(frame, 880.0);
    SINESODA_EXPECT_NEAR(frame.magnitudes[row], 0.5, 0.01);
    SINESODA_EXPECT_NEAR(frame.bandwidths[row], bandwidth, bandwidth * 0.01);
  }
}

SINESODA_TEST(ConstantQKeepsTonesBetweenRowsVisibleAtHighQ) {
  for (const auto window : kAllWindows) {
    for (const double gamma : {0.0, 5.0}) {
      auto settings = settingsFor(TransformKind::Vqt);
      settings.window = window;
      settings.qScale = 4.0;
      settings.gamma = gamma;
      settings.minFrequency = 400.0;
      settings.maxFrequency = 2000.0;
      const auto transform = sinesoda::dsp::makeTransform(settings);
      for (double note = 69.0; note < 71.0; note += 0.05) {
        const auto frame = analyzeTone(*transform, noteFrequency(note), settings.sampleRate);
        const double peak =
            decibels(*std::max_element(frame.magnitudes.begin(), frame.magnitudes.end()));
        expect(peak > -3.2 && peak < 0.1, describe(settings, note), __LINE__);
      }
    }
  }
}

SINESODA_TEST(ConstantQReadsTheNewestSamples) {
  auto settings = settingsFor(TransformKind::Cqt);
  settings.minFrequency = 100.0;
  const auto transform = sinesoda::dsp::makeTransform(settings);
  std::vector<float> signal(transform->requiredSamples(), 0.0F);
  const auto tone = makeSine(7040.0, settings.sampleRate, 1000);
  std::copy(tone.begin(), tone.end(), signal.end() - 1000);
  auto frame = analyzeSignal(*transform, signal);
  SINESODA_EXPECT_NEAR(frame.magnitudes[nearestRow(frame, 7040.0)], 1.0, 0.01);
}

SINESODA_TEST(ConstantQKernelCountsEverySampleOnce) {
  auto settings = settingsFor(TransformKind::Cqt);
  settings.minFrequency = 8000.0;
  const auto lengths = sinesoda::dsp::constantQWindowLengths(settings);
  const auto transform = sinesoda::dsp::makeTransform(settings);
  std::size_t checked = 0;
  for (std::size_t row = 0; row < lengths.size(); ++row) {
    if (lengths[row] % 2 == 0) {
      continue;
    }
    // The middle of a Hann window is 1 and the window adds up to (length - 1) / 2.
    std::vector<float> signal(transform->requiredSamples(), 0.0F);
    signal[signal.size() - 1 - lengths[row] / 2] = 1.0F;
    const auto frame = analyzeSignal(*transform, signal);
    const double expected = 4.0 / static_cast<double>(lengths[row] - 1);
    SINESODA_EXPECT_NEAR(frame.magnitudes[row], expected, expected * 1.0e-4);
    ++checked;
  }
  SINESODA_EXPECT_TRUE(checked > 3);
}

SINESODA_TEST(ConstantQWindowLengthsDescribeTheTransformAndAreBounded) {
  auto settings = settingsFor(TransformKind::Cqt);
  settings.minFrequency = 60.0;
  auto lengths = sinesoda::dsp::constantQWindowLengths(settings);
  SINESODA_EXPECT_EQ(lengths.size(), sinesoda::dsp::geometricCenters(settings).size());
  SINESODA_EXPECT_EQ(sinesoda::dsp::makeTransform(settings)->requiredSamples(), lengths.front());

  // Shortened bass windows still have the right level.
  settings.sampleRate = 192000.0;
  settings.binsPerOctave = 48;
  settings.minFrequency = 20.0;
  settings.qScale = 4.0;
  lengths = sinesoda::dsp::constantQWindowLengths(settings);
  const std::size_t total = std::accumulate(lengths.begin(), lengths.end(), std::size_t{0});
  SINESODA_EXPECT_TRUE(total <= (std::size_t{1} << 24U));
  SINESODA_EXPECT_TRUE(total > (std::size_t{1} << 24U) * 9 / 10);
  const auto frame = analyzeTone(settings, noteFrequency(33.0));
  const auto peak = maximumIndex(frame.magnitudes);
  SINESODA_EXPECT_NEAR(frame.centerFrequencies[peak], 55.0, 1.0e-3);
  SINESODA_EXPECT_NEAR(decibels(frame.magnitudes[peak]), 0.0, 0.1);
}

SINESODA_TEST(WaveletResponsesMatchTheirDefinitions) {
  for (const double qScale : {0.5, 1.0, 2.0}) {
    for (const double ratio : {0.94, 0.97, 1.03, 1.06}) {
      const auto gaussian = [&](double spread) {
        return std::exp(-0.5 * std::pow(spread * qScale * (ratio - 1.0), 2.0));
      };
      const double morse =
          std::exp(20.0 * qScale * (std::log(ratio) - (std::pow(ratio, 3.0) - 1.0) / 3.0));
      const std::array<double, 3> expected{gaussian(6.0), morse,
                                           gaussian(2.0 * std::numbers::pi_v<double>)};
      constexpr std::array kinds{TransformKind::MorletCwt, TransformKind::MorseCwt,
                                 TransformKind::Stockwell};
      for (std::size_t index = 0; index < kinds.size(); ++index) {
        auto settings = settingsFor(kinds[index]);
        settings.qScale = qScale;
        settings.fftSize = 4096;
        const auto frame = analyzeTone(settings, 3520.0 * ratio);
        expect(std::abs(frame.magnitudes[nearestRow(frame, 3520.0)] - expected[index]) < 5.0e-4,
               describe(settings, ratio), __LINE__);
      }
    }
  }
}

SINESODA_TEST(EveryWaveletRowRespondsAtHighQ) {
  for (const auto kind : kWavelets) {
    auto settings = settingsFor(kind);
    settings.qScale = 4.0;
    settings.binsPerOctave = 48;
    settings.minFrequency = 70.0;
    const auto transform = sinesoda::dsp::makeTransform(settings);
    const auto centers = sinesoda::dsp::geometricCenters(settings);
    for (std::size_t row = 0; row < centers.size(); row += 3) {
      const auto frame = analyzeTone(*transform, centers[row], settings.sampleRate);
      expect(std::abs(decibels(frame.magnitudes[row])) < 0.15, describe(settings, centers[row]),
             __LINE__);
    }
  }
}

SINESODA_TEST(SynchrosqueezingConcentratesATone) {
  auto settings = settingsFor(TransformKind::MorletCwt);
  SINESODA_EXPECT_TRUE(rowsAbove(analyzeTone(settings, 1000.0), 0.2) > 12);
  settings.transform = TransformKind::SynchrosqueezedCwt;
  for (const double frequency : {150.0, 1000.0, 7300.0}) {
    const auto frame = analyzeTone(settings, frequency);
    SINESODA_EXPECT_EQ(rowsAbove(frame, 0.2), 1);
    SINESODA_EXPECT_EQ(maximumIndex(frame.magnitudes), nearestRow(frame, frequency));
  }
}

SINESODA_TEST(EveryTransformShowsAToneBurstOnce) {
  for (const auto kind : kAllTransforms) {
    for (const std::size_t fftSize : {2048U, 8192U}) {
      auto settings = settingsFor(kind);
      settings.fftSize = fftSize;
      settings.minFrequency = 300.0;
      const auto transform = sinesoda::dsp::makeTransform(settings);
      const std::size_t window = transform->requiredSamples();
      constexpr std::size_t burst = 2000;
      constexpr std::size_t step = 128;
      const std::size_t start = window + step;
      std::vector<float> signal(start + burst + window + step, 0.0F);
      const auto tone = makeSine(1000.0, settings.sampleRate, burst);
      for (std::size_t index = 0; index < burst; ++index) {
        const double position = static_cast<double>(index) / static_cast<double>(burst);
        signal[start + index] =
            tone[index] *
            static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi_v<double> * position));
      }

      std::vector<double> levels;
      double weightedDelay = 0.0;
      double total = 0.0;
      for (std::size_t end = window; end <= signal.size(); end += step) {
        const std::vector<float> input(signal.begin() + static_cast<std::ptrdiff_t>(end - window),
                                       signal.begin() + static_cast<std::ptrdiff_t>(end));
        const auto frame = analyzeSignal(*transform, input);
        const double level = *std::max_element(frame.magnitudes.begin(), frame.magnitudes.end());
        levels.push_back(level);
        const double delay = static_cast<double>(end) - static_cast<double>(start + burst / 2);
        weightedDelay += delay * level * level;
        total += level * level;
      }
      const double peak = *std::max_element(levels.begin(), levels.end());
      int onsets = 0;
      for (std::size_t index = 1; index < levels.size(); ++index) {
        onsets += levels[index] > 0.1 * peak && levels[index - 1] <= 0.1 * peak ? 1 : 0;
      }
      expect(onsets == 1, describe(settings, onsets), __LINE__);
      if (kind != TransformKind::Cqt && kind != TransformKind::Vqt) {
        // Everything on a frame shares the latency of half that frame.
        expect(std::abs(weightedDelay / total - 0.5 * static_cast<double>(window)) <
                   0.03 * static_cast<double>(window),
               describe(settings, weightedDelay / total), __LINE__);
      }
    }
  }
}

SINESODA_TEST(ReassignmentConcentratesTonesWithEveryWindow) {
  for (const auto window : kAllWindows) {
    auto settings = settingsFor(TransformKind::ReassignedStft);
    settings.window = window;
    const double binWidth = settings.sampleRate / static_cast<double>(settings.fftSize);
    const auto transform = sinesoda::dsp::makeTransform(settings);
    for (const double bin : {42.0, 42.3, 100.8, 400.4}) {
      const auto frame = analyzeTone(*transform, bin * binWidth, settings.sampleRate);
      const auto peak = maximumIndex(frame.magnitudes);
      // Side lobes of the rectangular window fall too slowly to be reassigned well.
      const bool rectangular = window == WindowKind::Rectangular;
      expect(rowsAbove(frame, rectangular ? 0.5 : 0.1) == 1, describe(settings, bin), __LINE__);
      expect(peak == nearestRow(frame, bin * binWidth), describe(settings, bin), __LINE__);
      expect(std::abs(decibels(frame.magnitudes[peak])) < (rectangular ? 1.5 : 0.1),
             describe(settings, decibels(frame.magnitudes[peak])), __LINE__);
    }
  }
}

SINESODA_TEST(ReassignedStftKeepsTonesNextToTheLimits) {
  auto settings = settingsFor(TransformKind::ReassignedStft);
  settings.maxFrequency = 1000.0;
  auto frame = analyzeTone(settings, 997.0);
  expect(decibels(frame.magnitudes[maximumIndex(frame.magnitudes)]) > -3.5, "high", __LINE__);
  frame = analyzeTone(settings, 1040.0);
  expect(decibels(frame.magnitudes[maximumIndex(frame.magnitudes)]) < -20.0, "outside", __LINE__);
  settings.fftSize = 1024;
  settings.minFrequency = 150.0;
  frame = analyzeTone(settings, 160.0);
  expect(decibels(frame.magnitudes[maximumIndex(frame.magnitudes)]) > -3.5, "low", __LINE__);
}

SINESODA_TEST(ReassignedTimePointsAtAnImpulse) {
  auto settings = settingsFor(TransformKind::ReassignedStft);
  const auto transform = sinesoda::dsp::makeTransform(settings);
  std::vector<float> signal(settings.fftSize, 0.0F);
  signal[700] = 1.0F;
  const auto frame = analyzeSignal(*transform, signal);
  const double expected = (700.0 - 2047.0) / settings.sampleRate;
  std::size_t checked = 0;
  for (std::size_t row = 0; row < frame.magnitudes.size(); ++row) {
    if (frame.magnitudes[row] > 0.0F) {
      SINESODA_EXPECT_NEAR(frame.timeOffsetsSeconds[row], expected, 1.0e-4);
      ++checked;
    }
  }
  SINESODA_EXPECT_TRUE(checked > frame.magnitudes.size() / 2);
}

SINESODA_TEST(ChromaFindsSingleNotesFromE1) {
  for (const double sampleRate : {44100.0, 48000.0, 96000.0}) {
    for (const std::size_t fftSize : {1024U, 2048U, 8192U}) {
      auto settings = settingsFor(TransformKind::Chroma);
      settings.sampleRate = sampleRate;
      settings.fftSize = fftSize;
      const auto transform = sinesoda::dsp::makeTransform(settings);
      for (int note = 28; note <= 108; ++note) {
        const double cents = 20.0 * (note % 3 - 1);
        const double frequency = noteFrequency(note + cents / 100.0);
        auto frame = analyzeTone(*transform, frequency, sampleRate, 0.3 * note);
        const auto pitchClass = static_cast<std::size_t>(note % 12);
        const double level = decibels(frame.magnitudes[pitchClass]);
        expect(std::abs(level) < 0.1, describe(settings, frequency), __LINE__);
        frame.magnitudes[pitchClass] = 0.0F;
        const double leak =
            decibels(*std::max_element(frame.magnitudes.begin(), frame.magnitudes.end()));
        expect(leak < -30.0, describe(settings, frequency), __LINE__);
      }
    }
  }
}

SINESODA_TEST(ChromaHonorsTuningAndRange) {
  auto settings = settingsFor(TransformKind::Chroma);
  // Halfway between A and A sharp both classes share the power.
  auto frame = analyzeTone(settings, noteFrequency(69.5));
  SINESODA_EXPECT_NEAR(decibels(frame.magnitudes[9]), -3.01, 0.3);
  SINESODA_EXPECT_NEAR(decibels(frame.magnitudes[10]), -3.01, 0.3);
  settings.tuningCents = 50.0;
  frame = analyzeTone(settings, noteFrequency(69.5));
  SINESODA_EXPECT_NEAR(decibels(frame.magnitudes[9]), 0.0, 0.1);
  SINESODA_EXPECT_NEAR(frame.centerFrequencies[9], noteFrequency(69.5), 1.0e-3);

  settings.tuningCents = 0.0;
  settings.maxFrequency = 1000.0;
  SINESODA_EXPECT_TRUE(decibels(analyzeTone(settings, 1760.0).magnitudes[9]) < -60.0);
}

SINESODA_TEST(HaarBandsAreOrderedCroppedAndCalibrated) {
  for (const std::size_t bands : {24U, 128U}) {
    auto settings = settingsFor(TransformKind::HaarWaveletPacket);
    settings.bandCount = bands;
    // Bass stays inside the lowest band whatever the band count.
    SINESODA_EXPECT_NEAR(decibels(analyzeTone(settings, 60.0).magnitudes.front()), 0.0, 0.5);

    settings.minFrequency = 1000.0;
    settings.maxFrequency = 9000.0;
    const auto transform = sinesoda::dsp::makeTransform(settings);
    const auto range = analyzeTone(*transform, 5000.0, settings.sampleRate);
    const double width = range.bandwidths.front();
    SINESODA_EXPECT_TRUE(range.centerFrequencies.front() - 0.5 * width <= 1000.0);
    SINESODA_EXPECT_TRUE(range.centerFrequencies.front() + 0.5 * width > 1000.0);
    SINESODA_EXPECT_TRUE(range.centerFrequencies.back() + 0.5 * width >= 9000.0);
    SINESODA_EXPECT_TRUE(range.centerFrequencies.back() - 0.5 * width < 9000.0);
    for (std::size_t row = 0; row < range.magnitudes.size(); ++row) {
      const auto frame = analyzeTone(*transform, range.centerFrequencies[row], settings.sampleRate);
      const auto peak = maximumIndex(frame.magnitudes);
      expect(std::max(peak, row) - std::min(peak, row) <= 1, describe(settings, row), __LINE__);
      const double level = decibels(frame.magnitudes[peak]);
      expect(level > -9.0 && level < 0.1, describe(settings, level), __LINE__);
    }
  }
}

SINESODA_TEST(WignerVilleReadsFullScaleWithoutMirrorImages) {
  for (const std::size_t fftSize : {1024U, 2048U, 8192U}) {
    for (const std::size_t bands : {24U, 192U, 512U}) {
      auto settings = settingsFor(TransformKind::SmoothedPseudoWignerVille);
      settings.fftSize = fftSize;
      settings.bandCount = bands;
      const auto transform = sinesoda::dsp::makeTransform(settings);
      for (double note = 45.0; note < 130.0; note += 1.7) {
        const double frequency = noteFrequency(note);
        const auto frame = analyzeTone(*transform, frequency, settings.sampleRate);
        double nearby = 0.0;
        double elsewhere = 0.0;
        for (std::size_t row = 0; row < frame.magnitudes.size(); ++row) {
          const double distance =
              std::abs(static_cast<double>(frame.centerFrequencies[row]) - frequency);
          const double magnitude = frame.magnitudes[row];
          if (distance <= 0.75 * static_cast<double>(frame.bandwidths[row])) {
            nearby = std::max(nearby, magnitude);
          } else if (distance > 0.75 * static_cast<double>(frame.bandwidths[row]) +
                                    8.0 * settings.sampleRate / static_cast<double>(fftSize)) {
            elsewhere = std::max(elsewhere, magnitude);
          }
        }
        expect(std::abs(decibels(nearby)) < 0.5, describe(settings, frequency), __LINE__);
        // The square root doubles the height of the lag window's side lobes in dB.
        expect(decibels(elsewhere) < -25.0, describe(settings, frequency), __LINE__);
        const double mirror = 0.5 * settings.sampleRate - frequency;
        if (std::abs(mirror - frequency) > 5000.0 && mirror < settings.maxFrequency) {
          expect(decibels(frame.magnitudes[nearestRow(frame, mirror)]) < -50.0,
                 describe(settings, frequency), __LINE__);
        }
      }
    }
  }
}

SINESODA_TEST(WignerVilleTimeSmoothingWeakensCrossTerms) {
  const auto settings = settingsFor(TransformKind::SmoothedPseudoWignerVille);
  std::vector<float> signal(settings.fftSize);
  const auto low = makeSine(4000.0, settings.sampleRate, settings.fftSize, 0.5F);
  const auto high = makeSine(16000.0, settings.sampleRate, settings.fftSize, 0.5F);
  std::transform(low.begin(), low.end(), high.begin(), signal.begin(), std::plus<>());
  const auto frame = analyzeSignal(*sinesoda::dsp::makeTransform(settings), signal);
  // Unsmoothed, the cross-term halfway between two tones reads 3 dB above them.
  const double tone = decibels(frame.magnitudes[nearestRow(frame, 4000.0)]);
  const double crossTerm = decibels(frame.magnitudes[nearestRow(frame, 10000.0)]);
  SINESODA_EXPECT_NEAR(tone, -6.0, 0.3);
  SINESODA_EXPECT_TRUE(crossTerm < tone - 3.0);
}

SINESODA_TEST(CanonicalSettingsKeepExactlyTheFieldsATransformUses) {
  using Change = std::function<void(AnalysisSettings&)>;
  const std::vector<std::pair<std::string, Change>> changes{
      {"window", [](auto& settings) { settings.window = WindowKind::BlackmanHarris; }},
      {"FFT size", [](auto& settings) { settings.fftSize = 16384; }},
      {"bands", [](auto& settings) { settings.bandCount = 40; }},
      {"low", [](auto& settings) { settings.minFrequency = 700.0; }},
      {"high", [](auto& settings) { settings.maxFrequency = 1500.0; }},
      {"bins", [](auto& settings) { settings.binsPerOctave = 36; }},
      {"tuning", [](auto& settings) { settings.tuningCents = 45.0; }},
      {"Q", [](auto& settings) { settings.qScale = 0.5; }},
      {"gamma", [](auto& settings) { settings.gamma = 25.0; }},
      {"longest window", [](auto& settings) { settings.maximumWindowSeconds = 0.01; }},
  };
  for (const auto kind : kAllTransforms) {
    auto base = settingsFor(kind);
    base.minFrequency = 200.0;
    base.maxFrequency = 8000.0;
    // Two tones, one of them outside the changed range, and one off the note grid.
    const auto analyze = [](const AnalysisSettings& settings) {
      const auto transform = sinesoda::dsp::makeTransform(settings);
      const auto size = transform->requiredSamples();
      auto signal = makeSine(450.0, settings.sampleRate, size, 0.5F);
      const auto second = makeSine(3210.0, settings.sampleRate, size, 0.4F);
      std::transform(signal.begin(), signal.end(), second.begin(), signal.begin(), std::plus<>());
      return analyzeSignal(*transform, signal);
    };
    const auto reference = analyze(base);
    const auto canonical = sinesoda::dsp::canonicalSettings(base);
    canonical.validate();
    SINESODA_EXPECT_TRUE(analyze(canonical).magnitudes == reference.magnitudes);
    for (const auto& [name, change] : changes) {
      auto changed = base;
      change(changed);
      const auto frame = analyze(changed);
      const bool sameOutput = frame.magnitudes == reference.magnitudes &&
                              frame.centerFrequencies == reference.centerFrequencies;
      const bool sameSettings = sinesoda::dsp::canonicalSettings(changed) == canonical;
      expect(sameOutput == sameSettings, describe(base, 0.0) + " " + name, __LINE__);
    }
    auto changed = base;
    changed.hopSize = 32768 * 2;
    changed.fftSize = 8192;
    sinesoda::dsp::canonicalSettings(changed).validate();
    SINESODA_EXPECT_TRUE(!(sinesoda::dsp::canonicalSettings(changed) == canonical));
    changed = base;
    changed.sampleRate = 44100.0;
    SINESODA_EXPECT_TRUE(!(sinesoda::dsp::canonicalSettings(changed) == canonical));
  }
}

SINESODA_TEST(ConstructionStopsSoonAfterCancellation) {
  using Clock = std::chrono::steady_clock;
  std::atomic<bool> cancel{true};
  for (const auto kind : kAllTransforms) {
    SINESODA_EXPECT_THROW(sinesoda::dsp::makeTransform(settingsFor(kind), &cancel),
                          sinesoda::dsp::TransformCancelled);
  }

  auto settings = settingsFor(TransformKind::Cqt);
  settings.sampleRate = 192000.0;
  settings.binsPerOctave = 48;
  const auto started = Clock::now();
  static_cast<void>(sinesoda::dsp::makeTransform(settings));
  const auto fullBuild = Clock::now() - started;

  cancel = false;
  Clock::time_point cancelledAt;
  std::thread canceller([&] {
    std::this_thread::sleep_for(fullBuild / 10);
    cancelledAt = Clock::now();
    cancel = true;
  });
  bool cancelled = false;
  try {
    static_cast<void>(sinesoda::dsp::makeTransform(settings, &cancel));
  } catch (const sinesoda::dsp::TransformCancelled&) {
    cancelled = true;
  }
  const auto finished = Clock::now();
  canceller.join();
  SINESODA_EXPECT_TRUE(cancelled);
  SINESODA_EXPECT_TRUE(finished - cancelledAt < fullBuild / 2);
}
