#pragma once

#include "core/model.hpp"
#include "core/space.hpp"
#include "core/types.hpp"
#include "viewer/content.hpp"
#include "viewer/range_types.hpp"
#include "viewer/settings.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace h5b::viewer {

// Per-Dataset Array view state. Only Rank 1 Array Datasets paginate; Scalar
// Array Datasets have a single implicit record.
struct ArrayViewState {
    uint64_t page_size = 1000;
    uint64_t record_start = 0;
};

// Per-Attribute Array view state (explicit detail grant is remembered per
// object/attribute and cleared by refresh/cache invalidation).
struct ArrayAttributeViewState {
    bool explicit_detail = false;
};

struct ArrayPlan {
    core::ReadState state = core::ReadState::Success;
    std::string note;
    bool metadata_only = false;
    bool read_allowed = false;
    uint64_t total_records = 0;
    uint64_t record_start = 0;
    uint64_t record_count = 0;
    uint64_t values_per_element = 0;
    uint64_t expected_values = 0;
    uint64_t temporary_bytes = 0;
    uint64_t final_bytes = 0;
    uint64_t total_bytes = 0;
    core::DataSelection selection;
    core::ReadLimits limits;
};

ArrayViewState default_array_view_state(const AppSettings &settings = default_settings());

ArrayPlan plan_array_dataset(const core::DatasetInfo &info, const ArrayViewState &state,
                             const AppSettings &settings = default_settings());
ArrayPlan plan_array_attribute(const core::AttributeInfo &info, bool explicit_detail,
                               const AppSettings &settings = default_settings());

Paged1DNav array_record_nav(const core::SpaceInfo &space, const ArrayViewState &state);
uint64_t array_prev_start(const Paged1DNav &nav);
uint64_t array_next_start(const Paged1DNav &nav);
uint64_t array_last_start(const Paged1DNav &nav);

// Internal Viewer display constants (not global settings).
inline constexpr size_t kArrayCellInlineLimit = 8;
inline constexpr size_t kArrayCellPreviewElements = 4;
inline constexpr size_t kArrayDetailMaxValues = 256;
inline constexpr size_t kArrayDetailMax2DRows = 16;
inline constexpr size_t kArrayDetailMax2DCols = 16;

std::string array_shape_label(const core::TypeInfo &type);
// Element summary for table cells: small 1D arrays show full content, larger
// 1D arrays show a bounded preview + element count, 2D+ shows dimensions only.
std::string format_array_summary(const core::TypeInfo &type, const core::DataBuffer &buffer,
                                 size_t base_index);
// Complete untruncated array text for explicit copy/TSV (C order nested shape).
std::string format_array_full(const core::TypeInfo &type, const core::DataBuffer &buffer,
                              size_t base_index);
// Record/element detail text: 1D vector, 2D matrix rows, 3D+ dimensions plus a
// bounded first slice/summary.
std::string format_array_detail(const core::TypeInfo &type, const core::DataBuffer &buffer,
                                size_t base_index);

std::string array_cell_tsv(const core::TypeInfo &type, const core::DataBuffer &buffer,
                           size_t base_index);
std::string array_rows_tsv(const core::TypeInfo &type, const core::DataBuffer &buffer,
                           uint64_t first_index, uint64_t row_count);

ObjectPreview make_array_preview(const core::TypeInfo &type, const core::SpaceInfo &space,
                                 const core::DataRead &read,
                                 const AppSettings &config = default_settings());

} // namespace h5b::viewer
