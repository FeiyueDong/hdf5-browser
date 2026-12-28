#include "browser/tree_panel.hpp"

#include "browser/theme.hpp"
#include "browser/widgets.hpp"
#include "core/path.hpp"
#include "viewer/format.hpp"

#include <algorithm>

namespace h5b::browser {
namespace {

constexpr size_t kMaxTreeChildren = 1000;

const char *tree_short_badge(core::ObjectKind kind, bool cycle, bool resolved,
                             core::LinkKind link_kind) {
    if (cycle) return "!";
    if (!resolved) {
        return link_kind == core::LinkKind::External ? "X" : "!";
    }
    switch (kind) {
        case core::ObjectKind::Group: return "G";
        case core::ObjectKind::Dataset: return "D";
        case core::ObjectKind::NamedDatatype: return "T";
        default: return "?";
    }
}

std::string tree_kind_description(core::ObjectKind kind, bool cycle, bool resolved,
                                  core::LinkKind link_kind) {
    if (cycle) return "Group（循环引用）";
    if (!resolved) return viewer::link_kind_label(link_kind) + "（不可访问）";
    std::string text = viewer::object_kind_label(kind);
    if (link_kind == core::LinkKind::Soft) text += "（软链接）";
    return text;
}

void navigate_from_tree(app::App &app, doc::FileSession &session, const std::string &path,
                        bool resolved, bool cycle, const std::string &link_error) {
    if (cycle) {
        app.report_error("无法进入 \"" + path + "\"：检测到循环引用，目标 Group 是当前访问路径上的祖先。" +
                         (link_error.empty() ? std::string() : "\n" + link_error));
        return;
    }
    if (!resolved) {
        app.report_error("无法打开 \"" + path + "\"：" +
                         (link_error.empty() ? std::string("链接不可访问") : link_error));
        return;
    }
    std::string error;
    if (!session.navigate_to_path(path, error)) {
        app.report_error("无法打开 \"" + path + "\"：\n" + error);
        return;
    }
    app.clear_error();
    app.set_status("已定位：" + session.location().path);
}

void draw_node(app::App &app, doc::FileSession &session, const std::string &path,
               const std::string &name, core::ObjectKind kind, bool resolved, bool cycle,
               core::LinkKind link_kind, const std::string &link_target,
               const std::string &link_error, int depth) {
    if (depth > 64) return;
    ImGui::PushID(path.c_str());
    const std::string node = "n" + path;
    ImGui::PushID(node.c_str());

    const bool expandable = resolved && !cycle && kind == core::ObjectKind::Group;
    auto *node_state = session.find_tree_node(path);
    bool expanded = node_state && node_state->expanded;
    const float indent = static_cast<float>(std::min(depth, 24)) * 12.0f;
    if (indent > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent);

    const float arrow_size = ImGui::GetFrameHeight() * 0.86f;
    bool toggle_requested = false;
    if (expandable) {
        const ImVec2 arrow_pos = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##arrow", ImVec2(arrow_size, arrow_size))) {
            toggle_requested = true;
        }
        const bool hovered = ImGui::IsItemHovered();
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const ImVec2 center(arrow_pos.x + arrow_size * 0.5f, arrow_pos.y + arrow_size * 0.5f);
        const ImVec4 color4 = hovered ? accent_color() : muted_color();
        const ImU32 color = ImGui::ColorConvertFloat4ToU32(color4);
        if (expanded) {
            draw->AddTriangleFilled(ImVec2(center.x - 4.5f, center.y - 2.5f),
                                    ImVec2(center.x + 4.5f, center.y - 2.5f),
                                    ImVec2(center.x, center.y + 4.0f), color);
        } else {
            draw->AddTriangleFilled(ImVec2(center.x - 2.5f, center.y - 4.5f),
                                    ImVec2(center.x - 2.5f, center.y + 4.5f),
                                    ImVec2(center.x + 4.0f, center.y), color);
        }
    } else {
        ImGui::Dummy(ImVec2(arrow_size, arrow_size));
    }
    ImGui::SameLine(0.0f, 2.0f);
    badge(tree_short_badge(kind, cycle, resolved, link_kind),
          object_kind_color(kind, resolved, cycle));
    ImGui::SameLine(0.0f, 2.0f);

    const bool is_current = session.location().path == path;
    const float avail = std::max(40.0f, ImGui::GetContentRegionAvail().x);
    const std::string fitted = fit_text_ellipsis(name, avail);
    const bool clicked = ImGui::Selectable("##tree_label", is_current,
                                           ImGuiSelectableFlags_AllowDoubleClick,
                                           ImVec2(avail, 0.0f));
    ImVec2 text_pos = ImGui::GetItemRectMin();
    text_pos.x += 5.0f;
    text_pos.y += 2.0f;
    ImGui::GetWindowDrawList()->AddText(text_pos, ImGui::GetColorU32(ImGuiCol_Text), fitted.c_str());
    if (ImGui::IsItemHovered()) {
        std::string tip = path + "\n" + tree_kind_description(kind, cycle, resolved, link_kind);
        if (!link_target.empty()) tip += "\n链接目标：" + link_target;
        if (!link_error.empty()) tip += "\n" + link_error;
        if (expandable) tip += "\n单击定位，点击箭头展开/折叠";
        wrapped_tooltip(tip);
    }
    if (ImGui::BeginPopupContextItem("tree_ctx")) {
        if (ImGui::MenuItem(kind == core::ObjectKind::Group ? "进入组" : "打开", nullptr,
                            false, resolved && !cycle)) {
            navigate_from_tree(app, session, path, resolved, cycle, link_error);
        }
        if (expandable) {
            if (ImGui::MenuItem(expanded ? "折叠" : "展开")) toggle_requested = true;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("复制名称")) app.copy_text(name, "对象名称");
        if (ImGui::MenuItem("复制 HDF5 路径")) app.copy_text(path, "HDF5 对象路径");
        ImGui::EndPopup();
    }

    if (clicked) {
        navigate_from_tree(app, session, path, resolved, cycle, link_error);
    }
    if (toggle_requested) {
        session.toggle_tree_node(path);
        node_state = session.find_tree_node(path);
        expanded = node_state && node_state->expanded;
    }

    if (expandable && expanded) {
        node_state = session.find_tree_node(path);
        if (!node_state) {
            ImGui::PopID();
            ImGui::PopID();
            return;
        }
        if (!node_state->error.empty()) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent + arrow_size);
            ImGui::PushStyleColor(ImGuiCol_Text, error_color());
            const float err_avail = std::max(40.0f, ImGui::GetContentRegionAvail().x - 8.0f);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + err_avail);
            ImGui::TextUnformatted(("展开失败：" + node_state->error).c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            if (ImGui::SmallButton("重试##tree_retry")) {
                // Collapse then expand on the next frame request.
                session.toggle_tree_node(path); // collapse
                session.toggle_tree_node(path); // expand => retry load
            }
        } else if (node_state->listing) {
            const auto &children = node_state->children.get(
                node_state->listing, "", doc::GroupSortMode::KindThenName);
            const size_t shown = std::min(children.size(), kMaxTreeChildren);
            for (size_t i = 0; i < shown; ++i) {
                const core::ObjectEntry &entry = *children[i];
                draw_node(app, session, entry.path, entry.name, entry.kind, entry.resolved,
                          entry.cycle, entry.link_kind, entry.link_target, entry.link_error,
                          depth + 1);
            }
            if (children.size() > shown) {
                const float child_indent = static_cast<float>(std::min(depth + 1, 24)) * 12.0f;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + child_indent);
                text_muted("… 还有 " + viewer::format_count(children.size() - shown) +
                           " 项，请在组列表中查看");
            }
        }
    }

    ImGui::PopID();
    ImGui::PopID();
}

} // namespace

void draw_tree_panel(app::App &app, doc::FileSession &session) {
    ImGui::TextColored(accent_color(), "文件结构");
    wrapped_tooltip("单击名称打开，点击箭头展开或折叠。");
    ImGui::Separator();
    ImGui::Spacing();
    draw_node(app, session, "/", "/", core::ObjectKind::Group, true, false, core::LinkKind::Hard,
              "", "", 0);
}

} // namespace h5b::browser
