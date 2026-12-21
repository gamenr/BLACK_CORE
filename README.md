<!-- BLACK//CORE README: Thai + English -->
<p align="center">
  <a href="#ภาษาไทย">ภาษาไทย</a> · <a href="#english">English</a>
</p>

# ภาษาไทย

# BLACK//CORE (version is defined in VERSION)

ชุดเครื่องมือเพิ่มประสิทธิภาพ Windows 10/11 x64 พัฒนาด้วย C++20 และ WebView2 มาพร้อมส่วนติดต่อผู้ใช้โทนขาวดำอย่างเคร่งครัด พร้อมเอฟเฟกต์การเคลื่อนไหว (Motion), เอฟเฟกต์ภาพ (VFX) และเอฟเฟกต์เสียง (SFX)

## สิ่งที่มีในรุ่นนี้ (และสิ่งที่ยังไม่มี)

| โมดูล | สถานะ |
|---|---|
| การตรวจวัดสถานะแบบเรียลไทม์: CPU, GPU Engine Load (PDH), VRAM (DXGI), RAM, อะแดปเตอร์, OS/Edition, HAGS และ Power Plan | รวมแล้ว |
| ระบบปรับแต่งแบบ Transactional: แสดงตัวอย่าง → บันทึก Snapshot ล่วงหน้าก่อนเขียน → Apply → อ่านค่ากลับเพื่อตรวจสอบ → Revert; กู้คืนเมื่อโปรแกรมแครชในการเปิดครั้งถัดไป | รวมแล้ว |
| การปรับแต่งที่คัดสรรแล้ว 9 รายการ (Game Mode, High Performance Plan, HAGS, Windowed-game Optimisations, Game DVR ระดับผู้ใช้และ Policy, Background Apps Policy, Delivery Optimization แบบ HTTP-only และ Advertising ID) | รวมแล้ว |
| Policy Center (นโยบายที่คัดสรรพร้อมเส้นทางใน gpedit) | รวมแล้ว — **ไม่ใช่เบราว์เซอร์แค็ตตาล็อก ADMX ทั้งหมด** |
| เครือข่าย: อะแดปเตอร์ + เครื่องมือตรวจสอบ ICMP Latency/Jitter/Packet Loss + ตั้งค่า DNS/MTU/TCP Auto-Tuning แบบมีจุดคืนค่า + **FiveM QoS (DSCP)**: สแกนหา FiveM.exe และ FiveM_bNNNN_GTAProcess.exe จากไฟล์/โปรเซสแล้วสร้าง Policy ต่อไฟล์ รองรับทุกบิลด์เกม ไม่จำกัดแบนด์วิดท์ | รวมแล้ว — ผลลัพธ์ขึ้นกับเราเตอร์/ISP ต้องวัดผลเอง |
| ประวัติ Backup & Restore, Revert All และโฟลเดอร์ Log | รวมแล้ว |
| UI: ภาษาไทย/อังกฤษ, Motion แบบ Full/Reduced/Off, เอฟเฟกต์ WebGL2 Ambient Field พร้อมระบบควบคุมคุณภาพอัตโนมัติ, Procedural SFX และ Boot Sequence | รวมแล้ว |
| Launcher Phase 2: ติดตั้งในคลิกเดียว, สำรองข้อมูล, ทดสอบเปิดโปรแกรม, Rollback อัตโนมัติ, Update History และ Skip Version | รวมแล้ว (0.5.0) |
| Gaming Profiles, Benchmark Lab, แค็ตตาล็อก ADMX ทั้งหมด และการตรวจสอบลายเซ็นดิจิทัล / Code Signing | วางแผนไว้ (ดู Prompt Pack P4, P6, P10, P11) |

ไม่มีส่วนใดในโปรแกรมนี้เปลี่ยนแปลง Defender, Windows Update, UAC, Firewall หรือสถานะ Kernel/Driver และไม่มีการ Overclock

## การ Build ไฟล์ .exe (Windows)

**สิ่งที่ต้องมี:** Visual Studio 2022 (ติดตั้ง Workload: Desktop development with C++), CMake 3.24 ขึ้นไป และอินเทอร์เน็ตสำหรับดาวน์โหลด NuGet WebView2 SDK

```powershell
.\build.ps1          # -> build\Release\BLACK_CORE.exe  (+ build\Release\web\)
```

เก็บโฟลเดอร์ `web\` ไว้ข้างไฟล์ exe หากต้องการใช้ Visual Studio ให้รัน `build.ps1` หนึ่งครั้งก่อน (สคริปต์จะดาวน์โหลด SDK ไปไว้ที่ `packages\Microsoft.Web.WebView2`) จากนั้นเปิด `BLACK_CORE.sln` แล้ว Build ด้วย `Release|x64`

หากไม่มี Visual Studio สามารถ Push โฟลเดอร์นี้ขึ้น GitHub ได้ โดย Workflow ที่มีให้จะ Build และอัปโหลด `BLACK_CORE_portable_win-x64.zip` เป็น Artifact

**ข้อกำหนดขณะใช้งาน:** ต้องมี Microsoft Edge WebView2 Runtime (ติดตั้งมาพร้อม Windows 11 รุ่นปัจจุบันและ Windows 10 ส่วนใหญ่)

## ประวัติการเปลี่ยนแปลง (Changelog)

* **0.5.0** — Launcher Phase 2: เพิ่มปุ่ม **INSTALL UPDATE** ขั้นตอนการทำงาน: คำนวณ Hash ของ ZIP ที่ตรวจสอบแล้วอีกครั้ง → ปิด BLACK_CORE.exe อย่างเรียบร้อย (ไม่บังคับ Kill Process) → แตกไฟล์ด้วย `tar.exe` ของ Windows ลงในโฟลเดอร์ Staging → ตรวจสอบโครงสร้างไฟล์ที่แตกออกมาเทียบกับ Allowlist (อนุญาตเฉพาะ `BLACK_CORE.exe`, `BLACK_CORE_Launcher.exe`, `web/**`; ปฏิเสธ Reparse Points, ADS, ชื่อที่สงวนไว้ และไฟล์ส่วนเกิน) → สำรองไฟล์ปัจจุบันไว้ที่ `%LOCALAPPDATA%\BLACK_CORE\backups\` (เก็บ 3 ชุดล่าสุด) → เขียน Install Journal → สลับไฟล์ (เปลี่ยนชื่อไฟล์เก่าเป็น `.bcold` โดยไม่เขียนทับ) → ทดสอบเปิดโปรแกรม (แอปใหม่ต้องทำงานต่อเนื่อง 6 วินาที) → หากขั้นตอนใดล้มเหลวจะทำ **Automatic Rollback** หากการติดตั้งถูกขัดจังหวะจากโปรแกรมแครชหรือไฟดับ ระบบจะ Rollback เมื่อเปิด Launcher ครั้งถัดไป นอกจากนี้ยังมี **Update History** (`update_history.json`, เก็บ 50 รายการล่าสุด) และ **Skip Version** (`skipped.json`), `release.yml` (Tag `vX.Y.Z` → Build, ตรวจสอบ Checksum และเผยแพร่ GitHub Release) สิ่งที่ยังไม่มี: การตรวจสอบ Digital Signature (ต้องใช้ Code-signing Certificate) และการแจ้งเตือน System Toast
* **0.4.0** — Launcher (Phase 1): `BLACK_CORE_Launcher.exe` ตรวจสอบ GitHub Releases อัตโนมัติเมื่อเปิดโปรแกรม แสดง Release Notes ดาวน์โหลดพร้อมแสดงความคืบหน้า/ความเร็ว ตรวจสอบ **SHA-256** (Windows CNG) ก่อนยอมรับไฟล์ รองรับการยกเลิกและการดาวน์โหลดอัตโนมัติแบบเลือกเปิดใช้ ไฟล์ที่ไม่มี Checksum จะถูกปฏิเสธ ส่วนการติดตั้ง/Rollback/Signed Manifest วางแผนไว้ใน Phase 2–3
* **0.3.0** — เสริมความแข็งแกร่งของ Rollback: หาก Apply ล้มเหลวและ Automatic Rollback ก็ทำงานไม่สมบูรณ์ Transaction จะคงสถานะ `pending` พร้อม Snapshot (จะไม่เปลี่ยนเป็น `failed`) และบล็อกการ Apply Tweak รายการเดิมซ้ำ เพิ่มแถบ RETRY ROLLBACK/คำสั่ง `recover` เพื่อเรียกการกู้คืนอีกครั้ง อ่านค่า Dedicated VRAM จากระดับระบบผ่าน PDH และปรับ UI เป็น Soft Glass Cards พร้อม Ring/Arc Gauges และกราฟแบบ Smooth ที่มี Reading Marker

## Launcher และการอัปเดต (Phase 1)

`BLACK_CORE_Launcher.exe` อยู่ในโฟลเดอร์เดียวกับ `BLACK_CORE.exe` ทำหน้าที่ตรวจสอบอัปเดตและเปิดโปรแกรม

**การตั้งค่าครั้งแรก**

1. สร้าง GitHub Repository แบบ **Public** สำหรับเผยแพร่ Release (Source Code สามารถเก็บไว้ในที่อื่นแบบ Private ได้) ห้ามใส่ GitHub Token ไว้ในตัวโปรแกรมเด็ดขาด
2. แก้ไข `src/config.hpp`: กำหนด `BC_UPDATE_REPO "yourname/yourrepo"` ส่วนเวอร์ชันให้แก้ไฟล์ `VERSION` เพียงจุดเดียว จากนั้น Build ใหม่
3. เผยแพร่ Release: รัน `.\tools\make-release.ps1` เพื่อสร้าง `release\BLACK_CORE_portable_win-x64.zip` และ `release\SHA256SUMS.txt` สร้าง GitHub Release โดยใช้ Tag ที่ **สูงกว่า** เวอร์ชันที่ติดตั้งอยู่ (เช่น `v0.4.1`) แล้วอัปโหลดไฟล์ **ทั้งสองไฟล์**
4. เปิด Launcher → โปรแกรมควรแสดงอัปเดต ดาวน์โหลด และแสดง SHA-256 ที่ตรวจสอบแล้ว

**กฎความปลอดภัยที่มีอยู่ในโปรแกรม:** ใช้ HTTPS เท่านั้น (TLS 1.2/1.3); URL ดาวน์โหลดต้องอยู่ภายใน `/releases/download/` ของ Repository ของคุณ; ดาวน์โหลดลงไฟล์ `.part` และเก็บไฟล์ไว้ต่อเมื่อขนาดและ SHA-256 ตรงกันเท่านั้น; หากไม่มี Checksum จะปฏิเสธไฟล์; หากค่าใน `SHA256SUMS.txt` ไม่ตรงกับ Asset Digest ของ GitHub จะปฏิเสธไฟล์

ข้อจำกัด: ข้อมูลทั้งสองมาจาก Release เดียวกัน จึงช่วยป้องกันไฟล์เสียหาย/การแก้ไขระหว่างส่งผ่าน CDN ได้ แต่ไม่สามารถป้องกันกรณีบัญชี GitHub ถูกเจาะได้ — มีแผนเพิ่ม Signed Manifest (Ed25519) ใน Phase 3

**Self-test:** `BLACK_CORE_Launcher.exe --selftest` ใช้ตรวจสอบการทำงานของ SHA-256 กับ Known Vectors และแสดงผล PASS/FAIL

ตัวอย่างหน้าตา Launcher ในเบราว์เซอร์: `web/launcher.html?mock=available` (รองรับ `uptodate`, `error`, `unconfigured`, `mismatch` ด้วย)

## สิทธิ์ผู้ดูแลระบบ (Admin Rights)

ไฟล์ exe ทำงานด้วยสิทธิ์ผู้ใช้ทั่วไป การปรับแต่ง HKCU ใช้งานได้ทันที ส่วนการปรับแต่ง HKLM (HAGS, Policies) ต้องใช้สิทธิ์ **Run as administrator** (ปุ่มบนแถบด้านบนจะเปิดโปรแกรมใหม่ด้วยสิทธิ์ระดับสูงผ่าน UAC)

## รูปแบบความปลอดภัย (Safety Model)

* หน้าเว็บโหลดจาก Virtual Origin `https://app.blackcore.local/`; การนำทางหรือข้อความจาก Origin อื่นจะถูกบล็อก
* JavaScript ส่งข้อมูลได้เฉพาะ `{id, cmd, args}` โดย `cmd` ต้องอยู่ใน Allowlist ที่กำหนดตายตัว; Tweak ID จะอ้างอิงกับ Catalog ที่ Compile ไว้ในโปรแกรม ไม่มี JavaScript String ใดถูกนำไปใช้เป็น Registry Path, Value Name หรือ Command Line
* ทุกครั้งที่ Apply ระบบจะเขียน Snapshot ลง `%LOCALAPPDATA%\BLACK_CORE\history.json` **ก่อน** เปลี่ยนแปลงสิ่งใด หากตรวจสอบค่าไม่ผ่านจะ Rollback อัตโนมัติ และหาก Apply ถูกขัดจังหวะจะ Rollback เมื่อเปิดโปรแกรมครั้งถัดไป
* Log อยู่ที่ `%LOCALAPPDATA%\BLACK_CORE\logs\app.log` ไม่มีการส่ง Telemetry ออกจากเครื่อง

## ทดลองดู UI ในเบราว์เซอร์ (ข้อมูลจำลอง)

รันคำสั่ง `cd web && python -m http.server 8765` แล้วเปิด `http://localhost:8765/index.html` (เพิ่ม `?admin=1` เพื่อจำลองการยกระดับสิทธิ์) ตัวโปรแกรมจริงจะไม่ใช้ Simulator

## การทดสอบ (Tests)

`g++ -std=c++20 tests/json_test.cpp -o json_test && ./json_test` (JSON Layer) และ `g++ -std=c++20 tests/updatelogic_test.cpp -o ult && ./ult` (การเปรียบเทียบเวอร์ชัน, การแยกวิเคราะห์ Checksum และ URL Allowlist)

## สถานะการตรวจสอบ — โปรดอ่าน

สิ่งที่ตรวจสอบแล้วในสภาพแวดล้อมที่ใช้พัฒนา: รัน JSON Unit Tests แล้ว; C++ Translation Units ทั้งหมดผ่าน Type-check โดยใช้ Windows Headers (MinGW) — ส่วน `main.cpp` ตรวจสอบกับ Declaration Stub ของ WebView2 API เท่านั้น; ทดสอบ UI แบบ End-to-End ใน Chromium ด้วย Simulator Mode แล้ว (ขั้นตอน Apply/Revert, Modals, ภาษาไทย/อังกฤษ, ปิด Motion และ Layout ขนาด 1024×640)

**ยังไม่ได้ตรวจสอบ:** Installer รุ่น 0.5.0 (`launcher/installer.cpp`) ซึ่งเป็นส่วนใหม่ใน 0.4.0 ผ่านเพียง Type-check ด้วย MinGW แต่ **ยังไม่ได้ทดลองรันจริง** — ให้ใช้ Phase 2 Checklist ด้านล่าง (ใช้ `--selftest` และ Test Release จริง) นอกจากนี้ยังไม่ได้ตรวจสอบการ Build ด้วย MSVC จริง, การทำงานบน Windows จริง, การเขียน Registry/Power Plan จริง, GPU Counters บนฮาร์ดแวร์จริง และ WebView2 Integration โปรดทำ Checklist ด้านล่างบน Test PC หรือ VM ก่อนนำไปใช้งานจริง

### รายการทดสอบ Phase 2 (VM หรือ Test PC — ทำตามลำดับนี้)

1. ติดตั้ง 0.5.0 ใน **โฟลเดอร์ทั่วไปที่เขียนไฟล์ได้** (ไม่ใช่ Program Files) เผยแพร่ Release `v0.5.1` (Tag ต้องตรงกับ `VERSION` หรือใช้ `release.yml`) เปิด Launcher → DOWNLOAD → INSTALL ผลที่คาดหวัง: ผ่านขั้นตอน 1–6, BLACK_CORE เปิดขึ้นมา, History แสดง *Installed* และมี `backups\0.5.0_*`
2. **ทดสอบ Rollback:** เผยแพร่ `v0.5.2` ที่มี `BLACK_CORE.exe` เสีย (เช่น เปลี่ยนชื่อไฟล์ข้อความให้เป็นชื่อนี้) แล้วติดตั้ง ผลที่คาดหวัง: แสดง *TEST_FAILED – previous version restored*, History เป็น *Rolled back* และแอปเวอร์ชันเก่ายังเปิดได้
3. **ทดสอบ Crash:** เริ่มติดตั้ง แล้วใช้ Task Manager ปิด `BLACK_CORE_Launcher.exe` ระหว่างขั้นตอน *Replacing files* จากนั้นเปิด Launcher ใหม่ ผลที่คาดหวัง: แสดงแถบข้อความ "A previous update was interrupted…" และเวอร์ชันเก่ากลับมาใช้งานได้
4. **ทดสอบการปฏิเสธไฟล์:** (a) Release ที่ไม่มี `SHA256SUMS.txt` → ต้องถูกปฏิเสธ; (b) ZIP ที่มีไฟล์ `evil.dll` เพิ่มมา → ต้องถูกปฏิเสธด้วย `BAD_PACKAGE` และไม่มีอะไรเปลี่ยนแปลง; (c) หากแอปหลักยังเปิดอยู่ ระบบจะขอให้ปิด หากยังเปิดค้างอยู่ต้องแสดง `APP_RUNNING`
5. **Skip Version:** กด SKIP → จะไม่มีการเสนอเวอร์ชันเดิมอีก แต่ยังเสนอเวอร์ชันที่ใหม่กว่าได้

### รายการตรวจสอบเมื่อเปิดใช้งานครั้งแรก (VM หรือ Test PC)

1. Build สำเร็จ; เปิด exe ได้; หน้า Overview แสดงค่า CPU/RAM/GPU จริง
2. Apply "Game Mode" → แท็บ Backup แสดง `applied` → กด Revert → ค่า Registry กลับเป็นค่าเดิม
3. Run as administrator → Apply HAGS → Restart เครื่อง → Revert → Restart เครื่องอีกครั้ง
4. ปิด Process ระหว่าง Apply ผ่าน Task Manager → เปิดโปรแกรมใหม่ → History ต้องแสดง `rolled back`
5. ไปที่ Network → เรียกใช้ Probe กับ Resolver แต่ละตัว

---

# English

# BLACK//CORE (version is defined in VERSION)

Windows 10/11 x64 performance suite — C++20 + WebView2, strict black-and-white UI with motion/VFX/SFX.

## What is in this release (and what is not)

| Module | Status |
|---|---|
| Live telemetry: CPU, GPU engine load (PDH), VRAM (DXGI), RAM, adapters, OS/edition, HAGS, power plan | Included |
| Transactional tweak engine: preview → write-ahead snapshot → apply → read-back verify → revert; crash recovery at next launch | Included |
| 9 curated tweaks (Game Mode, High Performance plan, HAGS, windowed-game optimisations, Game DVR user + policy, background apps policy, Delivery Optimization HTTP-only, advertising ID) | Included |
| Policy Center (curated policies with gpedit paths) | Included — **not** the full ADMX catalog browser |
| Network: adapters + ICMP latency/jitter/loss probe + guarded DNS/MTU/TCP auto-tuning with restore points + **FiveM QoS (DSCP)**: discovers FiveM.exe and every FiveM_bNNNN_GTAProcess.exe from files/processes, one policy per exe, never throttles | Included — real-world benefit depends on your router/ISP honouring DSCP; measure it yourself |
| Backup & Restore history, Revert All, log folder | Included |
| UI: Thai/English, motion Full/Reduced/Off, WebGL2 ambient field with auto quality governor, procedural SFX, boot sequence | Included |
| Launcher Phase 2: one-click install, backup, test launch, automatic rollback, Update History, Skip Version | Included (0.5.0) |
| Gaming profiles, Benchmark Lab, full ADMX catalog, digital-signature check / code signing | Planned (see Prompt Pack P4, P6, P10, P11) |

Nothing here changes Defender, Windows Update, UAC, firewall or kernel/driver state, and nothing overclocks.

## Build the .exe (Windows)

Requirements: Visual Studio 2022 (Desktop development with C++), CMake 3.24+, internet for the NuGet WebView2 SDK.

```powershell
.\build.ps1          # -> build\Release\BLACK_CORE.exe  (+ build\Release\web\)
```
Keep the `web\` folder next to the exe. To use Visual Studio instead: run `build.ps1` once (it downloads the SDK into `packages\Microsoft.Web.WebView2`), then open `BLACK_CORE.sln` and build Release|x64.
No Visual Studio? Push this folder to GitHub: the included workflow builds and uploads `BLACK_CORE_portable_win-x64.zip` as an artifact.

Runtime requirement: Microsoft Edge WebView2 Runtime (preinstalled on current Windows 11 and most Windows 10).

## Changelog
* **0.5.0** — Launcher Phase 2: **INSTALL UPDATE** button. Flow: re-hash the verified zip → close BLACK_CORE.exe gracefully (never force-killed) → extract with Windows `tar.exe` into a staging folder → validate the extracted tree against an allowlist (only `BLACK_CORE.exe`, `BLACK_CORE_Launcher.exe`, `web/**`; reparse points, ADS, reserved names, stray files are refused) → back up the current files to `%LOCALAPPDATA%\BLACK_CORE\backups\` (last 3 kept) → write an install journal → swap files (old file renamed to `.bcold`, never overwritten) → test launch (the new app must stay alive 6 s) → on any failure, **automatic rollback**. An install interrupted by a crash/power loss is rolled back on the next launcher start. Also: **Update History** (`update_history.json`, last 50) and **Skip Version** (`skipped.json`), `release.yml` (tag `vX.Y.Z` → build, verify checksum, publish GitHub Release). Not included yet: digital-signature check (needs a code-signing certificate), system toast notifications.
* **0.4.0** — Launcher (Phase 1): `BLACK_CORE_Launcher.exe` auto-checks GitHub Releases on open, shows release notes, downloads with live progress/speed, verifies **SHA-256** (Windows CNG) before accepting the file, supports cancel and optional auto-download. Files without a checksum are refused. Installing/rollback/signed manifest are planned (Phases 2–3).
* **0.3.0** — Rollback hardening: if an apply fails and the automatic rollback is *also* incomplete, the transaction now stays `pending` with its snapshot (never marked `failed`), new applies of that tweak are blocked, and a RETRY ROLLBACK banner/command (`recover`) re-runs recovery. Dedicated-VRAM now read system-wide (PDH). UI skin: soft glass cards, ring + arc gauges, smoothed chart with reading marker.

## Launcher & updates (Phase 1)

`BLACK_CORE_Launcher.exe` sits next to `BLACK_CORE.exe`, checks for updates, and starts the app.

**One-time setup**
1. Create a **public** GitHub repo for releases (the source can stay private elsewhere). Never put a GitHub token inside the program.
2. Edit `src/config.hpp`: set `BC_UPDATE_REPO "yourname/yourrepo"`; set the release version only in the root `VERSION` file and rebuild.
3. Publish a release: `.\tools\make-release.ps1` creates `release\BLACK_CORE_portable_win-x64.zip` + `release\SHA256SUMS.txt`. Create a GitHub Release with a tag **higher** than the installed version (e.g. `v0.4.1`) and upload **both** files.
4. Open the launcher → it should show the update, download it, and show the verified SHA-256.

**Security rules built in:** HTTPS only (TLS 1.2/1.3); the download URL must be inside *your* repo's `/releases/download/`; downloads go to `.part` and are only kept if size and SHA-256 match; no checksum = refused; if `SHA256SUMS.txt` and GitHub's asset digest disagree = refused. Limit: both come from the same release, so this protects against corruption/CDN tampering but not against a compromised GitHub account — a signed manifest (Ed25519) is planned for Phase 3.

**Self-test:** `BLACK_CORE_Launcher.exe --selftest` checks the SHA-256 implementation against known vectors and shows PASS/FAIL.

Browser preview of the launcher: `web/launcher.html?mock=available` (also `uptodate`, `error`, `unconfigured`, `mismatch`).

## Admin rights
The exe runs as a normal user. HKCU tweaks work immediately; HKLM tweaks (HAGS, policies) need **Run as administrator** (button in the top bar relaunches elevated through UAC).

## Safety model
* Pages load from a virtual origin `https://app.blackcore.local/`; any other navigation or message origin is blocked.
* JS can only send `{id, cmd, args}` with `cmd` from a fixed allowlist; tweak IDs map to a compiled-in catalog. No JS string is ever used as a registry path, value name or command line.
* Every apply writes a snapshot to `%LOCALAPPDATA%\BLACK_CORE\history.json` **before** changing anything; a failed verify auto-rolls back; an interrupted apply is rolled back on next start.
* Logs: `%LOCALAPPDATA%\BLACK_CORE\logs\app.log`. No telemetry leaves the machine.

## Preview the UI in a browser (simulated data)
`cd web && python -m http.server 8765` → open `http://localhost:8765/index.html` (add `?admin=1` to simulate elevation). The real app never uses the simulator.

## Tests
`g++ -std=c++20 tests/json_test.cpp -o json_test && ./json_test` (JSON layer) and `g++ -std=c++20 tests/updatelogic_test.cpp -o ult && ./ult` (version compare, checksum parsing, URL allowlist).

## Verification status — read this
Verified in the authoring environment: JSON unit tests run; all C++ translation units pass type-check against the Windows headers (MinGW) — `main.cpp` against a declaration stub of the WebView2 API only; UI exercised end-to-end in Chromium in simulator mode (apply/revert flow, modals, Thai/English, motion off, 1024×640 layout).
**Not** verified (new in 0.4.0): the 0.5.0 installer (`launcher/installer.cpp`) was only type-checked with MinGW, **not run** — use the Phase 2 checklist (use `--selftest` and a real test release). **Not** verified: an actual MSVC build of 0.4.0, running on real Windows, real registry/power-plan writes, GPU counters on real hardware, WebView2 integration. Please run the checklist below on a test PC or VM before trusting it.

### Phase 2 test checklist (VM or test PC, in this order)
1. Install 0.5.0 in a **normal writable folder** (not Program Files). Publish release `v0.5.1` (tag must equal `VERSION`, or use `release.yml`). Open the launcher → DOWNLOAD → INSTALL. Expect: stages 1–6, BLACK_CORE starts, history shows *Installed*, `backups\0.5.0_*` exists.
2. **Rollback test:** publish a `v0.5.2` whose BLACK_CORE.exe is a broken file (e.g. a renamed text file). Install → expect *TEST_FAILED – previous version restored*, history *Rolled back*, old app still launches.
3. **Crash test:** start an install and kill `BLACK_CORE_Launcher.exe` in Task Manager during the *Replacing files* stage → reopen the launcher → expect the banner "A previous update was interrupted…" and a working old version.
4. **Refusal tests:** (a) release without `SHA256SUMS.txt` → refused; (b) zip containing an extra `evil.dll` → `BAD_PACKAGE`, nothing changed; (c) main app open → it is asked to close; if it stays open → `APP_RUNNING`.
5. Skip Version: click SKIP → the same version is not offered again; a newer one is.

### First-run checklist (VM or test PC)
1. Build succeeds; exe launches; Overview shows real CPU/RAM/GPU values.
2. Apply "Game Mode" → Backup tab shows `applied` → Revert → registry value back to original.
3. Run as administrator → apply HAGS → reboot → revert → reboot.
4. Kill the process during an apply (Task Manager) → relaunch → history shows `rolled back`.
5. Network → run probe on each resolver.
