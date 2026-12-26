#pragma once

// The few NanoVG calls SpectrogramControl makes to show its raster, drawn on
// the canvas by canvas.js instead.

struct NVGcontext;

struct NVGpaint {
  int image = 0;
  float x = 0.0F;
  float y = 0.0F;
  float width = 0.0F;
  float height = 0.0F;
};

extern "C" {
void canvasPutImage(int width, int height, const unsigned char* pixels);
void canvasDrawImage(float x, float y, float width, float height);
}

inline int rasterWidth = 0;
inline int rasterHeight = 0;
inline NVGpaint fillPaint;

inline int nvgCreateImageRGBA(NVGcontext*, int width, int height, int, const unsigned char* data) {
  rasterWidth = width;
  rasterHeight = height;
  canvasPutImage(width, height, data);
  return 1;
}
inline void nvgUpdateImage(NVGcontext*, int, const unsigned char* data) {
  canvasPutImage(rasterWidth, rasterHeight, data);
}
inline void nvgDeleteImage(NVGcontext*, int) {}
inline NVGpaint nvgImagePattern(NVGcontext*, float x, float y, float width, float height, float,
                                int image, float) {
  return {image, x, y, width, height};
}
inline void nvgSave(NVGcontext*) {}
inline void nvgRestore(NVGcontext*) {}
inline void nvgBeginPath(NVGcontext*) {}
inline void nvgRect(NVGcontext*, float, float, float, float) {}
inline void nvgFillPaint(NVGcontext*, NVGpaint paint) { fillPaint = paint; }
inline void nvgFill(NVGcontext*) {
  canvasDrawImage(fillPaint.x, fillPaint.y, fillPaint.width, fillPaint.height);
}
