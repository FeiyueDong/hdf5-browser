#include "browser/preview_panel.hpp"

#include "browser/attribute_ui.hpp"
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
        if (location.kind == core::ObjectKind::NamedDatatype) {
            named_type = session.current_description().named_type;
            target_link_kind = session.current_description().incoming_link_kind;
            target_link_target = session.current_description().incoming_link_target;
        }
    }
    if (preview.kind == viewer::PreviewKind::Pending) app.want_fast_frames = true;

    ImGui::PushID(("preview_panel|" + target_path).c_str());
    ImGui::TextColored(accent_color(), "预览");
    ImGui::SameLine();
    text_muted(target_is_selected ? "所选对象" : "当前对象");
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
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(muted_color(), "%s", target_path.c_str());
    ImGui::PopTextWrapPos();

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
    // Preview value box.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    ImGui::BeginChild("##preview_box", ImVec2(0.0f, 0.0f),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    text_muted("即时预览（有限读取）");
    ImVec4 text_color = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    if (preview.is_error) {
        text_color = error_color();
    } else if (preview.kind == viewer::PreviewKind::Pending ||
               preview.kind == viewer::PreviewKind::NeedsExplicit) {
        text_color = muted_color();
    } else if (preview.kind == viewer::PreviewKind::Blocked ||
               preview.kind == viewer::PreviewKind::OverBudget ||
               preview.kind == viewer::PreviewKind::Unsupported) {
        text_color = warning_color();
    } else if (preview.kind == viewer::PreviewKind::Group ||
               preview.kind == viewer::PreviewKind::NamedType) {
        text_color = muted_color();
    }
    ImGui::PushTextWrapPos(0.0f);
    std::string shown = preview.text;
    if (shown.empty()) shown = preview.detail.empty() ? "（无预览）" : preview.detail;
    ImGui::TextColored(text_color, "%s", shown.c_str());
    if (preview.truncated) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color());
        ImGui::TextUnformatted("（预览已截断，仅显示有限内容）");
        ImGui::PopStyleColor();
    }
    if (!preview.detail.empty() && preview.detail != shown) {
        ImGui::TextColored(muted_color(), "%s", preview.detail.c_str());
    }
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // Copy actions.
    if (copy_button(app, "复制名称", target_name, "对象名称")) {
    }
    ImGui::SameLine();
    if (copy_button(app, "复制路径", target_path, "HDF5 对象路径")) {
    }
    if (preview.has_full_value) {
        ImGui::SameLine();
        const bool truncated = preview.truncated;
        const char *label = truncated ? "复制完整值" : "复制值";
        if (ImGui::Button(label)) {
            app.copy_text(preview.full_value, "完整值（" + target_path + "）");
        }
        wrapped_tooltip(truncated ? "复制未截断的完整值（预览显示已截断）"
                                  : "复制完整精度 / 完整文本值");
    } else if (preview.has_value_for_copy) {
        ImGui::SameLine();
        const char *label = preview.truncated ? "复制预览（已截断）" : "复制值";
        if (ImGui::Button(label)) {
            app.copy_text(preview.text,
                          preview.truncated ? "截断的预览值（非完整内容）"
                                            : "值（" + target_path + "）");
        }
        wrapped_tooltip(preview.truncated ? "当前读取预算下仅获得截断预览；不会声称已复制完整内容。"
                                          : "复制当前预览值");
    } else if ((preview.kind == viewer::PreviewKind::Scalar ||
                preview.kind == viewer::PreviewKind::Text ||
                preview.kind == viewer::PreviewKind::NumericArray ||
                preview.kind == viewer::PreviewKind::StringArray) &&
               !preview.text.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("复制预览文本（可能截断）")) {
            app.copy_text(preview.text, "预览文本（非完整数据）");
        }
    }

    // Dataset metadata (collapsible) for selected/current datasets.
    if (target_kind == core::ObjectKind::Dataset && dataset_info) {
        ImGui::Spacing();
        if (ImGui::CollapsingHeader("Dataset 元数据与存储")) {
            std::vector<std::pair<std::string, std::string>> extra;
            extra.emplace_back("对象路径", target_path);
            extra.emplace_back("属性数量", viewer::format_count(target_attrs));
            draw_dataset_metadata(*dataset_info, extra);
        }
    }

    // Attributes of the preview target; ownership is labelled explicitly.
    ImGui::Spacing();
    std::string owner_label;
    if (target_is_selected)
        owner_label = "所选对象属性";
    else if (location.kind == core::ObjectKind::Group)
        owner_label = "当前 Group 属性";
    else if (location.kind == core::ObjectKind::Dataset)
        owner_label = "当前 Dataset 属性";
    else if (location.kind == core::ObjectKind::NamedDatatype)
        owner_label = "当前命名类型属性";
    else
        owner_label = "对象属性";
    draw_attributes_section(app, session, target_path, owner_label, true);
    ImGui::PopID();
}

} // namespace h5b::browser
