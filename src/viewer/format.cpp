#include "viewer/format.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>

namespace h5b::viewer {
namespace {

std::string to_chars_exact(double value) {
    char buffer[128];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (ec == std::errc()) return std::string(buffer, end);
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

std::string to_chars_exact(float value) {
    char buffer[128];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (ec == std::errc()) return std::string(buffer, end);
    std::snprintf(buffer, sizeof(buffer), "%.9g", static_cast<double>(value));
    return buffer;
}

std::string to_chars_compact(double value, int significant) {
    char buffer[128];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                         std::chars_format::general, significant);
    if (ec == std::errc()) return std::string(buffer, end);
    std::snprintf(buffer, sizeof(buffer), "%.*g", significant, value);
    return buffer;
}

std::string to_chars_compact(float value, int significant) {
    char buffer[128];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                         std::chars_format::general, significant);
    if (ec == std::errc()) return std::string(buffer, end);
    std::snprintf(buffer, sizeof(buffer), "%.*g", significant, static_cast<double>(value));
    return buffer;
}

std::string string_size_suffix(const core::TypeInfo &type) {
    if (!type.size_known) return {};
    return std::to_string(type.size);
}

} // namespace

std::string type_name_short(const core::TypeInfo &type) {
    switch (type.type_class) {
        case core::TypeClass::Integer: {
            if (type.sign == core::IntSign::Signed && type.size_known && type.bit_offset == 0 &&
                type.precision == type.size * 8) {
                switch (type.size) {
                    case 1: return "Int8";
                    case 2: return "Int16";
                    case 4: return "Int32";
                    case 8: return "Int64";
                    default: break;
                }
            }
            if (type.sign == core::IntSign::Unsigned && type.size_known && type.bit_offset == 0 &&
                type.precision == type.size * 8) {
                switch (type.size) {
                    case 1: return "UInt8";
                    case 2: return "UInt16";
                    case 4: return "UInt32";
                    case 8: return "UInt64";
                    default: break;
                }
            }
            const bool sign = type.sign == core::IntSign::Signed;
            return std::string(sign ? "Int" : (type.sign == core::IntSign::Unsigned ? "UInt" : "Integer")) +
                   "(" + std::to_string(type.precision) + "bit)";
        }
        case core::TypeClass::Float: {
            if (type.size_known && type.bit_offset == 0 && type.precision == type.size * 8) {
                if (type.size == 4) return "Float32";
                if (type.size == 8) return "Float64";
                if (type.size == 2) return "Float16";
            }
            return "Float(" + std::to_string(type.precision) + "bit)";
        }
        case core::TypeClass::String: {
            const char *cset = type.cset == core::StringCset::Utf8
                                   ? "UTF-8"
                                   : (type.cset == core::StringCset::Ascii ? "ASCII" : "未知编码");
            if (type.variable_length) return std::string("String(变长, ") + cset + ")";
            if (type.cset == core::StringCset::Utf8)
                return "String[" + string_size_suffix(type) + ", UTF-8]";
            if (type.cset == core::StringCset::Ascii)
                return "String[" + string_size_suffix(type) + "]";
            return "String[" + string_size_suffix(type) + ", 未知编码]";
        }
        case core::TypeClass::Enum:
            return "Enum (" + std::to_string(type.enum_members.size()) + " 项)";
        case core::TypeClass::Compound:
            return "Compound (" + std::to_string(type.members.size()) + " 成员)";
        case core::TypeClass::Array: {
            std::string dims = "[";
            for (size_t i = 0; i < type.array_dims.size(); ++i) {
                if (i) dims += ", ";
                dims += std::to_string(type.array_dims[i]);
            }
            dims += "]";
            std::string element = type.super ? type_name_short(*type.super) : "?";
            return "Array<" + element + ">" + dims;
        }
        case core::TypeClass::Vlen:
            return "Vlen<" + (type.super ? type_name_short(*type.super) : std::string("?")) + ">";
        case core::TypeClass::Reference: return "Reference";
        case core::TypeClass::Opaque:
            return "Opaque(" + string_size_suffix(type) + " 字节)";
        case core::TypeClass::Bitfield:
            return "Bitfield(" + std::to_string(type.precision) + " bit)";
        case core::TypeClass::Complex:
            return "Complex(" + string_size_suffix(type) + " 字节)";
        case core::TypeClass::Time: return "Time";
        case core::TypeClass::Unknown: return "未知类型";
    }
    return "未知类型";
}

std::string type_class_label(core::TypeClass cls) {
    switch (cls) {
        case core::TypeClass::Integer: return "Integer（整数）";
        case core::TypeClass::Float: return "Float（浮点数）";
        case core::TypeClass::String: return "String（字符串）";
        case core::TypeClass::Bitfield: return "Bitfield（位域）";
        case core::TypeClass::Opaque: return "Opaque（不透明类型）";
        case core::TypeClass::Compound: return "Compound（复合类型）";
        case core::TypeClass::Reference: return "Reference（引用）";
        case core::TypeClass::Enum: return "Enum（枚举）";
        case core::TypeClass::Vlen: return "Vlen（可变长度序列）";
        case core::TypeClass::Array: return "Array（数组元素类型）";
        case core::TypeClass::Time: return "Time（时间）";
        case core::TypeClass::Complex: return "Complex（复数）";
        case core::TypeClass::Unknown: return "Unknown（未知）";
    }
    return "Unknown（未知）";
}

std::string byte_order_label(core::ByteOrder order) {
    switch (order) {
        case core::ByteOrder::Little: return "小端（LE）";
        case core::ByteOrder::Big: return "大端（BE）";
        case core::ByteOrder::Vax: return "VAX";
        case core::ByteOrder::Mixed: return "混合字节序";
        case core::ByteOrder::None: return "不适用";
        case core::ByteOrder::Unknown: return "未知";
    }
    return "未知";
}

std::string string_pad_label(core::StringPad pad) {
    switch (pad) {
        case core::StringPad::NullTerm: return "NULLTERM（NUL 终止）";
        case core::StringPad::NullPad: return "NULLPAD（NUL 填充）";
        case core::StringPad::SpacePad: return "SPACEPAD（空格填充）";
        case core::StringPad::Unknown: return "未知";
    }
    return "未知";
}

std::string string_cset_label(core::StringCset cset) {
    switch (cset) {
        case core::StringCset::Ascii: return "ASCII";
        case core::StringCset::Utf8: return "UTF-8";
        case core::StringCset::Other: return "保留字符集";
        case core::StringCset::Unknown: return "未知";
    }
    return "未知";
}

std::string int_sign_label(core::IntSign sign) {
    switch (sign) {
        case core::IntSign::Signed: return "有符号";
        case core::IntSign::Unsigned: return "无符号";
        case core::IntSign::None: return "不适用";
        case core::IntSign::Unknown: return "未知";
    }
    return "未知";
}

std::string layout_label(core::DatasetLayout layout) {
    switch (layout) {
        case core::DatasetLayout::Compact: return "Compact（紧凑存储）";
        case core::DatasetLayout::Contiguous: return "Contiguous（连续存储）";
        case core::DatasetLayout::Chunked: return "Chunked（分块存储）";
        case core::DatasetLayout::Virtual: return "Virtual（虚拟数据集）";
        case core::DatasetLayout::Unknown: return "未知";
    }
    return "未知";
}

std::string link_kind_label(core::LinkKind kind) {
    switch (kind) {
        case core::LinkKind::Hard: return "硬链接";
        case core::LinkKind::Soft: return "软链接";
        case core::LinkKind::External: return "外部链接";
        case core::LinkKind::UserDefined: return "用户定义链接";
        case core::LinkKind::Unknown: return "未知链接";
    }
    return "未知链接";
}

std::string object_kind_label(core::ObjectKind kind) {
    switch (kind) {
        case core::ObjectKind::Group: return "Group";
        case core::ObjectKind::Dataset: return "Dataset";
        case core::ObjectKind::NamedDatatype: return "Named Datatype";
        case core::ObjectKind::Other: return "其他对象";
        case core::ObjectKind::Unresolved: return "未解析链接";
    }
    return "未知";
}

std::string read_state_label(core::ReadState state) {
    switch (state) {
        case core::ReadState::Success: return "已加载";
        case core::ReadState::Empty: return "空数据";
        case core::ReadState::Blocked: return "访问受限";
        case core::ReadState::Unsupported: return "暂不支持";
        case core::ReadState::OverBudget: return "超出预算";
        case core::ReadState::InvalidRange: return "请求范围无效";
        case core::ReadState::Error: return "读取失败";
        case core::ReadState::NeedsExplicit: return "需要显式读取";
    }
    return "未知状态";
}

std::string format_int64(int64_t value) { return std::to_string(value); }
std::string format_uint64(uint64_t value) { return std::to_string(value); }

std::string format_float32_roundtrip(float value) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return value > 0 ? "Inf" : "-Inf";
    if (value == 0.0f && std::signbit(value)) return "-0";
    return to_chars_exact(value);
}

std::string format_float64_roundtrip(double value) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return value > 0 ? "Inf" : "-Inf";
    if (value == 0.0 && std::signbit(value)) return "-0";
    return to_chars_exact(value);
}

std::string format_float32_compact(float value, int significant_digits) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return value > 0 ? "Inf" : "-Inf";
    if (value == 0.0f && std::signbit(value)) return "-0";
    return to_chars_compact(value, significant_digits);
}

std::string format_float64_compact(double value, int significant_digits) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return value > 0 ? "Inf" : "-Inf";
    if (value == 0.0 && std::signbit(value)) return "-0";
    return to_chars_compact(value, significant_digits);
}

std::string format_numeric_value(const core::DataBuffer &buffer, size_t index, bool compact) {
    switch (buffer.kind) {
        case core::ValueKind::Int64:
            if (index < buffer.i64.size()) return format_int64(buffer.i64[index]);
            break;
        case core::ValueKind::UInt64:
            if (index < buffer.u64.size()) return format_uint64(buffer.u64[index]);
            break;
        case core::ValueKind::Float32:
            if (index < buffer.f32.size()) {
                return compact ? format_float32_compact(buffer.f32[index])
                               : format_float32_roundtrip(buffer.f32[index]);
            }
            break;
        case core::ValueKind::Float64:
            if (index < buffer.f64.size()) {
                return compact ? format_float64_compact(buffer.f64[index])
                               : format_float64_roundtrip(buffer.f64[index]);
            }
            break;
        case core::ValueKind::String:
            break;
    }
    return {};
}

std::string format_byte_size(uint64_t bytes) {
    char buffer[64];
    if (bytes < 1024) {
        std::snprintf(buffer, sizeof(buffer), "%llu B",
                      static_cast<unsigned long long>(bytes));
        return buffer;
    }
    static const char *units[] = {"KiB", "MiB", "GiB", "TiB", "PiB"};
    double value = static_cast<double>(bytes);
    size_t unit = 0;
    value /= 1024.0;
    while (value >= 1024.0 && unit + 1 < sizeof(units) / sizeof(units[0])) {
        value /= 1024.0;
        ++unit;
    }
    std::snprintf(buffer, sizeof(buffer), "%.1f %s", value, units[unit]);
    return buffer;
}

std::string format_count(uint64_t value) {
    const std::string digits = std::to_string(value);
    std::string out;
    out.reserve(digits.size() + digits.size() / 3);
    const size_t first = digits.size() % 3;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i != 0 && (i + (3 - first) % 3) % 3 == 0) out += ',';
        out.push_back(digits[i]);
    }
    return out;
}

namespace {

void append_type_signature(const core::TypeInfo &type, std::string &out, int depth) {
    if (depth > 32) {
        out += "trunc;";
        return;
    }
    out += "C" + std::to_string(static_cast<int>(type.type_class)) + ';';
    out += "S" + std::to_string(type.size) + (type.size_known ? "k" : "u") + ';';
    out += "v" + std::to_string(type.variable_length ? 1 : 0) + ';';
    out += "g" + std::to_string(static_cast<int>(type.sign)) + ';';
    out += "o" + std::to_string(static_cast<int>(type.order)) + ';';
    out += "p" + std::to_string(type.precision) + "b" + std::to_string(type.bit_offset) + ';';
    out += "r" + std::to_string(static_cast<int>(type.str_pad)) + '/';
    out += std::to_string(static_cast<int>(type.cset)) + ';';
    out += "t" + std::to_string(type.truncated ? 1 : 0) + ';';
    out += "op" + std::to_string(type.opaque_tag_known ? 1 : 0) + ':' +
           std::to_string(type.opaque_tag.size()) + ':' + type.opaque_tag + ';';
    out += "e" + std::to_string(type.enum_members.size()) + ':';
    for (const auto &member : type.enum_members) {
        out += std::to_string(member.name.size()) + ':' + member.name + '=';
        for (uint8_t byte : member.raw_value) out += std::to_string(byte) + ',';
        out += ';';
    }
    out += "a" + std::to_string(type.array_dims.size()) + ':';
    for (uint64_t dim : type.array_dims) out += std::to_string(dim) + ',';
    out += ";m" + std::to_string(type.members.size()) + ':';
    for (const auto &member : type.members) {
        out += std::to_string(member.name.size()) + ':' + member.name + '@' +
               std::to_string(member.offset) + '=';
        if (member.type) append_type_signature(*member.type, out, depth + 1);
        out += ';';
    }
    if (type.super) {
        out += "u=";
        append_type_signature(*type.super, out, depth + 1);
    }
    out += ';';
}

bool enum_base_is_standard(const core::TypeInfo &base_type) {
    if (base_type.type_class != core::TypeClass::Integer) return false;
    if (!base_type.size_known || base_type.bit_offset != 0) return false;
    if (base_type.size != 1 && base_type.size != 2 && base_type.size != 4 &&
        base_type.size != 8) {
        return false;
    }
    if (base_type.precision != base_type.size * 8) return false;
    if (base_type.order != core::ByteOrder::Little &&
        base_type.order != core::ByteOrder::Big) {
        return false;
    }
    return base_type.sign == core::IntSign::Signed || base_type.sign == core::IntSign::Unsigned;
}

std::optional<uint64_t> decode_enum_member_bits(const core::EnumMember &member,
                                                const core::TypeInfo &base_type) {
    if (!enum_base_is_standard(base_type)) return std::nullopt;
    const size_t size = base_type.size;
    if (member.raw_value.size() < size) return std::nullopt;
    uint64_t raw = 0;
    if (base_type.order == core::ByteOrder::Big) {
        for (size_t i = 0; i < size; ++i) {
            raw = (raw << 8) | static_cast<uint64_t>(member.raw_value[i]);
        }
    } else {
        for (size_t i = 0; i < size; ++i) {
            raw |= static_cast<uint64_t>(member.raw_value[i]) << (8 * i);
        }
    }
    return raw;
}

std::optional<uint64_t> decode_enum_member_u64(const core::EnumMember &member,
                                               const core::TypeInfo &base_type) {
    if (base_type.sign != core::IntSign::Unsigned) return std::nullopt;
    return decode_enum_member_bits(member, base_type);
}

std::optional<int64_t> decode_enum_member_i64(const core::EnumMember &member,
                                              const core::TypeInfo &base_type) {
    if (base_type.sign != core::IntSign::Signed) return std::nullopt;
    const auto bits = decode_enum_member_bits(member, base_type);
    if (!bits) return std::nullopt;
    uint64_t raw = *bits;
    const size_t size = base_type.size;
    if (size < 8) {
        const uint64_t sign_bit = uint64_t{1} << (size * 8 - 1);
        if (raw & sign_bit) raw |= ~((uint64_t{1} << (size * 8)) - 1);
    }
    int64_t signed_value = 0;
    std::memcpy(&signed_value, &raw, sizeof(raw));
    return signed_value;
}

std::string format_enum_i64(const core::TypeInfo &type, int64_t value) {
    if (type.super) {
        for (const auto &member : type.enum_members) {
            const auto member_value = decode_enum_member_i64(member, *type.super);
            if (member_value && *member_value == value) {
                return member.name + " (" + format_int64(value) + ")";
            }
        }
    }
    return "未定义 (" + format_int64(value) + ")";
}

std::string format_enum_u64(const core::TypeInfo &type, uint64_t value) {
    if (type.super) {
        for (const auto &member : type.enum_members) {
            const auto member_value = decode_enum_member_u64(member, *type.super);
            if (member_value && *member_value == value) {
                return member.name + " (" + format_uint64(value) + ")";
            }
        }
    }
    return "未定义 (" + format_uint64(value) + ")";
}

} // namespace

std::string type_signature(const core::TypeInfo &type) {
    std::string out;
    append_type_signature(type, out, 0);
    return out;
}

std::string enum_member_value_text(const core::EnumMember &member, const core::TypeInfo &base_type) {
    if (enum_base_is_standard(base_type)) {
        if (base_type.sign == core::IntSign::Unsigned) {
            if (const auto value = decode_enum_member_u64(member, base_type)) {
                return format_uint64(*value);
            }
        } else if (const auto value = decode_enum_member_i64(member, base_type)) {
            return format_int64(*value);
        }
    }
    // Fall back to hex bytes for unsupported/non-standard layouts.
    std::string hex;
    char buffer[8];
    for (uint8_t byte : member.raw_value) {
        std::snprintf(buffer, sizeof(buffer), "%02X ", byte);
        hex += buffer;
    }
    if (!hex.empty()) hex.pop_back();
    return hex;
}

std::string format_value(const core::TypeInfo &type, const core::DataBuffer &buffer, size_t index,
                         bool compact) {
    if (type.type_class == core::TypeClass::Enum && type.super) {
        if (buffer.kind == core::ValueKind::Int64 && type.super->sign == core::IntSign::Signed) {
            if (index < buffer.i64.size()) return format_enum_i64(type, buffer.i64[index]);
            return {};
        }
        if (buffer.kind == core::ValueKind::UInt64 &&
            type.super->sign == core::IntSign::Unsigned) {
            if (index < buffer.u64.size()) return format_enum_u64(type, buffer.u64[index]);
            return {};
        }
        return {};
    }
    return format_numeric_value(buffer, index, compact);
}

} // namespace h5b::viewer
