#include "browser/widgets.hpp"

#include "browser/theme.hpp"
#include "viewer/format.hpp"
#include "viewer/text.hpp"

#include <algorithm>

namespace h5b::browser {

ColumnPage draw_column_page(uint64_t count, uint64_t offset) {
    constexpr uint64_t page_size = 256;
    if (count <= page_size) return {0, count};
    auto *storage = ImGui::GetStateStorage();
    const auto key = ImGui::GetID("##column_page");
    const uint64_t last = (count - 1) / page_size;
    uint64_t page = std::min<uint64_t>(storage->GetInt(key), last);
    ImGui::BeginDisabled(page == 0);
    if (ImGui::SmallButton("上一组列")) --page;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(page == last);
    if (ImGui::SmallButton("下一组列")) ++page;
    ImGui::EndDisabled();
    storage->SetInt(key, static_cast<int>(page));
    const uint64_t first = page * page_size;
    const uint64_t end = first + std::min(page_size, count - first);
    ImGui::SameLine();
    text_muted("列 " + std::to_string(offset + first) + "–" +
               std::to_string(offset + end - 1) + " / 共 " + viewer::format_count(count) + " 列");
    wrapped_tooltip("列分组仅影响显示，复制表格时包含已读范围的所有列。");
    return {first, end};
}

void badge(const char *label, const ImVec4 &color) {
    if (!label || !*label) return;
    const ImVec2 text_size = ImGui::CalcTextSize(label);
    const ImVec2 padding(6.0f, 2.0f);
    const ImVec2 size(text_size.x + padding.x * 2.0f, text_size.y + padding.y * 2.0f);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const ImU32 bg = ImGui::ColorConvertFloat4ToU32(
        ImVec4(color.x, color.y, color.z, 0.16f));
    const ImU32 border = ImGui::ColorConvertFloat4ToU32(
        ImVec4(color.x, color.y, color.z, 0.50f));
    const ImU32 fg = ImGui::ColorConvertFloat4ToU32(color);
    draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), bg, 3.0f);
    draw->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), border, 3.0f, 0, 1.0f);
    draw->AddText(ImVec2(pos.x + padding.x, pos.y + padding.y), fg, label);
    ImGui::Dummy(size);
}

std::string object_kind_badge_label(core::ObjectKind kind, bool cycle, bool resolved,
                                    core::LinkKind link_kind) {
    if (cycle) return "循环引用";
    if (!resolved) {
        switch (link_kind) {
            case core::LinkKind::External: return "外部链接";
            case core::LinkKind::Soft: return "无效软链接";
            case core::LinkKind::UserDefined: return "用户定义链接";
            default: return "未解析链接";
        }
    }
    switch (kind) {
        case core::ObjectKind::Group: return "组";
        case core::ObjectKind::Dataset: return "数据集";
        case core::ObjectKind::NamedDatatype: return "命名类型";
        case core::ObjectKind::Other: return "其他";
        case core::ObjectKind::Unresolved: return "未解析";
    }
    return "未知";
}

ImVec4 object_kind_color(core::ObjectKind kind, bool resolved, bool cycle) {
    if (cycle) return warning_color();
    if (!resolved) return error_color();
    switch (kind) {
        case core::ObjectKind::Group: return is_dark_theme() ? ImVec4(0.94f, 0.72f, 0.32f, 1.0f)
                                                             : ImVec4(0.66f, 0.44f, 0.05f, 1.0f);
        case core::ObjectKind::Dataset: return accent_color();
        case core::ObjectKind::NamedDatatype:
            return is_dark_theme() ? ImVec4(0.72f, 0.56f, 0.94f, 1.0f)
                                   : ImVec4(0.43f, 0.26f, 0.72f, 1.0f);
        default: return muted_color();
    }
}

void kind_badge(core::ObjectKind kind, bool cycle, bool resolved) {
    const std::string label = object_kind_badge_label(kind, cycle, resolved, core::LinkKind::Hard);
    badge(label.c_str(), object_kind_color(kind, resolved, cycle));
}

void text_muted(std::string_view text) {
    const ImVec4 color = muted_color();
    ImGui::TextColored(color, "%.*s", static_cast<int>(text.size()), text.data());
}

void text_wrapped(std::string_view text, float wrap_width) {
    ImGui::PushTextWrapPos(wrap_width <= 0.0f ? 0.0f : ImGui::GetCursorPosX() + wrap_width);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopTextWrapPos();
}

void wrapped_tooltip(const std::string &text, float wrap_width) {
    if (text.empty()) return;
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayNormal)) return;
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(wrap_width);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

void help_marker(const std::string &text) {
    ImGui::SameLine();
    text_muted("(?)");
    wrapped_tooltip(text);
}

bool copy_button(app::App &app, const char *label, const std::string &text,
                 const std::string &what, const char *tooltip) {
    const bool pressed = ImGui::Button(label);
    if (pressed) app.copy_text(text, what);
    if (tooltip && *tooltip) wrapped_tooltip(tooltip);
    return pressed;
}

std::string fit_text_ellipsis(const std::string &text, float max_width) {
    if (max_width <= 0.0f || text.empty()) return text;
    if (ImGui::CalcTextSize(text.c_str()).x <= max_width) return text;
    const std::string ellipsis = "…";
    const float ellipsis_width = ImGui::CalcTextSize(ellipsis.c_str()).x;
    const size_t total = viewer::utf8_codepoint_count(text);
    size_t low = 0;
    size_t high = total;
    std::string best;
    while (low <= high) {
        const size_t mid = low + (high - low) / 2;
        const auto truncated = viewer::utf8_truncate_codepoints(text, mid);
        const std::string candidate = truncated.text + ellipsis;
        if (ImGui::CalcTextSize(candidate.c_str()).x <= max_width) {
            best = candidate;
            low = mid + 1;
        } else {
            if (mid == 0) break;
            high = mid - 1;
        }
    }
    if (best.empty()) {
        if (ellipsis_width <= max_width) return ellipsis;
        return {};
    }
    return best;
}

void text_ellipsized(std::string_view text, float max_width) {
    const std::string fitted = fit_text_ellipsis(viewer::single_line_text(text), max_width);
    ImGui::TextUnformatted(fitted.c_str());
}

std::string format_time_note(uint64_t count) { return viewer::format_count(count); }

} // namespace h5b::browser
