#include "browser/group_view.hpp"

#include "browser/attribute_ui.hpp"
#include "browser/theme.hpp"
#include "browser/value_views.hpp"
#include "browser/widgets.hpp"
#include "core/path.hpp"
#include "viewer/content.hpp"
#include "viewer/format.hpp"

#include <algorithm>

namespace h5b::browser {
namespace {

const char *short_kind_badge(const core::ObjectEntry &entry) {
    if (entry.cycle) return "!";
    if (!entry.resolved) return "!";
    switch (entry.kind) {
        case core::ObjectKind::Group: return "G";
        case core::ObjectKind::Dataset: return "D";
        case core::ObjectKind::NamedDatatype: return "T";
        default: return "?";
    }
}

std::string entry_kind_text(const core::ObjectEntry &entry) {
    if (entry.cycle) return "循环引用（Group）";
    if (!entry.resolved) {
        switch (entry.link_kind) {
            case core::LinkKind::External: return "链接 · 外部链接（不跟随）";
            case core::LinkKind::Soft: return "链接 · 无效软链接";
            case core::LinkKind::UserDefined: return "链接 · 用户定义";
            default: return "链接 · 未解析";
        }
    }
    std::string text;
    switch (entry.kind) {
        case core::ObjectKind::Group:
            text = "Group";
            break;
        case core::ObjectKind::Dataset:
            text = "Dataset";
            if (entry.dataset) text += " · " + viewer::type_name_short(entry.dataset->type);
            break;
        case core::ObjectKind::NamedDatatype:
            text = "Named Datatype";
            if (entry.named_type) text += " · " + viewer::type_name_short(*entry.named_type);
            break;
        case core::ObjectKind::Other:
            text = "其他对象";
            break;
        case core::ObjectKind::Unresolved:
            text = "未解析";
            break;
    }
    if (entry.link_kind == core::LinkKind::Soft) text += "（软链接）";
    return text;
}

} // namespace

void activate_entry(app::App &app, doc::FileSession &session, const core::ObjectEntry &entry) {
    if (entry.cycle) {
        std::string message = "无法打开 \"" + entry.path + "\"：检测到循环引用，目标 Group 是当前访问路径上的祖先。";
        if (!entry.link_error.empty()) message += "\n" + entry.link_error;
        app.report_error(message);
        return;
    }
    if (!entry.resolved) {
        std::string message = "无法打开 \"" + entry.path + "\"";
        if (!entry.link_error.empty())
            message += "：" + entry.link_error;
        else
            message += "：链接不可访问";
        app.report_error(message);
        return;
    }
    std::string error;
    if (!session.navigate_to_path(entry.path, error)) {
        app.report_error("无法打开 \"" + entry.path + "\"：\n" + error);
        return;
    }
    app.clear_error();
    switch (session.location().kind) {
        case core::ObjectKind::Group: app.set_status("已进入 Group：" + session.location().path); break;
        case core::ObjectKind::Dataset: app.set_status("已打开 Dataset：" + session.location().path); break;
        case core::ObjectKind::NamedDatatype:
            app.set_status("已打开命名类型：" + session.location().path);
            break;
        default: app.set_status("已定位：" + session.location().path); break;
    }
}

void draw_group_view(app::App &app, doc::FileSession &session) {
    // Keep a shared reference alive: navigation triggered from a row may
    // replace the session's current listing while this frame finishes drawing.
    const auto listing = session.current_listing();
    if (!listing) {
        draw_state_box("##no_listing", "无法显示 Group", "当前 Group 列表不可用。", error_color());
        return;
    }
    const std::string path = listing->path;
    const std::string name = path == "/" ? "/" : core::hdf5_basename(path);
    ImGui::PushID(("groupview|" + path).c_str());

    // Header.
    if (ImGui::BeginTable("##group_header", 2,
                          ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("title", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("actions", ImGuiTableColumnFlags_WidthFixed, 196.0f);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        badge("Group", object_kind_color(core::ObjectKind::Group, true, false));
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, accent_color());
        ImGui::TextUnformatted(name.c_str());
        ImGui::PopStyleColor();
        ImGui::TableNextColumn();
        if (copy_button(app, "复制名称", name, "Group 名称")) {
        }
        ImGui::SameLine();
        if (copy_button(app, "复制路径", path, "HDF5 对象路径")) {
        }
        ImGui::EndTable();
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(muted_color(), "%s · %s 个子项 · %s 个属性", path.c_str(),
                       viewer::format_count(listing->entries.size()).c_str(),
                       viewer::format_count(listing->num_attrs).c_str());
    ImGui::PopTextWrapPos();

    // Sort mode selection.
    int sort_index = static_cast<int>(session.sort_mode());
    const char *sort_items[] = {"排序：Group 优先", "排序：名称升序", "排序：名称降序"};
    ImGui::SetNextItemWidth(190.0f);
    if (ImGui::Combo("##group_sort", &sort_index, sort_items, 3)) {
        session.set_sort_mode(static_cast<doc::GroupSortMode>(sort_index));
    }
    ImGui::SameLine();
    if (!session.filter().empty()) {
        ImGui::TextColored(muted_color(), "过滤：\"%s\"", session.filter().c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("清除过滤##group_clear_filter")) session.set_filter({});
    } else {
        text_muted("单击选择并预览，双击进入 Group 或打开对象；右键可复制名称、路径与可用值");
    }

    draw_attributes_section(app, session, path, "Group 属性", true);

    const auto rows = doc::filter_and_sort_entries(*listing, session.filter(), session.sort_mode());
    if (rows.empty()) {
        ImGui::Spacing();
        if (listing->entries.empty()) {
            draw_empty_state("##empty_group", "此 Group 为空（没有直接子对象）。");
        } else {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(muted_color(), "没有匹配过滤条件 \"%s\" 的对象。",
                               session.filter().c_str());
            ImGui::PopTextWrapPos();
            if (ImGui::Button("清除过滤##group_clear_filter_empty")) session.set_filter({});
        }
        ImGui::PopID();
        return;
    }

    const float table_height = std::max(140.0f, ImGui::GetContentRegionAvail().y);
    if (ImGui::BeginTable("##group_items", 4,
                          ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersInnerV |
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                              ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp,
                          ImVec2(0.0f, table_height))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("名称", ImGuiTableColumnFlags_WidthStretch, 0.32f);
        ImGui::TableSetupColumn("类别 / 类型", ImGuiTableColumnFlags_WidthStretch, 0.27f);
        ImGui::TableSetupColumn("形状", ImGuiTableColumnFlags_WidthStretch, 0.13f);
        ImGui::TableSetupColumn("预览", ImGuiTableColumnFlags_WidthStretch, 0.28f);
        ImGui::TableHeadersRow();

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()));
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const core::ObjectEntry &entry = *rows[static_cast<size_t>(row)];
                const bool selected = entry.path == session.selection_path();
                viewer::ObjectPreview preview = session.preview_for_entry(entry, false);
                if (preview.kind == viewer::PreviewKind::Pending) app.want_fast_frames = true;

                ImGui::TableNextRow();
                ImGui::PushID(entry.path.c_str());
                ImGui::TableNextColumn();
                const float row_start_x = ImGui::GetCursorPosX();
                bool clicked = ImGui::Selectable(
                    "##row", selected,
                    ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                    ImVec2(0.0f, 0.0f));
                const bool double_clicked = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0);

                std::string hover;
                hover = entry.path;
                hover += "\n类别：" + entry_kind_text(entry);
                if (!entry.link_target.empty())
                    hover += "\n链接目标：" + entry.link_target;
                if (!entry.link_error.empty()) hover += "\n说明：" + entry.link_error;
                if (!preview.detail.empty()) hover += "\n预览：" + preview.detail;
                if (!preview.is_error) hover += "\n单击选择预览，双击打开";
                wrapped_tooltip(hover);

                if (ImGui::BeginPopupContextItem("row_ctx")) {
                    const bool openable = entry.resolved && !entry.cycle;
                    if (ImGui::MenuItem(entry.kind == core::ObjectKind::Group ? "进入 Group" : "打开",
                                        nullptr, false, openable)) {
                        activate_entry(app, session, entry);
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("复制名称")) app.copy_text(entry.name, "对象名称");
                    if (ImGui::MenuItem("复制 HDF5 路径")) app.copy_text(entry.path, "HDF5 对象路径");
                    viewer::ObjectPreview menu_preview = preview;
                    if (menu_preview.kind == viewer::PreviewKind::Pending) {
                        menu_preview = session.preview_for_entry(entry, true);
                    }
                    if (menu_preview.has_full_value) {
                        ImGui::Separator();
                        if (ImGui::MenuItem("复制完整值")) {
                            app.copy_text(menu_preview.full_value, "完整值（" + entry.path + "）");
                        }
                    } else if (menu_preview.has_value_for_copy) {
                        ImGui::Separator();
                        const char *label = menu_preview.truncated ? "复制预览值（已截断）"
                                                                   : "复制可用值";
                        if (ImGui::MenuItem(label)) {
                            app.copy_text(menu_preview.text,
                                          menu_preview.truncated
                                              ? "截断的预览值（非完整内容）"
                                              : "值（" + entry.path + "）");
                        }
                    } else if (!menu_preview.text.empty() &&
                               (menu_preview.kind == viewer::PreviewKind::Scalar ||
                                menu_preview.kind == viewer::PreviewKind::Text ||
                                menu_preview.kind == viewer::PreviewKind::NumericArray ||
                                menu_preview.kind == viewer::PreviewKind::StringArray)) {
                        ImGui::Separator();
                        if (ImGui::MenuItem("复制预览文本（可能截断）")) {
                            app.copy_text(menu_preview.text,
                                          "预览文本（非完整数据）");
                        }
                    }
                    ImGui::EndPopup();
                }

                ImGui::SameLine(0.0f, 0.0f);
                ImGui::SetCursorPosX(row_start_x);
                badge(short_kind_badge(entry),
                      object_kind_color(entry.kind, entry.resolved, entry.cycle));
                ImGui::SameLine(0.0f, 0.0f);
                // small gap after badge
                ImGui::Dummy(ImVec2(4.0f, 1.0f));
                ImGui::SameLine(0.0f, 0.0f);
                const float name_width =
                    std::max(30.0f, ImGui::GetColumnWidth() - 8.0f - 40.0f);
                text_ellipsized(entry.name, name_width);

                ImGui::TableNextColumn();
                text_ellipsized(entry_kind_text(entry),
                                std::max(30.0f, ImGui::GetColumnWidth() - 8.0f));

                ImGui::TableNextColumn();
                std::string shape = "—";
                if (entry.resolved && !entry.cycle && entry.dataset) {
                    shape = core::format_shape_text(entry.dataset->space);
                }
                text_ellipsized(shape, std::max(30.0f, ImGui::GetColumnWidth() - 8.0f));

                ImGui::TableNextColumn();
                ImVec4 preview_color = ImGui::GetStyleColorVec4(ImGuiCol_Text);
                if (preview.is_error) {
                    preview_color = error_color();
                } else if (preview.kind == viewer::PreviewKind::Pending ||
                           preview.kind == viewer::PreviewKind::NeedsExplicit) {
                    preview_color = muted_color();
                } else if (preview.kind == viewer::PreviewKind::Blocked ||
                           preview.kind == viewer::PreviewKind::OverBudget ||
                           preview.kind == viewer::PreviewKind::Unsupported) {
                    preview_color = warning_color();
                } else if (preview.kind == viewer::PreviewKind::Group ||
                           preview.kind == viewer::PreviewKind::NamedType) {
                    preview_color = muted_color();
                }
                std::string shown = preview.text;
                if (shown.empty()) shown = preview.detail;
                ImGui::PushStyleColor(ImGuiCol_Text, preview_color);
                text_ellipsized(shown, std::max(30.0f, ImGui::GetColumnWidth() - 8.0f));
                ImGui::PopStyleColor();

                ImGui::PopID();

                if (clicked) {
                    std::string error;
                    if (!session.select_entry(entry.path, error)) app.report_error(error);
                }
                if (double_clicked) {
                    activate_entry(app, session, entry);
                }
            }
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
}

} // namespace h5b::browser
