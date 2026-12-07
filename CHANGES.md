# Changes in this drop (items 1-4 of the easy tier)

Base: the uploaded `src_1.rar` (identical to `src.rar`). Version string in `config.hpp` was NOT changed (still 0.5.2).

## New portable headers (no Windows API; unit-tested on Linux)
| File | Purpose |
|---|---|
| `src/benchexport.hpp` | CSV/JSON export of benchmark runs, Before/After report (overall verdict + caveats), CSV injection guard, locale-independent numbers, export file-name allow-list |
| `src/profilebackup.hpp` | Per-profile backup file format + validation, restore plan (member-only, shared-tweak aware), ownership restore, file-name parsing |
| `src/recommend.hpp` | "Recommended" block for catalog / policy entries (basis + `measured:false` + how to verify) |

## Changed Windows-side files (NOT compiled here - see "Not verified")
- `bench.hpp/.cpp`: `Bench_Report`, `Bench_Export`
- `profiles.hpp/.cpp`: `Profile_Backup`, `Profile_BackupList`, `Profile_Restore`; display name `FiveM` -> `FiveM Legacy` (profile **id stays `fivem`**: `profiles.json` ownership is keyed by id)
- `tweaks.cpp`: `recommended` object in `Tweaks_Catalog` and `Tweaks_PolicyCatalog` (+ `windowsDefault` in the policy view)
- `bridge.cpp`: new commands `benchReport {a,b}`, `benchExport {format:"csv"|"json", a?, b?}` (no a/b = all runs, a+b = report), `backupProfile {profile}`, `listProfileBackups {profile}`, `restoreProfile {profile,name}`

## Behaviour notes
- Restore never touches a tweak that is not a member of the profile, writes a safety backup first, refuses while a rollback is pending, and leaves ownership unchanged if any step failed.
- "Recommended" value = the catalog target. It is labelled `community_unverified` where Microsoft does not document the value, and always `measured:false` until a Before/After benchmark is run.
- Export files go to `%LOCALAPPDATA%\BLACK_CORE\exports\` (`bench-export-*.csv|json`, `profile-backup-<id>-<unix ms>.json`). The existing history backup list (`history-export-*`) is unaffected.

## Not verified
- Windows-side code was only syntax-checked against a minimal stub, never compiled with the Windows SDK or run.
- The web UI folder was not provided, so none of the new commands are wired into the UI yet.
