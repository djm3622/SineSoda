// Drawing calls of tools/web/include, on the canvas `context` of worker.js.
addToLibrary({
  $color: function (red, green, blue, alpha) {
    return 'rgba(' + red + ',' + green + ',' + blue + ',' + alpha / 255 + ')';
  },

  canvasFill__deps: ['$color'],
  canvasFill: function (x, y, width, height, radius, red, green, blue, alpha) {
    context.fillStyle = color(red, green, blue, alpha);
    context.beginPath();
    context.roundRect(x, y, width, height, radius);
    context.fill();
  },

  canvasStroke__deps: ['$color'],
  canvasStroke: function (x, y, width, height, radius, lineWidth, red, green, blue, alpha) {
    context.strokeStyle = color(red, green, blue, alpha);
    context.lineWidth = lineWidth;
    context.beginPath();
    context.roundRect(x, y, width, height, radius);
    context.stroke();
  },

  canvasLine__deps: ['$color'],
  canvasLine: function (x1, y1, x2, y2, lineWidth, red, green, blue, alpha) {
    context.strokeStyle = color(red, green, blue, alpha);
    context.lineWidth = lineWidth;
    context.beginPath();
    context.moveTo(x1, y1);
    context.lineTo(x2, y2);
    context.stroke();
  },

  // NanoVG sizes text by the font's line height and centres it between the
  // ascender and descender. In this Roboto those are 2146 and -555, and the em is 2048.
  canvasText__deps: ['$color', '$UTF8ToString'],
  canvasText: function (text, size, align, x, y, red, green, blue, alpha) {
    context.font = size * 2048 / 2701 + 'px SineSodaSans';
    context.textAlign = ['left', 'center', 'right'][align];
    context.fillStyle = color(red, green, blue, alpha);
    context.fillText(UTF8ToString(text), x, y + size * (2146 - 555) / 2 / 2701);
  },

  $raster: null,
  canvasPutImage__deps: ['$raster'],
  canvasPutImage: function (width, height, pixels) {
    if (!raster || raster.width !== width || raster.height !== height) {
      raster = new OffscreenCanvas(width, height);
    }
    var bytes = new Uint8ClampedArray(HEAPU8.subarray(pixels, pixels + width * height * 4));
    raster.getContext('2d').putImageData(new ImageData(bytes, width, height), 0, 0);
  },

  canvasDrawImage__deps: ['$raster'],
  canvasDrawImage: function (x, y, width, height) {
    context.drawImage(raster, x, y, width, height);
  },
});
