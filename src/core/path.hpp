#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace h5b::core {

bool is_hdf5_absolute_path(std::string_view path);

// Normalizes an absolute HDF5 path: collapses duplicate slashes, drops "."
// segments and keeps the root as "/". Returns an empty string if the input is
// not an absolute path (does not start with '/').
std::string normalize_hdf5_path(std::string_view path);

// Splits a normalized (or raw) HDF5 path into link-name components.
std::vector<std::string> split_hdf5_path(std::string_view path);

// Joins a base path and one link name ("/" + "a" -> "/a").
std::string join_hdf5_path(std::string_view base, std::string_view child);

// Parent path of an absolute path. Returns an empty string for "/".
std::string hdf5_parent_path(std::string_view path);

// Final component name; "/" returns "/".
std::string hdf5_basename(std::string_view path);

// Resolves a soft-link target relative to the group containing the link.
std::string resolve_soft_target_path(std::string_view base_group_path, std::string_view target);

} // namespace h5b::core
