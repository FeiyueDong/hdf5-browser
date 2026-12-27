#include "platform/settings_file.hpp"

#include "platform/path.hpp"

#include <charconv>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <vector>

namespace h5b::platform {
namespace {

constexpr int kSettingsVersion = 1;

std::string trim(const std::string &text) {
    size_t begin = 0;
    while (begin < text.size() &&
           (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' ||
            text[begin] == '\n')) {
        ++begin;
    }
    size_t end = text.size();
    while (end > begin &&
           (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' ||
            text[end - 1] == '\n')) {
        --end;
    }
    return text.substr(begin, end - begin);
}

bool parse_u64(const std::string &text, uint64_t &out) {
    if (text.empty()) return false;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
    }
    uint64_t value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, 10);
    if (result.ec != std::errc() || result.ptr != text.data() + text.size()) return false;
    out = value;
    return true;
}

struct SettingRef {
    const char *name;
    uint64_t value;
};

std::vector<SettingRef> flatten(const viewer::AppSettings &s) {
    return {
        {"display.page_1d_default_elements", s.display.page_1d_default_elements},
        {"display.matrix_default_rows", s.display.matrix_default_rows},
        {"display.matrix_default_cols", s.display.matrix_default_cols},
        {"display.plot_local_default_count", s.display.plot_local_default_count},
        {"display.list_text_chars", s.display.list_text_chars},
        {"display.list_array_string_chars", s.display.list_array_string_chars},
        {"plot.max_raw_points", s.plot.max_raw_points},
        {"plot.minmax_target_points", s.plot.minmax_target_points},
        {"plot.max_curves", s.plot.max_curves},
        {"plot.max_total_points", s.plot.max_total_points},
        {"plot.plot_cache_entries", s.plot.plot_cache_entries},
        {"plot.plot_cache_bytes", s.plot.plot_cache_bytes},
        {"plot.heatmap_max_rows", s.plot.heatmap_max_rows},
        {"plot.heatmap_max_cols", s.plot.heatmap_max_cols},
        {"resource.max_read_elements", s.resource.max_read_elements},
        {"resource.max_read_bytes", s.resource.max_read_bytes},
        {"resource.max_view_cols", s.resource.max_view_cols},
        {"resource.max_vlen_alloc_bytes", s.resource.max_vlen_alloc_bytes},
        {"resource.list_elements", s.resource.list_elements},
        {"resource.list_read_bytes", s.resource.list_read_bytes},
        {"resource.list_vlen_alloc_bytes", s.resource.list_vlen_alloc_bytes},
        {"resource.string_preview_elements", s.resource.string_preview_elements},
        {"resource.vlen_string_preview_elements", s.resource.vlen_string_preview_elements},
        {"resource.string_preview_rows", s.resource.string_preview_rows},
        {"resource.string_preview_cols", s.resource.string_preview_cols},
        {"resource.attr_preview_elements", s.resource.attr_preview_elements},
        {"resource.attr_preview_bytes", s.resource.attr_preview_bytes},
        {"resource.attr_explicit_elements", s.resource.attr_explicit_elements},
        {"resource.attr_explicit_bytes", s.resource.attr_explicit_bytes},
        {"resource.attr_explicit_vlen_elements", s.resource.attr_explicit_vlen_elements},
        {"resource.read_cache_entries", s.resource.read_cache_entries},
        {"resource.read_cache_bytes", s.resource.read_cache_bytes},
        {"resource.view_state_cache_entries", s.resource.view_state_cache_entries},
        {"resource.listing_cache_entries", s.resource.listing_cache_entries},
        {"resource.preview_cache_entries", s.resource.preview_cache_entries},
        {"resource.attribute_preview_cache_entries",
         s.resource.attribute_preview_cache_entries},
        {"resource.auto_preview_objects_per_frame",
         s.resource.auto_preview_objects_per_frame},
        {"resource.auto_preview_bytes_per_frame", s.resource.auto_preview_bytes_per_frame},
        {"resource.auto_attribute_reads_per_frame",
         s.resource.auto_attribute_reads_per_frame},
        {"resource.auto_attribute_bytes_per_frame",
         s.resource.auto_attribute_bytes_per_frame},
        {"resource.json_format_max_bytes", s.resource.json_format_max_bytes},
    };
}

bool assign_field(viewer::AppSettings &s, const std::string &key, uint64_t value) {
    if (key == "display.page_1d_default_elements") s.display.page_1d_default_elements = value;
    else if (key == "display.matrix_default_rows") s.display.matrix_default_rows = value;
    else if (key == "display.matrix_default_cols") s.display.matrix_default_cols = value;
    else if (key == "display.plot_local_default_count") s.display.plot_local_default_count = value;
    else if (key == "display.list_text_chars") s.display.list_text_chars = value;
    else if (key == "display.list_array_string_chars") s.display.list_array_string_chars = value;
    else if (key == "plot.max_raw_points") s.plot.max_raw_points = value;
    else if (key == "plot.minmax_target_points") s.plot.minmax_target_points = value;
    else if (key == "plot.max_curves") s.plot.max_curves = value;
    else if (key == "plot.max_total_points") s.plot.max_total_points = value;
    else if (key == "plot.plot_cache_entries") s.plot.plot_cache_entries = value;
    else if (key == "plot.plot_cache_bytes") s.plot.plot_cache_bytes = value;
    else if (key == "plot.heatmap_max_rows") s.plot.heatmap_max_rows = value;
    else if (key == "plot.heatmap_max_cols") s.plot.heatmap_max_cols = value;
    else if (key == "resource.max_read_elements") s.resource.max_read_elements = value;
    else if (key == "resource.max_read_bytes") s.resource.max_read_bytes = value;
    else if (key == "resource.max_view_cols") s.resource.max_view_cols = value;
    else if (key == "resource.max_vlen_alloc_bytes") s.resource.max_vlen_alloc_bytes = value;
    else if (key == "resource.list_elements") s.resource.list_elements = value;
    else if (key == "resource.list_read_bytes") s.resource.list_read_bytes = value;
    else if (key == "resource.list_vlen_alloc_bytes") s.resource.list_vlen_alloc_bytes = value;
    else if (key == "resource.string_preview_elements") s.resource.string_preview_elements = value;
    else if (key == "resource.vlen_string_preview_elements")
        s.resource.vlen_string_preview_elements = value;
    else if (key == "resource.string_preview_rows") s.resource.string_preview_rows = value;
    else if (key == "resource.string_preview_cols") s.resource.string_preview_cols = value;
    else if (key == "resource.attr_preview_elements") s.resource.attr_preview_elements = value;
    else if (key == "resource.attr_preview_bytes") s.resource.attr_preview_bytes = value;
    else if (key == "resource.attr_explicit_elements") s.resource.attr_explicit_elements = value;
    else if (key == "resource.attr_explicit_bytes") s.resource.attr_explicit_bytes = value;
    else if (key == "resource.attr_explicit_vlen_elements")
        s.resource.attr_explicit_vlen_elements = value;
    else if (key == "resource.read_cache_entries") s.resource.read_cache_entries = value;
    else if (key == "resource.read_cache_bytes") s.resource.read_cache_bytes = value;
    else if (key == "resource.view_state_cache_entries") s.resource.view_state_cache_entries = value;
    else if (key == "resource.listing_cache_entries") s.resource.listing_cache_entries = value;
    else if (key == "resource.preview_cache_entries") s.resource.preview_cache_entries = value;
    else if (key == "resource.attribute_preview_cache_entries")
        s.resource.attribute_preview_cache_entries = value;
    else if (key == "resource.auto_preview_objects_per_frame")
        s.resource.auto_preview_objects_per_frame = value;
    else if (key == "resource.auto_preview_bytes_per_frame")
        s.resource.auto_preview_bytes_per_frame = value;
    else if (key == "resource.auto_attribute_reads_per_frame")
        s.resource.auto_attribute_reads_per_frame = value;
    else if (key == "resource.auto_attribute_bytes_per_frame")
        s.resource.auto_attribute_bytes_per_frame = value;
    else if (key == "resource.json_format_max_bytes") s.resource.json_format_max_bytes = value;
    else return false;
    return true;
}

} // namespace

SettingsLoadResult load_app_settings(const std::string &utf8_path) {
    SettingsLoadResult result;
    result.settings = viewer::default_settings();
    if (utf8_path.empty()) {
        result.ok = false;
        result.error = "配置文件路径为空";
        return result;
    }
    std::error_code ec;
    const auto path = path_from_utf8(utf8_path);
    if (!std::filesystem::exists(path, ec)) {
        result.file_found = false;
        result.ok = true;
        return result;
    }
    result.file_found = true;
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        result.ok = false;
        result.error = "无法读取配置文件：" + utf8_path;
        return result;
    }
    viewer::AppSettings loaded = viewer::default_settings();
    std::vector<std::string> errors;
    std::string line;
    int line_no = 0;
    bool version_seen = false;
    bool version_bad = false;
    while (std::getline(in, line)) {
        ++line_no;
        std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') continue;
        const size_t eq = trimmed.find('=');
        if (eq == std::string::npos) {
            errors.push_back("第 " + std::to_string(line_no) + " 行缺少 '='");
            continue;
        }
        const std::string key = trim(trimmed.substr(0, eq));
        const std::string value_text = trim(trimmed.substr(eq + 1));
        bool known_key = (key == "version");
        if (!known_key) {
            for (const auto &field : flatten(loaded)) {
                if (key == field.name) {
                    known_key = true;
                    break;
                }
            }
        }
        if (!known_key) {
            // Unknown keys (including non-numeric future settings) are ignored
            // for forward compatibility without failing the whole file.
            continue;
        }
        uint64_t value = 0;
        if (!parse_u64(value_text, value)) {
            errors.push_back("第 " + std::to_string(line_no) + " 行数值无效：" + key);
            continue;
        }
        if (key == "version") {
            version_seen = true;
            if (value != static_cast<uint64_t>(kSettingsVersion)) {
                version_bad = true;
                errors.push_back("不支持的配置版本 " + std::to_string(value) +
                                 "（期望 " + std::to_string(kSettingsVersion) + "）");
            }
            continue;
        }
        if (!assign_field(loaded, key, value)) continue;
    }
    (void)version_seen;
    if (version_bad) {
        result.settings = viewer::default_settings();
        result.ok = false;
        result.error.clear();
        for (size_t i = 0; i < errors.size(); ++i) {
            if (i) result.error += "；";
            result.error += errors[i];
        }
        return result;
    }
    std::vector<std::string> warnings;
    viewer::AppSettings normalized = viewer::normalize_settings(loaded, &warnings);
    for (auto &warning : warnings) errors.push_back(std::move(warning));
    result.settings = normalized;
    if (!errors.empty()) {
        result.ok = false;
        for (size_t i = 0; i < errors.size(); ++i) {
            if (i) result.error += "；";
            result.error += errors[i];
        }
    }
    return result;
}

bool save_app_settings(const std::string &utf8_path, const viewer::AppSettings &settings,
                       std::string &error) {
    error.clear();
    if (utf8_path.empty()) {
        error = "配置文件路径为空";
        return false;
    }
    const auto path = path_from_utf8(utf8_path);
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            error = "无法创建配置目录：" + ec.message();
            return false;
        }
    }
    const viewer::AppSettings normalized = viewer::normalize_settings(settings);
    const auto tmp_path = path_from_utf8(utf8_path + ".tmp");
    {
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "无法写入配置文件：" + utf8_path;
            return false;
        }
        out << "# HDF5 Browser settings\n";
        out << "version=" << kSettingsVersion << '\n';
        for (const auto &field : flatten(normalized)) {
            out << field.name << '=' << field.value << '\n';
        }
        out.flush();
        if (!out) {
            error = "写入配置文件失败：" + utf8_path;
            return false;
        }
    }
    std::filesystem::rename(tmp_path, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(tmp_path, path, ec);
        if (ec) {
            std::filesystem::remove(tmp_path, ec);
            error = "无法替换配置文件：" + ec.message();
            return false;
        }
    }
    return true;
}

} // namespace h5b::platform
