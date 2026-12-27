#pragma once

#include "core/model.hpp"
#include "core/space.hpp"
#include "core/types.hpp"

#include <cstdint>
#include <string>

namespace h5b::viewer {

std::string type_name_short(const core::TypeInfo &type);
std::string type_class_label(core::TypeClass cls);
std::string byte_order_label(core::ByteOrder order);
std::string string_pad_label(core::StringPad pad);
std::string string_cset_label(core::StringCset cset);
std::string int_sign_label(core::IntSign sign);
std::string layout_label(core::DatasetLayout layout);
std::string link_kind_label(core::LinkKind kind);
std::string object_kind_label(core::ObjectKind kind);
std::string read_state_label(core::ReadState state);
// Stable full type signature (class, sizes, metadata, Enum members, Array dims,
// super types and Compound member names/offsets/order) used by read caches.
std::string type_signature(const core::TypeInfo &type);

std::string format_int64(int64_t value);
std::string format_uint64(uint64_t value);
std::string format_float32_roundtrip(float value);
std::string format_float64_roundtrip(double value);
std::string format_float32_compact(float value, int significant_digits = 6);
std::string format_float64_compact(double value, int significant_digits = 6);

// Full round-trip text of one numeric element. For String buffers this returns
// an empty string (use decode_string on the raw element instead).
std::string format_numeric_value(const core::DataBuffer &buffer, size_t index, bool compact = false);

// Type-aware formatting for one materialized value. Integer/Float delegate to
// format_numeric_value; Enum matches the underlying integer (exactly, without
// double conversion) against the member table and returns "Name (value)" or
// "未定义 (value)". String buffers return an empty string (use decode_string).
std::string format_value(const core::TypeInfo &type, const core::DataBuffer &buffer, size_t index,
                         bool compact = false);

// Compact human-readable byte count, e.g. "16.6 KiB".
std::string format_byte_size(uint64_t bytes);
// Digits with thousands separators, e.g. "1,234,567".
std::string format_count(uint64_t value);

// Decodes enum member raw bytes (stored in file byte order) using the base
// integer type. Returns hex bytes if it cannot be decoded.
std::string enum_member_value_text(const core::EnumMember &member, const core::TypeInfo &base_type);

} // namespace h5b::viewer
