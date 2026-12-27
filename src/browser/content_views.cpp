#include "browser/content_views.hpp"

#include "browser/array_ui.hpp"
#include "browser/attribute_ui.hpp"
#include "browser/compound_ui.hpp"
#include "browser/heatmap_ui.hpp"
#include "browser/plot_ui.hpp"
#include "browser/range_ui.hpp"
#include "browser/theme.hpp"
#include "browser/value_views.hpp"
#include "browser/widgets.hpp"
#include "core/path.hpp"
#include "viewer/format.hpp"

#include <algorithm>

namespace h5b::browser {
namespace {

void draw_object_header(app::App &app, doc::FileSession &session, const char *kind_badge,
                        const ImVec4 &kind_color, const std::string &name,
                        const core::ObjectKind kind, const core::ObjectDescription &desc) {
    (void)kind;
    ImGui::PushID(desc.path.c_str());
    if (ImGui::BeginTable("##obj_header", 2,
                          ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("title", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("actions", ImGuiTableColumnFlags_WidthFixed, 196.0f);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        badge(kind_badge, kind_color);
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, accent_color());
        ImGui::TextUnformatted(name.c_str());
        ImGui::PopStyleColor();
        ImGui::TableNextColumn();
        if (copy_button(app, "复制名称", name, "对象名称")) {
        }
        ImGui::SameLine();
        if (copy_button(app, "复制路径", desc.path, "HDF5 对象路径")) {
        }
        ImGui::EndTable();
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(muted_color(), "%s", desc.path.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopID();
    (void)session;
}

} // namespace

void draw_dataset_view(app::App &app, doc::FileSession &session) {
    const auto &view = session.dataset_view();
    const auto &desc = session.current_description();
    ImGui::PushID(("dsview|" + desc.path).c_str());
    const std::string name = desc.path == "/" ? "/" : core::hdf5_basename(desc.path);
    draw_object_header(app, session, "Dataset", accent_color(), name, core::ObjectKind::Dataset,
                       desc);
    if (!view || !view->info) {
        draw_state_box("##no_view", "无法显示 Dataset", "缺少 Dataset 视图状态。", error_color());
        ImGui::PopID();
        return;
    }
    const auto &info = *view->info;
    ImGui::TextColored(muted_color(), "%s · %s · %s 个属性",
                       viewer::type_name_short(info.type).c_str(),
                       core::format_shape_text(info.space).c_str(),
                       viewer::format_count(desc.num_attrs).c_str());
    if (!desc.incoming_link_target.empty()) {
        ImGui::SameLine();
        text_muted("（通过" + viewer::link_kind_label(desc.incoming_link_kind) + "访问）");
    }
    ImGui::Separator();

    // H04-5: independent Array viewer; never enters ordinary numeric paging /
    // curve / heatmap paths even when the base type is numeric.
    if (info.type.type_class == core::TypeClass::Array) {
        draw_array_dataset_view(app, session);
        ImGui::PopID();
        return;
    }
    // H04-4: Compound has its own viewer and never enters ordinary numeric
    // paging / curve / heatmap paths.
    if (info.type.type_class == core::TypeClass::Compound) {
        draw_compound_dataset_view(app, session);
        ImGui::PopID();
        return;
    }

    const std::vector<std::pair<std::string, std::string>> extra_rows = {
        {"对象路径", desc.path},
        {"对象类别", "Dataset（数据集）"},
        {"属性数量", viewer::format_count(desc.num_attrs)},
    };
    const auto &plan = view->plan;
    const bool plot_supported = viewer::supports_plot_view(info);
    const bool heatmap_supported = viewer::supports_heatmap_view(info);
    draw_dataset_view_mode_switch(app, session, *view);
    if (plot_supported && view->view_mode == viewer::DatasetViewMode::Curve) {
        draw_dataset_curve_view(app, session);
        ImGui::PopID();
        return;
    }
    if (heatmap_supported && view->view_mode == viewer::DatasetViewMode::Heatmap) {
        draw_dataset_heatmap_view(app, session);
        ImGui::PopID();
        return;
    }

    const std::string view_key = "s" + std::to_string(session.id()) + "|ds|" + desc.path;
    if (view->range.kind != viewer::RangeViewKind::None) {
        // H03 numeric range browser: controls stay visible even when the
        // requested range is invalid / over budget so it can be corrected.
        draw_dataset_range_controls(app, session);
        draw_planned_content(app, session,
                             ContentViewIds{view_key, desc.path, "", "Dataset " + desc.path},
                             info.type, info.space, plan, view->read_attempted, view->read,
                             view->error, app.text_state, app.table_detail_text_state);
        ImGui::PopID();
        return;
    }
    if (plan.pre_state != core::ReadState::Success ||
        plan.presentation == viewer::ContentPresentation::Property) {
        const float height = std::max(120.0f, ImGui::GetContentRegionAvail().y);
        ImGui::BeginChild("##dataset_property_scroll", ImVec2(0.0f, height));
        if (plan.presentation == viewer::ContentPresentation::Empty) {
            draw_planned_content(app, session,
                                 ContentViewIds{view_key, desc.path, "", "Dataset " + desc.path},
                                 info.type, info.space, plan, false, core::DataRead{}, "",
                                 app.text_state, app.table_detail_text_state);
            ImGui::Spacing();
            draw_dataset_metadata(info, extra_rows);
        } else {
            draw_dataset_property_content(*view, extra_rows);
        }
        ImGui::EndChild();
    } else {
        draw_planned_content(app, session,
                             ContentViewIds{view_key, desc.path, "", "Dataset " + desc.path},
                             info.type, info.space, plan, view->read_attempted, view->read,
                             view->error, app.text_state, app.table_detail_text_state);
    }
    ImGui::PopID();
}

void draw_named_type_view(app::App &app, doc::FileSession &session) {
    const auto &desc = session.current_description();
    ImGui::PushID(("namedview|" + desc.path).c_str());
    const std::string name = desc.path == "/" ? "/" : core::hdf5_basename(desc.path);
    const ImVec4 color = is_dark_theme() ? ImVec4(0.72f, 0.56f, 0.94f, 1.0f)
                                         : ImVec4(0.43f, 0.26f, 0.72f, 1.0f);
    draw_object_header(app, session, "Named Datatype", color, name,
                       core::ObjectKind::NamedDatatype, desc);
    ImGui::TextColored(muted_color(), "%s · %s 个属性",
                       desc.named_type ? viewer::type_name_short(*desc.named_type).c_str()
                                       : "Named Datatype",
                       viewer::format_count(desc.num_attrs).c_str());
    ImGui::Separator();
    const float height = std::max(120.0f, ImGui::GetContentRegionAvail().y);
    ImGui::BeginChild("##named_type_scroll", ImVec2(0.0f, height));
    draw_named_type_property_content(desc);
    ImGui::Spacing();
    draw_attributes_section(app, session, desc.path, "命名类型属性", true);
    ImGui::EndChild();
    ImGui::PopID();
}

} // namespace h5b::browser
