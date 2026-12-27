#pragma once

#include <hdf5.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace h5b::core {

enum class TypeClass {
    Integer,
    Float,
    String,
    Bitfield,
    Opaque,
    Compound,
    Reference,
    Enum,
    Vlen,
    Array,
    Time,
    Complex,
    Unknown,
};

enum class ByteOrder { Little, Big, Vax, Mixed, None, Unknown };
enum class StringPad { NullTerm, NullPad, SpacePad, Unknown };
enum class StringCset { Ascii, Utf8, Other, Unknown };
enum class IntSign { Signed, Unsigned, None, Unknown };

struct TypeInfo;

struct EnumMember {
    std::string name;
    std::vector<uint8_t> raw_value;
};

struct TypeMember {
    std::string name;
    size_t offset = 0;
    std::shared_ptr<TypeInfo> type;
};

struct TypeInfo {
    TypeClass type_class = TypeClass::Unknown;
    int raw_class = -1;
    size_t size = 0;
    bool size_known = false;
    bool variable_length = false;
    IntSign sign = IntSign::Unknown;
    ByteOrder order = ByteOrder::Unknown;
    size_t precision = 0;
    size_t bit_offset = 0;
    StringPad str_pad = StringPad::Unknown;
    StringCset cset = StringCset::Unknown;
    std::string opaque_tag;
    bool opaque_tag_known = false;
    std::vector<EnumMember> enum_members;
    std::vector<TypeMember> members;
    std::shared_ptr<TypeInfo> super; // array element, vlen element, enum base
    std::vector<uint64_t> array_dims;
    bool truncated = false; // recursion depth limit reached while describing
};

// Builds a value description for a borrowed HDF5 datatype identifier. Never
// closes `type_id`; member/base type identifiers are managed internally.
TypeInfo describe_type_id(hid_t type_id);

// Top-level value kinds this round can materialize into a DataBuffer.
enum class ValueKind { Int64, UInt64, Float32, Float64, String };

// Returns the value kind if the type is one of the supported standard integer,
// floating point or (fixed/variable-length) string types. An Enum is supported
// when its base (super) type is a supported standard integer; it maps to the
// base integer's Int64 or UInt64 value kind without introducing a separate
// ValueKind::Enum. Non-standard precision, other byte orders, other string
// character sets and all complex container classes return nullopt.
std::optional<ValueKind> supported_value_kind(const TypeInfo &type);

// Returns the storage base type used to materialize and format a supported
// value: for Enum this is its base integer type (TypeInfo.super), otherwise the
// type itself. Returns null for an Enum without a valid base type.
const TypeInfo *value_base_type(const TypeInfo &type);

// H04-5 Array (H5T_ARRAY) layout/support analysis. Array content is stored as
// a flat sequence of the element (super) type values in C order (last
// dimension varies fastest); the external HDF5 Dataspace remains separate.
struct ArraySupport {
    bool readable = false;
    ValueKind kind = ValueKind::Int64; // materialized DataBuffer base kind
    bool special_decode = false;       // Enum formatting or fixed-string decode
    bool is_string = false;            // fixed-length String element
    uint64_t values_per_element = 0;   // product(array_dims)
    uint64_t memory_element_size = 0;  // bytes per base element in memory type
    uint64_t memory_size = 0;          // values_per_element * memory_element_size
    uint64_t result_slot_size = 0;     // bytes per flattened base value in DataBuffer
    uint64_t result_size = 0;          // values_per_element * result_slot_size
    uint64_t string_element_size = 0;  // fixed string width (0 otherwise)
    std::string reason;                // concrete unsupported reason when !readable
};

// Validates an Array TypeInfo (non-truncated, known super type, ndims > 0,
// positive dims, product overflow and total size consistency). When valid,
// `values_per_element` receives product(array_dims).
bool validate_array_layout(const TypeInfo &type, uint64_t &values_per_element,
                           std::string *reason = nullptr);
bool array_values_per_element(const TypeInfo &type, uint64_t &out);
// Checked byte offset of one flattened Array element within the Array value.
bool array_element_byte_offset(const TypeInfo &type, uint64_t value_index, uint64_t &out);
// Array -> product(array_dims), non-array scalar types -> 1; returns false for
// an invalid/truncated Array.
bool type_values_per_record(const TypeInfo &type, uint64_t &out);
// Flat index in a flattened per-record DataBuffer: record * values_per_record
// + value_index (scalar fields require value_index == 0). Checked arithmetic.
bool value_flat_index(const TypeInfo &type, uint64_t record_index, uint64_t value_index,
                      uint64_t &out);
// Result-buffer slot budget for one fixed string slot (raw bytes + std::string
// object overhead) used by Array/String budget calculations.
uint64_t string_result_slot_bytes(uint64_t fixed_size);

// First-version Array element type support analysis. Reused for standalone
// Array Dataset/Attribute reads and Compound Array members.
ArraySupport analyze_array_type(const TypeInfo &type);

// Top-level Compound member support analysis. Compound itself is never a
// supported_value_kind(); members are analyzed individually so unsupported
// members can be kept in the complete type description while other selected
// members remain readable.
struct CompoundMemberSupport {
    bool readable = false;
    ValueKind kind = ValueKind::Int64; // materialized DataBuffer kind
    bool special_decode = false;       // Enum formatting or fixed-string decode
    bool is_array = false;             // Array member (flattened base values)
    uint64_t values_per_record = 1;    // 1 for scalar members, product(dims) for Array
    uint64_t memory_element_size = 0;  // bytes per base element in memory type
    size_t memory_size = 0;            // bytes in the memory Compound member type
    size_t result_size = 0;            // bytes in the distributed DataBuffer
    std::string reason;                // concrete unsupported reason when !readable
};

CompoundMemberSupport analyze_compound_member(const TypeInfo &member_type);

// Checked layout/budget estimate for one Compound read:
//   record_size     = sum(member memory sizes)
//   temporary_bytes = record_count * record_size
//   final_bytes     = record_count * sum(member result sizes)
//   total_bytes     = temporary_bytes + final_bytes
// Returns false on any overflow without producing partial values.
struct CompoundMemoryLayout {
    uint64_t record_size = 0;
    uint64_t temporary_bytes = 0;
    uint64_t final_bytes = 0;
    uint64_t total_bytes = 0;
};
bool compute_compound_memory_layout(const std::vector<size_t> &memory_sizes,
                                    const std::vector<size_t> &result_sizes,
                                    uint64_t record_count, CompoundMemoryLayout &out);

// True if the type or any nested member/element uses variable-length storage.
bool type_is_variable_size(const TypeInfo &type);

// True for fixed-size scalar/element types whose total byte size is static.
bool type_has_fixed_size(const TypeInfo &type);

// Logical size helpers using overflow-checked arithmetic.
bool checked_mul_u64(uint64_t a, uint64_t b, uint64_t &out);
bool checked_add_u64(uint64_t a, uint64_t b, uint64_t &out);

} // namespace h5b::core
