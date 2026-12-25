#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <span>
#include <string>

namespace sinesoda::ui {

struct TimeAxisScale {
  double secondsPerColumn = 0.01;
  double majorTickSeconds = 1.0;
};

struct FrequencyViewport {
  double lowHertz = 20.0;
  double highHertz = 20000.0;
  double centerMidiNote = 69.0;
  double visibleMidiNotes = 120.0;
  bool scrollable = false;
};

[[nodiscard]] inline double midiNoteFromHertz(double hertz) noexcept {
  return 69.0 + 12.0 * std::log2(std::max(hertz, std::numeric_limits<double>::min()) / 440.0);
}

[[nodiscard]] inline double hertzFromMidiNote(double midiNote) noexcept {
  return 440.0 * std::exp2((midiNote - 69.0) / 12.0);
}

[[nodiscard]] inline FrequencyViewport makeFrequencyViewport(
    double totalLowHertz, double totalHighHertz, double plotHeight, bool fitFullRange,
    double requestedCenterMidiNote = std::numeric_limits<double>::quiet_NaN(),
    double minimumKeyPixels = 6.0, double minimumVisibleNotes = 12.0) noexcept {
  if (!std::isfinite(totalLowHertz) || !std::isfinite(totalHighHertz) || totalLowHertz <= 0.0 ||
      totalHighHertz <= totalLowHertz) {
    totalLowHertz = 20.0;
    totalHighHertz = 20000.0;
  }

  const double totalLowNote = midiNoteFromHertz(totalLowHertz);
  const double totalHighNote = midiNoteFromHertz(totalHighHertz);
  const double totalNotes = totalHighNote - totalLowNote;
  const double totalCenter = 0.5 * (totalLowNote + totalHighNote);
  if (fitFullRange || !std::isfinite(plotHeight) || plotHeight <= 0.0 ||
      !std::isfinite(minimumKeyPixels) || minimumKeyPixels <= 0.0) {
    return {totalLowHertz, totalHighHertz, totalCenter, totalNotes, false};
  }

  const double readableNotes =
      std::max(std::max(minimumVisibleNotes, 1.0), plotHeight / minimumKeyPixels);
  const double visibleNotes = std::min(totalNotes, readableNotes);
  if (visibleNotes >= totalNotes - 1.0e-9) {
    return {totalLowHertz, totalHighHertz, totalCenter, totalNotes, false};
  }

  const double halfSpan = 0.5 * visibleNotes;
  const double requestedCenter =
      std::isfinite(requestedCenterMidiNote) ? requestedCenterMidiNote : totalCenter;
  const double center =
      std::clamp(requestedCenter, totalLowNote + halfSpan, totalHighNote - halfSpan);
  return {hertzFromMidiNote(center - halfSpan), hertzFromMidiNote(center + halfSpan), center,
          visibleNotes, true};
}

[[nodiscard]] inline double chooseTimeTickSeconds(double minimumSeconds) noexcept {
  if (!std::isfinite(minimumSeconds) || minimumSeconds <= 0.0) {
    return 1.0;
  }

  const double decade = std::pow(10.0, std::floor(std::log10(minimumSeconds)));
  const double normalized = minimumSeconds / decade;
  constexpr double steps[]{1.0, 2.0, 2.5, 5.0, 10.0};
  for (const double step : steps) {
    if (normalized <= step) {
      return step * decade;
    }
  }
  return 10.0 * decade;
}

[[nodiscard]] inline TimeAxisScale makeTimeAxisScale(double sampleRate, std::size_t hopSamples,
                                                     double targetTickPixels = 90.0) noexcept {
  if (!std::isfinite(sampleRate) || sampleRate <= 0.0 || hopSamples == 0 ||
      !std::isfinite(targetTickPixels) || targetTickPixels <= 0.0) {
    return {};
  }

  const double secondsPerColumn = static_cast<double>(hopSamples) / sampleRate;
  return {secondsPerColumn, chooseTimeTickSeconds(secondsPerColumn * targetTickPixels)};
}

// Milliseconds below one second, seconds above, with only the decimals the value needs.
[[nodiscard]] inline std::string formatSeconds(double seconds) {
  const bool milliseconds = seconds < 0.99995;
  char digits[40]{};
  std::snprintf(digits, sizeof(digits), "%.*f", milliseconds ? 1 : 2,
                milliseconds ? seconds * 1000.0 : seconds);
  std::string text(digits);
  text.erase(text.find_last_not_of('0') + 1);
  // The host's locale decides whether the separator is a point or a comma.
  if (!text.empty() && (text.back() < '0' || text.back() > '9')) {
    text.pop_back();
  }
  return text + (milliseconds ? " ms" : " s");
}

enum class DisplayScale {
  Native = 0,
  Logarithmic,
  Linear,
};

// Places analysis bands and frequencies on the plot, from 0 (bottom) to 1 (top).
struct FrequencyAxis {
  DisplayScale scale = DisplayScale::Logarithmic;
  bool chroma = false;
  FrequencyViewport viewport;
  std::span<const float> centers;

  [[nodiscard]] float bandPosition(std::size_t band) const noexcept {
    if (centers.size() < 2) {
      return 0.5F;
    }
    if (chroma) {
      return (static_cast<float>(band) + 0.5F) / static_cast<float>(centers.size());
    }
    return scale == DisplayScale::Native ? nativePosition(static_cast<double>(band))
                                         : frequencyPosition(centers[band]);
  }

  [[nodiscard]] float frequencyPosition(float frequency) const noexcept {
    const float low = static_cast<float>(viewport.lowHertz);
    const float high = static_cast<float>(viewport.highHertz);
    if (scale == DisplayScale::Linear) {
      return (frequency - low) / (high - low);
    }
    if (scale == DisplayScale::Native && centers.size() >= 2) {
      return nativePosition(fractionalBand(frequency));
    }
    return std::log(std::max(frequency, std::numeric_limits<float>::min()) / low) /
           std::log(high / low);
  }

 private:
  [[nodiscard]] float nativePosition(double band) const noexcept {
    const double lowest = fractionalBand(static_cast<float>(viewport.lowHertz));
    const double highest = fractionalBand(static_cast<float>(viewport.highHertz));
    return static_cast<float>((band - lowest) / std::max(highest - lowest, 1.0e-12));
  }

  [[nodiscard]] double fractionalBand(float frequency) const noexcept {
    const auto upper = std::lower_bound(centers.begin(), centers.end(), frequency);
    if (upper == centers.begin()) {
      return 0.0;
    }
    if (upper == centers.end()) {
      return static_cast<double>(centers.size() - 1);
    }
    const float lowerFrequency = *(upper - 1);
    const float fraction =
        (frequency - lowerFrequency) / std::max(*upper - lowerFrequency, 1.0e-12F);
    return static_cast<double>(upper - centers.begin() - 1) + static_cast<double>(fraction);
  }
};

// Watches a running drop counter and reports only what was lost lately.
class RecentDrops {
 public:
  static constexpr double kHoldSeconds = 3.0;

  explicit RecentDrops(std::uint64_t total = 0) noexcept : total_(total) {}

  void update(std::uint64_t total, double nowSeconds) noexcept {
    if (total < total_) {
      total_ = 0;  // The engine restarted its counter.
    }
    if (total > total_) {
      recent_ = amount(nowSeconds) + (total - total_);
      lastIncrease_ = nowSeconds;
    }
    total_ = total;
  }

  [[nodiscard]] std::uint64_t amount(double nowSeconds) const noexcept {
    return nowSeconds - lastIncrease_ < kHoldSeconds ? recent_ : 0;
  }

 private:
  std::uint64_t total_ = 0;
  std::uint64_t recent_ = 0;
  double lastIncrease_ = 0.0;
};

}  // namespace sinesoda::ui
