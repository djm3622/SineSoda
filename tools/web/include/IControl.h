#pragma once

// The part of iPlug2's IGraphics that SpectrogramControl uses, drawing on an
// HTML canvas. It lets the product page run the plug-in's own display code.
// Geometry and colour rules follow the iPlug2 revision pinned in CMakeLists.txt.

namespace iplug::igraphics {

struct IColor {
  int A = 255;
  int R = 0;
  int G = 0;
  int B = 0;

  IColor(int a = 255, int r = 0, int g = 0, int b = 0) : A(a), R(r), G(g), B(b) {}

  static IColor LinearInterpolateBetween(const IColor& start, const IColor& end, float progress) {
    const auto blend = [progress](int from, int to) {
      return from + static_cast<int>(progress * static_cast<float>(to - from));
    };
    return {blend(start.A, end.A), blend(start.R, end.R), blend(start.G, end.G),
            blend(start.B, end.B)};
  }
};

inline const IColor COLOR_BLACK(255, 0, 0, 0);

struct IRECT {
  float L = 0.0F;
  float T = 0.0F;
  float R = 0.0F;
  float B = 0.0F;

  IRECT() = default;
  IRECT(float left, float top, float right, float bottom) : L(left), T(top), R(right), B(bottom) {}

  float W() const { return R - L; }
  float H() const { return B - T; }
  bool Contains(float x, float y) const { return x >= L && x < R && y >= T && y < B; }
  IRECT GetPadded(float padding) const { return GetPadded(padding, padding, padding, padding); }
  IRECT GetPadded(float left, float top, float right, float bottom) const {
    return {L - left, T - top, R + right, B + bottom};
  }
  IRECT GetFromTop(float amount) const { return {L, T, R, T + amount}; }
  IRECT GetFromRight(float amount) const { return {R - amount, T, R, B}; }
  IRECT ReduceFromTop(float amount) {
    const IRECT removed(L, T, R, T + amount);
    T += amount;
    return removed;
  }
  IRECT ReduceFromBottom(float amount) {
    const IRECT removed(L, B - amount, R, B);
    B -= amount;
    return removed;
  }
  IRECT ReduceFromLeft(float amount) {
    const IRECT removed(L, T, L + amount, B);
    L += amount;
    return removed;
  }
  IRECT ReduceFromRight(float amount) {
    const IRECT removed(R - amount, T, R, B);
    R -= amount;
    return removed;
  }
};

enum class EAlign { Near, Center, Far };

struct IText {
  float mSize;
  IColor mFGColor;
  EAlign mAlign;

  IText(float size, const IColor& color, const char*, EAlign align)
      : mSize(size), mFGColor(color), mAlign(align) {}
};

struct IMouseMod {
  bool S = false;
};

struct IBlend;

// Defined in tools/web/canvas.js.
extern "C" {
void canvasFill(float x, float y, float width, float height, float radius, int red, int green,
                int blue, int alpha);
void canvasStroke(float x, float y, float width, float height, float radius, float lineWidth,
                  int red, int green, int blue, int alpha);
void canvasLine(float x1, float y1, float x2, float y2, float lineWidth, int red, int green,
                int blue, int alpha);
void canvasText(const char* text, float size, int align, float x, float y, int red, int green,
                int blue, int alpha);
}

class IGraphics {
 public:
  void* GetDrawContext() { return this; }
  void FillRect(const IColor& c, const IRECT& r) {
    canvasFill(r.L, r.T, r.W(), r.H(), 0.0F, c.R, c.G, c.B, c.A);
  }
  void FillRoundRect(const IColor& c, const IRECT& r, float radius) {
    canvasFill(r.L, r.T, r.W(), r.H(), radius, c.R, c.G, c.B, c.A);
  }
  void DrawRect(const IColor& c, const IRECT& r, const IBlend* = nullptr, float width = 1.0F) {
    canvasStroke(r.L, r.T, r.W(), r.H(), 0.0F, width, c.R, c.G, c.B, c.A);
  }
  void DrawRoundRect(const IColor& c, const IRECT& r, float radius, const IBlend* = nullptr,
                     float width = 1.0F) {
    canvasStroke(r.L, r.T, r.W(), r.H(), radius, width, c.R, c.G, c.B, c.A);
  }
  void DrawLine(const IColor& c, float x1, float y1, float x2, float y2, const IBlend* = nullptr,
                float width = 1.0F) {
    canvasLine(x1, y1, x2, y2, width, c.R, c.G, c.B, c.A);
  }
  void DrawText(const IText& text, const char* string, const IRECT& r) {
    const float x = text.mAlign == EAlign::Near  ? r.L
                    : text.mAlign == EAlign::Far ? r.R
                                                 : 0.5F * (r.L + r.R);
    const IColor& c = text.mFGColor;
    canvasText(string, text.mSize, static_cast<int>(text.mAlign), x, 0.5F * (r.T + r.B), c.R, c.G,
               c.B, c.A);
  }
};

class IControl {
 public:
  explicit IControl(const IRECT& bounds) : mRECT(bounds) {}
  virtual ~IControl() = default;

  virtual void Draw(IGraphics& graphics) = 0;
  virtual void OnMouseWheel(float, float, const IMouseMod&, float) {}
  virtual void OnMouseOver(float, float, const IMouseMod&) { mMouseIsOver = true; }
  virtual void OnMouseOut() { mMouseIsOver = false; }
  virtual void OnResize() {}

  void SetDirty(bool) { mDirty = true; }
  void SetRECT(const IRECT& bounds) {
    mRECT = bounds;
    OnResize();
  }
  bool TakeDirty() {
    const bool dirty = mDirty;
    mDirty = false;
    return dirty;
  }

 protected:
  IRECT mRECT;
  bool mMouseIsOver = false;

 private:
  bool mDirty = true;
};

}  // namespace iplug::igraphics
