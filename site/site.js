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

// Transform viewer: any transform on any of the three phrases.
(function () {
  var form = document.querySelector('.controls');
  var plot = document.querySelector('.plot');
  var title = document.getElementById('transform-name');
  var abouts = form.querySelectorAll('[data-about]');
  var axes = document.querySelectorAll('[data-axis]');
  var request = 0;

  function source(sound, transform) {
    return 'assets/compare/' + sound + '-' + transform + '.webp';
  }

  function labelOf(name) {
    return form.querySelector('input[name="' + name + '"]:checked + span').textContent;
  }

  function show() {
    var sound = form.elements.sound.value;
    var transform = form.elements.transform.value;
    var current = ++request;
    var image = new Image(1440, 600);
    image.alt = labelOf('transform') + ' spectrogram of the ' + labelOf('sound').toLowerCase();

    title.textContent = labelOf('transform');
    abouts.forEach(function (about) { about.hidden = about.dataset.about !== transform; });

    image.onload = function () {
      if (current !== request) return; // A later choice has already replaced this one.
      var previous = plot.querySelectorAll('img');
      var finish = function () { previous.forEach(function (old) { old.remove(); }); };
      axes.forEach(function (axis) {
        axis.hidden = (axis.dataset.axis === 'notes') !== (transform === 'chroma');
      });
      image.className = 'incoming';
      previous[previous.length - 1].after(image);
      plot.classList.remove('is-sweeping');
      void plot.offsetWidth; // Restarts the edge animation.
      plot.classList.add('is-sweeping');
      if (getComputedStyle(image).animationName === 'none') finish();
      else image.addEventListener('animationend', finish, { once: true });
    };
    image.src = source(sound, transform);
  }

  form.addEventListener('change', show);
  form.addEventListener('submit', function (event) { event.preventDefault(); });

  // Fetch a view as soon as the pointer reaches its button, so the change is immediate.
  form.addEventListener('pointerover', function (event) {
    var input = event.target;
    if (input.name === 'transform') new Image().src = source(form.elements.sound.value, input.value);
    if (input.name === 'sound') new Image().src = source(input.value, form.elements.transform.value);
  });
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
