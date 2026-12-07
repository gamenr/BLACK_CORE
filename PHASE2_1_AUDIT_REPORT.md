# BLACK//CORE — Phase 2.1 Network Audit & Fix

## Scope
This delivery fixes existing Network diagnostics and DNS/Ping measurement defects only.
No new Network configuration/tweak UI was added. Existing `web` files are included unchanged.

## Source files changed
- `src/network.cpp`
- `src/dnsproto.hpp`
- `src/telemetry.cpp`

## Fixes applied

1. **Winsock lifecycle in `Net_Diagnostics()`**
   - Initializes Winsock before using `InetNtopA` through adapter address conversion.
   - Uses scoped cleanup and returns an explicit `WSA_FAILED` error if initialization fails.

2. **Adapter enumeration**
   - Retries `GetAdaptersAddresses()` with a bounded five-attempt buffer-growth loop.
   - Does not parse a buffer after repeated `ERROR_BUFFER_OVERFLOW`.
   - Exposes `adapterError` when enumeration fails.

3. **Adapter driver registry matching**
   - Matches driver registry `NetCfgInstanceId` to enumerated adapters.
   - Normalizes GUID strings and ignores stale/unmatched class entries.
   - Enumerates the actual registry subkey count instead of stopping at an arbitrary 64 entries.

4. **TCP registry diagnostics**
   - Reads `TcpAckFrequency` and `TCPNoDelay` per adapter instead of silently allowing the last enumerated interface to overwrite earlier values.
   - Exposes `valid`, `not_set`, `invalid_type`, and `read_error` states, plus Win32 error codes for read failures.

5. **DNS response validation**
   - Checks transaction ID, QR, standard opcode, truncation flag, exactly one echoed question, matching hostname, A/IN question type, and resource-record bounds.
   - Handles DNS compression pointers with bounds and loop protection.
   - Checks that UDP replies originate from the selected resolver on source port 53.

6. **DNS benchmark concurrency**
   - Captures stable pointers to vector elements in worker threads instead of capturing the range-loop reference variable by reference.

7. **DNS hostname validation**
   - Rejects labels beginning or ending with hyphens, empty labels, non-ASCII hostname bytes, and labels longer than 63 characters.

8. **Jitter calculations**
   - DNS summary jitter is now mean absolute difference between chronological successful samples; min/max/median use a sorted copy.
   - Ping jitter only uses adjacent successful probes. If there are not enough adjacent successful samples, the jitter field is omitted rather than reporting a misleading value.

## Tests performed

- Portable DNS parser/summary unit tests compiled with GCC C++20 using `-Wall -Wextra -Wpedantic`.
- DNS unit tests executed successfully: `dnsproto tests passed`.
- JavaScript syntax checks (`node --check`) passed for:
  - `app.js`
  - `audio.js`
  - `i18n.js`
  - `launcher.js`
  - `vfx.js`

## Not tested / limitations

- A full Windows build was **not** performed. The supplied archives contain `src` and `web`, but no `.sln`, `.vcxproj`, `CMakeLists.txt`, or other build project files.
- This execution environment is not Windows and has no Windows SDK/MSVC toolchain.
- Therefore Winsock, `GetAdaptersAddresses`, Registry, ICMP, and WebView2 integration behavior still require testing on Windows 11.
- No claim is made that the full application builds or that Windows integration tests pass.
- The existing DNS benchmark still intentionally measures warmed/cached resolver lookups; uncached resolver testing and IPv6 resolver benchmarking are deferred.
- The Network UI remains unchanged. The current UI still primarily displays adapter telemetry and manual Ping results; DNS benchmark presentation is a separate later task.

## Suggested Windows verification
1. Build with the project's actual Visual Studio/CMake configuration.
2. Run as Standard User and Administrator.
3. Verify Ethernet, Wi-Fi, VPN/virtual adapters, and disconnected adapters.
4. Verify DNS benchmark success/failure with the configured resolver and public resolvers.
5. Verify registry output distinguishes absent values from access/type errors.
6. Verify Ping loss and jitter with a controlled packet-loss test.
