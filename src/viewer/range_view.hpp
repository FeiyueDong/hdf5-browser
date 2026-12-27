#pragma once

#include "viewer/content.hpp"
#include "viewer/range_types.hpp"
#include "viewer/settings.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace h5b::viewer {

// True when `info` is a non-empty, readable numeric array dataset that should
// use the paged / matrix / slice viewer.
bool supports_range_view(const core::DatasetInfo &info);

// Default range state for a numeric array dataset (None otherwise).
RangeViewState default_range_state(const core::DatasetInfo &info,
                                   const AppSettings &settings = default_settings());

// Builds the bounded read plan for an interactive range state. Invalid ranges
// return ReadState::InvalidRange; ranges exceeding the element/byte/column
// budget return ReadState::OverBudget; neither issues an HDF5 read later.
ContentPlan plan_dataset_range(const core::DatasetInfo &info, const RangeViewState &state,
                               const AppSettings &settings = default_settings());

// Validates a matrix window / ND slice window for heatmap/browsing without
// applying single-read budgets. Used by the heatmap view so large windows can
// be scanned in chunks and downsampled to the display grid.
ContentPlan plan_heatmap_window(const core::DatasetInfo &info, const RangeViewState &state,
                                const AppSettings &settings = default_settings());

const std::vector<uint64_t> &page_size_options();
Paged1DNav paged_1d_nav(const core::SpaceInfo &space, const RangeViewState &state);
uint64_t paged_prev_start(const Paged1DNav &nav);
uint64_t paged_next_start(const Paged1DNav &nav);
uint64_t paged_last_start(const Paged1DNav &nav);

AxisWindowNav axis_window_nav(uint64_t total, uint64_t start, uint64_t step);

// Changes the display axes of a SliceND state. Keeps valid old fixed indices
// for dimensions that are not axes, resets others to 0, preserves axis ranges
// when that axis is unchanged, and resets them when the axis changes.
bool update_slice_axes(RangeViewState &state, const core::SpaceInfo &space, int new_x,
                       int new_y, std::string &error,
                       const AppSettings &settings = default_settings());

// Maps a displayed cell (row, col) in the resolved matrix/slice window to the
// flat index in the HDF5 read buffer (which follows original dimension order).
uint64_t range_display_index(const ContentPlan &plan, uint64_t row, uint64_t col);

bool range_selection_covers_full(const core::SpaceInfo &space,
                                 const core::DataSelection &selection);

} // namespace h5b::viewer
