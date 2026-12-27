#include "core/types.hpp"

#include "core/error.hpp"
#include "core/handle.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace h5b::core {
namespace {

constexpr int kMaxTypeDepth = 24;

ByteOrder map_order(H5T_order_t order) {
    switch (order) {
        case H5T_ORDER_LE: return ByteOrder::Little;
        case H5T_ORDER_BE: return ByteOrder::Big;
        case H5T_ORDER_VAX: return ByteOrder::Vax;
        case H5T_ORDER_MIXED: return ByteOrder::Mixed;
        case H5T_ORDER_NONE: return ByteOrder::None;
        default: return ByteOrder::Unknown;
    }
}

StringPad map_strpad(H5T_str_t pad) {
    switch (pad) {
        case H5T_STR_NULLTERM: return StringPad::NullTerm;
        case H5T_STR_NULLPAD: return StringPad::NullPad;
        case H5T_STR_SPACEPAD: return StringPad::SpacePad;
        default: return StringPad::Unknown;
    }
}

StringCset map_cset(H5T_cset_t cset) {
    switch (cset) {
        case H5T_CSET_ASCII: return StringCset::Ascii;
        case H5T_CSET_UTF8: return StringCset::Utf8;
        default:
            if (cset >= H5T_CSET_RESERVED_2 && cset <= H5T_CSET_RESERVED_15)
                return StringCset::Other;
            return StringCset::Unknown;
    }
}

IntSign map_sign(H5T_sign_t sign) {
    switch (sign) {
        case H5T_SGN_NONE: return IntSign::Unsigned;
        case H5T_SGN_2: return IntSign::Signed;
        default: return IntSign::Unknown;
    }
}

TypeClass map_class(H5T_class_t cls) {
    switch (cls) {
        case H5T_INTEGER: return TypeClass::Integer;
        case H5T_FLOAT: return TypeClass::Float;
        case H5T_TIME: return TypeClass::Time;
        case H5T_STRING: return TypeClass::String;
        case H5T_BITFIELD: return TypeClass::Bitfield;
        case H5T_OPAQUE: return TypeClass::Opaque;
        case H5T_COMPOUND: return TypeClass::Compound;
        case H5T_REFERENCE: return TypeClass::Reference;
        case H5T_ENUM: return TypeClass::Enum;
        case H5T_VLEN: return TypeClass::Vlen;
        case H5T_ARRAY: return TypeClass::Array;
#if H5_VERSION_GE(2, 0, 0)
        case H5T_COMPLEX: return TypeClass::Complex;
#endif
        default: return TypeClass::Unknown;
    }
}

TypeInfo build_type(hid_t type_id, int depth) {
    TypeInfo info;
    if (depth > kMaxTypeDepth) {
        info.truncated = true;
        return info;
    }
    H5T_class_t cls = H5Tget_class(type_id);
    info.raw_class = static_cast<int>(cls);
    info.type_class = map_class(cls);
    if (cls == H5T_NO_CLASS) {
        info.type_class = TypeClass::Unknown;
        return info;
    }

    const hsize_t size = H5Tget_size(type_id);
    if (size != 0 || cls == H5T_STRING) {
        // H5Tget_size returns 0 on error; zero-sized HDF5 types are invalid.
        if (size != 0) {
            info.size = static_cast<size_t>(size);
            info.size_known = true;
        }
    }

    switch (cls) {
        case H5T_INTEGER: {
            info.order = map_order(H5Tget_order(type_id));
            info.precision = H5Tget_precision(type_id);
            const int offset = H5Tget_offset(type_id);
            if (offset >= 0) info.bit_offset = static_cast<size_t>(offset);
            info.sign = map_sign(H5Tget_sign(type_id));
            break;
        }
        case H5T_FLOAT: {
            info.order = map_order(H5Tget_order(type_id));
            info.precision = H5Tget_precision(type_id);
            const int offset = H5Tget_offset(type_id);
            if (offset >= 0) info.bit_offset = static_cast<size_t>(offset);
            break;
        }
        case H5T_STRING: {
            const htri_t vlen = H5Tis_variable_str(type_id);
            info.variable_length = vlen > 0;
            info.str_pad = map_strpad(H5Tget_strpad(type_id));
            info.cset = map_cset(H5Tget_cset(type_id));
            break;
        }
        case H5T_BITFIELD: {
            info.order = map_order(H5Tget_order(type_id));
            info.precision = H5Tget_precision(type_id);
            const int offset = H5Tget_offset(type_id);
            if (offset >= 0) info.bit_offset = static_cast<size_t>(offset);
            break;
        }
        case H5T_OPAQUE: {
            const char *tag = H5Tget_tag(type_id);
            if (tag) {
                info.opaque_tag_known = true;
                info.opaque_tag = tag;
                H5free_memory(const_cast<char *>(tag));
            }
            break;
        }
        case H5T_ENUM: {
            DatatypeHandle super(H5Tget_super(type_id));
            if (super) info.super = std::make_shared<TypeInfo>(build_type(super.get(), depth + 1));
            const int count = H5Tget_nmembers(type_id);
            TypeInfo base;
            if (info.super) base = *info.super;
            const size_t value_size =
                base.size_known && base.size > 0 ? base.size : (info.size_known ? info.size : 0);
            if (count > 0) {
                info.enum_members.reserve(static_cast<size_t>(count));
                for (int i = 0; i < count; ++i) {
                    EnumMember member;
                    char *raw_name = H5Tget_member_name(type_id, static_cast<unsigned>(i));
                    if (raw_name) {
                        member.name = raw_name;
                        H5free_memory(raw_name);
                    }
                    if (value_size > 0) {
                        member.raw_value.assign(value_size, 0);
                        if (H5Tget_member_value(type_id, static_cast<unsigned>(i),
                                               member.raw_value.data()) < 0) {
                            member.raw_value.clear();
                        }
                    }
                    info.enum_members.push_back(std::move(member));
                }
            }
            break;
        }
        case H5T_COMPOUND: {
            const int count = H5Tget_nmembers(type_id);
            if (count > 0) {
                info.members.reserve(static_cast<size_t>(count));
                for (int i = 0; i < count; ++i) {
                    TypeMember member;
                    char *raw_name = H5Tget_member_name(type_id, static_cast<unsigned>(i));
                    if (raw_name) {
                        member.name = raw_name;
                        H5free_memory(raw_name);
                    }
                    member.offset = H5Tget_member_offset(type_id, static_cast<unsigned>(i));
                    DatatypeHandle member_type(H5Tget_member_type(type_id, static_cast<unsigned>(i)));
                    if (member_type) {
                        member.type =
                            std::make_shared<TypeInfo>(build_type(member_type.get(), depth + 1));
                    } else {
                        member.type = std::make_shared<TypeInfo>();
                    }
                    info.members.push_back(std::move(member));
                }
            }
            break;
        }
        case H5T_ARRAY: {
            DatatypeHandle super(H5Tget_super(type_id));
            if (super) info.super = std::make_shared<TypeInfo>(build_type(super.get(), depth + 1));
            const int ndims = H5Tget_array_ndims(type_id);
            if (ndims > 0 && ndims <= H5S_MAX_RANK) {
                std::vector<hsize_t> dims(static_cast<size_t>(ndims), 0);
                if (H5Tget_array_dims2(type_id, dims.data()) >= 0) {
                    info.array_dims.reserve(dims.size());
                    for (hsize_t dim : dims) info.array_dims.push_back(static_cast<uint64_t>(dim));
                }
            }
            break;
        }
        case H5T_VLEN: {
            info.variable_length = true;
            DatatypeHandle super(H5Tget_super(type_id));
            if (super) info.super = std::make_shared<TypeInfo>(build_type(super.get(), depth + 1));
            break;
        }
        default:
            break;
    }
    return info;
}

} // namespace

TypeInfo describe_type_id(hid_t type_id) {
    ensure_hdf5_initialized();
    if (type_id < 0) return {};
    return build_type(type_id, 0);
}

std::optional<ValueKind> supported_value_kind(const TypeInfo &type) {
    if (type.truncated) return std::nullopt;
    switch (type.type_class) {
        case TypeClass::Integer: {
            if (!type.size_known || type.bit_offset != 0) return std::nullopt;
            if (type.size != 1 && type.size != 2 && type.size != 4 && type.size != 8)
                return std::nullopt;
            if (type.precision != type.size * 8) return std::nullopt;
            if (type.order != ByteOrder::Little && type.order != ByteOrder::Big)
                return std::nullopt;
            if (type.sign != IntSign::Signed && type.sign != IntSign::Unsigned)
                return std::nullopt;
            return type.sign == IntSign::Signed ? ValueKind::Int64 : ValueKind::UInt64;
        }
        case TypeClass::Float: {
            if (!type.size_known || type.bit_offset != 0) return std::nullopt;
            if (type.order != ByteOrder::Little && type.order != ByteOrder::Big)
                return std::nullopt;
            if (type.size == 4 && type.precision == 32) return ValueKind::Float32;
            if (type.size == 8 && type.precision == 64) return ValueKind::Float64;
            return std::nullopt;
        }
        case TypeClass::String: {
            if (type.cset != StringCset::Ascii && type.cset != StringCset::Utf8)
                return std::nullopt;
            if (type.variable_length) return ValueKind::String;
            if (!type.size_known || type.size == 0) return std::nullopt;
            if (type.str_pad == StringPad::Unknown) return std::nullopt;
            return ValueKind::String;
        }
        case TypeClass::Enum: {
            if (!type.super || type.super->truncated) return std::nullopt;
            if (type.super->type_class != TypeClass::Integer) return std::nullopt;
            const auto base_kind = supported_value_kind(*type.super);
            if (!base_kind ||
                (*base_kind != ValueKind::Int64 && *base_kind != ValueKind::UInt64)) {
                return std::nullopt;
            }
            return base_kind;
        }
        default:
            return std::nullopt;
    }
}

const TypeInfo *value_base_type(const TypeInfo &type) {
    if (type.type_class == TypeClass::Enum) {
        return type.super ? type.super.get() : nullptr;
    }
    return &type;
}

bool validate_array_layout(const TypeInfo &type, uint64_t &values_per_element,
                           std::string *reason) {
    auto fail = [&](const char *text) {
        if (reason) *reason = text;
        return false;
    };
    values_per_element = 0;
    if (type.truncated) return fail("Array 类型描述被截断，暂不支持读取");
    if (type.type_class != TypeClass::Array) return fail("类型不是 Array");
    if (!type.super) return fail("Array 缺少基础元素类型描述");
    if (type.super->truncated) return fail("Array 基础类型描述被截断，暂不支持读取");
    if (type.super->type_class == TypeClass::Unknown) return fail("Array 基础类型未知");
    if (type.array_dims.empty()) return fail("Array 内部维度缺失（ndims <= 0）");
    if (type.array_dims.size() > static_cast<size_t>(H5S_MAX_RANK)) {
        return fail("Array 内部维度数量超过上限");
    }
    uint64_t product = 1;
    for (uint64_t dim : type.array_dims) {
        if (dim == 0) return fail("Array 内部维度包含 0");
        uint64_t next = 0;
        if (!checked_mul_u64(product, dim, next)) {
            return fail("Array 内部维度乘积溢出");
        }
        product = next;
    }
    if (!type.super->size_known || type.super->size == 0) {
        return fail("Array 基础类型大小未知或无效");
    }
    uint64_t expected_size = 0;
    if (!checked_mul_u64(product, static_cast<uint64_t>(type.super->size), expected_size)) {
        return fail("Array 总字节数计算溢出");
    }
    if (!type.size_known || static_cast<uint64_t>(type.size) != expected_size) {
        return fail("Array 总大小与内部维度乘积不一致（舍入或描述无效）");
    }
    values_per_element = product;
    return true;
}

bool array_values_per_element(const TypeInfo &type, uint64_t &out) {
    return validate_array_layout(type, out, nullptr);
}

bool array_element_byte_offset(const TypeInfo &type, uint64_t value_index, uint64_t &out) {
    uint64_t count = 0;
    if (!validate_array_layout(type, count, nullptr)) return false;
    if (value_index >= count) return false;
    return checked_mul_u64(value_index, static_cast<uint64_t>(type.super->size), out);
}

bool type_values_per_record(const TypeInfo &type, uint64_t &out) {
    out = 1;
    if (type.type_class == TypeClass::Array) {
        return array_values_per_element(type, out);
    }
    if (type.truncated) return false;
    return true;
}

bool value_flat_index(const TypeInfo &type, uint64_t record_index, uint64_t value_index,
                      uint64_t &out) {
    uint64_t per_record = 0;
    if (!type_values_per_record(type, per_record)) return false;
    if (type.type_class != TypeClass::Array && value_index != 0) return false;
    if (type.type_class == TypeClass::Array && value_index >= per_record) return false;
    uint64_t base = 0;
    if (!checked_mul_u64(record_index, per_record, base)) return false;
    if (value_index > std::numeric_limits<uint64_t>::max() - base) return false;
    out = base + value_index;
    return true;
}

uint64_t string_result_slot_bytes(uint64_t fixed_size) {
    return fixed_size + static_cast<uint64_t>(sizeof(std::string));
}

ArraySupport analyze_array_type(const TypeInfo &type) {
    ArraySupport out;
    if (type.type_class != TypeClass::Array) {
        out.reason = "类型不是 Array";
        return out;
    }
    std::string layout_reason;
    uint64_t vpe = 0;
    if (!validate_array_layout(type, vpe, &layout_reason)) {
        out.reason = layout_reason;
        return out;
    }
    out.values_per_element = vpe;
    const TypeInfo &base = *type.super;
    uint64_t mem_elem = 0;
    uint64_t result_slot = 0;
    switch (base.type_class) {
        case TypeClass::Integer: {
            const auto kind = supported_value_kind(base);
            if (!kind || (*kind != ValueKind::Int64 && *kind != ValueKind::UInt64)) {
                out.reason = "暂不支持读取 Array 的非标准整数基础类型";
                return out;
            }
            out.kind = *kind;
            mem_elem = static_cast<uint64_t>(base.size);
            result_slot = sizeof(int64_t);
            break;
        }
        case TypeClass::Float: {
            const auto kind = supported_value_kind(base);
            if (!kind || (*kind != ValueKind::Float32 && *kind != ValueKind::Float64)) {
                out.reason = "暂不支持读取 Array 的非标准浮点基础类型";
                return out;
            }
            out.kind = *kind;
            mem_elem = (*kind == ValueKind::Float32) ? sizeof(float) : sizeof(double);
            result_slot = mem_elem;
            break;
        }
        case TypeClass::Enum: {
            const auto kind = supported_value_kind(base);
            if (!kind || (*kind != ValueKind::Int64 && *kind != ValueKind::UInt64) ||
                !base.super || base.super->type_class != TypeClass::Integer ||
                !base.super->size_known || base.super->size == 0) {
                out.reason = "暂不支持读取 Array 的非标准基础类型 Enum";
                return out;
            }
            out.kind = *kind;
            out.special_decode = true;
            mem_elem = static_cast<uint64_t>(base.super->size);
            result_slot = sizeof(int64_t);
            break;
        }
        case TypeClass::String: {
            if (base.variable_length) {
                out.reason = "暂不支持读取 Array 的可变长度字符串基础类型";
                return out;
            }
            if (!base.size_known || base.size == 0) {
                out.reason = "暂不支持读取 Array 的大小无效固定长度字符串基础类型";
                return out;
            }
            if (base.cset != StringCset::Ascii && base.cset != StringCset::Utf8) {
                out.reason = "暂不支持读取 Array 的该字符集固定长度字符串基础类型";
                return out;
            }
            if (base.str_pad == StringPad::Unknown) {
                out.reason = "暂不支持读取 Array 的未知填充规则固定长度字符串基础类型";
                return out;
            }
            out.kind = ValueKind::String;
            out.special_decode = true;
            out.is_string = true;
            mem_elem = static_cast<uint64_t>(base.size);
            out.string_element_size = mem_elem;
            result_slot = string_result_slot_bytes(mem_elem);
            break;
        }
        case TypeClass::Array:
            out.reason = "暂不支持读取嵌套 Array 基础类型";
            return out;
        case TypeClass::Compound:
            out.reason = "暂不支持读取 Array 的 Compound 基础类型";
            return out;
        case TypeClass::Vlen:
            out.reason = "暂不支持读取 Array 的 Vlen 基础类型";
            return out;
        case TypeClass::Reference:
            out.reason = "暂不支持读取 Array 的 HDF5 Reference 基础类型";
            return out;
        case TypeClass::Opaque:
            out.reason = "暂不支持读取 Array 的 Opaque 基础类型";
            return out;
        case TypeClass::Bitfield:
            out.reason = "暂不支持读取 Array 的 Bitfield 基础类型";
            return out;
        case TypeClass::Time:
            out.reason = "暂不支持读取 Array 的 Time 基础类型";
            return out;
        case TypeClass::Complex:
            out.reason = "暂不支持读取 Array 的 Complex 基础类型";
            return out;
        case TypeClass::Unknown:
            out.reason = "Array 基础类型未知，暂不支持读取";
            return out;
    }
    uint64_t mem_size = 0;
    uint64_t result_size = 0;
    if (!checked_mul_u64(vpe, mem_elem, mem_size) ||
        !checked_mul_u64(vpe, result_slot, result_size) ||
        mem_size > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) ||
        result_size > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        out.reason = "Array 元素字节数计算溢出";
        return out;
    }
    out.memory_element_size = mem_elem;
    out.memory_size = mem_size;
    out.result_slot_size = result_slot;
    out.result_size = result_size;
    out.readable = true;
    return out;
}

CompoundMemberSupport analyze_compound_member(const TypeInfo &member_type) {
    CompoundMemberSupport out;
    const TypeInfo &type = member_type;
    if (type.truncated) {
        out.reason = "类型描述被截断，暂不支持读取";
        return out;
    }
    switch (type.type_class) {
        case TypeClass::Integer: {
            const auto kind = supported_value_kind(type);
            if (!kind) {
                out.reason = "暂不支持读取非标准整数类型";
                return out;
            }
            out.readable = true;
            out.kind = *kind;
            out.memory_element_size = type.size;
            out.memory_size = type.size;
            out.result_size = sizeof(int64_t);
            return out;
        }
        case TypeClass::Float: {
            const auto kind = supported_value_kind(type);
            if (!kind) {
                out.reason = "暂不支持读取非标准浮点类型";
                return out;
            }
            out.readable = true;
            out.kind = *kind;
            out.memory_element_size = type.size;
            out.memory_size = type.size;
            out.result_size = (*kind == ValueKind::Float32) ? sizeof(float) : sizeof(double);
            return out;
        }
        case TypeClass::String: {
            if (type.variable_length) {
                out.reason = "暂不支持读取可变长度字符串";
                return out;
            }
            if (!type.size_known || type.size == 0) {
                out.reason = "暂不支持读取大小无效的固定长度字符串";
                return out;
            }
            if (type.cset != StringCset::Ascii && type.cset != StringCset::Utf8) {
                out.reason = "暂不支持读取该字符集的固定长度字符串";
                return out;
            }
            if (type.str_pad == StringPad::Unknown) {
                out.reason = "暂不支持读取未知填充规则的固定长度字符串";
                return out;
            }
            out.readable = true;
            out.kind = ValueKind::String;
            out.special_decode = true;
            out.memory_element_size = type.size;
            out.memory_size = type.size;
            out.result_size = type.size;
            return out;
        }
        case TypeClass::Enum: {
            const auto kind = supported_value_kind(type);
            if (!kind ||
                (*kind != ValueKind::Int64 && *kind != ValueKind::UInt64) ||
                !type.super || type.super->type_class != TypeClass::Integer ||
                !type.super->size_known || type.super->size == 0) {
                out.reason = "暂不支持读取非标准基础类型的 Enum";
                return out;
            }
            out.readable = true;
            out.kind = *kind;
            out.special_decode = true;
            out.memory_element_size = type.super->size;
            out.memory_size = type.super->size;
            out.result_size = sizeof(int64_t);
            return out;
        }
        case TypeClass::Compound:
            out.reason = "暂不支持读取嵌套 Compound";
            return out;
        case TypeClass::Array: {
            const ArraySupport array = analyze_array_type(type);
            if (!array.readable) {
                out.reason = array.reason;
                return out;
            }
            if (array.memory_size > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) ||
                array.result_size > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
                out.reason = "Array 成员字节数超出平台范围";
                return out;
            }
            out.readable = true;
            out.kind = array.kind;
            out.special_decode = array.special_decode;
            out.is_array = true;
            out.values_per_record = array.values_per_element;
            out.memory_element_size = array.memory_element_size;
            out.memory_size = static_cast<size_t>(array.memory_size);
            out.result_size = static_cast<size_t>(array.result_size);
            return out;
        }
        case TypeClass::Vlen:
            out.reason = "暂不支持读取 Vlen";
            return out;
        case TypeClass::Reference:
            out.reason = "暂不支持读取 HDF5 Reference";
            return out;
        case TypeClass::Opaque:
            out.reason = "暂不支持读取 Opaque";
            return out;
        case TypeClass::Bitfield:
            out.reason = "暂不支持读取 Bitfield";
            return out;
        case TypeClass::Time:
            out.reason = "暂不支持读取 Time 类型";
            return out;
        case TypeClass::Complex:
            out.reason = "暂不支持读取 Complex 类型";
            return out;
        case TypeClass::Unknown:
            break;
    }
    out.reason = "未知类型，暂不支持读取";
    return out;
}

bool compute_compound_memory_layout(const std::vector<size_t> &memory_sizes,
                                    const std::vector<size_t> &result_sizes,
                                    uint64_t record_count, CompoundMemoryLayout &out) {
    out = CompoundMemoryLayout{};
    if (memory_sizes.size() != result_sizes.size()) return false;
    uint64_t record_size = 0;
    uint64_t result_record_size = 0;
    for (size_t i = 0; i < memory_sizes.size(); ++i) {
        const uint64_t mem = static_cast<uint64_t>(memory_sizes[i]);
        const uint64_t res = static_cast<uint64_t>(result_sizes[i]);
        if (mem > std::numeric_limits<uint64_t>::max() - record_size) return false;
        if (res > std::numeric_limits<uint64_t>::max() - result_record_size) return false;
        record_size += mem;
        result_record_size += res;
    }
    uint64_t temporary_bytes = 0;
    uint64_t final_bytes = 0;
    uint64_t total_bytes = 0;
    if (!checked_mul_u64(record_count, record_size, temporary_bytes)) return false;
    if (!checked_mul_u64(record_count, result_record_size, final_bytes)) return false;
    if (temporary_bytes > std::numeric_limits<uint64_t>::max() - final_bytes) return false;
    total_bytes = temporary_bytes + final_bytes;
    out.record_size = record_size;
    out.temporary_bytes = temporary_bytes;
    out.final_bytes = final_bytes;
    out.total_bytes = total_bytes;
    return true;
}

bool type_is_variable_size(const TypeInfo &type) {
    if (type.variable_length) return true;
    if (type.type_class == TypeClass::Vlen) return true;
    if (type.super && type_is_variable_size(*type.super)) return true;
    for (const auto &member : type.members) {
        if (member.type && type_is_variable_size(*member.type)) return true;
    }
    return false;
}

bool type_has_fixed_size(const TypeInfo &type) {
    if (!type.size_known || type.size == 0) return false;
    if (type_is_variable_size(type)) return false;
    return true;
}

bool checked_mul_u64(uint64_t a, uint64_t b, uint64_t &out) {
    if (a != 0 && b > std::numeric_limits<uint64_t>::max() / a) return false;
    out = a * b;
    return true;
}

bool checked_add_u64(uint64_t a, uint64_t b, uint64_t &out) {
    if (b > std::numeric_limits<uint64_t>::max() - a) return false;
    out = a + b;
    return true;
}

} // namespace h5b::core
