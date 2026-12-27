#pragma once

#include "core/model.hpp"
#include "core/space.hpp"
#include "core/types.hpp"
#include "viewer/range_types.hpp"
#include "viewer/settings.hpp"

#include <cstdint>
#include <string>

namespace h5b::viewer {

enum class ContentPresentation { Property, Empty, Scalar, Text, NumericTable, StringTable };

// Describes how a dataset or attribute should be presented and which bounded
// read is needed to populate the view. All thresholds live in AppSettings.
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

ContentPlan plan_dataset_content(const core::DatasetInfo &info,
                                 const AppSettings &settings = default_settings());
ContentPlan plan_attribute_content(const core::AttributeInfo &info, bool explicit_detail,
                                   const AppSettings &settings = default_settings());
ContentPlan plan_attribute_content(const core::AttributeInfo &info, bool explicit_detail,
                                   bool allow_vlen_explicit,
                                   const AppSettings &settings = default_settings());

// Plan for the compact preview shown in the Group list and preview panel.
ContentPlan plan_dataset_preview(const core::DatasetInfo &info,
                                 const AppSettings &settings = default_settings());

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
    Compound,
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
                                 const AppSettings &config = default_settings());

} // namespace h5b::viewer
