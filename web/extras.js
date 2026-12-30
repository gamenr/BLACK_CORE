"use strict";
(() => {
  const B = window.bc; if (!B) return;
  const { rpc, el, $, toast, lang } = B;
  const L = (th, en) => lang() === "th" ? th : en;
  const host = $("#extrasBox");
  const gb = n => (n / 1073741824).toFixed(1) + " GB";
  const fail = e => toast(e.code === "NEEDS_ADMIN" ? L("ต้องเปิดแบบ Administrator", "Run as administrator") : L("ไม่สำเร็จ: ", "Failed: ") + e.code, true);
  const button = (text, fn) => { const b = el("button", "btn ghost", text); b.onclick = async () => { b.disabled = true; try { await fn(b); } catch (e) { fail(e); } b.disabled = false; }; return b; };
  const card = (title, ...kids) => { const a = el("article", "card wide"); a.append(el("h3", "", title), ...kids); return a; };

  function draw() {
    const ready = el("div"), start = el("div"), disk = el("div"), canvas = el("canvas");
    canvas.width = 900; canvas.height = 500; canvas.style.maxWidth = "100%"; canvas.hidden = true;

    const check = async () => {
      const h = await rpc("xHealth");
      const [g, p] = await Promise.allSettled([rpc("getGpuLive"), rpc("getPingHistory")]);
      const line = (ok, text) => el("p", "", (ok ? "✓ " : "⚠ ") + text);
      const rows = h.displays.map(d => {
        const row = line(d.hz >= d.maxHz, `${d.width}×${d.height} · ${d.hz} Hz (${L("สูงสุด", "max")} ${d.maxHz})`);
        if (d.hz < d.maxHz) row.appendChild(button(L(`เปลี่ยนเป็น ${d.maxHz} Hz`, `Use ${d.maxHz} Hz`), async () => {
          await rpc("xSetRefresh", { device: d.device, hz: d.maxHz });
          const keep = button(L("เก็บค่านี้ (ภายใน 15 วินาที)", "Keep (within 15 s)"), async () => { await rpc("xKeepRefresh"); await check(); });
          ready.prepend(keep); setTimeout(() => { if (keep.isConnected) check().catch(fail); }, 16000);
        }));
        return row;
      });
      rows.push(line(h.freeGb > 20, L("พื้นที่ว่างไดรฟ์ระบบ ", "System drive free ") + (h.freeGb || 0).toFixed(0) + " GB"));
      rows.push(line(!h.rebootPending, h.rebootPending ? L("Windows รอรีบูต", "Windows restart pending") : L("ไม่มีการรอรีบูต", "No restart pending")));
      (g.value?.devices || []).forEach(x => rows.push(line(x.tempC < 80, `${x.name} · ${x.tempC ?? "—"} °C`)));
      const last = p.value?.samples?.at(-1);
      if (last) rows.push(line(last.gw >= 0 && last.gw < 20, `${L("Ping เราเตอร์ล่าสุดตอนเล่น", "Last in-game router ping")} ${last.gw < 0 ? "—" : last.gw + " ms"}`));
      ready.replaceChildren(...rows);
    };

    const startup = async () => {
      const items = (await rpc("xStartup")).items;
      start.replaceChildren(...items.map(i => {
        const lab = el("label"), cb = el("input"); lab.style.display = "block"; cb.type = "checkbox"; cb.checked = i.enabled;
        cb.onchange = async () => { try { await rpc("xSetStartup", { name: i.name, machine: i.machine, enabled: cb.checked }); } catch (e) { fail(e); cb.checked = !cb.checked; } };
        lab.append(cb, " " + i.name + (i.machine ? L(" (ทุกผู้ใช้)", " (all users)") : ""));
        return lab;
      }));
    };

    const usage = async () => {
      disk.textContent = L("กำลังคำนวณ…", "Measuring…");
      try {
        const f = (await rpc("xDiskUsage", {}, 600000)).folders.sort((a, b) => b.bytes - a.bytes).slice(0, 10);
        disk.replaceChildren(...f.map(x => el("p", "", `${gb(x.bytes)} · ${x.name}`)));
      } catch (e) { disk.textContent = ""; throw e; }
    };

    const report = async () => {
      const runs = (await rpc("benchRuns")).runs.slice(0, 2).reverse();
      if (runs.length < 2) return toast(L("ต้องมีผล Benchmark อย่างน้อย 2 ครั้ง", "Need at least 2 benchmark runs"), true);
      const c = canvas.getContext("2d"), top = Math.max(...runs.map(r => r.stats.avgFps)) || 1;
      c.fillStyle = "#0a0a0a"; c.fillRect(0, 0, 900, 500); c.fillStyle = "#fff"; c.font = "bold 34px sans-serif"; c.fillText("BLACK//CORE · FPS", 40, 60);
      runs.forEach((r, i) => {
        const y = 110 + i * 180;
        c.font = "24px sans-serif"; c.fillStyle = "#fff"; c.fillText(`${i ? L("หลัง", "After") : L("ก่อน", "Before")} · ${r.label || r.file}`, 40, y);
        [["AVG", r.stats.avgFps, "#fff"], ["1% LOW", r.stats.low1Fps, "#888"]].forEach(([n, v, col], k) => {
          c.fillStyle = col; c.fillRect(40, y + 20 + k * 55, 620 * v / top, 36); c.fillText(`${n} ${v.toFixed(0)}`, 680, y + 47 + k * 55);
        });
      });
      canvas.hidden = false;
      const a = el("a", "btn", L("บันทึกรูป", "Save image")); a.download = "blackcore-fps.png"; a.href = canvas.toDataURL("image/png");
      canvas.nextElementSibling?.remove(); canvas.after(a);
    };

    host.replaceChildren(
      card(L("พร้อมเข้าเกมไหม", "Game readiness"), button(L("ตรวจ", "CHECK"), check), ready),
      card(L("โปรแกรมเปิดพร้อมเครื่อง", "Startup apps"), button(L("โหลดรายการ", "LOAD"), startup), start),
      card(L("จุดคืนค่าระบบ", "System Restore point"), button(L("สร้างตอนนี้", "CREATE NOW"), async () => { await rpc("xRestorePoint", {}, 300000); toast(L("ส่งคำสั่งสร้างแล้ว (Windows อาจข้ามถ้าเพิ่งสร้างใน 24 ชม.)", "Requested (Windows may skip if one was made in the last 24 h)")); })),
      card(L("พื้นที่ดิสก์ในโฟลเดอร์ผู้ใช้ (ดูอย่างเดียว)", "User folder disk usage (read-only)"), button(L("วิเคราะห์", "ANALYZE"), usage), disk),
      card(L("การ์ดผล Before / After (สองครั้งล่าสุด)", "Before / After card (last two runs)"), button(L("สร้างรูป", "CREATE"), report), canvas));
  }
  $('[data-page="diagnostics"]').addEventListener("click", draw);
})();
