#include "viewer/array_view.hpp"

#include "viewer/format.hpp"
#include "viewer/range_view.hpp"
#include "viewer/text.hpp"

#include <algorithm>
#include <limits>
#include <sstream>

namespace h5b::viewer {

std::string escape_tsv_cell(std::string_view text);

namespace {

using core::ArraySupport;
using core::ReadState;
using core::SpaceClass;
using core::TypeClass;
using core::TypeInfo;

std::string limit_text(uint64_t limit) {
    return limit == 0 ? "不限" : format_count(limit);
}

std::string byte_limit_text(uint64_t limit) {
    return limit == 0 ? "不限" : format_byte_size(limit);
}

std::string shape_note(const core::SpaceInfo &space) { return core::format_shape_text(space); }

bool array_has_data(const core::DataBuffer &buffer, size_t base_index, uint64_t values,
                    uint64_t &end) {
    if (!core::checked_add_u64(static_cast<uint64_t>(base_index), values, end)) return false;
    return end <= static_cast<uint64_t>(buffer.size());
}

std::string element_display_text(const core::TypeInfo &super, const core::DataBuffer &buffer,
                                 size_t index, bool compact) {
    if (super.type_class == TypeClass::String) {
        if (index >= buffer.strings.size()) return "?";
        const DecodedString decoded = decode_string(buffer.strings[index], super);
        return single_line_text(decoded.display);
    }
    const std::string text = format_value(super, buffer, index, compact);
    return text.empty() ? "?" : text;
}

std::string element_full_text(const core::TypeInfo &super, const core::DataBuffer &buffer,
                              size_t index) {
    if (super.type_class == TypeClass::String) {
        if (index >= buffer.strings.size()) return {};
        return decode_string(buffer.strings[index], super).logical;
    }
    return format_value(super, buffer, index, false);
}

std::string join_dims(const core::TypeInfo &type, const char *sep) {
    std::string out;
    for (size_t i = 0; i < type.array_dims.size(); ++i) {
        if (i) out += sep;
        out += std::to_string(type.array_dims[i]);
    }
    return out;
}

void plan_budget_failure(ArrayPlan &plan, const ArraySupport &support, uint64_t records,
                         uint64_t values, uint64_t temp, uint64_t final, uint64_t total,
                         const std::string &reason) {
    plan.temporary_bytes = temp;
    plan.final_bytes = final;
    plan.total_bytes = total;
    plan.expected_values = values;
    plan.values_per_element = support.values_per_element;
    plan.read_allowed = false;
    plan.note = "Array 内容（" + format_count(records) + " 个外部元素，每个 Array " +
                format_count(support.values_per_element) + " 个基础元素，共 " +
                format_count(values) + " 个基础元素，需要 " + format_count(total) +
                " 字节：临时数组缓冲 " + format_count(temp) + " 字节 + 结果缓冲 " +
                format_count(final) + " 字节）" + reason;
}

} // namespace

ArrayViewState default_array_view_state(const AppSettings &settings) {
    ArrayViewState state;
    state.page_size = settings.display.page_1d_default_elements;
    state.record_start = 0;
    return state;
}

ArrayPlan plan_array_dataset(const core::DatasetInfo &info, const ArrayViewState &state,
                             const AppSettings &cfg) {
    ArrayPlan plan;
    plan.limits.max_elements = cfg.resource.max_read_elements;
    plan.limits.max_bytes = cfg.resource.max_read_bytes;
    plan.limits.max_vlen_alloc_bytes = cfg.resource.max_vlen_alloc_bytes;
    plan.limits.allow_vlen = false;
    plan.limits.allow_unbounded_vlen = false;

    if (info.content_read_blocked) {
        plan.state = ReadState::Blocked;
        plan.note = info.content_block_reason.empty() ? "按访问策略仅展示元数据"
                                                      : info.content_block_reason;
        return plan;
    }
    if (info.type.type_class != TypeClass::Array) {
        plan.state = ReadState::Unsupported;
        plan.note = "对象不是 Array 类型。";
        return plan;
    }
    const ArraySupport support = core::analyze_array_type(info.type);
    if (!support.readable) {
        plan.state = ReadState::Unsupported;
        plan.note = "暂不支持读取该 Array 类型的内容：" + support.reason;
        return plan;
    }
    const auto &space = info.space;
    if (space.space_class == SpaceClass::Unknown) {
        plan.state = ReadState::Error;
        plan.note = "数据空间信息无效。";
        return plan;
    }
    if (space.count_overflow) {
        plan.state = ReadState::Unsupported;
        plan.note = "数据空间元素数量超出可计算范围。";
        return plan;
    }
    if (space.space_class == SpaceClass::Null) {
        plan.state = ReadState::Empty;
        plan.note = "Null Dataspace：对象没有任何数据空间。";
        return plan;
    }
    if (space.space_class == SpaceClass::Simple && space.element_count == 0) {
        plan.state = ReadState::Empty;
        plan.note = "空数组（元素数量为 0）。";
        return plan;
    }
    if (space.space_class != SpaceClass::Scalar && space.space_class != SpaceClass::Simple) {
        plan.state = ReadState::Unsupported;
        plan.note = "无法识别的数据空间类别。";
        return plan;
    }
    if (!space.is_scalar() && (space.rank != 1 || space.dims.size() != 1)) {
        plan.metadata_only = true;
        plan.state = ReadState::Unsupported;
        plan.note = "Rank " + std::to_string(space.rank) + "+ Array Dataset（形状 " +
                    shape_note(space) + "）仅展示完整类型结构与 Shape，暂不提供内容表格，"
                    "也不会展平为普通多维 Dataset。";
        return plan;
    }
    plan.values_per_element = support.values_per_element;
    const bool scalar = space.is_scalar();
    const uint64_t total = scalar ? 1 : space.dims[0];
    plan.total_records = total;
    uint64_t start = 0;
    uint64_t count = 0;
    if (scalar) {
        start = 0;
        count = 1;
        plan.selection = {};
    } else {
        if (state.page_size == 0) {
            plan.state = ReadState::InvalidRange;
            plan.note = "请求范围无效：每页记录数必须大于 0。";
            return plan;
        }
        start = state.record_start;
        if (start >= total) {
            plan.state = ReadState::InvalidRange;
            plan.note = "请求范围无效：起始记录 " + std::to_string(start) +
                        " 超出范围 [0, " + std::to_string(total) + ")。";
            return plan;
        }
        count = std::min(state.page_size, total - start);
        plan.selection.start = {start};
        plan.selection.count = {count};
    }
    plan.record_start = start;
    plan.record_count = count;

    uint64_t values = 0;
    if (!core::checked_mul_u64(count, support.values_per_element, values)) {
        plan.state = ReadState::OverBudget;
        plan.note = "Array 基础元素数量计算溢出。";
        return plan;
    }
    plan.expected_values = values;
    uint64_t temp = 0;
    uint64_t final = 0;
    uint64_t total_bytes = 0;
    if (!core::checked_mul_u64(values, support.memory_element_size, temp) ||
        !core::checked_mul_u64(values, support.result_slot_size, final) ||
        !core::checked_add_u64(temp, final, total_bytes)) {
        plan.state = ReadState::OverBudget;
        plan.note = "Array 读取字节数计算溢出。";
        return plan;
    }
    if (budget_exceeded(count, cfg.resource.max_read_elements) ||
        budget_exceeded(values, cfg.resource.max_read_elements)) {
        plan.state = ReadState::OverBudget;
        plan.values_per_element = support.values_per_element;
        plan.temporary_bytes = temp;
        plan.final_bytes = final;
        plan.total_bytes = total_bytes;
        plan.note = "Array 读取基础元素数量 " + format_count(values) + "（外部记录 " +
                    format_count(count) + " × 每个 Array " +
                    format_count(support.values_per_element) + "）超过单次上限 " +
                    limit_text(cfg.resource.max_read_elements) + "。";
        return plan;
    }
    if (budget_exceeded(total_bytes, cfg.resource.max_read_bytes)) {
        plan.state = ReadState::OverBudget;
        plan_budget_failure(plan, support, count, values, temp, final, total_bytes,
                            "超过读取字节预算 " +
                                byte_limit_text(cfg.resource.max_read_bytes) + "。");
        return plan;
    }
    plan.temporary_bytes = temp;
    plan.final_bytes = final;
    plan.total_bytes = total_bytes;
    plan.state = ReadState::Success;
    plan.read_allowed = true;
    return plan;
}

ArrayPlan plan_array_attribute(const core::AttributeInfo &info, bool explicit_detail,
                               const AppSettings &cfg) {
    ArrayPlan plan;
    const uint64_t max_elements =
        explicit_detail ? cfg.resource.attr_explicit_elements : cfg.resource.attr_preview_elements;
    const uint64_t max_bytes =
        explicit_detail ? cfg.resource.attr_explicit_bytes : cfg.resource.attr_preview_bytes;
    plan.limits.max_elements = max_elements;
    plan.limits.max_bytes = max_bytes;
    plan.limits.max_vlen_alloc_bytes = cfg.resource.max_vlen_alloc_bytes;
    plan.limits.allow_vlen = false;
    plan.limits.allow_unbounded_vlen = false;

    if (info.type.type_class != TypeClass::Array) {
        plan.state = ReadState::Unsupported;
        plan.note = "属性不是 Array 类型。";
        return plan;
    }
    const ArraySupport support = core::analyze_array_type(info.type);
    if (!support.readable) {
        plan.state = ReadState::Unsupported;
        plan.note = "暂不支持读取该 Array 属性内容：" + support.reason;
        return plan;
    }
    const auto &space = info.space;
    if (space.space_class == SpaceClass::Unknown) {
        plan.state = ReadState::Error;
        plan.note = "属性数据空间信息无效。";
        return plan;
    }
    if (space.count_overflow) {
        plan.state = ReadState::OverBudget;
        plan.note = "属性元素数量超出可计算范围。";
        return plan;
    }
    if (space.space_class == SpaceClass::Null) {
        plan.state = ReadState::Empty;
        plan.note = "Null Dataspace（无数据空间）。";
        return plan;
    }
    if (space.space_class == SpaceClass::Simple && space.element_count == 0) {
        plan.state = ReadState::Empty;
        plan.note = "空数组（0 个元素）。";
        return plan;
    }
    if (space.space_class != SpaceClass::Scalar && space.space_class != SpaceClass::Simple) {
        plan.state = ReadState::Unsupported;
        plan.note = "无法识别的数据空间类别。";
        return plan;
    }
    if (!space.is_scalar() && (space.rank != 1 || space.dims.size() != 1)) {
        plan.metadata_only = true;
        plan.state = ReadState::Unsupported;
        plan.note = "Rank " + std::to_string(space.rank) + "+ Array Attribute（形状 " +
                    shape_note(space) + "）仅展示完整类型结构与 Shape，暂不读取内容。";
        return plan;
    }
    const bool scalar = space.is_scalar();
    const uint64_t elements = scalar ? 1 : space.dims[0];
    plan.total_records = elements;
    plan.record_start = 0;
    plan.record_count = elements;
    plan.values_per_element = support.values_per_element;
    plan.selection = scalar ? core::DataSelection{} : core::full_selection(space);

    uint64_t values = 0;
    if (!core::checked_mul_u64(elements, support.values_per_element, values)) {
        plan.state = ReadState::OverBudget;
        plan.note = "Array 属性基础元素数量计算溢出。";
        return plan;
    }
    plan.expected_values = values;
    uint64_t temp = 0;
    uint64_t final = 0;
    uint64_t total_bytes = 0;
    if (!core::checked_mul_u64(values, support.memory_element_size, temp) ||
        !core::checked_mul_u64(values, support.result_slot_size, final) ||
        !core::checked_add_u64(temp, final, total_bytes)) {
        plan.state = ReadState::OverBudget;
        plan.note = "Array 属性读取字节数计算溢出。";
        return plan;
    }
    plan.temporary_bytes = temp;
    plan.final_bytes = final;
    plan.total_bytes = total_bytes;
    const bool over_elements = budget_exceeded(elements, max_elements) ||
                               budget_exceeded(values, max_elements);
    const bool over_bytes = budget_exceeded(total_bytes, max_bytes);
    if (over_elements || over_bytes) {
        plan_budget_failure(plan, support, elements, values, temp, final, total_bytes,
                            explicit_detail
                                ? "超过单次可读上限（" + limit_text(max_elements) + " 元素 / " +
                                      byte_limit_text(max_bytes) + "）。"
                                : "超过自动预览预算（" + limit_text(max_elements) + " 元素 / " +
                                      byte_limit_text(max_bytes) + "），请显式打开属性详情读取。");
        plan.state = explicit_detail ? ReadState::OverBudget : ReadState::NeedsExplicit;
        return plan;
    }
    plan.state = ReadState::Success;
    plan.read_allowed = true;
    return plan;
}

Paged1DNav array_record_nav(const core::SpaceInfo &space, const ArrayViewState &state) {
    RangeViewState range;
    range.kind = RangeViewKind::Page1D;
    range.page_size = state.page_size;
    range.start = state.record_start;
    return paged_1d_nav(space, range);
}

uint64_t array_prev_start(const Paged1DNav &nav) { return paged_prev_start(nav); }
uint64_t array_next_start(const Paged1DNav &nav) { return paged_next_start(nav); }
uint64_t array_last_start(const Paged1DNav &nav) { return paged_last_start(nav); }

std::string array_shape_label(const core::TypeInfo &type) {
    if (type.type_class != TypeClass::Array || type.array_dims.empty()) return "Array";
    return "Array[" + join_dims(type, " × ") + "]";
}

std::string format_array_summary(const core::TypeInfo &type, const core::DataBuffer &buffer,
                                 size_t base_index) {
    uint64_t vpe = 0;
    if (!core::array_values_per_element(type, vpe) || !type.super) return "Array（无效）";
    if (type.array_dims.size() > 1) return array_shape_label(type);
    uint64_t end = 0;
    if (!array_has_data(buffer, base_index, vpe, end)) return array_shape_label(type);
    const TypeInfo &super = *type.super;
    const size_t show = vpe <= kArrayCellInlineLimit
                            ? static_cast<size_t>(vpe)
                            : std::min<size_t>(kArrayCellPreviewElements,
                                               static_cast<size_t>(vpe));
    std::string out = "[";
    for (size_t i = 0; i < show; ++i) {
        if (i) out += ", ";
        out += element_display_text(super, buffer, base_index + i, false);
    }
    if (show < static_cast<size_t>(vpe)) out += ", ...";
    out += "]";
    if (vpe > kArrayCellInlineLimit) {
        out += " (" + format_count(vpe) + " elements)";
    }
    return out;
}

std::string format_array_full(const core::TypeInfo &type, const core::DataBuffer &buffer,
                              size_t base_index) {
    uint64_t vpe = 0;
    if (!core::array_values_per_element(type, vpe) || !type.super) return {};
    uint64_t end = 0;
    if (!array_has_data(buffer, base_index, vpe, end)) return {};
    const TypeInfo &super = *type.super;
    const auto &dims = type.array_dims;
    size_t cursor = base_index;
    std::string out;
    auto emit = [&](auto &&self, size_t dim) -> void {
        out.push_back('[');
        const uint64_t count = dims[dim];
        const bool leaf = (dim + 1 == dims.size());
        for (uint64_t i = 0; i < count; ++i) {
            if (i) out += ", ";
            if (leaf) {
                out += element_full_text(super, buffer, cursor++);
            } else {
                self(self, dim + 1);
            }
        }
        out.push_back(']');
    };
    emit(emit, 0);
    return out;
}

std::string format_array_detail(const core::TypeInfo &type, const core::DataBuffer &buffer,
                                size_t base_index) {
    uint64_t vpe = 0;
    if (!core::array_values_per_element(type, vpe) || !type.super) return "Array（无效）";
    const TypeInfo &super = *type.super;
    const auto &dims = type.array_dims;
    std::string out = array_shape_label(type) + "（" + format_count(vpe) + " 个基础元素）";
    uint64_t end = 0;
    if (!array_has_data(buffer, base_index, vpe, end)) return out;
    if (dims.size() == 1) {
        const size_t limit = std::min<size_t>(kArrayDetailMaxValues, static_cast<size_t>(vpe));
        out += "\n[";
        for (size_t i = 0; i < limit; ++i) {
            if (i) out += ", ";
            out += element_display_text(super, buffer, base_index + i, false);
        }
        out += "]";
        if (limit < static_cast<size_t>(vpe)) {
            out += "\n…（仅显示前 " + format_count(limit) + " 个基础元素，共 " +
                   format_count(vpe) + " 个；复制时获取完整数组）";
        }
        return out;
    }
    if (dims.size() == 2) {
        const uint64_t rows = dims[0];
        const uint64_t cols = dims[1];
        const uint64_t show_rows = std::min<uint64_t>(rows, kArrayDetailMax2DRows);
        const uint64_t show_cols = std::min<uint64_t>(cols, kArrayDetailMax2DCols);
        for (uint64_t r = 0; r < show_rows; ++r) {
            out += "\n[";
            for (uint64_t c = 0; c < show_cols; ++c) {
                if (c) out += ", ";
                const size_t idx = base_index + static_cast<size_t>(r * cols + c);
                out += element_display_text(super, buffer, idx, false);
            }
            if (show_cols < cols) out += ", …";
            out += "]";
        }
        if (show_rows < rows) out += "\n…";
        if (show_rows < rows || show_cols < cols) {
            out += "\n（仅显示前 " + format_count(show_rows) + " 行 × " +
                   format_count(show_cols) + " 列，共 " + format_count(rows) + " × " +
                   format_count(cols) + " 个数组元素；复制时获取完整数组）";
        }
        return out;
    }
    // 3D+: show dimensions plus a bounded first slice along the last axis.
    const uint64_t last = dims.back();
    const uint64_t leading = vpe / (last == 0 ? 1 : last);
    const size_t show = std::min<size_t>(kArrayDetailMaxValues, static_cast<size_t>(last));
    out += "\n首个切片 [0, …, :] = [";
    for (size_t i = 0; i < show; ++i) {
        if (i) out += ", ";
        out += element_display_text(super, buffer, base_index + i, false);
    }
    out += "]";
    if (show < static_cast<size_t>(last) || leading > 1) {
        out += "\n…（共 " + format_count(vpe) + " 个基础元素，" +
               format_count(leading) + " 个前导切片，仅显示首个切片" +
               (show < static_cast<size_t>(last)
                    ? "的前 " + format_count(show) + " 个值"
                    : std::string()) +
               "；复制时获取完整数组）";
    }
    return out;
}

std::string array_cell_tsv(const core::TypeInfo &type, const core::DataBuffer &buffer,
                           size_t base_index) {
    return escape_tsv_cell(format_array_full(type, buffer, base_index));
}

std::string array_rows_tsv(const core::TypeInfo &type, const core::DataBuffer &buffer,
                           uint64_t first_index, uint64_t row_count) {
    uint64_t vpe = 0;
    if (!core::array_values_per_element(type, vpe)) return {};
    std::string out = "Index\tArray\n";
    for (uint64_t row = 0; row < row_count; ++row) {
        uint64_t base = 0;
        if (!core::value_flat_index(type, row, 0, base) ||
            base > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
            return {};
        }
        out += std::to_string(first_index + row);
        out += '\t';
        out += escape_tsv_cell(format_array_full(type, buffer, static_cast<size_t>(base)));
        out += '\n';
    }
    return out;
}

ObjectPreview make_array_preview(const core::TypeInfo &type, const core::SpaceInfo &space,
                                 const core::DataRead &read, const AppSettings &config) {
    if (read.state != ReadState::Success) return make_state_preview(read.state, read.message);
    const ArraySupport support = core::analyze_array_type(type);
    if (!support.readable) return make_state_preview(ReadState::Unsupported, support.reason);
    const uint64_t vpe = support.values_per_element;
    ObjectPreview preview;
    preview.kind = PreviewKind::NumericArray;
    preview.has_value_for_copy = true;
    const uint64_t values = static_cast<uint64_t>(read.data.size());
    if (read.scalar_space) {
        const std::string summary = format_array_summary(type, read.data, 0);
        const auto truncated =
            utf8_truncate_codepoints(summary, std::max<size_t>(config.display.list_text_chars, 120));
        preview.text = truncated.text;
        const bool inline_complete =
            type.array_dims.size() == 1 && vpe <= kArrayCellInlineLimit;
        preview.truncated = truncated.truncated || !inline_complete;
        if (inline_complete) {
            preview.has_full_value = true;
            preview.full_value = format_array_full(type, read.data, 0);
        } else {
            preview.detail = "Array 摘要：" + format_count(vpe) + " 个基础元素";
        }
        (void)space;
        return preview;
    }
    if (vpe == 0 || values % vpe != 0) {
        preview.text = array_shape_label(type);
        preview.truncated = true;
        return preview;
    }
    const size_t rows = static_cast<size_t>(values / vpe);
    const size_t show_rows = std::min<size_t>(rows, 4);
    const bool inline_summary =
        type.array_dims.size() == 1 && vpe <= kArrayCellInlineLimit;
    std::string joined;
    for (size_t r = 0; r < show_rows; ++r) {
        if (r) joined += " | ";
        uint64_t base = 0;
        if (!core::value_flat_index(type, r, 0, base)) continue;
        joined += format_array_summary(type, read.data, static_cast<size_t>(base));
    }
    if (rows > show_rows || !read.selection_is_full) joined += " …";
    const auto truncated = utf8_truncate_codepoints(
        single_line_text(joined), std::max<size_t>(config.display.list_text_chars, 160));
    preview.text = truncated.text;
    preview.has_full_value = false;
    preview.truncated = truncated.truncated || rows > show_rows || !read.selection_is_full ||
                        !inline_summary;
    if (!read.selection_is_full) {
        preview.detail = "仅显示前 " + format_count(rows) + " 条记录（共 " +
                         format_count(space.element_count) + " 条）";
    } else if (rows > show_rows) {
        preview.detail = "仅显示前 " + format_count(show_rows) + " 条记录（共 " +
                         format_count(space.element_count) + " 条）";
    } else if (!inline_summary) {
        preview.detail = "Array 摘要（每行 " + format_count(vpe) + " 个基础元素）";
    }
    if (read.selection_is_full && rows == static_cast<size_t>(space.element_count) &&
        values <= 128) {
        std::string full;
        for (size_t r = 0; r < rows; ++r) {
            if (r) full += " | ";
            uint64_t base = 0;
            if (!core::value_flat_index(type, r, 0, base)) continue;
            full += format_array_full(type, read.data, static_cast<size_t>(base));
        }
        preview.has_full_value = true;
        preview.full_value = std::move(full);
    }
    return preview;
}

} // namespace h5b::viewer
