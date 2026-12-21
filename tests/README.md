# Network Phase 2.1 tests

`dnsproto_tests.cpp` exercises the portable DNS packet parser and latency summary.

Build with MSVC Developer Command Prompt:

```bat
cl /std:c++20 /EHsc /W4 tests\dnsproto_tests.cpp /Fe:dnsproto_tests.exe
dnsproto_tests.exe
```

Or with GCC/Clang:

```sh
g++ -std=c++20 -Wall -Wextra -Wpedantic tests/dnsproto_tests.cpp -o dnsproto_tests
./dnsproto_tests
```

These tests do not replace Windows integration tests for Winsock, `GetAdaptersAddresses`,
Registry access, ICMP, or the WebView2 bridge.

## Worker executor shutdown test

The worker queue test verifies that accepted tasks finish before shutdown returns, worker exceptions do not terminate the executor, repeated shutdown is safe, and submissions are rejected after shutdown.

```bat
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Or compile it directly with GCC/Clang:

```sh
g++ -std=c++20 -Wall -Wextra -Wpedantic -pthread tests/worker_executor_test.cpp -o worker_executor_test
./worker_executor_test
```

## Guarded network configuration validation

`netconfig_logic_test.cpp` covers strict IPv4 parsing, DNS list validation, IPv4 MTU bounds, the TCP auto-tuning allowlist, and fail-closed parsing when the localized `netsh` output is not recognized.

```sh
g++ -std=c++20 -Wall -Wextra -Wpedantic tests/netconfig_logic_test.cpp -o netconfig_logic_test
./netconfig_logic_test
```

Windows integration is still required for actual `netsh`, `SetIpInterfaceEntry`, DNS restore, ICMP DF path-MTU, and elevated-permission behaviour. Do not treat portable helper tests as proof that a live adapter can be changed safely on every NIC/driver.


## Full CMake test suite

`build.ps1` runs the full registered CTest suite after building. The suite includes
worker executor, network validation, DNS protocol, JSON, backup validation, TxStore
normal and safety cases, updater parsing, and the aggregate portable audit.
Windows-only integration tests (live adapter changes, Registry, WebView2, and
actual system recovery) are intentionally not represented as portable unit tests.
