#include "browser/range_ui.hpp"

#include "browser/theme.hpp"
#include "browser/widgets.hpp"
#include "viewer/format.hpp"
#include "viewer/range_view.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace h5b::browser {
namespace {

using viewer::RangeViewKind;
using viewer::RangeViewState;

constexpr size_t kFieldSize = app::RangeUiDraft::kFieldSize;

void fill_draft_fields(app::RangeUiDraft &draft, const RangeViewState &state) {
    fill_decimal_field(draft.start_1d, state.start);
    fill_decimal_field(draft.row_start, state.row_start);
    fill_decimal_field(draft.row_count, state.row_count);
    fill_decimal_field(draft.col_start, state.col_start);
    fill_decimal_field(draft.col_count, state.col_count);
    const size_t count = std::max<size_t>(state.rank, state.fixed.size());
    draft.fixed.resize(count);
    for (size_t i = 0; i < count; ++i) {
        fill_decimal_field(draft.fixed[i], i < state.fixed.size() ? state.fixed[i] : 0);
    }
}

void sync_range_draft(app::App &app, doc::FileSession &session,
                      const doc::DatasetViewState &view) {
    const std::string key = std::to_string(session.id()) + "|" + session.location().path;
    if (app.range_draft.key != key) {
        app.range_draft = app::RangeUiDraft{};
        app.range_draft.key = key;
        fill_draft_fields(app.range_draft, view.range);
        app.range_draft.error.clear();
    }
}


bool apply_requested(app::App &app, doc::FileSession &session, doc::DatasetViewState &view,
                     const RangeViewState &requested) {
    std::string error;
    const bool ok = session.set_dataset_range(requested, error);
    (void)error;
    fill_draft_fields(app.range_draft, view.range);
    // Invalid-range / over-budget / read-error states are rendered by the
    // content state box below the controls; keep this field for input parsing
    // and axis-validation errors only.
    app.range_draft.error.clear();
    return ok;
}

bool apply_draft_text_inputs(app::App &app, doc::FileSession &session,
                             doc::DatasetViewState &view) {
    std::string error;
    RangeViewState requested = view.range;
    const core::SpaceInfo &space = view.info->space;
    if (view.range.kind == RangeViewKind::Page1D) {
        uint64_t start = 0;
        if (!parse_decimal_field(app.range_draft.start_1d, "起始索引", start, error)) {
            app.range_draft.error = error;
            return false;
        }
        requested.start = start;
    } else {
        uint64_t row_start = 0;
        uint64_t row_count = 0;
        uint64_t col_start = 0;
        uint64_t col_count = 0;
        if (!parse_decimal_field(app.range_draft.row_start, "行起始索引", row_start, error) ||
            !parse_decimal_field(app.range_draft.row_count, "读取行数", row_count, error) ||
            !parse_decimal_field(app.range_draft.col_start, "列起始索引", col_start, error) ||
            !parse_decimal_field(app.range_draft.col_count, "读取列数", col_count, error)) {
            app.range_draft.error = error;
            return false;
        }
        requested.row_start = row_start;
        requested.row_count = row_count;
        requested.col_start = col_start;
        requested.col_count = col_count;

        if (view.range.kind == RangeViewKind::SliceND &&
            space.dims.size() == static_cast<size_t>(view.range.rank)) {
            const int rank = view.range.rank;
            if (requested.fixed.size() != static_cast<size_t>(rank)) {
                requested.fixed.assign(static_cast<size_t>(rank), 0);
            }
            for (int i = 0; i < rank; ++i) {
                if (i == view.range.x_axis || i == view.range.y_axis) continue;
                if (static_cast<size_t>(i) >= app.range_draft.fixed.size()) {
                    app.range_draft.error = "固定索引输入状态不完整。";
                    return false;
                }
                uint64_t value = 0;
                const std::string label = "维度 " + std::to_string(i) + " 固定索引";
                if (!parse_decimal_field(app.range_draft.fixed[static_cast<size_t>(i)], label, value,
                                 error)) {
                    app.range_draft.error = error;
                    return false;
                }
                requested.fixed[static_cast<size_t>(i)] = value;
            }
        }
    }
    return apply_requested(app, session, view, requested);
}

void draw_range_error(app::App &app) {
    if (app.range_draft.error.empty()) return;
    ImGui::PushStyleColor(ImGuiCol_Text, error_color());
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(app.range_draft.error.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

void draw_wrapped_muted(const std::string &text, const ImVec4 &color) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

void draw_common_head(const core::DatasetInfo &info) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(accent_color(), "范围浏览");
    ImGui::SameLine();
    text_muted("原始 Shape：" + core::format_shape_text(info.space) + " · " +
               viewer::type_name_short(info.type));
}

void draw_page_controls(app::App &app, doc::FileSession &session,
                        doc::DatasetViewState &view) {
    const auto &space = view.info->space;
    const RangeViewState &applied = view.range;
    const viewer::Paged1DNav nav = viewer::paged_1d_nav(space, applied);
    bool commit_requested = false;
    std::optional<RangeViewState> pending;

    draw_common_head(*view.info);

    // Row: page navigation buttons + page number.
    ImGui::BeginDisabled(applied.start == 0 || nav.total == 0);
    if (ImGui::Button("首页##range_home")) {
        RangeViewState requested = applied;
        requested.start = 0;
        pending = requested;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool nav_state_valid = nav.total > 0 && nav.page_size > 0 && nav.start < nav.total;
    ImGui::BeginDisabled(!nav_state_valid || !nav.can_prev);
    if (ImGui::Button("上一页##range_prev")) {
        RangeViewState requested = applied;
        requested.start = viewer::paged_prev_start(nav);
        pending = requested;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!nav_state_valid || !nav.can_next);
    if (ImGui::Button("下一页##range_next")) {
        RangeViewState requested = applied;
        requested.start = viewer::paged_next_start(nav);
        pending = requested;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const uint64_t last_start = viewer::paged_last_start(nav);
    ImGui::BeginDisabled(nav.total == 0 || applied.page_size == 0 ||
                         applied.start == last_start);
    if (ImGui::Button("末页##range_last")) {
        RangeViewState requested = applied;
        requested.start = last_start;
        pending = requested;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (nav.total == 0 || nav.page_size == 0) {
        text_muted("空数据");
    } else if (nav.start >= nav.total) {
        ImGui::TextColored(warning_color(), "第 — / %s 页（起始索引无效）",
                           viewer::format_count(nav.page_count).c_str());
    } else {
        text_muted("第 " + viewer::format_count(nav.page_index + 1) + " / " +
                   viewer::format_count(nav.page_count) + " 页");
    }

    // Row: page size selection + totals.
    std::vector<uint64_t> options = viewer::page_size_options();
    if (applied.page_size != 0 &&
        std::find(options.begin(), options.end(), applied.page_size) == options.end()) {
        options.push_back(applied.page_size);
        std::sort(options.begin(), options.end());
    }
    std::vector<std::string> option_text;
    option_text.reserve(options.size());
    size_t current_option = 0;
    for (size_t i = 0; i < options.size(); ++i) {
        option_text.push_back(std::to_string(options[i]));
        if (options[i] == applied.page_size) current_option = i;
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("每页元素数");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(92.0f);
    if (ImGui::BeginCombo("##range_page_size", option_text[current_option].c_str())) {
        for (size_t i = 0; i < options.size(); ++i) {
            const bool selected = options[i] == applied.page_size;
            if (ImGui::Selectable(option_text[i].c_str(), selected)) {
                RangeViewState requested = applied;
                requested.page_size = options[i];
                pending = requested;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("修改每页元素数后按同一逻辑起始索引重新计算当前页；不会清空其他 Dataset 缓存。",
                        360.0f);
    }
    ImGui::SameLine();
    text_muted("共 " + viewer::format_count(nav.total) + " 个元素");

    // Row: jump to start index + apply.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("起始索引（0 开始）");
    ImGui::SameLine();
    ImGui::PushID("start_1d");
    ImGui::SetNextItemWidth(120.0f);
    if (ImGui::InputText("##range_start_1d", app.range_draft.start_1d.data(),
                         app.range_draft.start_1d.size(),
                         ImGuiInputTextFlags_EnterReturnsTrue |
                             ImGuiInputTextFlags_AutoSelectAll)) {
        commit_requested = true;
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("输入目标起始索引（0 至 总元素数-1）；按 Enter 或点击“跳转”后才会读取。",
                        360.0f);
    }
    ImGui::PopID();
    ImGui::SameLine();
    if (ImGui::Button("跳转##range_jump")) commit_requested = true;
    ImGui::SameLine();
    if (ImGui::Button("应用##range_apply_1d")) commit_requested = true;

    // Row: current range summary.
    if (nav.total == 0) {
        text_muted("空 Dataset，不执行读取");
    } else if (view.plan.pre_state == core::ReadState::Success && nav.count > 0) {
        const uint64_t start = nav.start;
        const uint64_t end = start + nav.count;
        draw_wrapped_muted("当前范围 [" + viewer::format_count(start) + ", " +
                               viewer::format_count(end) + ") · 显示 " +
                               viewer::format_count(nav.count) + " 个元素 / 共 " +
                               viewer::format_count(nav.total) + " 个元素",
                           muted_color());
    } else {
        draw_wrapped_muted("数据集共 " + viewer::format_count(nav.total) +
                               " 个元素；当前请求尚未读取，请查看下方提示并调整范围。",
                           warning_color());
    }
    draw_range_error(app);

    if (pending) {
        (void)apply_requested(app, session, view, *pending);
    } else if (commit_requested) {
        (void)apply_draft_text_inputs(app, session, view);
    }
}

void draw_axis_controls(app::App &app, const doc::DatasetViewState &view,
                        std::optional<RangeViewState> &pending, bool &commit_requested) {
    const auto &space = view.info->space;
    const int rank = view.range.rank;
    const auto &dims = space.dims;
    if (rank < 3 || dims.size() != static_cast<size_t>(rank)) return;

    std::vector<std::string> items;
    items.reserve(static_cast<size_t>(rank));
    for (int i = 0; i < rank; ++i) {
        items.push_back("Axis " + std::to_string(i) + "（大小 " +
                        viewer::format_count(dims[static_cast<size_t>(i)]) + "）");
    }
    const int old_x = view.range.x_axis;
    const int old_y = view.range.y_axis;

    auto change_axis = [&](int new_x, int new_y) {
        if (new_x == new_y) {
            app.range_draft.error = "横轴与纵轴必须是两个不同的维度（可使用“交换横纵轴”按钮）。";
            return;
        }
        RangeViewState requested = view.range;
        std::string error;
        if (!viewer::update_slice_axes(requested, space, new_x, new_y, error)) {
            app.range_draft.error = error;
            return;
        }
        app.range_draft.error.clear();
        pending = std::move(requested);
    };

    // X axis combo.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("横轴（列）");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::min(240.0f, std::max(140.0f, ImGui::GetContentRegionAvail().x)));
    if (ImGui::BeginCombo("##slice_x_axis",
                          items[static_cast<size_t>(std::clamp(old_x, 0, rank - 1))].c_str())) {
        for (int i = 0; i < rank; ++i) {
            const bool selected = i == old_x;
            if (ImGui::Selectable(items[static_cast<size_t>(i)].c_str(), selected)) {
                change_axis(i, old_y);
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    // Y axis combo + swap.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("纵轴（行）");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::min(240.0f, std::max(140.0f, ImGui::GetContentRegionAvail().x - 110.0f)));
    if (ImGui::BeginCombo("##slice_y_axis",
                          items[static_cast<size_t>(std::clamp(old_y, 0, rank - 1))].c_str())) {
        for (int i = 0; i < rank; ++i) {
            const bool selected = i == old_y;
            if (ImGui::Selectable(items[static_cast<size_t>(i)].c_str(), selected)) {
                change_axis(old_x, i);
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("交换横纵轴##slice_swap")) {
        change_axis(old_y, old_x);
    }

    // Fixed indices for dimensions that are not axes.
    for (int i = 0; i < rank; ++i) {
        if (i == old_x || i == old_y) continue;
        const size_t idx = static_cast<size_t>(i);
        if (idx >= app.range_draft.fixed.size()) {
            app.range_draft.fixed.resize(static_cast<size_t>(rank));
            fill_draft_fields(app.range_draft, view.range);
        }
        ImGui::AlignTextToFramePadding();
        const std::string label = "Axis " + std::to_string(i) + " 固定索引（0–" +
                                  viewer::format_count(dims[idx] - 1) + "）";
        ImGui::TextUnformatted(label.c_str());
        ImGui::SameLine();
        ImGui::PushID(1000 + i);
        ImGui::SetNextItemWidth(86.0f);
        if (ImGui::InputText("##fixed_index", app.range_draft.fixed[idx].data(),
                             app.range_draft.fixed[idx].size(),
                             ImGuiInputTextFlags_EnterReturnsTrue |
                                 ImGuiInputTextFlags_AutoSelectAll)) {
            commit_requested = true;
        }
        if (ImGui::IsItemHovered()) {
            wrapped_tooltip("该维度不是当前显示轴；输入固定索引后按 Enter 或“应用范围”才会读取。",
                            340.0f);
        }
        ImGui::PopID();
    }
}

void draw_window_controls(app::App &app, doc::FileSession &session,
                          doc::DatasetViewState &view) {
    const auto &info = *view.info;
    const auto &space = info.space;
    const RangeViewState &applied = view.range;
    const bool is_slice = applied.kind == RangeViewKind::SliceND;
    uint64_t total_rows = 0;
    uint64_t total_cols = 0;
    if (applied.kind == RangeViewKind::Matrix2D && space.dims.size() == 2) {
        total_rows = space.dims[0];
        total_cols = space.dims[1];
    } else if (is_slice && applied.rank == space.rank &&
               space.dims.size() == static_cast<size_t>(space.rank) && applied.x_axis >= 0 &&
               applied.y_axis >= 0 && applied.x_axis < space.rank &&
               applied.y_axis < space.rank) {
        total_rows = space.dims[static_cast<size_t>(applied.y_axis)];
        total_cols = space.dims[static_cast<size_t>(applied.x_axis)];
    }

    bool commit_requested = false;
    std::optional<RangeViewState> pending;

    draw_common_head(info);
    if (is_slice) {
        draw_axis_controls(app, view, pending, commit_requested);
    } else {
        text_muted("二维矩阵：第一维为行、第二维为列；范围为半开区间 [start, start+count)。");
    }

    // Row: row start / row count (Enter applies too).
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("行起始");
    ImGui::SameLine();
    ImGui::PushID("row_start");
    ImGui::SetNextItemWidth(76.0f);
    if (ImGui::InputText("##row_start_input", app.range_draft.row_start.data(),
                         app.range_draft.row_start.size(),
                         ImGuiInputTextFlags_EnterReturnsTrue |
                             ImGuiInputTextFlags_AutoSelectAll)) {
        commit_requested = true;
    }
    ImGui::PopID();
    ImGui::SameLine();
    ImGui::TextUnformatted("行数");
    ImGui::SameLine();
    ImGui::PushID("row_count");
    ImGui::SetNextItemWidth(76.0f);
    if (ImGui::InputText("##row_count_input", app.range_draft.row_count.data(),
                         app.range_draft.row_count.size(),
                         ImGuiInputTextFlags_EnterReturnsTrue |
                             ImGuiInputTextFlags_AutoSelectAll)) {
        commit_requested = true;
    }
    ImGui::PopID();

    // Row: col start / col count + apply.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("列起始");
    ImGui::SameLine();
    ImGui::PushID("col_start");
    ImGui::SetNextItemWidth(76.0f);
    if (ImGui::InputText("##col_start_input", app.range_draft.col_start.data(),
                         app.range_draft.col_start.size(),
                         ImGuiInputTextFlags_EnterReturnsTrue |
                             ImGuiInputTextFlags_AutoSelectAll)) {
        commit_requested = true;
    }
    ImGui::PopID();
    ImGui::SameLine();
    ImGui::TextUnformatted("列数");
    ImGui::SameLine();
    ImGui::PushID("col_count");
    ImGui::SetNextItemWidth(76.0f);
    if (ImGui::InputText("##col_count_input", app.range_draft.col_count.data(),
                         app.range_draft.col_count.size(),
                         ImGuiInputTextFlags_EnterReturnsTrue |
                             ImGuiInputTextFlags_AutoSelectAll)) {
        commit_requested = true;
    }
    ImGui::PopID();
    ImGui::SameLine();
    if (ImGui::Button("应用范围##range_apply_window")) commit_requested = true;
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("按以上行列范围读取局部矩阵；输入只在按 Enter 或点击后生效。", 340.0f);
    }

    // Region movement buttons.
    const viewer::AxisWindowNav row_nav =
        viewer::axis_window_nav(total_rows, applied.row_start, applied.row_count);
    const viewer::AxisWindowNav col_nav =
        viewer::axis_window_nav(total_cols, applied.col_start, applied.col_count);
    ImGui::BeginDisabled((applied.row_start == 0 && applied.col_start == 0) || total_rows == 0 ||
                         total_cols == 0);
    if (ImGui::Button("回到起点##range_origin")) {
        RangeViewState requested = applied;
        requested.row_start = 0;
        requested.col_start = 0;
        pending = requested;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!row_nav.can_prev);
    if (ImGui::Button("上移##range_up")) {
        RangeViewState requested = applied;
        requested.row_start = row_nav.prev_start;
        pending = requested;
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        wrapped_tooltip("向上移动一个行窗口（行数保持不变）");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!row_nav.can_next);
    if (ImGui::Button("下移##range_down")) {
        RangeViewState requested = applied;
        requested.row_start = row_nav.next_start;
        pending = requested;
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        wrapped_tooltip("向下移动一个行窗口（行数保持不变）");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!col_nav.can_prev);
    if (ImGui::Button("左移##range_left")) {
        RangeViewState requested = applied;
        requested.col_start = col_nav.prev_start;
        pending = requested;
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        wrapped_tooltip("向左移动一个列窗口（列数保持不变）");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!col_nav.can_next);
    if (ImGui::Button("右移##range_right")) {
        RangeViewState requested = applied;
        requested.col_start = col_nav.next_start;
        pending = requested;
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        wrapped_tooltip("向右移动一个列窗口（列数保持不变）");
    }

    // Resolved range summary.
    if (view.plan.pre_state == core::ReadState::Success) {
        const auto &window = view.plan.window;
        const uint64_t r0 = window.row_start;
        const uint64_t r1 = r0 + window.row_count;
        const uint64_t c0 = window.col_start;
        const uint64_t c1 = c0 + window.col_count;
        std::string text;
        if (is_slice) {
            text = "切片：横轴 Axis " + std::to_string(window.x_axis) + "（列），纵轴 Axis " +
                   std::to_string(window.y_axis) + "（行）";
            std::string fixed_text;
            for (int i = 0; i < window.rank; ++i) {
                if (i == window.x_axis || i == window.y_axis) continue;
                if (!fixed_text.empty()) fixed_text += "，";
                const uint64_t value =
                    static_cast<size_t>(i) < view.range.fixed.size()
                        ? view.range.fixed[static_cast<size_t>(i)]
                        : 0;
                fixed_text += "Axis " + std::to_string(i) + " = " +
                              viewer::format_count(value);
            }
            if (!fixed_text.empty()) text += " · 固定：" + fixed_text;
            text += " · ";
        }
        text += "行 [" + viewer::format_count(r0) + ", " + viewer::format_count(r1) + ") / 共 " +
                viewer::format_count(window.total_rows) + " 行，列 [" +
                viewer::format_count(c0) + ", " + viewer::format_count(c1) + ") / 共 " +
                viewer::format_count(window.total_cols) + " 列 · 显示 " +
                viewer::format_count(window.row_count) + " × " +
                viewer::format_count(window.col_count) + " = " +
                viewer::format_count(view.plan.expected_elements) + " 个元素";
        draw_wrapped_muted(text, muted_color());
    } else {
        draw_wrapped_muted("原始维度：行维度共 " + viewer::format_count(total_rows) +
                               "，列维度共 " + viewer::format_count(total_cols) +
                               "；当前请求尚未读取数据（见下方提示）。",
                           warning_color());
    }
    draw_range_error(app);

    if (pending) {
        (void)apply_requested(app, session, view, *pending);
    } else if (commit_requested) {
        (void)apply_draft_text_inputs(app, session, view);
    }
}

} // namespace

void fill_decimal_field(std::array<char, app::RangeUiDraft::kFieldSize> &field, uint64_t value) {
    field.fill('\0');
    std::snprintf(field.data(), field.size(), "%llu", static_cast<unsigned long long>(value));
}

bool parse_decimal_field(const std::array<char, app::RangeUiDraft::kFieldSize> &field,
                         const std::string &label, uint64_t &out, std::string &error) {
    const size_t len = strnlen(field.data(), field.size());
    if (len == 0) {
        error = label + "不能为空，请输入非负十进制整数。";
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        const char c = field[i];
        if (c < '0' || c > '9') {
            error = label + "只接受非负十进制整数（拒绝负数、符号、空格和小数）。";
            return false;
        }
    }
    uint64_t value = 0;
    const auto result = std::from_chars(field.data(), field.data() + len, value, 10);
    if (result.ec == std::errc::result_out_of_range) {
        error = label + "超出 64 位无符号整数范围。";
        return false;
    }
    if (result.ec != std::errc() || result.ptr != field.data() + len) {
        error = label + "不是有效的非负整数。";
        return false;
    }
    out = value;
    return true;
}

void draw_dataset_range_controls(app::App &app, doc::FileSession &session) {
    if (session.location().kind != core::ObjectKind::Dataset) return;
    const auto &view_ptr = session.dataset_view();
    if (!view_ptr || !view_ptr->info) return;
    doc::DatasetViewState &view = *view_ptr;
    if (view.range.kind == RangeViewKind::None) return;
    sync_range_draft(app, session, view);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    if (ImGui::BeginChild("##range_controls", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
        if (view.range.kind == RangeViewKind::Page1D) {
            draw_page_controls(app, session, view);
        } else {
            draw_window_controls(app, session, view);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::Spacing();
}

} // namespace h5b::browser
