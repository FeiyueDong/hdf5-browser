#pragma once

#include "app/app.hpp"

#include <string>

namespace h5b::browser {

// Collapsible table of attributes attached to `object_path`. Values are read
// lazily under per-frame automatic budgets; clicking a row opens the detail
// dialog.
void draw_attributes_section(app::App &app, doc::FileSession &session,
                             const std::string &object_path, const std::string &owner_label,
                             bool default_open = true);

// Modal attribute detail dialog. Must be called once per frame at top level.
void draw_attribute_dialog(app::App &app);

} // namespace h5b::browser
