#pragma once

#include <string>

// Read-only view of an optional LightAPO installation. Never writes LightAPO
// files and never fails loudly when LightAPO is absent.
struct LightApoStatus {
    bool installed = false;
    bool running = false;
    bool eq_enabled = false;
    std::wstring preset;
    std::wstring exe_path;
};

LightApoStatus lightapo_query();

// Activates the running LightAPO window or launches LightAPO.exe if present.
void lightapo_open();
