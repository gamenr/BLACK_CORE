# Single release version source

`VERSION` is the sole authoritative application version (MAJOR.MINOR.PATCH).
CMake reads it and supplies `BC_APP_VERSION` to both native targets, configures
Windows file-version resources, and sets the CMake project version. The installer,
portable release script, and GitHub tag workflow also read `VERSION`. Do not
maintain independent version literals in CMake, C++ headers, RC files, or installer
defaults. Publish only a tag exactly matching `v<VERSION>`.

The in-app footer obtains its version from the native `getAppInfo` bridge command.
