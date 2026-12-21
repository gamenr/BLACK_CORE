# BLACK//CORE Phase 4–5 source validation report

Date: 2026-12-11

## Portable checks run in this workspace

| Check | Result |
|---|---|
| `tests/test_portable.cpp` | PASS — 202 checks, 0 failures |
| `tests/dnsproto_tests.cpp` | PASS |
| `tests/worker_executor_test.cpp` | PASS |
| `tests/netconfig_logic_test.cpp` | PASS |
| `node --check web/app.js` | PASS |
| `node --check tests/ui/mock-bridge.js` | PASS |
| `node tests/i18n_check.js` | PASS — 698 keys, 418 referenced |
| `git diff --check` | PASS |

The stale portable DNS fixture was updated to match the current strict response parser (including the echoed question and answer records), and its jitter assertion now matches the current mean-consecutive-delta calculation.

## Checks not completed here

- MSVC / Windows SDK compile: NOT RUN. This workspace has no Windows SDK headers (`windows.h` is unavailable to `clang-cl`) and cannot perform the required Windows build.
- Windows integration: NOT RUN. DNS changes, TCP auto-tuning, MTU writes, registry/ADMX reads, RSoP observations and rollback must be exercised on Windows with administrator rights.
- UI browser smoke: BLOCKED. Playwright is installed, but its Chromium executable is not installed in this workspace.
- Adapter vendor QA: NOT RUN. Driver-specific RSS/EEE/interrupt-moderation/flow-control writes remain read-only by design.

Portable tests validate helper logic only; they do not prove that a live adapter can be changed safely or that Windows returns the expected output on every edition/language/driver.
