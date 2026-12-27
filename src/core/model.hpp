#pragma once

#include "core/space.hpp"
#include "core/types.hpp"

#include <hdf5.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace h5b::core {

enum class ObjectKind { Group, Dataset, NamedDatatype, Other, Unresolved };

enum class LinkKind { Hard, Soft, External, UserDefined, Unknown };

struct ObjectIdentity {
    H5O_token_t token{};
    bool valid = false;
};

enum class DatasetLayout { Compact, Contiguous, Chunked, Virtual, Unknown };

struct FilterInfo {
    uint32_t id = 0;
    std::string name;
    bool builtin = false;
    unsigned flags = 0;
};

struct DatasetInfo {
    TypeInfo type;
    SpaceInfo space;
    DatasetLayout layout = DatasetLayout::Unknown;
    std::vector<uint64_t> chunk_dims;
    std::vector<FilterInfo> filters;
    bool has_external_storage = false;
    int external_file_count = 0;
    bool is_virtual = false;
    uint64_t virtual_source_count = 0;
    bool storage_size_known = false;
    uint64_t storage_size_bytes = 0;
    bool logical_size_known = false;
    uint64_t logical_size_bytes = 0;
    // Access policy: objects whose read would touch other files or unknown
    // filters are described but never read in this round.
    bool content_read_blocked = false;
    std::string content_block_reason;
};

struct ObjectEntry {
    std::string name;
    std::string path;
    LinkKind link_kind = LinkKind::Hard;
    bool link_user_defined = false;
    std::string link_target;
    bool resolved = false;
    std::string link_error; // link resolution issue (dangling, cycle, external...)
    ObjectKind kind = ObjectKind::Unresolved;
    ObjectIdentity identity;
    bool cycle = false; // group points to an ancestor group of this access path
    uint64_t num_attrs = 0;
    std::shared_ptr<DatasetInfo> dataset;
    std::shared_ptr<TypeInfo> named_type;
};

struct GroupListing {
    std::string path;
    ObjectIdentity identity;
    uint64_t num_attrs = 0;
    std::vector<ObjectEntry> entries;
    // Group identities along the resolved access path (root..this group).
    std::vector<ObjectIdentity> group_prefix_identities;
};

struct ObjectDescription {
    std::string path;
    ObjectKind kind = ObjectKind::Unresolved;
    ObjectIdentity identity;
    uint64_t num_attrs = 0;
    LinkKind incoming_link_kind = LinkKind::Hard;
    std::string incoming_link_target;
    std::shared_ptr<DatasetInfo> dataset;
    std::shared_ptr<TypeInfo> named_type;
};

// Data selection. For scalar / Null dataspaces start and count are empty.
// For Simple dataspaces both vectors have rank entries.
struct DataSelection {
    std::vector<uint64_t> start;
    std::vector<uint64_t> count;

    bool empty() const { return start.empty() && count.empty(); }
};

DataSelection full_selection(const SpaceInfo &space);

// Returns false on overflow or invalid selection. Element count of the
// selection is written to `count` when non-null.
bool selection_element_count(const DataSelection &selection, uint64_t &count);

struct DataBuffer {
    ValueKind kind = ValueKind::Int64;
    std::vector<int64_t> i64;
    std::vector<uint64_t> u64;
    std::vector<float> f32;
    std::vector<double> f64;
    std::vector<std::string> strings; // raw string bytes (fixed strings keep padding)
    bool scalar = false;
    std::vector<uint64_t> selection_dims; // empty for scalar

    size_t size() const;
    void clear();
    uint64_t approximate_bytes() const;
};

enum class ReadState {
    Success,
    Empty,
    Blocked,
    Unsupported,
    OverBudget,
    InvalidRange,
    Error,
    NeedsExplicit,
};

struct ReadLimits {
    uint64_t max_elements = 2048;
    uint64_t max_bytes = 1u << 20;
    uint64_t max_vlen_alloc_bytes = 1u << 20;
    bool allow_vlen = true;           // for attributes: bounded vlen allowed?
    bool allow_unbounded_vlen = false; // attributes: explicit read without allocator bound
};

struct DataRead {
    ReadState state = ReadState::Error;
    std::string message;
    DataBuffer data;
    std::vector<uint64_t> selection_start;
    std::vector<uint64_t> selection_count;
    bool selection_is_full = true;
    uint64_t total_elements = 0;
    bool scalar_space = false;

    static DataRead failure(ReadState state, std::string message);
};

// Compound read selection. For a rank-1 Dataset, [start, start + count) is a
// half-open record range; a scalar Dataset accepts start == 0 and count 0/1.
// Attribute reads always read the whole attribute value (start must be 0 and
// count is ignored when 0, otherwise it must equal the element count). An empty
// `fields` vector is a valid empty selection that performs no HDF5 read.
struct CompoundSelection {
    uint64_t start = 0;
    uint64_t count = 0;
    std::vector<std::string> fields;
};

struct CompoundFieldBuffer {
    std::string name;
    TypeInfo type;
    DataBuffer data;
};

struct CompoundRead {
    ReadState state = ReadState::Error;
    std::string message;
    uint64_t total_records = 0;
    uint64_t start = 0;
    uint64_t count = 0;
    bool scalar_space = false;
    std::vector<CompoundFieldBuffer> fields;

    static CompoundRead failure(ReadState state, std::string message);
};

struct AttributeInfo {
    std::string name;
    TypeInfo type;
    SpaceInfo space;
    bool storage_size_known = false;
    uint64_t storage_size_bytes = 0;
    bool logical_size_known = false;
    uint64_t logical_size_bytes = 0;
};

struct AttributeList {
    std::string path;
    ObjectKind owner_kind = ObjectKind::Unresolved;
    std::vector<AttributeInfo> attributes;
};

} // namespace h5b::core
