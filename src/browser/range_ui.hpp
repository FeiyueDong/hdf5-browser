#pragma once

#include "app/app.hpp"

namespace h5b::browser {

// Draws the H03 page / matrix window / slice controls above the numeric table
// for the current Dataset location. Reads happen only after an explicit
// action (button, Enter, or accepted navigation step).
void draw_dataset_range_controls(app::App &app, doc::FileSession &session);

} // namespace h5b::browser
