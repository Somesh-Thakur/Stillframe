// Hero demo: a small live wallpaper (an original dusk-ocean scene) that unloads when a "game" opens.
(() => {
  const canvas = document.getElementById('wall');
  const screen = document.getElementById('screen');
  const toggle = document.getElementById('toggle');
  const meter = document.getElementById('meter');
  const meterText = document.getElementById('meter-text');
  const still = window.matchMedia('(prefers-reduced-motion: reduce)').matches;

  const gl = canvas.getContext('webgl', { antialias: false, premultipliedAlpha: false });
  let draw = () => {};
  if (gl) {
    const vs = 'attribute vec2 p;void main(){gl_Position=vec4(p,0.,1.);}';
    const fs = `precision mediump float;
uniform vec2 r;uniform float t;
float h(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}
void main(){
  vec2 uv=gl_FragCoord.xy/r; float a=r.x/r.y;
  vec3 top=vec3(.11,.10,.24), mid=vec3(.55,.33,.45), low=vec3(.98,.63,.45);
  vec3 c=mix(low,mid,smoothstep(.45,.62,uv.y)); c=mix(c,top,smoothstep(.62,1.,uv.y));
  vec2 m=vec2(.72*a,.74); float d=length(vec2(uv.x*a,uv.y)-m);
  c+=vec3(1.,.93,.8)*smoothstep(.065,.055,d)+vec3(1.,.7,.55)*.18*exp(-d*7.);
  vec2 sp=vec2(uv.x*a,uv.y)*70.; vec2 g=floor(sp); float s=h(g);
  float star=smoothstep(.09,0.,length(fract(sp)-.5-(vec2(h(g+3.),h(g+7.))-.5)*.6));
  c+=step(.985,s)*star*smoothstep(.6,.9,uv.y)*(.55+.45*sin(t*1.5+s*40.));
  float horizon=.5;
  for(int i=0;i<6;i++){
    float fi=float(i); float y=horizon-fi*.085;
    float w=y+.018*sin(uv.x*(6.+fi*2.)+t*(.35+fi*.12))+.01*sin(uv.x*17.-t*(.8+fi*.2)+fi);
    vec3 band=mix(vec3(.22,.27,.52),vec3(.07,.08,.2),fi/5.);
    if(uv.y<w) c=band+vec3(.25,.15,.1)*exp(-abs(uv.x-.72)*6.)*(1.-fi/6.)*.6;
  }
  gl_FragColor=vec4(c,1.);
}`;
    const sh = (type, src) => { const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s); return s; };
    const prog = gl.createProgram();
    gl.attachShader(prog, sh(gl.VERTEX_SHADER, vs));
    gl.attachShader(prog, sh(gl.FRAGMENT_SHADER, fs));
    gl.linkProgram(prog);
    gl.useProgram(prog);
    gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer());
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW);
    const loc = gl.getAttribLocation(prog, 'p');
    gl.enableVertexAttribArray(loc);
    gl.vertexAttribPointer(loc, 2, gl.FLOAT, false, 0, 0);
    const uR = gl.getUniformLocation(prog, 'r'), uT = gl.getUniformLocation(prog, 't');
    draw = (time) => {
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const w = Math.round(canvas.clientWidth * dpr), h = Math.round(canvas.clientHeight * dpr);
      if (canvas.width !== w || canvas.height !== h) { canvas.width = w; canvas.height = h; gl.viewport(0, 0, w, h); }
      gl.uniform2f(uR, w, h); gl.uniform1f(uT, time / 1000);
      gl.drawArrays(gl.TRIANGLES, 0, 3);
    };
  }

  // Like Stillframe itself: draw only while the wallpaper is visible on screen and not covered.
  let playing = false, visible = true, raf = 0;
  const loop = (t) => { draw(t); raf = requestAnimationFrame(loop); };
  const update = () => {
    cancelAnimationFrame(raf);
    if (!playing && visible && !still) raf = requestAnimationFrame(loop);
    else if (!playing) draw(8000);
  };
  new IntersectionObserver(([e]) => { visible = e.isIntersecting; update(); }).observe(screen);
  document.addEventListener('visibilitychange', () => { visible = !document.hidden; update(); });

  toggle.addEventListener('click', () => {
    playing = !playing;
    screen.classList.toggle('playing', playing);
    toggle.setAttribute('aria-pressed', String(playing));
    toggle.textContent = playing ? 'Close the game' : 'Launch a game';
    meter.classList.toggle('zero', playing);
    meterText.textContent = playing ? 'Unloaded: 0% CPU, 0% GPU' : 'Playing: 0.4% CPU, 6% GPU';
    // The canvas fades out while the game slides in, then the wallpaper stops drawing.
    setTimeout(() => screen.classList.toggle('unloaded', playing), playing ? 450 : 0);
    update();
  });

  update();
})();

// Explain the SmartScreen warning when a download starts (the download itself carries on as normal).
(() => {
  const dialog = document.getElementById('warning');
  const started = document.getElementById('started');
  const show = (downloading) => { started.hidden = !downloading; dialog.showModal(); dialog.scrollTop = 0; };
  document.querySelectorAll('[data-download]').forEach((a) => a.addEventListener('click', () => show(true)));
  document.getElementById('show-warning').addEventListener('click', () => show(false));
  dialog.addEventListener('click', (e) => { if (e.target === dialog) dialog.close(); });
})();
