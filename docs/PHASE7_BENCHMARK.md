# Phase 7 — Measured benchmarks

## Implemented in this revision

- CPU: a deterministic integer-mix workload across up to 16 hardware threads, timed locally with `steady_clock`. Output includes worker count, elapsed seconds, total iterations and iterations/second. The score is a synthetic throughput score, not a universal CPU rating. Compare on the same power mode, thermal state and background workload.
- Network: timed observation of Windows physical-interface byte counters using `GetIfTable2`. Reports actual RX/TX bytes and Mbps during the selected interval. It is passive: the user must start a trusted download/upload during the 10-second sample window. It does not generate traffic, choose a speed-test server, or claim the ISP maximum.
- Both tests run on the background worker pool, not the UI thread.

## Not implemented yet

- GPU benchmark.
- Live ETW/PresentMon frame-time capture; current frame-time workflow still imports PresentMon/CapFrameX CSV captures.
- Controlled network throughput against a selectable trusted test endpoint.

## Validation required on Windows

Run `build.ps1`, CTest, then execute the CPU benchmark at idle and compare repeated results. For network observation, start a known transfer during the measurement window and compare measured RX/TX bytes with Windows interface counters. Confirm UI remains responsive and shutdown waits for active workers.
