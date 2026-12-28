#include "browser/browser_ui.hpp"

#include "browser/attribute_ui.hpp"
#include "browser/content_views.hpp"
#include "browser/group_view.hpp"
#include "browser/preview_panel.hpp"
#include "browser/settings_ui.hpp"
#include "browser/theme.hpp"
#include "browser/tree_panel.hpp"
#include "browser/value_views.hpp"
#include "browser/widgets.hpp"
#include "core/error.hpp"
#include "core/path.hpp"
#include "viewer/format.hpp"

#include <GLFW/glfw3.h>

#include <algorithm>

namespace h5b::browser {
namespace {

using app::App;

void navigate_with_status(App &app, doc::FileSession &session, const std::string &path) {
    std::string error;
    if (!session.navigate_to_path(path, error)) {
        app.report_error("无法定位到 \"" + path + "\"：\n" + error);
        return;
    }
    app.clear_error();
    app.set_status("已定位：" + session.location().path);
}

void draw_menu_bar(App &app) {
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("文件")) {
        if (ImGui::MenuItem("打开文件…", "Ctrl+O")) app.open_file_dialog();
        if (ImGui::MenuItem("关闭当前标签", "Ctrl+W", false, app.active_session() != nullptr)) {
            app.close_tab(app.active_index);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("退出")) {
            if (app.window) glfwSetWindowShouldClose(app.window, GLFW_TRUE);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("视图")) {
        if (ImGui::MenuItem("设置…")) app.request_settings_dialog();
        ImGui::Separator();
        ImGui::MenuItem("显示导航树", nullptr, &app.show_tree);
        ImGui::MenuItem("显示预览面板", nullptr, &app.show_preview);
        ImGui::Separator();
        if (ImGui::MenuItem("深色主题", nullptr, &app.dark_theme)) {
            apply_theme(app.dark_theme);
        }
        if (ImGui::MenuItem("重置面板宽度")) {
            app.left_width = 270.0f;
            app.right_width = 340.0f;
            app.show_tree = true;
            app.show_preview = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("帮助")) {
        if (ImGui::MenuItem("快捷键与关于")) app.about_open_requested = true;
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

void draw_tab_bar(App &app) {
    const float frame_h = ImGui::GetFrameHeight();
    const float bar_h = frame_h + 14.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 5.0f));
    ImGui::BeginChild("##tab_bar", ImVec2(0.0f, bar_h), ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_HorizontalScrollbar);
    int close_index = -1;
    for (int i = 0; i < static_cast<int>(app.sessions.size()); ++i) {
        auto &session = *app.sessions[static_cast<size_t>(i)];
        const bool active = i == app.active_index;
        ImGui::PushID(session.id());
        const ImVec4 accent = accent_color();
        const ImVec4 normal = ImGui::GetStyleColorVec4(ImGuiCol_Tab);
        const ImVec4 selected_bg(accent.x, accent.y, accent.z, is_dark_theme() ? 0.32f : 0.20f);
        ImVec4 hovered = is_dark_theme() ? ImVec4(0.26f, 0.38f, 0.52f, 1.0f)
                                         : ImVec4(0.80f, 0.88f, 0.96f, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, active ? selected_bg : normal);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? selected_bg : hovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, selected_bg);
        const std::string visible = fit_text_ellipsis(session.display_name(), 190.0f);
        const float btn_w = std::clamp(ImGui::CalcTextSize(session.display_name().c_str()).x + 22.0f,
                                       62.0f, 220.0f);
        const std::string label = visible + "###tab_name";
        if (ImGui::Button(label.c_str(), ImVec2(btn_w, frame_h))) {
            app.activate_tab(i);
        }
        if (ImGui::IsItemHovered()) {
            wrapped_tooltip(session.file_path() + "\n单击切换标签");
        }
        if (active) {
            const ImVec2 mn = ImGui::GetItemRectMin();
            const ImVec2 mx = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(mn.x + 4.0f, mx.y - 1.0f),
                                                ImVec2(mx.x - 4.0f, mx.y - 1.0f),
                                                ImGui::ColorConvertFloat4ToU32(accent), 2.0f);
        }
        ImGui::PopStyleColor(3);
        ImGui::SameLine(0.0f, 2.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, active ? selected_bg : normal);
        if (ImGui::Button("×##close_tab", ImVec2(frame_h, frame_h))) {
            close_index = i;
        }
        if (ImGui::IsItemHovered()) wrapped_tooltip("关闭标签 (Ctrl+W)");
        ImGui::PopStyleColor();
        ImGui::PopID();
        ImGui::SameLine(0.0f, 8.0f);
    }
    if (ImGui::Button("+##open_tab", ImVec2(frame_h, frame_h))) {
        app.open_file_dialog();
    }
    if (ImGui::IsItemHovered()) wrapped_tooltip("打开 HDF5 文件 (Ctrl+O)");
    ImGui::EndChild();
    ImGui::PopStyleVar();
    if (close_index >= 0) app.close_tab(close_index);
}

void draw_path_segment(App &app, doc::FileSession &session, const std::string &label,
                       const std::string &path, bool clickable, bool current) {
    ImGui::PushID(path.c_str());
    const float start_x = ImGui::GetCursorPosX();
    const float text_w = ImGui::CalcTextSize(label.c_str()).x;
    const float width = text_w + 10.0f;
    bool clicked = false;
    if (clickable) {
        const ImVec4 accent = accent_color();
        if (current) {
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(accent.x, accent.y, accent.z, 0.18f));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(accent.x, accent.y, accent.z, 0.26f));
        }
        clicked = ImGui::Selectable("##seg", current, ImGuiSelectableFlags_None,
                                    ImVec2(width, ImGui::GetFrameHeight()));
        if (current) ImGui::PopStyleColor(2);
    } else {
        ImGui::Dummy(ImVec2(width, ImGui::GetFrameHeight()));
    }
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorPosX(start_x + 5.0f);
    if (!clickable) ImGui::PushStyleColor(ImGuiCol_Text, muted_color());
    if (current) ImGui::PushStyleColor(ImGuiCol_Text, accent_color());
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label.c_str());
    if (current) ImGui::PopStyleColor();
    if (!clickable) ImGui::PopStyleColor();
    wrapped_tooltip(path);
    if (clicked) navigate_with_status(app, session, path);
    ImGui::PopID();
}

struct PathSegment {
    std::string label;
    std::string path;
    bool clickable = true;
    bool current = false;
};

std::vector<PathSegment> build_path_segments(const doc::Location &location) {
    std::vector<PathSegment> segments;
    PathSegment root;
    root.label = "/";
    root.path = "/";
    root.clickable = true;
    root.current = location.path == "/" && location.kind == core::ObjectKind::Group;
    segments.push_back(root);
    if (location.path == "/") return segments;

    const auto parts = core::split_hdf5_path(location.path);
    std::string prefix;
    for (size_t i = 0; i < parts.size(); ++i) {
        prefix += '/';
        prefix += parts[i];
        const bool is_last = i + 1 == parts.size();
        PathSegment seg;
        seg.label = parts[i];
        seg.path = prefix;
        const bool is_current_object = is_last && location.kind != core::ObjectKind::Group;
        seg.clickable = !is_current_object;
        seg.current = is_current_object ||
                      (is_last && location.kind == core::ObjectKind::Group && prefix == location.path);
        segments.push_back(seg);
    }
    return segments;
}

void draw_path_bar(App &app, doc::FileSession &session, float width) {
    const auto segments = build_path_segments(session.location());
    const float sep_w = ImGui::CalcTextSize("›").x + 4.0f;
    float total = 0.0f;
    for (size_t i = 0; i < segments.size(); ++i) {
        total += ImGui::CalcTextSize(segments[i].label.c_str()).x + 10.0f;
        if (i + 1 < segments.size()) total += sep_w;
    }

    auto separator = []() {
        ImGui::SameLine(0.0f, 2.0f);
        text_muted("›");
        ImGui::SameLine(0.0f, 2.0f);
    };

    if (total <= width) {
        for (size_t i = 0; i < segments.size(); ++i) {
            if (i > 0) separator();
            draw_path_segment(app, session, segments[i].label, segments[i].path,
                              segments[i].clickable, segments[i].current);
        }
        return;
    }

    // Keep the last segment visible even for a single very long name.
    if (segments.size() == 2) {
        const float available = width - ImGui::CalcTextSize("/").x - sep_w - 24.0f;
        draw_path_segment(app, session, "/", "/", true, false);
        separator();
        const auto &last = segments.back();
        draw_path_segment(app, session, fit_text_ellipsis(last.label, available), last.path,
                          last.clickable, last.current);
        return;
    }
    // Collapse middle segments into an overflow menu.
    draw_path_segment(app, session, segments.front().label, segments.front().path,
                      segments.front().clickable, segments.front().current);
    separator();
    if (ImGui::Button("…##path_more", ImVec2(26.0f, ImGui::GetFrameHeight()))) {
        ImGui::OpenPopup("##path_more_popup");
    }
    if (ImGui::BeginPopup("##path_more_popup")) {
        for (size_t i = 1; i + 1 < segments.size(); ++i) {
            const std::string label = segments[i].label + "###seg_" + std::to_string(i);
            if (ImGui::MenuItem(label.c_str())) {
                navigate_with_status(app, session, segments[i].path);
            }
        }
        ImGui::EndPopup();
    }
    separator();
    const auto &last = segments.back();
    draw_path_segment(app, session, fit_text_ellipsis(last.label, width - 2 * sep_w - 65),
                      last.path, last.clickable, last.current);
}

void draw_toolbar(App &app) {
    const float frame_h = ImGui::GetFrameHeight();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 5.0f));
    ImGui::BeginChild("##toolbar", ImVec2(0.0f, frame_h + 14.0f), ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    doc::FileSession *session = app.active_session();
    const bool has_session = session != nullptr;

    // Navigation buttons.
    ImGui::BeginDisabled(!has_session || !session->can_go_back());
    if (ImGui::Button("←##nav_back", ImVec2(frame_h + 8.0f, frame_h))) {
        std::string error;
        if (session && session->go_back(error)) {
            app.clear_error();
            app.set_status("后退到：" + session->location().path);
        } else if (!error.empty()) {
            app.report_error(error);
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        wrapped_tooltip("后退 (Alt+←)");
    ImGui::SameLine();
    ImGui::BeginDisabled(!has_session || !session->can_go_forward());
    if (ImGui::Button("→##nav_forward", ImVec2(frame_h + 8.0f, frame_h))) {
        std::string error;
        if (session && session->go_forward(error)) {
            app.clear_error();
            app.set_status("前进到：" + session->location().path);
        } else if (!error.empty()) {
            app.report_error(error);
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        wrapped_tooltip("前进 (Alt+→)");
    ImGui::SameLine();
    ImGui::BeginDisabled(!has_session || !session->can_go_up());
    if (ImGui::Button("↑##nav_up", ImVec2(frame_h + 8.0f, frame_h))) {
        if (session) {
            std::string error;
            if (session->go_up(error)) {
                app.clear_error();
                app.set_status("返回上级：" + session->location().path);
            } else if (!error.empty()) {
                app.report_error(error);
            }
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        wrapped_tooltip("返回上级 (Alt+↑)");
    ImGui::SameLine();

    if (!has_session) {
        ImGui::EndChild();
        ImGui::PopStyleVar();
        return;
    }

    const bool editing = app.path_edit_active && app.path_edit_session_id == session->id();
    if (editing) {
        const float buttons_w = ImGui::CalcTextSize("转到").x + ImGui::CalcTextSize("取消").x +
                                ImGui::GetStyle().FramePadding.x * 8.0f +
                                ImGui::GetStyle().ItemSpacing.x * 2.0f + 24.0f;
        const float input_w = std::max(120.0f, ImGui::GetContentRegionAvail().x - buttons_w);
        if (app.path_edit_focus_requested) {
            ImGui::SetKeyboardFocusHere();
            app.path_edit_focus_requested = false;
        }
        ImGui::SetNextItemWidth(input_w);
        const bool entered = ImGui::InputText(
            "##path_edit", app.path_edit_buffer.data(), app.path_edit_buffer.size(),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        bool cancelled = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        bool committed = entered;
        ImGui::SameLine();
        if (ImGui::Button("转到##path_go")) committed = true;
        ImGui::SameLine();
        if (ImGui::Button("取消##path_cancel")) cancelled = true;
        if (committed) {
            app.commit_path_edit();
        } else if (cancelled) {
            app.cancel_path_edit();
        }
    } else {
        if (ImGui::Button("刷新")) app.refresh_current();
        wrapped_tooltip("刷新当前位置 (F5)");
        ImGui::SameLine();
        const auto &style = ImGui::GetStyle();
        const float action_w = ImGui::CalcTextSize("编辑路径导航预览").x +
                               6 * style.FramePadding.x + 3 * style.ItemSpacing.x;
        const float path_w = std::max(120.0f, ImGui::GetContentRegionAvail().x - action_w - 4);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::BeginChild("##path_bar_area", ImVec2(path_w, frame_h + 4.0f),
                          ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        draw_path_bar(app, *session, path_w);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        ImGui::SameLine();
        if (ImGui::Button("编辑路径")) app.start_path_edit();
        wrapped_tooltip("输入绝对路径 (Ctrl+L)");
        auto panel_toggle = [](const char *label, bool &visible) {
            ImGui::SameLine();
            if (visible) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
            const bool clicked = ImGui::Button(label);
            if (visible) ImGui::PopStyleColor();
            wrapped_tooltip(std::string(visible ? "隐藏" : "显示") + label + "面板");
            if (clicked) visible = !visible;
        };
        panel_toggle("导航", app.show_tree);
        panel_toggle("预览", app.show_preview);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void draw_error_banner(App &app) {
    if (app.error_message.empty()) return;
    const ImVec4 color = error_color();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 6.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(color.x, color.y, color.z, 0.09f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(color.x, color.y, color.z, 0.45f));
    ImGui::BeginChild("##error_banner", ImVec2(0.0f, 0.0f),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::SmallButton("关闭##dismiss_error")) {
        app.clear_error();
    } else {
        ImGui::SameLine();
        if (ImGui::SmallButton("详情")) ImGui::OpenPopup("##error_detail");
        if (ImGui::BeginPopup("##error_detail")) {
            ImGui::BeginChild("##error_text", ImVec2(540, 180));
            text_wrapped(app.error_message);
            ImGui::EndChild();
            if (ImGui::Button("复制详情")) app.copy_text(app.error_message, "错误详情");
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        text_ellipsized(app.error_message.substr(0, app.error_message.find('\n')),
                        ImGui::GetContentRegionAvail().x);
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
}

void draw_status_bar(App &app) {
    const float height = ImGui::GetFrameHeight() + 10.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 4.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    ImGui::BeginChild("##status_bar", ImVec2(0.0f, height), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    badge("只读", success_color());
    ImGui::SameLine();
    const auto *session = app.active_session();
    const float width = ImGui::GetContentRegionAvail().x;
    const float left = width * 0.45f;
    std::string file_info = session ? session->display_name() : "未打开文件";
    if (session && session->file().file_size_known())
        file_info += "  ·  " + viewer::format_byte_size(session->file().file_size());
    text_ellipsized(file_info, left);
    if (session) wrapped_tooltip(session->file_path());
    if (!app.status_message.empty()) {
        const float w = std::min(width - left - 16, ImGui::CalcTextSize(app.status_message.c_str()).x);
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - w);
        ImGui::PushStyleColor(ImGuiCol_Text, muted_color());
        text_ellipsized(app.status_message, w);
        ImGui::PopStyleColor();
        wrapped_tooltip(app.status_message);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void draw_welcome(App &app, float height) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0f, 18.0f));
    ImGui::BeginChild("##welcome", ImVec2(0.0f, height), ImGuiChildFlags_Borders);
    const auto size = ImGui::GetContentRegionAvail();
    auto center = [&](float w) { ImGui::SetCursorPosX((ImGui::GetWindowWidth() - w) * 0.5f); };
    ImGui::SetCursorPosY(std::max(24.0f, size.y * 0.40f - 50.0f));
    ImGui::SetWindowFontScale(1.6f);
    center(ImGui::CalcTextSize("HDF5 Browser").x);
    ImGui::TextUnformatted("HDF5 Browser");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::Spacing();
    ImGui::Spacing();
    center(216);
    ImGui::PushStyleColor(ImGuiCol_Button, accent_color());
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16f, 0.48f, 0.82f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.09f, 0.33f, 0.62f, 1));
    ImGui::PushStyleColor(ImGuiCol_Text, is_dark_theme() ? ImVec4(0.04f,0.09f,0.14f,1) : ImVec4(1,1,1,1));
    if (ImGui::Button("打开文件…    Ctrl+O", ImVec2(216, 42))) app.open_file_dialog();
    ImGui::PopStyleColor(4);
    ImGui::Spacing();
    const char *hint = "也可以将 HDF5 文件拖到这里";
    center(ImGui::CalcTextSize(hint).x);
    text_muted(hint);
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void draw_about_dialog(App &app) {
    const char *title = "快捷键与关于###about_dialog";
    if (app.about_open_requested) {
        ImGui::OpenPopup(title);
        app.about_open_requested = false;
        app.about_open = true;
    }
    if (!ImGui::IsPopupOpen(title, ImGuiPopupFlags_None)) {
        app.about_open = false;
        return;
    }
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::clamp(display.x * 0.5f, 460.0f, 640.0f),
                                    std::clamp(display.y * 0.62f, 420.0f, 620.0f)),
                             ImGuiCond_Appearing);
    bool keep_open = true;
    if (!ImGui::BeginPopupModal(title, &keep_open, ImGuiWindowFlags_NoSavedSettings)) return;
    ImGui::TextColored(accent_color(), "HDF5 Browser");
    ImGui::TextUnformatted("版本 0.1.0 · 只读 HDF5 结构与数据浏览器");
    ImGui::Separator();
    ImGui::Text("HDF5 库版本：%s", core::hdf5_version_string().c_str());
    ImGui::TextUnformatted("许可证：MIT（第三方组件保留各自许可声明，详见 THIRD_PARTY.md）");
    ImGui::Spacing();
    ImGui::TextColored(accent_color(), "快捷键");
    ImGui::Separator();
    const std::pair<const char *, const char *> shortcuts[] = {
        {"Ctrl+O", "打开文件"},
        {"Ctrl+W", "关闭当前标签"},
        {"Ctrl+Tab / Ctrl+Shift+Tab", "切换文件标签"},
        {"Ctrl+L", "编辑路径"},
        {"F5", "刷新当前位置"},
        {"Alt+← / Alt+→", "后退 / 前进"},
        {"Alt+↑", "返回上级"},
        {"单击 / 双击对象", "选择并预览 / 打开对象"},
    };
    if (ImGui::BeginTable("##shortcut_table", 2,
                          ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("按键", ImGuiTableColumnFlags_WidthFixed, 210.0f);
        ImGui::TableSetupColumn("操作", ImGuiTableColumnFlags_WidthStretch);
        for (const auto &row : shortcuts) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.first);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.second);
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    if (ImGui::Button("关闭") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        keep_open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (!keep_open) {
        app.about_open = false;
    }
}

void draw_workspace(App &app, doc::FileSession &session, float height) {
    ImGui::PushID(session.id());
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float full_w = std::max(1.0f, avail.x);
    const float splitter_w = 5.0f;
    const bool show_tree = app.show_tree;
    const bool show_preview = app.show_preview;
    const float min_left = show_tree ? 150.0f : 0;
    const float min_right = show_preview ? 230.0f : 0;
    const float splitters = (show_tree + show_preview) * splitter_w;
    const float sides = std::max(min_left + min_right, full_w - splitters - 450.0f);
    const float max_left = std::min(480.0f, sides - min_right);
    const float left = show_tree ? std::clamp(app.left_width, min_left, max_left) : 0;
    const float max_right = std::min(600.0f, sides - left);
    const float right = show_preview ? std::clamp(app.right_width, min_right, max_right) : 0;
    const float center = std::max(1.0f, full_w - left - right - splitters);

    auto draw_splitter = [&](const char *id, bool invert) {
        ImGui::InvisibleButton(id, ImVec2(splitter_w, height));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        if (hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        if (active) {
            const float delta = ImGui::GetIO().MouseDelta.x;
            if (invert)
                app.right_width = std::clamp(right - delta, min_right, max_right);
            else
                app.left_width = std::clamp(left + delta, min_left, max_left);
        }
        const ImVec2 mn = ImGui::GetItemRectMin();
        const ImVec2 mx = ImGui::GetItemRectMax();
        const ImVec4 color = active ? accent_color() : (hovered ? accent_color() : ImGui::GetStyleColorVec4(ImGuiCol_Separator));
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(mn.x + splitter_w * 0.5f - 1.0f, mn.y + 1.0f),
            ImVec2(mn.x + splitter_w * 0.5f + 1.0f, mx.y - 1.0f),
            ImGui::ColorConvertFloat4ToU32(color));
    };

    if (show_tree) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
        ImGui::BeginChild("##tree_panel", ImVec2(left, height), ImGuiChildFlags_Borders);
        draw_tree_panel(app, session);
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::SameLine(0.0f, 0.0f);
        draw_splitter("##left_splitter", false);
        ImGui::SameLine(0.0f, 0.0f);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##center_panel", ImVec2(center, height), ImGuiChildFlags_Borders);
    switch (session.location().kind) {
        case core::ObjectKind::Group: draw_group_view(app, session); break;
        case core::ObjectKind::Dataset: draw_dataset_view(app, session); break;
        case core::ObjectKind::NamedDatatype: draw_named_type_view(app, session); break;
        default:
            draw_state_box("##bad_location", "无法显示",
                           "当前位置不是可展示的 Group、Dataset 或命名类型。", error_color());
            break;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    if (show_preview) {
        ImGui::SameLine(0.0f, 0.0f);
        draw_splitter("##right_splitter", true);
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
        ImGui::BeginChild("##preview_panel", ImVec2(right, height), ImGuiChildFlags_Borders);
        draw_preview_panel(app, session);
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }
    ImGui::PopID();
}

} // namespace

void draw_main_ui(App &app) {
    app.want_fast_frames = false;
    draw_menu_bar(app);
    const float menu_h = ImGui::GetFrameHeight();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0.0f, menu_h));
    ImGui::SetNextWindowSize(ImVec2(display.x, std::max(1.0f, display.y - menu_h)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##root_window", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoNavFocus);
    ImGui::PopStyleVar(3);

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 3));
    if (app.active_session()) draw_tab_bar(app);
    if (auto *session = app.active_session()) {
        session->begin_ui_frame();
        draw_toolbar(app);
    }
    ImGui::PopStyleVar();
    draw_error_banner(app);

    const float status_h = ImGui::GetFrameHeight() + 10.0f + ImGui::GetStyle().ItemSpacing.y;
    const float content_h = std::max(120.0f, ImGui::GetContentRegionAvail().y - status_h);
    doc::FileSession *session = app.active_session();
    if (!session) {
        draw_welcome(app, content_h);
    } else {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##workspace", ImVec2(0.0f, content_h), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        draw_workspace(app, *session, content_h);
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    // Keep the status bar pinned to the bottom of the root window.
    const float y_before = ImGui::GetCursorPosY();
    const float target_y = ImGui::GetWindowHeight() - status_h;
    if (target_y > y_before) ImGui::SetCursorPosY(target_y);
    draw_status_bar(app);

    ImGui::End();

    draw_about_dialog(app);
    draw_attribute_dialog(app);
    draw_settings_dialog(app);
}

} // namespace h5b::browser
