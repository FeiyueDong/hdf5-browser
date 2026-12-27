#pragma once

#include "app/app.hpp"

namespace h5b::browser {

// Draws the table/curve toggle for Rank=1 numeric datasets (no-op otherwise).
void draw_dataset_view_mode_switch(app::App &app, doc::FileSession &session,
                                   const doc::DatasetViewState &view);

// Draws curve controls, status and the ImPlot curve area for the current
// Dataset. Calls into Document to ensure cached plot data; never touches HDF5.
void draw_dataset_curve_view(app::App &app, doc::FileSession &session);

} // namespace h5b::browser
