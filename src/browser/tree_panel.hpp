#pragma once

#include "app/app.hpp"

namespace h5b::browser {

// Draws the left navigation tree for the active file session.
void draw_tree_panel(app::App &app, doc::FileSession &session);

} // namespace h5b::browser
