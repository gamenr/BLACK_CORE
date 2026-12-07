(() => {
"use strict";
const $ = (s, r = document) => r.querySelector(s), $$ = (s, r = document) => [...r.querySelectorAll(s)];
const T = (k, v) => LANG.t(k, v), has = k => LANG.t(k) !== k;
const native = !!(window.chrome && window.chrome.webview);
const sleep = ms => new Promise(r => setTimeout(r, ms));
function el(tag, cls, text) { const e = document.createElement(tag); if (cls) e.className = cls; if (text != null) e.textContent = text; return e; }

/* ---------------- settings (per-viewer convenience only; always try/catch) ---------------- */
const S = { lang: "en", motion: "full", vfx: "auto", muted: false, vol: 0.5 };
try { Object.assign(S, JSON.parse(localStorage.getItem("bc.settings") || "{}")); } catch (e) {}
if (!localStorage.getItem?.("bc.settings") && matchMedia("(prefers-reduced-motion: reduce)").matches) S.motion = "reduced";
const save = () => { try { localStorage.setItem("bc.settings", JSON.stringify(S)); } catch (e) {} };

/* ---------------- bridge ---------------- */
const pending = new Map(); let seq = 0;
function onMessage(m) {
  if (!m || typeof m.id !== "string") return;
  const p = pending.get(m.id); if (!p) return; pending.delete(m.id); clearTimeout(p.to);
  m.ok ? p.res(m.data) : p.rej({ code: m.error || "UNKNOWN" });
}
function rpc(cmd, args = {}, timeout = 15000) {
  return new Promise((res, rej) => {
    const id = "r" + (++seq) + "_" + Date.now().toString(36);
    const to = setTimeout(() => { pending.delete(id); rej({ code: "TIMEOUT" }); }, timeout);
    pending.set(id, { res, rej, to });
    const msg = { id, cmd, args };
    if (native) window.chrome.webview.postMessage(JSON.stringify(msg)); else Mock.handle(msg);
  });
}
if (native) window.chrome.webview.addEventListener("message", e => onMessage(e.data));
const errText = e => T("err." + ((e && e.code) || "UNKNOWN")) ;

/* ---------------- browser-preview mock (never used inside the real app) ---------------- */
const Mock = (() => {
  const defs = [
    ["game_mode","performance","setting",0,false,false],["power_high","performance","setting",1,false,false],["hags","graphics","setting",1,true,true],
    ["windowed_opt","graphics","setting",0,false,false],["gamedvr_user","graphics","setting",0,false,false],["gamedvr_policy","policy","policy",0,false,true],
    ["bg_apps_policy","policy","policy",1,false,true],["do_http_only","policy","policy",0,false,true],["adid_off","privacy","setting",0,false,false]];
  const targets = { game_mode:["HKCU\\Software\\Microsoft\\GameBar\\AutoGameModeEnabled","HKCU\\Software\\Microsoft\\GameBar\\AllowAutoGameMode"], power_high:["Active power plan"], hags:["HKLM\\SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\HwSchMode"],
    windowed_opt:["HKCU\\Software\\Microsoft\\DirectX\\UserGpuPreferences\\DirectXUserGlobalSettings"], gamedvr_user:["HKCU\\System\\GameConfigStore\\GameDVR_Enabled","HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR\\AppCaptureEnabled"],
    gamedvr_policy:["HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\GameDVR\\AllowGameDVR"], bg_apps_policy:["HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\AppPrivacy\\LetAppsRunInBackground"],
    do_http_only:["HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\DeliveryOptimization\\DODownloadMode"], adid_off:["HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo\\Enabled"] };
  const nextVal = { power_high:"High performance", windowed_opt:"SwapEffectUpgradeEnable=1;", hags:"2", bg_apps_policy:"2" };
  const elevated = new URLSearchParams(location.search).has("admin");
  const st = {}; defs.forEach(d => st[d[0]] = { applied: false, tx: false });
  const hist = []; let cpu = 22, gpu = 35, ram = 48, t0 = Date.now();
  const walk = (v, s, lo, hi) => Math.max(lo, Math.min(hi, v + (Math.random() - 0.5) * s));
  return { elevated, handle(m) {
    const reply = (ok, data, error) => setTimeout(() => onMessage({ id: m.id, ok, data, error }), m.cmd === "ping" ? 2600 : 60);
    const a = m.args || {};
    switch (m.cmd) {
    case "getTelemetry": cpu = walk(cpu, 14, 3, 96); gpu = walk(gpu, 18, 1, 99); ram = walk(ram, 2, 30, 80);
      return reply(true, { cpu, gpu, ram, ramUsedGb: ram * 0.32, ramTotalGb: 32, vramPct: gpu * 0.6, gpus: [{ name: "Preview GPU 12GB", vramTotalGb: 12, vramUsedGb: gpu * 0.072 }],
        cpuName: "Preview CPU 8-Core Processor", cores: 8, threads: 16, os: "Windows 11 25H2 (Build 26200)", build: 26200, edition: "Professional", arch: "x64", hags: 0, powerPlan: "Balanced", elevated,
        adapters: [{ name: "Ethernet", description: "Preview Gigabit Ethernet", speedMbps: 1000, wifi: false }, { name: "Wi-Fi", description: "Preview Wi-Fi 6E Adapter", speedMbps: 1201, wifi: true }] });
    case "getTweaks": return reply(true, { elevated, tweaks: defs.map(d => ({ id: d[0], category: d[1], kind: d[2], risk: d[3], reboot: d[4], admin: d[5], applied: st[d[0]].applied, revertable: st[d[0]].tx,
        available: !(d[5] && !elevated), reason: d[5] && !elevated ? "needs_admin" : "" })) });
    case "previewTweak": return reply(true, { id: a.tweak, changes: (targets[a.tweak] || []).map(t => ({ target: t, current: "(not set)", next: nextVal[a.tweak] || "0 / 1" })) });
    case "applyTweak": setTimeout(() => { st[a.tweak].applied = true; st[a.tweak].tx = true; hist.unshift({ tx: "tx" + Date.now(), tweak: a.tweak, time: Date.now() / 1000, status: "applied" }); }, 0);
      return reply(true, { id: a.tweak, reboot: defs.find(d => d[0] === a.tweak)[4] });
    case "revertTweak": st[a.tweak].applied = false; st[a.tweak].tx = false; hist.forEach(h => { if (h.tweak === a.tweak && h.status === "applied") h.status = "reverted"; }); return reply(true, { id: a.tweak });
    case "revertAll": { let n = 0; for (const k in st) if (st[k].tx) { st[k].applied = false; st[k].tx = false; n++; } hist.forEach(h => { if (h.status === "applied") h.status = "reverted"; }); return reply(true, { reverted: n, failed: 0 }); }
    case "getHistory": return reply(true, { history: hist.slice(0, 50) });
    case "ping": { const s = Array.from({ length: 10 }, () => 12 + Math.random() * 9); return reply(true, { target: ["1.1.1.1", "8.8.8.8", "9.9.9.9"][a.target | 0], sent: 10, lost: 0, samples: s, min: Math.min(...s), avg: s.reduce((x, y) => x + y) / 10, max: Math.max(...s), jitter: 2.4 }); }
    case "recover": return reply(true, { unresolved: 0 });
    case "getDiagnostics": return reply(true, {
      compat: { detected: true, major: 10, build: 26200, ubr: 6899, displayVersion: "25H2", edition: "Professional", product: "Windows 11 Pro", family: "Windows 11", supportedOs: true, hagsOsSupported: true, arch: "x64", elevated },
      cpu: { name: "Preview CPU 8-Core Processor", ratedMhz: 3600, logical: 16, groups: 1, cpuSets: { count: 16, cores: 8, parked: 0, efficiencyClasses: 1, hybrid: false },
        clock: { avgMhz: 3580, peakMhz: 4700, maxMhz: 3600, limitMhz: 3600 }, power: { plan: "Balanced", boostMode: { ac: 2, dc: 1 }, minState: { ac: 5, dc: 5 }, maxState: { ac: 100, dc: 100 } },
        scheduling: { win32PrioritySeparation: 2, systemResponsiveness: 20, networkThrottlingIndex: -1 } },
      gpu: { adapters: [{ name: "Preview GPU 12GB", vendor: "NVIDIA", vramGb: 12, driver: "32.0.15.6094" }], nvidiaDetected: true, hwSchMode: -1, power: { plan: "Balanced", pcieLinkState: { ac: 1, dc: 2 } } },
      services: { services: [{ name: "SysMain", display: "SysMain", present: true, state: "running", startType: "auto", dependsOn: [], activeDependents: [] },
        { name: "DiagTrack", display: "Connected User Experiences and Telemetry", present: true, state: "running", startType: "auto", delayed: false, dependsOn: ["RpcSs"], activeDependents: [] },
        { name: "WSearch", display: "Windows Search", present: true, state: "running", startType: "auto", delayed: true, dependsOn: ["RPCSS"], activeDependents: [] }] } });
    case "exportBackup": return reply(true, { file: "C:\\Users\\you\\AppData\\Local\\BLACK_CORE\\exports\\history-export-preview.json", count: hist.length });
    case "openExports": return reply(true, {});
    case "relaunchAdmin": return reply(false, null, "ELEVATION_CANCELLED");
    case "openLogs": return reply(true, {});
    default: return reply(false, null, "UNKNOWN_COMMAND");
    } } };
})();

/* ---------------- toasts, modal, FX overlay ---------------- */
function toast(text, err) { const t = el("div", "toast" + (err ? " err" : ""), text); $("#toasts").appendChild(t); setTimeout(() => t.remove(), err ? 6500 : 4200); SFX.play(err ? "warn" : "notify"); }

function confirmModal({ kind, title, desc, changes, note, risk, okKey }) {
  return new Promise(resolve => {
    const m = $("#modal"); $("#mdKind").textContent = kind; $("#mdTitle").textContent = title; $("#mdDesc").textContent = desc || ""; $("#mdNote").textContent = note || "";
    const diff = $("#mdDiff"); diff.replaceChildren(); diff.hidden = !changes || !changes.length;
    if (changes && changes.length) {
      const hd = el("div", "row head"); [T("md.target"), T("md.current"), T("md.next")].forEach(x => hd.appendChild(el("span", "", x))); diff.appendChild(hd);
      changes.forEach(c => { const r = el("div", "row"); r.appendChild(el("span", "", c.target)); r.appendChild(el("span", "cur", c.current)); r.appendChild(el("span", "nxt", c.next)); diff.appendChild(r); });
    }
    const chk = $("#mdCheck"), typ = $("#mdType"), ok = $("#mdOk");
    chk.checked = false; typ.value = "";
    $("#mdCheckRow").hidden = !(risk >= 1); $("#mdTypeRow").hidden = !(risk >= 2);
    $("#mdOk").textContent = T(okKey || "md.confirm");
    const gate = () => { ok.disabled = (risk >= 1 && !chk.checked) || (risk >= 2 && typ.value.trim() !== "APPLY"); };
    gate(); m.hidden = false; (risk >= 1 ? chk : ok).focus();
    if (risk >= 1) SFX.play("warn");
    const done = v => { m.hidden = true; cleanup(); resolve(v); };
    const onKey = e => { if (e.key === "Escape") done(false); };
    const cleanup = () => { chk.removeEventListener("change", gate); typ.removeEventListener("input", gate); ok.onclick = null; $("#mdCancel").onclick = null; document.removeEventListener("keydown", onKey); };
    chk.addEventListener("change", gate); typ.addEventListener("input", gate); document.addEventListener("keydown", onKey);
    ok.onclick = () => done(true); $("#mdCancel").onclick = () => done(false);
  });
}

const FX = {
  show(stage) { const f = $("#fx"); f.hidden = false; this.set(stage); },
  set(stage) { const c = $(".fx-core"); c.className = "fx-core " + stage; $("#fxStage").textContent = T("fx." + stage); },
  hide() { $("#fx").hidden = true; },
};
async function runChange(id, revert) {
  FX.show(revert ? "reverting" : "arming"); SFX.play(revert ? "revert" : "arming");
  const motion = document.body.dataset.motion !== "off";
  await sleep(motion ? 520 : 50);
  if (!revert) { FX.set("applying"); SFX.play("applying"); }
  const t0 = performance.now();
  try {
    const r = await rpc(revert ? "revertTweak" : "applyTweak", { tweak: id }, 20000);
    await sleep(Math.max(0, (motion ? 800 : 50) - (performance.now() - t0)));
    FX.set(revert ? "reverted" : "verified"); SFX.play(revert ? "notify" : "verified"); await sleep(motion ? 950 : 100); FX.hide();
    toast(r.reboot && !revert ? T("toast.reboot") : T(revert ? "toast.reverted" : "toast.applied"));
  } catch (e) { FX.set("failed"); SFX.play("failed"); await sleep(motion ? 1000 : 100); FX.hide(); toast(errText(e), true); }
  await Promise.all([loadTweaks(), loadHistory()]);
}

/* ---------------- tweak cards ---------------- */
let tweakData = { tweaks: [], elevated: false };
let warnedHist = false;
async function loadTweaks() { try { tweakData = await rpc("getTweaks"); renderTweaks(); if (tweakData.historyNote && !warnedHist) { warnedHist = true; const k = "warn." + tweakData.historyNote; if (has(k)) toast(T(k), true); } } catch (e) { toast(errText(e), true); } }
function renderTweaks() {
  const perf = $("#tweaksPerf"), pol = $("#tweaksPolicy"), inp = $("#tweaksInput"); perf.replaceChildren(); pol.replaceChildren(); if (inp) inp.replaceChildren();
  let ip = 0, iq = 0, ir = 0;
  $("#pendingBanner").hidden = !tweakData.tweaks.some(t => t.pending);
  tweakData.tweaks.forEach(tw => { const isPol = tw.category === "policy", isInput = tw.category === "input"; const target = isInput ? inp : (isPol ? pol : perf); if (target) target.appendChild(tweakCard(tw, isInput ? ++ir : (isPol ? ++iq : ++ip))); });
}
function tweakCard(tw, n) {
  const c = el("article", "card tw" + (tw.applied ? " is-applied" : "") + (tw.pending ? " is-pending" : ""));
  const head = el("div", "tw-head"); const left = el("div");
  left.appendChild(el("div", "tw-no", "TWEAK " + String(n).padStart(2, "0") + " · " + tw.category.toUpperCase()));
  left.appendChild(el("h3", "", T("tw." + tw.id + ".name"))); head.appendChild(left);
  const b = el("div", "badges");
  b.appendChild(el("span", "badge r" + tw.risk, (tw.risk === 2 ? "▲ " : tw.risk === 1 ? "◈ " : "◇ ") + T("risk." + tw.risk)));
  if (tw.kind === "policy") b.appendChild(el("span", "badge", T("tw.policy")));
  if (tw.admin) b.appendChild(el("span", "badge", T("tw.admin")));
  if (tw.reboot) b.appendChild(el("span", "badge", "↻ " + T("tw.reboot")));
  if (tw.pending) b.appendChild(el("span", "badge r2", "▲ " + T("tw.pending")));
  head.appendChild(b); c.appendChild(head);
  c.appendChild(el("p", "", T("tw." + tw.id + ".desc")));
  if (has("tw." + tw.id + ".note")) c.appendChild(el("div", "caveat", T("tw." + tw.id + ".note")));
  const src = el("div", "src"); const sb = el("b", "", T("tw.source") + ": "); src.appendChild(sb); src.appendChild(document.createTextNode(T("tw." + tw.id + ".src")));
  if (has("tw." + tw.id + ".path")) { src.appendChild(document.createElement("br")); const gb = el("b", "", T("tw.where") + ": "); src.appendChild(gb); src.appendChild(document.createTextNode(T("tw." + tw.id + ".path"))); }
  c.appendChild(src);
  const foot = el("div", "tw-foot"); foot.appendChild(el("span", "state-chip" + (tw.applied ? " on" : ""), tw.applied ? T("tw.applied") : T("tw.notApplied")));
  const needAdmin = tw.admin && !tweakData.elevated;
  if (tw.pending) { const x = el("button", "btn", T("tw.pending")); x.disabled = true; foot.appendChild(x); }
  else if (tw.applied && !tw.revertable) { /* set outside this app: nothing to restore */ }
  else if (needAdmin) { const x = el("button", "btn", T("tw.needsAdmin")); x.disabled = true; foot.appendChild(x); }
  else if (!tw.available) { const x = el("button", "btn", T(tw.reason === "unsupported" ? "tw.unsupported" : "tw.needsAdmin")); x.disabled = true; foot.appendChild(x); }
  else if (tw.applied) { const x = el("button", "btn ghost", T("tw.revert")); x.onclick = () => startChange(tw, true); foot.appendChild(x); }
  else { const x = el("button", "btn", T("tw.apply")); x.onclick = () => startChange(tw, false); foot.appendChild(x); }
  c.appendChild(foot); return c;
}
async function startChange(tw, revert) {
  let changes = [];
  if (!revert) { try { changes = (await rpc("previewTweak", { tweak: tw.id })).changes || []; } catch (e) { toast(errText(e), true); return; } }
  const ok = await confirmModal({ kind: revert ? T("tw.revert") : T("md.title"), title: T("tw." + tw.id + ".name"), desc: T("tw." + tw.id + ".desc"), changes, note: revert ? "" : T("tw." + tw.id + ".note"),
    risk: revert ? 0 : tw.risk, okKey: revert ? "md.confirmRevert" : "md.confirm" });
  if (ok) runChange(tw.id, revert);
}

/* ---------------- history / backup ---------------- */
async function loadHistory() {
  try {
    const d = await rpc("getHistory"), t = $("#histTable"); t.replaceChildren();
    const hd = el("div", "trow thead"); [T("bk.time"), T("bk.tweak"), T("bk.status")].forEach(x => hd.appendChild(el("span", "", x))); t.appendChild(hd);
    if (!d.history.length) { t.appendChild(el("div", "empty", T("bk.empty"))); return; }
    d.history.forEach(h => { const r = el("div", "trow");
      r.appendChild(el("span", "mono", new Date(h.time * 1000).toLocaleString(LANG.cur === "th" ? "th-TH" : "en-GB")));
      r.appendChild(el("span", "", has("tw." + h.tweak + ".name") ? T("tw." + h.tweak + ".name") : h.tweak));
      r.appendChild(el("span", "status " + h.status, T("status." + h.status).toUpperCase())); t.appendChild(r); });
  } catch (e) { /* ignore */ }
}

/* ---------------- diagnostics (read-only) ---------------- */
async function loadDiagnostics() {
  try { renderDiagnostics(await rpc("getDiagnostics", {}, 20000)); } catch (e) { toast(T("dg.loadFail"), true); }
}
function dgFill(id, rows) { const dl = $(id); dl.replaceChildren(); rows.forEach(r => dl.appendChild(kv(r[0], r[1]))); }
function dgPair(p, fmt) { if (!p || (p.ac < 0 && p.dc < 0)) return T("dg.na"); const f = v => v < 0 ? "—" : fmt(v); return `AC ${f(p.ac)} · DC ${f(p.dc)}`; }
function dgNum(v) { return v < 0 ? T("dg.default") : String(v); }
function renderDiagnostics(d) {
  const yn = v => v ? T("dg.yes") : T("dg.no"), c = d.compat, p = d.cpu, g = d.gpu;
  if (c && !c.error) dgFill("#diagCompat", [
    [T("dg.family"), `${c.family}${c.displayVersion ? " " + c.displayVersion : ""}`], [T("dg.build"), `${c.build}${c.ubr >= 0 ? "." + c.ubr : ""}`],
    [T("dg.edition"), c.edition || c.product || "—"], [T("dg.arch"), c.arch], [T("dg.supportedOs"), yn(c.supportedOs)], [T("dg.hagsOs"), yn(c.hagsOsSupported)], [T("ov.access"), c.elevated ? T("top.admin") : T("top.standard")]]);
  else dgFill("#diagCompat", [[T("dg.compat"), T("dg.sectionFail")]]);
  if (p && !p.error) {
    const cs = p.cpuSets || {}, ck = p.clock || {}, pw = p.power || {}, sc = p.scheduling || {};
    dgFill("#diagCpu", [
      [T("dg.cpuName"), p.name || "—"], [T("dg.logical"), `${p.logical}${p.groups > 1 ? " · " + p.groups + " groups" : ""}`],
      [T("dg.cpuSets"), cs.count != null ? `${cs.count} · ${cs.cores} cores · ${T("dg.parked")}: ${cs.parked}` : T("dg.na")],
      [T("dg.layout"), cs.count != null ? (cs.hybrid ? T("dg.hybrid") : T("dg.uniform")) : T("dg.na")],
      [T("dg.clock"), ck.avgMhz != null ? `${ck.avgMhz} / ${ck.peakMhz} / ${ck.maxMhz} MHz` : T("dg.na")],
      [T("dg.plan"), pw.plan || "—"],
      [T("dg.boost"), dgPair(pw.boostMode, v => has("dg.boost" + v) ? T("dg.boost" + v) : String(v))],
      [T("dg.minmax"), pw.minState ? `${dgPair(pw.minState, v => v + "%")}  ▸  ${dgPair(pw.maxState, v => v + "%")}` : T("dg.na")],
      [T("dg.prio"), dgNum(sc.win32PrioritySeparation)], [T("dg.resp"), dgNum(sc.systemResponsiveness)], [T("dg.throttle"), dgNum(sc.networkThrottlingIndex)]]);
  } else dgFill("#diagCpu", [[T("dg.cpu"), T("dg.sectionFail")]]);
  if (g && !g.error) {
    const rows = [];
    (g.adapters || []).forEach(a => { rows.push([T("dg.gpuAdapter"), `${a.name} · ${a.vendor} · ${a.vramGb.toFixed(1)} GB`]); if (a.driver) rows.push([T("dg.driver"), a.driver]); });
    if (!rows.length) rows.push([T("dg.gpuAdapter"), T("dg.noGpu")]);
    rows.push([T("dg.hags"), g.hwSchMode === 2 ? T("hags.on") : g.hwSchMode === 1 ? T("hags.off") : T("hags.default")]);
    rows.push([T("dg.pcie"), dgPair(g.power && g.power.pcieLinkState, v => has("dg.pcie" + v) ? T("dg.pcie" + v) : String(v))]);
    rows.push([T("dg.nvidia"), yn(g.nvidiaDetected)]);
    dgFill("#diagGpu", rows);
  } else dgFill("#diagGpu", [[T("dg.gpu"), T("dg.sectionFail")]]);
  const t = $("#diagSvc"); t.replaceChildren();
  const hd = el("div", "trow thead"); [T("dg.svName"), T("dg.svDetail"), T("dg.svState"), T("dg.svStart")].forEach(x => hd.appendChild(el("span", "", x))); t.appendChild(hd);
  const list = (d.services && d.services.services) || [];
  if (!list.length) t.appendChild(el("div", "empty", T("dg.sectionFail")));
  list.forEach(s => {
    const r = el("div", "trow"); r.appendChild(el("span", "mono", s.name));
    const det = el("span", "", s.display || (s.note === "not_installed" ? T("dg.notInstalled") : s.note === "query_denied" ? T("dg.queryDenied") : "—"));
    const bits = [];
    if (s.dependsOn && s.dependsOn.length) bits.push(`${T("dg.needs")}: ${s.dependsOn.join(", ")}`);
    if (s.activeDependents && s.activeDependents.length) bits.push(`${T("dg.dependents")}: ${s.activeDependents.join(", ")}`);
    if (bits.length) det.appendChild(el("span", "sub", bits.join(" · ")));
    r.appendChild(det);
    r.appendChild(el("span", "", T("dg.st." + (s.state || "unknown"))));
    r.appendChild(el("span", "", s.startType ? T("dg.sv." + s.startType) + (s.delayed ? " (" + T("dg.delayed") + ")" : "") : "—"));
    t.appendChild(r);
  });
}

/* ---------------- telemetry ---------------- */
const HIST = { cpu: [], gpu: [], ram: [] }, MAXPTS = 120, SEGS = 24; let lastTel = null, polling = false;
const shown = {};
function metricState(v) { return v < 0 ? "N/A" : v < 15 ? "IDLE" : v < 60 ? "ACTIVE" : v < 85 ? "HIGH" : "CRITICAL"; }
const CIRC = 2 * Math.PI * 26;
function setMetric(key, v, foot) {
  const card = $(`.metric[data-m="${key}"]`); if (!card) return;
  const num = $(".num", card), rp = $(".rp", card);
  rp.style.strokeDasharray = CIRC.toFixed(2);
  if (v < 0) { num.textContent = "—"; shown[key] = 0; rp.style.strokeDashoffset = CIRC.toFixed(2); $(".state", card).textContent = T("ov.unavail"); $(`#${key}Foot`).textContent = foot || ""; return; }
  const from = shown[key] || 0, t0 = performance.now(), dur = document.body.dataset.motion === "off" ? 1 : 450; shown[key] = v;
  const step = now => { const k = Math.min(1, (now - t0) / dur), cur = from + (v - from) * (1 - Math.pow(1 - k, 3)); num.textContent = cur.toFixed(0); if (k < 1) requestAnimationFrame(step); };
  requestAnimationFrame(step);
  rp.style.strokeDashoffset = (CIRC * (1 - v / 100)).toFixed(2);
  $(".state", card).textContent = metricState(v); $(`#${key}Foot`).textContent = foot || "";
}
function setArc(v) {
  const fill = $("#arcFill"), knob = $("#arcKnob"); if (!fill) return;
  v = Math.max(0, Math.min(100, v)); fill.style.strokeDasharray = v.toFixed(1) + " 100";
  const th = Math.PI * (1 - v / 100); knob.setAttribute("cx", (150 + 120 * Math.cos(th)).toFixed(1)); knob.setAttribute("cy", (155 - 120 * Math.sin(th)).toFixed(1));
  $("#arcNum").textContent = v.toFixed(0);
}
function kv(k, v) { const d = el("div"); d.appendChild(el("dt", "", k)); d.appendChild(el("dd", "", v)); return d; }
function renderSys(t) {
  const dl = $("#sysInfo"); dl.replaceChildren();
  dl.appendChild(kv(T("ov.cpuName"), `${t.cpuName || "—"} · ${t.cores}C/${t.threads}T`));
  dl.appendChild(kv(T("ov.gpuName"), (t.gpus || []).map(g => `${g.name} (${g.vramTotalGb.toFixed(0)} GB)`).join(" + ") || "—"));
  dl.appendChild(kv(T("ov.os"), `${t.os}${t.edition ? " · " + t.edition : ""} · ${t.arch}`));
  dl.appendChild(kv(T("ov.plan"), t.powerPlan || "—"));
  dl.appendChild(kv(T("ov.hags"), t.hags === 2 ? T("hags.on") : t.hags === 1 ? T("hags.off") : T("hags.default")));
  dl.appendChild(kv(T("ov.access"), t.elevated ? T("top.admin") : T("top.standard")));
}
function applyAdmin(elev) {
  const b = $("#adminBtn"); b.classList.toggle("is-admin", !!elev); $("#adminLabel").textContent = elev ? T("top.admin") : T("top.standard") + " ▸ " + T("top.elevate");
  b.title = elev ? "" : T("top.elevate");
}
async function poll() {
  if (polling || document.hidden) return; polling = true;
  try {
    const t = await rpc("getTelemetry", {}, 5000); lastTel = t;
    HIST.cpu.push(t.cpu); HIST.gpu.push(t.gpu); HIST.ram.push(t.ram); for (const k in HIST) if (HIST[k].length > MAXPTS) HIST[k].shift();
    setMetric("cpu", t.cpu, `${t.cores}C / ${t.threads}T`);
    setMetric("gpu", t.gpu, t.gpus && t.gpus[0] ? t.gpus[0].name.slice(0, 26) : "");
    setMetric("ram", t.ram, `${t.ramUsedGb.toFixed(1)} / ${t.ramTotalGb.toFixed(0)} GB`);
    const g0 = t.gpus && t.gpus[0]; setMetric("vram", t.vramPct, g0 && g0.vramUsedGb != null ? `${g0.vramUsedGb.toFixed(1)} / ${g0.vramTotalGb.toFixed(0)} GB` : "");
    { const vals = [t.cpu, t.gpu, t.ram].filter(x => x >= 0); setArc(vals.reduce((x, y) => x + y, 0) / Math.max(1, vals.length)); }
    renderSys(t); applyAdmin(t.elevated); if (currentPage === "network") renderAdapters(); drawChart();
  } catch (e) { /* keep last values */ }
  polling = false;
}
function drawChart() {
  const c = $("#chart"); if (!c || !c.clientWidth || currentPage !== "overview") return;
  const dpr = window.devicePixelRatio || 1, w = c.clientWidth, h = c.clientHeight;
  if (c.width !== Math.round(w * dpr)) { c.width = Math.round(w * dpr); c.height = Math.round(h * dpr); }
  const x = c.getContext("2d"); x.setTransform(dpr, 0, 0, dpr, 0, 0); x.clearRect(0, 0, w, h);
  const L = 34, B = 18, pw = w - L - 4, ph = h - B - 6;
  x.font = "9px Consolas, monospace"; x.fillStyle = "#666"; x.strokeStyle = "#1d1d1d"; x.lineWidth = 1;
  for (let i = 0; i <= 4; i++) { const y = 6 + ph * (i / 4); x.beginPath(); x.moveTo(L, y + .5); x.lineTo(w - 4, y + .5); x.stroke(); x.fillText(String(100 - i * 25), 4, y + 3); }
  const glow = document.body.dataset.motion === "full";
  const pts = arr => arr.map((v, i) => v < 0 ? null : [L + pw * (i / (MAXPTS - 1)) + pw * ((MAXPTS - arr.length) / (MAXPTS - 1)), 6 + ph * (1 - v / 100)]);
  const line = (arr, color, dash, wd, marker) => {
    x.save(); x.strokeStyle = color; x.lineWidth = wd; x.setLineDash(dash); x.lineJoin = "round"; if (glow) { x.shadowColor = "rgba(255,255,255,.5)"; x.shadowBlur = 8; }
    const p = pts(arr); x.beginPath(); let pen = false, prev = null;
    p.forEach(pt => { if (!pt) { pen = false; prev = null; return; }
      if (!pen) { x.moveTo(pt[0], pt[1]); pen = true; } else { const mx = (prev[0] + pt[0]) / 2, my = (prev[1] + pt[1]) / 2; x.quadraticCurveTo(prev[0], prev[1], mx, my); }
      prev = pt; });
    if (prev) x.lineTo(prev[0], prev[1]); x.stroke(); x.restore();
    if (marker && prev) {   // reading marker on the newest sample (like a hover tooltip)
      x.save(); x.setLineDash([3, 4]); x.strokeStyle = "#666"; x.beginPath(); x.moveTo(prev[0], prev[1]); x.lineTo(prev[0], 6 + ph); x.stroke(); x.restore();
      x.fillStyle = "#fff"; x.beginPath(); x.arc(prev[0], prev[1], 4.5, 0, 7); x.fill(); x.strokeStyle = "rgba(255,255,255,.35)"; x.beginPath(); x.arc(prev[0], prev[1], 9, 0, 7); x.stroke();
      const txt = Math.round(arr[arr.length - 1]) + "%", bw = 40, bx = Math.min(prev[0] - bw / 2, w - bw - 4), by = Math.max(2, prev[1] - 34);
      x.fillStyle = "#1d1d1d"; x.strokeStyle = "#444"; x.beginPath(); x.roundRect(bx, by, bw, 20, 8); x.fill(); x.stroke(); x.fillStyle = "#fff"; x.font = "700 11px Segoe UI, sans-serif"; x.textAlign = "center"; x.fillText(txt, bx + bw / 2, by + 14); x.textAlign = "left";
    }
  };
  line(HIST.ram, "#666", [2, 4], 1.4); line(HIST.gpu, "#cbcbcb", [6, 4], 1.6); line(HIST.cpu, "#ffffff", [], 2.2, true);
}

/* ---------------- network ---------------- */
function renderAdapters() {
  const box = $("#adapterList"); box.replaceChildren(); const list = (lastTel && lastTel.adapters) || [];
  if (!list.length) { box.appendChild(el("p", "muted", T("nt.none"))); return; }
  list.forEach(a => { const r = el("div", "adapter"); const l = el("div"); l.appendChild(el("strong", "", a.name)); l.appendChild(el("small", "", a.description));
    const rt = el("div"); rt.style.textAlign = "right"; rt.appendChild(el("strong", "", a.speedMbps ? a.speedMbps + " Mbps" : "—")); rt.appendChild(el("small", "", a.wifi ? T("nt.wifi") : T("nt.eth"))); r.appendChild(l); r.appendChild(rt); box.appendChild(r); });
}
function buildPingButtons() {
  const row = $("#pingBtns"); row.replaceChildren();
  ["1.1.1.1 · Cloudflare", "8.8.8.8 · Google", "9.9.9.9 · Quad9"].forEach((n, i) => { const b = el("button", "btn ghost", n); b.onclick = () => runPing(i); row.appendChild(b); });
}
async function loadNetworkDiagnostics() {
  const box = $("#networkDetails"); if (!box) return;
  box.replaceChildren(el("p", "muted", T("nt.loading")));
  if (!native) { box.replaceChildren(el("p", "muted", T("nt.nativeOnly"))); return; }
  try {
    const d = await rpc("getNetwork", {}, 12000); box.replaceChildren();
    if (d.error) { box.appendChild(el("p", "muted", d.error)); return; }
    const rows = [];
    (d.adapters || []).forEach(a => {
      const dns = (a.dns || []).join(", ") || "—", gw = (a.gateways || []).join(", ") || "—";
      rows.push([a.name || a.description || a.guid, `${a.up ? T("nt.up") : T("nt.down")} · ${a.type || "—"} · ${a.rxMbps || 0} Mbps`, `RX/TX link: ${a.rxMbps || 0}/${a.txMbps || 0} Mbps · MTU ${a.mtu || "—"} · DHCP ${a.dhcp ? "ON" : "OFF"}`, `Gateway: ${gw}`, `DNS: ${dns}`]);
    });
    if (!rows.length) box.appendChild(el("p", "muted", T("nt.noDetails")));
    rows.forEach(r => { const card = el("div", "net-detail"); card.appendChild(el("strong", "", r[0])); for (let i=1;i<r.length;i++) card.appendChild(el("small", "", r[i])); box.appendChild(card); });
    const tcp = d.tcp || {}; const tcpCard = el("div", "net-detail"); tcpCard.appendChild(el("strong", "", T("nt.tcpState")));
    tcpCard.appendChild(el("small", "", `TcpTimedWaitDelay: ${tcp.tcpTimedWaitDelayState === "valid" ? tcp.tcpTimedWaitDelay : tcp.tcpTimedWaitDelayState || "—"} · MaxUserPort: ${tcp.maxUserPortState === "valid" ? tcp.maxUserPort : tcp.maxUserPortState || "—"}`));
    const firstIf = (tcp.interfaces || [])[0] || {};
    tcpCard.appendChild(el("small", "", `TCPNoDelay: ${firstIf.tcpNoDelayState || "—"} · TcpAckFrequency: ${firstIf.tcpAckFrequencyState || "—"}`)); box.appendChild(tcpCard);
  } catch (e) { box.replaceChildren(el("p", "muted", errText(e))); }
}
let netMonitorBusy = false; const netHistory = [];
async function sampleNetworkMonitor() {
  if (!native || currentPage !== "network" || netMonitorBusy) return; netMonitorBusy = true;
  try { const r = await rpc("networkMonitor", {}, 12000); if (r.error) throw {code:r.error};
    const gateways = r.gateways || [], good = gateways.filter(g => g.state === "ok");
    const avg = good.length ? good.reduce((a,g)=>a+g.avgMs,0)/good.length : null;
    const loss = good.length ? good.reduce((a,g)=>a+g.lossPercent,0)/good.length : (gateways.length ? 100 : null);
    const jitter = good.length ? good.reduce((a,g)=>a+g.jitterMs,0)/good.length : null;
    $("#netDown").textContent = r.rateReady ? Number(r.downloadMbps).toFixed(2) : "…"; $("#netUp").textContent = r.rateReady ? Number(r.uploadMbps).toFixed(2) : "…";
    $("#netGateway").textContent = avg == null ? "—" : avg.toFixed(1); $("#netLoss").textContent = loss == null ? "—" : loss.toFixed(1); $("#netJitter").textContent = jitter == null ? "—" : jitter.toFixed(1);
    $("#netLiveState").textContent = "LIVE"; $("#netMonitorNote").textContent = good.length ? (r.rateReady ? "Live sample · " : "Initializing interface counters · ") + good.map(g=>g.gateway).join(", ") : "No gateway ICMP replies. Router may block ICMP; throughput counters remain independent.";
    netHistory.push({down:r.rateReady?r.downloadMbps:null,up:r.rateReady?r.uploadMbps:null,latency:avg}); if(netHistory.length>60) netHistory.shift(); drawNetworkHistory();
  } catch(e) { $("#netLiveState").textContent = "ERROR"; $("#netMonitorNote").textContent = errText(e); } finally { netMonitorBusy=false; }
}
function drawNetworkHistory() { const c=$("#netHistory"); if(!c)return; const dpr=window.devicePixelRatio||1,w=c.clientWidth,h=c.clientHeight;c.width=w*dpr;c.height=h*dpr;const x=c.getContext("2d");x.setTransform(dpr,0,0,dpr,0,0);x.clearRect(0,0,w,h);const vals=netHistory.map(v=>v.latency).filter(v=>v!=null);if(vals.length<2)return;const max=Math.max(1,...vals)*1.15;x.beginPath();vals.forEach((v,i)=>{const px=i*w/Math.max(1,vals.length-1),py=h-(v/max)*(h-6)-3;i?x.lineTo(px,py):x.moveTo(px,py)});x.strokeStyle="currentColor";x.lineWidth=1.5;x.stroke(); }
async function runDnsBenchmark() {
  const btn = $("#dnsBenchmarkBtn"), box = $("#dnsResults"); if (!btn || !box) return;
  if (!native) { box.replaceChildren(el("p", "muted", T("nt.nativeOnly"))); return; }
  btn.disabled = true; box.replaceChildren(el("p", "muted", T("nt.dnsRunning")));
  try {
    const r = await rpc("dnsBenchmark", {}, 90000); box.replaceChildren();
    if (r.error) { box.appendChild(el("p", "muted", r.error)); return; }
    (r.servers || []).forEach(s => { const row = el("div", "dns-result"); const left = el("div"); left.appendChild(el("strong", "", `${s.label || s.server} · ${s.server}`)); left.appendChild(el("small", "", s.system ? T("nt.systemDns") : T("nt.publicDns"))); const right = el("strong", "", s.ok > 0 ? `${Number(s.medianMs).toFixed(1)} ms` : T("nt.failed")); row.append(left, right); box.appendChild(row); });
    if (r.fastest && r.fastest.worthSwitching) box.appendChild(el("p", "muted", T("nt.dnsPotential", { name: r.fastest.label, ms: Number(r.fastest.medianMs).toFixed(1) })));
    box.appendChild(el("p", "muted", T("nt.dnsCaveat")));
  } catch (e) { box.replaceChildren(el("p", "muted", errText(e))); }
  finally { btn.disabled = false; }
}
async function runPing(i) {
  const btns = $$("#pingBtns .btn"), radar = $("#radar"); btns.forEach(b => b.disabled = true); radar.classList.add("scan"); SFX.play("scan");
  $("#pingOut").replaceChildren(el("div", "muted", T("nt.running")));
  try { renderPing(await rpc("ping", { target: i }, 30000)); } catch (e) { $("#pingOut").replaceChildren(el("div", "muted", errText(e))); toast(errText(e), true); }
  radar.classList.remove("scan"); btns.forEach(b => b.disabled = false);
}
function renderPing(r) {
  const out = $("#pingOut"); out.replaceChildren();
  if (r.error) { out.appendChild(el("div", "muted", r.error)); return; }
  const stat = (k, v) => { const d = el("div", "stat"); d.appendChild(el("small", "", T(k))); d.appendChild(el("strong", "", v)); return d; };
  const f = v => v == null ? "—" : v.toFixed(1) + " ms";
  out.appendChild(stat("nt.min", f(r.min))); out.appendChild(stat("nt.avg", f(r.avg))); out.appendChild(stat("nt.max", f(r.max)));
  out.appendChild(stat("nt.jitter", f(r.jitter))); out.appendChild(stat("nt.loss", Math.round(100 * r.lost / r.sent) + " %")); out.appendChild(stat("", r.target));
  const c = $("#pingSpark"), dpr = window.devicePixelRatio || 1, w = c.clientWidth, h = c.clientHeight; c.width = w * dpr; c.height = h * dpr;
  const x = c.getContext("2d"); x.setTransform(dpr, 0, 0, dpr, 0, 0); x.clearRect(0, 0, w, h);
  const s = r.samples || []; if (s.length < 2) return; const mx = Math.max(...s) * 1.2, mn = Math.min(...s) * 0.8;
  x.strokeStyle = "#fff"; x.lineWidth = 1.6; x.beginPath(); s.forEach((v, i) => { const px = 4 + (w - 8) * i / (s.length - 1), py = h - 4 - (h - 8) * (v - mn) / Math.max(1, mx - mn); i ? x.lineTo(px, py) : x.moveTo(px, py); }); x.stroke();
  x.fillStyle = "#fff"; s.forEach((v, i) => { const px = 4 + (w - 8) * i / (s.length - 1), py = h - 4 - (h - 8) * (v - mn) / Math.max(1, mx - mn); x.fillRect(px - 2, py - 2, 4, 4); });
}

/* ---------------- navigation ---------------- */
let currentPage = "overview";
function go(page) {
  if (page === currentPage) return; currentPage = page;
  $$(".nav-item").forEach(b => b.classList.toggle("active", b.dataset.page === page));
  $$(".page").forEach(p => p.classList.toggle("active", p.id === "page-" + page));
  $("#crumb").textContent = T("nav." + page).toUpperCase(); $("#scroll").scrollTop = 0; SFX.play("nav");
  if (page === "performance" || page === "policy" || page === "registry") loadTweaks(); if (page === "backup") loadHistory(); if (page === "diagnostics") loadDiagnostics(); if (page === "network") { renderAdapters(); loadNetworkDiagnostics(); sampleNetworkMonitor(); } if (page === "overview") drawChart();
}

/* ---------------- settings UI ---------------- */
function setSeg(id, val) { $$(`#${id} button`).forEach(b => b.classList.toggle("on", b.dataset.v === val)); }
function applySettings() {
  LANG.cur = S.lang; LANG.apply(); $("#langBtn").textContent = S.lang.toUpperCase();
  document.body.dataset.motion = S.motion; VFX.setMotion(S.motion); VFX.setQuality(S.vfx);
  SFX.setMuted(S.muted); SFX.setVolume(S.vol); $("#sndBtn").classList.toggle("muted", S.muted); $("#volRange").value = Math.round(S.vol * 100);
  setSeg("ctlLang", S.lang); setSeg("ctlMotion", S.motion); setSeg("ctlVfx", S.vfx); setSeg("ctlSound", S.muted ? "off" : "on");
  $("#crumb").textContent = T("nav." + currentPage).toUpperCase(); $("#engineSub").textContent = native ? "Native bridge" : "Browser preview";
  renderTweaks(); loadHistory(); renderAdapters(); buildPingButtons(); if (currentPage === "network") loadNetworkDiagnostics(); if (lastTel) { renderSys(lastTel); applyAdmin(lastTel.elevated); } else applyAdmin(false); drawChart();
}
function bindSettings() {
  $("#ctlLang").onclick = e => { const v = e.target.dataset && e.target.dataset.v; if (v) { S.lang = v; save(); applySettings(); } };
  $("#langBtn").onclick = () => { S.lang = S.lang === "en" ? "th" : "en"; save(); applySettings(); };
  $("#ctlMotion").onclick = e => { const v = e.target.dataset && e.target.dataset.v; if (v) { S.motion = v; save(); applySettings(); } };
  $("#ctlVfx").onclick = e => { const v = e.target.dataset && e.target.dataset.v; if (v) { S.vfx = v; save(); applySettings(); } };
  const mute = m => { S.muted = m; save(); applySettings(); if (!m) SFX.play("toggle"); };
  $("#ctlSound").onclick = e => { const v = e.target.dataset && e.target.dataset.v; if (v) mute(v === "off"); };
  $("#sndBtn").onclick = () => mute(!S.muted);
  $("#volRange").oninput = e => { S.vol = e.target.value / 100; SFX.setVolume(S.vol); save(); };
  $("#testSnd").onclick = () => SFX.play("verified");
}

/* ---------------- boot ---------------- */
function bind() {
  $("#nav").onclick = e => { const b = e.target.closest(".nav-item"); if (b) go(b.dataset.page); };
  $("#adminBtn").onclick = async () => { if (lastTel && lastTel.elevated) return; try { await rpc("relaunchAdmin"); } catch (e) { toast(errText(e), true); } };
  $("#diagRefresh").onclick = () => loadDiagnostics();
  $("#netRefresh").onclick = () => { loadNetworkDiagnostics(); sampleNetworkMonitor(); };
  $("#dnsBenchmarkBtn").onclick = () => runDnsBenchmark();
  $("#openExportsBtn").onclick = async () => { try { await rpc("openExports"); } catch (e) { toast(errText(e), true); } };
  $("#exportBtn").onclick = async () => { try { const r = await rpc("exportBackup", {}, 20000); toast(T("toast.exported", { n: r.count })); } catch (e) { toast(errText(e), true); } };
  $("#logsBtn").onclick = async () => { try { await rpc("openLogs"); toast(T("toast.logs")); } catch (e) { toast(errText(e), true); } };
  $("#revertAllBtn").onclick = async () => {
    const ok = await confirmModal({ kind: T("bk.revertAll"), title: T("bk.revertAll"), desc: T("bk.note"), risk: 0, okKey: "md.confirmRevert" }); if (!ok) return;
    FX.show("reverting"); SFX.play("revert"); await sleep(900);
    try { const r = await rpc("revertAll", {}, 30000); FX.set("reverted"); await sleep(700); FX.hide(); toast(T("toast.revertAll", { n: r.reverted, f: r.failed }), r.failed > 0); } catch (e) { FX.hide(); toast(errText(e), true); }
    loadTweaks(); loadHistory();
  };
  // global micro-interactions: ripple, click + hover sfx, audio unlock
  document.addEventListener("pointerdown", e => { SFX.unlock(); const b = e.target.closest(".btn"); if (b && !b.disabled) { const r = b.getBoundingClientRect(), s = Math.max(r.width, r.height), rp = el("span", "ripple"); rp.style.width = rp.style.height = s + "px"; rp.style.left = (e.clientX - r.left - s / 2) + "px"; rp.style.top = (e.clientY - r.top - s / 2) + "px"; b.appendChild(rp); setTimeout(() => rp.remove(), 650); } }, true);
  document.addEventListener("keydown", () => SFX.unlock(), true);
  document.addEventListener("click", e => { if (e.target.closest(".btn:not(:disabled), .chip-btn, .icon-btn, .seg-ctl button")) SFX.play(e.target.closest(".seg-ctl") ? "toggle" : "click"); });
  document.addEventListener("pointerover", e => { const t = e.target.closest(".nav-item, .btn:not(:disabled), .chip-btn, .icon-btn"); if (t && !t.contains(e.relatedTarget)) SFX.play("hover"); });
  window.addEventListener("resize", () => drawChart());
  $("#retryBtn").onclick = async () => { try { const r = await rpc("recover", {}, 20000); toast(r.unresolved ? T("toast.recoverFail", { n: r.unresolved }) : T("toast.recovered"), r.unresolved > 0); } catch (e) { toast(errText(e), true); } loadTweaks(); loadHistory(); };
  bindSettings();
}
function init() {
  if (!native) $("#previewTag").hidden = false;
  bind(); VFX.init(); applySettings(); VFX.boot(() => { poll(); });
  setInterval(poll, 1000); setInterval(sampleNetworkMonitor, 2500); poll(); loadTweaks();
}
init();
})();
