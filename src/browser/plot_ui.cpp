#include "browser/plot_ui.hpp"

#include "browser/content_views.hpp"
#include "browser/range_ui.hpp"
#include "browser/value_views.hpp"
#include "browser/theme.hpp"
#include "browser/widgets.hpp"
#include "viewer/format.hpp"
#include "viewer/plot_view.hpp"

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
using viewer::PlotOptions;
using viewer::PlotRangeRequest;
using viewer::PlotViewState;

constexpr uint64_t kLocalRangeDefaultCount = 10000;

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

void fill_plot_draft_fields(app::PlotUiDraft &draft, const PlotViewState &state, uint64_t total) {
    if (state.range.full) {
        fill_decimal_field(draft.start, 0);
        fill_decimal_field(draft.count, std::min<uint64_t>(total, kLocalRangeDefaultCount));
    } else {
        fill_decimal_field(draft.start, state.range.start);
        fill_decimal_field(draft.count, state.range.count);
    }
}

void sync_plot_draft(app::App &app, const doc::FileSession &session,
                     const doc::DatasetViewState &view) {
    const std::string key = std::to_string(session.id()) + "|" + session.location().path;
    if (app.plot_draft.key == key) return;
    app.plot_draft = app::PlotUiDraft{};
    app.plot_draft.key = key;
    const uint64_t total = view.info && !view.info->space.dims.empty()
                               ? view.info->space.dims[0]
                               : 0;
    fill_plot_draft_fields(app.plot_draft, view.plot_state, total);
}

bool apply_plot_state(app::App &app, doc::FileSession &session, doc::DatasetViewState &view,
                      const PlotViewState &requested) {
    std::string error;
    const bool ok = session.set_plot_view_state(requested, error);
    (void)error;
    // Invalid-range / over-budget / read failures are rendered by the plot
    // state box; keep this field for input parse errors only.
    app.plot_draft.error.clear();
    if (!view.plot_state.range.full) {
        fill_decimal_field(app.plot_draft.start, view.plot_state.range.start);
        fill_decimal_field(app.plot_draft.count, view.plot_state.range.count);
    }
    return ok;
}

bool apply_plot_draft(app::App &app, doc::FileSession &session, doc::DatasetViewState &view) {
    uint64_t start = 0;
    uint64_t count = 0;
    std::string error;
    if (!parse_decimal_field(app.plot_draft.start, "局部范围起始索引", start, error) ||
        !parse_decimal_field(app.plot_draft.count, "局部范围元素数量", count, error)) {
        app.plot_draft.error = error;
        return false;
    }
    PlotViewState requested = view.plot_state;
    requested.range.full = false;
    requested.range.start = start;
    requested.range.count = count;
    return apply_plot_state(app, session, view, requested);
}

void draw_curve_controls(app::App &app, doc::FileSession &session,
                         doc::DatasetViewState &view) {
    const auto &info = *view.info;
    const uint64_t total = info.space.dims.empty() ? 0 : info.space.dims[0];
    sync_plot_draft(app, session, view);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    if (ImGui::BeginChild("##curve_controls", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(accent_color(), "曲线浏览");
        ImGui::SameLine();
        text_muted("原始 Shape：" + core::format_shape_text(info.space) + " · " +
                   viewer::type_name_short(info.type) + " · 横坐标使用 Dataset 逻辑索引（0 开始）");

        // Range mode row.
        const bool is_full = view.plot_state.range.full;
        if (ImGui::RadioButton("完整 Dataset##plot_range_full", is_full)) {
            if (!is_full) {
                PlotViewState requested = view.plot_state;
                requested.range.full = true;
                requested.range.start = 0;
                requested.range.count = 0;
                apply_plot_state(app, session, view, requested);
            }
        }
        if (ImGui::IsItemHovered()) {
            wrapped_tooltip("读取并绘制完整 Dataset 范围。大型数据集超过原始绘图预算时会明确提示，"
                            "不会静默截断；可改用局部范围或 Min-Max 降采样。",
                            380.0f);
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("局部范围##plot_range_local", !is_full)) {
            if (is_full) {
                uint64_t start = 0;
                uint64_t count = 0;
                std::string parse_error;
                if (!parse_decimal_field(app.plot_draft.start, "局部范围起始索引", start,
                                         parse_error) ||
                    !parse_decimal_field(app.plot_draft.count, "局部范围元素数量", count,
                                         parse_error) ||
                    count == 0) {
                    start = 0;
                    count = std::min<uint64_t>(total, kLocalRangeDefaultCount);
                }
                PlotViewState requested = view.plot_state;
                requested.range.full = false;
                requested.range.start = start;
                requested.range.count = count;
                fill_plot_draft_fields(app.plot_draft, requested, total);
                apply_plot_state(app, session, view, requested);
            }
        }
        ImGui::SameLine();
        text_muted("共 " + viewer::format_count(total) + " 个元素");

        // Local range inputs + apply.
        bool commit_requested = false;
        ImGui::BeginDisabled(is_full);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("起始索引");
        ImGui::SameLine();
        ImGui::PushID("plot_range_start");
        ImGui::SetNextItemWidth(110.0f);
        if (ImGui::InputText("##plot_start_input", app.plot_draft.start.data(),
                             app.plot_draft.start.size(),
                             ImGuiInputTextFlags_EnterReturnsTrue |
                                 ImGuiInputTextFlags_AutoSelectAll)) {
            commit_requested = true;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            wrapped_tooltip("局部范围起始逻辑索引（0 至 总元素数-1）；按 Enter 或点击“应用范围”"
                            "后才会改变绘图范围。",
                            340.0f);
        }
        ImGui::PopID();
        ImGui::SameLine();
        ImGui::TextUnformatted("元素数量");
        ImGui::SameLine();
        ImGui::PushID("plot_range_count");
        ImGui::SetNextItemWidth(110.0f);
        if (ImGui::InputText("##plot_count_input", app.plot_draft.count.data(),
                             app.plot_draft.count.size(),
                             ImGuiInputTextFlags_EnterReturnsTrue |
                                 ImGuiInputTextFlags_AutoSelectAll)) {
            commit_requested = true;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            wrapped_tooltip("局部范围元素数量（半开区间 [start, start+count)，超过末尾时按实际"
                            "剩余元素读取并显示）。",
                            340.0f);
        }
        ImGui::PopID();
        ImGui::SameLine();
        if (ImGui::Button("应用范围##plot_apply_range")) commit_requested = true;
        ImGui::EndDisabled();

        // Plot options row.
        bool minmax = view.plot_state.options.minmax_enabled;
        if (ImGui::Checkbox("Min-Max Envelope 降采样##plot_minmax", &minmax)) {
            PlotViewState requested = view.plot_state;
            requested.options.minmax_enabled = minmax;
            apply_plot_state(app, session, view, requested);
        }
        if (ImGui::IsItemHovered()) {
            wrapped_tooltip("默认关闭，直接提交原始数据。开启后按桶计算最小/最大值及原始索引，"
                            "仅作用于绘图数据，不修改 Dataset 或读取缓存。",
                            380.0f);
        }
        ImGui::SameLine();
        static const std::vector<uint64_t> kMaxPointOptions = {2000, 5000, 10000, 20000,
                                                               50000};
        const uint64_t current_points = view.plot_state.options.max_plot_points;
        const std::string current_label = viewer::format_count(current_points);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Min-Max 点数预算");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(96.0f);
        if (ImGui::BeginCombo("##plot_max_points", current_label.c_str())) {
            for (uint64_t option : kMaxPointOptions) {
                const bool selected = option == current_points;
                const std::string label = viewer::format_count(option);
                if (ImGui::Selectable(label.c_str(), selected)) {
                    PlotViewState requested = view.plot_state;
                    requested.options.max_plot_points = option;
                    apply_plot_state(app, session, view, requested);
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) {
            wrapped_tooltip("Min-Max 模式下最终提交给 ImPlot 的最大点数；每桶最多输出最小/最大"
                            "两个极值点，输出点数不超过该预算。",
                            360.0f);
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("原始直绘上限");
        ImGui::SameLine();
        static const std::vector<uint64_t> kRawPointOptions = {100000, 200000, 500000,
                                                               1000000};
        const uint64_t current_raw = view.plot_state.options.max_raw_points;
        const std::string raw_label = viewer::format_count(current_raw);
        ImGui::SetNextItemWidth(108.0f);
        if (ImGui::BeginCombo("##plot_raw_points", raw_label.c_str())) {
            for (uint64_t option : kRawPointOptions) {
                const bool selected = option == current_raw;
                const std::string label = viewer::format_count(option);
                if (ImGui::Selectable(label.c_str(), selected)) {
                    PlotViewState requested = view.plot_state;
                    requested.options.max_raw_points = option;
                    apply_plot_state(app, session, view, requested);
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) {
            wrapped_tooltip("原始模式直接提交给 ImPlot 的最大点数；超出时明确提示，不静默截断。"
                            "较大上限会增加内存与绘制开销。",
                            360.0f);
        }
        ImGui::SameLine();
        text_muted("点");
        draw_wrapped_text("读取预算沿用 H03（单块最多 " +
                              viewer::format_count(viewer::budgets().range_max_elements) +
                              " 元素 / " +
                              viewer::format_byte_size(viewer::budgets().main_read_bytes) +
                              "）；绘图点数预算独立于读取预算，不会突破单块读取上限。",
                          muted_color());

        if (!app.plot_draft.error.empty()) {
            draw_wrapped_text(app.plot_draft.error, error_color());
        }

        if (commit_requested && !is_full) {
            (void)apply_plot_draft(app, session, view);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::Spacing();
}

void draw_plot_summary(app::App &app, const doc::FileSession &session,
                       const doc::DatasetViewState &view, const viewer::PlotData &data) {
    (void)app;
    const uint64_t total = view.info && !view.info->space.dims.empty()
                               ? view.info->space.dims[0]
                               : data.source_start + data.source_count;
    const uint64_t end = data.source_start + data.source_count;
    std::string mode = data.minmax ? "Min-Max Envelope 降采样" : "原始数据直接绘制（未降采样）";
    if (data.minmax) mode += "（每桶最小/最大极值）";
    std::string summary = "模式：" + mode + " · 范围 [" + viewer::format_count(data.source_start) +
                          ", " + viewer::format_count(end) + ") / 共 " +
                          viewer::format_count(total) + " 个元素";
    if (data.range_full) {
        summary += view.plot_state.range.full ? "（完整 Dataset）" : "（局部请求覆盖完整 Dataset）";
    } else if (!view.plot_state.range.full && view.plot_state.range.count > data.source_count) {
        summary += "（请求 " + viewer::format_count(view.plot_state.range.count) +
                   " 个，已按数据集末尾截取为 " + viewer::format_count(data.source_count) +
                   " 个）";
    }
    summary += " · 提交 ImPlot " + viewer::format_count(data.point_count()) + " 点 / 预算 " +
               viewer::format_count(data.plot_budget) + " 点";
    draw_wrapped_text(summary, muted_color());

    std::string perf = "读取 " + viewer::format_count(data.read_chunks) + " 块（实际 HDF5 读取 " +
                       viewer::format_count(data.read_executions) + " 次）· 读取耗时 " +
                       viewer::format_plot_duration(data.read_ms) + " · 处理耗时 " +
                       viewer::format_plot_duration(data.process_ms) + " · 准备总耗时 " +
                       viewer::format_plot_duration(data.total_ms);
    draw_wrapped_text(perf, muted_color());

    std::string nonfinite = "非有限值：NaN " + viewer::format_count(data.nan_count) +
                            "，+Inf " + viewer::format_count(data.pos_inf_count) + "，-Inf " +
                            viewer::format_count(data.neg_inf_count);
    if (data.nan_count + data.pos_inf_count + data.neg_inf_count > 0) {
        nonfinite += "；NaN / ±Inf 不参与折线连接，曲线在这些位置断开（原始值在表格视图中仍完整显示）";
    }
    draw_wrapped_text(nonfinite, muted_color());

    const bool precision_warning = data.x_precision_lossy || data.y_precision_lossy;
    if (precision_warning) {
        std::string warning = "精度提示：ImPlot 使用 double 坐标，整数精确表示边界为 2^53（" +
                              viewer::format_count(uint64_t{1} << 53) + "）";
        if (data.x_precision_lossy) warning += "；部分逻辑索引超出该范围，X 轴坐标可能无法区分相邻索引";
        if (data.y_precision_lossy) warning += "；存在绝对值超出该范围的整数，Y 轴绘图坐标可能损失低位精度";
        warning += "。表格视图与原始读取仍保留完整整数精度。";
        draw_wrapped_text(warning, warning_color());
    } else {
        draw_wrapped_text("坐标精度：ImPlot 以 double 提交坐标；当前范围的索引与数值均在整数/double "
                          "精确表示边界 2^53 内或为浮点数据。",
                          muted_color());
    }
    (void)session;
}

void draw_all_nonfinite_state(const viewer::PlotData &data) {
    const std::string message =
        "当前范围内的 " + viewer::format_count(data.source_count) +
        " 个元素全部为 NaN / ±Inf（NaN " + viewer::format_count(data.nan_count) + "，+Inf " +
        viewer::format_count(data.pos_inf_count) + "，-Inf " +
        viewer::format_count(data.neg_inf_count) +
        "），没有可绘制的有限曲线段。可在表格视图中查看原始值，或切换局部范围。";
    draw_state_box("##plot_all_nonfinite", "无非有限值曲线段", message, warning_color());
}

} // namespace

void draw_dataset_view_mode_switch(app::App &app, doc::FileSession &session,
                                   const doc::DatasetViewState &view) {
    if (!view.info || !viewer::supports_plot_view(*view.info)) return;
    const bool table = view.view_mode == DatasetViewMode::Table;
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(accent_color(), "视图");
    ImGui::SameLine();
    if (ImGui::RadioButton("表格##ds_mode_table", table)) {
        if (!table) {
            std::string error;
            if (!session.set_dataset_view_mode(DatasetViewMode::Table, error)) {
                app.report_error(error);
            }
        }
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("H03 一维分页表格与范围读取；与曲线范围状态互不影响。");
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("曲线##ds_mode_curve", !table)) {
        if (table) {
            std::string error;
            if (!session.set_dataset_view_mode(DatasetViewMode::Curve, error)) {
                app.report_error(error);
            }
        }
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("使用 ImPlot 绘制一维数值曲线；默认直接绘制原始数据，可切换 Min-Max "
                        "保峰降采样。");
    }
    ImGui::SameLine();
    text_muted(table ? "当前显示分页表格" : "当前显示一维数值曲线");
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
    draw_plot_summary(app, session, view, *data);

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
        viewer::plot_state_signature(view.plot_state);
    if (app.plot_ui.key != plot_key) {
        app.plot_ui = app::PlotUiState{};
        app.plot_ui.key = plot_key;
        app.plot_ui.fit_pending = true;
    }

    if (ImGui::Button("适配数据范围 / 重置缩放##plot_fit")) {
        app.plot_ui.fit_pending = true;
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("将 X/Y 轴范围重新适配到当前绘图点的有限值范围；之后可用 ImPlot 原生"
                        "滚轮缩放、拖拽平移与右键菜单。");
    }
    ImGui::SameLine();
    text_muted("滚轮缩放 · 拖拽平移 · 双击坐标轴自动适配");

    const viewer::PlotBounds bounds = viewer::plot_bounds(*data);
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
                          ImPlotFlags_NoTitle | ImPlotFlags_NoLegend)) {
        ImPlot::SetupAxes("Dataset 索引（逻辑索引）", "原始数值");
        if (app.plot_ui.fit_pending) {
            ImPlot::SetupAxisLimits(ImAxis_X1, bounds.x_min, bounds.x_max, ImPlotCond_Always);
            ImPlot::SetupAxisLimits(ImAxis_Y1, bounds.y_min, bounds.y_max, ImPlotCond_Always);
            app.plot_ui.fit_pending = false;
        }
        // Split finite runs so lines never connect across NaN / ±Inf gaps.
        const size_t n = std::min(data->x.size(), data->y.size());
        size_t cursor = 0;
        while (cursor < n) {
            while (cursor < n && !std::isfinite(data->y[cursor])) ++cursor;
            size_t run_end = cursor;
            while (run_end < n && std::isfinite(data->y[run_end])) ++run_end;
            if (run_end == cursor) break;
            const size_t run_count = run_end - cursor;
            if (run_count == 1) {
                ImPlot::PlotScatter("曲线##curve_series", data->x.data() + cursor,
                                    data->y.data() + cursor, 1);
            } else {
                size_t local = 0;
                while (local < run_count) {
                    const size_t take =
                        std::min<size_t>(run_count - local,
                                         static_cast<size_t>(std::numeric_limits<int>::max()));
                    ImPlot::PlotLine("曲线##curve_series", data->x.data() + cursor + local,
                                     data->y.data() + cursor + local,
                                     static_cast<int>(take));
                    local += take;
                }
            }
            cursor = run_end;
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
        const std::string ranges = "当前坐标范围（绘图 double）：X [" + format_axis_double(x_min) +
                                   ", " + format_axis_double(x_max) + "] · Y [" +
                                   format_axis_double(y_min) + ", " +
                                   format_axis_double(y_max) + "]";
        draw_wrapped_text(ranges, muted_color());
    }
    if (hover_valid) {
        std::string hover = "鼠标坐标（double）：X=" + format_axis_double(hover_x) + "，Y=" +
                            format_axis_double(hover_y);
        const auto rounded = static_cast<int64_t>(std::llround(hover_x));
        if (rounded >= 0) {
            const uint64_t target = static_cast<uint64_t>(rounded);
            const auto begin = data->source_indices.begin();
            const auto end = data->source_indices.end();
            auto it = std::lower_bound(begin, end, target);
            size_t best = data->source_indices.size();
            double best_dist = std::numeric_limits<double>::infinity();
            auto consider = [&](std::vector<uint64_t>::const_iterator candidate) {
                if (candidate == end) return;
                const size_t idx = static_cast<size_t>(candidate - begin);
                if (idx >= data->y.size()) return;
                const double dist = std::fabs(data->x[idx] - hover_x);
                if (dist < best_dist) {
                    best_dist = dist;
                    best = idx;
                }
            };
            consider(it);
            if (it != begin) consider(std::prev(it));
            if (best < data->y.size()) {
                const uint64_t idx = data->source_indices[best];
                const uint8_t flag = best < data->point_flags.size() ? data->point_flags[best] : 0;
                hover += " · 最近绘制点：索引 " + std::to_string(idx) + "（" +
                         viewer::plot_point_flag_label(flag) + "）";
                if (std::isfinite(data->y[best])) {
                    hover += " 值=" + viewer::format_float64_compact(data->y[best], 10);
                }
            }
        }
        draw_wrapped_text(hover, accent_color());
    }
    ImGui::PopID();
}

} // namespace h5b::browser
