// Draws the plug-in's display on the canvas that site.js hands over.
var context;
var canvas;
var scale = 1;
var running = false;
var last = 0;
var ready = false;
var shown = false;
var waiting = [];

function frame(now) {
  var elapsed = running && last ? Math.min((now - last) / 1000, 0.1) : 0;
  last = now;
  if (_tick(elapsed)) {
    context.setTransform(scale, 0, 0, scale, 0, 0);
    _draw();
    if (!shown) {
      shown = true;
      postMessage('shown');
    }
  }
  if (running) requestAnimationFrame(frame);
}

var handlers = {
  canvas: function (message) {
    canvas = message.canvas;
    context = canvas.getContext('2d', { alpha: false });
  },
  // `width` and `height` are in the plug-in's units.
  resize: function (message) {
    canvas.width = message.pixelWidth;
    canvas.height = message.pixelHeight;
    scale = message.pixelWidth / message.width;
    _resize(message.width, message.height);
  },
  parameters: function (message) {
    message.values.forEach(function (value, index) { _setParameter(index, value); });
  },
  phrase: function (message) { _setPhrase(message.phrase); },
  pointer: function (message) { _pointer(message.x, message.y, message.inside); },
  wheel: function (message) { _wheel(message.x, message.y, message.delta, message.fine); },
  run: function (message) {
    if (running === message.running) return;
    running = message.running;
    last = 0;
    if (running) requestAnimationFrame(frame);
  },
};

function handle(message) { handlers[message.type](message); }

onmessage = function (event) {
  if (ready) handle(event.data);
  else waiting.push(event.data);
};

Module.onRuntimeInitialized = function () {
  var font = new FontFace('SineSodaSans', 'url(../fonts/roboto-regular.woff2)');
  self.fonts.add(font);
  font.load().catch(function () {}).then(function () {
    ready = true;
    waiting.forEach(handle);
  });
};
