#pragma once

#include "app/app.hpp"

namespace h5b::browser {

// Draws the right-hand preview panel for the selected child or, when nothing
// is selected, the current location object.
void draw_preview_panel(app::App &app, doc::FileSession &session);

} // namespace h5b::browser
