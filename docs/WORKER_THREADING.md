# Worker-thread and shutdown model

## Main application

- WebView2 callbacks only validate and enqueue work; long native bridge operations execute in `WorkerExecutor`.
- A dedicated single-worker command queue serializes native bridge operations, preventing overlapping registry/profile/backup transactions. A separate two-worker queue handles independent read-only network work so long network probes do not occupy the command worker.
- Results are marshalled back to the UI thread with `WM_APP_RESULT`. Worker threads never call WebView2 directly.
- `WM_CLOSE` stops accepting new work, drains accepted work, joins every worker, discards any queued result messages, and only then destroys the window and releases WebView2.

## Launcher

- Update check, download, and install work execute on tracked workers. Progress/results are posted to the UI thread.
- Closing requests download cancellation and waits for accepted work to finish. An install is allowed to complete its install/rollback path before the launcher window is destroyed.

## Guarantees and limits

- No detached worker remains after normal window shutdown.
- Accepted tasks are drained; new submissions are rejected after shutdown begins.
- The shutdown wait is intentionally blocking to preserve lifetime safety. A currently executing operation must return before the process can close. Operations that can block indefinitely should gain explicit cancellation/timeouts in a separate change.
- This change does not claim MSVC/Windows runtime validation; run the Windows build and close-during-operation QA matrix before release.
