#pragma once

#include "app/app.hpp"

namespace h5b::browser {

// Draws the current Group: header, group attributes and the child object list.
void draw_group_view(app::App &app, doc::FileSession &session);

// Activates a child entry (enter Group / open Dataset or named type). Unresolved
// and cyclic entries report a readable error and keep the current location.
void activate_entry(app::App &app, doc::FileSession &session, const core::ObjectEntry &entry);

} // namespace h5b::browser
