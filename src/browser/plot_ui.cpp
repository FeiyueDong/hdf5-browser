#include "browser/plot_ui.hpp"

#include "browser/content_views.hpp"
#include "browser/range_ui.hpp"
#include "browser/theme.hpp"
#include "browser/value_views.hpp"
#include "browser/widgets.hpp"
#include "viewer/format.hpp"
#include "viewer/plot_view.hpp"
#include "viewer/settings.hpp"

#include <implot.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace h5b::browser {
namespace {

using core::ReadState;
using viewer::DatasetViewMode;
using viewer::PlotDirection;
using viewer::PlotViewState;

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

std::string format_axis_double(double value) {
    if (!std::isfinite(value)) return std::isnan(value) ? "NaN" : (value > 0 ? "Inf" : "-Inf");
    return viewer::format_float64_compact(value, 7);
}

std::string limit_text(uint64_t limit) {
    return limit == 0 ? std::string("不限") : viewer::format_count(limit);
}

uint64_t plot_x_total(const core::DatasetInfo &info, const PlotViewState &state) {
    const auto &dims = info.space.dims;
    if (info.space.rank == 1 && !dims.empty()) return dims[0];
    if (state.x_axis >= 0 && state.x_axis < static_cast<int>(dims.size())) {
        return dims[static_cast<size_t>(state.x_axis)];
    }
    return dims.empty() ? 0 : dims.back();
}

uint64_t plot_series_total(const core::DatasetInfo &info, const PlotViewState &state) {
    const auto &dims = info.space.dims;
    if (info.space.rank >= 2 && state.series_axis >= 0 &&
        state.series_axis < static_cast<int>(dims.size())) {
        return dims[static_cast<size_t>(state.series_axis)];
    }
    return 1;
}

void fill_plot_draft_fields(app::PlotUiDraft &draft, const PlotViewState &state,
                            const core::DatasetInfo &info,
                            const viewer::AppSettings &settings) {
    const uint64_t x_total = plot_x_total(info, state);
    if (state.range.full) {
        fill_decimal_field(draft.start, 0);
        fill_decimal_field(draft.count,
                           std::min<uint64_t>(x_total, settings.display.plot_local_default_count));
    } else {
        fill_decimal_field(draft.start, state.range.start);
        fill_decimal_field(draft.count, state.range.count);
    }
    fill_decimal_field(draft.series_start, state.series_start);
    fill_decimal_field(draft.series_count, state.series_count == 0 ? 1 : state.series_count);
    const int rank = info.space.rank;
    draft.fixed.resize(static_cast<size_t>(std::max(0, rank)));
    for (int i = 0; i < rank; ++i) {
        const size_t k = static_cast<size_t>(i);
        fill_decimal_field(draft.fixed[k], k < state.fixed.size() ? state.fixed[k] : 0);
    }
}

void sync_plot_draft(app::App &app, const doc::FileSession &session,
                     const doc::DatasetViewState &view) {
    const std::string key = std::to_string(session.id()) + "|" + session.location().path;
    if (app.plot_draft.key == key) return;
    app.plot_draft = app::PlotUiDraft{};
    app.plot_draft.key = key;
    if (view.info) {
        fill_plot_draft_fields(app.plot_draft, view.plot_state, *view.info, session.settings());
    }
}

bool apply_plot_state(app::App &app, doc::FileSession &session, doc::DatasetViewState &view,
                      const PlotViewState &requested) {
    std::string error;
    const bool ok = session.set_plot_view_state(requested, error);
    (void)error;
    app.plot_draft.error.clear();
    if (view.info) {
        fill_plot_draft_fields(app.plot_draft, view.plot_state, *view.info, session.settings());
    }
    return ok;
}

bool apply_plot_draft(app::App &app, doc::FileSession &session, doc::DatasetViewState &view) {
    PlotViewState requested = view.plot_state;
    std::string error;
    if (!requested.range.full) {
        uint64_t start = 0;
        uint64_t count = 0;
        if (!parse_decimal_field(app.plot_draft.start, "起始索引", start, error) ||
            !parse_decimal_field(app.plot_draft.count, "横坐标数据点数", count, error)) {
            app.plot_draft.error = error;
            return false;
        }
        requested.range.start = start;
        requested.range.count = count;
    }
    if (requested.rank >= 2) {
        uint64_t series_start = 0;
        uint64_t series_count = 0;
        if (!parse_decimal_field(app.plot_draft.series_start, "起始曲线", series_start,
                                 error) ||
            !parse_decimal_field(app.plot_draft.series_count, "曲线数量", series_count,
                                 error)) {
            app.plot_draft.error = error;
            return false;
        }
        requested.series_start = series_start;
        requested.series_count = series_count;
        if (requested.fixed.size() != static_cast<size_t>(requested.rank)) {
            requested.fixed.assign(static_cast<size_t>(requested.rank), 0);
        }
        if (requested.rank >= 3) {
            for (int i = 0; i < requested.rank; ++i) {
                if (i == requested.x_axis || i == requested.series_axis) continue;
                const size_t k = static_cast<size_t>(i);
                if (k >= app.plot_draft.fixed.size()) {
                    app.plot_draft.error = "固定索引输入状态不完整。";
                    return false;
                }
                uint64_t value = 0;
                const std::string label = "维度 " + std::to_string(i) + " 固定索引";
                if (!parse_decimal_field(app.plot_draft.fixed[k], label, value, error)) {
                    app.plot_draft.error = error;
                    return false;
                }
                requested.fixed[k] = value;
            }
        }
    }
    return apply_plot_state(app, session, view, requested);
}

void draw_axis_controls(app::App &app, doc::FileSession &session, doc::DatasetViewState &view,
                        bool &commit_requested) {
    const auto &info = *view.info;
    const auto &space = info.space;
    const int rank = space.rank;
    const auto &dims = space.dims;
    if (rank < 2 || dims.size() != static_cast<size_t>(rank)) return;

    if (rank == 2) {
        const bool row =
            viewer::plot_direction_for(view.plot_state, 2) == PlotDirection::ByRow;
        if (ImGui::RadioButton("按行绘制##plot_by_row", row)) {
            if (!row) {
                PlotViewState requested = view.plot_state;
                requested.rank = 2;
                requested.shape = dims;
                requested.fixed.assign(2, 0);
                requested.range = viewer::PlotRangeRequest{};
                requested.series_start = 0;
                requested.series_count = 1;
                viewer::set_plot_direction(requested, 2, PlotDirection::ByRow);
                apply_plot_state(app, session, view, requested);
            }
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("按列绘制##plot_by_col", !row)) {
            if (row) {
                PlotViewState requested = view.plot_state;
                requested.rank = 2;
                requested.shape = dims;
                requested.fixed.assign(2, 0);
                requested.range = viewer::PlotRangeRequest{};
                requested.series_start = 0;
                requested.series_count = 1;
                viewer::set_plot_direction(requested, 2, PlotDirection::ByColumn);
                apply_plot_state(app, session, view, requested);
            }
        }
        return;
    }

    std::vector<std::string> items;
    items.reserve(static_cast<size_t>(rank));
    for (int i = 0; i < rank; ++i) {
        items.push_back("Axis " + std::to_string(i) + "（大小 " +
                        viewer::format_count(dims[static_cast<size_t>(i)]) + "）");
    }
    const int old_x = view.plot_state.x_axis;
    const int old_s = view.plot_state.series_axis;
    auto change_axes = [&](int new_x, int new_s) {
        if (new_x == new_s) {
            app.plot_draft.error = "横坐标轴与曲线轴必须是两个不同的维度（可使用“交换轴”按钮）。";
            return;
        }
        PlotViewState requested = view.plot_state;
        std::string error;
        if (!viewer::update_plot_axes(requested, space, new_x, new_s, error,
                                      session.settings())) {
            app.plot_draft.error = error;
            return;
        }
        app.plot_draft.error.clear();
        apply_plot_state(app, session, view, requested);
    };

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("横坐标轴（X）");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::min(220.0f, std::max(130.0f, ImGui::GetContentRegionAvail().x)));
    if (ImGui::BeginCombo("##plot_x_axis",
                          items[static_cast<size_t>(std::clamp(old_x, 0, rank - 1))].c_str())) {
        for (int i = 0; i < rank; ++i) {
            const bool selected = i == old_x;
            if (ImGui::Selectable(items[static_cast<size_t>(i)].c_str(), selected)) {
                change_axes(i, old_s);
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("曲线序列轴");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(
        std::min(220.0f, std::max(130.0f, ImGui::GetContentRegionAvail().x - 110.0f)));
    if (ImGui::BeginCombo("##plot_series_axis",
                          items[static_cast<size_t>(std::clamp(old_s, 0, rank - 1))].c_str())) {
        for (int i = 0; i < rank; ++i) {
            const bool selected = i == old_s;
            if (ImGui::Selectable(items[static_cast<size_t>(i)].c_str(), selected)) {
                change_axes(old_x, i);
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("交换轴##plot_swap_axes")) {
        change_axes(old_s, old_x);
    }

    for (int i = 0; i < rank; ++i) {
        if (i == old_x || i == old_s) continue;
        const size_t k = static_cast<size_t>(i);
        if (k >= app.plot_draft.fixed.size()) {
            fill_plot_draft_fields(app.plot_draft, view.plot_state, info, session.settings());
        }
        ImGui::AlignTextToFramePadding();
        const std::string label = "Axis " + std::to_string(i) + " 固定索引（0–" +
                                  viewer::format_count(dims[k] - 1) + "）";
        ImGui::TextUnformatted(label.c_str());
        ImGui::SameLine();
        ImGui::PushID(1000 + i);
        ImGui::SetNextItemWidth(86.0f);
        if (ImGui::InputText("##plot_fixed_index", app.plot_draft.fixed[k].data(),
                             app.plot_draft.fixed[k].size(),
                             ImGuiInputTextFlags_EnterReturnsTrue |
                                 ImGuiInputTextFlags_AutoSelectAll)) {
            commit_requested = true;
        }
        ImGui::PopID();
    }
}

void draw_curve_controls(app::App &app, doc::FileSession &session,
                         doc::DatasetViewState &view) {
    const auto &info = *view.info;
    const uint64_t x_total = plot_x_total(info, view.plot_state);
    const uint64_t series_total = plot_series_total(info, view.plot_state);
    sync_plot_draft(app, session, view);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    if (ImGui::BeginChild("##curve_controls", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
        bool commit_requested = false;
        if (info.space.rank >= 2) {
            draw_axis_controls(app, session, view, commit_requested);
        }

        const bool is_full = view.plot_state.range.full;
        if (ImGui::RadioButton("全部点##plot_range_full", is_full)) {
            if (!is_full) {
                PlotViewState requested = view.plot_state;
                requested.range = viewer::PlotRangeRequest{};
                apply_plot_state(app, session, view, requested);
            }
        }
        if (ImGui::IsItemHovered()) {
            wrapped_tooltip("读取并绘制所选横坐标轴的完整范围；大型数据集通过分块读取，"
                            "默认不强制降采样。");
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("自选范围##plot_range_local", !is_full)) {
            if (is_full) {
                PlotViewState requested = view.plot_state;
                requested.range.full = false;
                requested.range.start = 0;
                requested.range.count = std::min<uint64_t>(
                    x_total, session.settings().display.plot_local_default_count);
                if (requested.range.count == 0) requested.range.count = 1;
                apply_plot_state(app, session, view, requested);
            }
        }
        ImGui::SameLine();
        text_muted("共 " + viewer::format_count(x_total) + " 个点");

        if (!is_full) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("起始索引");
            ImGui::SameLine();
            ImGui::PushID("plot_range_start");
            ImGui::SetNextItemWidth(100.0f);
            if (ImGui::InputText("##plot_start_input", app.plot_draft.start.data(),
                                 app.plot_draft.start.size(),
                                 ImGuiInputTextFlags_EnterReturnsTrue |
                                     ImGuiInputTextFlags_AutoSelectAll)) {
                commit_requested = true;
            }
            ImGui::PopID();
            ImGui::SameLine();
            ImGui::TextUnformatted("数据点数");
            ImGui::SameLine();
            ImGui::PushID("plot_range_count");
            ImGui::SetNextItemWidth(100.0f);
            if (ImGui::InputText("##plot_count_input", app.plot_draft.count.data(),
                                 app.plot_draft.count.size(),
                                 ImGuiInputTextFlags_EnterReturnsTrue |
                                     ImGuiInputTextFlags_AutoSelectAll)) {
                commit_requested = true;
            }
            ImGui::PopID();
            if (info.space.rank == 1) {
                ImGui::SameLine();
                if (ImGui::Button("应用##plot_apply_range")) commit_requested = true;
            }
        }
        if (info.space.rank >= 2) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("起始曲线");
            ImGui::SameLine();
            ImGui::PushID("plot_series_start");
            ImGui::SetNextItemWidth(90.0f);
            if (ImGui::InputText("##plot_series_start_input", app.plot_draft.series_start.data(),
                                 app.plot_draft.series_start.size(),
                                 ImGuiInputTextFlags_EnterReturnsTrue |
                                     ImGuiInputTextFlags_AutoSelectAll)) {
                commit_requested = true;
            }
            ImGui::PopID();
            ImGui::SameLine();
            ImGui::TextUnformatted("曲线数量");
            ImGui::SameLine();
            ImGui::PushID("plot_series_count");
            ImGui::SetNextItemWidth(90.0f);
            if (ImGui::InputText("##plot_series_count_input", app.plot_draft.series_count.data(),
                                 app.plot_draft.series_count.size(),
                                 ImGuiInputTextFlags_EnterReturnsTrue |
                                     ImGuiInputTextFlags_AutoSelectAll)) {
                commit_requested = true;
            }
            ImGui::PopID();
            ImGui::SameLine();
            wrapped_tooltip("可选曲线索引范围 [0, " + viewer::format_count(series_total) + ")");
            if (ImGui::Button("应用##plot_apply_range")) commit_requested = true;
            if (ImGui::IsItemHovered()) {
                wrapped_tooltip("按当前输入应用横坐标范围、曲线范围与固定索引；按 Enter 或点击后生效。");
            }
        }

        bool minmax = view.plot_state.options.minmax_enabled;
        if (ImGui::Checkbox("保留峰值降采样##plot_minmax", &minmax)) {
            PlotViewState requested = view.plot_state;
            requested.options.minmax_enabled = minmax;
            apply_plot_state(app, session, view, requested);
        }
        if (ImGui::IsItemHovered()) {
            wrapped_tooltip("默认关闭，直接提交原始数据。开启后每条曲线独立按桶保留最小/最大极值"
                            "及原始索引；多曲线共享总目标点数预算，仅作用于绘图数据。");
        }
        help_marker("每条曲线独立保留极值，总目标点数 " +
                    limit_text(session.settings().plot.minmax_target_points) + "。可在视图菜单中调整。");

        if (commit_requested) {
            (void)apply_plot_draft(app, session, view);
        }
        if (!app.plot_draft.error.empty()) {
            draw_wrapped_text(app.plot_draft.error, error_color());
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::Spacing();
}

std::string curve_axis_summary(const viewer::PlotData &data) {
    if (data.rank <= 1) return "一维曲线";
    const auto &dims = data.shape;
    if (data.rank == 2) {
        if (data.series_axis == 0 && data.x_axis == 1) {
            return "按行绘制（横坐标=列 Axis 1，每行一条曲线，曲线轴=Axis 0）";
        }
        return "按列绘制（横坐标=行 Axis 0，每列一条曲线，曲线轴=Axis 1）";
    }
    std::string text = "横坐标轴 Axis " + std::to_string(data.x_axis) + "，曲线轴 Axis " +
                       std::to_string(data.series_axis);
    std::string fixed_text;
    for (int i = 0; i < data.rank; ++i) {
        if (i == data.x_axis || i == data.series_axis) continue;
        const size_t k = static_cast<size_t>(i);
        if (!fixed_text.empty()) fixed_text += "，";
        fixed_text += "Axis " + std::to_string(i) + "=" +
                      std::to_string(k < data.fixed.size() ? data.fixed[k] : 0);
    }
    if (!fixed_text.empty()) text += "，固定：" + fixed_text;
    (void)dims;
    return text;
}

void draw_plot_summary(const doc::DatasetViewState &view, const viewer::PlotData &data) {
    std::string summary = viewer::format_count(data.series_count) + " 条曲线  ·  " +
                          viewer::format_count(data.point_count()) + " 点";
    if (data.minmax) summary += "  ·  降采样";
    if (!view.plot_state.range.full && view.plot_state.range.count > data.source_count)
        summary += "  ·  已截至末尾";
    if (data.nan_count || data.pos_inf_count || data.neg_inf_count)
        summary += "  ·  非有限值处断开";
    if (data.rank > 1)
        summary += "  ·  横轴 " + std::to_string(data.x_axis) + "，曲线轴 " + std::to_string(data.series_axis);
    draw_wrapped_text(summary, muted_color());
    if (data.x_precision_lossy || data.y_precision_lossy) {
        draw_wrapped_text("部分整数超出绘图精度，请在表格中查看原值。", warning_color());
    }
    if (ImGui::TreeNode("绘图详情")) {
        draw_wrapped_text(curve_axis_summary(data), muted_color());
        text_muted("横坐标 [" + viewer::format_count(data.source_start) + ", " +
                   viewer::format_count(data.source_start + data.source_count) + ")");
        text_muted("NaN " + viewer::format_count(data.nan_count) + "  ·  +Inf " +
                   viewer::format_count(data.pos_inf_count) + "  ·  -Inf " +
                   viewer::format_count(data.neg_inf_count));
        draw_wrapped_text("读取 " + viewer::format_count(data.read_chunks) + " 块，访问文件 " +
                          viewer::format_count(data.read_executions) + " 次，读取耗时 " +
                          viewer::format_plot_duration(data.read_ms) + "，处理耗时 " +
                          viewer::format_plot_duration(data.process_ms) + "，共 " +
                          viewer::format_plot_duration(data.total_ms), muted_color());
        ImGui::TreePop();
    }
}

void draw_all_nonfinite_state(const viewer::PlotData &data) {
    const std::string message =
        "当前范围内的 " + viewer::format_count(data.source_count) +
        " 个横坐标位置（" + viewer::format_count(data.series_count) +
        " 条曲线，共 " + viewer::format_count(data.elements_scanned) + " 个元素）全部为 NaN / ±Inf"
        "（NaN " + viewer::format_count(data.nan_count) + "，+Inf " +
        viewer::format_count(data.pos_inf_count) + "，-Inf " +
        viewer::format_count(data.neg_inf_count) +
        "），没有可绘制的有限曲线段。可在表格视图中查看原始值，或调整范围/方向。";
    draw_state_box("##plot_all_nonfinite", "无有限值曲线段", message, warning_color());
}

void draw_series_curve(const viewer::PlotSeries &series, size_t series_index) {
    const size_t n = std::min(series.x.size(), series.y.size());
    size_t cursor = 0;
    const std::string label =
        series.label + "##curve_series_" + std::to_string(series_index);
    while (cursor < n) {
        while (cursor < n && !std::isfinite(series.y[cursor])) ++cursor;
        size_t run_end = cursor;
        while (run_end < n && std::isfinite(series.y[run_end])) ++run_end;
        if (run_end == cursor) break;
        const size_t run_count = run_end - cursor;
        if (run_count == 1) {
            ImPlot::PlotScatter(label.c_str(), series.x.data() + cursor,
                                series.y.data() + cursor, 1);
        } else {
            size_t local = 0;
            while (local < run_count) {
                const size_t take =
                    std::min<size_t>(run_count - local,
                                     static_cast<size_t>(std::numeric_limits<int>::max()));
                ImPlot::PlotLine(label.c_str(), series.x.data() + cursor + local,
                                 series.y.data() + cursor + local, static_cast<int>(take));
                local += take;
            }
        }
        cursor = run_end;
    }
}

} // namespace

void draw_dataset_view_mode_switch(app::App &app, doc::FileSession &session,
                                   const doc::DatasetViewState &view) {
    if (!view.info) return;
    const bool can_plot = viewer::supports_plot_view(*view.info);
    const bool can_heatmap = viewer::supports_heatmap_view(*view.info);
    if (!can_plot && !can_heatmap) return;
    auto mode_button = [&](const char *label, DatasetViewMode mode) {
        const bool active = view.view_mode == mode;
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        const bool clicked = ImGui::Button(label, ImVec2(80, 0));
        if (active) ImGui::PopStyleColor();
        if (clicked && !active) {
            std::string error;
            if (!session.set_dataset_view_mode(mode, error)) app.report_error(error);
        }
    };
    mode_button("表格", DatasetViewMode::Table);
    if (can_plot) {
        ImGui::SameLine(0, 2);
        mode_button("曲线", DatasetViewMode::Curve);
    }
    if (can_heatmap) {
        ImGui::SameLine(0, 2);
        mode_button("热图", DatasetViewMode::Heatmap);
    }
    ImGui::Separator();
}

void draw_dataset_curve_view(app::App &app, doc::FileSession &session) {
    const auto &view_ptr = session.dataset_view();
    if (!view_ptr || !view_ptr->info) {
        draw_state_box("##plot_no_view", "无法显示曲线", "缺少 Dataset 视图状态。",
                       error_color());
        return;
    }
    doc::DatasetViewState &view = *view_ptr;
    ImGui::PushID("curve_content");
    const bool compact = ImGui::GetContentRegionAvail().y < 510 || view.info->space.rank > 2;
    if (!compact || ImGui::CollapsingHeader("曲线范围与降采样"))
        draw_curve_controls(app, session, view);

    std::string error;
    const viewer::PlotData *data = session.ensure_plot_data(error);
    if (!data) {
        draw_state_box("##plot_missing", "无法准备绘图数据",
                       error.empty() ? "缺少绘图数据。" : error, error_color());
        ImGui::PopID();
        return;
    }
    if (data->state != ReadState::Success) {
        draw_state_box("##plot_state", state_label(data->state).c_str(),
                       data->message.empty() ? "绘图请求无法完成。" : data->message,
                       state_color(data->state));
        ImGui::PopID();
        return;
    }
    draw_plot_summary(view, *data);

    if (data->point_count() == 0) {
        draw_state_box("##plot_no_points", "没有可绘制数据",
                       "当前范围未产生绘图点（未进行静默截断）。", warning_color());
        ImGui::PopID();
        return;
    }
    if (data->finite_count == 0) {
        draw_all_nonfinite_state(*data);
        ImGui::PopID();
        return;
    }

    const std::string plot_key =
        "plot|" + std::to_string(session.id()) + "|" + session.location().path + "|" +
        viewer::plot_state_signature(view.plot_state) + "|" +
        viewer::settings_signature(session.settings());
    if (app.plot_ui.key != plot_key) {
        app.plot_ui = app::PlotUiState{};
        app.plot_ui.key = plot_key;
        app.plot_ui.fit_pending = true;
    }

    if (ImGui::Button("重置缩放##plot_fit")) {
        app.plot_ui.fit_pending = true;
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("将 X/Y 轴范围重新适配到全部曲线的有限值范围；之后可用 ImPlot 原生"
                        "滚轮缩放、拖拽平移与右键菜单。");
    }
    ImGui::SameLine();
    text_muted("滚轮缩放 · 拖拽平移 · 双击坐标轴自动适配");

    const float plot_height = std::max(180.0f, ImGui::GetContentRegionAvail().y - 44.0f);
    bool has_limits = false;
    double x_min = 0.0;
    double x_max = 1.0;
    double y_min = 0.0;
    double y_max = 1.0;
    bool hover_valid = false;
    double hover_x = 0.0;
    double hover_y = 0.0;

    if (ImPlot::BeginPlot("##dataset_curve_plot", ImVec2(-1.0f, plot_height),
                          ImPlotFlags_NoTitle)) {
        ImPlot::SetupAxes("索引", "原始数值");
        ImPlot::SetupLegend(ImPlotLocation_NorthWest);
        if (app.plot_ui.fit_pending) {
            const auto bounds = viewer::plot_bounds(*data);
            // Keep horizontal plateaus and end points clear of the axis border.
            const auto fit = [](ImAxis axis, double lo, double hi, double margin) {
                const double pad = hi * margin - lo * margin;
                ImPlot::SetupAxisLimits(axis, std::isfinite(lo - pad) ? lo - pad : lo,
                                        std::isfinite(hi + pad) ? hi + pad : hi, ImPlotCond_Always);
            };
            fit(ImAxis_X1, bounds.x_min, bounds.x_max, 0.02);
            fit(ImAxis_Y1, bounds.y_min, bounds.y_max, 0.06);
            app.plot_ui.fit_pending = false;
        }
        for (size_t i = 0; i < data->series.size(); ++i) {
            draw_series_curve(data->series[i], i);
        }
        if (ImPlot::IsPlotHovered()) {
            const ImPlotPoint mouse = ImPlot::GetPlotMousePos();
            if (std::isfinite(mouse.x) && std::isfinite(mouse.y)) {
                hover_valid = true;
                hover_x = mouse.x;
                hover_y = mouse.y;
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
        ImPlot::EndPlot();
    }
    app.plot_ui.has_limits = has_limits;
    app.plot_ui.x_min = x_min;
    app.plot_ui.x_max = x_max;
    app.plot_ui.y_min = y_min;
    app.plot_ui.y_max = y_max;
    app.plot_ui.hover_valid = hover_valid;
    app.plot_ui.hover_x = hover_x;
    app.plot_ui.hover_y = hover_y;

    if (has_limits) {
        const std::string ranges = "X [" + format_axis_double(x_min) +
                                   ", " + format_axis_double(x_max) + "] · Y [" +
                                   format_axis_double(y_min) + ", " +
                                   format_axis_double(y_max) + "]";
        draw_wrapped_text(ranges, muted_color());
    }
    if (hover_valid) {
        std::string hover = "X=" + format_axis_double(hover_x) + "，Y=" +
                            format_axis_double(hover_y);
        const double rounded = std::round(hover_x);
        if (rounded >= 0 && rounded < 0x1p64) {
            const uint64_t target = static_cast<uint64_t>(rounded);
            const viewer::PlotSeries *best_series = nullptr;
            size_t best_idx = 0;
            double best_dx = std::numeric_limits<double>::infinity();
            double best_dy = std::numeric_limits<double>::infinity();
            for (const auto &series : data->series) {
                const auto begin = series.source_indices.begin();
                const auto end = series.source_indices.end();
                auto it = std::lower_bound(begin, end, target);
                auto consider = [&](std::vector<uint64_t>::const_iterator candidate) {
                    if (candidate == end) return;
                    const size_t idx = static_cast<size_t>(candidate - begin);
                    if (idx >= series.x.size() || idx >= series.y.size()) return;
                    const double dx = std::fabs(series.x[idx] - hover_x);
                    const double dy = std::isfinite(series.y[idx])
                                          ? std::fabs(series.y[idx] - hover_y)
                                          : std::numeric_limits<double>::infinity();
                    if (dx < best_dx || (dx == best_dx && dy < best_dy)) {
                        best_dx = dx;
                        best_dy = dy;
                        best_series = &series;
                        best_idx = idx;
                    }
                };
                consider(it);
                if (it != begin) consider(std::prev(it));
            }
            if (best_series) {
                const uint64_t idx = best_series->source_indices[best_idx];
                const uint8_t flag =
                    best_idx < best_series->point_flags.size()
                        ? best_series->point_flags[best_idx]
                        : 0;
                hover += " · 最近点：" + best_series->label + " 索引 " + std::to_string(idx) +
                         "（" + viewer::plot_point_flag_label(flag) + "）";
                if (std::isfinite(best_series->y[best_idx])) {
                    hover += " 值=" +
                             viewer::format_float64_compact(best_series->y[best_idx], 10);
                }
            }
        }
        draw_wrapped_text(hover, accent_color());
    }
    ImGui::PopID();
}

} // namespace h5b::browser
