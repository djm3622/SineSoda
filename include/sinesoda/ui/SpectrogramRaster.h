#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "sinesoda/ui/SpectrogramHistory.h"

namespace sinesoda::ui {

inline constexpr int kMaximumRasterWidth = 1024;

// The bands behind one pixel row: the loudest of all bands inside the row, or a
// blend of the two around it where bands are sparser than rows.
struct RowBands {
  std::size_t lowerBand = 0;
  std::size_t upperBand = 0;
  float upperFraction = 0.0F;
  bool peak = false;
};

struct RowReading {
  std::size_t band = 0;
  float decibels = 0.0F;
};

struct RasterDimensions {
  int width = 1;
  int height = 1;
};

[[nodiscard]] inline RasterDimensions makeRasterDimensions(float displayWidth, float displayHeight,
                                                           int maximumWidth = kMaximumRasterWidth,
                                                           int maximumHeight = 720) noexcept {
  const int safeMaximumWidth = std::max(maximumWidth, 1);
  const int safeMaximumHeight = std::max(maximumHeight, 1);
  const int width = std::isfinite(displayWidth) ? static_cast<int>(std::floor(displayWidth)) : 1;
  const int height = std::isfinite(displayHeight) ? static_cast<int>(std::floor(displayHeight)) : 1;
  return {std::clamp(width, 1, safeMaximumWidth), std::clamp(height, 1, safeMaximumHeight)};
}

[[nodiscard]] inline double rasterSecondsPerDisplayPixel(double secondsPerColumn,
                                                         float displayWidth,
                                                         int rasterWidth) noexcept {
  if (!std::isfinite(secondsPerColumn) || secondsPerColumn <= 0.0 || !std::isfinite(displayWidth) ||
      displayWidth <= 0.0F || rasterWidth <= 0) {
    return 0.01;
  }
  return secondsPerColumn * static_cast<double>(rasterWidth) / static_cast<double>(displayWidth);
}

// The raster pixel under a pointer coordinate; each pixel includes its leading edge.
[[nodiscard]] inline std::size_t rasterPixelAt(float position, float start, float end,
                                               int pixelCount) noexcept {
  if (!(end > start) || !(position > start) || pixelCount <= 0) {
    return 0;
  }
  // Multiplied first so that whole coordinates stay exact at one pixel per unit.
  const float pixel = (position - start) * static_cast<float>(pixelCount) / (end - start);
  return static_cast<std::size_t>(std::min(pixel, static_cast<float>(pixelCount - 1)));
}

// How many columns lie between the pixel at x and the newest column at the right edge.
[[nodiscard]] inline std::size_t rasterColumnAge(float x, float plotLeft, float plotRight,
                                                 int rasterWidth) noexcept {
  return static_cast<std::size_t>(std::max(rasterWidth, 1) - 1) -
         rasterPixelAt(x, plotLeft, plotRight, rasterWidth);
}

// Positions must be ascending. Row 0 is the top of the plot.
inline void makeRowBands(std::span<const float> normalizedBandPositions,
                         std::span<RowBands> rows) noexcept {
  if (normalizedBandPositions.empty()) {
    std::fill(rows.begin(), rows.end(), RowBands{});
    return;
  }

  for (std::size_t row = 0; row < rows.size(); ++row) {
    const float normalized =
        1.0F - (static_cast<float>(row) + 0.5F) / static_cast<float>(rows.size());
    const auto upper = std::lower_bound(normalizedBandPositions.begin(),
                                        normalizedBandPositions.end(), normalized);
    if (upper == normalizedBandPositions.end()) {
      const std::size_t lastBand = normalizedBandPositions.size() - 1;
      rows[row] = {lastBand, lastBand, 0.0F};
      continue;
    }

    const std::size_t upperBand = static_cast<std::size_t>(upper - normalizedBandPositions.begin());
    const std::size_t lowerBand = upperBand == 0 ? 0 : upperBand - 1;
    float fraction = 0.0F;
    if (lowerBand != upperBand) {
      const float lowerPosition = normalizedBandPositions[lowerBand];
      const float upperPosition = normalizedBandPositions[upperBand];
      fraction = (normalized - lowerPosition) /
                 std::max(upperPosition - lowerPosition, std::numeric_limits<float>::epsilon());
    }
    rows[row] = {lowerBand, upperBand, std::clamp(fraction, 0.0F, 1.0F)};
  }

  const float height = static_cast<float>(rows.size());
  constexpr float edgeTolerance = 0.01F;  // rounding of bands on the very edge, in rows
  for (std::size_t band = 0; band < normalizedBandPositions.size(); ++band) {
    const float y = (1.0F - normalizedBandPositions[band]) * height;
    if (!(y >= -edgeTolerance && y <= height + edgeTolerance)) {
      continue;
    }
    RowBands& row = rows[static_cast<std::size_t>(std::clamp(y, 0.0F, height - 1.0F))];
    if (!row.peak) {
      row = {band, band, 0.0F, true};
    }
    row.upperBand = band;
  }
}

[[nodiscard]] inline RowReading readRow(std::span<const float> decibels,
                                        const RowBands& row) noexcept {
  if (decibels.empty()) {
    return {row.lowerBand, 0.0F};
  }
  const std::size_t lower = std::min(row.lowerBand, decibels.size() - 1);
  const std::size_t upper = std::min(row.upperBand, decibels.size() - 1);
  if (row.peak) {
    RowReading loudest{lower, decibels[lower]};
    for (std::size_t band = lower + 1; band <= upper; ++band) {
      if (decibels[band] > loudest.decibels) {
        loudest = {band, decibels[band]};
      }
    }
    return loudest;
  }
  return {row.upperFraction < 0.5F ? lower : upper,
          decibels[lower] + row.upperFraction * (decibels[upper] - decibels[lower])};
}

struct RasterStyle {
  static constexpr std::size_t kPaletteSize = 1024;
  std::array<std::uint32_t, kPaletteSize> palette{};
  std::uint32_t background = 0;
  float floorDb = -96.0F;
  float ceilingDb = 0.0F;

  [[nodiscard]] std::uint32_t color(float decibels) const noexcept {
    constexpr float last = static_cast<float>(kPaletteSize - 1);
    const float level = (decibels - floorDb) / std::max(ceilingDb - floorDb, 1.0F) * last + 0.5F;
    // Written so that NaN falls to the floor instead of reaching the cast.
    return palette[level > 0.0F ? static_cast<std::size_t>(std::min(level, last)) : 0];
  }
};

// The picture of the history, newest column at the right. Only columns that
// arrived since the last update are drawn; the rest is shifted.
class SpectrogramRaster {
 public:
  // Needed after a change of size, style, band positions or history generation.
  void reset(RasterDimensions dimensions, std::span<const float> normalizedBandPositions,
             const RasterStyle& style) {
    dimensions_ = dimensions;
    style_ = style;
    rows_.resize(static_cast<std::size_t>(dimensions.height));
    makeRowBands(normalizedBandPositions, rows_);
    pixels_.resize(static_cast<std::size_t>(dimensions.width) * rows_.size());
    block_.resize(kBlockColumns * rows_.size());
    stale_ = true;
  }

  // Returns whether any pixel changed. The history must keep at least as many
  // columns as the raster is wide.
  bool update(const SpectrogramHistory& history) {
    const std::size_t width = static_cast<std::size_t>(dimensions_.width);
    const std::uint64_t added = stale_ ? width : history.totalColumns() - drawnColumns_;
    const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(added, width));
    stale_ = false;
    drawnColumns_ = history.totalColumns();
    if (count == 0) {
      return false;
    }
    if (count < width) {
      for (std::size_t row = 0; row < rows_.size(); ++row) {
        std::uint32_t* const line = pixels_.data() + row * width;
        std::copy(line + count, line + width, line);
      }
    }
    for (std::size_t x = width - count; x < width; x += kBlockColumns) {
      drawColumns(history, x, std::min(kBlockColumns, width - x));
    }
    return true;
  }

  [[nodiscard]] const std::vector<std::uint32_t>& pixels() const noexcept { return pixels_; }
  [[nodiscard]] const std::vector<RowBands>& rows() const noexcept { return rows_; }
  [[nodiscard]] RasterDimensions dimensions() const noexcept { return dimensions_; }

 private:
  static constexpr std::size_t kBlockColumns = 16;

  // Works in narrow blocks because writing single columns misses the cache on every pixel.
  void drawColumns(const SpectrogramHistory& history, std::size_t firstX, std::size_t count) {
    const auto& columns = history.columns();
    const std::size_t width = static_cast<std::size_t>(dimensions_.width);
    const std::size_t height = rows_.size();
    for (std::size_t index = 0; index < count; ++index) {
      const std::size_t age = width - 1 - (firstX + index);
      const auto output = block_.begin() + static_cast<std::ptrdiff_t>(index * height);
      if (age >= columns.size() || columns[columns.size() - 1 - age].decibels.empty()) {
        std::fill_n(output, height, style_.background);
        continue;
      }
      const auto& decibels = columns[columns.size() - 1 - age].decibels;
      std::transform(rows_.begin(), rows_.end(), output, [&](const RowBands& row) {
        return style_.color(readRow(decibels, row).decibels);
      });
    }
    for (std::size_t row = 0; row < height; ++row) {
      std::uint32_t* const line = pixels_.data() + row * width + firstX;
      for (std::size_t index = 0; index < count; ++index) {
        line[index] = block_[index * height + row];
      }
    }
  }

  RasterDimensions dimensions_;
  RasterStyle style_;
  std::vector<RowBands> rows_;
  std::vector<std::uint32_t> pixels_;
  std::vector<std::uint32_t> block_;
  std::uint64_t drawnColumns_ = 0;
  bool stale_ = true;
};

}  // namespace sinesoda::ui
