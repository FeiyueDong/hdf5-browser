#pragma once

#include <cstdint>
#include <vector>

namespace h5b::viewer {

enum class RangeViewKind { None, Page1D, Matrix2D, SliceND };

// Interactive range state for numeric Dataset views. All ranges are half-open
// [start, start + count) in the original HDF5 dataspace dimension order.
struct RangeViewState {
    RangeViewKind kind = RangeViewKind::None;

    // 1D paged view.
    uint64_t page_size = 1000;
    uint64_t start = 0;

    // 2D matrix window / ND slice axis ranges.
    uint64_t row_start = 0; // Y axis (rows)
    uint64_t col_start = 0; // X axis (columns)
    uint64_t row_count = 100;
    uint64_t col_count = 50;

    // ND slice dimension mapping. Display rows use y_axis, display columns use
    // x_axis; all other dimensions use fixed[i] with count 1.
    int rank = 0;
    std::vector<uint64_t> shape;
    int x_axis = -1;
    int y_axis = -1;
    std::vector<uint64_t> fixed;
};

// Resolved display window info (after clamping window sizes to dataset edges).
struct RangeWindowInfo {
    uint64_t row_start = 0;
    uint64_t row_count = 0;
    uint64_t col_start = 0;
    uint64_t col_count = 0;
    uint64_t total_rows = 0;
    uint64_t total_cols = 0;
    int rank = 0;
    int x_axis = -1;
    int y_axis = -1;
    bool is_slice = false;
    std::vector<uint64_t> shape;
};

struct Paged1DNav {
    uint64_t total = 0;
    uint64_t page_size = 0;
    uint64_t start = 0;
    uint64_t count = 0;      // actual elements in this page (clamped to total)
    uint64_t page_index = 0; // 0-based page containing `start`
    uint64_t page_count = 0; // 0 for an empty dataset
    bool can_prev = false;
    bool can_next = false;
};

struct AxisWindowNav {
    uint64_t total = 0;
    uint64_t start = 0;
    uint64_t step = 0;
    bool can_prev = false;
    bool can_next = false;
    uint64_t prev_start = 0;
    uint64_t next_start = 0;
};

} // namespace h5b::viewer
