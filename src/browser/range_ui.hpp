#pragma once

#include "app/app.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace h5b::browser {

// Draws the H03 page / matrix window / slice controls above the numeric table
// for the current Dataset location. Reads happen only after an explicit
// action (button, Enter, or accepted navigation step).
void draw_dataset_range_controls(app::App &app, doc::FileSession &session);

// Shared non-negative decimal field helpers used by H03/H04 controls.
void fill_decimal_field(std::array<char, app::RangeUiDraft::kFieldSize> &field, uint64_t value);
bool parse_decimal_field(const std::array<char, app::RangeUiDraft::kFieldSize> &field,
                         const std::string &label, uint64_t &out, std::string &error);

} // namespace h5b::browser
