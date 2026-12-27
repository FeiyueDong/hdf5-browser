#pragma once

#include "core/model.hpp"
#include "document/session.hpp"
#include "viewer/settings.hpp"

#include <array>
#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;

namespace h5b::app {

struct AttributeDialogState {
    bool open = false;
    bool open_requested = false;
    bool close_requested = false;
    int session_id = -1;
    std::string object_path;
    std::string attr_name;
    // For variable-length attributes or values over the preview budget, the
    // user explicitly asks to read the content inside the dialog.
    bool explicit_granted = false;
    bool explicit_attempted = false;
    bool explicit_result_ok = false;
    core::DataRead explicit_read;
    std::string explicit_error;
};

struct TextViewState {
    std::string key;
    bool wrap = true;
    bool show_raw_bytes = false;
    bool json_formatted = false;
    bool json_checked = false;
    bool json_valid = false;
    std::string json_formatted_text;
    std::string input_buffer;
    std::string input_buffer_tag;
};

// Text buffers for H03 range inputs. Values are parsed and applied only on
// Enter / "应用" / range navigation actions, never on each keystroke.
struct RangeUiDraft {
    static constexpr size_t kFieldSize = 32;
    std::string key;
    std::string error;
    std::array<char, kFieldSize> start_1d{};
    std::array<char, kFieldSize> row_start{};
    std::array<char, kFieldSize> row_count{};
    std::array<char, kFieldSize> col_start{};
    std::array<char, kFieldSize> col_count{};
    std::vector<std::array<char, kFieldSize>> fixed;
};

// H04-4 Compound record start input and selected detail row draft.
struct CompoundUiDraft {
    static constexpr size_t kFieldSize = RangeUiDraft::kFieldSize;
    std::string key;
    std::string error;
    std::array<char, kFieldSize> start{};
    size_t selected_record = 0;
};

// H04-5 Array record start input and selected detail row draft.
struct ArrayUiDraft {
    static constexpr size_t kFieldSize = RangeUiDraft::kFieldSize;
    std::string key;
    std::string error;
    std::array<char, kFieldSize> start{};
    size_t selected_record = 0;
};

// H04-1 curve controls draft (keyed by session id + dataset path).
struct PlotUiDraft {
    static constexpr size_t kFieldSize = RangeUiDraft::kFieldSize;
    std::string key;
    std::string error;
    std::array<char, kFieldSize> start{};
    std::array<char, kFieldSize> count{};
    std::array<char, kFieldSize> series_start{};
    std::array<char, kFieldSize> series_count{};
    std::vector<std::array<char, kFieldSize>> fixed;
};

// Heatmap color input draft (keyed by session id + dataset path).
struct HeatmapUiDraft {
    static constexpr size_t kFieldSize = 64;
    std::string key;
    std::string error;
    std::array<char, kFieldSize> color_min{};
    std::array<char, kFieldSize> color_max{};
};

// Ephemeral OpenGL texture + ImPlot axis state for the active heatmap view.
struct HeatmapUiState {
    std::string key;
    std::string fit_key;
    unsigned int texture = 0;
    std::string build_error;
    bool fit_pending = true;
    bool has_limits = false;
    double x_min = 0.0;
    double x_max = 1.0;
    double y_min = 0.0;
    double y_max = 1.0;
    bool hover_valid = false;
    double hover_x = 0.0;
    double hover_y = 0.0;
};

// Ephemeral UI state for ImPlot axes/fit and hover readout (not persisted).
struct PlotUiState {
    std::string key;
    bool fit_pending = true;
    bool has_limits = false;
    double x_min = 0.0;
    double x_max = 1.0;
    double y_min = 0.0;
    double y_max = 1.0;
    bool hover_valid = false;
    double hover_x = 0.0;
    double hover_y = 0.0;
};

struct App {
    GLFWwindow *window = nullptr;
    bool nfd_ready = false;
    bool dark_theme = false;
    std::string glsl_version = "#version 130";

    std::vector<std::unique_ptr<doc::FileSession>> sessions;
    int active_index = -1;

    // Layout state.
    float left_width = 270.0f;
    float right_width = 340.0f;
    bool show_tree = true;
    bool show_preview = true;

    // Banner / status messages.
    std::string error_message;
    std::string status_message;

    // Path bar editing state.
    bool path_edit_active = false;
    int path_edit_session_id = -1;
    std::string path_edit_buffer;
    std::string path_edit_error;
    bool path_edit_focus_requested = false;

    // Filter input buffer (synchronized with the active session's filter).
    std::string filter_buffer;
    int filter_buffer_session_id = -1;
    std::string filter_buffer_synced;

    // Runtime global settings (loaded/saved by App).
    viewer::AppSettings settings = viewer::default_settings();
    std::string settings_path;
    std::string settings_load_error;

    // Dialogs.
    bool about_open_requested = false;
    bool about_open = false;
    bool settings_open_requested = false;
    bool settings_open = false;
    viewer::AppSettings settings_draft = viewer::default_settings();
    std::string settings_error;
    AttributeDialogState attribute_dialog;

    // Text view options (reset when the displayed text object changes).
    TextViewState text_state;
    TextViewState table_detail_text_state;
    TextViewState modal_text_state;
    TextViewState modal_detail_text_state;

    // String table element detail selection (per current rendered table).
    int table_selection_session_id = -1;
    std::string table_selection_location;
    std::string table_selection_key;
    size_t table_selection_index = 0;

    // H03 range input draft (keyed by session id + dataset path).
    RangeUiDraft range_draft;

    // H04-4 Compound controls draft (keyed by session id + object path/attr).
    CompoundUiDraft compound_draft;

    // H04-5 Array controls draft (keyed by session id + object path/attr).
    ArrayUiDraft array_draft;

    // H04-1/H04-2 curve controls + ImPlot view state.
    PlotUiDraft plot_draft;
    PlotUiState plot_ui;

    // H04-2 heatmap color inputs, texture and ImPlot view state.
    HeatmapUiDraft heatmap_draft;
    HeatmapUiState heatmap_ui;

    // Drag & drop queue filled by the GLFW callback.
    std::vector<std::string> dropped_paths;

    // Set by the UI when pending automatic previews still need frames.
    bool want_fast_frames = false;

    bool init(const std::vector<std::string> &args);
    int run();

    doc::FileSession *active_session();
    const doc::FileSession *active_session() const;
    doc::FileSession *session_by_id(int id);
    const doc::FileSession *session_by_id(int id) const;

    bool open_paths(const std::vector<std::string> &paths, bool report_summary = true);
    void open_file_dialog();
    void close_tab(int index);
    void activate_tab(int index);
    void activate_next_tab(int delta);

    void report_error(const std::string &message);
    void clear_error();
    void set_status(std::string message);
    void copy_text(const std::string &text, const std::string &what);

    void start_path_edit();
    void cancel_path_edit();
    bool commit_path_edit();

    void request_attribute_dialog(const std::string &object_path, const std::string &attr_name);
    void close_attribute_dialog();

    void request_settings_dialog();
    void apply_settings_runtime(const viewer::AppSettings &new_settings);

    void process_keyboard_shortcuts();
};

} // namespace h5b::app
