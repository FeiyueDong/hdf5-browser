#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace h5b::platform {

// Internal string convention is UTF-8.
std::string path_to_utf8(const std::filesystem::path &path);
std::filesystem::path path_from_utf8(std::string_view utf8);

// Absolute, normalized path used to deduplicate already-open file tabs.
std::string canonical_file_path(const std::string &utf8_path);

// Converts a UTF-8 file path into the byte encoding expected by HDF5's file
// APIs on this platform. On POSIX this is just the UTF-8 bytes. On Windows,
// HDF5's standard file driver ultimately calls the narrow C runtime (ANSI code
// page), so the path is converted wide -> ACP. Returns an empty string and
// fills `error` if the path cannot be represented.
std::string hdf5_file_path(const std::string &utf8_path, std::string *error);

// Returns command line arguments as UTF-8 (including argv[0]).
std::vector<std::string> command_line_arguments_utf8(int argc, char **argv);

} // namespace h5b::platform
