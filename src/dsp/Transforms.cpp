#include "sinesoda/dsp/Transforms.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <complex>
#include <cstddef>
#include <initializer_list>
#include <numbers>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "sinesoda/dsp/Fft.h"
#include "sinesoda/dsp/FrequencyScale.h"

namespace sinesoda::dsp {
namespace {

constexpr double kPi = std::numbers::pi_v<double>;
constexpr double kTwoPi = 2.0 * kPi;

void throwIfCancelled(const std::atomic<bool>* cancel) {
  if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
    throw TransformCancelled();
  }
}

// Every window is a cosine sum. With the phase measured from the middle of the
// window, w = a0 + a1 cos(phase) + a2 cos(2 phase) + ...
using WindowCoefficients = std::array<double, 5>;

WindowCoefficients windowCoefficients(WindowKind kind) {
  switch (kind) {
    case WindowKind::Hann:
      return {0.5, 0.5, 0.0, 0.0, 0.0};
    case WindowKind::BlackmanHarris:
      return {0.35875, 0.48829, 0.14128, 0.01168, 0.0};
    case WindowKind::Hamming:
      return {0.54, 0.46, 0.0, 0.0, 0.0};
    case WindowKind::FlatTop:
      return {0.21557895, 0.41663158, 0.277263158, 0.083578947, 0.006947368};
    case WindowKind::Rectangular:
      return {1.0, 0.0, 0.0, 0.0, 0.0};
  }
  throw std::invalid_argument("unsupported window kind");
}

double windowValue(const WindowCoefficients& coefficients, double cosPhase) {
  double current = 0.0;
  double previous = 0.0;
  for (std::size_t order = coefficients.size() - 1; order > 0; --order) {
    const double next = 2.0 * cosPhase * current - previous + coefficients[order];
    previous = current;
    current = next;
  }
  return cosPhase * current - previous + coefficients[0];
}

std::vector<float> makeWindow(std::size_t size, WindowKind kind) {
  const auto coefficients = windowCoefficients(kind);
  std::vector<float> window(size);
  const double middle = 0.5 * static_cast<double>(size - 1);
  for (std::size_t index = 0; index < size; ++index) {
    const double phase = kPi * (static_cast<double>(index) - middle) / middle;
    window[index] = static_cast<float>(windowValue(coefficients, std::cos(phase)));
  }
  return window;
}

// Amplitude that a window leaves of a tone `offset` FFT bins away, relative to
// a tone at the bin itself.
double windowLobe(const WindowCoefficients& coefficients, double offset) {
  const auto sinc = [](double value) {
    return std::abs(value) < 1.0e-9 ? 1.0 : std::sin(kPi * value) / (kPi * value);
  };
  double result = coefficients[0] * sinc(offset);
  for (std::size_t order = 1; order < coefficients.size(); ++order) {
    const double shift = static_cast<double>(order);
    result += 0.5 * coefficients[order] * (sinc(offset - shift) + sinc(offset + shift));
  }
  return result / coefficients[0];
}

double halfPowerOffset(const WindowCoefficients& coefficients) {
  double inside = 0.0;
  double outside = 2.0;
  for (int iteration = 0; iteration < 40; ++iteration) {
    const double middle = 0.5 * (inside + outside);
    (windowLobe(coefficients, middle) > std::numbers::sqrt2 / 2.0 ? inside : outside) = middle;
  }
  return inside;
}

float magnitudeOf(std::complex<float> value) {
  return std::sqrt(value.real() * value.real() + value.imag() * value.imag());
}

// Independent partial sums let compilers vectorize without relaxed math.
constexpr std::size_t kLanes = 8;

float sumLanes(const std::array<float, kLanes>& lanes) {
  float sum = 0.0F;
  for (const float value : lanes) {
    sum += value;
  }
  return sum;
}

std::complex<float> weightedSum(std::span<const float> weights, const float* real,
                                const float* imaginary) {
  std::array<float, kLanes> realSums{};
  std::array<float, kLanes> imaginarySums{};
  const std::size_t whole = weights.size() - weights.size() % kLanes;
  for (std::size_t index = 0; index < whole; index += kLanes) {
    for (std::size_t lane = 0; lane < kLanes; ++lane) {
      realSums[lane] += weights[index + lane] * real[index + lane];
      imaginarySums[lane] += weights[index + lane] * imaginary[index + lane];
    }
  }
  for (std::size_t index = whole; index < weights.size(); ++index) {
    realSums[index - whole] += weights[index] * real[index];
    imaginarySums[index - whole] += weights[index] * imaginary[index];
  }
  return {sumLanes(realSums), sumLanes(imaginarySums)};
}

struct BinRange {
  std::size_t first = 0;
  std::size_t last = 0;
};

// FFT bins inside the frequency range, or the bins on either side of a range
// that is too narrow to contain one.
BinRange binsInRange(const AnalysisSettings& settings) {
  const double binWidth = settings.sampleRate / static_cast<double>(settings.fftSize);
  const std::size_t nyquistBin = settings.fftSize / 2;
  BinRange range{
      static_cast<std::size_t>(std::ceil(settings.minFrequency / binWidth)),
      std::min(nyquistBin, static_cast<std::size_t>(std::floor(settings.maxFrequency / binWidth)))};
  if (range.first > range.last) {
    range.first = std::max<std::size_t>(range.last, 1);
    range.last = std::min(range.first + 1, nyquistBin);
  }
  return range;
}

class StftKernel {
 public:
  explicit StftKernel(const AnalysisSettings& settings)
      : settings_(settings),
        fft_(settings.fftSize),
        window_(makeWindow(settings.fftSize, settings.window)),
        windowed_(settings.fftSize),
        spectrum_(settings.fftSize),
        magnitudes_(settings.fftSize / 2 + 1) {
    double sum = 0.0;
    for (const float value : window_) {
      sum += static_cast<double>(value);
    }
    coherentGainSum_ = static_cast<float>(sum);
  }

  std::span<const float> analyze(std::span<const float> input) {
    if (input.size() < settings_.fftSize) {
      throw std::invalid_argument("STFT input is shorter than the FFT size");
    }
    const auto frame = input.last(settings_.fftSize);
    for (std::size_t index = 0; index < settings_.fftSize; ++index) {
      windowed_[index] = frame[index] * window_[index];
    }
    fft_.forward(windowed_, spectrum_);

    const std::size_t nyquistBin = settings_.fftSize / 2;
    for (std::size_t bin = 0; bin <= nyquistBin; ++bin) {
      const float oneSidedScale = (bin == 0 || bin == nyquistBin) ? 1.0F : 2.0F;
      magnitudes_[bin] = oneSidedScale * magnitudeOf(spectrum_[bin]) / coherentGainSum_;
    }
    return magnitudes_;
  }

 private:
  AnalysisSettings settings_;
  Fft fft_;
  std::vector<float> window_;
  std::vector<float> windowed_;
  std::vector<std::complex<float>> spectrum_;
  std::vector<float> magnitudes_;
  float coherentGainSum_ = 1.0F;
};

class StftTransform final : public IFrameTransform {
 public:
  explicit StftTransform(const AnalysisSettings& settings)
      : settings_(settings), kernel_(settings) {
    const double binWidth = settings_.sampleRate / static_cast<double>(settings_.fftSize);
    const auto range = binsInRange(settings_);
    firstBin_ = range.first;
    lastBin_ = range.last;
    centers_.reserve(lastBin_ - firstBin_ + 1);
    bandwidths_.reserve(lastBin_ - firstBin_ + 1);
    for (std::size_t bin = firstBin_; bin <= lastBin_; ++bin) {
      centers_.push_back(static_cast<float>(static_cast<double>(bin) * binWidth));
      bandwidths_.push_back(static_cast<float>(binWidth));
    }
  }

  [[nodiscard]] std::size_t requiredSamples() const noexcept override { return settings_.fftSize; }

  void analyze(std::span<const float> input, SpectralFrame& output) override {
    const auto allMagnitudes = kernel_.analyze(input);
    output.transform = TransformKind::Stft;
    output.timeOffsetsSeconds.clear();
    output.centerFrequencies = centers_;
    output.bandwidths = bandwidths_;
    output.magnitudes.assign(allMagnitudes.begin() + static_cast<std::ptrdiff_t>(firstBin_),
                             allMagnitudes.begin() + static_cast<std::ptrdiff_t>(lastBin_ + 1));
  }

 private:
  AnalysisSettings settings_;
  StftKernel kernel_;
  std::size_t firstBin_ = 0;
  std::size_t lastBin_ = 0;
  std::vector<float> centers_;
  std::vector<float> bandwidths_;
};

FrequencyScale frequencyScaleFor(TransformKind kind) {
  switch (kind) {
    case TransformKind::LogFilterbank:
      return FrequencyScale::Logarithmic;
    case TransformKind::Mel:
      return FrequencyScale::Mel;
    case TransformKind::Bark:
      return FrequencyScale::Bark;
    case TransformKind::Erb:
      return FrequencyScale::Erb;
    default:
      throw std::invalid_argument("transform is not an STFT filterbank");
  }
}

struct SparseBand {
  std::size_t firstBin = 0;
  std::vector<float> weights;
};

class FilterbankTransform final : public IFrameTransform {
 public:
  FilterbankTransform(const AnalysisSettings& settings, const std::atomic<bool>* cancel)
      : settings_(settings), kernel_(settings) {
    const FrequencyScale scale = frequencyScaleFor(settings.transform);
    const double low = scaleFromHertz(settings_.minFrequency, scale);
    const double high = scaleFromHertz(settings_.maxFrequency, scale);
    const std::size_t pointCount = settings_.bandCount + 2;
    std::vector<double> points(pointCount);
    for (std::size_t index = 0; index < pointCount; ++index) {
      const double fraction = static_cast<double>(index) / static_cast<double>(pointCount - 1);
      points[index] = hertzFromScale(low + fraction * (high - low), scale);
    }

    centers_.reserve(settings_.bandCount);
    bandwidths_.reserve(settings_.bandCount);
    bands_.reserve(settings_.bandCount);
    for (std::size_t bandIndex = 0; bandIndex < settings_.bandCount; ++bandIndex) {
      throwIfCancelled(cancel);
      const double left = points[bandIndex];
      const double right = points[bandIndex + 2];
      centers_.push_back(static_cast<float>(points[bandIndex + 1]));
      bandwidths_.push_back(static_cast<float>(right - left));
      bands_.push_back(makeBand(left, points[bandIndex + 1], right, bandIndex == 0,
                                bandIndex + 1 == settings_.bandCount));
    }
  }

  [[nodiscard]] std::size_t requiredSamples() const noexcept override { return settings_.fftSize; }

  void analyze(std::span<const float> input, SpectralFrame& output) override {
    const auto fftMagnitudes = kernel_.analyze(input);
    output.transform = settings_.transform;
    output.timeOffsetsSeconds.clear();
    output.centerFrequencies = centers_;
    output.bandwidths = bandwidths_;
    output.magnitudes.resize(bands_.size());
    for (std::size_t bandIndex = 0; bandIndex < bands_.size(); ++bandIndex) {
      const auto& band = bands_[bandIndex];
      float power = 0.0F;
      for (std::size_t index = 0; index < band.weights.size(); ++index) {
        const float magnitude = fftMagnitudes[band.firstBin + index];
        power += band.weights[index] * magnitude * magnitude;
      }
      output.magnitudes[bandIndex] = std::sqrt(power);
    }
  }

 private:
  // Triangular power weights, scaled so that a sine at the band center reads its
  // own amplitude. The outer half of the first and last band is flat so tones
  // right at the range limits stay visible.
  [[nodiscard]] SparseBand makeBand(double left, double center, double right, bool isFirst,
                                    bool isLast) const {
    const double binWidth = settings_.sampleRate / static_cast<double>(settings_.fftSize);
    const double nyquistBin = static_cast<double>(settings_.fftSize / 2);
    // A row narrower than one bin interpolates between the nearest bins. Rows
    // below the first bin repeat it, because bin zero only holds DC.
    const double centerBin = std::clamp(center / binWidth, 1.0, nyquistBin);
    const double leftWidth = std::max((center - left) / binWidth, 1.0);
    const double rightWidth = std::max((right - center) / binWidth, 1.0);
    const auto first = static_cast<std::size_t>(std::max(std::ceil(centerBin - leftWidth), 1.0));
    const auto last =
        static_cast<std::size_t>(std::min(std::floor(centerBin + rightWidth), nyquistBin));

    SparseBand band;
    band.firstBin = first;
    const auto window = windowCoefficients(settings_.window);
    double centerPower = 0.0;
    std::vector<double> weights;
    for (std::size_t bin = first; bin <= last; ++bin) {
      const double offset = static_cast<double>(bin) - centerBin;
      double weight = 1.0 - (offset < 0.0 ? -offset / leftWidth : offset / rightWidth);
      if ((isFirst && offset < 0.0 && leftWidth > 1.0) ||
          (isLast && offset > 0.0 && rightWidth > 1.0)) {
        weight = 1.0;
      }
      const double lobe = windowLobe(window, offset);
      centerPower += weight * lobe * lobe;
      weights.push_back(weight);
    }
    for (const double weight : weights) {
      band.weights.push_back(static_cast<float>(weight / centerPower));
    }
    return band;
  }

  AnalysisSettings settings_;
  StftKernel kernel_;
  std::vector<SparseBand> bands_;
  std::vector<float> centers_;
  std::vector<float> bandwidths_;
};

std::vector<double> constantQBandwidths(const AnalysisSettings& settings,
                                        std::span<const double> centers) {
  const double spacing = std::exp2(1.0 / static_cast<double>(settings.binsPerOctave)) - 1.0;
  const double gamma = settings.transform == TransformKind::Vqt ? settings.gamma : 0.0;
  // Neighboring rows must cross at -3 dB or higher. A sharper filter would hide
  // tones that fall between two rows.
  const double narrowest = 0.5 * spacing / halfPowerOffset(windowCoefficients(settings.window));
  std::vector<double> bandwidths;
  bandwidths.reserve(centers.size());
  for (const double center : centers) {
    bandwidths.push_back(center * std::max(spacing / settings.qScale + gamma / center, narrowest));
  }
  return bandwidths;
}

class ConstantQTransform final : public IFrameTransform {
 public:
  ConstantQTransform(const AnalysisSettings& settings, const std::atomic<bool>* cancel)
      : settings_(settings) {
    const auto centers = geometricCenters(settings_);
    const auto bandwidths = constantQBandwidths(settings_, centers);
    const auto lengths = constantQWindowLengths(settings_);
    requiredSamples_ = *std::max_element(lengths.begin(), lengths.end());
    kernels_.reserve(centers.size());
    for (std::size_t band = 0; band < centers.size(); ++band) {
      throwIfCancelled(cancel);
      kernels_.push_back(makeKernel(centers[band], lengths[band]));
      centers_.push_back(static_cast<float>(centers[band]));
      bandwidths_.push_back(static_cast<float>(
          std::max(bandwidths[band], settings_.sampleRate / static_cast<double>(lengths[band]))));
    }
  }

  [[nodiscard]] std::size_t requiredSamples() const noexcept override { return requiredSamples_; }

  void analyze(std::span<const float> input, SpectralFrame& output) override {
    if (input.size() < requiredSamples_) {
      throw std::invalid_argument("CQT input is shorter than the longest kernel");
    }
    output.transform = settings_.transform;
    output.timeOffsetsSeconds.clear();
    output.centerFrequencies = centers_;
    output.bandwidths = bandwidths_;
    output.magnitudes.resize(kernels_.size());
    for (std::size_t band = 0; band < kernels_.size(); ++band) {
      output.magnitudes[band] = magnitude(kernels_[band], input.last(kernels_[band].length));
    }
  }

 private:
  // With the phase measured from the middle, the cosine part of a windowed
  // sinusoid is even and the sine part odd, so half of each is enough.
  struct Kernel {
    std::size_t length = 0;
    std::vector<float> cosine;
    std::vector<float> sine;
  };

  [[nodiscard]] Kernel makeKernel(double frequency, std::size_t length) const {
    const auto window = windowCoefficients(settings_.window);
    const std::size_t half = (length + 1) / 2;
    const double middle = 0.5 * static_cast<double>(length - 1);
    const double angularStep = kTwoPi * frequency / settings_.sampleRate;
    const std::complex<double> carrierStep = std::polar(1.0, -angularStep);
    const std::complex<double> windowStep = std::polar(1.0, -kPi / middle);
    std::complex<double> carrier = std::polar(1.0, angularStep * middle);
    std::complex<double> windowPhase(-1.0, 0.0);

    Kernel kernel;
    kernel.length = length;
    kernel.cosine.resize(half);
    kernel.sine.resize(half);
    double windowSum = 0.0;
    for (std::size_t sample = 0; sample < half; ++sample) {
      double weight = windowValue(window, windowPhase.real());
      if (2 * sample + 1 == length) {
        weight *= 0.5;  // The middle sample pairs with itself.
      }
      windowSum += 2.0 * weight;
      kernel.cosine[sample] = static_cast<float>(weight * carrier.real());
      kernel.sine[sample] = static_cast<float>(weight * carrier.imag());
      carrier *= carrierStep;
      windowPhase *= windowStep;
    }
    const float normalization = static_cast<float>(2.0 / windowSum);
    for (std::size_t sample = 0; sample < half; ++sample) {
      kernel.cosine[sample] *= normalization;
      kernel.sine[sample] *= normalization;
    }
    return kernel;
  }

  static float magnitude(const Kernel& kernel, std::span<const float> signal) {
    // Short blocks keep single-precision rounding small in very long kernels.
    constexpr std::size_t blockSize = 1024;
    const float* oldest = signal.data();
    const float* newest = signal.data() + signal.size() - 1;
    const float* cosine = kernel.cosine.data();
    const float* sine = kernel.sine.data();
    double real = 0.0;
    double imaginary = 0.0;
    std::size_t remaining = kernel.cosine.size();
    while (remaining != 0) {
      const std::size_t count = std::min(remaining, blockSize);
      std::array<float, blockSize> even;
      std::array<float, blockSize> odd;
      for (std::size_t index = 0; index < count; ++index) {
        const float late = *(newest - index);
        even[index] = (late + oldest[index]) * cosine[index];
        odd[index] = (late - oldest[index]) * sine[index];
      }
      std::fill(even.begin() + static_cast<std::ptrdiff_t>(count), even.end(), 0.0F);
      std::fill(odd.begin() + static_cast<std::ptrdiff_t>(count), odd.end(), 0.0F);
      std::array<float, kLanes> evenSums{};
      std::array<float, kLanes> oddSums{};
      for (std::size_t index = 0; index < count; index += kLanes) {
        for (std::size_t lane = 0; lane < kLanes; ++lane) {
          evenSums[lane] += even[index + lane];
          oddSums[lane] += odd[index + lane];
        }
      }
      real += static_cast<double>(sumLanes(evenSums));
      imaginary += static_cast<double>(sumLanes(oddSums));
      oldest += count;
      newest -= count;
      cosine += count;
      sine += count;
      remaining -= count;
    }
    return static_cast<float>(std::hypot(real, imaginary));
  }

  AnalysisSettings settings_;
  std::size_t requiredSamples_ = 0;
  std::vector<Kernel> kernels_;
  std::vector<float> centers_;
  std::vector<float> bandwidths_;
};

enum class AnalyticBankKind {
  Morlet,
  Morse,
  Stockwell,
};

// Frequency response of one row as a function of frequency / row center. The
// peak is 1 at ratio 1 and DC is always rejected.
class AnalyticResponse {
 public:
  // Spread is the standard deviation in time, in radians of the center frequency.
  AnalyticResponse(AnalyticBankKind kind, double qScale, double largestSpread) : kind_(kind) {
    if (kind_ == AnalyticBankKind::Morse) {
      // Generalized Morse wavelet with gamma = 3. Its spread in time is
      // sqrt(beta * gamma).
      beta_ = std::max(std::min(20.0 * qScale, largestSpread * largestSpread / kMorseGamma), 1.0);
      return;
    }
    // The canonical S-transform Gaussian exp(-2 pi^2 df^2 / f^2) is a Morlet
    // wavelet with a spread of 2 pi.
    const double nominal = kind_ == AnalyticBankKind::Stockwell ? kTwoPi : 6.0;
    spread_ = std::min(nominal * qScale, largestSpread);
    // The zero-mean correction moves the peak of short wavelets away from
    // `spread_`; find it so that ratio 1 is the peak.
    peak_ = std::max(spread_, 1.0);
    for (int iteration = 0; iteration < 60; ++iteration) {
      peak_ = 0.5 * (peak_ + spread_ / -std::expm1(-peak_ * spread_));
    }
    peakValue_ = unscaled(peak_);
  }

  [[nodiscard]] double operator()(double ratio) const {
    if (ratio <= 0.0) {
      return 0.0;
    }
    if (kind_ == AnalyticBankKind::Morse) {
      return std::exp(beta_ * (std::log(ratio) - (ratio * ratio * ratio - 1.0) / kMorseGamma));
    }
    return unscaled(ratio * peak_) / peakValue_;
  }

  // Ratio at which the response falls to `level`, on one side of the peak.
  [[nodiscard]] double crossing(double level, bool above) const {
    double inside = 1.0;
    double outside = above ? 2.0 : 0.0;
    while (above && (*this)(outside) > level) {
      outside *= 2.0;
    }
    for (int iteration = 0; iteration < 40; ++iteration) {
      const double middle = 0.5 * (inside + outside);
      ((*this)(middle) > level ? inside : outside) = middle;
    }
    return outside;
  }

 private:
  static constexpr double kMorseGamma = 3.0;

  [[nodiscard]] double unscaled(double value) const {
    const double distance = value - spread_;
    return -std::exp(-0.5 * distance * distance) * std::expm1(-value * spread_);
  }

  AnalyticBankKind kind_;
  double beta_ = 0.0;
  double spread_ = 0.0;
  double peak_ = 0.0;
  double peakValue_ = 1.0;
};

class AnalyticWaveletBankTransform final : public IFrameTransform {
 public:
  AnalyticWaveletBankTransform(const AnalysisSettings& settings, AnalyticBankKind bankKind,
                               const std::atomic<bool>* cancel)
      : settings_(settings),
        synchrosqueezed_(settings.transform == TransformKind::SynchrosqueezedCwt),
        fft_(settings.fftSize),
        spectrum_(settings.fftSize),
        real_(settings.fftSize / 2 + 1),
        imaginary_(settings.fftSize / 2 + 1) {
    if (synchrosqueezed_) {
      weightedReal_.resize(real_.size());
      weightedImaginary_.resize(real_.size());
    }
    const double frameSize = static_cast<double>(settings_.fftSize);
    const double binWidth = settings_.sampleRate / frameSize;
    const double scale = 2.0 / frameSize;
    const auto centers = geometricCenters(settings_);
    rows_.reserve(centers.size());
    for (const double center : centers) {
      throwIfCancelled(cancel);
      // Keep three standard deviations on both sides of the frame center. A
      // longer wavelet would wrap around the frame edges.
      const double largestSpread = kPi * center / (3.0 * binWidth);
      const AnalyticResponse response(bankKind, settings_.qScale, largestSpread);
      constexpr double smallestWeight = 1.0e-6;
      SparseBand row;
      row.firstBin = std::max<std::size_t>(
          1, static_cast<std::size_t>(
                 std::ceil(center * response.crossing(smallestWeight, false) / binWidth)));
      const auto lastBin = std::min(
          settings_.fftSize / 2,
          static_cast<std::size_t>(center * response.crossing(smallestWeight, true) / binWidth));
      for (std::size_t bin = row.firstBin; bin <= lastBin; ++bin) {
        const double ratio = static_cast<double>(bin) * binWidth / center;
        row.weights.push_back(static_cast<float>(scale * response(ratio)));
      }
      rows_.push_back(std::move(row));
      centers_.push_back(static_cast<float>(center));
      constexpr double halfPower = std::numbers::sqrt2 / 2.0;
      bandwidths_.push_back(static_cast<float>(
          center * (response.crossing(halfPower, true) - response.crossing(halfPower, false))));
    }
  }

  [[nodiscard]] std::size_t requiredSamples() const noexcept override { return settings_.fftSize; }

  void analyze(std::span<const float> input, SpectralFrame& output) override {
    if (input.size() < settings_.fftSize) {
      throw std::invalid_argument("wavelet input is shorter than the FFT size");
    }
    fft_.forward(input.last(settings_.fftSize), spectrum_);
    output.transform = settings_.transform;
    output.centerFrequencies = centers_;
    output.bandwidths = bandwidths_;
    output.timeOffsetsSeconds.clear();
    output.magnitudes.assign(centers_.size(), 0.0F);

    // Alternating signs move the evaluation point to the middle of the frame.
    for (std::size_t bin = 0; bin < real_.size(); ++bin) {
      const float sign = bin % 2 == 0 ? 1.0F : -1.0F;
      real_[bin] = sign * spectrum_[bin].real();
      imaginary_[bin] = sign * spectrum_[bin].imag();
    }
    if (synchrosqueezed_) {
      for (std::size_t bin = 0; bin < real_.size(); ++bin) {
        weightedReal_[bin] = static_cast<float>(bin) * real_[bin];
        weightedImaginary_[bin] = static_cast<float>(bin) * imaginary_[bin];
      }
    }

    for (std::size_t band = 0; band < rows_.size(); ++band) {
      const auto& row = rows_[band];
      const auto coefficient =
          weightedSum(row.weights, real_.data() + row.firstBin, imaginary_.data() + row.firstBin);
      const float magnitude = magnitudeOf(coefficient);
      if (!synchrosqueezed_) {
        output.magnitudes[band] = magnitude;
        continue;
      }
      if (magnitude <= 1.0e-8F) {
        continue;
      }
      const auto weighted = weightedSum(row.weights, weightedReal_.data() + row.firstBin,
                                        weightedImaginary_.data() + row.firstBin);
      squeeze(coefficient, weighted, magnitude, output.magnitudes);
    }
  }

 private:
  // Moves a coefficient to the row nearest its instantaneous frequency. The
  // maximum, unlike a sum, does not depend on how many rows see the same tone.
  void squeeze(std::complex<float> coefficient, std::complex<float> weighted, float magnitude,
               std::vector<float>& magnitudes) const {
    const double binWidth = settings_.sampleRate / static_cast<double>(settings_.fftSize);
    const float dot = weighted.real() * coefficient.real() + weighted.imag() * coefficient.imag();
    const double frequency = binWidth * static_cast<double>(dot / (magnitude * magnitude));
    if (!(frequency > 0.0)) {
      return;
    }
    const double row = std::round(settings_.binsPerOctave *
                                  std::log2(frequency / static_cast<double>(centers_.front())));
    if (row < 0.0 || row >= static_cast<double>(magnitudes.size())) {
      return;
    }
    float& destination = magnitudes[static_cast<std::size_t>(row)];
    destination = std::max(destination, magnitude);
  }

  AnalysisSettings settings_;
  bool synchrosqueezed_;
  Fft fft_;
  std::vector<std::complex<float>> spectrum_;
  std::vector<float> real_;
  std::vector<float> imaginary_;
  std::vector<float> weightedReal_;
  std::vector<float> weightedImaginary_;
  std::vector<SparseBand> rows_;
  std::vector<float> centers_;
  std::vector<float> bandwidths_;
};

// STFT that also estimates the frequency of whatever dominates each bin.
class ReassignmentKernel {
 public:
  ReassignmentKernel(std::size_t size, WindowKind kind)
      : fft_(size),
        window_(size, 0.0F),
        derivative_(size, 0.0F),
        spectrum_(size),
        coefficients_(size / 2 + 1),
        amplitudes_(size / 2 + 1),
        frequencies_(size / 2 + 1) {
    // Zeros at both ends make the central difference below include the steps at
    // the edges of the rectangular and Hamming windows.
    const auto inner = makeWindow(size - 2, kind);
    std::copy(inner.begin(), inner.end(), window_.begin() + 1);
    const float perBin = static_cast<float>(static_cast<double>(size) / (2.0 * kTwoPi));
    double squareSum = 0.0;
    for (std::size_t index = 0; index < size; ++index) {
      const float next = index + 1 < size ? window_[index + 1] : 0.0F;
      const float previous = index > 0 ? window_[index - 1] : 0.0F;
      derivative_[index] = perBin * (next - previous);
      const double value = static_cast<double>(window_[index]);
      squareSum += value * value;
    }
    // All bins of a tone's main lobe end up in one row, so their summed power is
    // corrected by the noise bandwidth: size * squareSum / sum^2.
    amplitudeScale_ = static_cast<float>(2.0 / std::sqrt(static_cast<double>(size) * squareSum));
  }

  void analyze(std::span<const float> frame) {
    const std::size_t size = fft_.size();
    for (std::size_t index = 0; index < size; ++index) {
      spectrum_[index] = {frame[index] * window_[index], frame[index] * derivative_[index]};
    }
    fft_.transform(spectrum_, false);
    for (std::size_t bin = 1; bin <= size / 2; ++bin) {
      // Separate the spectra of the two real signals packed into one FFT.
      const auto positive = spectrum_[bin];
      const auto negative = std::conj(spectrum_[size - bin]);
      const auto windowed = 0.5F * (positive + negative);
      const auto difference = 0.5F * (positive - negative);
      const float energy = windowed.real() * windowed.real() + windowed.imag() * windowed.imag();
      coefficients_[bin] = windowed;
      amplitudes_[bin] = amplitudeScale_ * std::sqrt(energy);
      // derivative = -i * difference, and the offset is -Im(derivative / windowed).
      const float offset =
          energy > 0.0F
              ? (difference.real() * windowed.real() + difference.imag() * windowed.imag()) / energy
              : 0.0F;
      frequencies_[bin] = static_cast<float>(bin) + offset;
    }
  }

  [[nodiscard]] const std::vector<float>& window() const noexcept { return window_; }
  [[nodiscard]] std::complex<float> coefficient(std::size_t bin) const {
    return coefficients_[bin];
  }
  [[nodiscard]] float amplitude(std::size_t bin) const { return amplitudes_[bin]; }
  // Estimated frequency in bins.
  [[nodiscard]] float frequency(std::size_t bin) const { return frequencies_[bin]; }

 private:
  Fft fft_;
  std::vector<float> window_;
  std::vector<float> derivative_;
  std::vector<std::complex<float>> spectrum_;
  std::vector<std::complex<float>> coefficients_;
  std::vector<float> amplitudes_;
  std::vector<float> frequencies_;
  float amplitudeScale_ = 1.0F;
};

constexpr float kSmallestAmplitude = 1.0e-9F;

class ReassignedStftTransform final : public IFrameTransform {
 public:
  explicit ReassignedStftTransform(const AnalysisSettings& settings)
      : settings_(settings),
        range_(binsInRange(settings)),
        kernel_(settings.fftSize, settings.window),
        fft_(settings.fftSize),
        timeWindowed_(settings.fftSize),
        timeSpectrum_(settings.fftSize) {
    const double binWidth = settings_.sampleRate / static_cast<double>(settings_.fftSize);
    const double center = 0.5 * static_cast<double>(settings_.fftSize - 1);
    for (std::size_t index = 0; index < settings_.fftSize; ++index) {
      timeWindow_.push_back(static_cast<float>((static_cast<double>(index) - center) *
                                               static_cast<double>(kernel_.window()[index])));
    }
    for (std::size_t bin = range_.first; bin <= range_.last; ++bin) {
      centers_.push_back(static_cast<float>(static_cast<double>(bin) * binWidth));
      bandwidths_.push_back(static_cast<float>(binWidth));
    }
    powers_.resize(centers_.size());
    lowestBin_ = static_cast<float>(
        std::min(settings_.minFrequency / binWidth, static_cast<double>(range_.first)));
    highestBin_ = static_cast<float>(
        std::max(settings_.maxFrequency / binWidth, static_cast<double>(range_.last)));
  }

  [[nodiscard]] std::size_t requiredSamples() const noexcept override { return settings_.fftSize; }

  void analyze(std::span<const float> input, SpectralFrame& output) override {
    if (input.size() < settings_.fftSize) {
      throw std::invalid_argument("reassigned STFT input is shorter than FFT size");
    }
    const auto frame = input.last(settings_.fftSize);
    kernel_.analyze(frame);
    for (std::size_t index = 0; index < settings_.fftSize; ++index) {
      timeWindowed_[index] = frame[index] * timeWindow_[index];
    }
    fft_.forward(timeWindowed_, timeSpectrum_);

    output.transform = TransformKind::ReassignedStft;
    output.centerFrequencies = centers_;
    output.bandwidths = bandwidths_;
    output.magnitudes.assign(centers_.size(), 0.0F);
    output.timeOffsetsSeconds.assign(centers_.size(), 0.0F);
    std::fill(powers_.begin(), powers_.end(), 0.0F);
    const double centerToEnd =
        0.5 * static_cast<double>(settings_.fftSize - 1) / settings_.sampleRate;

    for (std::size_t bin = 1; bin <= settings_.fftSize / 2; ++bin) {
      const float amplitude = kernel_.amplitude(bin);
      const float frequency = kernel_.frequency(bin);
      if (amplitude <= kSmallestAmplitude ||
          !(frequency >= lowestBin_ && frequency <= highestBin_)) {
        continue;
      }
      // A tone just inside a limit can be nearest to a bin just outside it.
      const std::size_t destination =
          std::clamp(static_cast<std::size_t>(std::round(frequency)), range_.first, range_.last) -
          range_.first;
      const float power = amplitude * amplitude;
      const std::complex<double> coefficient(kernel_.coefficient(bin));
      const std::complex<double> timeWeighted(timeSpectrum_[bin]);
      const double relativeTime =
          std::real(timeWeighted / coefficient) / settings_.sampleRate - centerToEnd;
      powers_[destination] += power;
      output.timeOffsetsSeconds[destination] += static_cast<float>(relativeTime) * power;
    }
    for (std::size_t index = 0; index < powers_.size(); ++index) {
      if (powers_[index] > 0.0F) {
        output.magnitudes[index] = std::sqrt(powers_[index]);
        output.timeOffsetsSeconds[index] /= powers_[index];
      }
    }
  }

 private:
  AnalysisSettings settings_;
  BinRange range_;
  float lowestBin_ = 0.0F;
  float highestBin_ = 0.0F;
  ReassignmentKernel kernel_;
  Fft fft_;
  std::vector<float> timeWindow_;
  std::vector<float> timeWindowed_;
  std::vector<std::complex<float>> timeSpectrum_;
  std::vector<float> powers_;
  std::vector<float> centers_;
  std::vector<float> bandwidths_;
};

// Chroma always uses a Hann window: with only a few cycles in the frame, the side
// lobes of the rectangular and Hamming windows move bass notes to a wrong class.
//
// The frame is the chosen FFT size, or longer when the lowest note would not get six cycles.
// Notes below E1 are not worth the extra latency.
std::size_t chromaFrameSize(const AnalysisSettings& settings) {
  constexpr double lowestNote = 41.2;
  constexpr double cycles = 6.0;
  const double needed = cycles * settings.sampleRate / std::max(settings.minFrequency, lowestNote);
  return std::max(settings.fftSize, nextPowerOfTwo(static_cast<std::size_t>(std::ceil(needed))));
}

class ChromaTransform final : public IFrameTransform {
 public:
  explicit ChromaTransform(const AnalysisSettings& settings)
      : settings_(settings),
        frameSize_(chromaFrameSize(settings)),
        kernel_(frameSize_, WindowKind::Hann) {
    constexpr double c4 = 261.6255653005986;
    const double tuningRatio = std::exp2(settings_.tuningCents / 1200.0);
    for (int pitchClass = 0; pitchClass < 12; ++pitchClass) {
      centers_.push_back(static_cast<float>(c4 * tuningRatio * std::exp2(pitchClass / 12.0)));
      bandwidths_.push_back(0.0F);
    }
  }

  [[nodiscard]] std::size_t requiredSamples() const noexcept override { return frameSize_; }

  void analyze(std::span<const float> input, SpectralFrame& output) override {
    if (input.size() < frameSize_) {
      throw std::invalid_argument("chroma input is shorter than its analysis frame");
    }
    kernel_.analyze(input.last(frameSize_));
    std::array<double, 12> powers{};
    const double binWidth = settings_.sampleRate / static_cast<double>(frameSize_);
    for (std::size_t bin = 1; bin <= frameSize_ / 2; ++bin) {
      const float amplitude = kernel_.amplitude(bin);
      const double frequency = static_cast<double>(kernel_.frequency(bin)) * binWidth;
      if (amplitude <= kSmallestAmplitude ||
          !(frequency >= settings_.minFrequency && frequency <= settings_.maxFrequency)) {
        continue;
      }
      const double note = noteNumberFromHertz(frequency) - settings_.tuningCents / 100.0;
      const double lowerNote = std::floor(note);
      // Notes up to 30 cents off belong to one pitch class only.
      const double upperShare = std::clamp((note - lowerNote - 0.3) / 0.4, 0.0, 1.0);
      const int lowerClass = (static_cast<int>(lowerNote) % 12 + 12) % 12;
      const int upperClass = (lowerClass + 1) % 12;
      const double power = static_cast<double>(amplitude) * static_cast<double>(amplitude);
      powers[static_cast<std::size_t>(lowerClass)] += (1.0 - upperShare) * power;
      powers[static_cast<std::size_t>(upperClass)] += upperShare * power;
    }
    output.transform = TransformKind::Chroma;
    output.centerFrequencies = centers_;
    output.bandwidths = bandwidths_;
    output.timeOffsetsSeconds.clear();
    output.magnitudes.resize(12);
    for (std::size_t pitchClass = 0; pitchClass < powers.size(); ++pitchClass) {
      output.magnitudes[pitchClass] = static_cast<float>(std::sqrt(powers[pitchClass]));
    }
  }

 private:
  AnalysisSettings settings_;
  std::size_t frameSize_;
  ReassignmentKernel kernel_;
  std::vector<float> centers_;
  std::vector<float> bandwidths_;
};

std::size_t haarLeafCount(const AnalysisSettings& settings) {
  return std::bit_floor(std::min(settings.bandCount, settings.fftSize));
}

class HaarWaveletPacketTransform final : public IFrameTransform {
 public:
  explicit HaarWaveletPacketTransform(const AnalysisSettings& settings)
      : settings_(settings),
        leafCount_(haarLeafCount(settings)),
        nodes_(settings.fftSize),
        nextNodes_(settings.fftSize) {
    // Keep every band that overlaps the frequency range.
    const double bandWidth = settings_.sampleRate * 0.5 / static_cast<double>(leafCount_);
    firstBand_ = std::min(leafCount_ - 1,
                          static_cast<std::size_t>(std::floor(settings_.minFrequency / bandWidth)));
    const auto bandEnd =
        std::clamp(static_cast<std::size_t>(std::ceil(settings_.maxFrequency / bandWidth)),
                   firstBand_ + 1, leafCount_);
    for (std::size_t band = firstBand_; band < bandEnd; ++band) {
      centers_.push_back(static_cast<float>((static_cast<double>(band) + 0.5) * bandWidth));
      bandwidths_.push_back(static_cast<float>(bandWidth));
    }
  }

  [[nodiscard]] std::size_t requiredSamples() const noexcept override { return settings_.fftSize; }

  void analyze(std::span<const float> input, SpectralFrame& output) override {
    if (input.size() < settings_.fftSize) {
      throw std::invalid_argument("Haar packet input is shorter than the transform size");
    }
    const auto frame = input.last(settings_.fftSize);
    std::copy(frame.begin(), frame.end(), nodes_.begin());
    constexpr float inverseSqrtTwo = 0.70710678118654752440F;
    for (std::size_t count = 1; count < leafCount_; count *= 2) {
      const std::size_t childSize = settings_.fftSize / (2 * count);
      for (std::size_t node = 0; node < count; ++node) {
        const float* parent = nodes_.data() + 2 * node * childSize;
        float* low = nextNodes_.data() + 2 * node * childSize;
        float* high = low + childSize;
        for (std::size_t index = 0; index < childSize; ++index) {
          low[index] = (parent[2 * index] + parent[2 * index + 1]) * inverseSqrtTwo;
          high[index] = (parent[2 * index] - parent[2 * index + 1]) * inverseSqrtTwo;
        }
      }
      std::swap(nodes_, nextNodes_);
    }

    output.transform = TransformKind::HaarWaveletPacket;
    output.centerFrequencies = centers_;
    output.bandwidths = bandwidths_;
    output.timeOffsetsSeconds.clear();
    output.magnitudes.resize(centers_.size());
    const std::size_t leafSize = settings_.fftSize / leafCount_;
    // The packets are orthonormal, so a sine that stays inside one band puts all
    // of its energy, amplitude^2 * fftSize / 2, there.
    const double energyScale = 2.0 / static_cast<double>(settings_.fftSize);
    for (std::size_t row = 0; row < centers_.size(); ++row) {
      const std::size_t band = firstBand_ + row;
      const std::size_t grayOrderedNode = band ^ (band >> 1U);
      double energy = 0.0;
      for (std::size_t index = 0; index < leafSize; ++index) {
        const double coefficient = static_cast<double>(nodes_[grayOrderedNode * leafSize + index]);
        energy += coefficient * coefficient;
      }
      output.magnitudes[row] = static_cast<float>(std::sqrt(energyScale * energy));
    }
  }

 private:
  AnalysisSettings settings_;
  std::size_t leafCount_;
  std::size_t firstBand_ = 0;
  std::vector<float> nodes_;
  std::vector<float> nextNodes_;
  std::vector<float> centers_;
  std::vector<float> bandwidths_;
};

class SmoothedPseudoWignerVilleTransform final : public IFrameTransform {
 public:
  explicit SmoothedPseudoWignerVilleTransform(const AnalysisSettings& settings)
      : settings_(settings),
        fft_(settings.fftSize),
        lagMaximum_(settings.fftSize / 4 - 1),
        analytic_(settings.fftSize),
        lagProduct_(settings.fftSize) {
    // Only the middle half of the frame enters the lag products. Fading the rest
    // keeps the frame edges out of the analytic signal.
    const std::size_t fadeSize = settings_.fftSize / 2 - lagMaximum_ - kTimeHalfWidth - 1;
    fade_.resize(fadeSize);
    for (std::size_t index = 0; index < fadeSize; ++index) {
      const double position = (static_cast<double>(index) + 0.5) / static_cast<double>(fadeSize);
      fade_[index] = static_cast<float>(0.5 - 0.5 * std::cos(kPi * position));
    }

    double lagSum = -1.0;
    std::vector<double> lagWindow(lagMaximum_ + 1);
    for (std::size_t lag = 0; lag <= lagMaximum_; ++lag) {
      lagWindow[lag] = 0.5 + 0.5 * std::cos(kPi * static_cast<double>(lag) /
                                            static_cast<double>(lagMaximum_ + 1));
      lagSum += 2.0 * lagWindow[lag];
    }
    const double timeCount = static_cast<double>(2 * kTimeHalfWidth + 1);
    for (const double value : lagWindow) {
      lagWeights_.push_back(static_cast<float>(value / (lagSum * timeCount)));
    }

    // The lag step is two samples, so FFT bins are half as wide as usual.
    const double binWidth = settings_.sampleRate / (2.0 * static_cast<double>(settings_.fftSize));
    const double lastBin = static_cast<double>(settings_.fftSize - 1);
    const double width = (settings_.maxFrequency - settings_.minFrequency) /
                         static_cast<double>(settings_.bandCount);
    for (std::size_t band = 0; band < settings_.bandCount; ++band) {
      const double left = settings_.minFrequency + static_cast<double>(band) * width;
      const double center = left + 0.5 * width;
      double first = std::ceil(left / binWidth);
      double last = std::floor((left + width) / binWidth);
      if (first > last) {
        std::swap(first, last);  // No bin inside: use the ones on either side.
      }
      rows_.push_back({static_cast<std::size_t>(std::min(first, lastBin)),
                       static_cast<std::size_t>(std::min(last, lastBin))});
      centers_.push_back(static_cast<float>(center));
      bandwidths_.push_back(static_cast<float>(width));
    }
  }

  [[nodiscard]] std::size_t requiredSamples() const noexcept override { return settings_.fftSize; }

  void analyze(std::span<const float> input, SpectralFrame& output) override {
    if (input.size() < settings_.fftSize) {
      throw std::invalid_argument("SPWVD input is shorter than FFT size");
    }
    makeAnalytic(input.last(settings_.fftSize));

    const std::size_t size = settings_.fftSize;
    const std::size_t firstTime = size / 2 - kTimeHalfWidth;
    std::fill(lagProduct_.begin(), lagProduct_.end(), std::complex<float>());
    for (std::size_t lag = 0; lag <= lagMaximum_; ++lag) {
      float real = 0.0F;
      float imaginary = 0.0F;
      for (std::size_t time = firstTime; time <= firstTime + 2 * kTimeHalfWidth; ++time) {
        const auto later = analytic_[time + lag];
        const auto earlier = analytic_[time - lag];
        real += later.real() * earlier.real() + later.imag() * earlier.imag();
        imaginary += later.imag() * earlier.real() - later.real() * earlier.imag();
      }
      const std::complex<float> value(lagWeights_[lag] * real, lagWeights_[lag] * imaginary);
      lagProduct_[lag] = value;
      if (lag != 0) {
        lagProduct_[size - lag] = std::conj(value);
      }
    }
    fft_.transform(lagProduct_, false);

    output.transform = TransformKind::SmoothedPseudoWignerVille;
    output.centerFrequencies = centers_;
    output.bandwidths = bandwidths_;
    output.timeOffsetsSeconds.clear();
    output.magnitudes.resize(centers_.size());
    for (std::size_t band = 0; band < rows_.size(); ++band) {
      float peak = 0.0F;
      for (std::size_t bin = rows_[band].first; bin <= rows_[band].last; ++bin) {
        peak = std::max(peak, lagProduct_[bin].real());
      }
      output.magnitudes[band] = std::sqrt(peak);
    }
  }

 private:
  static constexpr std::size_t kTimeHalfWidth = 2;

  // Removing negative frequencies prevents the image that a real signal would
  // produce at Nyquist minus its frequency.
  void makeAnalytic(std::span<const float> frame) {
    const std::size_t size = frame.size();
    for (std::size_t index = 0; index < size; ++index) {
      analytic_[index] = {frame[index], 0.0F};
    }
    for (std::size_t index = 0; index < fade_.size(); ++index) {
      analytic_[index] *= fade_[index];
      analytic_[size - 1 - index] *= fade_[index];
    }
    fft_.transform(analytic_, false);
    for (std::size_t bin = 1; bin < size / 2; ++bin) {
      analytic_[bin] *= 2.0F;
    }
    std::fill(analytic_.begin() + static_cast<std::ptrdiff_t>(size / 2 + 1), analytic_.end(),
              std::complex<float>());
    fft_.transform(analytic_, true);
  }

  AnalysisSettings settings_;
  Fft fft_;
  std::size_t lagMaximum_;
  std::vector<float> fade_;
  std::vector<float> lagWeights_;
  std::vector<std::complex<float>> analytic_;
  std::vector<std::complex<float>> lagProduct_;
  std::vector<BinRange> rows_;
  std::vector<float> centers_;
  std::vector<float> bandwidths_;
};

}  // namespace

std::unique_ptr<IFrameTransform> makeTransform(const AnalysisSettings& settings,
                                               const std::atomic<bool>* cancel) {
  settings.validate();
  throwIfCancelled(cancel);
  switch (settings.transform) {
    case TransformKind::Stft:
      return std::make_unique<StftTransform>(settings);
    case TransformKind::LogFilterbank:
    case TransformKind::Mel:
    case TransformKind::Bark:
    case TransformKind::Erb:
      return std::make_unique<FilterbankTransform>(settings, cancel);
    case TransformKind::Cqt:
    case TransformKind::Vqt:
      return std::make_unique<ConstantQTransform>(settings, cancel);
    case TransformKind::MorletCwt:
    case TransformKind::SynchrosqueezedCwt:
      return std::make_unique<AnalyticWaveletBankTransform>(settings, AnalyticBankKind::Morlet,
                                                            cancel);
    case TransformKind::MorseCwt:
      return std::make_unique<AnalyticWaveletBankTransform>(settings, AnalyticBankKind::Morse,
                                                            cancel);
    case TransformKind::Stockwell:
      return std::make_unique<AnalyticWaveletBankTransform>(settings, AnalyticBankKind::Stockwell,
                                                            cancel);
    case TransformKind::ReassignedStft:
      return std::make_unique<ReassignedStftTransform>(settings);
    case TransformKind::Chroma:
      return std::make_unique<ChromaTransform>(settings);
    case TransformKind::HaarWaveletPacket:
      return std::make_unique<HaarWaveletPacketTransform>(settings);
    case TransformKind::SmoothedPseudoWignerVille:
      return std::make_unique<SmoothedPseudoWignerVilleTransform>(settings);
  }
  throw std::invalid_argument("unsupported transform kind");
}

std::vector<double> geometricCenters(const AnalysisSettings& settings) {
  const double bins = static_cast<double>(settings.binsPerOctave);
  const double reference = 440.0 * std::exp2(settings.tuningCents / 1200.0);
  const auto rowAt = [&](double frequency) { return bins * std::log2(frequency / reference); };
  const auto frequencyAt = [&](double row) { return reference * std::exp2(row / bins); };
  // The tolerance keeps limits that lie exactly on a row, such as 55 Hz.
  constexpr double tolerance = 1.0e-9;
  const double nyquist = settings.sampleRate * 0.5;
  const double first = std::ceil(rowAt(settings.minFrequency) - tolerance);
  const double last = std::floor(rowAt(settings.maxFrequency) + tolerance);

  std::vector<double> centers;
  for (double row = first; row <= last && frequencyAt(row) < nyquist; row += 1.0) {
    centers.push_back(frequencyAt(row));
  }
  if (centers.empty()) {
    // No row inside the range: use the one nearest its middle.
    double row = std::round(0.5 * (rowAt(settings.minFrequency) + rowAt(settings.maxFrequency)));
    while (frequencyAt(row) >= nyquist) {
      row -= 1.0;
    }
    centers.push_back(frequencyAt(row));
  }
  return centers;
}

std::vector<std::size_t> constantQWindowLengths(const AnalysisSettings& settings) {
  const auto bandwidths = constantQBandwidths(settings, geometricCenters(settings));
  const double longest = settings.maximumWindowSeconds * settings.sampleRate;
  std::vector<std::size_t> lengths;
  lengths.reserve(bandwidths.size());
  for (const double bandwidth : bandwidths) {
    lengths.push_back(static_cast<std::size_t>(
        std::ceil(std::clamp(settings.sampleRate / bandwidth, 8.0, std::max(longest, 8.0)))));
  }

  // Four bytes per sample, so this bounds the kernels to 64 MiB. Shortening only
  // the longest windows costs bass resolution but no level accuracy.
  constexpr std::size_t maximumTotal = std::size_t{1} << 24U;
  const auto totalWithLimit = [&](std::size_t limit) {
    std::size_t total = 0;
    for (const std::size_t length : lengths) {
      total += std::min(length, limit);
    }
    return total;
  };
  std::size_t limit = *std::max_element(lengths.begin(), lengths.end());
  if (totalWithLimit(limit) > maximumTotal) {
    std::size_t low = 8;
    while (low + 1 < limit) {
      const std::size_t middle = low + (limit - low) / 2;
      (totalWithLimit(middle) > maximumTotal ? limit : low) = middle;
    }
    limit = low;
  }
  for (std::size_t& length : lengths) {
    length = std::min(length, limit);
  }
  return lengths;
}

AnalysisSettings canonicalSettings(const AnalysisSettings& settings) {
  using enum TransformKind;
  const auto isOneOf = [&](std::initializer_list<TransformKind> kinds) {
    return std::find(kinds.begin(), kinds.end(), settings.transform) != kinds.end();
  };
  const bool constantQ = isOneOf({Cqt, Vqt});
  const bool wavelet = isOneOf({MorletCwt, MorseCwt, Stockwell, SynchrosqueezedCwt});
  const bool filterbank = isOneOf({LogFilterbank, Mel, Bark, Erb});
  const AnalysisSettings defaults;

  AnalysisSettings result = settings;
  if (wavelet || isOneOf({Chroma, HaarWaveletPacket, SmoothedPseudoWignerVille})) {
    result.window = defaults.window;
  }
  if (constantQ) {
    result.fftSize = defaults.fftSize;
    while (result.hopSize > result.fftSize * 16) {
      result.fftSize *= 2;  // Keep the hop valid.
    }
  } else {
    result.maximumWindowSeconds = defaults.maximumWindowSeconds;
  }
  if (settings.transform == HaarWaveletPacket) {
    result.bandCount = haarLeafCount(settings);
  } else if (!filterbank && settings.transform != SmoothedPseudoWignerVille) {
    result.bandCount = defaults.bandCount;
  }
  if (!constantQ && !wavelet) {
    result.binsPerOctave = defaults.binsPerOctave;
    result.qScale = defaults.qScale;
    if (settings.transform != Chroma) {
      result.tuningCents = defaults.tuningCents;
    }
  }
  if (settings.transform != Vqt) {
    result.gamma = defaults.gamma;
  }
  return result;
}

}  // namespace sinesoda::dsp
