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

// Produces candidate file path byte strings for HDF5's C file APIs, in
// preference order. On POSIX the only candidate is the UTF-8 path itself.
// On Windows the UTF-8 path is preferred; if the current HDF5 build's file
// driver requires the ANSI code page, an exact (lossless, round-trip verified)
// ANSI conversion is offered as a secondary candidate. Lossy conversions are
// never silently used. Returns false and fills `error` if the input is empty
// or cannot be represented as UTF-8/UTF-16.
bool hdf5_file_path_candidates(const std::string &utf8_path,
                               std::vector<std::string> &candidates, std::string &error);

// Default per-user settings file path (UTF-8). Uses XDG/HOME on Linux,
// APPDATA/USERPROFILE on Windows and Application Support on macOS; no OS
// directory is hard-coded outside this platform layer. Empty if unavailable.
std::string default_settings_path();

// Returns command line arguments as UTF-8 (including argv[0]). On Windows the
// wide command line is converted strictly; conversion failure returns false
// and an explicit error instead of a partially converted string.
bool command_line_arguments_utf8(int argc, char **argv, std::vector<std::string> &args,
                                 std::string &error);

} // namespace h5b::platform
