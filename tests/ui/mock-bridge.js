// TEST-ONLY: pretends to be the native WebView2 bridge so the UI can be exercised in a plain browser.
// Never shipped: lives under tests/, not web/. Responses are canned and say so; they prove UI wiring only, not Windows behaviour.
(() => {
  const listeners = [];
  window.chrome = window.chrome || {};
  window.chrome.webview = {
    addEventListener: (t, f) => { if (t === "message") listeners.push(f); },
    postMessage: s => { Mock.handle(JSON.parse(s)); },
  };
  const onMessage = m => listeners.forEach(f => f({ data: m }));

const Mock = (() => {
  const defs = [
    ["game_mode","performance","setting",0,false,false],["power_high","performance","setting",1,false,false],["hags","graphics","setting",1,true,true],
    ["windowed_opt","graphics","setting",0,false,false],["gamedvr_user","graphics","setting",0,false,false],["gamedvr_policy","policy","policy",0,false,true],
    ["bg_apps_policy","policy","policy",1,false,true],["do_http_only","policy","policy",0,false,true],["widgets_off","policy","policy",0,false,true],["telemetry_required","policy","policy",0,false,true],["onedrive_off","policy","policy",1,false,true],["do_bg_limit","policy","policy",1,false,true],["adid_off","privacy","setting",0,false,false]];
  const targets = { game_mode:["HKCU\\Software\\Microsoft\\GameBar\\AutoGameModeEnabled","HKCU\\Software\\Microsoft\\GameBar\\AllowAutoGameMode"], power_high:["Active power plan"], hags:["HKLM\\SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\HwSchMode"],
    windowed_opt:["HKCU\\Software\\Microsoft\\DirectX\\UserGpuPreferences\\DirectXUserGlobalSettings"], gamedvr_user:["HKCU\\System\\GameConfigStore\\GameDVR_Enabled","HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR\\AppCaptureEnabled"],
    gamedvr_policy:["HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\GameDVR\\AllowGameDVR"], bg_apps_policy:["HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\AppPrivacy\\LetAppsRunInBackground"],
    do_http_only:["HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\DeliveryOptimization\\DODownloadMode"], widgets_off:["HKLM\\SOFTWARE\\Policies\\Microsoft\\Dsh\\AllowNewsAndInterests"], telemetry_required:["HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection\\AllowTelemetry"], onedrive_off:["HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\OneDrive\\DisableFileSyncNGSC"], do_bg_limit:["HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\DeliveryOptimization\\DOPercentageMaxBackgroundBandwidth"], adid_off:["HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo\\Enabled"] };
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
    case "getPolicyCatalog": return reply(true, { gpedit: true, edition: "Professional", policies: [
      { id: "gamedvr_policy", state: "not_configured", windowsDefault: "Not configured (allowed)", recommended: { state: "default" }, admxFile: "GameDVR.admx", admxPolicy: "AllowGameDVR", admx: { parsed: true, displayName: "Allow game recording", registryKey: "Software\\Policies\\Microsoft\\Windows\\GameDVR", valueName: "AllowGameDVR" }, observedSources: [], precedenceNote: "Preview only" },
      { id: "bg_apps_policy", state: "not_configured", windowsDefault: "Not configured (user choice)", recommended: { state: "default" }, admxFile: "AppPrivacy.admx", admxPolicy: "LetAppsRunInBackground", admx: { parsed: true }, observedSources: [], precedenceNote: "Preview only" },
      { id: "do_http_only", state: "not_configured", windowsDefault: "Not configured (peering on LAN)", recommended: { state: "default" }, admxFile: "DeliveryOptimization.admx", admxPolicy: "DownloadMode", admx: { parsed: true }, observedSources: [], precedenceNote: "Preview only" }] });
    case "exportPolicyState": return reply(true, { name: "policy-export-preview-1234567890.json", count: 3 });
    case "importPolicyState": return reply(true, { ok: 3, failed: 0, safetyBackup: "history-export-preview.json" });
    case "getNetworkConfig": return reply(true, { elevated, tcpReadable: true, tcpAutoTuning: "normal", dnsScope: "IPv4 only", mtuScope: "IPv4 only", adapters: [{ name: "Ethernet", guid: "{00000000-0000-0000-0000-000000000001}", ifIndex: 12, up: true, mtu: 1500, dns: ["1.1.1.1"] }] });
    case "networkMonitor": return reply(true, { rateReady: true, downloadMbps: 1.2, uploadMbps: 0.4, gateways: [{ state: "ok", avgMs: 1, lossPercent: 0 }] });
    case "dnsBenchmark": return reply(true, { servers: [{ system: true, ok: 4, medianMs: 8.2 }] });
    case "applyNetworkConfig": return reply(true, { restorePoint: "network-restore.json" });
    case "restoreNetworkConfig": return reply(true, { restored: true });
    case "getFivemQos": return reply(true, { elevated, hasRestorePoint: false, dscp: 46, throttleMbps: 0, allowedDscp: [46, 34], stale: [], discovered: [
      { exe: "FiveM.exe", folder: "C:\\Users\\you\\AppData\\Local\\FiveM", running: false, policy: "BLACKCORE_FiveM_FiveM", state: "not_applied" },
      { exe: "FiveM_b2802_GTAProcess.exe", folder: "C:\\Users\\you\\AppData\\Local\\FiveM\\FiveM.app", running: true, policy: "BLACKCORE_FiveM_FiveM_b2802_GTAProcess", state: "not_applied" },
      { exe: "FiveM_b3258_GTAProcess.exe", folder: "C:\\Users\\you\\AppData\\Local\\FiveM\\FiveM.app", running: false, policy: "BLACKCORE_FiveM_FiveM_b3258_GTAProcess", state: "not_applied" } ] });
    case "applyFivemQos": return reply(true, { applied: ["FiveM.exe", "FiveM_b2802_GTAProcess.exe", "FiveM_b3258_GTAProcess.exe"], skipped: [], dscp: a.dscp, verified: true });
    case "restoreFivemQos": return reply(true, { removed: 3, keptNotOurs: 0, restored: true });
    case "networkPathMtu": return reply(true, { conclusive: true, estimatedIpv4Mtu: 1500, maxPayloadBytes: 1472 });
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
})();
