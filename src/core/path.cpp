#include "core/path.hpp"

namespace h5b::core {

bool is_hdf5_absolute_path(std::string_view path) { return !path.empty() && path.front() == '/'; }

std::vector<std::string> split_hdf5_path(std::string_view path) {
    std::vector<std::string> parts;
    size_t begin = 0;
    while (begin <= path.size()) {
        size_t end = path.find('/', begin);
        if (end == std::string_view::npos) end = path.size();
        if (end > begin) {
            std::string_view component = path.substr(begin, end - begin);
            if (component != ".") parts.emplace_back(component);
        }
        if (end == path.size()) break;
        begin = end + 1;
    }
    return parts;
}

std::string normalize_hdf5_path(std::string_view path) {
    if (!is_hdf5_absolute_path(path)) return {};
    const auto parts = split_hdf5_path(path);
    if (parts.empty()) return "/";
    std::string result;
    result.reserve(path.size() + 1);
    for (const auto &part : parts) {
        result += '/';
        result += part;
    }
    return result;
}

std::string join_hdf5_path(std::string_view base, std::string_view child) {
    if (child.empty()) return std::string(base);
    if (child.front() == '/') return normalize_hdf5_path(child);
    if (base.empty() || base == "/") return "/" + std::string(child);
    std::string result(base);
    if (result.back() == '/') result.pop_back();
    result += '/';
    result.append(child.data(), child.size());
    return result;
}

std::string hdf5_parent_path(std::string_view path) {
    const std::string normalized = normalize_hdf5_path(path);
    if (normalized.empty() || normalized == "/") return {};
    const auto parts = split_hdf5_path(normalized);
    if (parts.size() <= 1) return "/";
    std::string result;
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        result += '/';
        result += parts[i];
    }
    return result;
}

std::string hdf5_basename(std::string_view path) {
    const std::string normalized = normalize_hdf5_path(path);
    if (normalized.empty() || normalized == "/") return normalized.empty() ? "" : "/";
    const auto pos = normalized.find_last_of('/');
    if (pos == std::string::npos) return normalized;
    return normalized.substr(pos + 1);
}

std::string resolve_soft_target_path(std::string_view base_group_path, std::string_view target) {
    if (target.empty()) return {};
    if (target.front() == '/') return normalize_hdf5_path(target);
    const std::string combined = join_hdf5_path(base_group_path, target);
    return normalize_hdf5_path(combined);
}

} // namespace h5b::core
