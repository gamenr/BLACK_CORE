# Phase 5 — Network Engine implementation notes

## Implemented in this source revision

- Network configuration snapshot: adapter GUID/name/index/state/MTU/DNS and TCP receive auto-tuning level.
- IPv4 DNS configuration for a selected adapter, with IPv4 validation, duplicate rejection, a per-adapter restore point, and `netsh` execution without a shell. IPv6 DNS is deliberately left unchanged.
- IPv4 interface MTU configuration through `GetIpInterfaceEntry` / `SetIpInterfaceEntry`, with range checks, restore point and read-back verification. IPv6 MTU is deliberately left unchanged.
- TCP receive auto-tuning configuration through a strict five-value allowlist. The current value must be readable before mutation; localized/unrecognized output fails closed. The new value is read back and verified.
- Restore commands for DNS, MTU and TCP auto-tuning.
- IPv4 DF path-MTU probe. ICMP filtering/timeouts return an inconclusive state rather than being interpreted as a path MTU limit.
- Before/After capture compares system DNS median latency, gateway RTT/loss, and passive interface byte-rate samples under the user's current workload. It does not generate synthetic bandwidth traffic.
- The WebView UI exposes the configuration and restore actions; native bridge calls run through the serialized command worker.

## Explicit limitations

- DNS and MTU controls in this revision are IPv4-only; IPv6 is untouched.
- Adapter driver advanced properties (RSS, interrupt moderation, EEE, flow control, speed/duplex) remain read-only. Driver-specific keyword writes are not safe to generalize across vendors.
- TCP auto-tuning parsing depends on the English `netsh` label. If Windows localizes it, read returns unknown and the engine refuses to change the setting.
- The path-MTU probe needs ICMP replies from the selected target. Firewalls or routers that suppress ICMP make the result inconclusive.
- This revision does not generate synthetic throughput traffic. Existing interface byte-rate snapshots and DNS/gateway measurements remain observational, not a controlled bandwidth benchmark.
- Windows/MSVC integration, elevated DNS/MTU/TCP apply/restore, DHCP/static DNS edge cases, and adapter-driver compatibility still require QA on actual Windows systems before release.
