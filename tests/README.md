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
