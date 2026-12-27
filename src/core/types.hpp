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

// True if the type or any nested member/element uses variable-length storage.
bool type_is_variable_size(const TypeInfo &type);

// True for fixed-size scalar/element types whose total byte size is static.
bool type_has_fixed_size(const TypeInfo &type);

// Logical size helpers using overflow-checked arithmetic.
bool checked_mul_u64(uint64_t a, uint64_t b, uint64_t &out);

} // namespace h5b::core
