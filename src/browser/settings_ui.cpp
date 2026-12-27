#include "browser/settings_ui.hpp"

#include "browser/theme.hpp"
#include "browser/widgets.hpp"
#include "platform/settings_file.hpp"
#include "viewer/format.hpp"

#include <imgui.h>

#include <algorithm>
#include <string>
#include <vector>

namespace h5b::browser {
namespace {

using viewer::AppSettings;
using viewer::default_settings;
using viewer::normalize_settings;

std::string join_errors(const std::vector<std::string> &errors) {
    std::string out;
    for (size_t i = 0; i < errors.size(); ++i) {
        if (i) out += "；";
        out += errors[i];
    }
    return out;
}

// Draws one numeric setting row. Unlimited-capable limits use an explicit
// "不限" checkbox mapped to 0 (unified 0=unlimited convention).
bool draw_u64_row(const char *label, const char *id, uint64_t &value, bool allow_unlimited,
                  uint64_t unlimited_restore_value = 0, const char *hint = nullptr) {
    bool changed = false;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    if (hint && ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", hint);
    }
    ImGui::TableNextColumn();
    ImGui::PushID(id);
    if (allow_unlimited) {
        bool unlimited = value == 0;
        if (ImGui::Checkbox("不限", &unlimited)) {
            value = unlimited ? 0 : (unlimited_restore_value == 0 ? 1 : unlimited_restore_value);
            changed = true;
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(unlimited);
    }
    unsigned long long edit = static_cast<unsigned long long>(value);
    ImGui::SetNextItemWidth(180.0f);
    if (ImGui::InputScalar("##value", ImGuiDataType_U64, &edit, nullptr, nullptr, "%llu",
                           ImGuiInputTextFlags_CharsDecimal)) {
        value = static_cast<uint64_t>(edit);
        if (allow_unlimited && value == 0) {
            // Typing 0 in an unlimited-capable field means unlimited.
        }
        changed = true;
    }
    if (allow_unlimited) {
        ImGui::EndDisabled();
    }
    ImGui::PopID();
    return changed;
}

void draw_display_tab(AppSettings &draft) {
    if (ImGui::BeginTable("##display_settings", 2,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("项目", ImGuiTableColumnFlags_WidthFixed, 240.0f);
        ImGui::TableSetupColumn("值", ImGuiTableColumnFlags_WidthStretch);
        draw_u64_row("一维默认分页大小（元素）", "disp_page", draft.display.page_1d_default_elements,
                     false, 0, "新打开的一维数值 Dataset 表格默认每页元素数，必须大于 0。");
        draw_u64_row("二维默认行数", "disp_rows", draft.display.matrix_default_rows, false, 0,
                     "新打开的二维矩阵/切片默认行窗口大小。");
        draw_u64_row("二维默认列数", "disp_cols", draft.display.matrix_default_cols, false, 0,
                     "新打开的二维矩阵/切片默认列窗口大小。");
        draw_u64_row("曲线局部默认点数", "disp_plotlocal",
                     draft.display.plot_local_default_count, false, 0,
                     "曲线视图中切换到局部范围时的默认元素数量。");
        draw_u64_row("预览文本最大字符数", "disp_ltext", draft.display.list_text_chars, false, 0,
                     "Group 列表/预览面板中文本预览的最大字符数。");
        draw_u64_row("预览数组字符串字符数", "disp_larr", draft.display.list_array_string_chars,
                     false, 0, "字符串数组预览中单个元素的预览字符上限。");
        ImGui::EndTable();
    }
}

void draw_plot_tab(AppSettings &draft) {
    if (ImGui::BeginTable("##plot_settings", 2,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("项目", ImGuiTableColumnFlags_WidthFixed, 240.0f);
        ImGui::TableSetupColumn("值", ImGuiTableColumnFlags_WidthStretch);
        draw_u64_row("原始曲线点数上限（每曲线）", "plot_raw", draft.plot.max_raw_points, true,
                     200000, "0 = 不限。默认不限；超过时明确提示，不静默截断。");
        draw_u64_row("Min-Max 总目标点数", "plot_mm", draft.plot.minmax_target_points, true,
                     20000, "所有曲线共享的总输出目标点数（不是每条曲线各自一份）；0 = 不限。");
        draw_u64_row("最大曲线数量", "plot_curves", draft.plot.max_curves, true, 64,
                     "多曲线同时绘制的数量上限；0 = 不限。");
        draw_u64_row("总绘图点数上限", "plot_total", draft.plot.max_total_points, true, 1000000,
                     "所有曲线输出点数之和的硬上限；0 = 不限。");
        draw_u64_row("绘图缓存条目上限", "plot_cache_entries", draft.plot.plot_cache_entries,
                     true, 24, "曲线/热图准备数据缓存容量；0 = 不限。");
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("绘图缓存字节上限");
        ImGui::TableNextColumn();
        bool cache_bytes_unlimited = draft.plot.plot_cache_bytes == 0;
        if (ImGui::Checkbox("不限##plot_cache_bytes_unlim", &cache_bytes_unlimited)) {
            draft.plot.plot_cache_bytes =
                cache_bytes_unlimited ? 0 : default_settings().plot.plot_cache_bytes;
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(cache_bytes_unlimited);
        unsigned long long cache_bytes =
            static_cast<unsigned long long>(draft.plot.plot_cache_bytes);
        ImGui::SetNextItemWidth(180.0f);
        if (ImGui::InputScalar("##plot_cache_bytes", ImGuiDataType_U64, &cache_bytes, nullptr,
                               nullptr, "%llu", ImGuiInputTextFlags_CharsDecimal)) {
            draft.plot.plot_cache_bytes = static_cast<uint64_t>(cache_bytes);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        text_muted(viewer::format_byte_size(draft.plot.plot_cache_bytes));
        draw_u64_row("热图最大显示行数", "plot_hm_rows", draft.plot.heatmap_max_rows, true, 512,
                     "大型矩阵按此分辨率上限分块读取并降采样显示；0 = 不限（注意资源消耗）。");
        draw_u64_row("热图最大显示列数", "plot_hm_cols", draft.plot.heatmap_max_cols, true, 512,
                     "大型矩阵按此分辨率上限分块读取并降采样显示；0 = 不限。");
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0.0f);
    text_muted("说明：模型输入为 0 即表示不限。单次 HDF5 读取仍受“资源管理（高级）”中的单次读取预算约束，"
               "大型数据通过分块读取、降采样和缓存处理。");
    ImGui::PopTextWrapPos();
}

void draw_resource_tab(AppSettings &draft) {
    const auto &d = default_settings();
    if (ImGui::BeginTable("##resource_settings", 2,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("项目", ImGuiTableColumnFlags_WidthFixed, 240.0f);
        ImGui::TableSetupColumn("值", ImGuiTableColumnFlags_WidthStretch);
        draw_u64_row("单次读取元素数上限", "res_read_elements", draft.resource.max_read_elements,
                     true, d.resource.max_read_elements, "0 = 不限；仍保留字节与内存安全检查。");
        draw_u64_row("单次读取字节数上限（字节）", "res_read_bytes",
                     draft.resource.max_read_bytes, true, d.resource.max_read_bytes,
                     "0 = 不限");
        draw_u64_row("二维视图列数上限", "res_view_cols", draft.resource.max_view_cols, true, 256,
                     "0 = 不限（默认不限）");
        draw_u64_row("可变长度分配预算（字节）", "res_vlen",
                     draft.resource.max_vlen_alloc_bytes, true, d.resource.max_vlen_alloc_bytes,
                     "Dataset 变长字符串/属性读取分配上限；0 = 不限");
        draw_u64_row("列表预览元素数", "res_list_elements", draft.resource.list_elements, true,
                     d.resource.list_elements);
        draw_u64_row("列表预览读取字节数", "res_list_bytes", draft.resource.list_read_bytes, true,
                     d.resource.list_read_bytes);
        draw_u64_row("列表预览变长分配预算", "res_list_vlen",
                     draft.resource.list_vlen_alloc_bytes, true, d.resource.list_vlen_alloc_bytes);
        draw_u64_row("主视图字符串预览元素数", "res_str_elems",
                     draft.resource.string_preview_elements, false, 0,
                     "必须大于 0（字符串表格默认展示预算）。");
        draw_u64_row("主视图变长字符串预览元素数", "res_vstr_elems",
                     draft.resource.vlen_string_preview_elements, false, 0, "必须大于 0。");
        draw_u64_row("字符串二维预览行数", "res_str_rows", draft.resource.string_preview_rows,
                     false, 0, "必须大于 0。");
        draw_u64_row("字符串二维预览列数", "res_str_cols", draft.resource.string_preview_cols,
                     false, 0, "必须大于 0。");
        draw_u64_row("属性自动预览元素数", "res_attr_p_elems",
                     draft.resource.attr_preview_elements, true, d.resource.attr_preview_elements);
        draw_u64_row("属性自动预览字节数", "res_attr_p_bytes",
                     draft.resource.attr_preview_bytes, true, d.resource.attr_preview_bytes);
        draw_u64_row("属性显式读取元素数", "res_attr_e_elems",
                     draft.resource.attr_explicit_elements, true,
                     d.resource.attr_explicit_elements);
        draw_u64_row("属性显式读取字节数", "res_attr_e_bytes",
                     draft.resource.attr_explicit_bytes, true, d.resource.attr_explicit_bytes);
        draw_u64_row("可变长度属性显式元素数", "res_attr_e_vlen",
                     draft.resource.attr_explicit_vlen_elements, true,
                     d.resource.attr_explicit_vlen_elements);
        draw_u64_row("读取缓存条目数", "res_read_cache_entries",
                     draft.resource.read_cache_entries, true, d.resource.read_cache_entries,
                     "0 = 不限");
        draw_u64_row("读取缓存字节数", "res_read_cache_bytes", draft.resource.read_cache_bytes,
                     true, d.resource.read_cache_bytes, "0 = 不限");
        draw_u64_row("Dataset 视图状态缓存条目数", "res_view_cache",
                     draft.resource.view_state_cache_entries, true,
                     d.resource.view_state_cache_entries, "0 = 不限");
        draw_u64_row("Group 列表缓存条目数", "res_listing_cache",
                     draft.resource.listing_cache_entries, true,
                     d.resource.listing_cache_entries, "0 = 不限");
        draw_u64_row("预览缓存条目数", "res_preview_cache",
                     draft.resource.preview_cache_entries, true,
                     d.resource.preview_cache_entries, "0 = 不限");
        draw_u64_row("属性预览缓存条目数", "res_attr_cache",
                     draft.resource.attribute_preview_cache_entries, true,
                     d.resource.attribute_preview_cache_entries, "0 = 不限");
        draw_u64_row("每帧自动预览对象数", "res_auto_objs",
                     draft.resource.auto_preview_objects_per_frame, true,
                     d.resource.auto_preview_objects_per_frame, "0 = 不限");
        draw_u64_row("每帧自动预览字节数", "res_auto_bytes",
                     draft.resource.auto_preview_bytes_per_frame, true,
                     d.resource.auto_preview_bytes_per_frame, "0 = 不限");
        draw_u64_row("每帧自动属性读取次数", "res_auto_attrs",
                     draft.resource.auto_attribute_reads_per_frame, true,
                     d.resource.auto_attribute_reads_per_frame, "0 = 不限");
        draw_u64_row("每帧自动属性读取字节数", "res_auto_attr_bytes",
                     draft.resource.auto_attribute_bytes_per_frame, true,
                     d.resource.auto_attribute_bytes_per_frame, "0 = 不限");
        draw_u64_row("JSON 格式化最大字节数", "res_json",
                     draft.resource.json_format_max_bytes, true,
                     d.resource.json_format_max_bytes, "0 = 不限");
        ImGui::EndTable();
    }
}

} // namespace

void draw_settings_dialog(app::App &app) {
    const char *popup_id = "设置###settings_dialog";
    if (app.settings_open_requested && !app.settings_open) {
        app.settings_draft = app.settings;
        app.settings_error.clear();
        ImGui::OpenPopup(popup_id);
        app.settings_open = true;
        app.settings_open_requested = false;
    }
    if (!app.settings_open && !ImGui::IsPopupOpen(popup_id)) return;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::clamp(display.x * 0.68f, 620.0f, 920.0f),
                                    std::clamp(display.y * 0.78f, 460.0f, 760.0f)),
                             ImGuiCond_Appearing);
    bool keep_open = true;
    if (!ImGui::BeginPopupModal(popup_id, &keep_open, ImGuiWindowFlags_NoSavedSettings)) {
        app.settings_open = false;
        return;
    }

    text_muted("配置文件：" + (app.settings_path.empty() ? std::string("（不可用）") : app.settings_path));
    ImGui::Spacing();
    bool apply_clicked = false;
    bool cancel_clicked = false;
    bool reset_clicked = false;

    if (ImGui::BeginTabBar("##settings_tabs")) {
        if (ImGui::BeginTabItem("数据展示")) {
            draw_display_tab(app.settings_draft);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("绘图设置")) {
            draw_plot_tab(app.settings_draft);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("资源管理（高级）")) {
            const ImVec2 avail = ImGui::GetContentRegionAvail();
            ImGui::BeginChild("##resource_scroll",
                              ImVec2(avail.x, std::max(120.0f, avail.y - ImGui::GetFrameHeightWithSpacing() * 2.0f)));
            draw_resource_tab(app.settings_draft);
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    if (!app.settings_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, error_color());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(app.settings_error.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    ImGui::Separator();
    if (ImGui::Button("恢复默认值##settings_reset")) reset_clicked = true;
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    if (ImGui::Button("应用##settings_apply")) apply_clicked = true;
    ImGui::SameLine();
    if (ImGui::Button("取消##settings_cancel")) cancel_clicked = true;

    if (reset_clicked) {
        app.settings_draft = default_settings();
        app.settings_error.clear();
    }
    if (cancel_clicked) {
        app.settings_error.clear();
        ImGui::CloseCurrentPopup();
        app.settings_open = false;
    } else if (apply_clicked) {
        std::vector<std::string> warnings;
        AppSettings normalized = normalize_settings(app.settings_draft, &warnings);
        if (!warnings.empty()) {
            app.settings_error = "设置无效：" + join_errors(warnings);
        } else {
            std::string save_error;
            if (app.settings_path.empty()) {
                save_error = "无法确定用户配置目录，设置未保存。";
            } else if (!platform::save_app_settings(app.settings_path, normalized, save_error)) {
                // keep error text
            }
            if (!save_error.empty()) {
                app.settings_error = "保存设置失败：" + save_error;
            } else {
                app.apply_settings_runtime(normalized);
                app.settings_error.clear();
                app.set_status("设置已保存并应用：" + app.settings_path);
                ImGui::CloseCurrentPopup();
                app.settings_open = false;
            }
        }
    }
    if (!keep_open) {
        app.settings_open = false;
        app.settings_error.clear();
    }
    ImGui::EndPopup();
}

} // namespace h5b::browser
