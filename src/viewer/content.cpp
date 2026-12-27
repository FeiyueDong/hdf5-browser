#include "viewer/content.hpp"

#include "viewer/format.hpp"
#include "viewer/range_view.hpp"
#include "viewer/text.hpp"

#include <algorithm>
#include <limits>

namespace h5b::viewer {
namespace {

using core::ReadState;
using core::ReadLimits;
using core::SpaceInfo;
using core::SpaceClass;

bool multiply_u64(uint64_t a, uint64_t b, uint64_t &out) {
    return core::checked_mul_u64(a, b, out);
}

ReadLimits base_limits(const AppSettings &config) {
    ReadLimits limits;
    limits.max_elements = config.resource.max_read_elements;
    limits.max_bytes = config.resource.max_read_bytes;
    limits.max_vlen_alloc_bytes = config.resource.max_vlen_alloc_bytes;
    limits.allow_unbounded_vlen = false;
    return limits;
}

std::string limit_text(uint64_t limit) {
    return limit == 0 ? "不限" : format_count(limit);
}

std::string byte_limit_text(uint64_t limit) {
    return limit == 0 ? "不限" : format_byte_size(limit);
}

ContentPlan failure_plan(ContentPresentation presentation, ReadState state, std::string note) {
    ContentPlan plan;
    plan.presentation = presentation;
    plan.pre_state = state;
    plan.note = std::move(note);
    plan.read_allowed = false;
    return plan;
}

bool simple_selection_is_full(const SpaceInfo &space, const core::DataSelection &selection) {
    if (space.space_class != SpaceClass::Simple) return true;
    if (selection.count != space.dims) return false;
    for (uint64_t v : selection.start) {
        if (v != 0) return false;
    }
    return true;
}

std::string shape_note(const SpaceInfo &space) { return core::format_shape_text(space); }

} // namespace

core::DataSelection prefix_selection(const SpaceInfo &space, uint64_t budget_elements) {
    core::DataSelection selection;
    if (space.space_class != SpaceClass::Simple || space.count_overflow || space.dims.empty())
        return selection;
    selection.start.assign(space.dims.size(), 0);
    if (budget_elements == 0) {
        // Unified 0=unlimited convention: select the complete space.
        selection.count = space.dims;
        return selection;
    }
    selection.count.assign(space.dims.size(), 0);
    uint64_t remaining = budget_elements;
    for (size_t idx = space.dims.size(); idx-- > 0;) {
        const uint64_t dim = space.dims[idx];
        const uint64_t take = std::min(dim, remaining);
        selection.count[idx] = take;
        if (take > 0) {
            remaining = std::max<uint64_t>(1, remaining / take);
        } else {
            remaining = 1;
        }
    }
    return selection;
}

// ---------------------------------------------------------------------------
// Dataset planning
// ---------------------------------------------------------------------------

ContentPlan plan_dataset_content(const core::DatasetInfo &info, const AppSettings &cfg) {
    const auto &type = info.type;
    const auto &space = info.space;

    if (info.content_read_blocked) {
        return failure_plan(ContentPresentation::Property, ReadState::Blocked,
                            info.content_block_reason.empty() ? "按访问策略仅展示元数据"
                                                              : info.content_block_reason);
    }
    if (type.type_class == core::TypeClass::Compound) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "Compound 复合数据使用独立 Compound Viewer，不进入普通数值/字符串视图。");
    }
    if (type.type_class == core::TypeClass::Array) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "Array 数组数据类型使用独立 Array Viewer，不进入普通数值/字符串视图。");
    }
    const auto value_kind = core::supported_value_kind(type);
    if (!value_kind) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "暂不支持读取该类型的内容（本轮展示类型结构与元数据）。");
    }
    if (space.space_class == SpaceClass::Unknown)
        return failure_plan(ContentPresentation::Property, ReadState::Error,
                            "数据空间信息无效，无法读取内容。");
    if (space.count_overflow)
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "数据空间元素数量超出可计算范围。");
    if (space.space_class == SpaceClass::Null) {
        return failure_plan(ContentPresentation::Empty, ReadState::Empty,
                            "Null Dataspace：对象没有任何数据空间（不等同于 0 或空数组）。");
    }
    if (space.space_class == SpaceClass::Simple && space.element_count == 0) {
        return failure_plan(ContentPresentation::Empty, ReadState::Empty,
                            "空数组（元素数量为 0）。");
    }

    const bool is_string = (value_kind == core::ValueKind::String);
    const bool vlen = is_string && type.variable_length;

    if (space.space_class == SpaceClass::Scalar) {
        ContentPlan plan;
        plan.limits = base_limits(cfg);
        plan.expected_elements = 1;
        plan.presentation = is_string ? ContentPresentation::Text : ContentPresentation::Scalar;
        if (is_string) {
            if (vlen) {
                plan.limits.max_elements = 1;
                plan.limits.max_vlen_alloc_bytes = cfg.resource.max_vlen_alloc_bytes;
                plan.limits.max_bytes = cfg.resource.max_read_bytes;
            } else {
                if (budget_exceeded(type.size, cfg.resource.max_read_bytes)) {
                    return failure_plan(ContentPresentation::Text, ReadState::OverBudget,
                                        "文本大小 " + format_count(type.size) +
                                            " 字节，超过读取字节上限 " +
                                            byte_limit_text(cfg.resource.max_read_bytes) + "。");
                }
                plan.limits.max_elements = 1;
                plan.limits.max_bytes = cfg.resource.max_read_bytes;
            }
        } else {
            plan.limits.max_elements = 1;
        }
        return plan;
    }

    if (space.space_class != SpaceClass::Simple) {
        return failure_plan(ContentPresentation::Property, ReadState::Error,
                            "无法识别的数据空间类别。");
    }

    const int rank = space.rank;
    if (rank <= 0) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "秩为 0 的 Simple 数据空间暂不支持内容查看。");
    }

    if (is_string) {
        if (rank > 2) {
            return failure_plan(
                ContentPresentation::Property, ReadState::Unsupported,
                "高维字符串数组（" + std::to_string(rank) + " 维，形状 " + shape_note(space) +
                    "）：本轮仅展示元数据。");
        }
        const uint64_t budget = vlen ? cfg.resource.vlen_string_preview_elements
                                     : cfg.resource.string_preview_elements;
        uint64_t max_elements = budget;
        if (!vlen) {
            if (budget_exceeded(type.size, cfg.resource.max_read_bytes)) {
                return failure_plan(ContentPresentation::Property, ReadState::OverBudget,
                                    "单个固定字符串元素 " + format_count(type.size) +
                                        " 字节，超过读取字节上限 " +
                                        byte_limit_text(cfg.resource.max_read_bytes) + "。");
            }
            if (cfg.resource.max_read_bytes != 0) {
                const uint64_t by_bytes = std::max<uint64_t>(
                    1, cfg.resource.max_read_bytes / std::max<size_t>(1, type.size));
                max_elements = max_elements == 0 ? by_bytes
                                                 : std::min<uint64_t>(max_elements, by_bytes);
            }
        }
        ContentPlan plan;
        plan.presentation = ContentPresentation::StringTable;
        plan.limits = base_limits(cfg);
        plan.limits.max_elements = max_elements;
        plan.limits.max_bytes = cfg.resource.max_read_bytes;
        plan.limits.max_vlen_alloc_bytes = cfg.resource.max_vlen_alloc_bytes;
        plan.selection.start.assign(static_cast<size_t>(rank), 0);
        plan.selection.count.assign(static_cast<size_t>(rank), 0);
        auto capped = [&](uint64_t dim, uint64_t cap) {
            if (cap == 0) return dim;
            return std::min<uint64_t>(dim, cap);
        };
        if (rank == 1) {
            plan.selection.count[0] =
                max_elements == 0 ? space.dims[0] : std::min<uint64_t>(space.dims[0], max_elements);
        } else {
            const uint64_t max_cols_cap = cfg.resource.string_preview_cols;
            uint64_t cols = capped(space.dims[1],
                                   max_cols_cap == 0 ? 0 : std::min<uint64_t>(max_cols_cap, max_elements == 0 ? max_cols_cap : max_elements));
            if (max_elements != 0 && max_elements < cols) cols = max_elements;
            if (cols == 0) cols = 1;
            uint64_t rows_limit = cfg.resource.string_preview_rows;
            if (max_elements != 0) {
                const uint64_t by_elems = std::max<uint64_t>(1, max_elements / cols);
                rows_limit = rows_limit == 0 ? by_elems : std::min(rows_limit, by_elems);
            }
            const uint64_t rows = capped(space.dims[0], rows_limit);
            plan.selection.count[0] = rows;
            plan.selection.count[1] = cols;
        }
        plan.selection_is_partial = !simple_selection_is_full(space, plan.selection);
        plan.expected_elements = 1;
        for (uint64_t c : plan.selection.count) plan.expected_elements *= c;
        return plan;
    }

    // Numeric arrays (rank 1..N): paged / matrix window / generic 2D slice.
    return plan_dataset_range(info, default_range_state(info, cfg), cfg);
}

ContentPlan plan_dataset_preview(const core::DatasetInfo &info, const AppSettings &cfg) {
    const auto &type = info.type;
    const auto &space = info.space;

    if (info.content_read_blocked) {
        return failure_plan(ContentPresentation::Property, ReadState::Blocked,
                            info.content_block_reason.empty() ? "按访问策略仅展示元数据"
                                                              : info.content_block_reason);
    }
    if (type.type_class == core::TypeClass::Compound) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "Compound 复合数据使用独立 Compound Viewer 预览。");
    }
    if (type.type_class == core::TypeClass::Array) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "Array 数组数据类型使用独立 Array Viewer 预览。");
    }
    const auto value_kind = core::supported_value_kind(type);
    if (!value_kind) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "暂不支持预览该类型的内容");
    }
    if (space.space_class == SpaceClass::Unknown)
        return failure_plan(ContentPresentation::Property, ReadState::Error, "数据空间信息无效");
    if (space.count_overflow)
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "元素数量超出可计算范围");
    if (space.space_class == SpaceClass::Null) {
        return failure_plan(ContentPresentation::Empty, ReadState::Empty,
                            "Null Dataspace（无数据空间）");
    }
    if (space.space_class == SpaceClass::Simple && space.element_count == 0) {
        return failure_plan(ContentPresentation::Empty, ReadState::Empty, "空数组（0 个元素）");
    }

    const bool is_string = (value_kind == core::ValueKind::String);
    const bool vlen = is_string && type.variable_length;

    ContentPlan plan;
    plan.limits.max_elements = cfg.resource.list_elements;
    plan.limits.max_bytes = cfg.resource.list_read_bytes;
    plan.limits.max_vlen_alloc_bytes = cfg.resource.list_vlen_alloc_bytes;
    plan.limits.allow_unbounded_vlen = false;

    if (space.space_class == SpaceClass::Scalar) {
        plan.expected_elements = 1;
        plan.limits.max_elements = 1;
        if (is_string && !vlen) {
            if (budget_exceeded(type.size, cfg.resource.list_read_bytes)) {
                return failure_plan(ContentPresentation::Property, ReadState::OverBudget,
                                    "长文本（" + format_count(type.size) + " 字节）");
            }
            if (cfg.resource.list_read_bytes != 0) {
                plan.limits.max_bytes = std::max<uint64_t>(cfg.resource.list_read_bytes, type.size);
            }
        }
        if (vlen) plan.limits.max_vlen_alloc_bytes = cfg.resource.list_vlen_alloc_bytes;
        plan.presentation = is_string ? ContentPresentation::Text : ContentPresentation::Scalar;
        return plan;
    }
    if (space.space_class != SpaceClass::Simple) {
        return failure_plan(ContentPresentation::Property, ReadState::Error, "无法识别的数据空间");
    }

    uint64_t budget = cfg.resource.list_elements;
    if (is_string && !vlen) {
        if (budget_exceeded(type.size, cfg.resource.list_read_bytes)) {
            return failure_plan(ContentPresentation::Property, ReadState::OverBudget,
                                "固定字符串元素过大（" + format_count(type.size) + " 字节）");
        }
        if (cfg.resource.list_read_bytes != 0) {
            const uint64_t by_bytes = std::max<uint64_t>(
                1, cfg.resource.list_read_bytes / std::max<size_t>(1, type.size));
            budget = budget == 0 ? by_bytes : std::min<uint64_t>(budget, by_bytes);
        }
    }
    plan.selection = prefix_selection(space, budget);
    plan.expected_elements = 1;
    for (uint64_t c : plan.selection.count) plan.expected_elements *= c;
    if (plan.expected_elements == 0)
        return failure_plan(ContentPresentation::Empty, ReadState::Empty, "空数组（0 个元素）");
    plan.limits.max_elements = budget;
    plan.selection_is_partial = !simple_selection_is_full(space, plan.selection);
    plan.presentation = is_string ? ContentPresentation::StringTable
                                  : ContentPresentation::NumericTable;
    return plan;
}

// ---------------------------------------------------------------------------
// Attribute planning
// ---------------------------------------------------------------------------

ContentPlan plan_attribute_content(const core::AttributeInfo &info, bool explicit_detail,
                                   const AppSettings &settings) {
    return plan_attribute_content(info, explicit_detail, false, settings);
}

ContentPlan plan_attribute_content(const core::AttributeInfo &info, bool explicit_detail,
                                   bool allow_vlen_explicit, const AppSettings &cfg) {
    const auto &type = info.type;
    const auto &space = info.space;

    if (type.type_class == core::TypeClass::Compound) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "Compound 属性使用独立 Compound 模型与视图读取。");
    }
    if (type.type_class == core::TypeClass::Array) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "Array 属性使用独立 Array 模型与视图读取。");
    }
    const auto value_kind = core::supported_value_kind(type);
    if (!value_kind) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "暂不支持读取该属性类型的内容（仅展示描述）。");
    }
    const core::TypeInfo *base_type = core::value_base_type(type);
    const size_t element_size = base_type ? base_type->size : type.size;
    if (space.space_class == SpaceClass::Unknown)
        return failure_plan(ContentPresentation::Property, ReadState::Error,
                            "属性数据空间信息无效。");
    if (space.count_overflow)
        return failure_plan(ContentPresentation::Property, ReadState::OverBudget,
                            "属性元素数量超出可计算范围。");
    if (space.space_class == SpaceClass::Null) {
        return failure_plan(ContentPresentation::Empty, ReadState::Empty,
                            "Null Dataspace（无数据空间）。");
    }
    if (space.space_class == SpaceClass::Simple && space.element_count == 0) {
        return failure_plan(ContentPresentation::Empty, ReadState::Empty, "空数组（0 个元素）。");
    }

    const bool is_string = (value_kind == core::ValueKind::String);
    const bool vlen = is_string && type.variable_length;
    const uint64_t elements = space.space_class == SpaceClass::Scalar ? 1 : space.element_count;

    // Attribute reads are always full-value reads (H5Aread has no hyperslab
    // selection), so budget checks happen before any H5Aread call.
    const uint64_t max_elements = explicit_detail ? cfg.resource.attr_explicit_elements
                                                  : cfg.resource.attr_preview_elements;
    const uint64_t max_bytes = explicit_detail ? cfg.resource.attr_explicit_bytes
                                               : cfg.resource.attr_preview_bytes;

    if (is_string && vlen) {
        ContentPlan plan;
        plan.presentation = space.space_class == SpaceClass::Scalar
                                ? ContentPresentation::Text
                                : ContentPresentation::StringTable;
        plan.expected_elements = elements;
        plan.requires_explicit = true;
        if (!explicit_detail) {
            plan.pre_state = ReadState::NeedsExplicit;
            plan.note = "可变长度属性默认不自动读取";
            plan.read_allowed = false;
            return plan;
        }
        if (!allow_vlen_explicit) {
            plan.pre_state = ReadState::NeedsExplicit;
            plan.note = "可变长度属性内容大小无法预先严格限制，请显式点击“读取内容”。";
            plan.read_allowed = false;
            return plan;
        }
        if (budget_exceeded(elements, cfg.resource.attr_explicit_vlen_elements)) {
            plan.pre_state = ReadState::OverBudget;
            plan.note = "可变长度属性元素数量 " + format_count(elements) + " 超过上限 " +
                        limit_text(cfg.resource.attr_explicit_vlen_elements) + "。";
            plan.read_allowed = false;
            return plan;
        }
        plan.limits.max_elements = cfg.resource.attr_explicit_vlen_elements;
        plan.limits.max_bytes = cfg.resource.attr_explicit_bytes;
        plan.limits.allow_unbounded_vlen = true;
        plan.read_allowed = true;
        return plan;
    }

    uint64_t bytes = 0;
    if (!multiply_u64(elements, element_size, bytes)) {
        return failure_plan(ContentPresentation::Property, ReadState::OverBudget,
                            "属性字节数计算溢出。");
    }
    if (budget_exceeded(elements, max_elements) || budget_exceeded(bytes, max_bytes)) {
        if (!explicit_detail) {
            return failure_plan(ContentPresentation::Property, ReadState::NeedsExplicit,
                                "属性内容超过自动预览预算（" + format_count(elements) +
                                    " 个元素，" + format_count(bytes) + " 字节）");
        }
        return failure_plan(ContentPresentation::Property, ReadState::OverBudget,
                            "属性内容（" + format_count(elements) + " 个元素，" +
                                format_count(bytes) + " 字节）超过单次可读上限（" +
                                limit_text(max_elements) + " 元素 / " +
                                limit_text(max_bytes) + " 字节）。");
    }
    if (space.space_class == SpaceClass::Simple && space.rank > 2) {
        return failure_plan(ContentPresentation::Property, ReadState::Unsupported,
                            "高维属性数组（" + std::to_string(space.rank) + " 维，形状 " +
                                shape_note(space) + "）仅展示元数据。");
    }

    ContentPlan plan;
    plan.limits.max_elements = max_elements;
    plan.limits.max_bytes = max_bytes;
    plan.limits.max_vlen_alloc_bytes = max_bytes;
    plan.expected_elements = elements;
    plan.selection = core::full_selection(space);
    plan.selection_is_partial = false;
    if (space.space_class == SpaceClass::Scalar) {
        plan.presentation = is_string ? ContentPresentation::Text : ContentPresentation::Scalar;
    } else {
        plan.presentation =
            is_string ? ContentPresentation::StringTable : ContentPresentation::NumericTable;
    }
    if (!explicit_detail) plan.requires_explicit = true; // still needs explicit click to inspect
    return plan;
}

// ---------------------------------------------------------------------------
// Preview models
// ---------------------------------------------------------------------------

ObjectPreview make_pending_preview() {
    ObjectPreview preview;
    preview.kind = PreviewKind::Pending;
    preview.text = "…";
    return preview;
}

ObjectPreview make_state_preview(PreviewKind kind, std::string text, std::string detail,
                                 bool is_error) {
    ObjectPreview preview;
    preview.kind = kind;
    preview.text = std::move(text);
    preview.detail = std::move(detail);
    preview.is_error = is_error;
    return preview;
}

ObjectPreview make_state_preview(ReadState state, const std::string &message) {
    switch (state) {
        case ReadState::Empty:
            return make_state_preview(PreviewKind::Empty, "空数据", message, false);
        case ReadState::Blocked:
            return make_state_preview(PreviewKind::Blocked, "访问受限", message, false);
        case ReadState::Unsupported:
            return make_state_preview(PreviewKind::Unsupported, "暂不支持", message, false);
        case ReadState::OverBudget:
            return make_state_preview(PreviewKind::OverBudget, "超出预算", message, false);
        case ReadState::InvalidRange:
            return make_state_preview(PreviewKind::Error, "范围无效", message, true);
        case ReadState::NeedsExplicit:
            return make_state_preview(PreviewKind::NeedsExplicit, "需显式读取", message, false);
        case ReadState::Error:
            return make_state_preview(PreviewKind::Error, "读取失败", message, true);
        case ReadState::Success:
            break;
    }
    return make_state_preview(PreviewKind::Error, "读取失败", message, true);
}

namespace {

struct TruncatedText {
    std::string text;
    bool truncated = false;
};

TruncatedText truncate_with_ellipsis(const std::string &text, size_t max_codepoints) {
    const auto result = utf8_truncate_codepoints(text, max_codepoints);
    TruncatedText out;
    out.text = result.text;
    out.truncated = result.truncated;
    if (result.truncated) out.text += "…";
    return out;
}

std::string join_diagnostics(const std::vector<std::string> &notes) {
    std::string out;
    for (const auto &note : notes) {
        if (note.empty()) continue;
        if (!out.empty()) out += "；";
        out += note;
    }
    return out;
}

} // namespace

ObjectPreview make_value_preview(const core::TypeInfo &type, const core::SpaceInfo &space,
                                 const core::DataRead &read, const AppSettings &config) {
    if (read.state != ReadState::Success) {
        return make_state_preview(read.state, read.message);
    }
    ObjectPreview preview;
    preview.has_value_for_copy = true;

    const auto &data = read.data;
    const bool is_string = (data.kind == core::ValueKind::String);

    if (read.scalar_space) {
        if (!is_string) {
            const std::string full = format_value(type, data, 0, false);
            const std::string compact = format_value(type, data, 0, true);
            preview.kind = PreviewKind::Scalar;
            preview.text = compact.empty() ? full : compact;
            preview.full_value = full;
            preview.has_full_value = true;
            if (!compact.empty() && compact != full) preview.detail = "完整精度：" + full;
            return preview;
        }
        if (data.strings.empty()) {
            preview.kind = PreviewKind::Text;
            preview.text = "（空字符串）";
            preview.full_value.clear();
            preview.has_full_value = true;
            return preview;
        }
        const DecodedString decoded = decode_string(data.strings[0], type);
        const std::string single = single_line_text(decoded.display);
        const auto truncated = truncate_with_ellipsis(single, config.display.list_text_chars);
        preview.kind = PreviewKind::Text;
        preview.text = truncated.text.empty() ? "（空字符串）" : truncated.text;
        preview.truncated = truncated.truncated;
        preview.full_value = decoded.logical;
        preview.has_full_value = true;
        preview.detail = decoded_string_diagnostics(decoded);
        return preview;
    }

    const size_t count = data.size();
    const bool full_selection = read.selection_is_full;

    if (!is_string) {
        std::string compact_text;
        std::string full_text;
        for (size_t i = 0; i < count; ++i) {
            if (i) {
                compact_text += ", ";
                full_text += ", ";
            }
            compact_text += format_value(type, data, i, true);
            full_text += format_value(type, data, i, false);
        }
        preview.kind = PreviewKind::NumericArray;
        if (!full_selection) compact_text += " …";
        const auto truncated = truncate_with_ellipsis(single_line_text(compact_text),
                                                      std::max<size_t>(config.display.list_text_chars, 160));
        preview.text = truncated.text;
        preview.truncated = truncated.truncated || !full_selection;
        preview.has_full_value = full_selection;
        if (full_selection) preview.full_value = full_text;
        if (!full_selection) {
            preview.detail = "仅显示前 " + format_count(count) + " 个元素（共 " +
                             format_count(space.element_count) + " 个）";
        }
        return preview;
    }

    // String array preview.
    std::vector<std::string> notes;
    std::string joined;
    std::string full_join;
    bool element_truncated = false;
    const size_t per_element_chars = config.display.list_array_string_chars;
    for (size_t i = 0; i < count; ++i) {
        const DecodedString decoded = decode_string(data.strings[i], type);
        const std::string diagnostics = decoded_string_diagnostics(decoded);
        if (!diagnostics.empty() &&
            std::find(notes.begin(), notes.end(), diagnostics) == notes.end()) {
            notes.push_back(diagnostics);
        }
        const std::string single = single_line_text(decoded.display);
        const auto truncated = truncate_with_ellipsis(single, per_element_chars);
        if (truncated.truncated) element_truncated = true;
        if (i) {
            joined += " | ";
            full_join += "\n";
        }
        joined += truncated.text;
        full_join += decoded.logical;
    }
    preview.kind = PreviewKind::StringArray;
    if (!full_selection) joined += " …";
    const auto truncated = truncate_with_ellipsis(single_line_text(joined),
                                                  std::max<size_t>(config.display.list_text_chars, 160));
    preview.text = truncated.text;
    preview.truncated = truncated.truncated || element_truncated || !full_selection;
    preview.has_full_value = full_selection;
    if (full_selection) preview.full_value = full_join;
    std::string detail;
    if (!full_selection) {
        detail = "仅显示前 " + format_count(count) + " 个元素（共 " +
                 format_count(space.element_count) + " 个）";
    }
    const std::string diagnostics = join_diagnostics(notes);
    if (!diagnostics.empty()) {
        if (!detail.empty()) detail += "；";
        detail += diagnostics;
    }
    preview.detail = detail;
    return preview;
}

} // namespace h5b::viewer
