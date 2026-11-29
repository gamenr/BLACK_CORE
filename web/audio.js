// Procedural SFX (Web Audio). No samples, no licensing issues. Default level is quiet; unlocks on first user gesture.
window.SFX = (() => {
  let ctx = null, master = null, muted = false, vol = 0.5, lastHover = 0;
  const level = v => Math.pow(v, 2) * 0.35;            // vol 0.5 -> ~ -21 dBFS peak per voice
  function init() {
    if (ctx) { if (ctx.state === "suspended") ctx.resume(); return; }
    const AC = window.AudioContext || window.webkitAudioContext; if (!AC) return;
    ctx = new AC(); master = ctx.createGain();
    const comp = ctx.createDynamicsCompressor(); comp.threshold.value = -24; comp.ratio.value = 6;
    master.connect(comp); comp.connect(ctx.destination); apply();
  }
  function apply() { if (master) master.gain.value = muted ? 0 : level(vol); }
  function usable() { return ctx && !muted && document.visibilityState === "visible" && document.hasFocus(); }

  // one oscillator voice with an ADSR-ish envelope and optional pitch glide
  function tone(o) {
    const t0 = ctx.currentTime + (o.delay || 0), dur = o.dur || 0.12;
    const osc = ctx.createOscillator(), g = ctx.createGain(), f = ctx.createBiquadFilter();
    osc.type = o.type || "sine"; osc.frequency.setValueAtTime(o.f, t0);
    if (o.f2) osc.frequency.exponentialRampToValueAtTime(Math.max(20, o.f2), t0 + dur);
    f.type = "lowpass"; f.frequency.value = o.lp || 9000;
    g.gain.setValueAtTime(0.0001, t0);
    g.gain.exponentialRampToValueAtTime(o.gain || 0.3, t0 + (o.atk || 0.005));
    g.gain.exponentialRampToValueAtTime(0.0001, t0 + dur);
    osc.connect(f); f.connect(g); g.connect(master); osc.start(t0); osc.stop(t0 + dur + 0.02);
  }
  function noise(o) {
    const t0 = ctx.currentTime + (o.delay || 0), dur = o.dur || 0.15, n = Math.floor(ctx.sampleRate * dur);
    const buf = ctx.createBuffer(1, n, ctx.sampleRate), d = buf.getChannelData(0);
    for (let i = 0; i < n; i++) d[i] = Math.random() * 2 - 1;
    const src = ctx.createBufferSource(); src.buffer = buf;
    const f = ctx.createBiquadFilter(); f.type = o.ftype || "bandpass"; f.Q.value = o.q || 1;
    f.frequency.setValueAtTime(o.f || 2000, t0); if (o.f2) f.frequency.exponentialRampToValueAtTime(o.f2, t0 + dur);
    const g = ctx.createGain(); g.gain.setValueAtTime(o.gain || 0.2, t0); g.gain.exponentialRampToValueAtTime(0.0001, t0 + dur);
    src.connect(f); f.connect(g); g.connect(master); src.start(t0);
  }

  const S = {
    boot()     { noise({ f: 200, f2: 4000, dur: 0.9, q: 0.7, gain: 0.12 }); tone({ f: 55, f2: 110, dur: 1.0, type: "sawtooth", gain: 0.12, lp: 600, atk: 0.3 }); tone({ f: 880, dur: 0.25, type: "sine", gain: 0.12, delay: 1.0 }); tone({ f: 1320, dur: 0.35, type: "sine", gain: 0.1, delay: 1.12 }); },
    hover()    { tone({ f: 2400, dur: 0.03, type: "sine", gain: 0.04 }); },
    click()    { tone({ f: 1600, f2: 900, dur: 0.05, type: "square", gain: 0.07, lp: 4000 }); },
    nav()      { noise({ f: 1500, f2: 5000, dur: 0.14, q: 2, gain: 0.08 }); tone({ f: 520, f2: 780, dur: 0.1, type: "triangle", gain: 0.08 }); },
    toggle()   { tone({ f: 700, dur: 0.04, type: "square", gain: 0.06, lp: 3000 }); tone({ f: 1050, dur: 0.05, type: "square", gain: 0.06, lp: 3000, delay: 0.045 }); },
    arming()   { tone({ f: 220, f2: 660, dur: 0.38, type: "sawtooth", gain: 0.07, lp: 1400 }); },
    applying() { for (let i = 0; i < 5; i++) tone({ f: 900 + i * 90, dur: 0.05, type: "square", gain: 0.04, lp: 3500, delay: i * 0.07 }); },
    verified() { tone({ f: 660, dur: 0.14, type: "sine", gain: 0.16 }); tone({ f: 990, dur: 0.22, type: "sine", gain: 0.16, delay: 0.1 }); tone({ f: 1480, dur: 0.4, type: "sine", gain: 0.1, delay: 0.2 }); },
    failed()   { tone({ f: 180, f2: 90, dur: 0.35, type: "sawtooth", gain: 0.16, lp: 900 }); noise({ f: 300, dur: 0.2, q: 0.6, gain: 0.1 }); },
    warn()     { tone({ f: 440, dur: 0.1, type: "triangle", gain: 0.12 }); tone({ f: 440, dur: 0.1, type: "triangle", gain: 0.12, delay: 0.16 }); },
    revert()   { tone({ f: 1200, f2: 300, dur: 0.4, type: "sine", gain: 0.12 }); noise({ f: 5000, f2: 800, dur: 0.35, q: 1.2, gain: 0.07 }); },
    scan()     { tone({ f: 300, f2: 1800, dur: 0.6, type: "sine", gain: 0.06 }); },
    notify()   { tone({ f: 880, dur: 0.1, type: "sine", gain: 0.1 }); tone({ f: 1175, dur: 0.16, type: "sine", gain: 0.1, delay: 0.09 }); },
  };

  return {
    unlock() { init(); },
    play(name) {
      if (!usable() || !S[name]) return;
      if (name === "hover") { const n = performance.now(); if (n - lastHover < 90) return; lastHover = n; }
      try { S[name](); } catch (e) { /* audio must never break the UI */ }
    },
    setMuted(m) { muted = !!m; apply(); }, isMuted() { return muted; },
    setVolume(v) { vol = Math.max(0, Math.min(1, v)); apply(); }, getVolume() { return vol; },
  };
})();
