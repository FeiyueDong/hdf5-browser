#pragma once

#include "app/app.hpp"

namespace h5b::browser {

void draw_dataset_view(app::App &app, doc::FileSession &session);
void draw_named_type_view(app::App &app, doc::FileSession &session);

} // namespace h5b::browser
