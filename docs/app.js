const $ = (id) => document.getElementById(id);
const root = document.documentElement;
const still = matchMedia('(prefers-reduced-motion: reduce)');

// The desktop: real wallpapers that play, hold still or unload as you scroll, like the app does.
(() => {
  const costs = { 'ferrofluid': '0.0% CPU, 16% GPU', 'fluted-glass': '0.2% CPU, 15% GPU', 'raked-sand': '0.5% CPU, 14% GPU', 'satin': '0.6% CPU, 16% GPU' };
  const desk = $('desk'), stage = $('stage'), monitor = $('monitor'), bar = $('bar'), pause = $('pause');
  const videos = [...document.querySelectorAll('video[data-wall]')];
  const picks = [...document.querySelectorAll('[data-pick]')];
  const panels = [...document.querySelectorAll('.panel')];
  let wall = 'ferrofluid', state = 'play', paused = still.matches, inView = true, held = 0;

  const update = () => {
    stage.dataset.state = state;
    const play = state === 'play' && !paused && !held && inView && !document.hidden;
    for (const v of videos) {
      const on = v.dataset.wall === wall;
      v.classList.toggle('on', on);
      if (on && play) v.play().catch(() => {}); else v.pause();
    }
    $('state').textContent = state === 'game' ? 'Unloaded' : state === 'still' || paused ? 'Paused' : 'Playing';
    $('cost').textContent = state !== 'play' || paused ? '0.0% CPU, 0% GPU' : costs[wall];
    pause.classList.toggle('paused', paused);
    pause.setAttribute('aria-label', paused ? 'Play the wallpaper' : 'Pause the wallpaper');
  };

  picks.forEach((b) => b.addEventListener('click', () => {
    wall = b.dataset.pick;
    root.dataset.wall = wall;
    $('wall-name').textContent = b.title;
    picks.forEach((x) => x.setAttribute('aria-pressed', String(x === b)));
    update();
    document.querySelector('meta[name=theme-color]').content = getComputedStyle(root).getPropertyValue('--sky').trim();
  }));
  pause.addEventListener('click', () => { paused = !paused; update(); });

  // A video is slow to resize, even a paused one. While the monitor moves, show a copy of its current frame.
  const hold = () => {
    const v = videos.find((x) => x.dataset.wall === wall);
    if (!held) {
      if (v.readyState < 2) return;
      $('frame').getContext('2d').drawImage(v, 0, 0, 1600, 1000);
      monitor.classList.add('held');
    }
    clearTimeout(held);
    const first = !held;
    held = setTimeout(() => { held = 0; monitor.classList.remove('held'); update(); }, 150);
    if (first) update();
  };

  // Only transforms and opacity change while scrolling: resizing the monitor itself drops frames.
  let full, dock, last = 0;
  const measure = () => {
    const W = stage.clientWidth, H = stage.clientHeight, phone = W <= 860;
    const w = monitor.offsetWidth, h = monitor.offsetHeight, x = monitor.offsetLeft, y = monitor.offsetTop;
    const top = phone ? H * 0.54 : 0;
    const s = phone ? Math.max(W / w, (H - top) / h) : Math.max(W / w, H / h) * 1.16;
    const left = phone ? Math.min(0, Math.max(W - w * s, W * 0.64 - w * s * 0.72)) : 0;
    full = { s, x: left + (w * s) / 2 - x - w / 2, y: top + (H - top) / 2 - y - h / 2 };
    dock = { x: (W - bar.offsetWidth) / 2 - bar.offsetLeft, y: H - 12 - bar.offsetHeight - bar.offsetTop };
    scroll();
  };
  const scroll = () => {
    const h = innerHeight, y = -desk.getBoundingClientRect().top;
    const between = (a, b) => Math.min(1, Math.max(0, (y / h - a) / (b - a)));
    const p = still.matches ? Math.round(between(0.1, 0.6)) : between(0.1, 0.6), q = 1 - p;
    monitor.style.transform = `translate(${full.x * q}px, ${full.y * q}px) scale(${1 + (full.s - 1) * q})`;
    bar.style.transform = `translate(${dock.x * q}px, ${dock.y * q}px)`;
    $('scrim').style.opacity = q;
    $('reading').style.opacity = Math.max(0, p * 3 - 2);
    $('hero').style.opacity = 1 - between(0.05, 0.3);
    const now = panels.findLast((e) => e.getBoundingClientRect().top < h * 0.5)?.dataset.state || 'play';
    if (now !== state) { state = now; update(); }
    if (p !== last && !still.matches) hold();
    last = p;
  };
  addEventListener('scroll', scroll, { passive: true });
  new ResizeObserver(measure).observe(stage);
  new IntersectionObserver(([e]) => { inView = e.isIntersecting; update(); }).observe(desk);
  document.addEventListener('visibilitychange', update);
  still.addEventListener('change', () => { paused = still.matches; update(); scroll(); });

  const tick = () => { $('clock').textContent = new Date().toLocaleString([], { weekday: 'short', hour: 'numeric', minute: '2-digit' }); };
  tick(); setInterval(tick, 10000);
  measure(); update();
})();

// Try a pointer: the same images the app gives Windows, with the same click points.
(() => {
  const area = $('pointers'), list = [...document.querySelectorAll('[data-pointer]')];
  const use = (name) => {
    const url = (role) => `url("assets/pointers/${name}-${role}-48.png")`;
    area.style.setProperty('--arrow', `${url('arrow')} 6 5, auto`);
    area.style.setProperty('--hand', `${url('hand')} 19 5, pointer`);
    list.forEach((b) => b.setAttribute('aria-pressed', String(b.dataset.pointer === name)));
  };
  list.forEach((b) => b.addEventListener('click', () => use(b.dataset.pointer)));
  use('glass');
})();

// Explain the SmartScreen warning when a download starts. The download itself carries on as normal.
(() => {
  const dialog = $('warning');
  const show = (downloading) => { $('started').hidden = !downloading; dialog.showModal(); dialog.scrollTop = 0; };
  document.querySelectorAll('[data-download]').forEach((a) => a.addEventListener('click', () => show(true)));
  $('show-warning').addEventListener('click', () => show(false));
  dialog.addEventListener('click', (e) => { if (e.target === dialog) dialog.close(); });
})();
