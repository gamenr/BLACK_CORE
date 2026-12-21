# BLACK//CORE — Registry & Rollback Hardening

## Scope

This change hardens the existing transaction journal and Registry/service restore path. It does not add new Registry tweaks or change the existing BLACK & WHITE UI design.

## Changes

### 1. Fail-closed transaction journal
- `TxStore::load()` now treats an invalid backup-only journal as corrupt instead of silently treating it as a fresh install.
- A corrupt primary journal must be successfully preserved as `.corrupt-<timestamp>` before recovery proceeds.
- If neither primary nor `.bak` is valid, the store becomes read-only (`writable() == false`).
- `save()` refuses to write when the store is unhealthy, refuses to replace an invalid current journal, and requires the previous valid journal to be copied to `.bak` before replacing it.
- On Windows, the temporary journal is written with `WriteFile`, flushed with `FlushFileBuffers`, then replaced using `MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`.
- Registry apply, revert, revert-all, pending recovery, export and backup restore are blocked when the journal is unavailable. The UI receives `historyWritable` and a clear warning.

### 2. Transaction serialization
- A recursive operation mutex serializes Apply, Revert, Revert All, Recovery and a complete multi-item Backup Restore workflow.
- The existing journal mutex continues to protect the transaction store itself.

### 3. Strict snapshot validation before rollback
- A rollback snapshot must match the catalog tweak ID and contain the exact number of Registry and service snapshots.
- Snapshot fields must have the expected JSON types and bounded values.
- Power-plan rollback requires a valid GUID and an existing power scheme; missing or invalid snapshot data is a rollback failure, not a successful no-op.
- Registry writes/deletes call `RegFlushKey` before they are considered complete, then read back and compare with the original snapshot during restore.
- Service configuration is read back after writes; query/configuration failures are treated as failures.

### 4. Service safety
- Service query failures are distinct from a service genuinely not being installed.
- Active dependent-service enumeration fails closed. If the dependency list cannot be inspected, applying a service tweak is blocked.
- The existing guard against disabling a service with active dependents remains in place.

### 5. Imported backup validation
- Imported state lists are bounded, require a boolean `applied` field, validate IDs, and reject duplicate tweak IDs.
- Imported backup contents still cannot supply arbitrary Registry paths or value names. Restore plans only replay IDs from the built-in catalog through the normal transaction engine.

### 6. UI feedback
- English and Thai messages explain corrupt-journal blocking, service query errors and dependency-check errors.
- Retry Recovery and Revert All show the fail-closed error rather than reporting a misleading zero-failure success.

## Integrity limitation

The existing transaction/backup checksum is FNV-1a. It detects accidental corruption and truncation; it is **not** a cryptographic signature and does not prove that a locally modified file is authentic. Imported files remain constrained to catalog tweak IDs, but signed backups would require a separate trust/key-management design.

## Tests run in this environment

- `tests/txstore_safety_test.cpp`: PASS (fresh journal, valid reload, corrupt primary fail-closed, valid `.bak` recovery, invalid backup-only fail-closed).
- `tests/backup_validation_test.cpp`: PASS (valid state, invalid ID, duplicate ID, non-boolean state rejected).
- `node --check web/app.js`: PASS.
- `node --check web/i18n.js`: PASS.

## Not verified here

- Full Windows/MSVC build: NOT RUN (the uploaded source bundle did not include the project CMake/build files and this environment is not Windows).
- Real Registry apply/revert on Windows 11: NOT RUN.
- Service control manager behavior under Standard User / Administrator: NOT RUN.
- Crash injection, power loss, antivirus/file-lock contention, and reboot recovery: NOT RUN.

## Required Windows QA before release

1. Build with the project's actual Windows CMake/MSVC configuration.
2. Test HKCU and HKLM tweaks with standard and elevated accounts.
3. Test each tweak: Preview → Apply → verify Registry → Revert → verify exact prior value/type/existence.
4. Interrupt the process after the pending journal write and after each individual Registry/service write; relaunch and confirm recovery.
5. Corrupt `history.json`, test valid `.bak` recovery, then corrupt both files and verify all writes remain blocked.
6. Deny access to a Registry key and to SCM/service configuration; confirm no partial operation is reported as successful.
7. Test service dependency enumeration failure and confirm service changes are blocked.
8. Test missing/invalid power scheme snapshot and confirm recovery stays pending.
9. Restore valid, malformed, duplicate-state and modified backup files; confirm only catalog IDs are replayed.
10. Inspect `app.log` and confirm failed/blocked operations are recorded without claiming success.
