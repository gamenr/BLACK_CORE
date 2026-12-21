// Build-time configuration. Nothing here is ever supplied by JavaScript.
#pragma once
#ifndef BC_APP_VERSION
#error "BC_APP_VERSION must be supplied by CMake from the VERSION file"
#endif
// GitHub repository that publishes releases, as "owner/repo". Must be a PUBLIC repo (or release-only mirror):
// never ship a GitHub token inside the program. "OWNER/REPO" = not configured yet.
#ifndef BC_UPDATE_REPO
#define BC_UPDATE_REPO "gamenr/BLACK_CORE"
#endif
// Release asset names the updater looks for (tag e.g. v0.3.1).
#ifndef BC_ASSET_NAME
#define BC_ASSET_NAME "BLACK_CORE_portable_win-x64.zip"
#endif
#ifndef BC_SUMS_NAME
#define BC_SUMS_NAME  "SHA256SUMS.txt"
#endif
