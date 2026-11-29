# BLACK//CORE v0.4.0

Windows 10/11 x64 performance suite — C++20 + WebView2, strict black-and-white UI with motion/VFX/SFX.

## What is in this release (and what is not)

| Module | Status |
|---|---|
| Live telemetry: CPU, GPU engine load (PDH), VRAM (DXGI), RAM, adapters, OS/edition, HAGS, power plan | Included |
| Transactional tweak engine: preview → write-ahead snapshot → apply → read-back verify → revert; crash recovery at next launch | Included |
| 9 curated tweaks (Game Mode, High Performance plan, HAGS, windowed-game optimisations, Game DVR user + policy, background apps policy, Delivery Optimization HTTP-only, advertising ID) | Included |
| Policy Center (curated policies with gpedit paths) | Included — **not** the full ADMX catalog browser |
| Network: adapters + ICMP latency/jitter/loss probe | Included — DNS/TCP/QoS tuning intentionally **not** included (must be A/B measured per network) |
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
2. Edit `src/config.hpp`: set `BC_UPDATE_REPO "yourname/yourrepo"` (and `BC_APP_VERSION` for each release) and rebuild.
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
1. Install 0.5.0 in a **normal writable folder** (not Program Files). Publish release `v0.5.1` (tag must equal `BC_APP_VERSION`, or use `release.yml`). Open the launcher → DOWNLOAD → INSTALL. Expect: stages 1–6, BLACK_CORE starts, history shows *Installed*, `backups\0.5.0_*` exists.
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
