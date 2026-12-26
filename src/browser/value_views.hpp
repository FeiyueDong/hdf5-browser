#pragma once

#include "app/app.hpp"
#include "core/model.hpp"
#include "viewer/content.hpp"

#include <imgui.h>

#include <string>
#include <utility>
#include <vector>

namespace h5b::browser {

struct ContentViewIds {
    std::string key;         // unique per displayed object / selection for UI state
    std::string object_path; // HDF5 path of the object owning the value
    std::string attr_name;   // empty for Dataset values
    std::string copy_context;
};

void draw_state_box(const char *id, const char *label, const std::string &message,
                    const ImVec4 &color);
void draw_info_box(const char *id, const std::string &message);
void draw_empty_state(const char *id, const std::string &message);
void draw_key_value_rows(const std::vector<std::pair<std::string, std::string>> &rows);
void draw_type_info(const core::TypeInfo &type, int depth = 0);
void draw_section_header(const char *title);

void draw_planned_content(app::App &app, doc::FileSession &session, const ContentViewIds &ids,
                          const core::TypeInfo &type, const core::SpaceInfo &space,
                          const viewer::ContentPlan &plan, bool read_attempted,
                          const core::DataRead &read, const std::string &read_error,
                          app::TextViewState &text_state, app::TextViewState &detail_text_state);

void draw_dataset_metadata(
    const core::DatasetInfo &info,
    const std::vector<std::pair<std::string, std::string>> &extra_rows = {});
void draw_dataset_property_content(
    const doc::DatasetViewState &view,
    const std::vector<std::pair<std::string, std::string>> &extra_rows = {});
void draw_named_type_property_content(const core::ObjectDescription &desc);

} // namespace h5b::browser
