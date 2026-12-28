#include "browser/preview_panel.hpp"

#include "browser/attribute_ui.hpp"
#include "browser/group_view.hpp"
#include "browser/theme.hpp"
#include "browser/value_views.hpp"
#include "browser/widgets.hpp"
#include "core/path.hpp"
#include "viewer/format.hpp"

#include <algorithm>

namespace h5b::browser {

void draw_preview_panel(app::App &app, doc::FileSession &session) {
    const auto &location = session.location();
    const core::ObjectEntry *selected =
        location.kind == core::ObjectKind::Group ? session.selected_entry() : nullptr;

    viewer::ObjectPreview preview;
    std::string target_path;
    std::string target_name;
    core::ObjectKind target_kind = location.kind;
    bool target_resolved = true;
    bool target_cycle = false;
    core::LinkKind target_link_kind = core::LinkKind::Hard;
    std::string target_link_target;
    std::string target_link_error;
    std::shared_ptr<core::DatasetInfo> dataset_info;
    std::shared_ptr<core::TypeInfo> named_type;
    uint64_t target_attrs = 0;
    bool target_is_selected = false;

    if (selected) {
        target_is_selected = true;
        preview = session.preview_for_entry(*selected, true);
        target_path = selected->path;
        target_name = selected->name;
        target_kind = selected->kind;
        target_resolved = selected->resolved;
        target_cycle = selected->cycle;
        target_link_kind = selected->link_kind;
        target_link_target = selected->link_target;
        target_link_error = selected->link_error;
        dataset_info = selected->dataset;
        named_type = selected->named_type;
        target_attrs = selected->num_attrs;
    } else {
        preview = session.preview_for_location(true);
        target_path = location.path;
        target_name = location.name;
        target_kind = location.kind;
        target_attrs = session.current_description().num_attrs;
        if (location.kind == core::ObjectKind::Dataset && session.dataset_view()) {
            dataset_info = session.dataset_view()->info;
        }
        if (location.kind == core::ObjectKind::NamedDatatype)
            named_type = session.current_description().named_type;
        if (location.kind != core::ObjectKind::Group) {
            target_link_kind = session.current_description().incoming_link_kind;
            target_link_target = session.current_description().incoming_link_target;
        }
    }
    if (preview.kind == viewer::PreviewKind::Pending) app.want_fast_frames = true;

    ImGui::PushID(("preview_panel|" + target_path).c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(accent_color(), target_is_selected ? "所选对象" : "当前对象");
    if (selected) {
        ImGui::SameLine();
        if (ImGui::SmallButton("取消选择")) {
            session.clear_selection();
            ImGui::PopID();
            return;
        }
    }
    ImGui::Separator();
    ImGui::Spacing();

    // Name + kind badge.
    const std::string badge_label = object_kind_badge_label(
        target_kind, target_cycle, target_resolved, target_link_kind);
    badge(badge_label.c_str(), object_kind_color(target_kind, target_resolved, target_cycle));
    ImGui::SameLine();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(target_name.c_str());
    ImGui::PopTextWrapPos();
    wrapped_tooltip(target_path);

    if (!target_resolved || target_link_kind != core::LinkKind::Hard) {
        std::string link_line;
        if (target_link_kind != core::LinkKind::Hard) {
            link_line = viewer::link_kind_label(target_link_kind);
            if (!target_link_target.empty()) link_line += " → " + target_link_target;
        }
        if (!target_link_error.empty()) {
            if (!link_line.empty()) link_line += "\n";
            link_line += target_link_error;
        }
        if (!link_line.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(target_resolved ? muted_color() : error_color(), "%s",
                               link_line.c_str());
            ImGui::PopTextWrapPos();
        }
    }

    if (target_kind == core::ObjectKind::Dataset && dataset_info) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(muted_color(), "%s · %s",
                           viewer::type_name_short(dataset_info->type).c_str(),
                           core::format_shape_text(dataset_info->space).c_str());
        ImGui::PopTextWrapPos();
    } else if (target_kind == core::ObjectKind::NamedDatatype && named_type) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(muted_color(), "%s", viewer::type_name_short(*named_type).c_str());
        ImGui::PopTextWrapPos();
    }

    ImGui::Spacing();
    // Accessing a link's attributes also resolves the link. Never attempt
    // this for broken, blocked or cyclic entries.
    const bool accessible = target_resolved && !target_cycle;
    if (accessible && target_kind == core::ObjectKind::Dataset) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
        ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, 164));
        ImGui::BeginChild("##preview_box", ImVec2(0, 0),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
        const bool warning = preview.kind == viewer::PreviewKind::Blocked ||
                             preview.kind == viewer::PreviewKind::OverBudget ||
                             preview.kind == viewer::PreviewKind::Unsupported;
        const std::string &shown = preview.text.empty() ? preview.detail : preview.text;
        if (preview.is_error || warning)
            ImGui::PushStyleColor(ImGuiCol_Text, preview.is_error ? error_color() : warning_color());
        text_wrapped(shown.empty() ? "暂无预览" : shown);
        if (preview.is_error || warning) ImGui::PopStyleColor();
        if (preview.truncated) ImGui::TextColored(warning_color(), "部分预览");
        if (!preview.detail.empty() && preview.detail != shown) {
            if (preview.truncated || warning || preview.is_error) {
                help_marker(preview.detail);
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, muted_color());
                text_wrapped(preview.detail);
                ImGui::PopStyleColor();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    } else if (target_kind == core::ObjectKind::Group && accessible) {
        text_muted(preview.detail);
    }

    const bool can_open = selected && accessible && target_kind != core::ObjectKind::Other;
    bool open_requested = false;
    if (can_open) {
        open_requested = ImGui::Button(target_kind == core::ObjectKind::Group ? "进入组" : "打开");
        ImGui::SameLine();
    }
    if (ImGui::Button("复制…")) ImGui::OpenPopup("##copy_object");
    if (ImGui::BeginPopup("##copy_object")) {
        if (ImGui::MenuItem("复制名称")) app.copy_text(target_name, "对象名称");
        if (ImGui::MenuItem("复制路径")) app.copy_text(target_path, "对象路径");
        if (preview.has_full_value && ImGui::MenuItem("复制完整值"))
            app.copy_text(preview.full_value, "完整值");
        else if (!preview.has_full_value && preview.has_value_for_copy &&
                 ImGui::MenuItem(preview.truncated ? "复制预览（已截断）" : "复制预览"))
            app.copy_text(preview.text, "预览值");
        ImGui::EndPopup();
    }
    if (accessible && target_attrs) {
        ImGui::Spacing();
        draw_attributes_section(app, session, target_path,
                                "属性（" + viewer::format_count(target_attrs) + "）", true);
    }
    if (dataset_info && ImGui::CollapsingHeader("类型与存储")) {
        draw_dataset_metadata(*dataset_info, {{"对象路径", target_path}});
    }
    ImGui::PopID();
    if (open_requested) activate_entry(app, session, *selected);
}

} // namespace h5b::browser
