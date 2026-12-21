# BLACK//CORE — Phase A Build & CI Integrity

## Changes

1. Fixed `.github/workflows/build.yml` packaging path from `build/Release` to `build-msvc/Release`, matching `build.ps1` and `tools/make-release.ps1`.
2. Added explicit checks for `BLACK_CORE.exe`, `BLACK_CORE_Launcher.exe`, and `web` before CI packaging, so a path/output mismatch fails with a clear message.
3. Expanded CTest registration from 2 to 9 portable test executables: worker executor, network config logic, DNS protocol, JSON, backup validation, TxStore, TxStore safety, updater logic, and aggregate audit.
4. Fixed `tests/audit_test.cpp` to match the current DNS parser contract (the echoed question and expected hostname are required) and added the missing `<set>` include.
5. Reworked `run_tests.sh` to build and run all 9 portable tests, and marked it executable.
6. Added `.test-bin/` to `.gitignore` and documented the full test suite.

## Verification performed in this environment

- `./run_tests.sh`: PASS, all 9 portable test programs compiled and ran successfully.
- Aggregate `audit_test`: PASS.
- CI packaging path references: checked; no stale `build/Release` references remain in `.github/workflows` or `tools`.
- Source ZIP integrity: checked after packaging.

## Not yet verified

- Windows/MSVC CMake configure/build and CTest execution after these edits.
- GitHub Actions workflow execution and actual artifact upload.
- Windows-only integration tests (Registry, live adapter/DNS/MTU changes, WebView2 bridge, updater against a real release).

Do not interpret portable test success as proof of Windows integration behavior. Run `build.ps1` on Windows and inspect the generated `build-latest.log` before merging/releasing.
