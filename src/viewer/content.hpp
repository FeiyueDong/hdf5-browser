#pragma once

#include "core/model.hpp"
#include "core/space.hpp"
#include "core/types.hpp"
#include "viewer/range_types.hpp"

#include <cstdint>
#include <string>

namespace h5b::viewer {

struct BudgetConfig {
    // List / preview column budgets.
    size_t list_text_chars = 128;
    size_t list_array_string_chars = 32;
    size_t list_elements = 8;
    size_t list_read_bytes = 64 * 1024;
    size_t list_vlen_alloc_bytes = 64 * 1024;

    // Main dataset viewer budgets.
    size_t main_1d_elements = 1024; // legacy H02 preview/attribute helper value
    size_t main_matrix_rows = 64;
    size_t main_matrix_cols = 32;
    size_t main_matrix_elements = 2048;
    size_t main_string_elements = 1024;
    size_t main_vlen_string_elements = 64;
    size_t main_read_bytes = 1 << 20;
    size_t main_vlen_alloc_bytes = 1 << 20;

    // H03 range viewer budgets/defaults (all numeric dataset reads).
    size_t page_1d_default_elements = 1000;
    size_t matrix_default_rows = 100;
    size_t matrix_default_cols = 50;
    size_t range_max_elements = 8192; // single window/read element budget
    size_t range_max_cols = 256;      // protects the GUI table from huge column counts

    // Attribute budgets.
    size_t attr_preview_elements = 8;
    size_t attr_preview_bytes = 64 * 1024;
    size_t attr_explicit_elements = 2048;
    size_t attr_explicit_bytes = 1 << 20;
    size_t attr_explicit_vlen_elements = 64;

    // Per-frame automatic preview budgets.
    int auto_preview_objects_per_frame = 4;
    uint64_t auto_preview_bytes_per_frame = 256 * 1024;
    int auto_attribute_reads_per_frame = 8;
    uint64_t auto_attribute_bytes_per_frame = 128 * 1024;

    size_t json_format_max_bytes = 512 * 1024;
};

const BudgetConfig &budgets();

enum class ContentPresentation { Property, Empty, Scalar, Text, NumericTable, StringTable };

// Describes how a dataset or attribute should be presented and which bounded
// read is needed to populate the view. All thresholds live in BudgetConfig.
struct ContentPlan {
    ContentPresentation presentation = ContentPresentation::Property;
    core::ReadState pre_state = core::ReadState::Success;
    std::string note;
    core::DataSelection selection;
    core::ReadLimits limits;
    bool read_allowed = true;
    bool requires_explicit = false;
    bool selection_is_partial = false;
    uint64_t expected_elements = 0;
    // H03 range browsing info (None for scalar/strings/attributes/property).
    RangeViewKind range_kind = RangeViewKind::None;
    RangeWindowInfo window;
};

ContentPlan plan_dataset_content(const core::DatasetInfo &info);
ContentPlan plan_attribute_content(const core::AttributeInfo &info, bool explicit_detail);
ContentPlan plan_attribute_content(const core::AttributeInfo &info, bool explicit_detail,
                                   bool allow_vlen_explicit);

// Plan for the compact preview shown in the Group list and preview panel.
ContentPlan plan_dataset_preview(const core::DatasetInfo &info);

// Builds the bounded rectangular prefix selection used by list previews.
core::DataSelection prefix_selection(const core::SpaceInfo &space, uint64_t budget_elements);

enum class PreviewKind {
    Pending,
    Group,
    NamedType,
    Scalar,
    Text,
    NumericArray,
    StringArray,
    Empty,
    Link,
    Blocked,
    Unsupported,
    OverBudget,
    NeedsExplicit,
    Error,
};

struct ObjectPreview {
    PreviewKind kind = PreviewKind::Pending;
    std::string text;
    std::string detail;
    bool truncated = false;
    bool has_full_value = false;
    std::string full_value; // full-precision / full-text value for copy when available
    bool is_error = false;
    bool has_value_for_copy = false;
};

ObjectPreview make_pending_preview();
ObjectPreview make_state_preview(PreviewKind kind, std::string text, std::string detail,
                                 bool is_error);
ObjectPreview make_state_preview(core::ReadState state, const std::string &message);
ObjectPreview make_value_preview(const core::TypeInfo &type, const core::SpaceInfo &space,
                                 const core::DataRead &read,
                                 const BudgetConfig &config = budgets());

} // namespace h5b::viewer
