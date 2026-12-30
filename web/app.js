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
    if (native) window.chrome.webview.postMessage(JSON.stringify(msg)); else { clearTimeout(to); pending.delete(id); rej({ code: "NO_BRIDGE" }); }
  });
}
if (native) window.chrome.webview.addEventListener("message", e => onMessage(e.data));
const errText = e => T("err." + ((e && e.code) || "UNKNOWN")) ;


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
async function loadTweaks() { try { tweakData = await rpc("getTweaks"); renderTweaks(); if (currentPage === "policy") renderPolicyStatus(); if (tweakData.historyNote && !warnedHist) { warnedHist = true; const k = "warn." + tweakData.historyNote; if (has(k)) toast(T(k), true); } } catch (e) { toast(errText(e), true); } }
let policyCatalog = null;
async function loadPolicyStatus() {
  const box = $("#policyStatus"); if (!box) return;
  box.replaceChildren(el("p", "muted", T("po.statusLoading")));
  if (!native) { renderPolicyStatus(T("nt.nativeOnly")); return; }
  try { policyCatalog = await rpc("getPolicyCatalog", {}, 12000); renderPolicyStatus(); }
  catch (e) { renderPolicyStatus(errText(e)); }
}
function renderPolicyStatus(error) {
  const box = $("#policyStatus"); if (!box) return; box.replaceChildren();
  if (error) { box.appendChild(el("p", "muted", error)); return; }
  const list = (tweakData.tweaks || []).filter(t => t.category === "policy");
  const applied = list.filter(t => t.applied).length;
  const pending = list.filter(t => t.pending).length;
  const unsupported = list.filter(t => t.reason === "unsupported" || t.supported === false).length;
  const adminRequired = list.filter(t => t.reason === "needs_admin").length;
  const gp = policyCatalog && policyCatalog.gpedit;
  const cells = [
    [T("po.gpedit"), gp == null ? T("dg.na") : (gp ? T("po.gpeditYes") : T("po.gpeditNo"))],
    [T("po.policyCount"), `${list.length}`],
    [T("po.appliedCount"), `${applied} / ${list.length}`],
    [T("po.pendingCount"), `${pending}`],
    [T("po.adminCount"), `${adminRequired}`],
    [T("po.unsupportedCount"), `${unsupported}`],
    [T("po.edition"), policyCatalog && policyCatalog.edition ? policyCatalog.edition : T("dg.na")]
  ];
  cells.forEach(([k,v]) => { const item=el("div","status-item"); item.appendChild(el("small","",k)); item.appendChild(el("strong","",v)); box.appendChild(item); });
  const details=$("#policyDetails"); if(details){details.replaceChildren();(policyCatalog?.policies||[]).forEach(p=>{const c=el("div","net-detail");c.appendChild(el("strong","",p.id+" · "+p.state+(p.conflict?" · CONFLICT":"")));c.appendChild(el("small","","Windows default: "+(p.windowsDefault||"—")));c.appendChild(el("small","","Recommended: "+(p.recommended?JSON.stringify(p.recommended):"—")));const a=p.admx||{};c.appendChild(el("small","","ADMX: "+p.admxFile+" / "+p.admxPolicy+" · "+(a.parsed?"parsed":"not available on this Windows image")));if(a.displayName)c.appendChild(el("small","","Policy: "+a.displayName));if(a.explainText)c.appendChild(el("small","",a.explainText));if(a.registryKey)c.appendChild(el("small","","Registry: "+a.registryKey+"\\"+(a.valueName||"")));(p.observedSources||[]).forEach(v=>{if(v.exists)c.appendChild(el("small","",v.source+": "+v.type+" = "+v.value));});c.appendChild(el("small","muted",p.precedenceNote||""));details.appendChild(c);});if(!(policyCatalog?.policies||[]).length)details.appendChild(el("p","muted","No policy definitions in the current catalog."));}
}
function renderTweaks() {
  const perf = $("#tweaksPerf"), pol = $("#tweaksPolicy"), reg = $("#tweaksRegistry"); perf.replaceChildren(); pol.replaceChildren(); if (reg) reg.replaceChildren();
  let ip = 0, iq = 0, ir = 0;
  $("#pendingBanner").hidden = !tweakData.tweaks.some(t => t.pending);
  tweakData.tweaks.forEach(tw => { const isPol = tw.category === "policy", isReg = tw.category === "registry"; const target = isReg ? reg : (isPol ? pol : perf); if (target) target.appendChild(tweakCard(tw, isReg ? ++ir : (isPol ? ++iq : ++ip))); });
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
    const nv = g.nvidia, na = T("dg.na"), has_ = v => v !== undefined && v !== null;
    if (nv && nv.available) (nv.devices || []).forEach(dv => {
      rows.push([T("hw.device"), dv.name || "NVIDIA"]);
      if (has_(dv.tempC)) rows.push([T("hw.temp"), `${dv.tempC} °C`]);
      if (has_(dv.graphicsMhz)) rows.push([T("hw.gclock"), `${dv.graphicsMhz} MHz` + (has_(dv.graphicsMaxMhz) ? ` · ${T("hw.max")} ${dv.graphicsMaxMhz} MHz` : "")]);
      if (has_(dv.memoryMhz)) rows.push([T("hw.mclock"), `${dv.memoryMhz} MHz`]);
      if (has_(dv.powerW)) rows.push([T("hw.power"), `${Number(dv.powerW).toFixed(1)} W` + (has_(dv.powerLimitW) ? ` · ${T("hw.limit")} ${Number(dv.powerLimitW).toFixed(0)} W` : "")]);
      if (has_(dv.gpuUtilPct)) rows.push([T("hw.util"), `${dv.gpuUtilPct}% / ${has_(dv.memUtilPct) ? dv.memUtilPct + "%" : na}`]);
      if (has_(dv.pstate)) rows.push([T("hw.pstate"), "P" + dv.pstate]);
      if (Array.isArray(dv.throttleReasons)) rows.push([T("hw.throttle"), dv.throttleReasons.length ? dv.throttleReasons.map(r => has("hw.thr." + r) ? T("hw.thr." + r) : r).join(", ") : T("hw.noThrottle")]);
    });
    else if (g.nvidiaDetected && nv) rows.push([T("hw.nvml"), has("hw.nvmlReason." + nv.reason) ? T("hw.nvmlReason." + nv.reason) : String(nv.reason || na)]);
    else if (!g.nvidiaDetected && (g.adapters || []).length) rows.push([T("hw.sensors"), T("hw.nonNvidia")]);
    dgFill("#diagGpu", rows);
  } else dgFill("#diagGpu", [[T("dg.gpu"), T("dg.sectionFail")]]);
  const findingBox = $("#diagFindings");
  if (findingBox) {
    findingBox.replaceChildren();
    const findings = [
      ...((p && p.findings) || []).map(f => ({...f, area:"CPU"})),
      ...((g && g.findings) || []).map(f => ({...f, area:"GPU"}))
    ];
    if (!findings.length) findingBox.appendChild(el("p","muted",T("dg.noFindings")));
    findings.forEach(f => {
      const row=el("div","status-line");
      row.appendChild(el("span","status-dot " + (f.severity === "warn" ? "warn" : "info")));
      const body=el("div"); body.appendChild(el("strong","",T("dg.finding."+f.code)));
      body.appendChild(el("small","",`${f.area} · ${T(f.severity === "warn" ? "dg.severityWarn" : "dg.severityInfo")}`));
      row.appendChild(body); findingBox.appendChild(row);
    });
  }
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
let networkConfigData = null;
async function loadNetworkConfig() {
  const status=$("#netConfigStatus"); if(!status)return; status.textContent="Loading network configuration…";
  if(!native){status.textContent=T("nt.nativeOnly");return;}
  try{networkConfigData=await rpc("getNetworkConfig",{},20000);const sel=$("#netAdapterSelect");sel.replaceChildren();(networkConfigData.adapters||[]).forEach(a=>{const o=document.createElement("option");o.value=a.guid;o.textContent=`${a.name} · MTU ${a.mtu} · ${a.up?"Up":"Down"}`;sel.appendChild(o);});const syncAdapter=()=>{const a=(networkConfigData.adapters||[]).find(x=>x.guid===sel.value);if(a){$("#netDnsServers").value=(a.dns||[]).join(", ");$("#netMtuValue").value=a.mtu||1500;}};sel.onchange=syncAdapter;syncAdapter();if(networkConfigData.tcpReadable)$("#netTcpLevel").value=networkConfigData.tcpAutoTuning;status.textContent=`Admin: ${networkConfigData.elevated?"yes":"no"} · TCP auto-tuning: ${networkConfigData.tcpAutoTuning} · ${networkConfigData.dnsScope} · ${networkConfigData.mtuScope}`;}
  catch(e){status.textContent=errText(e);}
}
async function applyNetworkConfig(action){
  const guid=$("#netAdapterSelect").value;let args={action};
  if(action==="dns"){const servers=$("#netDnsServers").value.split(",").map(x=>x.trim()).filter(Boolean);args.guid=guid;args.servers=servers;if(!servers.length){toast("Enter at least one IPv4 DNS server.",true);return;}}
  if(action==="mtu"){args.guid=guid;args.value=Number($("#netMtuValue").value);}
  if(action==="tcp")args.value=$("#netTcpLevel").value;
  if(!window.confirm(`Apply ${action.toUpperCase()} network change? A restore point will be saved first.`))return;
  const status=$("#netConfigStatus");status.textContent=`Applying ${action}…`;
  try{const r=await rpc("applyNetworkConfig",args,30000);status.textContent=`Applied ${action}. Restore point: ${r.restorePoint||"saved"}.`;await Promise.all([loadNetworkConfig(),loadNetworkDiagnostics()]);}
  catch(e){status.textContent=errText(e);toast(errText(e),true);}
}
async function restoreNetworkConfig(action){const guid=$("#netAdapterSelect").value;if((action==="dns"||action==="mtu")&&!guid){toast("Select an adapter first.",true);return;}if(!window.confirm(`Restore the saved ${action.toUpperCase()} network settings?`))return;const status=$("#netConfigStatus");status.textContent=`Restoring ${action}…`;try{await rpc("restoreNetworkConfig",{action,guid},30000);status.textContent=`${action.toUpperCase()} restored.`;await Promise.all([loadNetworkConfig(),loadNetworkDiagnostics()]);}catch(e){status.textContent=errText(e);toast(errText(e),true);}}
// ---- FiveM QoS (DSCP) : exe names are discovered by the native side from files/processes, never typed in the UI ----
async function loadFivemQos(keepStatus) {
  const box=$("#qosList"),status=$("#qosStatus"); if(!box)return;
  if(!native){box.textContent=T("nt.nativeOnly");return;}
  box.textContent=T("qos.scanning");
  try{
    const d=await rpc("getFivemQos",{},20000); box.replaceChildren();
    if(d.hasRestorePoint){$("#qosDscp").value=String(d.dscp);$("#qosThrottle").value=String(d.throttleMbps||0);}
    if(!(d.discovered||[]).length){box.textContent=T("qos.none");}
    (d.discovered||[]).forEach(x=>{const r=document.createElement("div");r.textContent=`${x.exe} · ${T("qos.st."+x.state)}${x.running?" · "+T("qos.running"):""}`;box.appendChild(r);});
    (d.stale||[]).forEach(x=>{const r=document.createElement("div");r.textContent=`${x.exe} · ${T("qos.st.stale")}`;box.appendChild(r);});
    if(!keepStatus)status.textContent=`Admin: ${d.elevated?"yes":"no"}`;
  }catch(e){box.textContent=errText(e);}
}
async function applyFivemQos() {
  if(!window.confirm(T("qos.confirmApply")))return;
  const status=$("#qosStatus");status.textContent=T("qos.applying");
  try{const r=await rpc("applyFivemQos",{dscp:Number($("#qosDscp").value),throttleMbps:Number($("#qosThrottle").value)},90000);
    status.textContent=`${T("qos.applied")}: ${(r.applied||[]).join(", ")}${(r.skipped||[]).length?" · "+T("qos.skipped")+": "+r.skipped.map(s=>s.exe).join(", "):""}. ${T("qos.refreshNote")}`;
    await loadFivemQos(true);}
  catch(e){status.textContent=errText(e);toast(errText(e),true);}
}
async function restoreFivemQos() {
  if(!window.confirm(T("qos.confirmRestore")))return;
  const status=$("#qosStatus");
  try{const r=await rpc("restoreFivemQos",{},30000);status.textContent=`${T("qos.restored")}: ${r.removed}`;await loadFivemQos(true);}
  catch(e){status.textContent=errText(e);toast(errText(e),true);}
}
async function runPathMtu(){const box=$("#netPathMtuResult");box.textContent="Testing DF path MTU…";try{const r=await rpc("networkPathMtu",{target:$("#netMtuTarget").value.trim()},20000);box.textContent=r.conclusive?`Estimated IPv4 path MTU: ${r.estimatedIpv4Mtu} bytes (payload ${r.maxPayloadBytes}).`:(r.state||"Inconclusive");}catch(e){box.textContent=errText(e);}}
let networkBaseline=null;
async function captureNetworkSample(){const monitor1=await rpc("networkMonitor",{},20000);await sleep(1100);const monitor=await rpc("networkMonitor",{},20000);const dns=await rpc("dnsBenchmark",{},90000);const gateway=(monitor.gateways||[]).find(g=>g.state==="ok")||null;const system=(dns.servers||[]).filter(s=>s.system&&s.ok>0).map(s=>Number(s.medianMs));const avgDns=system.length?system.reduce((a,b)=>a+b,0)/system.length:null;return {monitor,dns,gateway,avgDns};}
async function runNetworkBeforeAfter(after){const box=$("#netCompareResult");box.textContent=after?"Capturing AFTER measurements…":"Capturing BEFORE baseline…";try{const sample=await captureNetworkSample();if(!after){networkBaseline=sample;box.textContent=`Baseline saved · Gateway: ${sample.gateway?sample.gateway.avgMs+" ms":"unavailable"} · System DNS median avg: ${sample.avgDns==null?"unavailable":sample.avgDns.toFixed(1)+" ms"}.`;return;}if(!networkBaseline){box.textContent="Capture BEFORE first.";return;}const before=networkBaseline;const delta=(a,b)=>a==null||b==null?"n/a":`${(b-a)>0?"+":""}${(b-a).toFixed(1)} ms`;const bg=before.gateway?.avgMs??null,ag=sample.gateway?.avgMs??null;const bl=before.gateway?.lossPercent??null,al=sample.gateway?.lossPercent??null;const dnsDelta=delta(before.avgDns,sample.avgDns);const rate=sample.monitor.rateReady?`Passive link traffic: ↓ ${Number(sample.monitor.downloadMbps).toFixed(2)} / ↑ ${Number(sample.monitor.uploadMbps).toFixed(2)} Mbps`:`Passive link traffic: sampling not ready`;box.textContent=`Gateway RTT change: ${delta(bg,ag)} · loss change: ${bl==null||al==null?"n/a":(al-bl).toFixed(1)+" percentage points"} · system DNS median-average change: ${dnsDelta}. ${rate}. Compare under similar workload; these are observations, not proof of game latency improvement.`;}catch(e){box.textContent=errText(e);}}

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
    const tcpVal = (v, st) => st === "valid" ? String(v) : (st === "not_set" ? T("nx.notSet") : (st || "—"));
    (tcp.interfaces || []).forEach(it => tcpCard.appendChild(el("small", "", T("nx.tcpIf", { n: it.name || it.guid, a: tcpVal(it.tcpNoDelay, it.tcpNoDelayState), b: tcpVal(it.tcpAckFrequency, it.tcpAckFrequencyState) }))));
    box.appendChild(tcpCard);
    const kwVal = (k, v) => {
      if (v === undefined || v === null || v === "") return T("nx.absent");
      if (k === "*FlowControl") return has("nx.fc." + v) ? T("nx.fc." + v) : T("nx.raw", { v });
      if (k === "*SpeedDuplex") return v === "0" ? T("nx.auto") : T("nx.raw", { v });
      return v === "1" ? T("nx.on") : v === "0" ? T("nx.off") : T("nx.raw", { v });
    };
    const KW = [["*RSS", "nx.kw.rss"], ["*InterruptModeration", "nx.kw.im"], ["*EEE", "nx.kw.eee"], ["*FlowControl", "nx.kw.fc"], ["*GreenEthernet", "nx.kw.green"], ["*WakeOnMagicPacket", "nx.kw.wol"], ["*SpeedDuplex", "nx.kw.sd"]];
    (d.driver || []).forEach(dr => { const card = el("div", "net-detail"); card.appendChild(el("strong", "", dr.description || dr.guid || "—"));
      KW.forEach(([k, lab]) => card.appendChild(el("small", "", `${T(lab)}: ${kwVal(k, (dr.keywords || {})[k])}`))); box.appendChild(card); });
    if ((d.driver || []).length) box.appendChild(el("p", "muted small", T("nx.driverNote")));
    const netFindings=[...(tcp.findings||[]),...((d.driver||[]).flatMap(a=>a.findings||[]))];
    netFindings.forEach(f=>{const row=el("div","status-line");row.appendChild(el("span","status-dot "+(f.severity==="warn"?"warn":"info")));const body=el("div");body.appendChild(el("strong","",T("nt.finding."+f.code)));body.appendChild(el("small","",T(f.severity==="warn"?"dg.severityWarn":"dg.severityInfo")));row.appendChild(body);box.appendChild(row);});
    if (d.adapterError) box.appendChild(el("p","muted",T("nt.adapterQueryError",{code:d.adapterError})));
  } catch (e) { box.replaceChildren(el("p", "muted", errText(e))); }
}
async function loadNetworkMonitor() {
  const box=$("#networkMonitor"); if (!box) return;
  box.replaceChildren(el("p","muted",T("nt.monitorLoading")));
  if (!native) { box.replaceChildren(el("p","muted",T("nt.nativeOnly"))); return; }
  try { renderNetworkMonitor(await rpc("networkMonitor", {}, 20000)); }
  catch(e) { box.replaceChildren(el("p","muted",errText(e))); }
}
function renderNetworkMonitor(data) {
  const box=$("#networkMonitor"); if (!box) return; box.replaceChildren();
  if (!data || data.error) { box.appendChild(el("p","muted",data && data.error ? data.error : T("nt.monitorUnavailable"))); return; }
  const cells=[
    [T("nt.activeInterfaces"),String(data.activeInterfaces ?? 0)],
    [T("nt.download"),data.rateReady ? `${Number(data.downloadMbps||0).toFixed(2)} Mbps` : T("nt.firstSample")],
    [T("nt.upload"),data.rateReady ? `${Number(data.uploadMbps||0).toFixed(2)} Mbps` : T("nt.firstSample")]
  ];
  cells.forEach(([k,v])=>{const item=el("div","status-item");item.appendChild(el("small","",k));item.appendChild(el("strong","",v));box.appendChild(item);});
  const gateways=data.gateways||[];
  gateways.forEach(g=>{
    const row=el("div","status-line");
    row.appendChild(el("span","status-dot "+(g.state==="ok"?"good":"warn")));
    const body=el("div"); body.appendChild(el("strong","",`${T("nt.gateway")} ${g.gateway||"—"}`));
    const detail=g.state==="ok" ? T("nx.gwDetail",{min:Number(g.minMs||0).toFixed(0),avg:Number(g.avgMs||0).toFixed(1),max:Number(g.maxMs||0).toFixed(0),j:Number(g.jitterMs||0).toFixed(1),l:Number(g.lossPercent||0).toFixed(0)}) : T("nt.gatewayNoReply");
    body.appendChild(el("small","",detail)); row.appendChild(body); box.appendChild(row);
  });
  if (!gateways.length) box.appendChild(el("p","muted",T("nt.noGateway")));
  box.appendChild(el("p","muted small",T("nt.monitorCaveat")));
}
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

/* ---------------- gaming profiles ---------------- */
let profileData = { profiles: [] }, profileBusy = false;
const profileOpt = {}, profileRes = {}, profileBk = {};   // per profile id: include-optional flag, last result, open backup list
async function loadProfiles() {
  if (!native) { renderProfiles(); return; }
  try { profileData = await rpc("getProfiles", {}, 12000); renderProfiles(); } catch (e) { renderProfiles(errText(e)); }
}
function renderProfiles(msg) {
  const box = $("#profileList"); if (!box) return; box.replaceChildren();
  const list = profileData.profiles || [];
  if (msg || !list.length) { box.appendChild(el("p", "muted", msg || (native ? T("bk.empty") : T("nt.nativeOnly")))); return; }
  list.forEach((p, i) => box.appendChild(profileCard(p, i + 1)));
}
const tweakName = id => has("tw." + id + ".name") ? T("tw." + id + ".name") : id;
const profileIncluded = p => (p.members || []).filter(m => !m.optional || profileOpt[p.id]);
function profileRisk(p) { return Math.max(0, ...profileIncluded(p).filter(m => !m.applied).map(m => m.risk || 0)); }
function profileCard(p, n) {
  const members = p.members || [], optCount = members.filter(m => m.optional).length;
  const allApplied = p.totalCount > 0 && p.appliedCount === p.totalCount;
  const c = el("article", "card tw gm" + (allApplied ? " is-applied" : ""));
  const head = el("div", "tw-head"), left = el("div");
  left.appendChild(el("div", "tw-no", "PROFILE " + String(n).padStart(2, "0")));
  left.appendChild(el("h3", "", p.name)); head.appendChild(left);
  const b = el("div", "badges"); const det = el("span", "badge", T("gm.det." + (p.detected || "unknown"))); det.title = T("gm.detNote"); b.appendChild(det); head.appendChild(b); c.appendChild(head);
  (p.notes || []).forEach(k => { if (has("gm.note." + k)) c.appendChild(el("div", "caveat", T("gm.note." + k))); });
  const lst = el("div", "gm-members"); lst.appendChild(el("div", "tw-no", T("gm.members")));
  members.forEach(m => {
    const r = el("div", "gm-m" + (m.applied ? " on" : "") + (m.available === false ? " off" : "")); r.appendChild(el("i"));
    r.appendChild(el("span", "", tweakName(m.tweak) + (m.optional ? " · " + T("gm.optional") : "")));
    if (m.available === false) r.appendChild(el("small", "", T(m.reason === "unsupported" ? "gm.reasonUnsupported" : "gm.reasonAdmin"))); else r.appendChild(el("small", "", ""));
    lst.appendChild(r);
  });
  c.appendChild(lst);
  if (optCount) {
    const lb = el("label", "gm-opt"), cb = document.createElement("input"); cb.type = "checkbox"; cb.checked = !!profileOpt[p.id];
    cb.onchange = () => { profileOpt[p.id] = cb.checked; renderProfiles(); }; lb.appendChild(cb); lb.appendChild(el("span", "", T("gm.optToggle", { n: optCount }))); c.appendChild(lb);
  }
  const res = profileRes[p.id];
  if (res) {
    const sub = el("div", "gm-sub"); sub.appendChild(el("div", "eyebrow", T("gm.lastRun")));
    (res.results || []).forEach(r => { const row = el("div", "gm-row"); row.appendChild(el("span", "", tweakName(r.tweak)));
      row.appendChild(el("span", "", has("gm.res." + r.result) ? T("gm.res." + r.result) : (has("err." + r.result) ? T("err." + r.result) : r.result))); row.appendChild(el("span", "")); sub.appendChild(row); });
    c.appendChild(sub);
  }
  const bk = profileBk[p.id]; if (bk) c.appendChild(backupPanel(p, bk));
  const foot = el("div", "tw-foot"); foot.appendChild(el("span", "state-chip" + (allApplied ? " on" : ""), T("gm.applied", { a: p.appliedCount, t: p.totalCount })));
  const act = el("div", "gm-actions");
  const mk = (cls, key, fn) => { const x = el("button", "btn" + (cls ? " " + cls : ""), T(key)); x.disabled = profileBusy; x.onclick = fn; act.appendChild(x); return x; };
  mk("", "gm.apply", () => profileApply(p));
  mk("ghost", "gm.revert", () => profileRevert(p));
  mk("ghost", "gm.backup", () => profileBackupNow(p));
  mk("ghost", bk ? "gm.hideBackups" : "gm.restore", () => toggleBackups(p));
  foot.appendChild(act); c.appendChild(foot); return c;
}
function backupPanel(p, bk) {
  const sub = el("div", "gm-sub");
  if (bk.loading) { sub.appendChild(el("p", "muted", T("gm.loadingBackups"))); return sub; }
  if (bk.error) { sub.appendChild(el("p", "muted", bk.error)); return sub; }
  const list = (bk.list || []).slice().sort((x, y) => (y.created || 0) - (x.created || 0));
  if (!list.length) { sub.appendChild(el("p", "muted", T("gm.noBackups"))); return sub; }
  list.forEach(f => {
    const row = el("div", "gm-row" + (f.valid ? "" : " bad")); const when = backupDate(f);
    row.appendChild(el("span", "mono", when)); row.appendChild(el("span", "", f.valid ? T("gm.bkTweaks", { n: f.tweaks }) : T("gm.bkInvalid") + " · " + (has("err." + f.error) ? T("err." + f.error) : T("gm.bkBadFile"))));
    if (f.valid) { const x = el("button", "btn ghost", T("gm.bkUse")); x.disabled = profileBusy; x.onclick = () => profileRestore(p, f); row.appendChild(x); } else row.appendChild(el("span", ""));
    sub.appendChild(row);
  });
  return sub;
}
function backupDate(f) {
  let ms = f.created ? f.created * 1000 : 0;
  if (!ms) { const m = /-(\d+)\.json$/.exec(f.name || ""); if (m) ms = Number(m[1]); }
  return ms ? new Date(ms).toLocaleString(LANG.cur === "th" ? "th-TH" : "en-GB") : (f.name || "—");
}
async function toggleBackups(p) {
  if (profileBk[p.id]) { delete profileBk[p.id]; renderProfiles(); return; }
  profileBk[p.id] = { loading: true }; renderProfiles();
  try { const d = await rpc("listProfileBackups", { profile: p.id }, 10000); profileBk[p.id] = { list: d.backups || [] }; }
  catch (e) { profileBk[p.id] = { error: errText(e) }; }
  renderProfiles();
}
async function profileRun(cmd, args, stages, timeout) {   // shared FX + rpc + refresh wrapper; returns result or null
  if (profileBusy) return null; profileBusy = true; renderProfiles();
  const motion = document.body.dataset.motion !== "off", revert = stages === "revert";
  FX.show(revert ? "reverting" : "arming"); SFX.play(revert ? "revert" : "arming"); await sleep(motion ? 520 : 50);
  if (!revert) { FX.set("applying"); SFX.play("applying"); }
  let r = null;
  try {
    r = await rpc(cmd, args, timeout);
    FX.set(r.failed > 0 ? "failed" : (revert ? "reverted" : "verified")); SFX.play(r.failed > 0 ? "failed" : (revert ? "notify" : "verified")); await sleep(motion ? 950 : 100);
  } catch (e) { FX.set("failed"); SFX.play("failed"); await sleep(motion ? 1000 : 100); toast(errText(e), true); }
  FX.hide(); profileBusy = false; return r;
}
function profileAfter(p, r, key, extra) {
  profileRes[p.id] = r;
  toast(T(key, extra || { ok: r.ok, failed: r.failed, kept: r.kept || 0 }), r.failed > 0);
  if (r.reboot) toast(T("gm.toast.reboot"));
  if (r.warning === "PROFILE_STATE_NOT_SAVED") toast(T("gm.toast.noState"), true);
}
async function profileApply(p) {
  const includeOpt = !!profileOpt[p.id]; let pv;
  try { pv = await rpc("previewProfile", { profile: p.id, optional: includeOpt }); } catch (e) { toast(errText(e), true); return; }
  const changes = []; (pv.tweaks || []).forEach(t => (t.changes || []).forEach(c => changes.push(c)));
  if (!changes.length) { toast(T("gm.nothingToChange")); return; }
  const ok = await confirmModal({ kind: T("gm.kind"), title: p.name, desc: T("gm.confirmApply", { n: p.name, c: changes.length }), changes,
    note: (p.notes || []).map(k => has("gm.note." + k) ? T("gm.note." + k) : "").filter(Boolean).join("  "), risk: profileRisk(p), okKey: "md.confirm" });
  if (!ok) return;
  const r = await profileRun("applyProfile", { profile: p.id, optional: includeOpt }, "apply", 60000);
  if (r) profileAfter(p, r, "gm.toast.applied");
  await Promise.all([loadProfiles(), loadHistory()]);
}
async function profileRevert(p) {
  const ok = await confirmModal({ kind: T("gm.kind"), title: p.name, desc: T("gm.confirmRevert", { n: p.name }), risk: 0, okKey: "md.confirmRevert" }); if (!ok) return;
  const r = await profileRun("revertProfile", { profile: p.id }, "revert", 60000);
  if (r) profileAfter(p, r, "gm.toast.reverted");
  await Promise.all([loadProfiles(), loadHistory()]);
}
async function profileBackupNow(p) {
  try { const r = await rpc("backupProfile", { profile: p.id }, 15000); toast(T("gm.toast.backup", { n: r.tweaks })); if (profileBk[p.id]) { delete profileBk[p.id]; await toggleBackups(p); } }
  catch (e) { toast(errText(e), true); }
}
async function profileRestore(p, f) {
  const ok = await confirmModal({ kind: T("gm.kind"), title: p.name, desc: T("gm.confirmRestore", { n: p.name, d: backupDate(f) }), risk: profileRisk({ ...p, members: p.members.map(m => ({ ...m, applied: false })) }) >= 2 ? 2 : 1, okKey: "md.confirm" }); if (!ok) return;
  const r = await profileRun("restoreProfile", { profile: p.id, name: f.name }, "apply", 60000);
  if (r) profileAfter(p, r, "gm.toast.restored");
  delete profileBk[p.id]; await Promise.all([loadProfiles(), loadHistory()]);
}

/* ---------------- saved backups: list / inspect / restore ---------------- */
let backupData = null, backupBusy = false; const backupPlan = {}, backupRes = {};
async function loadBackups() {
  if (!$("#backupList")) return;
  if (!native) { backupData = null; renderBackups(); return; }
  try { backupData = await rpc("listBackups", {}, 12000); } catch (e) { backupData = { error: errText(e) }; }
  renderBackups();
}
function renderBackups() {
  const box = $("#backupList"); if (!box) return; box.replaceChildren();
  const msg = k => box.appendChild(el("div", "empty", k));
  if (!native) { msg(T("nt.nativeOnly")); return; }
  if (!backupData) { msg(T("br.loading")); return; }
  if (backupData.error) { msg(backupData.error); return; }
  const list = backupData.backups || []; if (!list.length) { msg(T("br.empty")); return; }
  list.forEach(f => box.appendChild(backupItem(f)));
}
function backupWhen(f) {
  let ms = f.created ? f.created * 1000 : 0;
  if (!ms) { const m = /-(\d+)\.json$/.exec(f.name || ""); if (m) ms = Number(m[1]) * 1000; }
  return ms ? new Date(ms).toLocaleString(LANG.cur === "th" ? "th-TH" : "en-GB") : (f.name || "—");
}
function backupItem(f) {
  const item = el("div", "br-item"), row = el("div", "br-row" + (f.valid ? "" : " bad"));
  row.appendChild(el("span", "mono", backupWhen(f)));
  row.appendChild(el("span", "", f.valid ? T("br.summary", { t: f.tweaks, x: f.transactions }) : T("br.invalid") + " · " + (has("err." + f.error) ? T("err." + f.error) : f.error || "")));
  const mk = (cls, key, fn) => { const b = el("button", "btn" + (cls ? " " + cls : ""), T(key)); b.disabled = !f.valid || backupBusy; b.onclick = fn; row.appendChild(b); };
  mk("ghost", backupPlan[f.name] ? "br.hide" : "br.inspect", () => backupInspect(f));
  mk("", "br.restore", () => backupRestore(f));
  item.appendChild(row);
  const pl = backupPlan[f.name]; if (pl) item.appendChild(planPanel(pl));
  const rs = backupRes[f.name]; if (rs) item.appendChild(resultPanel(rs));
  return item;
}
function planPanel(pl) {
  const plan = pl.plan || [], c = x => plan.filter(p => p.action === x).length, sub = el("div", "br-sub");
  sub.appendChild(el("div", "sum", T("br.planSummary", { a: c("apply"), r: c("revert"), n: c("none"), s: c("skip_unknown") + c("skip_unrevertable") })));
  plan.filter(p => p.action !== "none").forEach(p => { const r = el("div", "it"); r.appendChild(el("span", "", tweakName(p.id))); r.appendChild(el("span", "", T("br.act." + p.action))); sub.appendChild(r); });
  return sub;
}
function resultPanel(rs) {
  const sub = el("div", "br-sub"); sub.appendChild(el("div", "sum", T("gm.lastRun") + " · " + T("gm.toast.restored", { ok: rs.ok, failed: rs.failed }).replace(/ Safety backup saved\.| สำรองสถานะก่อนหน้าไว้แล้ว/, "")));
  if (rs.safetyBackup) { const r = el("div", "it"); r.appendChild(el("span", "", T("br.safety"))); r.appendChild(el("span", "mono", String(rs.safetyBackup).split(/[\\/]/).pop())); sub.appendChild(r); }
  (rs.results || []).filter(x => x.action === "apply" || x.action === "revert").forEach(x => {
    const r = el("div", "it"); r.appendChild(el("span", "", tweakName(x.id)));
    r.appendChild(el("span", "", x.result === "ok" ? T("br.res.ok") : (has("err." + x.result) ? T("err." + x.result) : x.result))); sub.appendChild(r); });
  return sub;
}
async function backupInspect(f) {
  if (backupPlan[f.name]) { delete backupPlan[f.name]; renderBackups(); return; }
  try { backupPlan[f.name] = await rpc("inspectBackup", { name: f.name }, 12000); } catch (e) { toast(errText(e), true); }
  renderBackups();
}
async function backupRestore(f) {
  if (backupBusy) return;
  let pl; try { pl = await rpc("inspectBackup", { name: f.name }, 12000); backupPlan[f.name] = pl; } catch (e) { toast(errText(e), true); renderBackups(); return; }
  renderBackups();
  const acts = (pl.plan || []).filter(x => x.action === "apply" || x.action === "revert");
  if (!acts.length) { toast(T("br.nothing")); return; }
  const changes = acts.map(x => ({ target: tweakName(x.id), current: T(x.action === "apply" ? "tw.notApplied" : "tw.applied"), next: T(x.action === "apply" ? "tw.applied" : "tw.notApplied") }));
  const risk = Math.max(0, ...acts.filter(x => x.action === "apply").map(x => { const t = (tweakData.tweaks || []).find(y => y.id === x.id); return t ? t.risk : 1; }));
  const ok = await confirmModal({ kind: T("br.kind"), title: T("br.restoreTitle"), desc: T("br.confirmRestore", { d: backupWhen(f), n: acts.length }), changes, note: T("br.safetyNote"), risk, okKey: "md.confirm" });
  if (!ok) return;
  backupBusy = true; renderBackups();
  const motion = document.body.dataset.motion !== "off";
  FX.show("arming"); SFX.play("arming"); await sleep(motion ? 520 : 50); FX.set("applying"); SFX.play("applying");
  try {
    const r = await rpc("restoreBackup", { name: f.name }, 90000); backupRes[f.name] = r;
    FX.set(r.failed > 0 ? "failed" : "verified"); SFX.play(r.failed > 0 ? "failed" : "verified"); await sleep(motion ? 950 : 100); FX.hide();
    toast(T("br.toast.restored", { ok: r.ok, failed: r.failed }), r.failed > 0);
  } catch (e) { FX.set("failed"); SFX.play("failed"); await sleep(motion ? 1000 : 100); FX.hide(); toast(errText(e), true); }
  backupBusy = false; delete backupPlan[f.name];
  await Promise.all([loadTweaks(), loadHistory(), loadBackups(), loadProfiles()]);
}

/* ---------------- benchmark ---------------- */
let benchCaps = null, benchRuns = null, benchBusy = false, benchOut = null; const benchSel = { a: null, b: null };
const fdate = s => s ? new Date(s * 1000).toLocaleString(LANG.cur === "th" ? "th-TH" : "en-GB") : "—";
const fnum = (v, d = 1) => (v == null || isNaN(v)) ? "—" : Number(v).toFixed(d);
const fbytes = b => b < 1024 ? b + " B" : b < 1048576 ? Math.round(b / 1024) + " KB" : (b / 1048576).toFixed(1) + " MB";
async function runLiveBench(kind) {
  if (benchBusy) return; benchBusy = true; renderBench();
  const box = $("#bnLiveResult"); if (box) box.textContent = kind === "cpu" ? "Running CPU workload…" : "Sampling network counters for 10 seconds… start a trusted transfer now.";
  try {
    const r = kind === "cpu" ? await rpc("benchCpuRun", { seconds: 3 }, 20000) : await rpc("benchNetworkObserve", { seconds: 10 }, 20000);
    if (box) {
      box.replaceChildren();
      const rows = kind === "cpu" ? [
        ["CPU workers", r.workers], ["Elapsed", fnum(r.elapsedSec, 2) + " s"],
        ["Iterations", Number(r.iterations).toLocaleString()], ["Throughput", fnum(r.iterationsPerSec / 1000000, 2) + " M iterations/s"]
      ] : [
        ["Download observed", fnum(r.downloadMbps, 2) + " Mbps"], ["Upload observed", fnum(r.uploadMbps, 2) + " Mbps"],
        ["Duration", fnum(r.durationSec, 2) + " s"], ["Method", "Physical interface byte counters"]
      ];
      rows.forEach(([k,v]) => { const row = el("div", "kv-row"); row.appendChild(el("span", "muted", k)); row.appendChild(el("strong", "", String(v))); box.appendChild(row); });
      box.appendChild(el("p", "muted small", r.note || ""));
    }
  } catch (e) { if (box) box.textContent = errText(e); toast(errText(e), true); }
  benchBusy = false; renderBench();
}

async function loadBench() {
  if (!native) { benchCaps = benchRuns = null; renderBench(); return; }
  const [c, r] = await Promise.allSettled([rpc("benchCaptures", {}, 10000), rpc("benchRuns", {}, 10000)]);
  benchCaps = c.status === "fulfilled" ? c.value : { error: errText(c.reason) };
  benchRuns = r.status === "fulfilled" ? r.value : { error: errText(r.reason) };
  const ids = new Set(((benchRuns && benchRuns.runs) || []).map(x => x.tx));
  ["a", "b"].forEach(k => { if (benchSel[k] && !ids.has(benchSel[k])) { benchSel[k] = null; benchOut = null; } });
  renderBench();
}
const benchRunById = id => ((benchRuns && benchRuns.runs) || []).find(x => x.tx === id);
const benchRunName = r => r ? (r.label || r.file || r.tx) : "—";
function renderBench() {
  const caps = $("#bnCaps"), runs = $("#bnRuns"); if (!caps || !runs) return;
  const lab = $("#bnLabel"); if (lab) lab.placeholder = T("bn.labelPh");
  const msg = (box, t) => box.appendChild(el("div", "empty", t));
  caps.replaceChildren(); runs.replaceChildren();
  if (!native) { msg(caps, T("nt.nativeOnly")); msg(runs, T("nt.nativeOnly")); }
  else {
    if (!benchCaps) msg(caps, T("br.loading")); else if (benchCaps.error) msg(caps, benchCaps.error);
    else if (!(benchCaps.files || []).length) msg(caps, T("bn.noCaps"));
    else benchCaps.files.slice().sort((x, y) => (y.modified || 0) - (x.modified || 0)).forEach(f => {
      const r = el("div", "bn-cap"); r.appendChild(el("span", "mono", f.name)); r.appendChild(el("span", "", fbytes(f.bytes || 0))); r.appendChild(el("span", "", fdate(f.modified)));
      const b = el("button", "btn", T("bn.analyze")); b.disabled = benchBusy; b.onclick = () => benchAnalyzeFile(f); r.appendChild(b); caps.appendChild(r); });
    if (!benchRuns) msg(runs, T("br.loading")); else if (benchRuns.error) msg(runs, benchRuns.error);
    else {
      if (benchRuns.storeNote) runs.appendChild(el("div", "muted small", T("bn.noteStore", { n: benchRuns.storeNote })));
      if (!(benchRuns.runs || []).length) msg(runs, T("bn.noRuns"));
      (benchRuns.runs || []).forEach(r => runs.appendChild(benchRunRow(r)));
    }
  }
  const both = !!(benchSel.a && benchSel.b), sel = $("#bnSel");
  if (sel) sel.textContent = both ? T("bn.selBoth", { a: benchRunName(benchRunById(benchSel.a)), b: benchRunName(benchRunById(benchSel.b)) }) : ((benchSel.a || benchSel.b) ? T("bn.selOne") : T("bn.selHint"));
  ["bnCompare", "bnReport", "bnExpCsv", "bnExpJson"].forEach(id => { const b = $("#" + id); if (b) b.disabled = benchBusy || !both; });
  ["bnAllCsv", "bnAllJson", "bnRefresh", "bnCpuRun", "bnNetRun"].forEach(id => { const b = $("#" + id); if (b) b.disabled = benchBusy || !native; });
  const out = $("#bnOut"); if (out) { out.replaceChildren(); if (benchOut) out.appendChild(benchResultPanel(benchOut)); }
}
function benchRunRow(r) {
  const st = r.stats || {}, row = el("div", "bn-run" + (benchSel.a === r.tx ? " sel-a" : "") + (benchSel.b === r.tx ? " sel-b" : ""));
  ["a", "b"].forEach(k => { const b = el("button", "btn ghost pick" + (benchSel[k] === r.tx ? " on" : ""), T(k === "a" ? "bn.pickA" : "bn.pickB")); b.disabled = benchBusy; b.onclick = () => benchPick(k, r.tx); row.appendChild(b); });
  const nm = el("div"); nm.appendChild(el("strong", "", benchRunName(r))); nm.appendChild(el("small", "", r.file + " · " + fdate(r.time) + " · " + T("bn.tweaks", { n: (r.tweaks || []).length }))); nm.title = (r.tweaks || []).map(tweakName).join(", ");
  row.appendChild(nm);
  row.appendChild(el("span", "stats", `AVG ${fnum(st.avgFps)} · 1% ${fnum(st.low1Fps)} · 0.1% ${st.low01Valid ? fnum(st.low01Fps) : "—"} · P99 ${fnum(st.p99FrameMs, 2)} ms · ${T("bn.frames", { n: st.frames })}`));
  return row;
}
function benchPick(k, id) {
  const o = k === "a" ? "b" : "a";
  benchSel[k] = benchSel[k] === id ? null : id; if (benchSel[o] === benchSel[k]) benchSel[o] = null;
  benchOut = null; renderBench();
}
async function benchAnalyzeFile(f) {
  if (benchBusy) return; benchBusy = true; renderBench();
  const label = ($("#bnLabel").value || "").trim();
  try { const r = await rpc("benchAnalyze", { file: f.name, label }, 90000); toast(T("bn.toast.analyzed", { fps: fnum(r.stats && r.stats.avgFps) })); }
  catch (e) { toast(errText(e), true); }
  benchBusy = false; await loadBench();
}
async function benchCompareRun(kind) {
  if (benchBusy || !benchSel.a || !benchSel.b) return; benchBusy = true; renderBench();
  try { benchOut = { kind, data: await rpc(kind === "report" ? "benchReport" : "benchCompare", { a: benchSel.a, b: benchSel.b }, 15000) }; }
  catch (e) { benchOut = null; toast(errText(e), true); }
  benchBusy = false; renderBench();
}
async function benchDoExport(format, ab) {
  if (benchBusy) return; benchBusy = true; renderBench();
  try { const r = await rpc("benchExport", { format, a: ab ? benchSel.a : "", b: ab ? benchSel.b : "" }, 20000); toast(T("bn.toast.exported", { name: r.name, n: r.rows })); }
  catch (e) { toast(errText(e), true); }
  benchBusy = false; renderBench();
}
function benchResultPanel(o) {
  const d = o.data, box = el("div", "bn-out");
  if (o.kind === "report") {
    box.appendChild(el("div", "bn-verdict", T("bn.overall") + " · " + T("bn.ov." + d.overall)));
    const two = el("div", "bn-runs2");
    [["bn.runA", d.a], ["bn.runB", d.b]].forEach(([k, r]) => { const c = el("div"); c.appendChild(el("b", "", T(k))); c.appendChild(document.createTextNode((r.label || r.file) + " · " + fdate(r.time) + " · " + T("bn.frames", { n: r.frames }) + " · " + T("bn.duration", { s: fnum(r.durationSec) }))); two.appendChild(c); });
    box.appendChild(two);
  } else {
    const two = el("div", "bn-runs2");
    [["bn.runA", d.labelA], ["bn.runB", d.labelB]].forEach(([k, l]) => { const c = el("div"); c.appendChild(el("b", "", T(k))); c.appendChild(document.createTextNode(l || "—")); two.appendChild(c); }); box.appendChild(two);
  }
  const hd = el("div", "bn-m head"); [T("bn.metric"), "A", "B", T("bn.delta"), ""].forEach(x => hd.appendChild(el("span", "", x))); box.appendChild(hd);
  (d.metrics || []).forEach(m => {
    const dec = m.metric === "p99FrameMs" ? 2 : 1, r = el("div", "bn-m");
    r.appendChild(el("span", "", has("bn.m." + m.metric) ? T("bn.m." + m.metric) : m.metric)); r.appendChild(el("span", "mono", fnum(m.a, dec))); r.appendChild(el("span", "mono", fnum(m.b, dec)));
    r.appendChild(el("span", "mono", (m.deltaPct > 0 ? "+" : "") + fnum(m.deltaPct, 1) + " %"));
    r.appendChild(el("span", "badge" + (m.verdict === "worse" ? " r1" : m.verdict === "better" ? " r2" : ""), (m.verdict === "better" ? "▲ " : m.verdict === "worse" ? "▼ " : "≈ ") + T("bn.v." + m.verdict))); box.appendChild(r); });
  box.appendChild(el("div", "bn-cav", T("bn.noise", { p: d.noisePct })));
  const tl = (k, arr) => { if (!arr || !arr.length) return; const p = el("div", "bn-list"); p.appendChild(el("b", "", T(k) + ": ")); p.appendChild(document.createTextNode(arr.map(tweakName).join(", "))); box.appendChild(p); };
  tl("bn.addedB", d.tweaksAddedInB); tl("bn.removedB", d.tweaksRemovedInB);
  if (!(d.tweaksAddedInB || []).length && !(d.tweaksRemovedInB || []).length) box.appendChild(el("div", "bn-list", T("bn.noTweakDiff")));
  const cav = o.kind === "report" ? (d.caveats || []) : ((d.sameConditions ? ["SAME_TWEAKS_ANY_DIFFERENCE_IS_NOISE_OR_OTHER_FACTORS"] : []).concat(["SINGLE_RUN_EACH_REPEAT_3_TIMES"]));
  if (cav.length) { box.appendChild(el("div", "tw-no", T("bn.caveats"))); cav.forEach(c => box.appendChild(el("div", "caveat", has("bn.cav." + c) ? T("bn.cav." + c) : c))); }
  return box;
}

/* ---------------- navigation ---------------- */
let currentPage = "overview";
function go(page) {
  if (page === currentPage) return; currentPage = page;
  $$(".nav-item").forEach(b => b.classList.toggle("active", b.dataset.page === page));
  $$(".page").forEach(p => p.classList.toggle("active", p.id === "page-" + page));
  $("#crumb").textContent = T("nav." + page).toUpperCase(); $("#scroll").scrollTop = 0; SFX.play("nav");
  if (page === "performance" || page === "policy" || page === "registry") loadTweaks(); if (page === "policy") loadPolicyStatus(); if (page === "backup") { loadHistory(); loadBackups(); } if (page === "gaming") loadProfiles(); if (page === "benchmark") loadBench(); if (page === "diagnostics") loadDiagnostics(); if (page === "network") { renderAdapters(); loadNetworkDiagnostics(); loadNetworkMonitor(); loadNetworkConfig(); loadFivemQos(); } if (page === "overview") drawChart();
}

/* ---------------- settings UI ---------------- */
function setSeg(id, val) { $$(`#${id} button`).forEach(b => b.classList.toggle("on", b.dataset.v === val)); }
function applySettings() {
  LANG.cur = S.lang; LANG.apply(); $("#langBtn").textContent = S.lang.toUpperCase();
  document.body.dataset.motion = S.motion; VFX.setMotion(S.motion); VFX.setQuality(S.vfx);
  SFX.setMuted(S.muted); SFX.setVolume(S.vol); $("#sndBtn").classList.toggle("muted", S.muted); $("#volRange").value = Math.round(S.vol * 100);
  setSeg("ctlLang", S.lang); setSeg("ctlMotion", S.motion); setSeg("ctlVfx", S.vfx); setSeg("ctlSound", S.muted ? "off" : "on");
  $("#crumb").textContent = T("nav." + currentPage).toUpperCase(); $("#engineSub").textContent = native ? "Native bridge" : "No engine";
  renderTweaks(); renderProfiles(); renderBackups(); renderBench(); loadHistory(); renderAdapters(); buildPingButtons(); if (currentPage === "network") { loadNetworkDiagnostics(); loadNetworkMonitor(); loadNetworkConfig(); loadFivemQos(); } if (lastTel) { renderSys(lastTel); applyAdmin(lastTel.elevated); } else applyAdmin(false); drawChart();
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
  $("#brRefresh").onclick = () => loadBackups();
  $("#bnRefresh").onclick = () => loadBench();
  $("#bnOpenCaps").onclick = async () => { try { await rpc("openCaptures"); } catch (e) { toast(errText(e), true); } };
  $("#bnOpenExp").onclick = async () => { try { await rpc("openExports"); } catch (e) { toast(errText(e), true); } };
  $("#bnCpuRun").onclick = () => runLiveBench("cpu"); $("#bnNetRun").onclick = () => runLiveBench("network");
  $("#bnCompare").onclick = () => benchCompareRun("compare"); $("#bnReport").onclick = () => benchCompareRun("report");
  $("#bnExpCsv").onclick = () => benchDoExport("csv", true); $("#bnExpJson").onclick = () => benchDoExport("json", true);
  $("#bnAllCsv").onclick = () => benchDoExport("csv", false); $("#bnAllJson").onclick = () => benchDoExport("json", false);
  $("#netRefresh").onclick = () => loadNetworkDiagnostics(); $("#netMonitorRefresh").onclick = () => loadNetworkMonitor(); $("#poRefresh").onclick = () => { loadTweaks(); loadPolicyStatus(); };
  $("#dnsBenchmarkBtn").onclick = () => runDnsBenchmark();
  $("#policyExportBtn").onclick = async () => {const st=$("#policyTransferStatus");st.textContent="Exporting policy state…";try{const r=await rpc("exportPolicyState",{},20000);$("#policyImportName").value=r.name||"";st.textContent=`Exported ${r.count} policy entries: ${r.name}`;}catch(e){st.textContent=errText(e);toast(errText(e),true);}};
  $("#policyImportBtn").onclick = async () => {const name=$("#policyImportName").value.trim();if(!name){toast("Enter a policy export filename.",true);return;}if(!window.confirm("Import this BLACK//CORE policy state? A full safety backup will be created first."))return;const st=$("#policyTransferStatus");st.textContent="Importing policy state…";try{const r=await rpc("importPolicyState",{name},30000);st.textContent=`Imported ${r.ok} entries; failed ${r.failed}. Safety backup: ${r.safetyBackup||"—"}`;await Promise.all([loadTweaks(),loadPolicyStatus()]);}catch(e){st.textContent=errText(e);toast(errText(e),true);await Promise.all([loadTweaks(),loadPolicyStatus()]);}};
  $("#netConfigRefresh").onclick = () => loadNetworkConfig();
  $("#qosRefresh").onclick = () => loadFivemQos(false); $("#qosApply").onclick = () => applyFivemQos(); $("#qosRestore").onclick = () => restoreFivemQos();
  $("#netDnsApply").onclick = () => applyNetworkConfig("dns"); $("#netMtuApply").onclick = () => applyNetworkConfig("mtu"); $("#netTcpApply").onclick = () => applyNetworkConfig("tcp");
  $("#netDnsRestore").onclick = () => restoreNetworkConfig("dns"); $("#netMtuRestore").onclick = () => restoreNetworkConfig("mtu"); $("#netTcpRestore").onclick = () => restoreNetworkConfig("tcp");
  $("#netPathMtu").onclick = () => runPathMtu();
  $("#netBeforeBtn").onclick = () => runNetworkBeforeAfter(false); $("#netAfterBtn").onclick = () => runNetworkBeforeAfter(true);
  $("#openExportsBtn").onclick = async () => { try { await rpc("openExports"); } catch (e) { toast(errText(e), true); } };
  $("#exportBtn").onclick = async () => { try { const r = await rpc("exportBackup", {}, 20000); toast(T("toast.exported", { n: r.count })); loadBackups(); } catch (e) { toast(errText(e), true); } };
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
async function loadAppVersion() {
  if (!native) return;
  try { const v = await rpc("getAppInfo", {}, 5000); const el = $("#appVersion"); if (el) el.textContent = "v" + v.version; const top = $("#appVersionTop"); if (top) top.textContent = "v" + v.version; } catch (_) {}
}
function init() {
  if (!native) $("#previewTag").hidden = false;
  bind(); VFX.init(); applySettings(); VFX.boot(() => { poll(); });
  // GPU temperature / throttle (NVIDIA only)
  const gpuLive = async () => {
    if (!native || document.hidden) return;
    try {
      const d = await rpc("getGpuLive", {}, 5000), th = LANG.cur === "th", box = $("#gpuLive");
      const hot = ["hw_slowdown", "sw_thermal", "hw_thermal", "hw_power_brake"];
      box.textContent = (d.devices || []).map(g => {
        const bad = (g.throttleReasons || []).filter(r => hot.includes(r));
        return `${g.name || "GPU"} · ${g.tempC ?? "—"} °C` + (bad.length ? (th ? " · ⚠ กำลังลดคล็อก: " : " · ⚠ THROTTLING: ") + bad.join(", ") : "");
      }).join(" | ");
    } catch (_) { /* busy: keep the last reading */ }
  };
  setInterval(gpuLive, 3000); gpuLive();
  $("#bnRecord").onclick = async () => {
    const th = LANG.cur === "th", b = $("#bnRecord"); b.disabled = true;
    toast(th ? "สลับไปที่เกม: เริ่มอัดใน 10 วินาที นาน 60 วินาที" : "Switch to the game: recording starts in 10 s and lasts 60 s");
    try { const r = await rpc("benchRecord", {}, 100000); toast((th ? "บันทึกแล้ว: " : "Saved: ") + r.file); loadBench(); }
    catch (e) {
      const m = { PRESENTMON_MISSING: th ? "ไม่พบ tools\\PresentMon.exe ข้างโปรแกรม" : "tools\\PresentMon.exe not found next to the app",
        GAME_NOT_RUNNING: th ? "ยังไม่ได้เปิดเกม" : "Game is not running",
        CAPTURE_FAILED: th ? "อัดไม่สำเร็จ ลองเปิดแบบ Administrator" : "Capture failed; try running as administrator" };
      toast(m[e.code] || errText(e), true);
    }
    b.disabled = false;
  };
  // Ping history (sampled natively while a game runs)
  const pingHist = async () => {
    if (!native || document.hidden || currentPage !== "network") return;
    try {
      const s = (await rpc("getPingHistory", {}, 5000)).samples, th = LANG.cur === "th", box = $("#pingHist");
      if (!s.length) { box.textContent = th ? "ยังไม่มีข้อมูล จะเริ่มเก็บเมื่อเปิดเกม" : "No data yet; sampling starts when a game is running"; return; }
      const top = Math.max(50, ...s.map(x => Math.max(x.gw, x.net)));
      const NS = "http://www.w3.org/2000/svg", svg = document.createElementNS(NS, "svg");
      svg.setAttribute("viewBox", "0 0 720 120"); svg.setAttribute("preserveAspectRatio", "none"); svg.style.cssText = "width:100%;height:140px";
      const stats = (key, label, dash) => {
        let d = "", pen = false, prev = null, sum = 0, n = 0, jit = 0, pairs = 0;
        s.forEach((x, i) => {
          const v = x[key];
          if (v < 0) { pen = false; prev = null; return; }
          d += `${pen ? "L" : "M"}${i * 720 / Math.max(1, s.length - 1)} ${118 - v / top * 114} `; pen = true; sum += v; n++;
          if (prev !== null) { jit += Math.abs(v - prev); pairs++; }
          prev = v;
        });
        const p = document.createElementNS(NS, "path");
        p.setAttribute("d", d); p.setAttribute("fill", "none"); p.setAttribute("stroke", "currentColor"); p.setAttribute("stroke-dasharray", dash); svg.appendChild(p);
        return `${label}: ping ${n ? (sum / n).toFixed(0) : "—"} ms · jitter ${pairs ? (jit / pairs).toFixed(1) : "—"} ms · loss ${((s.length - n) * 100 / s.length).toFixed(1)}%`;
      };
      const lines = [stats("net", th ? "อินเทอร์เน็ต (เส้นทึบ)" : "Internet (solid)", ""), stats("gw", th ? "เราเตอร์ (เส้นประ)" : "Router (dashed)", "4 4")];
      box.replaceChildren(svg, ...lines.map(t => el("p", "muted small", t)), el("p", "muted small", `0–${top} ms`));
    } catch (_) { /* busy: keep the last chart */ }
  };
  setInterval(pingHist, 5000);
  $('[data-page="network"]').addEventListener("click", () => setTimeout(pingHist, 0));
  // Registry database + pending recovery (read-only)
  const regDb = async () => {
    if (!native) return;
    const th = LANG.cur === "th";
    try {
      const [c, r] = await Promise.all([rpc("getCatalog"), rpc("getRecovery")]);
      const table = el("table", "small"); table.style.width = "100%"; table.style.textAlign = "left";
      const row = (cells, tag) => { const tr = el("tr"); cells.forEach(v => { const td = el(tag || "td", "", String(v)); td.style.padding = "4px 8px"; td.style.wordBreak = "break-word"; tr.appendChild(td); }); table.appendChild(tr); };
      row(th ? ["รายการ", "ตำแหน่ง", "ค่าปัจจุบัน", "ค่าที่จะตั้ง", "ค่าเริ่มต้น Windows"] : ["Item", "Path", "Current", "Target", "Windows default"], "th");
      c.entries.forEach(e => (e.registry || []).forEach(o => row([e.id, o.path, o.current, o.target, e.windowsDefault || "—"])));
      $("#regDb").replaceChildren(table);
      const list = r.pending.map(p => el("p", "", `${p.tweak} · ${p.error || "—"} · ${th ? "ลองแล้ว" : "attempts"} ${p.attempts}`));
      $("#regRecovery").replaceChildren(...(list.length ? list : [el("p", "muted", th ? "ไม่มีรายการค้าง" : "Nothing pending")]));
    } catch (e) { toast(errText(e), true); }
  };
  $('[data-page="registry"]').addEventListener("click", regDb);
  // Junk cleaner: scan first, delete only after confirmation
  (() => {
    const L = () => LANG.cur === "th";
    const cats = [["user_temp", "ไฟล์ชั่วคราวของผู้ใช้", "User temp files", true], ["windows_temp", "ไฟล์ชั่วคราวของ Windows (ต้องเป็น Admin)", "Windows temp (admin)", true],
      ["crash_dumps", "ไฟล์ Crash dump", "Crash dumps", true], ["error_reports", "รายงานข้อผิดพลาดเก่า", "Old error reports", true],
      ["thumbnails", "แคชรูปตัวอย่าง", "Thumbnail cache", false], ["shader_cache", "แคช Shader (เกมอาจกระตุกช่วงแรก)", "Shader cache (games may stutter at first)", false]];
    const picked = new Set(cats.filter(c => c[3]).map(c => c[0]));
    let found = null, busy = false;
    const mb = n => (n / 1048576).toFixed(1) + " MB";
    const run = async cmd => {
      if (busy || !native) return;
      const ids = [...picked].join(",");
      if (!ids) return;
      if (cmd === "cleanRun" && !window.confirm(L() ? "ลบถาวร กู้คืนไม่ได้ ดำเนินการต่อ?" : "Permanent delete, cannot be undone. Continue?")) return;
      busy = true; draw();
      try {
        const res = (await rpc(cmd, { ids }, 600000)).results, sum = {};
        res.forEach(r => { const s = sum[r.id] || (sum[r.id] = { bytes: 0, files: 0, skipped: 0 }); s.bytes += r.bytes; s.files += r.files; s.skipped += r.skipped; s.denied = s.denied || r.denied; });
        found = { sum, cleaned: cmd === "cleanRun" };
      } catch (e) { toast(errText(e), true); }
      busy = false; draw();
    };
    const draw = () => {
      const box = $("#cleanBox");
      box.replaceChildren(el("p", "muted small", L() ? "ไม่แตะ Downloads, Documents, Desktop หรือถังขยะ · ข้ามไฟล์ที่ใหม่กว่า 24 ชม. (ยกเว้นแคชรูปตัวอย่าง)" : "Never touches Downloads, Documents, Desktop or Recycle Bin · skips files newer than 24 h (except thumbnails)"));
      let total = 0;
      cats.forEach(([id, th, en]) => {
        const label = el("label"), cb = el("input"); label.style.display = "block";
        cb.type = "checkbox"; cb.checked = picked.has(id); cb.disabled = busy;
        cb.onchange = () => { cb.checked ? picked.add(id) : picked.delete(id); found = null; draw(); };
        const s = found && found.sum[id]; if (s) total += s.bytes;
        label.append(cb, " " + (L() ? th : en) + (s ? ` · ${mb(s.bytes)} (${s.files})` + (s.skipped ? (L() ? ` · ข้าม ${s.skipped}` : ` · skipped ${s.skipped}`) : "") + (s.denied ? (L() ? " · ไม่มีสิทธิ์" : " · no access") : "") : ""));
        box.appendChild(label);
      });
      if (found) box.appendChild(el("p", "", (found.cleaned ? (L() ? "ลบแล้ว " : "Removed ") : (L() ? "ลบได้ประมาณ " : "Can remove about ")) + mb(total)));
      const scan = el("button", "btn ghost", busy ? "…" : (L() ? "สแกน" : "SCAN")), clean = el("button", "btn", L() ? "ลบที่เลือก" : "CLEAN SELECTED");
      scan.disabled = busy; clean.disabled = busy || !found || found.cleaned;
      scan.onclick = () => run("cleanScan"); clean.onclick = () => run("cleanRun");
      box.append(scan, clean);
    };
    draw();
    $('[data-page="performance"]').addEventListener("click", draw);
  })();
  window.bc = { rpc, el, $, toast, lang: () => LANG.cur };
  setInterval(poll, 1000); poll(); loadTweaks(); loadAppVersion();
}
init();
})();
