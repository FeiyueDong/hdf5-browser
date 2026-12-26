#pragma once

#include <imgui.h>

namespace h5b::browser {

void apply_theme(bool dark);
bool is_dark_theme();
ImVec4 accent_color();
ImVec4 muted_color();
ImVec4 error_color();
ImVec4 warning_color();
ImVec4 success_color();

} // namespace h5b::browser
