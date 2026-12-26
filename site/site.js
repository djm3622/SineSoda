// Theme: follows the visitor's choice, the system setting, or the page this one is embedded in.
(function () {
  var root = document.documentElement;
  var toggle = document.querySelector('.theme-toggle');
  var systemTheme = window.matchMedia('(prefers-color-scheme: dark)');

  function currentTheme() {
    var chosen = root.getAttribute('data-theme');
    if (chosen === 'light' || chosen === 'dark') return chosen;
    return systemTheme.matches ? 'dark' : 'light';
  }

  function labelToggle() {
    var action = currentTheme() === 'dark' ? 'Switch to light mode' : 'Switch to dark mode';
    toggle.setAttribute('aria-label', action);
    toggle.setAttribute('title', action);
  }

  function applyTheme(theme) {
    if (theme === 'light' || theme === 'dark') root.setAttribute('data-theme', theme);
    else root.removeAttribute('data-theme');
    labelToggle();
  }

  toggle.addEventListener('click', function () {
    var theme = currentTheme() === 'dark' ? 'light' : 'dark';
    applyTheme(theme);
    try {
      localStorage.setItem('david-millard-theme', theme);
    } catch (error) {
      // The theme still applies to this visit when storage is unavailable.
    }
  });
  systemTheme.addEventListener('change', labelToggle);
  window.addEventListener('storage', function (event) {
    if (event.key === 'david-millard-theme') applyTheme(event.newValue);
  });
  window.addEventListener('message', function (event) {
    if (event.data && event.data.type === 'theme') applyTheme(event.data.theme);
  });

  if (window.parent !== window) {
    // GitHub refuses to load inside a frame, so its pages open in a new tab.
    document.querySelectorAll('a[href^="https://github.com/"]').forEach(function (link) {
      if (link.href.indexOf('/download/') === -1) {
        link.target = '_blank';
        link.rel = 'noopener';
      }
    });
    try {
      var parentRoot = window.parent.document.documentElement;
      var sync = function () { applyTheme(parentRoot.getAttribute('data-theme')); };
      new MutationObserver(sync).observe(parentRoot, { attributes: true, attributeFilter: ['data-theme'] });
      root.classList.add('is-embedded');
      sync();
    } catch (error) {
      // Cross-origin embeds keep their own toggle.
    }
  }
  labelToggle();

  // The hairline under the header appears once the page has scrolled.
  var header = document.querySelector('.site-header');
  var markScroll = function () { header.classList.toggle('is-scrolled', window.scrollY > 4); };
  window.addEventListener('scroll', markScroll, { passive: true });
  markScroll();
}());

// The plug-in window. The menus and sliders are here; a worker runs the plug-in's
// analysis and drawing code (tools/web) on a looping phrase and draws the display.
(function () {
  var form = document.querySelector('.live');
  var plugin = form.querySelector('.plugin');
  var display = form.querySelector('.display');
  var canvas = display.querySelector('canvas');
  var title = document.getElementById('transform-name');
  var abouts = form.querySelectorAll('[data-about]');
  var inputs = form.querySelectorAll('[data-parameter]');

  if (!window.Worker || !window.WebAssembly || !canvas.transferControlToOffscreen) return;

  // Ranges, steps and curves from the SineSoda constructor in src/plugin/SineSoda.cpp.
  function power(exponent) {
    return {
      value: function (position, low, high) { return low + Math.pow(position, exponent) * (high - low); },
      position: function (value, low, high) { return Math.pow((value - low) / (high - low), 1 / exponent); },
    };
  }
  var exponential = {
    value: function (position, low, high) { return low * Math.pow(high / low, position); },
    position: function (value, low, high) { return Math.log(value / low) / Math.log(high / low); },
  };
  var SLIDERS = {
    4: { start: 192, low: 24, high: 512, step: 1, unit: '', curve: power(1) },
    6: { start: 20, low: 10, high: 2000, step: 1, unit: ' Hz', curve: power(3) },
    7: { start: 20000, low: 1000, high: 24000, step: 10, unit: ' Hz', curve: exponential },
    8: { start: 1, low: 0.25, high: 4, step: 0.01, unit: ' x', curve: power(1) },
    9: { start: 0, low: 0, high: 200, step: 0.1, unit: ' Hz', curve: power(2) },
    10: { start: -96, low: -160, high: -24, step: 1, unit: ' dBFS', curve: power(1) },
    11: { start: 6, low: -24, high: 12, step: 0.5, unit: ' dBFS', curve: power(1) },
    15: { start: 0, low: -100, high: 100, step: 0.1, unit: ' cents', curve: power(1) },
  };
  var DISPLAY_SCALE = 13;
  var TRANSFORM = 0;
  var LOGARITHMIC = 1;
  var CHROMA = 12;

  var worker = new Worker('player/player.js?v=1');
  var values = new Array(16).fill(0);

  function read(input) {
    var index = input.dataset.parameter;
    var slider = SLIDERS[index];
    var text;
    if (slider) {
      var value = slider.curve.value(Number(input.value), slider.low, slider.high);
      value = Math.min(Math.max(Math.round(value / slider.step) * slider.step, slider.low), slider.high);
      values[index] = value;
      text = value.toFixed(slider.step >= 1 ? 0 : slider.step === 0.01 ? 2 : 1).replace(/^-(0\.?0*)$/, '$1') + slider.unit;
      input.nextElementSibling.textContent = text;
      input.setAttribute('aria-valuetext', text);
      input.style.setProperty('--fill', input.value * 100 + '%');
    } else if (input.type === 'checkbox') {
      values[index] = input.checked ? 1 : 0;
      input.previousElementSibling.textContent = input.checked ? 'Paused' : 'Live';
    } else {
      values[index] = input.selectedIndex;
      input.previousElementSibling.textContent = input.options[input.selectedIndex].text;
    }
  }

  function reset(input) {
    var slider = SLIDERS[input.dataset.parameter];
    input.value = slider.curve.position(slider.start, slider.low, slider.high);
  }

  function sendParameters() { worker.postMessage({ type: 'parameters', values: values }); }

  function sendPhrase() {
    worker.postMessage({ type: 'phrase', phrase: Number(form.elements.phrase.value) });
  }

  // The plug-in's window is never narrower than this; a phone shows it smaller.
  var NARROWEST = 520;
  var zoom = 1;

  function resize() {
    var box = display.getBoundingClientRect();
    if (!box.width) return;
    var density = Math.min(window.devicePixelRatio || 1, 2);
    zoom = Math.min(1, box.width / NARROWEST);
    worker.postMessage({
      type: 'resize',
      width: box.width / zoom,
      height: box.height / zoom,
      pixelWidth: Math.round(box.width * density),
      pixelHeight: Math.round(box.height * density),
    });
  }

  form.addEventListener('input', function (event) {
    if (event.target.name === 'phrase') {
      sendPhrase();
      return;
    }
    read(event.target);
    if (Number(event.target.dataset.parameter) === TRANSFORM) {
      title.textContent = event.target.options[event.target.selectedIndex].text;
      abouts.forEach(function (about) { about.hidden = Number(about.dataset.about) !== values[TRANSFORM]; });
    }
    sendParameters();
  });
  form.addEventListener('submit', function (event) { event.preventDefault(); });
  form.addEventListener('dblclick', function (event) {
    if (event.target.type !== 'range') return;
    reset(event.target);
    read(event.target);
    sendParameters();
  });

  function pointer(event, inside) {
    var box = canvas.getBoundingClientRect();
    return { type: 'pointer', x: (event.clientX - box.left) / zoom, y: (event.clientY - box.top) / zoom, inside: inside };
  }
  canvas.addEventListener('pointermove', function (event) { worker.postMessage(pointer(event, true)); });
  canvas.addEventListener('pointerleave', function (event) { worker.postMessage(pointer(event, false)); });
  // As in the plug-in, the wheel moves through the notes unless all of them are shown.
  canvas.addEventListener('wheel', function (event) {
    if (values[DISPLAY_SCALE] === LOGARITHMIC || values[TRANSFORM] === CHROMA || event.ctrlKey) return;
    var message = pointer(event, true);
    var delta = event.deltaY || event.deltaX; // Shift turns the wheel sideways on some systems.
    event.preventDefault();
    message.type = 'wheel';
    message.delta = -delta / (event.deltaMode === 0 ? 40 : 1);
    message.fine = event.shiftKey;
    worker.postMessage(message);
  }, { passive: false });

  var visible = true;
  function run() { worker.postMessage({ type: 'run', running: visible && !document.hidden }); }
  document.addEventListener('visibilitychange', run);
  new IntersectionObserver(function (entries) {
    visible = entries[entries.length - 1].isIntersecting;
    run();
  }).observe(display);

  worker.onmessage = function () {
    form.classList.add('is-running');
    plugin.disabled = false;
  };

  inputs.forEach(function (input) {
    if (input.type === 'range') reset(input);
    if (input.type === 'checkbox') input.checked = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    read(input);
  });
  var surface = canvas.transferControlToOffscreen();
  worker.postMessage({ type: 'canvas', canvas: surface }, [surface]);
  sendPhrase();
  sendParameters();
  new ResizeObserver(resize).observe(display);
  run();
}());

// Clips play while they are on screen. Each has a pause button, and none starts on
// its own for visitors who ask for reduced motion.
(function () {
  var still = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
  var observer = 'IntersectionObserver' in window && new IntersectionObserver(function (entries) {
    entries.forEach(function (entry) {
      var video = entry.target;
      if (!entry.isIntersecting) video.pause();
      else if (!video.dataset.stopped) play(video);
    });
  }, { threshold: 0.25 });

  function play(video) {
    var attempt = video.play();
    if (attempt) attempt.catch(function () {}); // Low Power Mode can refuse; the button still works.
  }

  document.querySelectorAll('.clip video').forEach(function (video) {
    var button = document.createElement('button');
    var label = function () { button.textContent = video.paused ? 'Play' : 'Pause'; };
    button.type = 'button';
    button.addEventListener('click', function () {
      if (video.paused) {
        delete video.dataset.stopped;
        play(video);
      } else {
        video.dataset.stopped = 'true';
        video.pause();
      }
    });
    video.muted = true;
    video.addEventListener('play', label);
    video.addEventListener('pause', label);
    video.after(button);
    label();
    if (still || !observer) video.dataset.stopped = 'true';
    if (observer) observer.observe(video);
  });
}());
