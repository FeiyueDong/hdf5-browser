#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace h5b::viewer {

// Unified budget convention: 0 means unlimited. This helper is used by all
// budget checks (Viewer, Document and Core read limits) so 0 is never treated
// as a zero-element/zero-byte limit.
inline bool budget_exceeded(uint64_t actual, uint64_t limit) {
    return limit != 0 && actual > limit;
}

struct DisplaySettings {
    // Default view windows (finite, meaningful defaults, not upper limits).
    uint64_t page_1d_default_elements = 1000;
    uint64_t matrix_default_rows = 100;
    uint64_t matrix_default_cols = 50;
    uint64_t plot_local_default_count = 10000;

    // Preview text compaction.
    uint64_t list_text_chars = 128;
    uint64_t list_array_string_chars = 32;
};

struct PlotSettings {
    // 0 = unlimited. Logical display/plot point limits default unlimited.
    uint64_t max_raw_points = 0;      // per curve raw point limit
    uint64_t minmax_target_points = 20000; // total Min-Max target across curves (0 unlimited)
    uint64_t max_curves = 0;          // total curve count limit (0 unlimited)
    uint64_t max_total_points = 0;    // total plotted points across curves (0 unlimited)
    uint64_t plot_cache_entries = 24;
    uint64_t plot_cache_bytes = 16ull * 1024 * 1024;
    uint64_t heatmap_max_rows = 512;  // display grid upper bound (0 unlimited)
    uint64_t heatmap_max_cols = 512;
};

struct ResourceSettings {
    // Single read budget and view constraints (0 = unlimited).
    uint64_t max_read_elements = 8192;
    uint64_t max_read_bytes = 1ull << 20;
    uint64_t max_view_cols = 0;
    uint64_t max_vlen_alloc_bytes = 1ull << 20;

    // Preview read budgets.
    uint64_t list_elements = 8;
    uint64_t list_read_bytes = 64 * 1024;
    uint64_t list_vlen_alloc_bytes = 64 * 1024;
    uint64_t string_preview_elements = 1024;
    uint64_t vlen_string_preview_elements = 64;
    uint64_t string_preview_rows = 64;
    uint64_t string_preview_cols = 32;

    // Attribute budgets.
    uint64_t attr_preview_elements = 8;
    uint64_t attr_preview_bytes = 64 * 1024;
    uint64_t attr_explicit_elements = 2048;
    uint64_t attr_explicit_bytes = 1ull << 20;
    uint64_t attr_explicit_vlen_elements = 64;

    // Cache capacities (0 = unlimited).
    uint64_t read_cache_entries = 128;
    uint64_t read_cache_bytes = 24ull * 1024 * 1024;
    uint64_t view_state_cache_entries = 64;
    uint64_t listing_cache_entries = 48;
    uint64_t preview_cache_entries = 2048;
    uint64_t attribute_preview_cache_entries = 4096;

    // Automatic preview budgets (0 = unlimited).
    uint64_t auto_preview_objects_per_frame = 4;
    uint64_t auto_preview_bytes_per_frame = 256 * 1024;
    uint64_t auto_attribute_reads_per_frame = 8;
    uint64_t auto_attribute_bytes_per_frame = 128 * 1024;
    uint64_t json_format_max_bytes = 512 * 1024;
};

struct AppSettings {
    DisplaySettings display;
    PlotSettings plot;
    ResourceSettings resource;
};

// Immutable defaults; callers should pass an AppSettings explicitly rather
// than mutating a global configuration.
const AppSettings &default_settings();

// Replaces invalid values with defaults, optionally recording warnings.
AppSettings normalize_settings(const AppSettings &input, std::vector<std::string> *warnings = nullptr);

// Stable signature covering every field that can affect cache/plan results.
std::string settings_signature(const AppSettings &settings);

} // namespace h5b::viewer
