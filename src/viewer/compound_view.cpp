#include "viewer/compound_view.hpp"

#include "viewer/array_view.hpp"
#include "viewer/format.hpp"
#include "viewer/range_view.hpp"
#include "viewer/text.hpp"

#include <algorithm>
#include <limits>
#include <set>

namespace h5b::viewer {
namespace {

using core::ReadState;
using core::SpaceClass;
using core::TypeClass;

std::string limit_text(uint64_t limit) {
    return limit == 0 ? "不限" : format_count(limit);
}

std::string byte_limit_text(uint64_t limit) {
    return limit == 0 ? "不限" : format_byte_size(limit);
}

const core::TypeMember *find_member(const core::TypeInfo &type, const std::string &name) {
    for (const auto &member : type.members) {
        if (member.name == name) return &member;
    }
    return nullptr;
}

std::string shape_note(const core::SpaceInfo &space) { return core::format_shape_text(space); }

void add_field_supports(const core::TypeInfo &type, const std::vector<std::string> &fields,
                        std::vector<core::CompoundMemberSupport> &supports) {
    std::set<std::string> seen;
    for (const std::string &name : fields) {
        if (!seen.insert(name).second) continue;
        const core::TypeMember *member = find_member(type, name);
        if (!member || !member->type) continue;
        const auto support = core::analyze_compound_member(*member->type);
        if (!support.readable) continue;
        supports.push_back(support);
    }
}

struct CompoundArrayElementBudget {
    bool overflow = false;
    bool exceeded = false;
    std::string field;
    uint64_t values = 0;
};

CompoundArrayElementBudget check_compound_array_elements(
    const core::TypeInfo &type, const std::vector<std::string> &fields, uint64_t record_count,
    uint64_t max_elements) {
    CompoundArrayElementBudget out;
    for (const std::string &name : fields) {
        const core::TypeMember *member = find_member(type, name);
        if (!member || !member->type) continue;
        const auto support = core::analyze_compound_member(*member->type);
        if (!support.readable || !support.is_array || support.values_per_record <= 1) continue;
        uint64_t values = 0;
        if (!core::checked_mul_u64(record_count, support.values_per_record, values)) {
            out.overflow = true;
            out.field = name;
            return out;
        }
        if (max_elements != 0 && values > max_elements) {
            out.exceeded = true;
            out.field = name;
            out.values = values;
            return out;
        }
    }
    return out;
}

bool can_estimate(const core::TypeInfo &type, const std::vector<std::string> &fields,
                  uint64_t record_count, core::CompoundMemoryLayout &layout) {
    std::vector<core::CompoundMemberSupport> supports;
    supports.reserve(fields.size());
    add_field_supports(type, fields, supports);
    if (supports.size() != fields.size()) return false;
    std::vector<size_t> memory_sizes;
    std::vector<size_t> result_sizes;
    memory_sizes.reserve(supports.size());
    result_sizes.reserve(supports.size());
    for (const auto &support : supports) {
        memory_sizes.push_back(support.memory_size);
        result_sizes.push_back(support.result_size);
    }
    return core::compute_compound_memory_layout(memory_sizes, result_sizes, record_count, layout);
}

} // namespace

std::vector<std::string> compound_default_fields(const core::TypeInfo &type) {
    std::vector<std::string> fields;
    if (type.type_class != TypeClass::Compound) return fields;
    for (const auto &member : type.members) {
        if (!member.type) continue;
        if (core::analyze_compound_member(*member.type).readable) {
            fields.push_back(member.name);
        }
    }
    return fields;
}

bool compound_field_is_supported(const core::TypeInfo &type, const std::string &name,
                                 std::string *reason) {
    const core::TypeMember *member = find_member(type, name);
    if (!member || !member->type) {
        if (reason) *reason = "未知字段";
        return false;
    }
    const auto support = core::analyze_compound_member(*member->type);
    if (!support.readable) {
        if (reason) *reason = support.reason;
        return false;
    }
    return true;
}

bool validate_compound_fields(const core::TypeInfo &type, const std::vector<std::string> &fields,
                              std::string &error) {
    error.clear();
    if (type.type_class != TypeClass::Compound) {
        error = "类型不是 Compound";
        return false;
    }
    std::set<std::string> seen;
    for (const std::string &name : fields) {
        if (!seen.insert(name).second) {
            error = "选择字段重复：" + name;
            return false;
        }
        std::string reason;
        if (!compound_field_is_supported(type, name, &reason)) {
            if (reason == "未知字段") {
                error = "未知字段：" + name;
            } else {
                error = "字段 '" + name + "' 不可读取：" + reason;
            }
            return false;
        }
    }
    return true;
}

CompoundViewState default_compound_view_state(const core::TypeInfo &type,
                                              const AppSettings &settings) {
    CompoundViewState state;
    state.page_size = settings.display.page_1d_default_elements;
    state.record_start = 0;
    state.fields = compound_default_fields(type);
    return state;
}

bool set_compound_field_selected(const core::TypeInfo &type, CompoundViewState &state,
                                 const std::string &name, bool selected, std::string &error) {
    error.clear();
    const core::TypeMember *member = find_member(type, name);
    if (!member || !member->type) {
        error = "未知字段：" + name;
        return false;
    }
    const auto support = core::analyze_compound_member(*member->type);
    if (!support.readable) {
        error = "字段 '" + name + "' 不可读取：" + support.reason;
        return false;
    }
    auto it = std::find(state.fields.begin(), state.fields.end(), name);
    if (selected) {
        if (it == state.fields.end()) state.fields.push_back(name);
    } else if (it != state.fields.end()) {
        state.fields.erase(it);
    }
    return true;
}

void compound_select_all(const core::TypeInfo &type, CompoundViewState &state) {
    state.fields = compound_default_fields(type);
}

void compound_clear_fields(CompoundViewState &state) { state.fields.clear(); }

void compound_reset_fields(const core::TypeInfo &type, CompoundViewState &state) {
    state.fields = compound_default_fields(type);
}

bool move_compound_field(CompoundViewState &state, size_t index, int delta) {
    if (index >= state.fields.size()) return false;
    if (delta == 0) return false;
    if (delta < 0) {
        if (index == 0) return false;
        const size_t distance = static_cast<size_t>(-delta);
        const size_t target = index > distance ? index - distance : 0;
        const std::string name = std::move(state.fields[index]);
        state.fields.erase(state.fields.begin() + static_cast<std::ptrdiff_t>(index));
        state.fields.insert(state.fields.begin() + static_cast<std::ptrdiff_t>(target), name);
        return true;
    }
    if (index + 1 >= state.fields.size()) return false;
    const size_t target = std::min(state.fields.size() - 1,
                                   index + static_cast<size_t>(delta));
    const std::string name = std::move(state.fields[index]);
    state.fields.erase(state.fields.begin() + static_cast<std::ptrdiff_t>(index));
    state.fields.insert(state.fields.begin() + static_cast<std::ptrdiff_t>(target), name);
    return true;
}

std::string canonical_compound_fields(const std::vector<std::string> &fields) {
    std::vector<std::string> sorted = fields;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    std::string out;
    out.reserve(sorted.size() * 16);
    out += std::to_string(sorted.size());
    out += ':';
    for (const auto &name : sorted) {
        out += std::to_string(name.size());
        out += ':';
        out += name;
        out += ';';
    }
    return out;
}

std::string compound_type_signature(const core::TypeInfo &type) {
    return type_signature(type);
}

CompoundPlan plan_compound_dataset(const core::DatasetInfo &info, const CompoundViewState &state,
                                   const AppSettings &cfg) {
    CompoundPlan plan;
    const auto &type = info.type;
    const auto &space = info.space;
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
    if (type.type_class != TypeClass::Compound) {
        plan.state = ReadState::Unsupported;
        plan.note = "对象不是 Compound 类型。";
        return plan;
    }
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
        plan.record_view_supported = false;
        plan.state = ReadState::Unsupported;
        plan.note = "Rank " + std::to_string(space.rank) +
                    "+ Compound Dataset（形状 " + shape_note(space) +
                    "）仅展示完整类型结构与 Shape，暂不提供记录表格。";
        return plan;
    }
    plan.record_view_supported = true;
    const bool scalar = space.is_scalar();
    const uint64_t total = scalar ? 1 : space.dims[0];
    plan.total_records = total;

    std::vector<std::string> normalized;
    std::set<std::string> seen;
    for (const std::string &name : state.fields) {
        if (!seen.insert(name).second) continue;
        if (!compound_field_is_supported(type, name)) continue;
        normalized.push_back(name);
    }

    uint64_t start = 0;
    uint64_t count = 0;
    if (scalar) {
        start = 0;
        count = 1;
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
    }
    plan.start = start;
    plan.count = count;

    if (normalized.empty()) {
        plan.state = ReadState::Success;
        plan.empty_selection = true;
        plan.read_allowed = false;
        if (compound_default_fields(type).empty()) {
            plan.note = "该 Compound 不包含可读取的顶层成员；仅展示完整类型结构。";
        } else {
            plan.note = "未选择任何字段：不读取内容，仅展示类型结构与 Shape。";
        }
        return plan;
    }
    plan.fields = normalized;

    core::CompoundMemoryLayout layout;
    if (!can_estimate(type, normalized, count, layout)) {
        plan.state = ReadState::OverBudget;
        plan.note = "Compound 读取内存大小计算溢出。";
        return plan;
    }
    plan.record_size = layout.record_size;
    plan.temporary_bytes = layout.temporary_bytes;
    plan.final_bytes = layout.final_bytes;
    plan.total_bytes = layout.total_bytes;
    if (budget_exceeded(count, cfg.resource.max_read_elements)) {
        plan.state = ReadState::OverBudget;
        plan.note = "Compound 读取记录数量 " + format_count(count) + " 超过单次上限 " +
                    limit_text(cfg.resource.max_read_elements) + "。";
        return plan;
    }
    {
        const auto array_budget = check_compound_array_elements(
            type, normalized, count, cfg.resource.max_read_elements);
        if (array_budget.overflow) {
            plan.state = ReadState::OverBudget;
            plan.note = "Compound Array 成员 '" + array_budget.field + "' 基础元素数量计算溢出。";
            return plan;
        }
        if (array_budget.exceeded) {
            plan.state = ReadState::OverBudget;
            plan.note = "Compound Array 成员 '" + array_budget.field + "' 基础元素数量 " +
                        format_count(array_budget.values) + "（记录 " + format_count(count) +
                        " × 内部元素）超过单次上限 " +
                        limit_text(cfg.resource.max_read_elements) + "。";
            return plan;
        }
    }
    if (budget_exceeded(layout.total_bytes, cfg.resource.max_read_bytes)) {
        plan.state = ReadState::OverBudget;
        plan.note = "Compound 读取需要 " + format_count(layout.total_bytes) +
                    " 字节（临时记录缓冲 " + format_count(layout.temporary_bytes) +
                    " 字节 + 字段结果缓冲 " + format_count(layout.final_bytes) +
                    " 字节），超过读取字节预算 " + byte_limit_text(cfg.resource.max_read_bytes) +
                    "。";
        return plan;
    }
    plan.state = ReadState::Success;
    plan.read_allowed = true;
    return plan;
}

CompoundPlan plan_compound_attribute(const core::AttributeInfo &info,
                                     const CompoundViewState &state, bool explicit_detail,
                                     const AppSettings &cfg) {
    CompoundPlan plan;
    const auto &type = info.type;
    const auto &space = info.space;
    const uint64_t max_elements =
        explicit_detail ? cfg.resource.attr_explicit_elements : cfg.resource.attr_preview_elements;
    const uint64_t max_bytes =
        explicit_detail ? cfg.resource.attr_explicit_bytes : cfg.resource.attr_preview_bytes;
    plan.limits.max_elements = max_elements;
    plan.limits.max_bytes = max_bytes;
    plan.limits.max_vlen_alloc_bytes = cfg.resource.max_vlen_alloc_bytes;
    plan.limits.allow_vlen = false;
    plan.limits.allow_unbounded_vlen = false;

    if (type.type_class != TypeClass::Compound) {
        plan.state = ReadState::Unsupported;
        plan.note = "属性不是 Compound 类型。";
        return plan;
    }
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
        plan.record_view_supported = false;
        plan.state = ReadState::Unsupported;
        plan.note = "Rank " + std::to_string(space.rank) +
                    "+ Compound Attribute（形状 " + shape_note(space) +
                    "）仅展示完整类型结构与 Shape，暂不读取内容。";
        return plan;
    }
    plan.record_view_supported = true;
    const bool scalar = space.is_scalar();
    const uint64_t records = scalar ? 1 : space.dims[0];
    plan.total_records = records;
    plan.start = 0;
    plan.count = records;

    std::vector<std::string> normalized;
    std::set<std::string> seen;
    for (const std::string &name : state.fields) {
        if (!seen.insert(name).second) continue;
        if (!compound_field_is_supported(type, name)) continue;
        normalized.push_back(name);
    }

    if (normalized.empty()) {
        plan.state = ReadState::Success;
        plan.empty_selection = true;
        plan.read_allowed = false;
        if (compound_default_fields(type).empty()) {
            plan.note = "该 Compound 属性不包含可读取的成员；仅展示完整类型结构。";
        } else {
            plan.note = "未选择任何字段：不读取属性内容，仅展示类型结构。";
        }
        return plan;
    }
    plan.fields = normalized;

    core::CompoundMemoryLayout layout;
    if (!can_estimate(type, normalized, records, layout)) {
        plan.state = ReadState::OverBudget;
        plan.note = "Compound 属性读取内存大小计算溢出。";
        return plan;
    }
    plan.record_size = layout.record_size;
    plan.temporary_bytes = layout.temporary_bytes;
    plan.final_bytes = layout.final_bytes;
    plan.total_bytes = layout.total_bytes;

    const auto array_budget =
        check_compound_array_elements(type, normalized, records, max_elements);
    if (array_budget.overflow) {
        plan.state = ReadState::OverBudget;
        plan.note = "Compound Array 成员 '" + array_budget.field + "' 基础元素数量计算溢出。";
        return plan;
    }
    std::string over_reason =
        "Compound 属性内容（" + format_count(records) + " 条记录，需要 " +
        format_count(layout.total_bytes) + " 字节：临时记录缓冲 " +
        format_count(layout.temporary_bytes) + " 字节 + 字段结果缓冲 " +
        format_count(layout.final_bytes) + " 字节）";
    if (array_budget.exceeded) {
        over_reason += "；Array 成员 '" + array_budget.field + "' 基础元素数量 " +
                       format_count(array_budget.values) + " 超过单次上限";
    }
    const bool over_elements =
        budget_exceeded(records, max_elements) || array_budget.exceeded;
    const bool over_bytes = budget_exceeded(layout.total_bytes, max_bytes);
    if (over_elements || over_bytes) {
        if (!explicit_detail) {
            plan.state = ReadState::NeedsExplicit;
            plan.note = over_reason + " 超过自动预览预算（" + limit_text(max_elements) +
                        " 元素 / " + byte_limit_text(max_bytes) + "），请显式打开属性详情读取";
        } else {
            plan.state = ReadState::OverBudget;
            plan.note = over_reason + " 超过单次可读上限（" + limit_text(max_elements) +
                        " 元素 / " + byte_limit_text(max_bytes) + "）。";
        }
        return plan;
    }
    plan.state = ReadState::Success;
    plan.read_allowed = true;
    return plan;
}

Paged1DNav compound_record_nav(const core::SpaceInfo &space, const CompoundViewState &state) {
    RangeViewState range;
    range.kind = RangeViewKind::Page1D;
    range.page_size = state.page_size;
    range.start = state.record_start;
    return paged_1d_nav(space, range);
}

uint64_t compound_prev_start(const Paged1DNav &nav) { return paged_prev_start(nav); }
uint64_t compound_next_start(const Paged1DNav &nav) { return paged_next_start(nav); }
uint64_t compound_last_start(const Paged1DNav &nav) { return paged_last_start(nav); }

std::string compound_cell_display(const core::TypeInfo &type, const core::DataBuffer &buffer,
                                  size_t index) {
    if (type.type_class == TypeClass::Array) {
        uint64_t base = 0;
        if (!core::value_flat_index(type, static_cast<uint64_t>(index), 0, base)) return {};
        if (base > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) return {};
        return format_array_summary(type, buffer, static_cast<size_t>(base));
    }
    if (type.type_class == TypeClass::String) {
        if (index >= buffer.strings.size()) return {};
        const DecodedString decoded = decode_string(buffer.strings[index], type);
        return single_line_text(decoded.display);
    }
    return format_value(type, buffer, index, false);
}

std::string compound_cell_detail(const core::TypeInfo &type, const core::DataBuffer &buffer,
                                 size_t index) {
    if (type.type_class == TypeClass::Array) {
        uint64_t base = 0;
        if (!core::value_flat_index(type, static_cast<uint64_t>(index), 0, base)) return {};
        if (base > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) return {};
        return format_array_detail(type, buffer, static_cast<size_t>(base));
    }
    return compound_cell_display(type, buffer, index);
}

std::string compound_cell_value(const core::TypeInfo &type, const core::DataBuffer &buffer,
                                size_t index) {
    if (type.type_class == TypeClass::Array) {
        uint64_t base = 0;
        if (!core::value_flat_index(type, static_cast<uint64_t>(index), 0, base)) return {};
        if (base > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) return {};
        return format_array_full(type, buffer, static_cast<size_t>(base));
    }
    if (type.type_class == TypeClass::String) {
        if (index >= buffer.strings.size()) return {};
        return decode_string(buffer.strings[index], type).logical;
    }
    return format_value(type, buffer, index, false);
}

std::string escape_tsv_cell(std::string_view text) {
    bool needs_quote = false;
    for (char c : text) {
        if (c == '\t' || c == '\n' || c == '\r' || c == '"' || c == '\\' || c == '\0') {
            needs_quote = true;
            break;
        }
    }
    if (!needs_quote) return std::string(text);
    std::string out;
    out.reserve(text.size() + 4);
    out.push_back('"');
    for (char c : text) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\t': out += "\\t"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\0': out += "\\0"; break;
            default: out.push_back(c); break;
        }
    }
    out.push_back('"');
    return out;
}

std::string compound_cell_tsv(const core::TypeInfo &type, const core::DataBuffer &buffer,
                              size_t index) {
    return escape_tsv_cell(compound_cell_value(type, buffer, index));
}

std::string compound_rows_tsv(const core::CompoundRead &read,
                              const std::vector<std::string> &display_fields,
                              uint64_t first_record_index) {
    std::string out;
    if (read.state != ReadState::Success || read.count == 0 || read.fields.empty()) return out;
    out += "Index";
    for (const std::string &name : display_fields) out += '\t' + escape_tsv_cell(name);
    out += '\n';

    std::vector<const core::CompoundFieldBuffer *> ordered;
    ordered.reserve(display_fields.size());
    for (const std::string &name : display_fields) {
        const core::CompoundFieldBuffer *found = nullptr;
        for (const auto &field : read.fields) {
            if (field.name == name) {
                found = &field;
                break;
            }
        }
        ordered.push_back(found);
    }
    for (uint64_t i = 0; i < read.count; ++i) {
        out += std::to_string(first_record_index + i);
        for (const auto *field : ordered) {
            out += '\t';
            if (field && i < field->data.size()) {
                out += compound_cell_tsv(field->type, field->data, static_cast<size_t>(i));
            }
        }
        out += '\n';
    }
    return out;
}

ObjectPreview make_compound_preview(const core::TypeInfo &type, const core::SpaceInfo &space,
                                    const core::CompoundRead &read, const AppSettings &config) {
    if (read.state != ReadState::Success) {
        return make_state_preview(read.state, read.message);
    }
    ObjectPreview preview;
    preview.kind = PreviewKind::Compound;
    if (read.fields.empty()) {
        preview.text = "Compound（" + std::to_string(type.members.size()) + " 成员，未选择字段）";
        preview.detail = "空字段选择不读取内容";
        return preview;
    }
    preview.has_value_for_copy = true;
    std::string compact;
    const size_t rows = static_cast<size_t>(std::min<uint64_t>(read.count, read.scalar_space ? 1 : 8));
    const bool all_rows = read.scalar_space ||
                          (read.start == 0 && read.count == read.total_records &&
                           rows == static_cast<size_t>(read.count));
    const bool all_fields = !type.truncated && read.fields.size() == type.members.size();
    preview.has_full_value = all_rows && all_fields;
    // Record separators and string escaping differ between display and copy.
    // Only an actual array summary omits values from a complete record.
    const bool summarized = std::any_of(read.fields.begin(), read.fields.end(), [](const auto &field) {
        const auto &dims = field.type.array_dims;
        return field.type.type_class == TypeClass::Array &&
               (dims.size() != 1 || dims.front() > kArrayCellInlineLimit);
    });
    for (size_t r = 0; r < rows; ++r) {
        if (r) {
            compact += " | ";
            if (preview.has_full_value) preview.full_value += '\n';
        }
        std::string row_text;
        for (size_t f = 0; f < read.fields.size(); ++f) {
            const auto &field = read.fields[f];
            if (f) {
                row_text += ", ";
                if (preview.has_full_value) preview.full_value += ", ";
            }
            const auto display = compound_cell_display(field.type, field.data, r);
            row_text += field.name + "=" + display;
            if (!preview.has_full_value) continue;
            preview.full_value += field.name + "=";
            if (field.type.type_class == TypeClass::Array || field.type.type_class == TypeClass::String)
                preview.full_value += compound_cell_value(field.type, field.data, r);
            else
                preview.full_value += display;
        }
        compact += single_line_text(row_text);
    }
    const auto truncated = utf8_truncate_codepoints(compact, config.display.list_text_chars);
    preview.text = truncated.text;
    preview.truncated = truncated.truncated || !preview.has_full_value || summarized;
    if (truncated.truncated || !all_rows) preview.text += "…";
    if (!all_rows) {
        preview.detail = "仅显示前 " + format_count(rows) + " 条记录（共 " +
                         format_count(read.total_records) + " 条）";
    }
    if (!all_fields) {
        if (!preview.detail.empty()) preview.detail += " · ";
        preview.detail += "仅含可读取字段";
    }
    (void)space;
    return preview;
}

} // namespace h5b::viewer
