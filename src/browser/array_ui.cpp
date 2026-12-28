#include "browser/array_ui.hpp"

#include "browser/range_ui.hpp"
#include "browser/theme.hpp"
#include "browser/value_views.hpp"
#include "browser/widgets.hpp"
#include "viewer/array_view.hpp"
#include "viewer/format.hpp"
#include "viewer/range_view.hpp"

#include <algorithm>
#include <functional>

namespace h5b::browser {
namespace {

using core::ReadState;

bool array_state_equal(const viewer::ArrayViewState &a, const viewer::ArrayViewState &b) {
    return a.page_size == b.page_size && a.record_start == b.record_start;
}

ImVec4 read_state_color(ReadState state) {
    switch (state) {
        case ReadState::Error:
        case ReadState::InvalidRange: return error_color();
        case ReadState::Success: return success_color();
        case ReadState::Empty: return muted_color();
        default: return warning_color();
    }
}

void draw_array_type_panel(const core::TypeInfo &type) {
    if (!ImGui::CollapsingHeader("数组类型详情###array_type_info"))
        return;
    uint64_t vpe = 0;
    const bool valid = core::array_values_per_element(type, vpe);
    std::vector<std::pair<std::string, std::string>> rows;
    rows.emplace_back("数组类型", viewer::type_name_short(type));
    rows.emplace_back("内部维度", viewer::array_shape_label(type));
    if (type.super) {
        rows.emplace_back("基础元素类型", viewer::type_name_short(*type.super));
    }
    rows.emplace_back("每个 Array 基础元素数",
                      valid ? viewer::format_count(vpe) : std::string("无效"));
    if (type.size_known) {
        rows.emplace_back("元素存储大小", std::to_string(type.size) + " 字节");
    }
    const core::ArraySupport support = core::analyze_array_type(type);
    if (support.readable) {
        rows.emplace_back("读取支持", "支持（Array 基础类型）");
    } else {
        rows.emplace_back("读取支持", "不支持：" + support.reason);
    }
    draw_key_value_rows(rows);
    if (ImGui::TreeNode("数据类型详情###array_type_details")) {
        draw_type_info(type);
        ImGui::TreePop();
    }
}

void draw_array_detail_panel(app::App &app, const core::TypeInfo &type,
                             const core::DataBuffer &data, size_t base_index,
                             const std::string &copy_context) {
    const std::string detail = viewer::format_array_detail(type, data, base_index);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    ImGui::BeginChild("##array_detail_box", ImVec2(0.0f, 0.0f),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(detail.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (ImGui::Button("复制完整数组##array_copy_full")) {
        app.copy_text(viewer::format_array_full(type, data, base_index),
                      "完整 Array 内容（" + copy_context + "）");
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("按 C 顺序复制完整 Array 内容（包含全部基础元素，不使用表格截断摘要）。");
    }
}

void draw_array_table(app::App &app, app::ArrayUiDraft &draft, const core::TypeInfo &type,
                      const core::DataRead &read, uint64_t first_record, uint64_t total_records,
                      const std::string &copy_context) {
    uint64_t vpe = 0;
    if (!core::array_values_per_element(type, vpe) || vpe == 0) {
        draw_state_box("##array_bad_type", "无法显示 Array", "Array 内部维度无效。",
                       error_color());
        return;
    }
    const uint64_t values = static_cast<uint64_t>(read.data.size());
    if (values % vpe != 0) {
        draw_state_box("##array_bad_size", "无法显示 Array", "读取结果与 Array 维度不一致。",
                       error_color());
        return;
    }
    const uint64_t rows = values / vpe;
    if (rows == 0) {
        draw_state_box("##array_empty_rows", "没有记录", "当前范围没有可显示的 Array 记录。",
                       muted_color());
        return;
    }
    if (draft.selected_record >= rows) draft.selected_record = static_cast<size_t>(rows - 1);
    size_t selected = draft.selected_record;
    const uint64_t end = first_record + rows;

    text_muted("记录 " + viewer::format_count(first_record) + "–" +
               viewer::format_count(end - 1) + " / 共 " + viewer::format_count(total_records) + " 条");
    if (ImGui::Button("复制当前页 TSV##array_copy_tsv")) {
        app.copy_text(viewer::array_rows_tsv(type, read.data, first_record, rows),
                      "当前表格 " + viewer::format_count(rows) + " 条 Array 记录（TSV，" +
                          copy_context + "）");
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("复制当前页每一行的完整 Array 值；Array 文本内部的制表符、换行、引号、"
                        "反斜杠按统一 TSV 规则转义，每行仍为一个字段，不破坏列结构。");
    }
    ImGui::Separator();

    const float visible_rows = static_cast<float>(std::min<uint64_t>(rows, 12));
    const float table_height = std::clamp(36.0f + visible_rows * 24.0f, 140.0f, 380.0f);
    if (ImGui::BeginTable("##array_record_table", 2,
                          ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                              ImGuiTableFlags_Resizable,
                          ImVec2(0.0f, table_height))) {
        ImGui::TableSetupScrollFreeze(1, 1);
        ImGui::TableSetupColumn("索引", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        ImGui::TableSetupColumn("Array（摘要）", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows));
        while (clipper.Step()) {
            for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
                const size_t row = static_cast<size_t>(r);
                uint64_t base64 = 0;
                if (!core::value_flat_index(type, static_cast<uint64_t>(row), 0, base64)) continue;
                const size_t base = static_cast<size_t>(base64);
                const std::string summary = viewer::format_array_summary(type, read.data, base);
                ImGui::TableNextRow();
                ImGui::PushID(r);
                ImGui::TableNextColumn();
                const float row_start_x = ImGui::GetCursorPosX();
                const bool row_selected = row == selected;
                if (ImGui::Selectable("##array_row", row_selected,
                                      ImGuiSelectableFlags_SpanAllColumns |
                                          ImGuiSelectableFlags_AllowOverlap,
                                      ImVec2(0.0f, 0.0f))) {
                    draft.selected_record = row;
                    selected = row;
                }
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::SetCursorPosX(row_start_x);
                ImGui::TextUnformatted(std::to_string(first_record + row).c_str());

                ImGui::TableNextColumn();
                ImGui::TextUnformatted(summary.c_str());
                if (ImGui::BeginPopupContextItem("array_cell_ctx")) {
                    if (ImGui::MenuItem("复制此 Array（完整）")) {
                        app.copy_text(viewer::array_cell_tsv(type, read.data, base),
                                      "记录 " + std::to_string(first_record + row) +
                                          " 的完整 Array 单元格");
                    }
                    ImGui::EndPopup();
                }
                if (ImGui::IsItemHovered()) {
                    std::string tip = "索引 " + std::to_string(first_record + row) +
                                      "：" + summary + "\n" +
                                      viewer::format_array_detail(type, read.data, base);
                    wrapped_tooltip(tip);
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    const uint64_t selected_index = first_record + static_cast<uint64_t>(selected);
    ImGui::TextColored(accent_color(), "选中元素详情：索引 %s",
                       std::to_string(selected_index).c_str());
    ImGui::Separator();
    uint64_t selected_base64 = 0;
    if (!core::value_flat_index(type, static_cast<uint64_t>(selected), 0, selected_base64)) {
        selected_base64 = 0;
    }
    draw_array_detail_panel(app, type, read.data, static_cast<size_t>(selected_base64),
                            copy_context + " 记录 " + std::to_string(selected_index));
    ImGui::Spacing();
}

void draw_array_record_controls(
    app::ArrayUiDraft &draft,
    const core::SpaceInfo &space, viewer::ArrayViewState &state,
    const std::function<bool(const viewer::ArrayViewState &, std::string &)> &apply) {
    const auto nav = viewer::array_record_nav(space, state);
    auto next = state;
    if (draw_paging(nav, draft.start, next.record_start, next.page_size, draft.error) &&
        apply(next, draft.error)) {
        state = next;
        draft.selected_record = 0;
    }
    if (!draft.error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, error_color());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(draft.error.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
}

void sync_array_draft(app::App &app, const std::string &key,
                      const viewer::ArrayViewState &state) {
    if (app.array_draft.key != key) {
        app.array_draft = app::ArrayUiDraft{};
        app.array_draft.key = key;
        app.array_draft.error.clear();
        app.array_draft.selected_record = 0;
        fill_decimal_field(app.array_draft.start, state.record_start);
    }
}

void draw_plan_state(const viewer::ArrayPlan &plan) {
    if (plan.state == ReadState::Success) return;
    draw_state_box("##array_plan_state", viewer::read_state_label(plan.state).c_str(),
                   plan.note, read_state_color(plan.state));
}

} // namespace

void draw_array_dataset_view(app::App &app, doc::FileSession &session) {
    const auto view_ptr = session.dataset_view();
    const auto &desc = session.current_description();
    if (!view_ptr || !view_ptr->info) {
        draw_state_box("##array_no_view", "无法显示 Array", "缺少 Dataset 视图状态。",
                       error_color());
        return;
    }
    const core::DatasetInfo &info = *view_ptr->info;
    if (info.type.type_class != core::TypeClass::Array) {
        draw_state_box("##array_not_array", "无法显示 Array", "该 Dataset 不是 Array 类型。",
                       error_color());
        return;
    }
    const std::string key =
        "s" + std::to_string(session.id()) + "|array_ds|" + desc.path;
    viewer::ArrayViewState state = view_ptr->array;
    sync_array_draft(app, key, state);
    auto apply_state = [&](const viewer::ArrayViewState &next, std::string &error) {
        std::string set_error;
        (void)session.set_array_view_state(next, set_error);
        const auto &fresh = session.dataset_view();
        if (!fresh) {
            error = set_error.empty() ? "Dataset 视图不可用" : set_error;
            return false;
        }
        if (!array_state_equal(fresh->array, next)) {
            error = set_error;
            return false;
        }
        if (fresh->array_plan.state != ReadState::Success) {
            error.clear();
        } else if (!fresh->error.empty()) {
            error.clear();
        }
        return true;
    };

    const viewer::ArrayPlan &live_plan =
        session.dataset_view() ? session.dataset_view()->array_plan : view_ptr->array_plan;
    if (live_plan.metadata_only || (!info.space.is_scalar() && info.space.rank > 1)) {
        draw_state_box(
            "##array_rank_metadata", "仅展示元数据",
            live_plan.note.empty()
                ? "Rank 2+ Array Dataset 仅展示完整类型结构与 Shape，暂不提供内容表格。"
                : live_plan.note,
            warning_color());
        draw_array_type_panel(info.type);
        return;
    }

    if (info.space.space_class == core::SpaceClass::Simple && !info.space.is_scalar()) {
        draw_array_record_controls(app.array_draft, info.space, state,
                                   apply_state);
    }
    const viewer::ArrayPlan &plan =
        session.dataset_view() ? session.dataset_view()->array_plan : view_ptr->array_plan;
    draw_plan_state(plan);
    if (plan.state == ReadState::Success && plan.read_allowed) {
        const auto &fresh = session.dataset_view();
        const core::DataRead &read = fresh ? fresh->array_read : view_ptr->array_read;
        const bool attempted = fresh ? fresh->array_read_attempted : view_ptr->array_read_attempted;
        const std::string read_error = fresh ? fresh->error : view_ptr->error;
        if (!read_error.empty()) {
            draw_state_box("##array_read_error", "读取失败", read_error, error_color());
        } else if (!attempted) {
            draw_info_box("##array_not_loaded", "Array 内容尚未读取。");
        } else if (read.state != ReadState::Success) {
            draw_state_box("##array_read_state", viewer::read_state_label(read.state).c_str(),
                           read.message, read_state_color(read.state));
        } else if (info.space.is_scalar()) {
            draw_array_detail_panel(app, info.type, read.data, 0, "Dataset " + desc.path);
        } else {
            draw_array_table(app, app.array_draft, info.type, read, plan.record_start,
                             plan.total_records, "Dataset " + desc.path);
        }
    }
    ImGui::Spacing();
    draw_array_type_panel(info.type);
}

void draw_array_attribute_content(app::App &app, doc::FileSession &session,
                                  app::AttributeDialogState &dialog,
                                  const core::AttributeInfo &attr) {
    if (attr.type.type_class != core::TypeClass::Array) {
        draw_state_box("##array_attr_not", "无法显示 Array 属性", "该属性不是 Array 类型。",
                       error_color());
        return;
    }
    if (!attr.space.is_scalar() && (attr.space.rank != 1 || attr.space.dims.size() != 1)) {
        const viewer::ArrayPlan plan = viewer::plan_array_attribute(attr, true, session.settings());
        draw_state_box("##array_attr_rank", "仅展示元数据",
                       plan.note.empty()
                           ? "Rank 2+ Array Attribute 仅展示完整类型结构与 Shape，暂不读取内容。"
                           : plan.note,
                       warning_color());
        draw_array_type_panel(attr.type);
        return;
    }
    const bool explicit_detail = dialog.explicit_granted;
    const viewer::ArrayPlan plan =
        viewer::plan_array_attribute(attr, explicit_detail, session.settings());
    if (plan.metadata_only) {
        draw_state_box("##array_attr_metadata", "仅展示元数据", plan.note, warning_color());
        draw_array_type_panel(attr.type);
        return;
    }
    if (plan.state == ReadState::NeedsExplicit || plan.state == ReadState::OverBudget ||
        plan.state == ReadState::Unsupported || plan.state == ReadState::Blocked ||
        plan.state == ReadState::Empty || plan.state == ReadState::Error) {
        draw_state_box("##array_attr_plan", viewer::read_state_label(plan.state).c_str(),
                       plan.note, read_state_color(plan.state));
        if (plan.state == ReadState::NeedsExplicit) {
            if (ImGui::Button("读取内容##array_attr_explicit")) {
                dialog.explicit_granted = true;
                viewer::ArrayAttributeViewState state;
                state.explicit_detail = true;
                std::string error;
                (void)session.set_array_attribute_view_state(dialog.object_path, attr, state,
                                                             error);
            }
            if (ImGui::IsItemHovered()) {
                wrapped_tooltip("Array 属性总是整体读取；受属性显式读取预算约束，"
                                "超过上限时仍会明确拒绝。");
            }
        }
        draw_array_type_panel(attr.type);
        return;
    }

    const std::string key =
        "s" + std::to_string(session.id()) + "|array_attr|" + dialog.object_path + "|" +
        attr.name;
    if (app.array_draft.key != key) {
        sync_array_draft(app, key, viewer::ArrayViewState{});
        app.array_draft.selected_record = 0;
    }

    const doc::ReadCacheEntry &cached =
        session.read_array_attribute_cached(dialog.object_path, attr.name, plan.limits);
    ImGui::Spacing();
    if (!cached.result_ok) {
        draw_state_box("##array_attr_read_error", "读取失败", cached.error, error_color());
    } else if (cached.read.state != ReadState::Success) {
        draw_state_box("##array_attr_read_state",
                       viewer::read_state_label(cached.read.state).c_str(),
                       cached.read.message, read_state_color(cached.read.state));
    } else if (attr.space.is_scalar()) {
        draw_array_detail_panel(app, attr.type, cached.read.data, 0,
                                "属性 " + dialog.object_path + "::" + attr.name);
    } else {
        draw_array_table(app, app.array_draft, attr.type, cached.read, 0, plan.total_records,
                         "属性 " + dialog.object_path + "::" + attr.name);
    }
    ImGui::Spacing();
    draw_array_type_panel(attr.type);
}

} // namespace h5b::browser
