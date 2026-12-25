#pragma once

#include <atomic>

#include "IPlug_include_in_plug_hdr.h"
#include "sinesoda/dsp/AnalysisSettings.h"
#include "sinesoda/runtime/AnalysisEngine.h"
#include "sinesoda/ui/SpectrogramHistory.h"

constexpr int kNumPresets = 1;

enum ESineSodaParams {
  kTransform = 0,
  kFftSize,
  kWindow,
  kHopRatio,
  kBandCount,
  kBinsPerOctave,
  kMinFrequency,
  kMaxFrequency,
  kQScale,
  kGamma,
  kDbFloor,
  kDbCeiling,
  kPalette,
  kDisplayScale,
  kPaused,
  // Saved states store parameters in this order, so new ones go at the end.
  kTuning,
  kNumParams,
};

enum ESineSodaControlTags {
  kSpectrogramTag = 100,
  kTransformTag,
  kFftSizeTag,
  kWindowTag,
  kHopRatioTag,
  kBandCountTag,
  kBinsPerOctaveTag,
  kMinFrequencyTag,
  kMaxFrequencyTag,
  kQScaleTag,
  kGammaTag,
  kDbFloorTag,
  kDbCeilingTag,
  kPaletteTag,
  kDisplayScaleTag,
  kPausedTag,
  kTuningTag,
};

class SineSoda final : public iplug::Plugin {
 public:
  explicit SineSoda(const iplug::InstanceInfo& info);

  bool SerializeState(iplug::IByteChunk& chunk) const override;
  int UnserializeState(const iplug::IByteChunk& chunk, int startPos) override;
  void OnRestoreState() override;

#if IPLUG_DSP
  void ProcessBlock(iplug::sample** inputs, iplug::sample** outputs, int nFrames) override;
  void OnReset() override;
  void OnParamChange(int parameterIndex) override;
  void OnIdle() override;
#endif

#if IPLUG_EDITOR
  void OnUIOpen() override;
  void OnUIClose() override;
  void OnParentWindowResize(int width, int height) override;
  bool OnHostRequestingSupportedViewConfiguration(int width, int height) override;
  void OnHostSelectedViewConfiguration(int width, int height) override;
#endif

 private:
  [[nodiscard]] sinesoda::dsp::AnalysisSettings currentAnalysisSettings() const;
  void publishAnalysisSettings();

  sinesoda::runtime::AnalysisEngine analysisEngine_;
  // Owned here so the picture survives closing and reopening the editor.
  sinesoda::ui::SpectrogramHistory spectrogramHistory_;
  // Set from any thread, cleared by OnIdle on the main thread.
  std::atomic<bool> analysisSettingsDirty_{true};
  sinesoda::dsp::AnalysisSettings publishedSettings_;
#if IPLUG_EDITOR
  bool correctingHostSize_ = false;
#endif
};
