#pragma once

// A graphics platform that draws nothing, so the plug-in's real wrapper and
// editor code can run in a test. iPlug2 has no Linux platform of its own.
// Window sizes follow IGraphicsWin.cpp or IGraphicsMac.mm, see `windows`.

#include <cstring>

#include "IGraphics.h"

namespace iplug::igraphics {

struct FakeDisplay {
  bool windows = false;
  float scale = 1.0F;
  bool fontAvailable = true;
};

inline FakeDisplay fakeDisplay;

class IGraphicsLinux final : public IGraphics {
 public:
  using IGraphics::IGraphics;

  int childWidth = 0;
  int childHeight = 0;

  float GetPlatformWindowScale() const override {
    return fakeDisplay.windows ? GetScreenScale() : 1.0F;
  }
  void PlatformResize(bool) override {
    if (open_) {
      childWidth = static_cast<int>(static_cast<float>(WindowWidth()) * GetPlatformWindowScale());
      childHeight = static_cast<int>(static_cast<float>(WindowHeight()) * GetPlatformWindowScale());
    }
  }
  void* OpenWindow(void*) override {
    open_ = true;
    PlatformResize(true);
    // Windows opens at the whole-number scale and corrects it on the first timer tick.
    SetScreenScale(fakeDisplay.windows ? std::floor(fakeDisplay.scale) : fakeDisplay.scale);
    GetDelegate()->LayoutUI(this);
    GetDelegate()->OnUIOpen();
    if (fakeDisplay.windows && fakeDisplay.scale != GetScreenScale()) {
      SetScreenScale(fakeDisplay.scale);
    }
    return this;
  }
  void CloseWindow() override { open_ = false; }
  bool WindowIsOpen() override { return open_; }
  void* GetWindow() override { return open_ ? this : nullptr; }

  PlatformFontPtr LoadPlatformFont(const char*, const char*) override {
    return fakeDisplay.fontAvailable ? PlatformFontPtr(new PlatformFont(false)) : nullptr;
  }
  PlatformFontPtr LoadPlatformFont(const char*, void*, int) override { return nullptr; }
  PlatformFontPtr LoadPlatformFont(const char*, const char*, ETextStyle) override {
    return nullptr;
  }
  void CachePlatformFont(const char*, const PlatformFontPtr&) override {}
  bool LoadAPIFont(const char*, const PlatformFontPtr&) override { return true; }

  float DoMeasureText(const IText& text, const char* string, IRECT& bounds) const override {
    const float width = static_cast<float>(std::strlen(string)) * text.mSize * 0.5F;
    bounds = bounds.GetCentredInside(width, text.mSize);
    return width;
  }

  void DrawBitmap(const IBitmap&, const IRECT&, int, int, const IBlend*) override {}
  IColor GetPoint(int, int) override { return {}; }
  void* GetDrawContext() override { return nullptr; }
  const char* GetDrawingAPIStr() override { return "none"; }
  bool BitmapExtSupported(const char*) override { return false; }
  void GetLayerBitmapData(const ILayerPtr&, RawBitmapData&) override {}
  void ApplyShadowMask(ILayerPtr&, RawBitmapData&, const IShadow&) override {}
  void PathClear() override {}
  void PathClose() override {}
  void PathArc(float, float, float, float, float, EWinding) override {}
  void PathMoveTo(float, float) override {}
  void PathLineTo(float, float) override {}
  void PathCubicBezierTo(float, float, float, float, float, float) override {}
  void PathQuadraticBezierTo(float, float, float, float) override {}
  void PathStroke(const IPattern&, float, const IStrokeOptions&, const IBlend*) override {}
  void PathFill(const IPattern&, const IFillOptions&, const IBlend*) override {}
  void PathTransformSetMatrix(const IMatrix&) override {}
  void SetClipRegion(const IRECT&) override {}
  void DoDrawText(const IText&, const char*, const IRECT&, const IBlend*) override {}
  void GetMouseLocation(float& x, float& y) const override { x = y = 0.0F; }
  void HideMouseCursor(bool, bool) override {}
  void MoveMouseCursor(float, float) override {}
  void ForceEndUserEdit() override {}
  bool GetTextFromClipboard(WDL_String&) override { return false; }
  bool SetTextInClipboard(const char*) override { return false; }
  void UpdateTooltips() override {}
  EMsgBoxResult ShowMessageBox(const char*, const char*, EMsgBoxType,
                               IMsgBoxCompletionHandlerFunc) override {
    return kOK;
  }
  void PromptForFile(WDL_String&, WDL_String&, EFileAction, const char*,
                     IFileDialogCompletionHandlerFunc) override {}
  void PromptForDirectory(WDL_String&, IFileDialogCompletionHandlerFunc) override {}
  bool PromptForColor(IColor&, const char*, IColorPickerHandlerFunc) override { return false; }
  bool OpenURL(const char*, const char*, const char*, const char*) override { return false; }

  int textEntriesOpened = 0;
  void CreatePlatformTextEntry(int, const IText&, const IRECT&, int, const char*) override {
    ++textEntriesOpened;
  }
  IPopupMenu* CreatePlatformPopupMenu(IPopupMenu&, const IRECT, bool&) override { return nullptr; }

  APIBitmap* LoadAPIBitmap(const char*, int, EResourceLocation, const char*) override {
    return nullptr;
  }
  APIBitmap* LoadAPIBitmap(const char*, const void*, int, int) override { return nullptr; }
  APIBitmap* CreateAPIBitmap(int, int, float, double, bool) override { return nullptr; }
  int AlphaChannel() const override { return 3; }
  bool FlippedBitmap() const override { return false; }

 private:
  bool open_ = false;
};

}  // namespace iplug::igraphics
