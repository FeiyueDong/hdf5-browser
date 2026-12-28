#pragma once

#include "core/model.hpp"
#include "viewer/content.hpp"
#include "viewer/range_types.hpp"
#include "viewer/settings.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace h5b::viewer {

enum class HeatmapCellFlag : uint8_t {
    Finite = 0,
    NaN = 1,
    PosInf = 2,
    NegInf = 3,
    MixedNonFinite = 4, // finite average plus at least one NaN/Inf in the bin
};

struct HeatmapViewState {
    bool auto_color_range = true;
    double color_min = 0.0;
    double color_max = 1.0;
    // Opaque colormap id owned by the Browser (default corresponds to Viridis).
    int colormap = 4;
};

HeatmapViewState default_heatmap_state();
// Built-in colormap ids accepted by the heatmap view (Viridis/Plasma/Hot/
// Cool/Jet/RdBu matching ImPlotColormap ids).
bool is_valid_heatmap_colormap(int colormap);

// True for readable numeric Simple datasets with rank>=2.
bool supports_heatmap_view(const core::DatasetInfo &info);

struct HeatmapPlan {
    core::ReadState state = core::ReadState::Success;
    std::string message;
    core::ValueKind kind = core::ValueKind::Float64;
    int rank = 0;
    int x_axis = -1; // columns (horizontal)
    int y_axis = -1; // rows (vertical)
    std::vector<uint64_t> shape;
    std::vector<uint64_t> fixed;

    uint64_t row_start = 0;
    uint64_t row_count = 0;
    uint64_t total_rows = 0;
    uint64_t col_start = 0;
    uint64_t col_count = 0;
    uint64_t total_cols = 0;

    uint64_t display_rows = 0;
    uint64_t display_cols = 0;
    uint64_t tile_rows = 0;
    uint64_t tile_cols = 0;
    uint64_t source_cells = 0;
};

HeatmapPlan plan_heatmap_data(const core::DatasetInfo &info, const RangeViewState &range,
                              const AppSettings &settings = default_settings());

std::string heatmap_range_signature(const RangeViewState &range);

struct HeatmapData {
    core::ReadState state = core::ReadState::Success;
    std::string message;
    core::ValueKind kind = core::ValueKind::Float64;
    int rank = 0;
    int x_axis = -1;
    int y_axis = -1;
    std::vector<uint64_t> shape;
    std::vector<uint64_t> fixed;

    uint64_t row_start = 0;
    uint64_t row_count = 0;
    uint64_t total_rows = 0;
    uint64_t col_start = 0;
    uint64_t col_count = 0;
    uint64_t total_cols = 0;
    uint64_t display_rows = 0;
    uint64_t display_cols = 0;
    uint64_t source_cells = 0;

    // Display grid in row-major order: index = display_row * display_cols +
    // display_col, where display_row 0 corresponds to row_start (increasing
    // row index) and display_col 0 corresponds to col_start.
    std::vector<double> values;
    std::vector<uint8_t> flags;
    double auto_min = 0.0;
    double auto_max = 1.0;
    uint64_t finite_count = 0;
    uint64_t nan_count = 0;
    uint64_t pos_inf_count = 0;
    uint64_t neg_inf_count = 0;
    uint64_t read_chunks = 0;
    uint64_t read_executions = 0;
    double read_ms = 0.0;
    double process_ms = 0.0;
    double total_ms = 0.0;

    uint64_t approximate_bytes() const;
};

// Streaming builder: Document scans the selected window in bounded rectangular
// tiles and feeds them here; it aggregates source cells into the bounded
// display grid (block mean of finite values; non-finite values are flagged).
class HeatmapDataBuilder {
public:
    HeatmapDataBuilder(const HeatmapPlan &plan, core::ValueKind kind);
    ~HeatmapDataBuilder();
    HeatmapDataBuilder(HeatmapDataBuilder &&) noexcept;
    HeatmapDataBuilder &operator=(HeatmapDataBuilder &&) noexcept;
    HeatmapDataBuilder(const HeatmapDataBuilder &) = delete;
    HeatmapDataBuilder &operator=(const HeatmapDataBuilder &) = delete;

    bool feed_chunk(const core::DataBuffer &chunk, uint64_t chunk_row_offset,
                    uint64_t chunk_col_offset, uint64_t chunk_rows, uint64_t chunk_cols,
                    std::string &error);
    HeatmapData finish();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Remainder bins cover one extra source cell. Rendering must switch its
// texture scale at the same boundary used for aggregation and picking.
struct HeatmapAxisSplit {
    uint64_t source;
    uint64_t display;
};
HeatmapAxisSplit heatmap_axis_split(uint64_t source_count, uint64_t display_count);

struct HeatmapCellSample {
    bool valid = false;
    uint64_t source_row = 0;
    uint64_t source_col = 0;
    uint64_t display_row = 0;
    uint64_t display_col = 0;
    uint64_t source_row_begin = 0;
    uint64_t source_row_end = 0;
    uint64_t source_col_begin = 0;
    uint64_t source_col_end = 0;
    double value = 0.0;
    uint8_t flag = 0;
};

// Maps a logical (column, row) coordinate in original axis indices to the
// source cell and its display-grid bin / covered source range.
bool heatmap_sample_at(const HeatmapData &data, double col_coordinate, double row_coordinate,
                       HeatmapCellSample &out);

// Resolves automatic or manual color range. Returns false and fills `error`
// for an invalid manual range (non-finite or min >= max).
bool resolve_heatmap_color_range(const HeatmapData &data, const HeatmapViewState &state,
                                 double &out_min, double &out_max, std::string &error);

const char *heatmap_cell_flag_label(uint8_t flag);
std::string format_heatmap_duration(double milliseconds);

} // namespace h5b::viewer
