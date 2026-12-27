#include "browser/value_views.hpp"

#include "browser/theme.hpp"
#include "browser/widgets.hpp"
#include "viewer/format.hpp"
#include "viewer/range_view.hpp"
#include "viewer/text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace h5b::browser {
namespace {

using core::ReadState;

std::string state_color_kind(ReadState state) { return viewer::read_state_label(state); }

ImVec4 state_color(ReadState state) {
    switch (state) {
        case ReadState::Error: return error_color();
        case ReadState::Blocked:
        case ReadState::OverBudget:
        case ReadState::NeedsExplicit:
        case ReadState::Unsupported: return warning_color();
        case ReadState::InvalidRange: return error_color();
        case ReadState::Empty: return muted_color();
        default: return success_color();
    }
}

void wrapped_cell_text(const std::string &text) {
    const float wrap_x = ImGui::GetCursorPosX() + std::max(40.0f, ImGui::GetContentRegionAvail().x);
    ImGui::PushTextWrapPos(wrap_x);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
}

void draw_text_body(app::App &app, app::TextViewState &state, const std::string &key,
                    const viewer::DecodedString &decoded, bool complete,
                    const std::string &copy_context, float height) {
    if (state.key != key) {
        const bool keep_none = false;
        (void)keep_none;
        state = app::TextViewState{};
        state.key = key;
        state.json_checked = true;
        const uint64_t json_limit = app.settings.resource.json_format_max_bytes;
        if (complete && !decoded.invalid_utf8 &&
            (json_limit == 0 || decoded.logical.size() <= json_limit)) {
            viewer::JsonFormatResult result = viewer::format_json(decoded.logical);
            state.json_valid = result.ok;
            if (result.ok) state.json_formatted_text = std::move(result.formatted);
        }
    }
    if (!state.json_checked) {
        state.json_checked = true;
        state.json_valid = false;
    }

    // Toolbar row.
    copy_button(app, "复制原文", decoded.logical, "原始文本（" + copy_context + "）",
                "复制解码后的原始文本内容（不替换为格式化结果）");
    ImGui::SameLine();
    if (state.json_valid) {
        if (state.json_formatted) {
            if (ImGui::Button("显示原文")) state.json_formatted = false;
            ImGui::SameLine();
            copy_button(app, "复制格式化", state.json_formatted_text,
                        "格式化 JSON（" + copy_context + "）",
                        "复制格式化后的 JSON；原值可通过“复制原文”获取");
        } else {
            if (ImGui::Button("格式化 JSON")) state.json_formatted = true;
        }
        ImGui::SameLine();
    }
    ImGui::Checkbox("自动换行", &state.wrap);
    wrapped_tooltip("开启时按宽度自动换行显示；关闭后可像文本框一样用鼠标选择并 Ctrl+C 复制部分文本。");
    ImGui::SameLine();
    ImGui::Checkbox("原始字节", &state.show_raw_bytes);
    wrapped_tooltip("查看 HDF5 中存储的原始字节（包括填充字节），用于诊断编码/填充问题。");
    if (state.json_valid) {
        ImGui::SameLine();
        text_muted(state.json_formatted ? "当前为格式化显示；复制原文不受影响"
                                        : "检测到有效 JSON，可切换格式化显示");
    }

    const std::string diagnostics = viewer::decoded_string_diagnostics(decoded);
    if (!diagnostics.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(("编码提示：" + diagnostics).c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    if (!complete) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted("当前内容未完整加载或已截断；复制按钮不会声称已复制完整内容。");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    float body_height = height;
    if (body_height <= 0.0f) {
        body_height = std::max(80.0f, ImGui::GetContentRegionAvail().y);
    }

    if (state.show_raw_bytes) {
        const std::string dump = viewer::hex_dump(decoded.storage_raw, 512);
        ImGui::BeginChild("##raw_bytes", ImVec2(0.0f, body_height), ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_HorizontalScrollbar);
        if (decoded.storage_raw.empty()) {
            text_muted("（0 字节）");
        } else {
            ImGui::TextUnformatted(dump.c_str());
        }
        ImGui::EndChild();
        return;
    }

    const std::string &display =
        (state.json_valid && state.json_formatted) ? state.json_formatted_text : decoded.display;
    if (display.empty()) {
        text_muted("（空字符串，0 字节）");
        return;
    }

    if (state.wrap) {
        ImGui::BeginChild("##text_wrapped", ImVec2(0.0f, body_height), ImGuiChildFlags_Borders);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(display.data(), display.data() + display.size());
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
    } else {
        uint64_t hash = 1469598103934665603ull;
        for (char c : display) {
            hash ^= static_cast<unsigned char>(c);
            hash *= 1099511628211ull;
        }
        const std::string tag = key + (state.json_formatted ? "|J|" : "|R|") +
                                std::to_string(display.size()) + "|" + std::to_string(hash);
        if (state.input_buffer_tag != tag) {
            state.input_buffer = display;
            state.input_buffer.push_back('\0');
            state.input_buffer_tag = tag;
        }
        ImGui::InputTextMultiline("##text_selectable", state.input_buffer.data(),
                                  state.input_buffer.size(), ImVec2(-FLT_MIN, body_height),
                                  ImGuiInputTextFlags_ReadOnly);
        if (ImGui::IsItemHovered()) {
            wrapped_tooltip("只读多行文本：可鼠标选择文本并 Ctrl+C 复制部分内容。", 360.0f);
        }
    }
}

void draw_text_value(app::App &app, app::TextViewState &state, const std::string &key,
                     const core::TypeInfo &type, const std::string &raw, bool complete,
                     const std::string &copy_context, float height = 0.0f) {
    const viewer::DecodedString decoded = viewer::decode_string(raw, type);
    draw_text_body(app, state, key, decoded, complete, copy_context, height);
}

void draw_scalar_view(app::App &app, const core::TypeInfo &type, const core::SpaceInfo &space,
                      const core::DataRead &read, const ContentViewIds &ids) {
    (void)space;
    const bool is_enum = type.type_class == core::TypeClass::Enum;
    const std::string value = viewer::format_value(type, read.data, 0, false);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    ImGui::BeginChild("##scalar_card", ImVec2(0.0f, 0.0f),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::TextColored(muted_color(), "%s · Scalar", viewer::type_name_short(type).c_str());
    ImGui::SetWindowFontScale(1.7f);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(value.c_str());
    ImGui::PopTextWrapPos();
    ImGui::SetWindowFontScale(1.0f);
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Spacing();
    if (copy_button(app, is_enum ? "复制枚举值" : "复制数值", value,
                    (is_enum ? "完整枚举名称与底层整数值（" : "完整精度数值（") +
                        ids.copy_context + "）",
                    is_enum ? "使用“名称 (底层整数值)”或“未定义 (底层整数值)”文本"
                            : "使用可往返解析的完整精度文本")) {
    }
    ImGui::SameLine();
    text_muted(is_enum ? "枚举值：" : "完整精度：");
    ImGui::SameLine();
    ImGui::TextUnformatted(value.c_str());
    if (value == "NaN" || value == "Inf" || value == "-Inf" || value == "-0") {
        ImGui::Spacing();
        text_muted("特殊值按 HDF5 中的实际数值原样显示，未替换为零或普通数字。");
    }
}

void set_table_selection(app::App &app, const std::string &key, size_t index, size_t count) {
    if (app.table_selection_key != key) {
        app.table_selection_key = key;
        app.table_selection_index = 0;
    }
    if (count == 0) {
        app.table_selection_index = 0;
        return;
    }
    if (app.table_selection_index >= count) app.table_selection_index = count - 1;
    (void)index;
}

std::string numeric_tsv_1d(const core::TypeInfo &type, const core::DataBuffer &data,
                           uint64_t start) {
    std::string out;
    out.reserve(data.size() * 24);
    for (size_t i = 0; i < data.size(); ++i) {
        out += std::to_string(start + i);
        out += '\t';
        out += viewer::format_value(type, data, i, false);
        out += '\n';
    }
    return out;
}

std::string numeric_tsv_2d(const core::TypeInfo &type, const core::DataBuffer &data, uint64_t row0,
                           uint64_t col0, uint64_t rows, uint64_t cols) {
    std::string out;
    out += "row\\col";
    for (uint64_t c = 0; c < cols; ++c) {
        out += '\t';
        out += std::to_string(col0 + c);
    }
    out += '\n';
    for (uint64_t r = 0; r < rows; ++r) {
        out += std::to_string(row0 + r);
        for (uint64_t c = 0; c < cols; ++c) {
            const size_t idx = static_cast<size_t>(r * cols + c);
            out += '\t';
            out += viewer::format_value(type, data, idx, false);
        }
        out += '\n';
    }
    return out;
}

std::string range_tsv_1d(const core::TypeInfo &type, const core::DataBuffer &data,
                         uint64_t start) {
    std::string out;
    out.reserve(data.size() * 24);
    for (size_t i = 0; i < data.size(); ++i) {
        out += std::to_string(start + i);
        out += '\t';
        out += viewer::format_value(type, data, i, false);
        out += '\n';
    }
    return out;
}

std::string range_tsv_2d(const core::TypeInfo &type, const viewer::ContentPlan &plan,
                         const core::DataBuffer &data) {
    const auto &window = plan.window;
    std::string out;
    out += "row\\col";
    for (uint64_t c = 0; c < window.col_count; ++c) {
        out += '\t';
        out += std::to_string(window.col_start + c);
    }
    out += '\n';
    for (uint64_t r = 0; r < window.row_count; ++r) {
        out += std::to_string(window.row_start + r);
        for (uint64_t c = 0; c < window.col_count; ++c) {
            const uint64_t idx = viewer::range_display_index(plan, r, c);
            out += '\t';
            if (idx < data.size()) out += viewer::format_value(type, data, idx, false);
        }
        out += '\n';
    }
    return out;
}

void draw_muted_wrapped(const std::string &text, const ImVec4 &color) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

void draw_range_numeric_table(app::App &app, const viewer::ContentPlan &plan,
                              const core::TypeInfo &type, const core::DataRead &read,
                              const ContentViewIds &ids) {
    const auto &data = read.data;
    const auto &window = plan.window;
    const bool partial = plan.selection_is_partial;
    const uint64_t count = window.row_count;
    std::string info = viewer::type_name_short(type) + " · ";
    if (plan.range_kind == viewer::RangeViewKind::Page1D) {
        const uint64_t start = window.row_start;
        const uint64_t end = start + window.row_count;
        info += "当前范围 [" + viewer::format_count(start) + ", " + viewer::format_count(end) +
                ")，显示 " + viewer::format_count(window.row_count) + " 个元素 / 共 " +
                viewer::format_count(window.total_rows) + " 个元素";
    } else {
        if (window.is_slice) {
            info += "切片 X=Axis " + std::to_string(window.x_axis) + "，Y=Axis " +
                    std::to_string(window.y_axis) + " · ";
        }
        const uint64_t r0 = window.row_start;
        const uint64_t r1 = r0 + window.row_count;
        const uint64_t c0 = window.col_start;
        const uint64_t c1 = c0 + window.col_count;
        info += "行 [" + viewer::format_count(r0) + ", " + viewer::format_count(r1) + ") / 共 " +
                viewer::format_count(window.total_rows) + " 行，列 [" + viewer::format_count(c0) +
                ", " + viewer::format_count(c1) + ") / 共 " + viewer::format_count(window.total_cols) +
                " 列 · 显示 " + viewer::format_count(window.row_count) + " × " +
                viewer::format_count(window.col_count) + " = " +
                viewer::format_count(plan.expected_elements) + " 个元素";
    }
    if (!partial) info += "（完整 Dataset）";
    draw_muted_wrapped(info, muted_color());

    const bool is_enum = type.type_class == core::TypeClass::Enum;
    std::string copy_text;
    std::string copy_what;
    const char *button_label = "复制全部内容";
    if (plan.range_kind == viewer::RangeViewKind::Page1D) {
        copy_text = range_tsv_1d(type, data, window.row_start);
        copy_what = partial ? "当前页范围的 " + viewer::format_count(window.row_count) +
                                  " 个元素（非完整 Dataset）"
                            : "全部 " + viewer::format_count(window.row_count) + " 个元素";
        button_label = partial ? "复制当前页（部分）" : "复制全部内容";
    } else {
        copy_text = range_tsv_2d(type, plan, data);
        copy_what = partial ? "当前矩阵区域（非完整 Dataset）" : "完整矩阵";
        button_label = partial ? "复制当前区域（部分）" : "复制全部内容";
    }
    if (copy_button(app, button_label, copy_text, copy_what,
                    "以制表符分隔复制当前显示区域的实际值；右键单元格可单独复制该值。")) {
    }
    ImGui::Separator();

    const float table_height = std::max(100.0f, ImGui::GetContentRegionAvail().y);
    if (plan.range_kind == viewer::RangeViewKind::Page1D) {
        if (ImGui::BeginTable("##range_numeric_1d", 2,
                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                              ImVec2(0.0f, table_height))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("索引", ImGuiTableColumnFlags_WidthFixed, 120.0f);
            ImGui::TableSetupColumn(is_enum ? "枚举值" : "值",
                                    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(std::min<uint64_t>(window.row_count, data.size())));
            while (clipper.Step()) {
                for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                    const size_t idx = static_cast<size_t>(row);
                    const uint64_t logical = window.row_start + static_cast<uint64_t>(idx);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(std::to_string(logical).c_str());
                    ImGui::TableNextColumn();
                    const std::string value = viewer::format_value(type, data, idx, false);
                    ImGui::PushID(row);
                    ImGui::TextUnformatted(value.c_str());
                    if (ImGui::BeginPopupContextItem("ctx")) {
                        if (ImGui::MenuItem("复制此值")) {
                            app.copy_text(value, "元素 [" + std::to_string(logical) + "]");
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }
        return;
    }

    const uint64_t rows = window.row_count;
    const uint64_t cols = window.col_count;
    const uint64_t row0 = window.row_start;
    const uint64_t col0 = window.col_start;
    if (ImGui::BeginTable("##range_numeric_2d", static_cast<int>(cols + 1),
                          ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX |
                              ImGuiTableFlags_Resizable,
                          ImVec2(0.0f, table_height))) {
        ImGui::TableSetupScrollFreeze(1, 1);
        ImGui::TableSetupColumn("行\\列", ImGuiTableColumnFlags_WidthFixed, 76.0f);
        for (uint64_t c = 0; c < cols; ++c) {
            const std::string header = std::to_string(col0 + c);
            char hidden[32];
            std::snprintf(hidden, sizeof(hidden), "##col%llu",
                          static_cast<unsigned long long>(c));
            const std::string label = header + hidden;
            ImGui::TableSetupColumn(label.c_str(), ImGuiTableColumnFlags_WidthFixed, 108.0f);
        }
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows));
        while (clipper.Step()) {
            for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(std::to_string(row0 + static_cast<uint64_t>(r)).c_str());
                for (uint64_t c = 0; c < cols; ++c) {
                    ImGui::TableNextColumn();
                    const uint64_t idx = viewer::range_display_index(
                        plan, static_cast<uint64_t>(r), c);
                    if (idx >= data.size()) continue;
                    const std::string value = viewer::format_value(type, data, idx, false);
                    const std::string cell_id = "cell_" + std::to_string(r) + "_" +
                                                std::to_string(c);
                    ImGui::PushID(cell_id.c_str());
                    ImGui::TextUnformatted(value.c_str());
                    if (ImGui::BeginPopupContextItem("ctx")) {
                        if (ImGui::MenuItem("复制此值")) {
                            app.copy_text(value, "元素 [" +
                                                     std::to_string(row0 + static_cast<uint64_t>(r)) +
                                                     ", " + std::to_string(col0 + c) + "]" +
                                                     (window.is_slice ? "（原始维度索引）" : ""));
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndTable();
    }
    (void)count;
    (void)ids;
}

void draw_numeric_table(app::App &app, const viewer::ContentPlan &plan,
                        const core::TypeInfo &type, const core::SpaceInfo &space,
                        const core::DataRead &read, const ContentViewIds &ids) {
    if (plan.range_kind != viewer::RangeViewKind::None) {
        draw_range_numeric_table(app, plan, type, read, ids);
        return;
    }
    (void)ids;
    const auto &data = read.data;
    const auto &dims = data.selection_dims;
    const bool partial = !read.selection_is_full;
    if (dims.size() != 1 && dims.size() != 2) {
        draw_info_box("##table_shape", "该数值表格视图仅支持一维或二维数组。");
        return;
    }
    const uint64_t total = space.element_count;
    std::string info = viewer::type_name_short(type) + " · ";
    if (dims.size() == 1) {
        if (partial) {
            info += "显示前 " + viewer::format_count(data.size()) + " / 共 " +
                    viewer::format_count(total) + " 个元素（超出本轮查看范围，未加载完整数据）";
        } else {
            info += "共 " + viewer::format_count(data.size()) + " 个元素";
        }
    } else {
        const uint64_t r0 = read.selection_start.empty() ? 0 : read.selection_start[0];
        const uint64_t c0 = read.selection_start.size() < 2 ? 0 : read.selection_start[1];
        info += "形状 " + core::format_shape_text(space);
        if (partial) {
            info += " · 仅显示 [" + std::to_string(r0) + ", " + std::to_string(c0) + "] 起的 " +
                    std::to_string(dims[0]) + " 行 × " + std::to_string(dims[1]) +
                    " 列（未加载完整数据）";
        } else {
            info += " · 全部 " + std::to_string(dims[0]) + " 行 × " + std::to_string(dims[1]) +
                    " 列";
        }
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(partial ? warning_color() : muted_color(), "%s", info.c_str());
    ImGui::PopTextWrapPos();

    const bool is_enum = type.type_class == core::TypeClass::Enum;
    std::string copy_text;
    std::string copy_what;
    if (dims.size() == 1) {
        const uint64_t start = read.selection_start.empty() ? 0 : read.selection_start[0];
        copy_text = numeric_tsv_1d(type, data, start);
        copy_what = partial ? "已显示的前 " + viewer::format_count(data.size()) +
                                  " 个元素（非完整数据）"
                            : "全部 " + viewer::format_count(data.size()) + " 个元素";
    } else {
        const uint64_t r0 = read.selection_start.empty() ? 0 : read.selection_start[0];
        const uint64_t c0 = read.selection_start.size() < 2 ? 0 : read.selection_start[1];
        copy_text = numeric_tsv_2d(type, data, r0, c0, dims[0], dims[1]);
        copy_what = partial ? "已显示的矩阵区域（非完整数据）" : "完整矩阵";
    }
    if (copy_button(app, partial ? "复制已显示内容（部分）" : "复制全部内容", copy_text,
                    copy_what,
                    "以制表符分隔复制当前显示的值；右键单元格可单独复制该值。")) {
    }
    ImGui::Separator();

    const float table_height = std::max(100.0f, ImGui::GetContentRegionAvail().y);
    if (dims.size() == 1) {
        if (ImGui::BeginTable("##numeric_1d", 2,
                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                              ImVec2(0.0f, table_height))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("索引", ImGuiTableColumnFlags_WidthFixed, 110.0f);
            ImGui::TableSetupColumn(is_enum ? "枚举值" : "值",
                                    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(data.size()));
            const uint64_t start = read.selection_start.empty() ? 0 : read.selection_start[0];
            while (clipper.Step()) {
                for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                    const size_t idx = static_cast<size_t>(row);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(std::to_string(start + idx).c_str());
                    ImGui::TableNextColumn();
                    ImGui::PushID(row);
                    ImGui::TextUnformatted(
                        viewer::format_value(type, data, idx, false).c_str());
                    if (ImGui::BeginPopupContextItem("ctx")) {
                        const std::string value = viewer::format_value(type, data, idx, false);
                        if (ImGui::MenuItem("复制此值")) {
                            app.copy_text(value, "元素 [" + std::to_string(start + idx) + "]");
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }
    } else {
        const uint64_t rows = dims[0];
        const uint64_t cols = dims[1];
        const uint64_t r0 = read.selection_start.empty() ? 0 : read.selection_start[0];
        const uint64_t c0 = read.selection_start.size() < 2 ? 0 : read.selection_start[1];
        if (ImGui::BeginTable("##numeric_2d", static_cast<int>(cols + 1),
                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX |
                                  ImGuiTableFlags_Resizable,
                              ImVec2(0.0f, table_height))) {
            ImGui::TableSetupScrollFreeze(1, 1);
            ImGui::TableSetupColumn("行\\列", ImGuiTableColumnFlags_WidthFixed, 70.0f);
            for (uint64_t c = 0; c < cols; ++c) {
                const std::string header = std::to_string(c0 + c);
                ImGui::TableSetupColumn(header.c_str(), ImGuiTableColumnFlags_WidthFixed,
                                        104.0f);
            }
            ImGui::TableHeadersRow();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(rows));
            while (clipper.Step()) {
                for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(std::to_string(r0 + static_cast<uint64_t>(r)).c_str());
                    for (uint64_t c = 0; c < cols; ++c) {
                        ImGui::TableNextColumn();
                        const size_t idx = static_cast<size_t>(static_cast<uint64_t>(r) * cols + c);
                        if (idx >= data.size()) continue;
                        const std::string value = viewer::format_value(type, data, idx, false);
                        ImGui::PushID(static_cast<int>(idx));
                        ImGui::TextUnformatted(value.c_str());
                        if (ImGui::BeginPopupContextItem("ctx")) {
                            if (ImGui::MenuItem("复制此值")) {
                                app.copy_text(value, "元素 [" +
                                                         std::to_string(r0 + r) + ", " +
                                                         std::to_string(c0 + c) + "]");
                            }
                            ImGui::EndPopup();
                        }
                        ImGui::PopID();
                    }
                }
            }
            ImGui::EndTable();
        }
    }
}

void draw_string_table(app::App &app, const viewer::ContentPlan &plan, const core::TypeInfo &type,
                       const core::SpaceInfo &space, const core::DataRead &read,
                       const ContentViewIds &ids, app::TextViewState &detail_state) {
    const auto &data = read.data;
    const auto &dims = data.selection_dims;
    if (data.strings.empty()) {
        draw_empty_state("##string_empty", "没有可显示的字符串元素。");
        return;
    }
    const bool partial = !read.selection_is_full;
    const size_t n = data.strings.size();
    const std::string selection_key = ids.key + "|" + ids.object_path + "|" + ids.attr_name;
    set_table_selection(app, selection_key, 0, n);
    size_t selected = app.table_selection_index;

    std::string info = viewer::type_name_short(type) + " · ";
    if (partial) {
        info += "仅读取 " + viewer::format_count(n) + " / 共 " +
                viewer::format_count(space.element_count) + " 个元素（未加载完整数据）";
    } else {
        info += "共 " + viewer::format_count(n) + " 个元素";
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(partial ? warning_color() : muted_color(), "%s", info.c_str());
    ImGui::PopTextWrapPos();

    // Copy the displayed strings only; make the truncation explicit.
    std::string copy_text;
    for (size_t i = 0; i < data.strings.size(); ++i) {
        if (i) copy_text += '\n';
        copy_text += viewer::decode_string(data.strings[i], type).logical;
    }
    if (copy_button(app, partial ? "复制已显示文本（部分）" : "复制全部文本", copy_text,
                    partial ? "已显示的 " + viewer::format_count(n) + " 个字符串（非完整数据）"
                            : "全部 " + viewer::format_count(n) + " 个字符串",
                    "每个字符串一行；右键可单独复制某个元素。")) {
    }
    ImGui::Separator();

    const float avail = std::max(180.0f, ImGui::GetContentRegionAvail().y);
    const float table_height = std::max(110.0f, avail * 0.55f - 6.0f);
    const float detail_height = std::max(80.0f, avail - table_height - ImGui::GetStyle().ItemSpacing.y);

    auto select_element = [&app, &selected](size_t idx) {
        app.table_selection_index = idx;
        selected = idx;
    };
    auto cell_preview = [&](size_t idx, float max_width) {
        const viewer::DecodedString decoded = viewer::decode_string(data.strings[idx], type);
        const std::string single = viewer::single_line_text(decoded.display);
        return fit_text_ellipsis(single.empty() ? std::string("（空字符串）") : single,
                                 std::max(40.0f, max_width));
    };

    if (dims.size() == 1) {
        const uint64_t start = read.selection_start.empty() ? 0 : read.selection_start[0];
        if (ImGui::BeginTable("##string_1d", 2,
                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                              ImVec2(0.0f, table_height))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("索引", ImGuiTableColumnFlags_WidthFixed, 100.0f);
            ImGui::TableSetupColumn("值（预览）", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(n));
            while (clipper.Step()) {
                for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                    const size_t idx = static_cast<size_t>(row);
                    ImGui::TableNextRow();
                    ImGui::PushID(row);
                    ImGui::TableNextColumn();
                    const float row_start_x = ImGui::GetCursorPosX();
                    const bool is_selected = idx == selected;
                    if (ImGui::Selectable("##row", is_selected,
                                          ImGuiSelectableFlags_SpanAllColumns |
                                              ImGuiSelectableFlags_AllowOverlap |
                                              ImGuiSelectableFlags_AllowDoubleClick,
                                          ImVec2(0.0f, 0.0f))) {
                        select_element(idx);
                    }
                    if (ImGui::BeginPopupContextItem("row_ctx")) {
                        if (ImGui::MenuItem("复制此值")) {
                            app.copy_text(viewer::decode_string(data.strings[idx], type).logical,
                                          "元素 [" + std::to_string(start + idx) + "]");
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::SameLine(0.0f, 0.0f);
                    ImGui::SetCursorPosX(row_start_x);
                    ImGui::TextUnformatted(std::to_string(start + idx).c_str());
                    ImGui::TableNextColumn();
                    const float width = std::max(40.0f, ImGui::GetColumnWidth() - 8.0f);
                    ImGui::TextUnformatted(cell_preview(idx, width).c_str());
                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }
    } else if (dims.size() == 2) {
        const uint64_t rows = dims[0];
        const uint64_t cols = dims[1];
        const uint64_t r0 = read.selection_start.empty() ? 0 : read.selection_start[0];
        const uint64_t c0 = read.selection_start.size() < 2 ? 0 : read.selection_start[1];
        if (ImGui::BeginTable("##string_2d", static_cast<int>(cols + 1),
                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX |
                                  ImGuiTableFlags_Resizable,
                              ImVec2(0.0f, table_height))) {
            ImGui::TableSetupScrollFreeze(1, 1);
            ImGui::TableSetupColumn("行\\列", ImGuiTableColumnFlags_WidthFixed, 70.0f);
            for (uint64_t c = 0; c < cols; ++c) {
                const std::string header = std::to_string(c0 + c);
                ImGui::TableSetupColumn(header.c_str(), ImGuiTableColumnFlags_WidthFixed, 150.0f);
            }
            ImGui::TableHeadersRow();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(rows));
            while (clipper.Step()) {
                for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(std::to_string(r0 + static_cast<uint64_t>(r)).c_str());
                    for (uint64_t c = 0; c < cols; ++c) {
                        ImGui::TableNextColumn();
                        const size_t idx = static_cast<size_t>(static_cast<uint64_t>(r) * cols + c);
                        if (idx >= n) continue;
                        ImGui::PushID(static_cast<int>(idx));
                        const std::string preview = cell_preview(idx, 140.0f);
                        const std::string label = preview + "###cell";
                        if (ImGui::Selectable(label.c_str(), idx == selected,
                                              ImGuiSelectableFlags_AllowDoubleClick,
                                              ImVec2(-FLT_MIN, 0.0f))) {
                            select_element(idx);
                        }
                        if (ImGui::BeginPopupContextItem("cell_ctx")) {
                            if (ImGui::MenuItem("复制此值")) {
                                app.copy_text(viewer::decode_string(data.strings[idx], type).logical,
                                              "元素 [" + std::to_string(r0 + r) + ", " +
                                                  std::to_string(c0 + c) + "]");
                            }
                            ImGui::EndPopup();
                        }
                        ImGui::PopID();
                    }
                }
            }
            ImGui::EndTable();
        }
    } else {
        draw_info_box("##string_dims", "字符串表格仅支持一维或二维数组。");
        return;
    }

    // Selected element detail.
    if (selected >= n) selected = n - 1;
    ImGui::BeginChild("##string_detail", ImVec2(0.0f, detail_height), ImGuiChildFlags_Borders);
    std::string detail_title;
    if (dims.size() == 1) {
        const uint64_t start = read.selection_start.empty() ? 0 : read.selection_start[0];
        detail_title = "元素详情：索引 " + std::to_string(start + selected);
    } else {
        const uint64_t r0 = read.selection_start.empty() ? 0 : read.selection_start[0];
        const uint64_t c0 = read.selection_start.size() < 2 ? 0 : read.selection_start[1];
        const uint64_t cols = dims[1];
        detail_title = "元素详情：[行 " +
                       std::to_string(r0 + static_cast<uint64_t>(selected) / cols) + ", 列 " +
                       std::to_string(c0 + static_cast<uint64_t>(selected) % cols) + "]";
    }
    ImGui::TextColored(accent_color(), "%s", detail_title.c_str());
    ImGui::SameLine();
    const viewer::DecodedString selected_decoded =
        viewer::decode_string(data.strings[selected], type);
    copy_button(app, "复制此元素", selected_decoded.logical,
                "所选元素文本（" + detail_title + "）");
    const float body_height = std::max(50.0f, ImGui::GetContentRegionAvail().y);
    draw_text_body(app, detail_state, selection_key + "#element" + std::to_string(selected),
                   selected_decoded, true, "所选元素文本", body_height);
    ImGui::EndChild();
    (void)plan;
}

void draw_property_section_storage(const core::DatasetInfo &info) {
    draw_section_header("存储信息");
    std::vector<std::pair<std::string, std::string>> rows;
    rows.emplace_back("布局", viewer::layout_label(info.layout));
    if (info.layout == core::DatasetLayout::Chunked && !info.chunk_dims.empty()) {
        std::string chunks = "[";
        for (size_t i = 0; i < info.chunk_dims.size(); ++i) {
            if (i) chunks += ", ";
            chunks += std::to_string(info.chunk_dims[i]);
        }
        chunks += "]";
        rows.emplace_back("Chunk 尺寸", chunks);
    }
    if (info.filters.empty()) {
        rows.emplace_back("过滤器", "无");
    } else {
        std::string filters;
        for (size_t i = 0; i < info.filters.size(); ++i) {
            const auto &f = info.filters[i];
            if (i) filters += "\n";
            filters += f.name + "（id " + std::to_string(f.id) + "，" +
                       (f.builtin ? "库内置" : "第三方/未知") + "）";
        }
        rows.emplace_back("过滤器", filters);
    }
    rows.emplace_back("逻辑大小",
                      info.logical_size_known
                          ? viewer::format_byte_size(info.logical_size_bytes) + "（" +
                                viewer::format_count(info.logical_size_bytes) + " 字节）"
                          : "未知（可变长度类型或无法计算）");
    if (info.storage_size_known) {
        rows.emplace_back("已分配原始存储",
                          viewer::format_byte_size(info.storage_size_bytes) + "（" +
                              viewer::format_count(info.storage_size_bytes) + " 字节）");
    } else {
        rows.emplace_back("已分配原始存储", "未知");
    }
    rows.emplace_back("外部原始存储",
                      info.has_external_storage
                          ? "是（" + std::to_string(info.external_file_count) +
                                " 个外部文件，默认不读取内容）"
                          : "无");
    rows.emplace_back("虚拟数据集",
                      info.is_virtual ? "是（" + std::to_string(info.virtual_source_count) +
                                            " 个映射，默认不读取内容）"
                                      : "否");
    draw_key_value_rows(rows);
    text_muted("说明：逻辑大小、已分配原始存储与内存预计大小是不同指标；HDF5 报告 0 字节可能表示未分配存储。");
}

} // namespace

void draw_state_box(const char *id, const char *label, const std::string &message,
                    const ImVec4 &color) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg,
                          ImVec4(color.x, color.y, color.z, 0.09f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(color.x, color.y, color.z, 0.45f));
    ImGui::BeginChild(id, ImVec2(0.0f, 0.0f),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY |
                          ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextColored(color, "%s", label);
    if (!message.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(message.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
}

void draw_info_box(const char *id, const std::string &message) {
    draw_state_box(id, "提示", message, accent_color());
}

void draw_empty_state(const char *id, const std::string &message) {
    ImGui::PushID(id);
    ImGui::Spacing();
    draw_state_box("##empty", "空数据", message, muted_color());
    ImGui::PopID();
}

void draw_section_header(const char *title) {
    ImGui::Spacing();
    ImGui::TextColored(accent_color(), "%s", title);
    ImGui::Separator();
}

void draw_key_value_rows(const std::vector<std::pair<std::string, std::string>> &rows) {
    if (rows.empty()) return;
    ImGui::PushID(rows.front().first.c_str());
    if (ImGui::BeginTable("##kv", 2, ImGuiTableFlags_NoPadOuterX)) {
        ImGui::TableSetupColumn("字段", ImGuiTableColumnFlags_WidthFixed, 118.0f);
        ImGui::TableSetupColumn("值", ImGuiTableColumnFlags_WidthStretch);
        for (const auto &row : rows) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextColored(muted_color(), "%s", row.first.c_str());
            ImGui::TableNextColumn();
            wrapped_cell_text(row.second);
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
}

void draw_type_info(const core::TypeInfo &type, int depth) {
    if (depth > 16) {
        text_muted("… 类型嵌套过深，已省略");
        return;
    }
    std::vector<std::pair<std::string, std::string>> rows;
    rows.emplace_back("类型类别", viewer::type_class_label(type.type_class));
    rows.emplace_back("简称", viewer::type_name_short(type));
    if (type.size_known) {
        rows.emplace_back("元素大小", std::to_string(type.size) + " 字节");
    } else {
        rows.emplace_back("元素大小", "未知");
    }
    switch (type.type_class) {
        case core::TypeClass::Integer:
            rows.emplace_back("符号", viewer::int_sign_label(type.sign));
            rows.emplace_back("字节序", viewer::byte_order_label(type.order));
            rows.emplace_back("精度", std::to_string(type.precision) + " bit");
            rows.emplace_back("位偏移", std::to_string(type.bit_offset) + " bit");
            break;
        case core::TypeClass::Float:
            rows.emplace_back("字节序", viewer::byte_order_label(type.order));
            rows.emplace_back("精度", std::to_string(type.precision) + " bit");
            rows.emplace_back("位偏移", std::to_string(type.bit_offset) + " bit");
            break;
        case core::TypeClass::String:
            rows.emplace_back("长度", type.variable_length ? "可变长度" : std::to_string(type.size) + " 字节（定长）");
            rows.emplace_back("填充方式", viewer::string_pad_label(type.str_pad));
            rows.emplace_back("字符集", viewer::string_cset_label(type.cset));
            break;
        case core::TypeClass::Bitfield:
            rows.emplace_back("字节序", viewer::byte_order_label(type.order));
            rows.emplace_back("精度", std::to_string(type.precision) + " bit");
            rows.emplace_back("位偏移", std::to_string(type.bit_offset) + " bit");
            break;
        case core::TypeClass::Opaque:
            rows.emplace_back("标签", type.opaque_tag_known ? type.opaque_tag : "未知");
            break;
        case core::TypeClass::Enum:
            if (type.super) {
                rows.emplace_back("基础类型", viewer::type_name_short(*type.super));
            }
            break;
        case core::TypeClass::Compound:
            rows.emplace_back("成员数量", std::to_string(type.members.size()));
            break;
        case core::TypeClass::Array: {
            std::string dims = "[";
            for (size_t i = 0; i < type.array_dims.size(); ++i) {
                if (i) dims += ", ";
                dims += std::to_string(type.array_dims[i]);
            }
            dims += "]";
            rows.emplace_back("数组维度", dims);
            if (type.super) rows.emplace_back("元素类型", viewer::type_name_short(*type.super));
            break;
        }
        case core::TypeClass::Vlen:
            if (type.super) rows.emplace_back("元素类型", viewer::type_name_short(*type.super));
            break;
        default:
            break;
    }
    draw_key_value_rows(rows);
    if (type.truncated) {
        ImGui::TextColored(warning_color(), "类型嵌套超过描述深度上限，部分成员已省略。");
    }

    if (type.type_class == core::TypeClass::Enum && !type.enum_members.empty()) {
        ImGui::TextUnformatted("枚举成员：");
        ImGui::Indent();
        if (ImGui::BeginTable("##enum_members", 2,
                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_NoPadOuterX)) {
            ImGui::TableSetupColumn("名称", ImGuiTableColumnFlags_WidthFixed, 160.0f);
            ImGui::TableSetupColumn("整数值", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            for (const auto &member : type.enum_members) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(member.name.c_str());
                ImGui::TableNextColumn();
                if (type.super) {
                    ImGui::TextUnformatted(
                        viewer::enum_member_value_text(member, *type.super).c_str());
                } else {
                    text_muted("未知");
                }
            }
            ImGui::EndTable();
        }
        ImGui::Unindent();
        if (type.super) {
            ImGui::TextUnformatted("基础类型详情：");
            ImGui::Indent();
            draw_type_info(*type.super, depth + 1);
            ImGui::Unindent();
        }
    }
    if (type.type_class == core::TypeClass::Compound) {
        for (size_t i = 0; i < type.members.size(); ++i) {
            const auto &member = type.members[i];
            ImGui::Text("成员 %zu：%s（偏移 %zu 字节）", i, member.name.c_str(), member.offset);
            ImGui::Indent();
            if (member.type) draw_type_info(*member.type, depth + 1);
            ImGui::Unindent();
        }
    }
    if ((type.type_class == core::TypeClass::Array ||
         type.type_class == core::TypeClass::Vlen) &&
        type.super) {
        ImGui::TextUnformatted(type.type_class == core::TypeClass::Array ? "元素类型详情："
                                                                         : "序列元素类型：");
        ImGui::Indent();
        draw_type_info(*type.super, depth + 1);
        ImGui::Unindent();
    }
}

void draw_dataset_metadata(
    const core::DatasetInfo &info,
    const std::vector<std::pair<std::string, std::string>> &extra_rows) {
    draw_section_header("基本信息");
    std::vector<std::pair<std::string, std::string>> base_rows;
    for (const auto &row : extra_rows) base_rows.push_back(row);
    base_rows.emplace_back("类型", viewer::type_name_short(info.type));
    base_rows.emplace_back("数据空间", core::format_shape_text(info.space));
    base_rows.emplace_back("元素数量",
                           info.space.count_overflow
                               ? "超出可计算范围"
                               : viewer::format_count(info.space.element_count));
    draw_key_value_rows(base_rows);

    draw_section_header("数据类型");
    draw_type_info(info.type);

    draw_section_header("数据空间");
    std::vector<std::pair<std::string, std::string>> space_rows;
    switch (info.space.space_class) {
        case core::SpaceClass::Scalar: space_rows.emplace_back("空间类别", "Scalar（标量）"); break;
        case core::SpaceClass::Simple: space_rows.emplace_back("空间类别", "Simple（简单数据空间）"); break;
        case core::SpaceClass::Null: space_rows.emplace_back("空间类别", "Null（无数据空间）"); break;
        default: space_rows.emplace_back("空间类别", "未知"); break;
    }
    space_rows.emplace_back("维度", std::to_string(info.space.rank));
    space_rows.emplace_back("形状", core::format_shape_text(info.space));
    space_rows.emplace_back("元素数量",
                            info.space.count_overflow
                                ? "溢出（无法计算）"
                                : viewer::format_count(info.space.element_count));
    draw_key_value_rows(space_rows);

    draw_property_section_storage(info);
}

void draw_dataset_property_content(
    const doc::DatasetViewState &view,
    const std::vector<std::pair<std::string, std::string>> &extra_rows) {
    if (!view.info) {
        draw_state_box("##no_info", "无法显示", "缺少 Dataset 元数据。", error_color());
        return;
    }
    const auto &info = *view.info;
    const auto &plan = view.plan;
    if (plan.pre_state != ReadState::Success) {
        draw_state_box("##plan_state", viewer::read_state_label(plan.pre_state).c_str(),
                       plan.note, state_color(plan.pre_state));
    } else if (!view.error.empty()) {
        draw_state_box("##read_error", "读取失败", view.error, error_color());
    } else if (view.read_attempted && view.read.state != ReadState::Success) {
        const std::string label = state_color_kind(view.read.state);
        draw_state_box("##read_state", label.c_str(), view.read.message,
                       state_color(view.read.state));
    }
    draw_dataset_metadata(info, extra_rows);
}

void draw_named_type_property_content(const core::ObjectDescription &desc) {
    draw_section_header("基本信息");
    std::vector<std::pair<std::string, std::string>> rows;
    rows.emplace_back("对象路径", desc.path);
    rows.emplace_back("对象类别", "Named Datatype（命名数据类型）");
    rows.emplace_back("属性数量", viewer::format_count(desc.num_attrs));
    draw_key_value_rows(rows);
    if (desc.named_type) {
        draw_section_header("数据类型");
        draw_type_info(*desc.named_type);
    } else {
        draw_state_box("##type_missing", "无法显示类型",
                       "未获得命名类型的结构描述。", error_color());
    }
}

void draw_planned_content(app::App &app, doc::FileSession &session, const ContentViewIds &ids,
                          const core::TypeInfo &type, const core::SpaceInfo &space,
                          const viewer::ContentPlan &plan, bool read_attempted,
                          const core::DataRead &read, const std::string &read_error,
                          app::TextViewState &text_state, app::TextViewState &detail_text_state) {
    if (plan.pre_state != ReadState::Success) {
        if (plan.presentation == viewer::ContentPresentation::Empty ||
            plan.pre_state == ReadState::Empty) {
            draw_empty_state("##empty_plan", plan.note.empty() ? "空数据" : plan.note);
        } else {
            draw_state_box("##plan_state", viewer::read_state_label(plan.pre_state).c_str(),
                           plan.note, state_color(plan.pre_state));
        }
        return;
    }
    if (!read_error.empty()) {
        draw_state_box("##read_error", "读取失败", read_error, error_color());
        return;
    }
    if (!read_attempted) {
        draw_info_box("##not_loaded", "内容尚未读取。");
        return;
    }
    if (read.state != ReadState::Success) {
        if (read.state == ReadState::Empty) {
            draw_empty_state("##empty_read", read.message.empty() ? "空数据" : read.message);
        } else {
            const std::string label = state_color_kind(read.state);
            draw_state_box("##value_state", label.c_str(), read.message,
                           state_color(read.state));
        }
        return;
    }

    switch (plan.presentation) {
        case viewer::ContentPresentation::Scalar:
            draw_scalar_view(app, type, space, read, ids);
            break;
        case viewer::ContentPresentation::Text: {
            if (read.data.strings.empty()) {
                draw_empty_state("##text_missing", "没有可显示的字符串内容。");
                break;
            }
            draw_text_value(app, text_state, ids.key, type, read.data.strings[0], true,
                            ids.copy_context);
            break;
        }
        case viewer::ContentPresentation::NumericTable:
            draw_numeric_table(app, plan, type, space, read, ids);
            break;
        case viewer::ContentPresentation::StringTable:
            draw_string_table(app, plan, type, space, read, ids, detail_text_state);
            break;
        case viewer::ContentPresentation::Empty:
            draw_empty_state("##empty_presentation", plan.note.empty() ? "空数据" : plan.note);
            break;
        case viewer::ContentPresentation::Property:
            draw_info_box("##property_only", "该对象仅提供元数据描述。");
            break;
    }
    (void)session;
}

} // namespace h5b::browser
