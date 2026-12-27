#pragma once

#include "core/model.hpp"
#include "viewer/content.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace h5b::viewer {

// Per-dataset presentation mode. Table is the H02/H03 table/range view;
// Curve is the H04-1 one-dimensional numeric curve view.
enum class DatasetViewMode { Table, Curve };

// Plot budgets are independent of Document read budgets. Read budgets still
// come from BudgetConfig and are applied per scanned chunk.
struct PlotOptions {
    // Default off: draw original data without automatic downsampling.
    bool minmax_enabled = false;
    // Upper bound for points emitted by Min-Max Envelope mode.
    uint64_t max_plot_points = 20000;
    // Upper bound for raw direct plotting; exceeding this is reported as
    // OverBudget instead of silently truncating the curve.
    uint64_t max_raw_points = 200000;
    // 0 = derive from BudgetConfig; explicit values are capped by read budget.
    uint64_t scan_chunk_elements = 0;
};

// Requested curve range. For local ranges the half-open interval is
// [start, start + count), clamped to the dataset length by plotting.
struct PlotRangeRequest {
    bool full = true;
    uint64_t start = 0;
    uint64_t count = 0;
};

struct PlotViewState {
    PlotRangeRequest range;
    PlotOptions options;
};

// True for Rank=1 readable numeric standard integer/float datasets.
bool supports_plot_view(const core::DatasetInfo &info);

// Result of validating a curve view request (no HDF5 read is performed).
struct PlotPlan {
    core::ReadState state = core::ReadState::Success;
    std::string message;
    bool minmax = false;
    core::ValueKind kind = core::ValueKind::Float64;
    uint64_t dataset_total = 0;
    uint64_t source_start = 0;
    uint64_t source_count = 0;
    uint64_t requested_count = 0;
    bool range_full = false;
    uint64_t bucket_count = 0;
    uint64_t chunk_elements = 0;
    uint64_t plot_budget = 0;
};

PlotPlan plan_plot_data(const core::DatasetInfo &info, const PlotViewState &state);

// Stable signature for plot request caching / UI state keys.
std::string plot_state_signature(const PlotViewState &state);

enum class PlotPointFlag : uint8_t { Finite = 0, NaN = 1, PosInf = 2, NegInf = 3 };

// Prepared curve data. x/y are copies for ImPlot; original Dataset buffers and
// the Document read cache are never modified. Non-finite y values are stored
// as NaN in `y` so the browser splits finite runs into separate line segments
// instead of connecting across missing/non-finite samples. `point_flags` keeps
// the original category (NaN / +Inf / -Inf) for display.
struct PlotData {
    core::ReadState state = core::ReadState::Success;
    std::string message;
    bool minmax = false;
    core::ValueKind kind = core::ValueKind::Float64;
    uint64_t source_start = 0;
    uint64_t source_count = 0;
    bool range_full = false;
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
    uint64_t read_chunks = 0;
    uint64_t read_executions = 0;
    uint64_t plot_budget = 0;
    double read_ms = 0.0;
    double process_ms = 0.0;
    double total_ms = 0.0;

    size_t point_count() const { return x.size(); }
    uint64_t approximate_bytes() const;
};

// Streaming builder used by Document: chunks come from the existing bounded
// read interface, so full/large datasets are never loaded at once. Raw mode
// copies bounded raw points; Min-Max mode updates per-bucket extrema and
// emits at most 2 points per bucket (<= max_plot_points).
class PlotDataBuilder {
public:
    PlotDataBuilder(const PlotPlan &plan, core::ValueKind kind);
    ~PlotDataBuilder();
    PlotDataBuilder(PlotDataBuilder &&) noexcept;
    PlotDataBuilder &operator=(PlotDataBuilder &&) noexcept;
    PlotDataBuilder(const PlotDataBuilder &) = delete;
    PlotDataBuilder &operator=(const PlotDataBuilder &) = delete;

    bool feed(const core::DataBuffer &chunk, std::string &error);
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
