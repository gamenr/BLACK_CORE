# BLACK//CORE Phase A v3 — Build & CI Fix Report

## Root cause fixed

MSVC reserves `near` as a language keyword (legacy memory-model modifier). The aggregate audit test declared a helper function named `near(double, ...)`, which caused the parser errors reported around the helper declaration and later statements. Renamed the helper to `approx_equal` and updated every call site. No test assertions were removed.

## Additional CMake correction

The worker executor test was registered separately from the shared portable-test helper and did not receive `src` as an include directory. It now uses the same `bc_add_portable_test()` helper as the other eight test targets. The helper also selects compiler flags conditionally for MSVC versus non-MSVC compilers.

## Verification performed

Executed `./run_tests.sh` with GCC/C++20 in this environment. All 9 portable test programs compiled and passed:

- worker_executor_test
- netconfig_logic_test
- dnsproto_tests
- json_test
- backup_validation_test
- txstore_test
- txstore_safety_test
- updatelogic_test
- audit_test

The aggregate audit reported `all audit tests passed`.

## Not yet verified

- Full Windows/MSVC configure and application build.
- Windows CTest execution from the generated Visual Studio solution.
- GitHub Actions execution and release ZIP creation.
- Windows-only integration behavior.

Portable GCC success does not prove the full Windows application builds. Run `build.ps1` on Windows and share the new `build-latest.log` if another error appears.
