#pragma once

#include "viewer/settings.hpp"

#include <string>

namespace h5b::platform {

struct SettingsLoadResult {
    bool file_found = false;
    bool ok = true;
    viewer::AppSettings settings = viewer::default_settings();
    std::string error;
};

// Missing file => defaults (ok=true, file_found=false). Invalid fields fall
// back to defaults and are reported via error with ok=false; valid fields in
// the same file are still applied. Unknown keys are ignored for forward
// compatibility; missing keys use defaults.
SettingsLoadResult load_app_settings(const std::string &utf8_path);

bool save_app_settings(const std::string &utf8_path, const viewer::AppSettings &settings,
                       std::string &error);

} // namespace h5b::platform
