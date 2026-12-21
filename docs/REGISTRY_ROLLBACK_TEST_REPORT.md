# Test Report — Registry & Rollback Hardening

Date: 2026-12-09

| Test | Result | Notes |
|---|---|---|
| TxStore fresh journal | PASS | New journal initializes and saves |
| TxStore valid reload | PASS | Saved checksum-validated journal reloads |
| Corrupt primary journal | PASS | Preserved and store is read-only when no valid backup exists |
| Corrupt primary + valid `.bak` | PASS | Recovery uses the valid backup |
| Invalid backup-only journal | PASS | No longer treated as a fresh store |
| Imported valid state | PASS | Accepted |
| Imported invalid ID | PASS | Rejected |
| Duplicate imported tweak IDs | PASS | Rejected |
| Non-boolean `applied` value | PASS | Rejected |
| JavaScript syntax (`app.js`) | PASS | `node --check` |
| JavaScript syntax (`i18n.js`) | PASS | `node --check` |
| Full Windows C++ build | NOT RUN | No current CMake/build files in uploaded source bundle; Linux environment |
| Live Windows Registry rollback | NOT RUN | Requires Windows test machine |
| SCM/service rollback | NOT RUN | Requires Windows test machine |

No Windows build or live Registry test is claimed as passed.
