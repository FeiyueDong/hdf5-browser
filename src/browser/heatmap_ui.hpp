#pragma once

#include "app/app.hpp"

namespace h5b::browser {

// Draws the H03 matrix/slice range controls plus heatmap-specific color
// controls, ImPlot axes/image plot, colorbar and readout for the current
// Dataset. Never touches HDF5 directly.
void draw_dataset_heatmap_view(app::App &app, doc::FileSession &session);

// Deletes the active OpenGL texture (called before destroying the GL context).
void release_heatmap_texture(app::App &app);

} // namespace h5b::browser
