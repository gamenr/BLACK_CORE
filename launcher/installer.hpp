// Update installer (Phase 2): verify -> close app -> extract -> validate -> backup -> swap -> test launch -> rollback on failure.
#pragma once
#include "../src/updater.hpp"
#include <functional>

namespace bc {
// stage: "verifying" | "closing" | "extracting" | "backup" | "installing" | "testing"
using StageFn = std::function<void(const char* stage)>;

// BLOCKING (run on a worker thread). Installs the package that Updater_Download verified in THIS session.
// On any failure after files were touched, everything is rolled back and err = "INSTALL_FAILED" / "TEST_FAILED".
Json Installer_Install(const StageFn& cb, std::string& err);

// Call once at launcher start: rolls back an interrupted install and deletes leftover *.bcold files.
// Returns true if a rollback was performed.
bool Installer_Recover();
} // namespace bc
