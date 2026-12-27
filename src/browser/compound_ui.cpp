#include "browser/compound_ui.hpp"

#include "browser/range_ui.hpp"
#include "browser/theme.hpp"
#include "browser/value_views.hpp"
#include "browser/widgets.hpp"
#include "viewer/compound_view.hpp"
#include "viewer/format.hpp"
#include "viewer/range_view.hpp"

#include <algorithm>
#include <functional>

namespace h5b::browser {
namespace {

using core::ReadState;

const core::CompoundFieldBuffer *find_read_field(const core::CompoundRead &read,
                                                 const std::string &name) {
    for (const auto &field : read.fields) {
        if (field.name == name) return &field;
    }
    return nullptr;
}

bool compound_state_equal(const viewer::CompoundViewState &a,
                          const viewer::CompoundViewState &b) {
    return a.page_size == b.page_size && a.record_start == b.record_start &&
           a.fields == b.fields;
}

void draw_compound_structure(const core::TypeInfo &type) {
    const size_t supported = viewer::compound_default_fields(type).size();
    const std::string header =
        "完整成员结构与类型信息（" + std::to_string(type.members.size()) + " 成员，可读取 " +
        std::to_string(supported) + "）###compound_structure";
    if (!ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (type.size_known) {
        text_muted("Compound 类型大小：" + std::to_string(type.size) +
                   " 字节；不支持读取的成员仍完整保留在类型结构中。");
    }
    if (ImGui::BeginTable("##compound_members", 5,
                          ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 34.0f);
        ImGui::TableSetupColumn("成员名称", ImGuiTableColumnFlags_WidthStretch, 0.20f);
        ImGui::TableSetupColumn("文件偏移", ImGuiTableColumnFlags_WidthFixed, 84.0f);
        ImGui::TableSetupColumn("类型", ImGuiTableColumnFlags_WidthStretch, 0.24f);
        ImGui::TableSetupColumn("读取支持与原因", ImGuiTableColumnFlags_WidthStretch, 0.40f);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < type.members.size(); ++i) {
            const auto &member = type.members[i];
            const core::CompoundMemberSupport support =
                member.type ? core::analyze_compound_member(*member.type)
                            : core::CompoundMemberSupport{};
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(std::to_string(i).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(member.name.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%zu", member.offset);
            ImGui::TableNextColumn();
            if (member.type) {
                ImGui::TextUnformatted(viewer::type_name_short(*member.type).c_str());
            } else {
                text_muted("未知类型");
            }
            ImGui::TableNextColumn();
            if (support.readable) {
                ImGui::TextColored(success_color(), "支持读取");
                ImGui::SameLine();
                text_muted("（" + viewer::type_name_short(*member.type) + "）");
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, warning_color());
                ImGui::TextUnformatted(("不可读取：" + support.reason).c_str());
                ImGui::PopStyleColor();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    for (size_t i = 0; i < type.members.size(); ++i) {
        const auto &member = type.members[i];
        if (!member.type) continue;
        ImGui::PushID(static_cast<int>(1000 + i));
        const std::string label = "成员类型详情：" + member.name + "###member_type";
        if (ImGui::TreeNode(label.c_str())) {
            ImGui::TextColored(muted_color(), "偏移 %zu 字节", member.offset);
            draw_type_info(*member.type);
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
}

void draw_compound_field_controls(
    app::App &app, app::CompoundUiDraft &draft, const core::TypeInfo &type,
    viewer::CompoundViewState &state,
    const std::function<bool(const viewer::CompoundViewState &, std::string &)> &apply) {
    draw_section_header("字段选择与显示顺序");
    size_t supported_count = 0;
    for (const auto &member : type.members) {
        if (member.type && core::analyze_compound_member(*member.type).readable) {
            ++supported_count;
        }
    }
    text_muted("已选 " + std::to_string(state.fields.size()) + " / 可读取 " +
               std::to_string(supported_count) + " 个顶层成员；第一版读取字段 = 显示字段，"
               "不支持成员不可选。");
    auto run_apply = [&](const viewer::CompoundViewState &next) {
        std::string error;
        if (apply(next, error)) {
            state = next;
            draft.error.clear();
        } else if (!error.empty()) {
            draft.error = error;
        }
    };

    ImGui::Spacing();
    for (size_t i = 0; i < type.members.size(); ++i) {
        const auto &member = type.members[i];
        const core::CompoundMemberSupport support =
            member.type ? core::analyze_compound_member(*member.type)
                        : core::CompoundMemberSupport{};
        const bool selected =
            std::find(state.fields.begin(), state.fields.end(), member.name) != state.fields.end();
        ImGui::PushID(static_cast<int>(4000 + i));
        bool checked = selected;
        if (!support.readable) {
            ImGui::BeginDisabled();
            bool disabled_checked = false;
            ImGui::Checkbox("###disabled_select", &disabled_checked);
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextColored(warning_color(), "%s", member.name.c_str());
            ImGui::SameLine();
            text_muted("不可选 · " + support.reason);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                wrapped_tooltip("成员类型：" +
                                (member.type ? viewer::type_name_short(*member.type)
                                             : std::string("未知")) +
                                "\n不可读取原因：" + support.reason);
            }
        } else {
            if (ImGui::Checkbox((member.name + "###select").c_str(), &checked)) {
                viewer::CompoundViewState next = state;
                std::string error;
                if (viewer::set_compound_field_selected(type, next, member.name, checked, error)) {
                    run_apply(next);
                } else {
                    draft.error = error;
                }
            }
            ImGui::SameLine();
            text_muted("（" + viewer::type_name_short(*member.type) + "）");
        }
        ImGui::PopID();
    }

    ImGui::Spacing();
    if (ImGui::Button("全选##compound_select_all")) {
        viewer::CompoundViewState next = state;
        viewer::compound_select_all(type, next);
        run_apply(next);
    }
    ImGui::SameLine();
    if (ImGui::Button("全不选##compound_select_none")) {
        viewer::CompoundViewState next = state;
        viewer::compound_clear_fields(next);
        run_apply(next);
    }
    ImGui::SameLine();
    if (ImGui::Button("恢复默认##compound_reset")) {
        viewer::CompoundViewState next = state;
        viewer::compound_reset_fields(type, next);
        run_apply(next);
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("恢复默认：选中所有受支持顶层成员并恢复 HDF5 类型定义顺序。", 360.0f);
    }
    if (!draft.error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, error_color());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(draft.error.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    text_muted("当前字段显示顺序（可调整，不修改文件类型定义；顺序变化只影响界面，不重新读取 HDF5）：");
    if (state.fields.empty()) {
        draw_info_box("##compound_no_fields_order",
                      "未选择任何字段：不发起内容读取，仍展示完整类型结构与 Shape。");
    } else {
        for (size_t i = 0; i < state.fields.size(); ++i) {
            ImGui::PushID(static_cast<int>(6000 + i));
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%zu. %s", i + 1, state.fields[i].c_str());
            ImGui::SameLine();
            ImGui::BeginDisabled(i == 0);
            if (ImGui::SmallButton("上移##compound_up")) {
                viewer::CompoundViewState next = state;
                if (viewer::move_compound_field(next, i, -1)) run_apply(next);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(i + 1 >= state.fields.size());
            if (ImGui::SmallButton("下移##compound_down")) {
                viewer::CompoundViewState next = state;
                if (viewer::move_compound_field(next, i, 1)) run_apply(next);
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
    }
    (void)app;
}

void draw_compound_record_controls(
    app::App &app, app::CompoundUiDraft &draft, doc::FileSession &session,
    const core::SpaceInfo &space, viewer::CompoundViewState &state,
    const std::function<bool(const viewer::CompoundViewState &, std::string &)> &apply) {
    draw_section_header("记录范围与分页");
    const viewer::Paged1DNav nav = viewer::compound_record_nav(space, state);
    auto run_apply = [&](const viewer::CompoundViewState &next) {
        std::string error;
        if (apply(next, error)) {
            state = next;
            draft.error.clear();
            fill_decimal_field(draft.start, state.record_start);
        } else if (!error.empty()) {
            draft.error = error;
        }
    };

    ImGui::BeginDisabled(state.record_start == 0 || nav.total == 0);
    if (ImGui::Button("首页##compound_home")) {
        viewer::CompoundViewState next = state;
        next.record_start = 0;
        run_apply(next);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool nav_valid = nav.total > 0 && nav.page_size > 0 && nav.start < nav.total;
    ImGui::BeginDisabled(!nav_valid || !nav.can_prev);
    if (ImGui::Button("上一页##compound_prev")) {
        viewer::CompoundViewState next = state;
        next.record_start = viewer::compound_prev_start(nav);
        run_apply(next);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!nav_valid || !nav.can_next);
    if (ImGui::Button("下一页##compound_next")) {
        viewer::CompoundViewState next = state;
        next.record_start = viewer::compound_next_start(nav);
        run_apply(next);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const uint64_t last_start = viewer::compound_last_start(nav);
    ImGui::BeginDisabled(nav.total == 0 || state.page_size == 0 || nav.start == last_start);
    if (ImGui::Button("末页##compound_last")) {
        viewer::CompoundViewState next = state;
        next.record_start = last_start;
        run_apply(next);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (nav.total == 0 || nav.page_size == 0) {
        text_muted("空数据");
    } else if (nav.start >= nav.total) {
        ImGui::TextColored(warning_color(), "第 — / %s 页（起始记录无效）",
                           viewer::format_count(nav.page_count).c_str());
    } else {
        text_muted("第 " + viewer::format_count(nav.page_index + 1) + " / " +
                   viewer::format_count(nav.page_count) + " 页");
    }

    std::vector<uint64_t> options = viewer::page_size_options();
    if (state.page_size != 0 &&
        std::find(options.begin(), options.end(), state.page_size) == options.end()) {
        options.push_back(state.page_size);
        std::sort(options.begin(), options.end());
    }
    std::vector<std::string> option_text;
    option_text.reserve(options.size());
    size_t current = 0;
    for (size_t i = 0; i < options.size(); ++i) {
        option_text.push_back(std::to_string(options[i]));
        if (options[i] == state.page_size) current = i;
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("每页记录数");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(92.0f);
    if (ImGui::BeginCombo("##compound_page_size", option_text[current].c_str())) {
        for (size_t i = 0; i < options.size(); ++i) {
            const bool selected = options[i] == state.page_size;
            if (ImGui::Selectable(option_text[i].c_str(), selected)) {
                viewer::CompoundViewState next = state;
                next.page_size = options[i];
                run_apply(next);
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    text_muted("共 " + viewer::format_count(nav.total) + " 条记录");

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("起始记录（0 开始）");
    ImGui::SameLine();
    bool commit_start = false;
    ImGui::SetNextItemWidth(120.0f);
    if (ImGui::InputText("##compound_start_input", draft.start.data(), draft.start.size(),
                         ImGuiInputTextFlags_EnterReturnsTrue |
                             ImGuiInputTextFlags_AutoSelectAll)) {
        commit_start = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("跳转##compound_jump")) commit_start = true;
    if (commit_start) {
        uint64_t start = 0;
        std::string error;
        if (!parse_decimal_field(draft.start, "起始记录", start, error)) {
            draft.error = error;
        } else {
            viewer::CompoundViewState next = state;
            next.record_start = start;
            run_apply(next);
        }
    }
    if (!draft.error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, error_color());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(draft.error.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    (void)app;
    (void)session;
}

void draw_compound_fields_detail(app::App &app, const core::CompoundRead &read,
                                 const std::vector<std::string> &display_fields,
                                 uint64_t record_offset, bool show_copy) {
    if (ImGui::BeginTable("##compound_detail_kv", show_copy ? 4 : 3,
                          ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("字段", ImGuiTableColumnFlags_WidthFixed, 130.0f);
        ImGui::TableSetupColumn("类型", ImGuiTableColumnFlags_WidthFixed, 120.0f);
        ImGui::TableSetupColumn("值", ImGuiTableColumnFlags_WidthStretch);
        if (show_copy) ImGui::TableSetupColumn("复制", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableHeadersRow();
        for (const std::string &name : display_fields) {
            const auto *field = find_read_field(read, name);
            ImGui::TableNextRow();
            ImGui::PushID(name.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(name.c_str());
            ImGui::TableNextColumn();
            if (field) {
                ImGui::TextUnformatted(viewer::type_name_short(field->type).c_str());
            } else {
                text_muted("（缓存中缺少字段）");
            }
            ImGui::TableNextColumn();
            std::string display;
            if (field && record_offset < field->data.size()) {
                const size_t idx = static_cast<size_t>(record_offset);
                display = viewer::compound_cell_detail(field->type, field->data, idx);
            }
            if (display.empty()) {
                text_muted("（空字符串）");
            } else {
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextUnformatted(display.c_str());
                ImGui::PopTextWrapPos();
            }
            if (show_copy) {
                ImGui::TableNextColumn();
                if (field) {
                    if (ImGui::SmallButton("复制##copy_cell")) {
                        const size_t idx = static_cast<size_t>(record_offset);
                        app.copy_text(viewer::compound_cell_tsv(field->type, field->data, idx),
                                      "字段 " + name + " 的单元格值");
                    }
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void draw_compound_read_body(app::App &app, app::CompoundUiDraft &draft,
                             const core::CompoundRead &read,
                             const std::vector<std::string> &display_fields,
                             bool scalar, uint64_t total_records,
                             const std::string &copy_context) {
    if (read.state != ReadState::Success) {
        const std::string label = viewer::read_state_label(read.state);
        const ImVec4 color = read.state == ReadState::OverBudget ||
                                     read.state == ReadState::Unsupported
                                 ? warning_color()
                                 : error_color();
        draw_state_box("##compound_read_state", label.c_str(), read.message, color);
        return;
    }
    if (display_fields.empty()) return;

    if (scalar) {
        ImGui::Spacing();
        if (ImGui::Button("复制记录 TSV##compound_copy_scalar")) {
            app.copy_text(viewer::compound_rows_tsv(read, display_fields, 0),
                          "标量 Compound 记录（" + copy_context + "）");
        }
        if (ImGui::IsItemHovered()) {
            wrapped_tooltip("以制表符分隔复制所选字段；Array 字段占据一个字段并复制完整数组，"
                            "字符串中的制表符/换行/引号/反斜杠会明确转义。");
        }
        ImGui::Separator();
        draw_compound_fields_detail(app, read, display_fields, 0, true);
        return;
    }

    const uint64_t rows = read.count;
    const uint64_t end = read.start + rows;
    const bool full = read.start == 0 && rows == total_records;
    ImGui::TextColored(muted_color(),
                       "当前记录 [%s, %s) · 显示 %s 条 / 共 %s 条%s",
                       viewer::format_count(read.start).c_str(),
                       viewer::format_count(end).c_str(),
                       viewer::format_count(rows).c_str(),
                       viewer::format_count(total_records).c_str(),
                       full ? "（完整 Dataset/属性）" : "（当前页）");
    if (ImGui::Button("复制当前页 TSV##compound_copy_page")) {
        app.copy_text(viewer::compound_rows_tsv(read, display_fields, read.start),
                      "当前表格 " + viewer::format_count(rows) + " 条记录（TSV，" +
                          copy_context + "）");
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("列按当前字段显示顺序；类型感知格式与界面一致；Array 字段占据一个 TSV "
                        "字段并复制完整数组；字符串中的制表符、换行、引号与反斜杠使用双引号包裹"
                        "并转义，不改变底层值。");
    }
    ImGui::Separator();

    const float visible_rows = static_cast<float>(std::min<uint64_t>(rows, 14));
    const float table_height = std::clamp(36.0f + visible_rows * 24.0f, 140.0f, 420.0f);
    const float detail_height = std::clamp(
        66.0f + static_cast<float>(display_fields.size()) * 24.0f, 120.0f, 280.0f);

    if (draft.selected_record >= rows) draft.selected_record = rows > 0 ? rows - 1 : 0;
    size_t selected = draft.selected_record;

    if (ImGui::BeginTable("##compound_record_table",
                          static_cast<int>(display_fields.size() + 1),
                          ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                              ImGuiTableFlags_ScrollX | ImGuiTableFlags_Resizable,
                          ImVec2(0.0f, table_height))) {
        ImGui::TableSetupScrollFreeze(1, 1);
        ImGui::TableSetupColumn("索引", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        for (const std::string &name : display_fields) {
            const auto *field = find_read_field(read, name);
            std::string label = name;
            if (field) label += "###col_" + name;
            ImGui::TableSetupColumn(label.c_str(), ImGuiTableColumnFlags_WidthFixed, 150.0f);
        }
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows));
        while (clipper.Step()) {
            for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
                const size_t row = static_cast<size_t>(r);
                ImGui::TableNextRow();
                ImGui::PushID(r);
                ImGui::TableNextColumn();
                const float row_start_x = ImGui::GetCursorPosX();
                const bool row_selected = row == selected;
                if (ImGui::Selectable("##compound_row", row_selected,
                                      ImGuiSelectableFlags_SpanAllColumns |
                                          ImGuiSelectableFlags_AllowOverlap |
                                          ImGuiSelectableFlags_AllowDoubleClick,
                                      ImVec2(0.0f, 0.0f))) {
                    draft.selected_record = row;
                    selected = row;
                }
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::SetCursorPosX(row_start_x);
                ImGui::TextUnformatted(std::to_string(read.start + row).c_str());

                for (const std::string &name : display_fields) {
                    ImGui::TableNextColumn();
                    const auto *field = find_read_field(read, name);
                    std::string display;
                    if (field && row < field->data.size()) {
                        display = viewer::compound_cell_display(field->type, field->data, row);
                    }
                    ImGui::PushID(name.c_str());
                    if (display.empty() && field &&
                        field->type.type_class == core::TypeClass::String) {
                        text_muted("（空字符串）");
                    } else {
                        ImGui::TextUnformatted(display.c_str());
                    }
                    if (ImGui::BeginPopupContextItem("compound_cell_ctx")) {
                        if (field && ImGui::MenuItem("复制此单元格（完整）")) {
                            app.copy_text(viewer::compound_cell_tsv(field->type, field->data, row),
                                          "记录 " + std::to_string(read.start + row) +
                                              " 字段 " + name);
                        }
                        ImGui::EndPopup();
                    }
                    if (ImGui::IsItemHovered()) {
                        std::string tip = name + " = " + display;
                        if (field) tip += "\n类型：" + viewer::type_name_short(field->type);
                        wrapped_tooltip(tip);
                    }
                    ImGui::PopID();
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    ImGui::BeginChild("##compound_record_detail", ImVec2(0.0f, detail_height),
                      ImGuiChildFlags_Borders);
    const uint64_t record_index = read.start + static_cast<uint64_t>(selected);
    ImGui::TextColored(accent_color(), "记录详情：索引 %s",
                       std::to_string(record_index).c_str());
    ImGui::SameLine();
    text_muted("（复用当前读取缓存，不另行读取）");
    ImGui::Separator();
    draw_compound_fields_detail(app, read, display_fields, selected, true);
    ImGui::EndChild();
}

void draw_plan_or_content_state(const viewer::CompoundPlan &plan) {
    if (plan.state == ReadState::Success) {
        if (plan.empty_selection) {
            draw_info_box("##compound_empty_selection", plan.note);
        }
        return;
    }
    const ImVec4 color = plan.state == ReadState::OverBudget ||
                                 plan.state == ReadState::Unsupported ||
                                 plan.state == ReadState::NeedsExplicit
                             ? warning_color()
                             : error_color();
    draw_state_box("##compound_plan_state", viewer::read_state_label(plan.state).c_str(),
                   plan.note, color);
}

void sync_compound_draft(app::App &app, const std::string &key,
                         const viewer::CompoundViewState &state) {
    if (app.compound_draft.key != key) {
        app.compound_draft = app::CompoundUiDraft{};
        app.compound_draft.key = key;
        app.compound_draft.error.clear();
        app.compound_draft.selected_record = 0;
        fill_decimal_field(app.compound_draft.start, state.record_start);
    }
}

} // namespace

void draw_compound_dataset_view(app::App &app, doc::FileSession &session) {
    const auto view_ptr = session.dataset_view();
    const auto &desc = session.current_description();
    if (!view_ptr || !view_ptr->info) {
        draw_state_box("##compound_no_view", "无法显示 Compound",
                       "缺少 Dataset 视图状态。", error_color());
        return;
    }
    const core::DatasetInfo &info = *view_ptr->info;
    if (info.type.type_class != core::TypeClass::Compound) {
        draw_state_box("##compound_not_compound", "无法显示 Compound",
                       "该 Dataset 不是 Compound 类型。", error_color());
        return;
    }
    const std::string key =
        "s" + std::to_string(session.id()) + "|compound_ds|" + desc.path;
    viewer::CompoundViewState state = view_ptr->compound;
    sync_compound_draft(app, key, state);

    auto apply_state = [&](const viewer::CompoundViewState &next, std::string &error) {
        std::string set_error;
        (void)session.set_compound_view_state(next, set_error);
        const auto &fresh = session.dataset_view();
        if (!fresh) {
            error = set_error.empty() ? "Dataset 视图不可用" : set_error;
            return false;
        }
        if (!compound_state_equal(fresh->compound, next)) {
            error = set_error;
            return false;
        }
        if (fresh->compound_plan.state != ReadState::Success) {
            // Range/budget errors are rendered by the plan state box; the
            // requested state is intentionally retained for correction.
            error.clear();
        } else if (!fresh->error.empty()) {
            error.clear();
        }
        return true;
    };

    const viewer::CompoundPlan &live_plan =
        session.dataset_view() ? session.dataset_view()->compound_plan : view_ptr->compound_plan;
    if (live_plan.metadata_only || info.space.rank > 1) {
        draw_state_box("##compound_rank_metadata", "仅展示元数据",
                       live_plan.note.empty()
                           ? "Rank 2+ Compound Dataset 仅展示完整类型结构与 Shape，暂不提供记录表格。"
                           : live_plan.note,
                       warning_color());
        draw_compound_structure(info.type);
        return;
    }

    draw_compound_field_controls(app, app.compound_draft, info.type, state, apply_state);
    if (!info.space.is_scalar()) {
        ImGui::Spacing();
        draw_compound_record_controls(app, app.compound_draft, session, info.space, state,
                                      apply_state);
    }

    draw_section_header("Compound 记录内容");
    const viewer::CompoundPlan &plan =
        session.dataset_view() ? session.dataset_view()->compound_plan : view_ptr->compound_plan;
    draw_plan_or_content_state(plan);
    if (plan.state == ReadState::Success && plan.read_allowed) {
        const auto &fresh = session.dataset_view();
        const core::CompoundRead read = fresh ? fresh->compound_read : view_ptr->compound_read;
        const std::string read_error = fresh ? fresh->error : view_ptr->error;
        if (!read_error.empty()) {
            draw_state_box("##compound_read_error", "读取失败", read_error, error_color());
        } else {
            draw_compound_read_body(app, app.compound_draft, read, plan.fields,
                                    info.space.is_scalar(), plan.total_records,
                                    "Dataset " + desc.path);
        }
    }
    ImGui::Spacing();
    draw_compound_structure(info.type);
}

void draw_compound_attribute_content(app::App &app, doc::FileSession &session,
                                     app::AttributeDialogState &dialog,
                                     const core::AttributeInfo &attr) {
    const std::string key = "s" + std::to_string(session.id()) + "|compound_attr|" +
                            dialog.object_path + "|" + attr.name;
    viewer::CompoundViewState state = session.compound_attribute_view(dialog.object_path, attr);
    sync_compound_draft(app, key, state);

    auto apply_state = [&](const viewer::CompoundViewState &next, std::string &error) {
        if (!session.set_compound_attribute_view_state(dialog.object_path, attr, next, error)) {
            return false;
        }
        state = next;
        return true;
    };

    if (attr.type.type_class != core::TypeClass::Compound) {
        draw_state_box("##compound_attr_not", "无法显示 Compound 属性",
                       "该属性不是 Compound 类型。", error_color());
        return;
    }
    if (!attr.space.is_scalar() && (attr.space.rank != 1 || attr.space.dims.size() != 1)) {
        const viewer::CompoundPlan plan =
            viewer::plan_compound_attribute(attr, state, true, session.settings());
        draw_state_box("##compound_attr_rank", "仅展示元数据",
                       plan.note.empty()
                           ? "Rank 2+ Compound Attribute 仅展示完整类型结构与 Shape，暂不读取内容。"
                           : plan.note,
                       warning_color());
        draw_compound_structure(attr.type);
        return;
    }

    draw_compound_field_controls(app, app.compound_draft, attr.type, state, apply_state);
    draw_section_header("Compound 属性内容");
    const viewer::CompoundPlan plan =
        viewer::plan_compound_attribute(attr, state, true, session.settings());
    draw_plan_or_content_state(plan);
    if (plan.state == ReadState::Success && plan.read_allowed) {
        core::CompoundSelection selection;
        selection.fields = plan.fields;
        const doc::ReadCacheEntry &cached = session.read_compound_attribute_cached(
            dialog.object_path, attr.name, selection, plan.limits);
        if (!cached.result_ok) {
            draw_state_box("##compound_attr_read_error", "读取失败", cached.error,
                           error_color());
        } else {
            draw_compound_read_body(app, app.compound_draft, cached.compound, plan.fields,
                                    attr.space.is_scalar(), plan.total_records,
                                    "属性 " + dialog.object_path + "::" + attr.name);
        }
    }
    ImGui::Spacing();
    draw_compound_structure(attr.type);
}

} // namespace h5b::browser
