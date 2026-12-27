#include "browser/heatmap_ui.hpp"

#include "browser/content_views.hpp"
#include "browser/range_ui.hpp"
#include "browser/theme.hpp"
#include "browser/value_views.hpp"
#include "browser/widgets.hpp"
#include "viewer/format.hpp"
#include "viewer/heatmap_view.hpp"
#include "viewer/settings.hpp"

#include <implot.h>

#if defined(__APPLE__)
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <vector>

namespace h5b::browser {
namespace {

using core::ReadState;

std::string state_label(ReadState state) { return viewer::read_state_label(state); }

ImVec4 state_color(ReadState state) {
    switch (state) {
        case ReadState::Error:
        case ReadState::InvalidRange: return error_color();
        case ReadState::Blocked:
        case ReadState::OverBudget:
        case ReadState::NeedsExplicit:
        case ReadState::Unsupported: return warning_color();
        case ReadState::Empty: return muted_color();
        default: return success_color();
    }
}

void draw_wrapped_text(const std::string &text, const ImVec4 &color) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

void fill_text_field(std::array<char, app::HeatmapUiDraft::kFieldSize> &field, double value) {
    field.fill('\0');
    const std::string text = viewer::format_float64_roundtrip(value);
    std::snprintf(field.data(), field.size(), "%s", text.c_str());
}

bool parse_double_field(const std::array<char, app::HeatmapUiDraft::kFieldSize> &field,
                        const std::string &label, double &out, std::string &error) {
    const size_t len = strnlen(field.data(), field.size());
    if (len == 0) {
        error = label + "不能为空，请输入有限浮点数。";
        return false;
    }
    // Allow an optional leading minus/plus and decimal/exponent characters only.
    for (size_t i = 0; i < len; ++i) {
        const char c = field[i];
        const bool ok = (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' ||
                        c == 'e' || c == 'E';
        if (!ok) {
            error = label + "只接受十进制浮点数（不允许空格或非数值字符）。";
            return false;
        }
    }
    errno = 0;
    char *end = nullptr;
    const double value = std::strtod(field.data(), &end);
    if (errno == ERANGE || end != field.data() + len || !std::isfinite(value)) {
        error = label + "不是有效的有限浮点数。";
        return false;
    }
    out = value;
    return true;
}

void sync_heatmap_draft(app::App &app, const doc::FileSession &session,
                        const doc::DatasetViewState &view) {
    const std::string key = std::to_string(session.id()) + "|" + session.location().path;
    if (app.heatmap_draft.key == key) return;
    app.heatmap_draft = app::HeatmapUiDraft{};
    app.heatmap_draft.key = key;
    fill_text_field(app.heatmap_draft.color_min, view.heatmap.color_min);
    fill_text_field(app.heatmap_draft.color_max, view.heatmap.color_max);
}

void draw_swatch(const ImVec4 &color, const char *label) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + h, p.y + h),
                                              ImGui::ColorConvertFloat4ToU32(color));
    ImGui::Dummy(ImVec2(h, h));
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
}

ImVec4 cell_color(const viewer::HeatmapData &data, uint64_t index, uint8_t flag, double vmin,
                  double vmax, int colormap) {
    const auto c = [](float r, float g, float b) { return ImVec4(r, g, b, 1.0f); };
    switch (static_cast<viewer::HeatmapCellFlag>(flag)) {
        case viewer::HeatmapCellFlag::Finite: {
            const double t = vmax > vmin ? (data.values[static_cast<size_t>(index)] - vmin) /
                                               (vmax - vmin)
                                         : 0.0;
            ImVec4 color = ImPlot::SampleColormap(
                static_cast<float>(std::clamp(t, 0.0, 1.0)),
                static_cast<ImPlotColormap>(colormap));
            color.w = 1.0f;
            return color;
        }
        case viewer::HeatmapCellFlag::MixedNonFinite: {
            const double t = vmax > vmin ? (data.values[static_cast<size_t>(index)] - vmin) /
                                               (vmax - vmin)
                                         : 0.0;
            ImVec4 color = ImPlot::SampleColormap(
                static_cast<float>(std::clamp(t, 0.0, 1.0)),
                static_cast<ImPlotColormap>(colormap));
            const float gray = 0.36f;
            const float mix = 0.35f;
            color.x = color.x * (1.0f - mix) + gray * mix;
            color.y = color.y * (1.0f - mix) + gray * mix;
            color.z = color.z * (1.0f - mix) + gray * mix;
            color.w = 1.0f;
            return color;
        }
        case viewer::HeatmapCellFlag::NaN: return c(0.35f, 0.35f, 0.35f);
        case viewer::HeatmapCellFlag::PosInf: return c(1.0f, 0.15f, 0.85f);
        case viewer::HeatmapCellFlag::NegInf: return c(0.0f, 0.85f, 0.95f);
    }
    return c(0.35f, 0.35f, 0.35f);
}

void release_texture_id(unsigned int &texture) {
    if (texture != 0) {
        GLuint id = static_cast<GLuint>(texture);
        glDeleteTextures(1, &id);
        texture = 0;
    }
}

bool ensure_heatmap_texture(app::App &app, const std::string &key,
                            const viewer::HeatmapData &data, double vmin, double vmax,
                            int colormap, std::string &error) {
    app::HeatmapUiState &ui = app.heatmap_ui;
    if (ui.key == key && ui.texture != 0) {
        ui.build_error.clear();
        return true;
    }
    if (ui.key == key && ui.texture == 0 && !ui.build_error.empty()) {
        error = ui.build_error;
        return false;
    }
    // Data, color range or colormap changed: rebuild the bounded texture.
    release_texture_id(ui.texture);
    ui.key = key;
    ui.build_error.clear();
    const uint64_t w64 = data.display_cols;
    const uint64_t h64 = data.display_rows;
    if (w64 == 0 || h64 == 0) {
        error = "热图显示网格为空。";
        ui.build_error = error;
        return false;
    }
    if (w64 > static_cast<uint64_t>(std::numeric_limits<int>::max()) ||
        h64 > static_cast<uint64_t>(std::numeric_limits<int>::max())) {
        error = "热图显示网格尺寸超过 GPU 纹理整数范围，请降低热图分辨率设置。";
        ui.build_error = error;
        return false;
    }
    GLint max_texture = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture);
    if (max_texture > 0 &&
        (w64 > static_cast<uint64_t>(max_texture) ||
         h64 > static_cast<uint64_t>(max_texture))) {
        error = "热图显示网格 " + std::to_string(w64) + " × " + std::to_string(h64) +
                " 超过当前 GPU 最大纹理尺寸 " + std::to_string(max_texture) +
                "，请降低热图分辨率设置。";
        ui.build_error = error;
        return false;
    }
    const size_t w = static_cast<size_t>(w64);
    const size_t h = static_cast<size_t>(h64);
    std::vector<unsigned char> rgba;
    try {
        rgba.resize(w * h * 4);
    } catch (const std::bad_alloc &) {
        error = "热图纹理内存分配失败，请降低热图分辨率设置。";
        ui.build_error = error;
        return false;
    }
    for (size_t ty = 0; ty < h; ++ty) {
        // Upload rows reversed so screen top (Y max) shows the last row and
        // screen bottom (Y min = row_start) shows row_start.
        const size_t display_row = h - 1 - ty;
        for (size_t dc = 0; dc < w; ++dc) {
            const size_t idx = display_row * w + dc;
            const uint8_t flag = idx < data.flags.size() ? data.flags[idx] : 0;
            const ImVec4 color = cell_color(data, idx, flag, vmin, vmax, colormap);
            unsigned char *px = &rgba[(ty * w + dc) * 4];
            px[0] = static_cast<unsigned char>(std::clamp(color.x, 0.0f, 1.0f) * 255.0f + 0.5f);
            px[1] = static_cast<unsigned char>(std::clamp(color.y, 0.0f, 1.0f) * 255.0f + 0.5f);
            px[2] = static_cast<unsigned char>(std::clamp(color.z, 0.0f, 1.0f) * 255.0f + 0.5f);
            px[3] = 255;
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (tex == 0) {
        error = "无法创建 OpenGL 纹理。";
        ui.build_error = error;
        return false;
    }
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    ui.texture = static_cast<unsigned int>(tex);
    return true;
}

void draw_heatmap_controls(app::App &app, doc::FileSession &session,
                           doc::DatasetViewState &view, const viewer::HeatmapData &data,
                           double resolved_min, double resolved_max) {
    sync_heatmap_draft(app, session, view);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    if (ImGui::BeginChild("##heatmap_controls", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
        bool auto_range = view.heatmap.auto_color_range;
        if (ImGui::Checkbox("自动颜色范围##heatmap_auto_range", &auto_range)) {
            viewer::HeatmapViewState requested = view.heatmap;
            requested.auto_color_range = auto_range;
            if (!auto_range) {
                // Seed manual fields with the resolved automatic range if valid.
                requested.color_min = resolved_min;
                requested.color_max = resolved_max;
                fill_text_field(app.heatmap_draft.color_min, requested.color_min);
                fill_text_field(app.heatmap_draft.color_max, requested.color_max);
            }
            std::string error;
            if (!session.set_heatmap_view_state(requested, error)) {
                app.heatmap_draft.error = error;
            } else {
                app.heatmap_draft.error.clear();
            }
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("最小值");
        ImGui::SameLine();
        ImGui::BeginDisabled(view.heatmap.auto_color_range);
        ImGui::PushID("heatmap_color_min");
        ImGui::SetNextItemWidth(130.0f);
        bool commit = false;
        if (ImGui::InputText("##hm_min", app.heatmap_draft.color_min.data(),
                             app.heatmap_draft.color_min.size(),
                             ImGuiInputTextFlags_EnterReturnsTrue |
                                 ImGuiInputTextFlags_AutoSelectAll)) {
            commit = true;
        }
        ImGui::PopID();
        ImGui::SameLine();
        ImGui::TextUnformatted("最大值");
        ImGui::SameLine();
        ImGui::PushID("heatmap_color_max");
        ImGui::SetNextItemWidth(130.0f);
        if (ImGui::InputText("##hm_max", app.heatmap_draft.color_max.data(),
                             app.heatmap_draft.color_max.size(),
                             ImGuiInputTextFlags_EnterReturnsTrue |
                                 ImGuiInputTextFlags_AutoSelectAll)) {
            commit = true;
        }
        ImGui::PopID();
        ImGui::SameLine();
        if (ImGui::Button("应用颜色范围##heatmap_apply") || (commit && !view.heatmap.auto_color_range)) {
            double cmin = 0.0;
            double cmax = 0.0;
            std::string error;
            if (!parse_double_field(app.heatmap_draft.color_min, "颜色最小值", cmin, error) ||
                !parse_double_field(app.heatmap_draft.color_max, "颜色最大值", cmax, error)) {
                app.heatmap_draft.error = error;
            } else {
                viewer::HeatmapViewState requested = view.heatmap;
                requested.auto_color_range = false;
                requested.color_min = cmin;
                requested.color_max = cmax;
                if (!session.set_heatmap_view_state(requested, error)) {
                    app.heatmap_draft.error = error;
                } else {
                    app.heatmap_draft.error.clear();
                }
            }
        }
        ImGui::EndDisabled();

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("色标");
        ImGui::SameLine();
        struct ColormapOption {
            int id;
            const char *name;
        };
        static const std::vector<ColormapOption> kColormaps = {
            {4, "Viridis"}, {5, "Plasma"}, {6, "Hot"}, {7, "Cool"}, {9, "Jet"}, {11, "RdBu"},
        };
        int current_id = view.heatmap.colormap;
        const char *current_name = "Viridis";
        for (const auto &opt : kColormaps) {
            if (opt.id == current_id) current_name = opt.name;
        }
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::BeginCombo("##heatmap_colormap", current_name)) {
            for (const auto &opt : kColormaps) {
                const bool selected = opt.id == current_id;
                if (ImGui::Selectable(opt.name, selected)) {
                    viewer::HeatmapViewState requested = view.heatmap;
                    requested.colormap = opt.id;
                    std::string error;
                    if (!session.set_heatmap_view_state(requested, error)) {
                        app.heatmap_draft.error = error;
                    } else {
                        app.heatmap_draft.error.clear();
                    }
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        text_muted("当前颜色范围 [" + viewer::format_float64_compact(resolved_min, 7) + ", " +
                   viewer::format_float64_compact(resolved_max, 7) + "]" +
                   (view.heatmap.auto_color_range ? "（自动）" : "（手动）"));

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("特殊值：");
        ImGui::SameLine();
        draw_swatch(ImVec4(0.35f, 0.35f, 0.35f, 1.0f), "NaN");
        ImGui::SameLine();
        draw_swatch(ImVec4(1.0f, 0.15f, 0.85f, 1.0f), "+Inf");
        ImGui::SameLine();
        draw_swatch(ImVec4(0.0f, 0.85f, 0.95f, 1.0f), "-Inf");
        ImGui::SameLine();
        text_muted("混合格：有限值均值与灰色混合（降采样时）");

        if (!app.heatmap_draft.error.empty()) {
            draw_wrapped_text(app.heatmap_draft.error, error_color());
        }

        // Summary lines.
        std::string summary = "热图 · 源窗口：行 [" +
                              viewer::format_count(data.row_start) + ", " +
                              viewer::format_count(data.row_start + data.row_count) + ") / 共 " +
                              viewer::format_count(data.total_rows) + " 行，列 [" +
                              viewer::format_count(data.col_start) + ", " +
                              viewer::format_count(data.col_start + data.col_count) + ") / 共 " +
                              viewer::format_count(data.total_cols) + " 列";
        if (data.rank >= 3) {
            summary += "，X=Axis " + std::to_string(data.x_axis) + "，Y=Axis " +
                       std::to_string(data.y_axis);
            std::string fixed_text;
            for (int i = 0; i < data.rank; ++i) {
                if (i == data.x_axis || i == data.y_axis) continue;
                const size_t k = static_cast<size_t>(i);
                if (!fixed_text.empty()) fixed_text += "，";
                fixed_text += "Axis " + std::to_string(i) + "=" +
                              std::to_string(k < data.fixed.size() ? data.fixed[k] : 0);
            }
            if (!fixed_text.empty()) summary += "，固定 " + fixed_text;
        }
        summary += " · 显示网格 " + viewer::format_count(data.display_cols) + " 列 × " +
                   viewer::format_count(data.display_rows) + " 行";
        if (data.display_rows != data.row_count || data.display_cols != data.col_count) {
            summary += "（降采样：每格为源单元格有限值均值，保留 NaN/Inf 特殊标记）";
        } else {
            summary += "（与源窗口 1:1）";
        }
        draw_wrapped_text(summary, muted_color());

        std::string perf = "读取 " + viewer::format_count(data.read_chunks) +
                           " 块（实际 HDF5 读取 " +
                           viewer::format_count(data.read_executions) + " 次）· 读取耗时 " +
                           viewer::format_plot_duration(data.read_ms) + " · 处理耗时 " +
                           viewer::format_plot_duration(data.process_ms) + " · 准备总耗时 " +
                           viewer::format_plot_duration(data.total_ms) + " · 有限值 " +
                           viewer::format_count(data.finite_count) + "，NaN " +
                           viewer::format_count(data.nan_count) + "，+Inf " +
                           viewer::format_count(data.pos_inf_count) + "，-Inf " +
                           viewer::format_count(data.neg_inf_count);
        draw_wrapped_text(perf, muted_color());

        const auto &res = session.settings().resource;
        text_muted("读取预算：单块最多 " + (res.max_read_elements == 0
                                              ? std::string("不限")
                                              : viewer::format_count(res.max_read_elements)) +
                   " 元素 / " + (res.max_read_bytes == 0
                                    ? std::string("不限")
                                    : viewer::format_byte_size(res.max_read_bytes)) +
                   "；热图显示分辨率上限可在“视图 → 设置…”中调整");
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::Spacing();
}

} // namespace

void release_heatmap_texture(app::App &app) {
    release_texture_id(app.heatmap_ui.texture);
    app.heatmap_ui.key.clear();
    app.heatmap_ui.fit_key.clear();
}

void draw_dataset_heatmap_view(app::App &app, doc::FileSession &session) {
    const auto &view_ptr = session.dataset_view();
    if (!view_ptr || !view_ptr->info) {
        draw_state_box("##heatmap_no_view", "无法显示热图", "缺少 Dataset 视图状态。",
                       error_color());
        return;
    }
    doc::DatasetViewState &view = *view_ptr;
    ImGui::PushID("heatmap_content");

    // Reuse the H03 matrix/slice window/browse controls for the heatmap window.
    draw_dataset_range_controls(app, session);
    ImGui::Spacing();

    const viewer::HeatmapData *data = nullptr;
    std::string error;
    bool data_ok = false;
    // Resolve range first so manual invalid color range can still keep controls.
    double color_min = 0.0;
    double color_max = 1.0;
    bool color_ok = false;
    std::string color_error;
    {
        data = session.ensure_heatmap_data(error);
        if (data && data->state == ReadState::Success) {
            data_ok = true;
            color_ok = viewer::resolve_heatmap_color_range(*data, view.heatmap, color_min,
                                                           color_max, color_error);
        }
    }
    if (data_ok) {
        draw_heatmap_controls(app, session, view, *data, color_ok ? color_min : data->auto_min,
                              color_ok ? color_max : data->auto_max);
    } else {
        // Ensure controls remain editable even if data preparation failed.
        if (data) {
            draw_heatmap_controls(app, session, view, *data, data->auto_min, data->auto_max);
        }
    }

    if (!data) {
        draw_state_box("##heatmap_missing", "无法准备热图数据",
                       error.empty() ? "缺少热图数据。" : error, error_color());
        ImGui::PopID();
        return;
    }
    if (data->state != ReadState::Success) {
        draw_state_box("##heatmap_state", state_label(data->state).c_str(),
                       data->message.empty() ? "热图请求无法完成。" : data->message,
                       state_color(data->state));
        ImGui::PopID();
        return;
    }
    if (!color_ok) {
        draw_state_box("##heatmap_color_state", "颜色范围无效",
                       color_error.empty() ? "颜色范围无效。" : color_error, error_color());
        ImGui::PopID();
        return;
    }

    const std::string view_key =
        "hmview|" + std::to_string(session.id()) + "|" + session.location().path + "|" +
        viewer::heatmap_range_signature(view.range) + "|" +
        viewer::settings_signature(session.settings());
    const std::string tex_key =
        view_key + "|cmap" + std::to_string(view.heatmap.colormap) + "|range" +
        viewer::format_float64_roundtrip(color_min) + ":" +
        viewer::format_float64_roundtrip(color_max);
    std::string tex_error;
    if (!ensure_heatmap_texture(app, tex_key, *data, color_min, color_max,
                                view.heatmap.colormap, tex_error)) {
        draw_state_box("##heatmap_texture_state", "无法生成热图纹理", tex_error, error_color());
        ImGui::PopID();
        return;
    }

    if (app.heatmap_ui.fit_key != view_key) {
        app.heatmap_ui.fit_key = view_key;
        app.heatmap_ui.fit_pending = true;
    }

    bool reset_fit_clicked = false;
    if (ImGui::Button("适配当前窗口 / 重置缩放##heatmap_fit")) reset_fit_clicked = true;
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("将当前基质窗口范围适配到视图；之后可用 ImPlot 原生滚轮缩放、拖拽平移。");
    }
    ImGui::SameLine();
    text_muted("滚轮缩放 · 拖拽平移 · 双击坐标轴自动适配");

    const float avail_w = std::max(240.0f, ImGui::GetContentRegionAvail().x);
    const float colorbar_w = 96.0f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float plot_w = std::max(180.0f, avail_w - colorbar_w - spacing);
    const float plot_height = std::max(160.0f, ImGui::GetContentRegionAvail().y - 64.0f);
    const float plot_top_y = ImGui::GetCursorPosY();

    const std::string x_label = "列索引 (Axis " + std::to_string(data->x_axis) + ")";
    const std::string y_label = "行索引 (Axis " + std::to_string(data->y_axis) + ")";
    viewer::HeatmapCellSample hover_sample;
    bool hover_valid = false;
    bool has_limits = false;
    double x_min = 0.0, x_max = 1.0, y_min = 0.0, y_max = 1.0;

    if (ImPlot::BeginPlot("##dataset_heatmap_plot", ImVec2(plot_w, plot_height),
                          ImPlotFlags_NoTitle | ImPlotFlags_NoLegend)) {
        ImPlot::SetupAxes(x_label.c_str(), y_label.c_str());
        if (app.heatmap_ui.fit_pending || reset_fit_clicked) {
            const double x0 = static_cast<double>(data->col_start);
            const double x1 = static_cast<double>(data->col_start + data->col_count);
            const double y0 = static_cast<double>(data->row_start);
            const double y1 = static_cast<double>(data->row_start + data->row_count);
            ImPlot::SetupAxisLimits(ImAxis_X1, x0, x1, ImPlotCond_Always);
            ImPlot::SetupAxisLimits(ImAxis_Y1, y0, y1, ImPlotCond_Always);
            app.heatmap_ui.fit_pending = false;
        }
        ImPlot::PlotImage("##heatmap_image", static_cast<ImTextureID>(app.heatmap_ui.texture),
                          ImPlotPoint(static_cast<double>(data->col_start),
                                      static_cast<double>(data->row_start)),
                          ImPlotPoint(static_cast<double>(data->col_start + data->col_count),
                                      static_cast<double>(data->row_start + data->row_count)));
        if (ImPlot::IsPlotHovered()) {
            const ImPlotPoint mouse = ImPlot::GetPlotMousePos();
            if (std::isfinite(mouse.x) && std::isfinite(mouse.y)) {
                hover_sample = viewer::HeatmapCellSample{};
                if (viewer::heatmap_sample_at(*data, mouse.x, mouse.y, hover_sample)) {
                    hover_valid = true;
                    app.heatmap_ui.hover_valid = true;
                    app.heatmap_ui.hover_x = mouse.x;
                    app.heatmap_ui.hover_y = mouse.y;
                } else {
                    app.heatmap_ui.hover_valid = false;
                }
            }
        }
        const ImPlotRect limits = ImPlot::GetPlotLimits();
        if (std::isfinite(limits.X.Min) && std::isfinite(limits.X.Max) &&
            std::isfinite(limits.Y.Min) && std::isfinite(limits.Y.Max)) {
            has_limits = true;
            x_min = limits.X.Min;
            x_max = limits.X.Max;
            y_min = limits.Y.Min;
            y_max = limits.Y.Max;
        }
        (void)has_limits;
        ImPlot::EndPlot();
    }
    app.heatmap_ui.has_limits = has_limits;
    app.heatmap_ui.x_min = x_min;
    app.heatmap_ui.x_max = x_max;
    app.heatmap_ui.y_min = y_min;
    app.heatmap_ui.y_max = y_max;

    ImGui::SameLine();
    ImGui::SetCursorPosY(plot_top_y);
    ImPlot::ColormapScale("数值", color_min, color_max, ImVec2(colorbar_w, plot_height), "%g", 0,
                          static_cast<ImPlotColormap>(view.heatmap.colormap));

    std::string info = "当前坐标范围（源索引）：列 [" + viewer::format_float64_compact(x_min, 7) +
                       ", " + viewer::format_float64_compact(x_max, 7) + "] · 行 [" +
                       viewer::format_float64_compact(y_min, 7) + ", " +
                       viewer::format_float64_compact(y_max, 7) + "] · 显示网格 " +
                       viewer::format_count(data->display_cols) + " × " +
                       viewer::format_count(data->display_rows);
    if (data->display_rows != data->row_count || data->display_cols != data->col_count) {
        info += "（降采样）";
    }
    draw_wrapped_text(info, muted_color());

    if (hover_valid) {
        std::string line = "鼠标：列 " + std::to_string(hover_sample.source_col) + "/" +
                           std::to_string(data->total_cols - 1) + "，行 " +
                           std::to_string(hover_sample.source_row) + "/" +
                           std::to_string(data->total_rows - 1) + " · 显示格 [" +
                           std::to_string(hover_sample.display_row) + ", " +
                           std::to_string(hover_sample.display_col) + "] · ";
        const auto flag = static_cast<viewer::HeatmapCellFlag>(hover_sample.flag);
        if (flag == viewer::HeatmapCellFlag::Finite ||
            flag == viewer::HeatmapCellFlag::MixedNonFinite) {
            line += "值=" + viewer::format_float64_roundtrip(hover_sample.value);
        }
        if (flag != viewer::HeatmapCellFlag::Finite) {
            if (flag == viewer::HeatmapCellFlag::Finite ||
                flag == viewer::HeatmapCellFlag::MixedNonFinite) {
                line += " · ";
            }
            line += "标记=" + std::string(viewer::heatmap_cell_flag_label(hover_sample.flag));
        }
        if (data->display_rows != data->row_count || data->display_cols != data->col_count) {
            line += " · 覆盖源范围 行 [" +
                    std::to_string(hover_sample.source_row_begin) + ", " +
                    std::to_string(hover_sample.source_row_end) + ")，列 [" +
                    std::to_string(hover_sample.source_col_begin) + ", " +
                    std::to_string(hover_sample.source_col_end) + ")";
        }
        draw_wrapped_text(line, accent_color());
    }
    ImGui::PopID();
}

} // namespace h5b::browser
