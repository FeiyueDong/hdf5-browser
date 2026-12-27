#pragma once

#include "core/model.hpp"
#include "viewer/content.hpp"
#include "viewer/settings.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace h5b::viewer {

// Per-dataset presentation mode. Table is the H02/H03 table/range view;
// Curve is the H04 one-dimensional/matrix/ND curve view; Heatmap is the
// H04-2 matrix/slice heatmap view.
enum class DatasetViewMode { Table, Curve, Heatmap };

// Local per-view plot options. All numeric budgets come from AppSettings
// (PlotSettings/ResourceSettings) and are passed explicitly to planning.
struct PlotOptions {
    // Default off: draw original data without automatic downsampling.
    bool minmax_enabled = false;
};

// Curve viewing direction for Rank=2 matrices (state axes are authoritative
// for all ranks; this is a convenience helper for UI).
enum class PlotDirection { ByRow, ByColumn };

// Requested horizontal-axis range. For local ranges the half-open interval is
// [start, start + count), clamped to the horizontal axis length by planning.
struct PlotRangeRequest {
    bool full = true;
    uint64_t start = 0;
    uint64_t count = 0;
};

struct PlotViewState {
    PlotRangeRequest range;
    PlotOptions options;

    // Unified axis/series selection for Rank>=2 (ignored for Rank=1).
    int rank = 0;
    std::vector<uint64_t> shape;
    int x_axis = -1;      // horizontal axis (x coordinate)
    int series_axis = -1; // axis selecting curves (each row/column one series)
    std::vector<uint64_t> fixed; // fixed indices for dimensions not axes
    uint64_t series_start = 0;
    uint64_t series_count = 1;
};

// True for any readable numeric Simple dataset with rank>=1.
bool supports_plot_view(const core::DatasetInfo &info);

// Default axis/series layout:
// - Rank 1: single curve over dim 0;
// - Rank 2: draw rows (x=columns axis 1, series=rows axis 0), curve 0 only;
// - Rank 3+: last dimension = x, second-last = series, other fixed at 0.
PlotViewState default_plot_state(const core::DatasetInfo &info);

// Convenience UI/semantic helper for Rank=2: ByRow means each row is a curve
// (x=axis1, series=axis0); ByColumn means each column is a curve (x=axis0,
// series=axis1).
PlotDirection plot_direction_for(const PlotViewState &state, int rank);
void set_plot_direction(PlotViewState &state, int rank, PlotDirection direction);

// Changes x_axis/series_axis. Preserves valid fixed indices for dims that
// remain fixed, resets new fixed indices to 0, preserves the x range only when
// x_axis is unchanged, preserves series selection only when series_axis is
// unchanged; otherwise resets to full x range and one curve.
bool update_plot_axes(PlotViewState &state, const core::SpaceInfo &space, int new_x,
                      int new_series, std::string &error,
                      const AppSettings &settings = default_settings());

struct PlotSeriesPlan {
    uint64_t axis_index = 0; // original index along series_axis
    std::string label;
    uint64_t bucket_count = 0; // Min-Max buckets for this series (0 for raw)
};

// Result of validating a curve request (no HDF5 read is performed).
struct PlotPlan {
    core::ReadState state = core::ReadState::Success;
    std::string message;
    bool minmax = false;
    core::ValueKind kind = core::ValueKind::Float64;
    int rank = 0;
    int x_axis = -1;
    int series_axis = -1;
    std::vector<uint64_t> shape;
    std::vector<uint64_t> fixed;
    uint64_t dataset_total = 0;
    uint64_t source_start = 0; // x-axis range start
    uint64_t source_count = 0; // x-axis actual count
    uint64_t requested_count = 0;
    bool range_full = false;
    uint64_t series_total = 0;
    uint64_t series_start = 0;
    uint64_t series_count = 0; // actual selected curves
    uint64_t chunk_elements = 0; // x samples per read (0 = one read)
    uint64_t plot_budget = 0;    // total output point budget (0 unlimited)
    uint64_t total_source_elements = 0;
    std::vector<PlotSeriesPlan> series_plans;
};

PlotPlan plan_plot_data(const core::DatasetInfo &info, const PlotViewState &state,
                        const AppSettings &settings = default_settings());

// Signature for local UI state only (does not include global budgets; the
// Document cache key additionally includes settings_signature).
std::string plot_state_signature(const PlotViewState &state);

enum class PlotPointFlag : uint8_t { Finite = 0, NaN = 1, PosInf = 2, NegInf = 3 };

// One extracted curve. x/y are plotting copies; source_indices retains exact
// original horizontal-axis logical indices. Non-finite y values are stored as
// NaN in `y` so the browser splits finite runs instead of connecting gaps;
// point_flags keeps the original value category.
struct PlotSeries {
    std::string label;
    uint64_t axis_index = 0;
    std::vector<double> x;
    std::vector<double> y;
    std::vector<uint64_t> source_indices;
    std::vector<uint8_t> point_flags;
    bool x_precision_lossy = false;
    bool y_precision_lossy = false;
    uint64_t finite_count = 0;
    uint64_t nan_count = 0;
    uint64_t pos_inf_count = 0;
    uint64_t neg_inf_count = 0;
    uint64_t elements_scanned = 0;

    size_t point_count() const { return x.size(); }
    uint64_t approximate_bytes() const;
};

// Unified multi-curve plotting data. Rank=1 is represented as one series.
struct PlotData {
    core::ReadState state = core::ReadState::Success;
    std::string message;
    bool minmax = false;
    core::ValueKind kind = core::ValueKind::Float64;
    int rank = 0;
    int x_axis = -1;
    int series_axis = -1;
    std::vector<uint64_t> shape;
    std::vector<uint64_t> fixed;
    uint64_t source_start = 0;
    uint64_t source_count = 0;
    bool range_full = false;
    uint64_t series_total = 0;
    uint64_t series_start = 0;
    uint64_t series_count = 0;
    std::vector<PlotSeries> series;
    // Aggregate counts across all selected series.
    bool x_precision_lossy = false;
    bool y_precision_lossy = false;
    uint64_t finite_count = 0;
    uint64_t nan_count = 0;
    uint64_t pos_inf_count = 0;
    uint64_t neg_inf_count = 0;
    uint64_t elements_scanned = 0;
    uint64_t read_chunks = 0;
    uint64_t read_executions = 0;
    uint64_t plot_budget = 0;
    double read_ms = 0.0;
    double process_ms = 0.0;
    double total_ms = 0.0;

    size_t point_count() const;
    uint64_t approximate_bytes() const;
};

// Streaming builder used by Document: chunks contain the selected rectangle
// (x chunk × selected series) in original HDF5 dimension order. The builder
// extracts each series in x order and applies Raw or per-series Min-Max.
class PlotDataBuilder {
public:
    PlotDataBuilder(const PlotPlan &plan, core::ValueKind kind);
    ~PlotDataBuilder();
    PlotDataBuilder(PlotDataBuilder &&) noexcept;
    PlotDataBuilder &operator=(PlotDataBuilder &&) noexcept;
    PlotDataBuilder(const PlotDataBuilder &) = delete;
    PlotDataBuilder &operator=(const PlotDataBuilder &) = delete;

    // `chunk_x_count` is the number of x-axis samples in this chunk; all
    // selected series are present in the same rectangular chunk. Subsequent
    // calls must cover consecutive x chunks from the start of the range.
    bool feed_chunk(const core::DataBuffer &chunk, uint64_t chunk_x_count,
                    std::string &error);
    PlotData finish();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct PlotBounds {
    double x_min = 0.0;
    double x_max = 1.0;
    double y_min = 0.0;
    double y_max = 1.0;
    bool has_finite_y = false;
};

PlotBounds plot_bounds(const PlotData &data);
const char *plot_point_flag_label(uint8_t flag);
std::string format_plot_duration(double milliseconds);

} // namespace h5b::viewer
