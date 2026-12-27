#pragma once

#include "core/model.hpp"
#include "core/types.hpp"
#include "viewer/content.hpp"
#include "viewer/range_types.hpp"
#include "viewer/settings.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace h5b::viewer {

// User intent for a Compound view. `fields` is the selected field set in
// display order (also the read field set in this round: F_read == F_display).
// It never stores materialized data; reads are cached separately in Document.
struct CompoundViewState {
    uint64_t page_size = 1000;
    uint64_t record_start = 0;
    std::vector<std::string> fields;
};

struct CompoundPlan {
    core::ReadState state = core::ReadState::Success;
    std::string note;
    bool record_view_supported = false;
    bool metadata_only = false;
    bool read_allowed = false;
    bool empty_selection = false;
    uint64_t total_records = 0;
    uint64_t start = 0;
    uint64_t count = 0;
    uint64_t record_size = 0;
    uint64_t temporary_bytes = 0;
    uint64_t final_bytes = 0;
    uint64_t total_bytes = 0;
    std::vector<std::string> fields;
    core::ReadLimits limits;
};

std::vector<std::string> compound_default_fields(const core::TypeInfo &type);
bool compound_field_is_supported(const core::TypeInfo &type, const std::string &name,
                                 std::string *reason = nullptr);
bool validate_compound_fields(const core::TypeInfo &type, const std::vector<std::string> &fields,
                              std::string &error);

CompoundViewState default_compound_view_state(const core::TypeInfo &type,
                                              const AppSettings &settings = default_settings());
bool set_compound_field_selected(const core::TypeInfo &type, CompoundViewState &state,
                                 const std::string &name, bool selected, std::string &error);
void compound_select_all(const core::TypeInfo &type, CompoundViewState &state);
void compound_clear_fields(CompoundViewState &state);
void compound_reset_fields(const core::TypeInfo &type, CompoundViewState &state);
bool move_compound_field(CompoundViewState &state, size_t index, int delta);

// Stable canonical field-set representation for read cache keys. Different
// display order of the same field set produces the same key.
std::string canonical_compound_fields(const std::vector<std::string> &fields);
// Stable type/version signature covering nested structure and member metadata.
std::string compound_type_signature(const core::TypeInfo &type);

CompoundPlan plan_compound_dataset(const core::DatasetInfo &info, const CompoundViewState &state,
                                   const AppSettings &settings = default_settings());
CompoundPlan plan_compound_attribute(const core::AttributeInfo &info,
                                     const CompoundViewState &state, bool explicit_detail,
                                     const AppSettings &settings = default_settings());

Paged1DNav compound_record_nav(const core::SpaceInfo &space, const CompoundViewState &state);
uint64_t compound_prev_start(const Paged1DNav &nav);
uint64_t compound_next_start(const Paged1DNav &nav);
uint64_t compound_last_start(const Paged1DNav &nav);

// Type-aware formatting shared by the table, record detail, copy and tests.
std::string compound_cell_display(const core::TypeInfo &type, const core::DataBuffer &buffer,
                                  size_t index);
// Record detail display: Array fields show the bounded vector/matrix/slice
// detail; scalar fields reuse compound_cell_display.
std::string compound_cell_detail(const core::TypeInfo &type, const core::DataBuffer &buffer,
                                 size_t index);
// Full untruncated cell value used for copy/TSV (Array fields flatten all base
// values in C order; scalar fields keep existing type-aware semantics).
std::string compound_cell_value(const core::TypeInfo &type, const core::DataBuffer &buffer,
                                size_t index);
// Escapes tabs, CR/LF, NUL and quotes/backslashes; wraps in double quotes only
// when escaping is needed. The underlying HDF5 value is never modified.
std::string escape_tsv_cell(std::string_view text);
std::string compound_cell_tsv(const core::TypeInfo &type, const core::DataBuffer &buffer,
                              size_t index);
std::string compound_rows_tsv(const core::CompoundRead &read,
                              const std::vector<std::string> &display_fields,
                              uint64_t first_record_index);

ObjectPreview make_compound_preview(const core::TypeInfo &type, const core::SpaceInfo &space,
                                    const core::CompoundRead &read,
                                    const AppSettings &config = default_settings());

} // namespace h5b::viewer
