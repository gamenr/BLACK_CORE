#pragma once
#include "util.hpp"
namespace bc {
// Read-only system diagnostics. Nothing in here writes to the registry, services or power settings.
Json Diag_Compat();     // Windows build / edition / feature floors
Json Diag_Cpu();        // name, topology, CPU Sets, clocks, boost + min/max state, scheduling values
Json Diag_GpuLive();    // NVIDIA temperature / throttle only (read-only)
Json Diag_Gpu();        // adapters (vendor, VRAM, driver), HAGS, GPU-relevant power settings
Json Diag_Services();   // curated services: state, start type, dependencies (query only)
Json Diagnostics_All(); // everything above, each section isolated so one failure cannot hide the rest
} // namespace bc
