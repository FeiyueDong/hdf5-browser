#include "app/app.hpp"

#include "browser/browser_ui.hpp"
#include "browser/heatmap_ui.hpp"
#include "browser/theme.hpp"
#include "core/error.hpp"
#include "platform/file_dialog.hpp"
#include "platform/path.hpp"
#include "platform/settings_file.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <GLFW/glfw3.h>
#if defined(__APPLE__)
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <system_error>

namespace h5b::app {
namespace {

void glfw_error_callback(int code, const char *description) {
    std::cerr << "GLFW 错误 " << code << ": " << (description ? description : "") << '\n';
}

void glfw_drop_callback(GLFWwindow *window, int count, const char **paths) {
    auto *app = static_cast<App *>(glfwGetWindowUserPointer(window));
    if (!app || !paths) return;
    for (int i = 0; i < count; ++i) {
        if (paths[i] && *paths[i]) app->dropped_paths.emplace_back(paths[i]);
    }
}

std::string find_cjk_font() {
    const std::vector<std::string> candidates = {
#ifdef _WIN32
        "C:/Windows/Fonts/msyh.ttc",
        "C:/Windows/Fonts/msyh.ttf",
        "C:/Windows/Fonts/simhei.ttf",
        "C:/Windows/Fonts/simsun.ttc",
        "C:/Windows/Fonts/Deng.ttf",
        "C:/Windows/Fonts/NotoSansCJK-Regular.ttc",
#elif defined(__APPLE__)
        "/System/Library/Fonts/PingFang.ttc",
        "/System/Library/Fonts/STHeiti Medium.ttc",
        "/Library/Fonts/Arial Unicode.ttf",
#else
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/wenquanyi/wqy-zenhei/wqy-zenhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Light.ttc",
#endif
    };
    for (const auto &candidate : candidates) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
    }
    return {};
}

std::string join_lines(const std::vector<std::string> &lines) {
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i) out += '\n';
        out += lines[i];
    }
    return out;
}

} // namespace

bool App::init(const std::vector<std::string> &args) {
    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) {
        std::cerr << "无法初始化 GLFW（请检查图形环境）\n";
        return false;
    }
#if defined(__APPLE__)
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glsl_version = "#version 150";
#else
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glsl_version = "#version 130";
#endif
    glfwWindowHint(GLFW_MAXIMIZED, GLFW_TRUE);
    window = glfwCreateWindow(1440, 900, "HDF5 Browser", nullptr, nullptr);
    if (!window) {
        std::cerr << "无法创建窗口（请确认图形环境与 OpenGL 可用）\n";
        glfwTerminate();
        return false;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    glfwSetWindowSizeLimits(window, 1024, 640, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwSetWindowUserPointer(window, this);
    glfwSetDropCallback(window, glfw_drop_callback);

    std::string nfd_error;
    nfd_ready = platform::initialize_file_dialog(nfd_error);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.IniFilename = nullptr; // no stray imgui.ini; settings management is a later stage
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version.c_str());
    browser::apply_theme(dark_theme);

    // Load a CJK-capable font; the font file is looked up on the host system
    // rather than redistributed with the repository. Add symbol ranges used by
    // the toolbar/path controls on top of the full Chinese range.
    static ImVector<ImWchar> glyph_ranges;
    {
        ImFontGlyphRangesBuilder builder;
        builder.AddRanges(io.Fonts->GetGlyphRangesChineseFull());
        // Symbols used by controls (the CJK font lacks U+FFFD, so invalid UTF-8
        // bytes are displayed as visible "\\xNN" escapes instead).
        builder.AddText("←→↑↓›‹…×·•—–±°▶◀▸▾");
        builder.BuildRanges(&glyph_ranges);
    }
    const std::string font_path = find_cjk_font();
    ImFont *font = nullptr;
    if (!font_path.empty()) {
        font = io.Fonts->AddFontFromFileTTF(font_path.c_str(), 18.0f, nullptr,
                                            glyph_ranges.Data);
    }
    if (!font) {
        font = io.Fonts->AddFontDefault();
        if (font_path.empty()) {
            report_error("未找到中文字体，界面中的中文可能显示为方框；可安装 Noto Sans CJK 或文泉驿字体。");
        } else {
            report_error("中文字体加载失败：" + font_path);
        }
    }
    io.FontDefault = font;
    if (!nfd_ready) {
        report_error("原生文件对话框不可用：" + nfd_error +
                     "\n仍可通过命令行参数或拖放文件打开 HDF5。");
    }

    settings_path = platform::default_settings_path();
    if (!settings_path.empty()) {
        auto loaded = platform::load_app_settings(settings_path);
        settings = loaded.settings;
        if (!loaded.ok && !loaded.error.empty()) settings_load_error = loaded.error;
    }
    settings_draft = settings;

    status_message = "请打开 HDF5 文件（Ctrl+O），或将文件拖放到窗口";
    if (!args.empty()) {
        open_paths(args);
    }
    if (!settings_load_error.empty()) {
        report_error("配置文件存在问题，已使用默认/有效值：\n" + settings_load_error);
    }
    return true;
}

int App::run() {
    while (!glfwWindowShouldClose(window)) {
        // Events wake glfwWaitEventsTimeout immediately; the timeout only sets
        // the idle refresh rate. Pending budgeted previews need fast frames.
        const double wait_seconds = want_fast_frames ? 0.016 : 0.5;
        glfwWaitEventsTimeout(wait_seconds);
        if (glfwWindowShouldClose(window)) break;

        if (!dropped_paths.empty()) {
            auto paths = std::move(dropped_paths);
            dropped_paths.clear();
            open_paths(paths);
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        if (doc::FileSession *session = active_session()) session->begin_ui_frame();
        process_keyboard_shortcuts();
        browser::draw_main_ui(*this);
        ImGui::Render();

        int fb_width = 0;
        int fb_height = 0;
        glfwGetFramebufferSize(window, &fb_width, &fb_height);
        glViewport(0, 0, fb_width, fb_height);
        if (dark_theme)
            glClearColor(0.115f, 0.13f, 0.155f, 1.0f);
        else
            glClearColor(0.945f, 0.955f, 0.97f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    sessions.clear();
    browser::release_heatmap_texture(*this);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    platform::shutdown_file_dialog();
    if (window) {
        glfwDestroyWindow(window);
        window = nullptr;
    }
    glfwTerminate();
    return 0;
}

doc::FileSession *App::active_session() {
    if (active_index < 0 || active_index >= static_cast<int>(sessions.size())) return nullptr;
    return sessions[static_cast<size_t>(active_index)].get();
}

const doc::FileSession *App::active_session() const {
    if (active_index < 0 || active_index >= static_cast<int>(sessions.size())) return nullptr;
    return sessions[static_cast<size_t>(active_index)].get();
}

doc::FileSession *App::session_by_id(int id) {
    for (auto &session : sessions) {
        if (session && session->id() == id) return session.get();
    }
    return nullptr;
}

const doc::FileSession *App::session_by_id(int id) const {
    for (const auto &session : sessions) {
        if (session && session->id() == id) return session.get();
    }
    return nullptr;
}

bool App::open_paths(const std::vector<std::string> &paths, bool report_summary) {
    (void)report_summary;
    std::vector<std::string> errors;
    int opened = 0;
    int switched = 0;
    for (const std::string &raw : paths) {
        if (raw.empty()) continue;
        const std::string canonical = platform::canonical_file_path(raw);
        const std::string lookup = canonical.empty() ? raw : canonical;
        int existing = -1;
        for (int i = 0; i < static_cast<int>(sessions.size()); ++i) {
            if (sessions[static_cast<size_t>(i)]->file_path() == lookup) {
                existing = i;
                break;
            }
        }
        if (existing >= 0) {
            activate_tab(existing);
            ++switched;
            continue;
        }
        auto result = doc::FileSession::open(lookup, settings);
        if (!result.ok()) {
            errors.push_back(result.error());
            continue;
        }
        sessions.push_back(result.take());
        ++opened;
        const int index = static_cast<int>(sessions.size()) - 1;
        active_index = index;
        cancel_path_edit();
        clear_error();
        text_state = TextViewState{};
        table_detail_text_state = TextViewState{};
        ++switched; // active tab changed
    }
    if (!errors.empty()) {
        report_error("打开文件失败：\n" + join_lines(errors));
    }
    if (opened > 0 && errors.empty()) {
        if (opened == 1 && switched == 1) {
            const auto *active = active_session();
            set_status("已打开：" + (active ? active->file_path() : std::string()));
        } else {
            set_status("已打开 " + std::to_string(opened) + " 个文件");
        }
    } else if (switched > 0 && opened == 0 && errors.empty()) {
        const auto *active = active_session();
        set_status("已切换到已打开的文件：" + (active ? active->display_name() : std::string()));
    }
    return errors.empty();
}

void App::open_file_dialog() {
    if (!nfd_ready) {
        report_error("原生文件对话框不可用，无法显示文件选择器。\n可通过命令行参数或拖放文件打开 HDF5。");
        return;
    }
    std::string default_dir;
    if (const doc::FileSession *session = active_session()) {
        std::filesystem::path path = platform::path_from_utf8(session->file_path());
        default_dir = platform::path_to_utf8(path.parent_path());
    }
    platform::FileDialogResult result = platform::open_files_dialog(default_dir);
    if (!result.error.empty()) {
        report_error(result.error);
        return;
    }
    if (result.cancelled || result.paths.empty()) return;
    open_paths(result.paths);
}

void App::activate_tab(int index) {
    if (index < 0 || index >= static_cast<int>(sessions.size())) return;
    if (index == active_index) return;
    active_index = index;
    cancel_path_edit();
    close_attribute_dialog();
    filter_buffer_session_id = -1;
    const auto *session = active_session();
    if (session) set_status("当前文件：" + session->display_name());
}

void App::activate_next_tab(int delta) {
    if (sessions.size() <= 1) return;
    const int count = static_cast<int>(sessions.size());
    int next = (active_index + delta) % count;
    if (next < 0) next += count;
    activate_tab(next);
}

void App::close_tab(int index) {
    if (index < 0 || index >= static_cast<int>(sessions.size())) return;
    const int closed_id = sessions[static_cast<size_t>(index)]->id();
    const std::string closed_name = sessions[static_cast<size_t>(index)]->display_name();
    sessions.erase(sessions.begin() + index);
    if (sessions.empty()) {
        active_index = -1;
    } else if (active_index == index) {
        active_index = std::min(index, static_cast<int>(sessions.size()) - 1);
    } else if (active_index > index) {
        --active_index;
    }
    if (path_edit_active && path_edit_session_id == closed_id) cancel_path_edit();
    if (attribute_dialog.session_id == closed_id || attribute_dialog.open) close_attribute_dialog();
    if (table_selection_session_id == closed_id) {
        table_selection_session_id = -1;
        table_selection_key.clear();
    }
    if (filter_buffer_session_id == closed_id) filter_buffer_session_id = -1;
    text_state = TextViewState{};
    table_detail_text_state = TextViewState{};
    set_status("已关闭标签：" + closed_name);
}

void App::report_error(const std::string &message) {
    error_message = message.empty() ? "未知错误" : message;
    status_message = "操作未完成";
}

void App::clear_error() { error_message.clear(); }

void App::set_status(std::string message) { status_message = std::move(message); }

void App::copy_text(const std::string &text, const std::string &what) {
    ImGuiIO &io = ImGui::GetIO();
    io.SetClipboardTextFn(io.ClipboardUserData, text.c_str());
    std::string message = "已复制：" + what;
    if (text.empty()) message += "（空内容）";
    set_status(std::move(message));
}

void App::start_path_edit() {
    doc::FileSession *session = active_session();
    if (!session) return;
    const size_t capacity = 1024;
    path_edit_active = true;
    path_edit_session_id = session->id();
    path_edit_buffer.assign(capacity, '\0');
    const std::string &path = session->location().path;
    std::memcpy(path_edit_buffer.data(), path.data(), std::min(path.size(), capacity - 1));
    path_edit_error.clear();
    path_edit_focus_requested = true;
}

void App::cancel_path_edit() {
    path_edit_active = false;
    path_edit_session_id = -1;
    path_edit_buffer.clear();
    path_edit_error.clear();
    path_edit_focus_requested = false;
}

bool App::commit_path_edit() {
    doc::FileSession *session = session_by_id(path_edit_session_id);
    if (!session) {
        cancel_path_edit();
        return false;
    }
    const std::string typed(path_edit_buffer.c_str());
    std::string error;
    if (!session->navigate_to_path(typed, error)) {
        path_edit_error = error;
        path_edit_focus_requested = true;
        report_error("无法定位到 \"" + typed + "\"：\n" + error);
        return false;
    }
    path_edit_active = false;
    path_edit_session_id = -1;
    path_edit_buffer.clear();
    path_edit_error.clear();
    clear_error();
    set_status("已定位：" + session->location().path);
    return true;
}

void App::request_attribute_dialog(const std::string &object_path, const std::string &attr_name) {
    doc::FileSession *session = active_session();
    if (!session) return;
    attribute_dialog = AttributeDialogState{};
    attribute_dialog.open = true;
    attribute_dialog.open_requested = true;
    attribute_dialog.session_id = session->id();
    attribute_dialog.object_path = object_path;
    attribute_dialog.attr_name = attr_name;
    modal_text_state = TextViewState{};
    modal_detail_text_state = TextViewState{};
}

void App::close_attribute_dialog() {
    attribute_dialog.open = false;
    attribute_dialog.open_requested = false;
    attribute_dialog.close_requested = false;
    attribute_dialog.explicit_granted = false;
    attribute_dialog.explicit_attempted = false;
    attribute_dialog.explicit_result_ok = false;
    attribute_dialog.explicit_read = core::DataRead{};
    attribute_dialog.explicit_error.clear();
}

void App::request_settings_dialog() {
    settings_open_requested = true;
}

void App::apply_settings_runtime(const viewer::AppSettings &new_settings) {
    settings = viewer::normalize_settings(new_settings);
    for (auto &session : sessions) {
        if (session) session->apply_settings(settings);
    }
    plot_ui = PlotUiState{};
    heatmap_draft = HeatmapUiDraft{};
    heatmap_ui.key.clear();
    heatmap_ui.fit_key.clear();
    heatmap_ui.fit_pending = true;
    range_draft.error.clear();
    compound_draft.error.clear();
    plot_draft.error.clear();
}

void App::process_keyboard_shortcuts() {
    ImGuiIO &io = ImGui::GetIO();
    if (attribute_dialog.open || about_open || settings_open) return;
    if (io.WantTextInput || path_edit_active) return;

    const bool ctrl = io.KeyCtrl && !io.KeyAlt && !io.KeySuper;
    const bool alt = io.KeyAlt && !io.KeyCtrl && !io.KeySuper;

    if (ctrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_O, false)) {
        open_file_dialog();
        return;
    }
    if (ctrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_W, false)) {
        close_tab(active_index);
        return;
    }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
        activate_next_tab(io.KeyShift ? -1 : 1);
        return;
    }
    if (ctrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_L, false)) {
        start_path_edit();
        return;
    }
    if (alt && ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) {
        if (doc::FileSession *session = active_session()) {
            std::string error;
            if (session->go_back(error)) {
                clear_error();
                set_status("后退到：" + session->location().path);
            } else if (!error.empty()) {
                report_error(error);
            }
        }
        return;
    }
    if (alt && ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) {
        if (doc::FileSession *session = active_session()) {
            std::string error;
            if (session->go_forward(error)) {
                clear_error();
                set_status("前进到：" + session->location().path);
            } else if (!error.empty()) {
                report_error(error);
            }
        }
        return;
    }
    if (alt && ImGui::IsKeyPressed(ImGuiKey_UpArrow, false)) {
        if (doc::FileSession *session = active_session()) {
            std::string error;
            if (session->go_up(error)) {
                clear_error();
                set_status("返回上级 Group：" + session->location().path);
            } else if (!error.empty()) {
                report_error(error);
            }
        }
        return;
    }
    if (!ctrl && !alt && ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
        if (doc::FileSession *session = active_session()) {
            std::string error;
            if (session->refresh_location(error)) {
                clear_error();
                range_draft = RangeUiDraft{}; // dataset range may have reset to defaults
                plot_draft = PlotUiDraft{};
                plot_ui = PlotUiState{};
                heatmap_draft = HeatmapUiDraft{};
                heatmap_ui.key.clear();
                heatmap_ui.fit_key.clear();
                heatmap_ui.fit_pending = true;
                set_status("已刷新：" + session->location().path);
            } else {
                report_error("刷新失败：" + error);
            }
        }
    }
}

} // namespace h5b::app
