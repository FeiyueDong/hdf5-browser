#include "viewer/settings.hpp"

namespace h5b::viewer {
namespace {

void fix_positive(uint64_t &value, uint64_t fallback, const char *name,
                  std::vector<std::string> *warnings) {
    if (value != 0) return;
    if (warnings) warnings->push_back(std::string(name) + " 必须大于 0，已恢复默认值 " +
                                      std::to_string(fallback));
    value = fallback;
}

void append_u64(std::string &out, const char *name, uint64_t value) {
    out += name;
    out += '=';
    out += std::to_string(value);
    out += ';';
}

} // namespace

const AppSettings &default_settings() {
    static const AppSettings defaults = [] {
        AppSettings value;
        // Defaults are already valid; normalize defensively without warnings.
        return normalize_settings(value, nullptr);
    }();
    return defaults;
}

AppSettings normalize_settings(const AppSettings &input, std::vector<std::string> *warnings) {
    AppSettings s = input;
    const AppSettings d;

    fix_positive(s.display.page_1d_default_elements, d.display.page_1d_default_elements,
                 "一维默认分页大小", warnings);
    fix_positive(s.display.matrix_default_rows, d.display.matrix_default_rows,
                 "二维默认行数", warnings);
    fix_positive(s.display.matrix_default_cols, d.display.matrix_default_cols,
                 "二维默认列数", warnings);
    fix_positive(s.display.plot_local_default_count, d.display.plot_local_default_count,
                 "曲线局部默认点数", warnings);
    fix_positive(s.display.list_text_chars, d.display.list_text_chars, "预览文本字符数", warnings);
    fix_positive(s.display.list_array_string_chars, d.display.list_array_string_chars,
                 "预览数组字符串字符数", warnings);

    if (s.plot.minmax_target_points == 1) {
        if (warnings) warnings->push_back("Min-Max 目标点数不能为 1，已恢复默认值 20000");
        s.plot.minmax_target_points = d.plot.minmax_target_points;
    }

    fix_positive(s.resource.string_preview_elements, d.resource.string_preview_elements,
                 "字符串预览元素数", warnings);
    fix_positive(s.resource.vlen_string_preview_elements,
                 d.resource.vlen_string_preview_elements, "变长字符串预览元素数", warnings);
    fix_positive(s.resource.string_preview_rows, d.resource.string_preview_rows,
                 "字符串预览行数", warnings);
    fix_positive(s.resource.string_preview_cols, d.resource.string_preview_cols,
                 "字符串预览列数", warnings);
    return s;
}

std::string settings_signature(const AppSettings &s) {
    std::string out;
    out.reserve(1024);
    append_u64(out, "d.page", s.display.page_1d_default_elements);
    append_u64(out, "d.mrows", s.display.matrix_default_rows);
    append_u64(out, "d.mcols", s.display.matrix_default_cols);
    append_u64(out, "d.plotlocal", s.display.plot_local_default_count);
    append_u64(out, "d.ltext", s.display.list_text_chars);
    append_u64(out, "d.larrtext", s.display.list_array_string_chars);
    append_u64(out, "p.raw", s.plot.max_raw_points);
    append_u64(out, "p.mmtarget", s.plot.minmax_target_points);
    append_u64(out, "p.curves", s.plot.max_curves);
    append_u64(out, "p.total", s.plot.max_total_points);
    append_u64(out, "p.cache_entries", s.plot.plot_cache_entries);
    append_u64(out, "p.cache_bytes", s.plot.plot_cache_bytes);
    append_u64(out, "p.hm_rows", s.plot.heatmap_max_rows);
    append_u64(out, "p.hm_cols", s.plot.heatmap_max_cols);
    append_u64(out, "r.read_elems", s.resource.max_read_elements);
    append_u64(out, "r.read_bytes", s.resource.max_read_bytes);
    append_u64(out, "r.view_cols", s.resource.max_view_cols);
    append_u64(out, "r.vlen", s.resource.max_vlen_alloc_bytes);
    append_u64(out, "r.list_elems", s.resource.list_elements);
    append_u64(out, "r.list_bytes", s.resource.list_read_bytes);
    append_u64(out, "r.list_vlen", s.resource.list_vlen_alloc_bytes);
    append_u64(out, "r.str_elems", s.resource.string_preview_elements);
    append_u64(out, "r.str_vlen", s.resource.vlen_string_preview_elements);
    append_u64(out, "r.str_rows", s.resource.string_preview_rows);
    append_u64(out, "r.str_cols", s.resource.string_preview_cols);
    append_u64(out, "r.attr_p_elems", s.resource.attr_preview_elements);
    append_u64(out, "r.attr_p_bytes", s.resource.attr_preview_bytes);
    append_u64(out, "r.attr_e_elems", s.resource.attr_explicit_elements);
    append_u64(out, "r.attr_e_bytes", s.resource.attr_explicit_bytes);
    append_u64(out, "r.attr_e_vlen", s.resource.attr_explicit_vlen_elements);
    append_u64(out, "r.cache_elems", s.resource.read_cache_entries);
    append_u64(out, "r.cache_bytes", s.resource.read_cache_bytes);
    append_u64(out, "r.view_cache", s.resource.view_state_cache_entries);
    append_u64(out, "r.list_cache", s.resource.listing_cache_entries);
    append_u64(out, "r.prev_cache", s.resource.preview_cache_entries);
    append_u64(out, "r.aprev_cache", s.resource.attribute_preview_cache_entries);
    append_u64(out, "r.auto_objs", s.resource.auto_preview_objects_per_frame);
    append_u64(out, "r.auto_bytes", s.resource.auto_preview_bytes_per_frame);
    append_u64(out, "r.auto_attrs", s.resource.auto_attribute_reads_per_frame);
    append_u64(out, "r.auto_attr_bytes", s.resource.auto_attribute_bytes_per_frame);
    append_u64(out, "r.json", s.resource.json_format_max_bytes);
    return out;
}

} // namespace h5b::viewer
