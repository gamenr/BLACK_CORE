(() => {
"use strict";
const $ = id => document.getElementById(id);
const native = !!(window.chrome && window.chrome.webview);
const params = new URLSearchParams(location.search);
const T = (k, v) => LANG.t(k, v);
const sleep = ms => new Promise(r => setTimeout(r, ms));
const S = { lang: /^th/i.test(navigator.language || "") ? "th" : "en", muted: false, auto: false };
try { Object.assign(S, JSON.parse(localStorage.getItem("bc.launcher") || "{}")); } catch (e) {}
const save = () => { try { localStorage.setItem("bc.launcher", JSON.stringify(S)); } catch (e) {} };

/* ---------- bridge ---------- */
const pending = new Map(); let seq = 0, eventHandler = () => {};
function onMessage(m) {
  if (!m) return;
  if (m.event) { eventHandler(m); return; }
  const p = typeof m.id === "string" && pending.get(m.id); if (!p) return;
  pending.delete(m.id); clearTimeout(p.to); m.ok ? p.res(m.data) : p.rej({ code: m.error || "UNKNOWN" });
}
function rpc(cmd, args = {}, timeout = 45000) {
  return new Promise((res, rej) => {
    const id = "l" + (++seq) + "_" + Date.now().toString(36);
    const to = setTimeout(() => { pending.delete(id); rej({ code: "NETWORK_ERROR" }); }, timeout);
    pending.set(id, { res, rej, to });
    const msg = { id, cmd, args };
    native ? window.chrome.webview.postMessage(JSON.stringify(msg)) : Mock.handle(msg);
  });
}
if (native) window.chrome.webview.addEventListener("message", e => onMessage(e.data));
const errText = c => { const lk = "lerr." + c; if (T(lk) !== lk) return T(lk); const k = "err." + c; return T(k) === k ? c : T(k); };

/* ---------- browser-preview simulator (never used inside the real launcher) ---------- */
const Mock = (() => {
  const scenario = params.get("mock") || "available"; let cancelled = false;
  const reply = (m, ok, data, error, ms = 300) => setTimeout(() => onMessage({ id: m.id, ok, data, error }), ms);
  return { handle(m) {
    switch (m.cmd) {
    case "getInfo": return reply(m, true, { version: "0.3.0", channel: "Stable", engine: "C++ Native", configured: scenario !== "unconfigured", appPresent: true }, "", 100);
    case "check":
      if (scenario === "error") return reply(m, false, null, "NETWORK_ERROR", 1200);
      if (scenario === "uptodate") return reply(m, true, { current: "0.3.0", latest: "0.3.0", tag: "v0.3.0", newer: false, notes: "", hasAsset: true, assetSizeMb: 1.2, hasChecksum: true }, "", 1000);
      return reply(m, true, { current: "0.3.0", latest: "0.3.1", tag: "v0.3.1", newer: true, notes: "• Rollback hardening\n• Faster telemetry\n• New launcher with verified updates", published: "2026-12-01T00:00:00Z", hasAsset: true, assetSizeMb: 1.2, hasChecksum: true }, "", 1200);
    case "download": cancelled = false; reply(m, true, {}, "", 100);
      (async () => { const total = 1258291; let b = 0;
        while (b < total && !cancelled) { await sleep(90); b = Math.min(total, b + 70000 + Math.random() * 40000); onMessage({ event: "progress", bytes: b, total, speed: 900000 + Math.random() * 200000 }); }
        if (cancelled) return onMessage({ event: "downloadDone", ok: false, error: "CANCELLED" });
        await sleep(500);
        if (scenario === "mismatch") return onMessage({ event: "downloadDone", ok: false, error: "HASH_MISMATCH" });
        onMessage({ event: "downloadDone", ok: true, result: { version: "0.3.1", sha256: "9f2c7a41d0b86e5a3c1f0e7d5b4a29186c3e0f7a5d2b9c8e4f1a6b3d7c0e5a28", size: total, path: "C:\\Users\\you\\AppData\\Local\\BLACK_CORE\\updates\\0.3.1\\BLACK_CORE_portable_win-x64.zip" } }); })(); return;
    case "install": reply(m, true, {}, "", 100);
      (async () => { for (const st of ["verifying", "closing", "extracting", "backup", "installing", "testing"]) { onMessage({ event: "installStage", stage: st }); await sleep(700); }
        if (scenario === "installfail") return onMessage({ event: "installDone", ok: false, error: "TEST_FAILED" });
        onMessage({ event: "installDone", ok: true, result: { version: "0.3.1", appStarted: true } }); })(); return;
    case "getHistory": return reply(m, true, [{ t: 1764547200, from: "0.3.0", to: "0.3.1", result: "installed" }, { t: 1764460800, from: "0.2.9", to: "0.3.0", result: "rolled_back" }], "", 150);
    case "skipVersion": return reply(m, true, { skipped: "0.3.1" }, "", 100);
    case "clearSkip": return reply(m, true, { skipped: "" }, "", 100);
    case "restartLauncher": return reply(m, true, {}, "", 100);
    case "cancelDownload": cancelled = true; return reply(m, true, {}, "", 50);
    case "openUpdates": return reply(m, true, {}, "", 50);
    case "launchApp": return reply(m, true, {}, "", 200);
    default: return reply(m, false, null, "UNKNOWN_COMMAND", 50);
    } } };
})();

/* ---------- UI state machine ---------- */
let info = null, upd = null, state = "checking", errCode = "", verified = null, busy = false, stageIdx = 0;
const STAGES = ["verifying", "closing", "extracting", "backup", "installing", "testing"];
const fmtSpeed = v => v > 1048576 ? (v / 1048576).toFixed(1) + " MB/s" : (v / 1024).toFixed(0) + " KB/s";
const show = (id, on) => { $(id).hidden = !on; };

function render(extra = {}) {
  const hero = $("hero"); hero.dataset.state = state;
  const msg = $("lcMsg"), sub = $("lcSub"), bar = $("lcBar"), fill = $("lcFill");
  bar.classList.toggle("busy", state === "downloading" || state === "verifying" || state === "installing"); bar.classList.toggle("indet", state === "checking");
  show("lcDownload", state === "available"); show("lcCancel", state === "downloading" || state === "verifying"); show("lcFolder", state === "verified"); show("lcRetry", state === "error" || state === "dlerror" || state === "insterror");
  show("lcInstall", state === "verified"); show("lcSkip", state === "available"); show("lcUnskip", state === "skipped"); show("lcRestart", state === "installed");
  show("lcHistBtn", state !== "installing"); show("lcLaunch", state !== "installing" && state !== "installed");
  $("lcLaunch").disabled = !!(info && !info.appPresent);
  show("lcHash", state === "verified" && !!verified); show("lcNotesBox", !!upd && upd.newer && !!upd.notes);
  if (upd) { $("lcLatest").textContent = "v" + upd.latest; if (upd.notes) $("lcNotes").textContent = upd.notes; }
  switch (state) {
  case "checking": msg.textContent = T("lc.checking"); sub.textContent = T("lc.checkingSub"); $("lcPct").textContent = "—"; $("lcStatusText").textContent = T("lc.checking"); $("lcSpeed").textContent = ""; break;
  case "unconfigured": msg.textContent = T("lc.notConfigured"); sub.textContent = T("lc.notConfiguredSub"); $("lcPct").textContent = "—"; fill.style.width = "0%"; $("lcStatusText").textContent = T("lc.idle"); break;
  case "uptodate": msg.textContent = T("lc.upToDate"); sub.textContent = T("lc.upToDateSub"); $("lcPct").textContent = "100%"; fill.style.width = "100%"; $("lcStatusText").textContent = T("lc.verifyDone"); $("lcSpeed").textContent = ""; break;
  case "available": msg.textContent = T("lc.available", { v: "v" + upd.latest }); sub.textContent = T("lc.availableSub", { mb: upd.assetSizeMb.toFixed(1) }); $("lcPct").textContent = "0%"; fill.style.width = "0%"; $("lcStatusText").textContent = T("lc.idle"); $("lcSpeed").textContent = ""; break;
  case "downloading": msg.textContent = T("lc.downloading"); sub.textContent = "v" + upd.latest; break;
  case "verifying": msg.textContent = T("lc.verifying"); sub.textContent = "v" + upd.latest; $("lcStatusText").textContent = T("lc.verifying"); $("lcSpeed").textContent = ""; break;
  case "cancelling": msg.textContent = T("lc.downloading"); sub.textContent = T("lc.cancel") + "…"; $("lcStatusText").textContent = T("lc.cancel") + "…"; $("lcSpeed").textContent = ""; break;
  case "verified": msg.textContent = T("lc.verified", { v: "v" + upd.latest }); sub.textContent = T("lc.verifiedSub"); $("lcPct").textContent = "100%"; fill.style.width = "100%"; $("lcStatusText").textContent = T("lc.verifyDone"); $("lcSpeed").textContent = ""; if (verified) $("lcHashVal").textContent = verified.sha256; break;
  case "skipped": msg.textContent = T("lc.skipped", { v: "v" + upd.latest }); sub.textContent = T("lc.skippedSub"); $("lcPct").textContent = "—"; fill.style.width = "0%"; $("lcStatusText").textContent = T("lc.idle"); $("lcSpeed").textContent = ""; break;
  case "installing": msg.textContent = T("lc.installing"); sub.textContent = "v" + upd.latest + " · " + T("lc.dontClose"); { const pct = Math.round((stageIdx + 1) / STAGES.length * 100); $("lcPct").textContent = pct + "%"; fill.style.width = pct + "%"; } $("lcStatusText").textContent = T("st." + STAGES[stageIdx]); $("lcSpeed").textContent = (stageIdx + 1) + "/" + STAGES.length; break;
  case "installed": msg.textContent = T("lc.installed", { v: "v" + upd.latest }); sub.textContent = T("lc.installedSub"); $("lcPct").textContent = "100%"; fill.style.width = "100%"; $("lcStatusText").textContent = T("lc.installDone"); $("lcSpeed").textContent = ""; break;
  case "insterror": msg.textContent = T("lc.instErrTitle"); sub.textContent = errText(errCode); $("lcPct").textContent = "—"; fill.style.width = "0%"; $("lcStatusText").textContent = T("lc.idle"); $("lcSpeed").textContent = ""; break;
  case "error": msg.textContent = T("lc.errTitle"); sub.textContent = errText(errCode) + " " + T("lc.errSub"); $("lcPct").textContent = "—"; fill.style.width = "0%"; $("lcStatusText").textContent = T("lc.idle"); $("lcSpeed").textContent = ""; break;
  case "dlerror": msg.textContent = T("lc.dlErrTitle"); sub.textContent = errText(errCode); $("lcPct").textContent = "—"; fill.style.width = "0%"; $("lcStatusText").textContent = T("lc.idle"); $("lcSpeed").textContent = ""; break;
  }
  $("lcMsg2").textContent = extra.foot || (info && !info.appPresent ? T("lc.appMissing") : "");
}
function setState(s, extra) { state = s; render(extra); }

async function check() {
  if (!info || !info.configured || busy) return; busy = true;
  setState("checking"); const t0 = performance.now();
  try {
    upd = await rpc("check"); await sleep(Math.max(0, 700 - (performance.now() - t0)));
    if (upd.newer && upd.skipped) { setState("skipped"); }
    else if (upd.newer) {
      if (!upd.hasAsset) { errCode = "NO_ASSET"; setState("error"); SFX.play("warn"); }
      else { setState("available"); SFX.play("notify"); if (S.auto) { busy = false; startDownload(); return; } }
    } else setState("uptodate");
  } catch (e) { errCode = e.code; setState("error"); SFX.play("warn"); }
  busy = false;
}
async function startDownload() {
  if (busy || !upd || !upd.newer) return; busy = true; verified = null;
  setState("downloading"); $("lcPct").textContent = "0%"; $("lcFill").style.width = "0%"; $("lcStatusText").textContent = T("lc.downloading");
  try { await rpc("download"); } catch (e) { errCode = e.code; busy = false; setState("dlerror"); SFX.play("failed"); return; }
  SFX.play("arming");
}
async function startInstall() {
  if (busy || state !== "verified" && state !== "insterror") return; busy = true; stageIdx = 0;
  setState("installing");
  try { await rpc("install"); } catch (e) { errCode = e.code; busy = false; setState("insterror"); SFX.play("failed"); return; }
  SFX.play("arming");
}
async function toggleHistory() {
  const box = $("lcHistBox"); if (!box.hidden) { box.hidden = true; return; }
  const ul = $("lcHistList"); ul.textContent = "";
  let list = []; try { list = await rpc("getHistory", {}, 8000); } catch (e) {}
  if (!list.length) { const li = document.createElement("li"); const sp = document.createElement("span"); sp.className = "none"; sp.textContent = T("lc.noHistory"); li.appendChild(sp); ul.appendChild(li); }
  for (const h of list) {
    const li = document.createElement("li"), a = document.createElement("span"), b = document.createElement("b");
    a.textContent = new Date(h.t * 1000).toLocaleDateString(S.lang === "th" ? "th-TH" : "en-GB") + " · v" + h.from + " → v" + h.to;
    b.textContent = T("hist." + h.result) === "hist." + h.result ? h.result : T("hist." + h.result);
    li.appendChild(a); li.appendChild(b); ul.appendChild(li);
  }
  box.hidden = false;
}
eventHandler = m => {
  if (m.event === "installStage" && state === "installing") { const i = STAGES.indexOf(m.stage); if (i >= 0) { stageIdx = i; render(); } return; }
  if (m.event === "installDone") {
    busy = false;
    if (m.ok) { setState("installed"); SFX.play("verified"); } else { errCode = m.error; setState("insterror"); SFX.play("failed"); }
    return;
  }
  if (m.event === "progress" && (state === "downloading" || state === "verifying")) {
    const pct = m.total ? Math.min(100, m.bytes / m.total * 100) : 0;
    $("lcPct").textContent = pct.toFixed(0) + "%"; $("lcFill").style.width = pct.toFixed(1) + "%";
    $("lcStatusText").textContent = T("lc.downloading") + " " + (m.bytes / 1048576).toFixed(1) + " / " + (m.total / 1048576).toFixed(1) + " MB"; $("lcSpeed").textContent = fmtSpeed(m.speed);
    if (pct >= 99.9 && state === "downloading") { state = "verifying"; render(); }
  } else if (m.event === "downloadDone") {
    busy = false;
    if (m.ok) { verified = m.result; setState("verified"); SFX.play("verified"); }
    else { errCode = m.error; setState(m.error === "CANCELLED" ? "available" : "dlerror", { foot: m.error === "CANCELLED" ? errText("CANCELLED") : "" }); SFX.play(m.error === "CANCELLED" ? "notify" : "failed"); }
  }
};

/* ---------- settings + wiring ---------- */
function applySettings() {
  LANG.cur = S.lang; LANG.apply(); document.querySelectorAll("[data-i18n-title]").forEach(e => { e.title = T(e.dataset.i18nTitle); });
  $("langBtn").textContent = S.lang.toUpperCase(); SFX.setMuted(S.muted); $("sndBtn").classList.toggle("muted", S.muted); $("lcAuto").checked = !!S.auto;
  const reduce = matchMedia("(prefers-reduced-motion: reduce)").matches; document.body.dataset.motion = reduce ? "reduced" : "full"; VFX.setMotion(document.body.dataset.motion);
  if (info) $("lcVer").textContent = "v" + info.version; render();
}
async function init() {
  VFX.init(); applySettings();
  $("langBtn").onclick = () => { S.lang = S.lang === "en" ? "th" : "en"; save(); applySettings(); };
  $("sndBtn").onclick = () => { S.muted = !S.muted; save(); applySettings(); if (!S.muted) SFX.play("toggle"); };
  $("lcAuto").onchange = e => { S.auto = e.target.checked; save(); if (S.auto && state === "available") startDownload(); };
  $("lcRefresh").onclick = () => { SFX.play("scan"); check(); };
  $("lcRetry").onclick = () => { if (state === "insterror") { startInstall(); return; } if (state === "dlerror" && upd && upd.newer) { setState("available"); startDownload(); } else check(); };
  $("lcDownload").onclick = startDownload;
  $("lcInstall").onclick = startInstall;
  $("lcHistBtn").onclick = toggleHistory;
  $("lcSkip").onclick = async () => { try { await rpc("skipVersion"); setState("skipped"); SFX.play("toggle"); } catch (e) { setState(state, { foot: errText(e.code) }); } };
  $("lcUnskip").onclick = async () => { try { await rpc("clearSkip"); setState("available"); if (S.auto) startDownload(); } catch (e) { setState(state, { foot: errText(e.code) }); } };
  $("lcRestart").onclick = async () => { try { await rpc("restartLauncher"); } catch (e) { setState(state, { foot: errText(e.code) }); } };
  $("lcCancel").onclick = async () => {
    if (state !== "downloading" && state !== "verifying") return;
    setState("cancelling");
    try { await rpc("cancelDownload", {}, 8000); }
    catch (e) { setState("downloading", { foot: errText(e.code) }); }
  };
  $("lcFolder").onclick = () => rpc("openUpdates").catch(() => {});
  $("lcLaunch").onclick = async () => { try { await rpc("launchApp"); SFX.play("verified"); } catch (e) { setState(state, { foot: errText(e.code) }); SFX.play("failed"); } };
  document.addEventListener("pointerdown", () => SFX.unlock(), true); document.addEventListener("keydown", () => SFX.unlock(), true);
  document.addEventListener("click", e => { if (e.target.closest(".btn:not(:disabled), .icon-btn, .refresh")) SFX.play("click"); });
  document.addEventListener("pointerover", e => { const t = e.target.closest(".btn:not(:disabled), .icon-btn, .refresh"); if (t && !t.contains(e.relatedTarget)) SFX.play("hover"); });
  try { info = await rpc("getInfo", {}, 8000); } catch (e) { info = { version: "?", configured: false, appPresent: false }; }
  $("lcVer").textContent = "v" + info.version;
  if (info.recovered) setState(state, { foot: T("lc.recovered") });
  if (!info.configured) { setState("unconfigured"); return; }
  check();   // Auto Check on open
}
init();
})();
