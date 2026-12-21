// VFX layer: WebGL2 ambient field with a self-throttling performance governor, boot sequence, motion modes.
window.VFX = (() => {
  const LEVELS = [{ scale: 0.75, fps: 60 }, { scale: 0.5, fps: 30 }, { scale: 0.33, fps: 20 }];
  let canvas, gl, prog, uRes, uTime, uMouse, uInt, level = 1, forced = "auto", motion = "full";
  // Auto starts at balanced 30 FPS / half-resolution instead of spending GPU
  // budget on 60 FPS ambient effects while the user is working.
  let raf = 0, last = 0, acc = 0, ema = 33, slow = 0, mouse = [0.5, 0.5], target = [0.5, 0.5], paused = false, dead = false;
  const listeners = [];
  const VS = "#version 300 es\nin vec2 p;void main(){gl_Position=vec4(p,0.,1.);}";
  const FS = `#version 300 es
precision mediump float;
uniform vec2 uRes; uniform float uTime; uniform vec2 uMouse; uniform float uInt; out vec4 o;
float h(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}
float n(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h(i),h(i+vec2(1,0)),f.x),mix(h(i+vec2(0,1)),h(i+vec2(1,1)),f.x),f.y);}
void main(){
  vec2 p=(gl_FragCoord.xy-.5*uRes)/uRes.y; float t=uTime*.05;
  vec2 m=(uMouse-.5)*vec2(uRes.x/uRes.y,1.); float d=length(p-m);
  vec2 q=p*7.+vec2(n(p*2.+t),n(p*2.-t))*.9; q-=(p-m)*exp(-d*3.)*.6;
  vec2 g=abs(fract(q)-.5); float line=smoothstep(.47,.5,max(g.x,g.y));
  float fade=smoothstep(1.3,.0,length(p))*.55+.1; float glow=exp(-d*4.)*.25;
  float v=(line*.10+glow*.5)*fade; float grain=h(gl_FragCoord.xy+uTime)*.012;
  o=vec4(vec3(.031+(v+grain)*uInt),1.);
}`;

  function sh(type, src) { const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s); return gl.getShaderParameter(s, gl.COMPILE_STATUS) ? s : null; }
  function setup() {
    canvas = document.getElementById("bg"); if (!canvas) return false;
    gl = canvas.getContext("webgl2", { antialias: false, alpha: false, powerPreference: "low-power" });
    if (!gl) return false;
    const v = sh(gl.VERTEX_SHADER, VS), f = sh(gl.FRAGMENT_SHADER, FS); if (!v || !f) return false;
    prog = gl.createProgram(); gl.attachShader(prog, v); gl.attachShader(prog, f); gl.linkProgram(prog);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) return false;
    gl.useProgram(prog);
    const buf = gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER, buf);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW);
    const loc = gl.getAttribLocation(prog, "p"); gl.enableVertexAttribArray(loc); gl.vertexAttribPointer(loc, 2, gl.FLOAT, false, 0, 0);
    uRes = gl.getUniformLocation(prog, "uRes"); uTime = gl.getUniformLocation(prog, "uTime"); uMouse = gl.getUniformLocation(prog, "uMouse"); uInt = gl.getUniformLocation(prog, "uInt");
    canvas.addEventListener("webglcontextlost", e => { e.preventDefault(); dead = true; cancelAnimationFrame(raf); });
    window.addEventListener("pointermove", e => { target = [e.clientX / innerWidth, 1 - e.clientY / innerHeight]; }, { passive: true });
    window.addEventListener("resize", resize);
    document.addEventListener("visibilitychange", () => {
      if (document.hidden) { cancelAnimationFrame(raf); raf = 0; }
      else start();
    });
    return true;
  }
  function resize() {
    if (!canvas) return; const L = LEVELS[Math.min(level, LEVELS.length - 1)];
    canvas.width = Math.max(2, Math.floor(innerWidth * L.scale)); canvas.height = Math.max(2, Math.floor(innerHeight * L.scale));
    gl.viewport(0, 0, canvas.width, canvas.height);
  }
  function draw(time) {
    mouse[0] += (target[0] - mouse[0]) * 0.06; mouse[1] += (target[1] - mouse[1]) * 0.06;
    gl.uniform2f(uRes, canvas.width, canvas.height); gl.uniform1f(uTime, time / 1000);
    gl.uniform2f(uMouse, mouse[0], mouse[1]); gl.uniform1f(uInt, motion === "reduced" ? 0.6 : 1.0);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
  }
  function frame(now) {
    raf = requestAnimationFrame(frame);
    if (dead || paused || motion === "off" || document.hidden) { last = now; return; }
    const L = LEVELS[Math.min(level, LEVELS.length - 1)], minDt = 1000 / (motion === "reduced" ? Math.min(L.fps, 30) : L.fps);
    const dt = now - last; if (dt < minDt - 1) return;
    last = now; draw(now);
    // governor: if the real frame interval stays well above target, step quality down
    ema = ema * 0.92 + dt * 0.08;
    if (forced === "auto" && ema > minDt * 1.6 && dt < 250) { if (++slow > 90 && level < LEVELS.length - 1) { level++; slow = 0; ema = minDt; resize(); emit(); } } else slow = Math.max(0, slow - 1);
  }
  function emit() { listeners.forEach(fn => fn({ level, forced, motion })); }
  function start() {
    cancelAnimationFrame(raf); raf = 0;
    if (dead || paused || motion === "off" || document.hidden || !gl) return;
    last = performance.now(); raf = requestAnimationFrame(frame);
  }

  const api = {
    init() { if (!setup()) { document.body.classList.add("no-webgl"); return false; } resize(); start(); return true; },
    setMotion(m) {
      motion = m;
      if (gl && m === "off") { cancelAnimationFrame(raf); raf = 0; gl.clearColor(0.031, 0.031, 0.031, 1); gl.clear(gl.COLOR_BUFFER_BIT); }
      else start();
    },
    setQuality(q) { forced = q; level = q === "high" ? 0 : q === "med" ? 1 : q === "low" ? 2 : 1; slow = 0; ema = 1000 / LEVELS[level].fps; if (gl) resize(); emit(); },
    pause(p) { paused = !!p; if (paused) { cancelAnimationFrame(raf); raf = 0; } else start(); }, onChange(fn) { listeners.push(fn); },
    status() { return { level, forced }; },

    // Boot: stroke-drawn logo -> glitch -> scan -> reveal. <= 2.4 s, skippable.
    boot(done) {
      const el = document.getElementById("boot"); if (!el) { done(); return; }
      let finished = false;
      const end = () => { if (finished) return; finished = true; el.classList.add("out"); setTimeout(() => { el.remove(); done(); }, motion === "full" ? 450 : 120); };
      if (motion !== "full") { setTimeout(end, 250); return; }
      el.classList.add("run"); window.SFX && SFX.play("boot");
      el.addEventListener("pointerdown", end, { once: true }); window.addEventListener("keydown", end, { once: true });
      setTimeout(end, 2400);
    },
  };
  return api;
})();
