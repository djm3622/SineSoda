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

// Transform viewer: any transform on any of the three phrases, under a piano roll
// that shares its time axis.
(function () {
  var LOOP = 5.12; // seconds in every image
  var LOW = 20;
  var HIGH = 20000;
  var NAMES = ['C', 'C♯', 'D', 'D♯', 'E', 'F', 'F♯', 'G', 'G♯', 'A', 'A♯', 'B'];
  var BLACK = [1, 3, 6, 8, 10];
  var SVG = 'http://www.w3.org/2000/svg';

  var pane = document.querySelector('.pane');
  var plot = pane.querySelector('.plot');
  var roll = pane.querySelector('.roll');
  var keys = pane.querySelector('.keys');
  var hertz = pane.querySelector('.frequency');
  var reading = pane.querySelector('.reading');
  var transport = pane.querySelector('.transport');
  var playhead = pane.querySelector('.playhead');
  var title = document.getElementById('transform-name');
  var abouts = pane.querySelectorAll('[data-about]');
  var cross = document.createElement('div');
  var hertzLabels = hertz.innerHTML;
  var request = 0;
  var notes = [];
  var keyFor = {};
  var chroma = false;

  // The same phrases as makeNoteEvents() in tools/site_visuals.cpp: start, length, MIDI note.
  function phrase(sound) {
    var events = [];
    var step;
    if (sound === 'chords') {
      step = LOOP / 4;
      [[36, 43, 48, 52, 59, 62], [38, 45, 48, 53, 57, 64], [29, 36, 41, 45, 52, 55], [31, 38, 41, 47, 52, 57]]
        .forEach(function (chord, i) {
          chord.forEach(function (note) { events.push([i * step, step * 0.91, note]); });
        });
    } else if (sound === 'arpeggios') {
      step = LOOP / 20;
      [48, 52, 55, 59, 62, 45, 48, 52, 55, 59, 41, 45, 48, 52, 55, 43, 47, 50, 53, 57]
        .forEach(function (note, i) { events.push([i * step, step * 1.42, note]); });
    } else {
      step = LOOP / 24;
      for (var i = 0; i < 24; i++) {
        var note = 36 + i + (i % 6 === 5 ? 12 : 0);
        events.push([i * step, step * (i % 4 === 0 ? 0.82 : 0.34), note]);
        if (i % 6 === 0) events.push([i * step, step * 0.18, note + 19]);
      }
    }
    return events;
  }

  function drawRoll() {
    var events = phrase(pane.elements.sound.value);
    var pitches = events.map(function (event) { return event[2]; });
    var low = Math.min.apply(null, pitches) - 4;
    var high = Math.max.apply(null, pitches) + 5;
    roll.replaceChildren();
    notes = events.map(function (event) {
      var bar = document.createElement('i');
      bar.style.left = event[0] / LOOP * 100 + '%';
      bar.style.width = Math.min(event[1], LOOP - event[0]) / LOOP * 100 + '%';
      bar.style.bottom = (event[2] - low) / (high - low) * 100 + '%';
      roll.append(bar);
      return { start: event[0], end: event[0] + event[1], pitch: event[2], bar: bar };
    });
  }

  function noteOf(frequency) { return 69 + 12 * Math.log2(frequency / 440); }

  function drawKeys() {
    var bottom = chroma ? -0.5 : noteOf(LOW);
    var top = chroma ? 11.5 : noteOf(HIGH);
    keys.replaceChildren();
    keyFor = {};
    keys.classList.toggle('is-octave', chroma);
    keys.setAttribute('viewBox', '0 0 26 ' + (top - bottom));
    // White keys first, so that the black ones sit on top of them.
    [false, true].forEach(function (black) {
      for (var note = Math.ceil(bottom - 0.5); note <= top + 0.5; note++) {
        if ((BLACK.indexOf((note + 120) % 12) !== -1) !== black) continue;
        var key = document.createElementNS(SVG, 'rect');
        key.setAttribute('y', top - note - 0.5);
        key.setAttribute('width', black ? 17 : 26);
        key.setAttribute('height', 1);
        if (black) key.setAttribute('class', 'black');
        keys.append(key);
        keyFor[note] = key;
      }
    });
    hertz.innerHTML = chroma ? '' : hertzLabels;
    if (chroma) {
      NAMES.forEach(function (name, i) {
        var label = document.createElement('span');
        label.textContent = name;
        label.style.bottom = (i + 0.5) / 12 * 100 + '%';
        hertz.append(label);
      });
    }
  }

  /* Playback */

  var reduced = window.matchMedia('(prefers-reduced-motion: reduce)');
  var playing = !reduced.matches;
  var visible = true;
  var clock = 0;
  var last = 0;
  var frame = 0;
  var width = 0;

  function paint() {
    var sounding = {};
    playhead.firstElementChild.style.transform = 'translateX(' + (clock / LOOP * width).toFixed(1) + 'px)';
    notes.forEach(function (note) {
      // The last arpeggio note rings on into the next pass.
      var on = (clock >= note.start && clock < note.end) || clock + LOOP < note.end;
      note.bar.classList.toggle('on', on);
      if (on) sounding[chroma ? note.pitch % 12 : note.pitch] = true;
    });
    Object.keys(keyFor).forEach(function (note) {
      keyFor[note].classList.toggle('on', Boolean(sounding[note]));
    });
  }

  function tick(now) {
    clock = (clock + Math.min(now - last, 100) / 1000) % LOOP;
    last = now;
    paint();
    frame = window.requestAnimationFrame(tick);
  }

  function run() {
    window.cancelAnimationFrame(frame);
    transport.textContent = playing ? 'Pause' : 'Play';
    transport.classList.toggle('is-paused', !playing);
    if (playing && visible) {
      last = performance.now();
      frame = window.requestAnimationFrame(tick);
    }
  }

  transport.addEventListener('click', function () {
    playing = !playing;
    run();
  });
  new IntersectionObserver(function (entries) {
    visible = entries[entries.length - 1].isIntersecting;
    run();
  }).observe(plot);
  new ResizeObserver(function () {
    width = plot.clientWidth;
    paint();
  }).observe(plot);

  /* Choosing a view */

  function source(sound, transform) {
    return 'assets/compare/' + sound + '-' + transform + '.webp?v=2';
  }

  function chosen(name) {
    return pane.querySelector('input[name="' + name + '"]:checked');
  }

  function labelOf(name) { return chosen(name).nextElementSibling.textContent; }

  function describe() { reading.textContent = chosen('transform').dataset.settings; }

  function show(event) {
    var transform = pane.elements.transform.value;
    var current = ++request;
    var image = new Image(1440, 600);
    image.alt = labelOf('transform') + ' spectrogram of the ' + labelOf('sound').toLowerCase();

    title.textContent = labelOf('transform');
    abouts.forEach(function (about) { about.hidden = about.dataset.about !== transform; });
    describe();
    if (event.target.name === 'sound') {
      clock = 0;
      drawRoll();
      paint();
    }

    image.onload = function () {
      if (current !== request) return; // A later choice has already replaced this one.
      var previous = plot.querySelectorAll('img');
      var finish = function () { previous.forEach(function (old) { old.remove(); }); };
      if (chroma !== (transform === 'chroma')) {
        chroma = !chroma;
        drawKeys();
        paint();
      }
      image.className = 'incoming';
      previous[previous.length - 1].after(image);
      if (getComputedStyle(image).animationName === 'none') finish();
      else image.addEventListener('animationend', finish, { once: true });
    };
    image.src = source(pane.elements.sound.value, transform);
  }

  pane.addEventListener('change', show);
  pane.addEventListener('submit', function (event) { event.preventDefault(); });

  // Fetch a view as soon as the pointer reaches its name, so the change is immediate.
  pane.addEventListener('pointerover', function (event) {
    var input = event.target;
    if (input.name === 'transform') new Image().src = source(pane.elements.sound.value, input.value);
    if (input.name === 'sound') new Image().src = source(input.value, pane.elements.transform.value);
  });

  /* Reading a point on the plot */

  cross.className = 'cross';
  cross.hidden = true;
  plot.append(cross);
  plot.addEventListener('pointermove', function (event) {
    var box = plot.getBoundingClientRect();
    var x = Math.min(Math.max((event.clientX - box.left) / box.width, 0), 1);
    var y = Math.min(Math.max(1 - (event.clientY - box.top) / box.height, 0), 1);
    var time = (x * LOOP).toFixed(2) + ' s';
    cross.hidden = false;
    cross.style.top = (1 - y) * 100 + '%';
    if (chroma) {
      reading.textContent = NAMES[Math.min(Math.floor(y * 12), 11)] + ', ' + time;
      return;
    }
    var frequency = LOW * Math.pow(HIGH / LOW, y);
    var note = Math.round(noteOf(frequency));
    reading.textContent = NAMES[note % 12] + (Math.floor(note / 12) - 1) + ', ' +
      (frequency < 1000 ? frequency.toFixed(1) + ' Hz' : (frequency / 1000).toFixed(2) + ' kHz') + ', ' + time;
  });
  plot.addEventListener('pointerleave', function () {
    cross.hidden = true;
    describe();
  });

  drawRoll();
  drawKeys();
  transport.hidden = false;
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
