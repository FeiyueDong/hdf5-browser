#include "browser/attribute_ui.hpp"

#include "browser/array_ui.hpp"
#include "browser/compound_ui.hpp"
#include "browser/theme.hpp"
#include "browser/value_views.hpp"
#include "browser/widgets.hpp"
#include "viewer/format.hpp"

#include <algorithm>

namespace h5b::browser {
namespace {

const core::AttributeInfo *find_attribute(const core::AttributeList &list,
                                         const std::string &name) {
    for (const auto &attr : list.attributes) {
        if (attr.name == name) return &attr;
    }
    return nullptr;
}

std::string attribute_display_preview(const viewer::ObjectPreview &preview) {
    if (preview.kind == viewer::PreviewKind::Pending) return "…";
    if (preview.kind == viewer::PreviewKind::NeedsExplicit) return "点击查看";
    if (preview.kind == viewer::PreviewKind::Empty) {
        return preview.text.empty() ? "空数据" : preview.text;
    }
    if (preview.text.empty()) return "（空）";
    return preview.text;
}

} // namespace

void draw_attributes_section(app::App &app, doc::FileSession &session,
                             const std::string &object_path, const std::string &owner_label,
                             bool default_open) {
    const doc::AttributeState &state = session.ensure_attributes(object_path);
    if (state.failed) {
        ImGui::PushID(object_path.c_str());
        ImGui::TextColored(error_color(), "%s：无法读取属性：%s", owner_label.c_str(),
                           state.error.c_str());
        ImGui::PopID();
        return;
    }
    if (!state.loaded) return;
    const size_t count = state.list.attributes.size();
    const std::string header = owner_label + "（" + std::to_string(count) + "）###attrs_" +
                               owner_label + "_" + object_path;
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth;
    if (default_open) flags |= ImGuiTreeNodeFlags_DefaultOpen;
    ImGui::PushID(object_path.c_str());
    if (!ImGui::CollapsingHeader(header.c_str(), flags)) {
        ImGui::PopID();
        return;
    }
    if (count == 0) {
        text_muted("无属性");
        ImGui::PopID();
        return;
    }

    const float row_height = ImGui::GetTextLineHeightWithSpacing() + 6.0f;
    const float table_height = std::min(260.0f, ImGui::GetFrameHeight() + row_height * static_cast<float>(std::min<size_t>(count, 7)) + 4.0f);
    if (ImGui::BeginTable("##attributes_table", 4,
                          ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersInnerV |
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                              ImGuiTableFlags_Resizable,
                          ImVec2(0.0f, table_height))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("名称", ImGuiTableColumnFlags_WidthStretch, 0.26f);
        ImGui::TableSetupColumn("类型", ImGuiTableColumnFlags_WidthStretch, 0.22f);
        ImGui::TableSetupColumn("形状", ImGuiTableColumnFlags_WidthStretch, 0.16f);
        ImGui::TableSetupColumn("值预览", ImGuiTableColumnFlags_WidthStretch, 0.36f);
        ImGui::TableHeadersRow();

        for (const auto &attr : state.list.attributes) {
            viewer::ObjectPreview preview = session.attribute_preview(object_path, attr, false);
            if (preview.kind == viewer::PreviewKind::Pending) app.want_fast_frames = true;

            ImGui::TableNextRow();
            ImGui::PushID(attr.name.c_str());
            ImGui::TableNextColumn();
            const float row_start_x = ImGui::GetCursorPosX();
            const bool clicked = ImGui::Selectable(
                "##attr_row", false,
                ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                ImVec2(0.0f, 0.0f));
            if (ImGui::IsItemHovered()) {
                std::string tip = "点击查看属性详情";
                if (!preview.detail.empty()) tip += "\n" + preview.detail;
                wrapped_tooltip(tip);
            }
            if (ImGui::BeginPopupContextItem("attr_ctx")) {
                if (ImGui::MenuItem("查看属性详情")) {
                    app.request_attribute_dialog(object_path, attr.name);
                }
                if (ImGui::MenuItem("复制属性名称")) {
                    app.copy_text(attr.name, "属性名称");
                }
                if (preview.has_full_value) {
                    if (ImGui::MenuItem("复制属性值（完整）")) {
                        app.copy_text(preview.full_value, "属性 " + attr.name + " 的完整值");
                    }
                } else if (preview.has_value_for_copy) {
                    if (ImGui::MenuItem(preview.truncated ? "复制预览值（已截断）"
                                                          : "复制属性值")) {
                        app.copy_text(preview.text,
                                      preview.truncated ? "属性预览值（非完整内容）"
                                                        : "属性 " + attr.name);
                    }
                }
                ImGui::EndPopup();
            }
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::SetCursorPosX(row_start_x);
            text_ellipsized(attr.name, std::max(30.0f, ImGui::GetColumnWidth() - 8.0f));

            ImGui::TableNextColumn();
            text_ellipsized(viewer::type_name_short(attr.type),
                            std::max(30.0f, ImGui::GetColumnWidth() - 8.0f));

            ImGui::TableNextColumn();
            text_ellipsized(core::format_shape_text(attr.space),
                            std::max(30.0f, ImGui::GetColumnWidth() - 8.0f));

            ImGui::TableNextColumn();
            const ImVec4 color = preview.is_error
                                     ? error_color()
                                     : (preview.kind == viewer::PreviewKind::Pending ||
                                                preview.kind == viewer::PreviewKind::NeedsExplicit
                                            ? muted_color()
                                            : ImGui::GetStyleColorVec4(ImGuiCol_Text));
            const std::string shown = attribute_display_preview(preview);
            const float avail = std::max(30.0f, ImGui::GetColumnWidth() - 8.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            const std::string fitted = fit_text_ellipsis(shown, avail);
            ImGui::TextUnformatted(fitted.c_str());
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) {
                std::string tip = attribute_display_preview(preview);
                if (!preview.detail.empty()) tip += "\n" + preview.detail;
                if (preview.truncated) tip += "\n（仅为预览，点击查看完整内容）";
                wrapped_tooltip(tip);
            }
            ImGui::PopID();
            if (clicked) {
                app.request_attribute_dialog(object_path, attr.name);
            }
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    if (ImGui::SmallButton("刷新属性列表##attr_refresh")) {
        std::string error;
        if (session.refresh_attributes(object_path, error)) {
            app.set_status("已刷新属性：" + object_path);
        } else {
            app.report_error("刷新属性失败：" + error);
        }
    }
    if (ImGui::IsItemHovered()) {
        wrapped_tooltip("仅重新读取该对象的属性元数据和属性值预览缓存；不影响其他对象缓存。", 360.0f);
    }
    ImGui::PopID();
}

void draw_attribute_dialog(app::App &app) {
    auto &dialog = app.attribute_dialog;
    const char *popup_title = "属性详情###attribute_dialog";
    if (dialog.open_requested) {
        ImGui::OpenPopup(popup_title);
        dialog.open_requested = false;
        dialog.open = true;
    }
    if (!ImGui::IsPopupOpen(popup_title, ImGuiPopupFlags_None)) {
        dialog.open = false;
        return;
    }

    const ImGuiIO &io = ImGui::GetIO();
    const ImVec2 display = io.DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::clamp(display.x * 0.72f, 620.0f, 980.0f),
                                    std::clamp(display.y * 0.76f, 480.0f, 820.0f)),
                             ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(520.0f, 380.0f),
                                        ImVec2(display.x * 0.94f, display.y * 0.90f));
    bool keep_open = true;
    if (!ImGui::BeginPopupModal(popup_title, &keep_open,
                                ImGuiWindowFlags_NoSavedSettings)) {
        return;
    }

    auto close_dialog = [&]() {
        app.close_attribute_dialog();
        ImGui::CloseCurrentPopup();
    };
    if (!keep_open || dialog.close_requested || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        close_dialog();
        ImGui::EndPopup();
        return;
    }

    doc::FileSession *session = app.session_by_id(dialog.session_id);
    if (!session) {
        draw_state_box("##attr_no_session", "无法显示", "所属文件会话已关闭。", error_color());
        if (ImGui::Button("关闭")) close_dialog();
        ImGui::EndPopup();
        return;
    }
    const doc::AttributeState &state = session->ensure_attributes(dialog.object_path);
    if (state.failed) {
        draw_state_box("##attr_failed", "无法读取属性", state.error, error_color());
        if (ImGui::Button("关闭")) close_dialog();
        ImGui::EndPopup();
        return;
    }
    const core::AttributeInfo *attr = find_attribute(state.list, dialog.attr_name);
    if (!attr) {
        draw_state_box("##attr_missing", "属性不存在",
                       "属性 '" + dialog.attr_name + "' 已不在对象 " + dialog.object_path + " 上。",
                       error_color());
        if (ImGui::Button("关闭")) close_dialog();
        ImGui::EndPopup();
        return;
    }

    const std::string attr_view_key =
        "s" + std::to_string(session->id()) + "|attr|" + dialog.object_path + "|" + attr->name;

    // Title area.
    ImGui::TextColored(accent_color(), "属性：%s", attr->name.c_str());
    ImGui::SameLine();
    badge(viewer::object_kind_label(state.list.owner_kind).c_str(), accent_color());
    ImGui::SameLine();
    if (ImGui::SmallButton("复制属性名")) {
        app.copy_text(attr->name, "属性名称");
    }

    // Metadata section (scrollable, bounded height).
    const float meta_height = std::clamp(ImGui::GetContentRegionAvail().y * 0.36f, 120.0f, 260.0f);
    ImGui::BeginChild("##attr_meta", ImVec2(0.0f, meta_height), ImGuiChildFlags_Borders);
    std::vector<std::pair<std::string, std::string>> rows;
    rows.emplace_back("所属对象", dialog.object_path);
    rows.emplace_back("所属类别", viewer::object_kind_label(state.list.owner_kind));
    rows.emplace_back("属性类型", viewer::type_name_short(attr->type));
    rows.emplace_back("形状", core::format_shape_text(attr->space));
    rows.emplace_back("元素数量", attr->space.count_overflow
                                      ? "溢出"
                                      : viewer::format_count(attr->space.element_count));
    if (attr->logical_size_known) {
        rows.emplace_back("逻辑大小", viewer::format_byte_size(attr->logical_size_bytes) + "（" +
                                          viewer::format_count(attr->logical_size_bytes) +
                                          " 字节）");
    } else {
        rows.emplace_back("逻辑大小", "未知（可变长度或无法计算）");
    }
    if (attr->storage_size_known) {
        rows.emplace_back("属性存储大小", viewer::format_byte_size(attr->storage_size_bytes) + "（" +
                                               viewer::format_count(attr->storage_size_bytes) +
                                               " 字节）");
    }
    draw_key_value_rows(rows);
    if (ImGui::TreeNode("数据类型详情")) {
        draw_type_info(attr->type);
        ImGui::TreePop();
    }
    ImGui::EndChild();

    // Content section.
    ImGui::Spacing();
    ImGui::TextColored(accent_color(), "属性内容");
    ImGui::Separator();

    const bool is_compound = attr->type.type_class == core::TypeClass::Compound;
    const bool is_array = attr->type.type_class == core::TypeClass::Array;
    const viewer::ContentPlan base_plan =
        (is_compound || is_array) ? viewer::ContentPlan{}
                                  : viewer::plan_attribute_content(*attr, true, false);
    const bool vlen_needs_explicit =
        !is_compound && !is_array && base_plan.pre_state == core::ReadState::NeedsExplicit &&
        base_plan.requires_explicit && !dialog.explicit_granted;
    if (vlen_needs_explicit) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(base_plan.note.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::TextUnformatted(
            "H5Aread 不支持局部读取，也无法为其设置内存分配限制；读取前请确认属性大小可信。");
        if (ImGui::Button("读取内容（显式请求）")) {
            dialog.explicit_granted = true;
            dialog.explicit_attempted = true;
            dialog.explicit_error.clear();
        }
        ImGui::Separator();
    }

    const float footer_height = ImGui::GetFrameHeightWithSpacing() + 8.0f;
    const float content_height = std::max(80.0f, ImGui::GetContentRegionAvail().y - footer_height);
    ImGui::BeginChild("##attr_content", ImVec2(0.0f, content_height), ImGuiChildFlags_Borders);
    if (is_compound) {
        draw_compound_attribute_content(app, *session, dialog, *attr);
    } else if (is_array) {
        draw_array_attribute_content(app, *session, dialog, *attr);
    } else if (vlen_needs_explicit) {
        draw_info_box("##attr_not_read", "该可变长度属性尚未读取；点击上方“读取内容（显式请求）”后加载。");
    } else {
        const viewer::ContentPlan plan =
            viewer::plan_attribute_content(*attr, true, dialog.explicit_granted);
        if (plan.pre_state != core::ReadState::Success || !plan.read_allowed) {
            draw_planned_content(app, *session, ContentViewIds{attr_view_key, dialog.object_path, attr->name, "属性 " + attr->name},
                                 attr->type, attr->space, plan, false, core::DataRead{}, "",
                                 app.modal_text_state, app.modal_detail_text_state);
        } else {
            const doc::ReadCacheEntry &cached =
                session->read_attribute_cached(dialog.object_path, attr->name, plan.limits);
            core::DataRead read = cached.result_ok ? cached.read : core::DataRead{};
            const std::string read_error = cached.result_ok ? std::string() : cached.error;
            if (!cached.result_ok && dialog.explicit_granted) {
                dialog.explicit_result_ok = false;
                dialog.explicit_error = cached.error;
            } else if (dialog.explicit_granted) {
                dialog.explicit_result_ok = cached.result_ok;
                dialog.explicit_error.clear();
            }
            draw_planned_content(app, *session, ContentViewIds{attr_view_key, dialog.object_path, attr->name, "属性 " + attr->name},
                                 attr->type, attr->space, plan, true, read, read_error,
                                 app.modal_text_state, app.modal_detail_text_state);
        }
    }
    ImGui::EndChild();

    if (ImGui::Button("关闭")) close_dialog();
    ImGui::SameLine();
    ImGui::TextColored(muted_color(), "Esc 也可关闭");
    ImGui::EndPopup();
}

} // namespace h5b::browser
