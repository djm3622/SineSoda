#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "IControl.h"
#include "sinesoda/dsp/AnalysisSettings.h"
#include "sinesoda/runtime/AnalysisEngine.h"
#include "sinesoda/ui/AxisLayout.h"
#include "sinesoda/ui/SpectrogramHistory.h"
#include "sinesoda/ui/SpectrogramRaster.h"

inline constexpr char kSineSodaFontId[] = "SineSodaSans";

enum class SineSodaPalette {
  Viridis = 0,
  Magma,
  Inferno,
  Turbo,
  Grayscale,
  WaveCandy,
};

using SineSodaDisplayScale = sinesoda::ui::DisplayScale;

class SpectrogramControl final : public iplug::igraphics::IControl {
 public:
  SpectrogramControl(const iplug::igraphics::IRECT& bounds,
                     sinesoda::runtime::AnalysisEngine& engine,
                     sinesoda::ui::SpectrogramHistory& history);

  void Draw(iplug::igraphics::IGraphics& graphics) override;
  void OnMouseWheel(float x, float y, const iplug::igraphics::IMouseMod& modifier,
                    float delta) override;
  void OnMouseOver(float x, float y, const iplug::igraphics::IMouseMod& modifier) override;
  void OnMouseOut() override;
  void OnResize() override;

  void Tick();
  void SetDisplaySettings(SineSodaPalette palette, SineSodaDisplayScale scale, float floorDb,
                          float ceilingDb, bool paused,
                          sinesoda::dsp::TransformKind selectedTransform, double sampleRate,
                          std::size_t requestedHopSamples, double minimumFrequency,
                          double maximumFrequency);

 private:
  [[nodiscard]] bool isChroma() const noexcept;
  [[nodiscard]] sinesoda::ui::FrequencyAxis frequencyAxis() const noexcept;
  [[nodiscard]] std::pair<float, float> analysisFrequencyRange() const noexcept;
  [[nodiscard]] sinesoda::ui::FrequencyViewport frequencyViewport() const noexcept;
  [[nodiscard]] iplug::igraphics::IRECT plotBounds() const noexcept;
  [[nodiscard]] float normalizedToY(float normalized,
                                    const iplug::igraphics::IRECT& plot) const noexcept;
  [[nodiscard]] double analysisSecondsPerColumn() const noexcept;
  [[nodiscard]] double secondsPerDisplayPixel(const iplug::igraphics::IRECT& plot) const noexcept;
  [[nodiscard]] iplug::igraphics::IColor paletteColor(float normalized) const noexcept;
  void drawSpectrogram(iplug::igraphics::IGraphics& graphics, const iplug::igraphics::IRECT& plot);
  void drawSpectrogramFallback(iplug::igraphics::IGraphics& graphics,
                               const iplug::igraphics::IRECT& plot) const;
  [[nodiscard]] bool updateRaster(const iplug::igraphics::IRECT& plot);
  [[nodiscard]] bool uploadRaster(iplug::igraphics::IGraphics& graphics, bool pixelsChanged);
  void drawPianoKeyboard(iplug::igraphics::IGraphics& graphics,
                         const iplug::igraphics::IRECT& keyboard,
                         const iplug::igraphics::IRECT& plot) const;
  void drawTimeGrid(iplug::igraphics::IGraphics& graphics, const iplug::igraphics::IRECT& plot,
                    const iplug::igraphics::IRECT& ruler) const;
  void drawColorBar(iplug::igraphics::IGraphics& graphics,
                    const iplug::igraphics::IRECT& bounds) const;
  void drawHoverReadout(iplug::igraphics::IGraphics& graphics,
                        const iplug::igraphics::IRECT& plot) const;

  sinesoda::runtime::AnalysisEngine& engine_;
  sinesoda::ui::SpectrogramHistory& history_;
  sinesoda::dsp::TransformKind selectedTransform_ = sinesoda::dsp::TransformKind::Stft;
  SineSodaPalette palette_ = SineSodaPalette::Viridis;
  SineSodaDisplayScale displayScale_ = SineSodaDisplayScale::Logarithmic;
  float floorDb_ = -96.0F;
  float ceilingDb_ = 0.0F;
  bool paused_ = false;
  double sampleRate_ = 48000.0;
  std::size_t requestedHopSamples_ = 512;
  float requestedMinimumFrequency_ = 20.0F;
  float requestedMaximumFrequency_ = 20000.0F;
  float mouseX_ = 0.0F;
  float mouseY_ = 0.0F;
  sinesoda::ui::RecentDrops recentDroppedSamples_;
  sinesoda::ui::RecentDrops recentDroppedFrames_;
  std::string warning_;
  sinesoda::ui::SpectrogramRaster raster_;
  bool rasterStale_ = true;
  std::uint64_t rasterGeneration_ = 0;
  void* rasterContext_ = nullptr;
  int rasterImageId_ = -1;
  int rasterImageWidth_ = 0;
  int rasterImageHeight_ = 0;
};
