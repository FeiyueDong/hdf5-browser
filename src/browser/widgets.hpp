#pragma once

#include "app/app.hpp"

#include <imgui.h>

#include <string>
#include <string_view>

namespace h5b::browser {

// Keep one index column and page wide selections within ImGui's table limit.
struct ColumnPage {
    uint64_t first;
    uint64_t end;
    int table_columns() const { return static_cast<int>(end - first + 1); }
};
ColumnPage draw_column_page(uint64_t count, uint64_t offset = 0);

void badge(const char *label, const ImVec4 &color);
void kind_badge(core::ObjectKind kind, bool cycle, bool resolved);
void text_muted(std::string_view text);
void text_wrapped(std::string_view text, float wrap_width = 0.0f);
void wrapped_tooltip(const std::string &text, float wrap_width = 520.0f);
void help_marker(const std::string &text);

// Button that copies `text` to the clipboard and reports via App::copy_text.
bool copy_button(app::App &app, const char *label, const std::string &text,
                 const std::string &what, const char *tooltip = nullptr);

// Truncates UTF-8 text with an ellipsis so it fits into `max_width` pixels.
std::string fit_text_ellipsis(const std::string &text, float max_width);

// Draws one line of clipped/ellipsized text.
void text_ellipsized(std::string_view text, float max_width);

std::string format_time_note(uint64_t count);

std::string object_kind_badge_label(core::ObjectKind kind, bool cycle, bool resolved,
                                    core::LinkKind link_kind);

ImVec4 object_kind_color(core::ObjectKind kind, bool resolved, bool cycle);

} // namespace h5b::browser
