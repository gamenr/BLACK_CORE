# BLACK CORE Setup (Inno Setup)

First-time installer. **Updates are not done by this Setup** — after installing, the Launcher updates itself from GitHub Releases.

## Build
1. Install Inno Setup (6.3 or newer, e.g. 7.x).
2. Build the program (`.\build.ps1`) so `build-msvc\Release\` has `BLACK_CORE.exe`, `BLACK_CORE_Launcher.exe`, `web\`.
3. `.\tools\make-setup.ps1`  →  `release\BLACK_CORE_Setup_<version>.exe`
   (or open `installer\BLACK_CORE.iss` in the Inno Setup Compiler and press Ctrl+F9 after passing `/DAppVersion=...`; the script reads the single authoritative `VERSION` file).

The version comes from the root `VERSION` file and the script refuses to build if the exe was compiled with a different version.

## What the installer does
* Installs **per user** into `%LOCALAPPDATA%\Programs\BLACK_CORE` (no administrator rights). Folders under Program Files/Windows are refused, because the Launcher must be able to replace files there when it updates.
* Shortcuts (Start menu, optional desktop) open `BLACK_CORE_Launcher.exe`, so every start checks for updates.
* Warns if Microsoft Edge WebView2 Runtime is missing.
* Closes a running Launcher/app before installing.
* Uninstall removes the app folder; it **asks** (default No) before deleting `%LOCALAPPDATA%\BLACK_CORE` (history, backups, logs). Tweaks applied to Windows are not reverted by uninstalling — use REVERT ALL first.

## Silent install (optional)
`BLACK_CORE_Setup_<VERSION>.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART`

## Limits
* Not code-signed → Windows SmartScreen will warn ("unknown publisher").
* "Apps & features" keeps showing the version that Setup installed; in-app updates do not change it. The Launcher shows the real version.
* English only (Inno's Thai translation is unofficial and not bundled).
* Do not upload the Setup `.exe` under the names the updater looks for (`BLACK_CORE_portable_win-x64.zip`, `SHA256SUMS.txt`); use a different file name.
