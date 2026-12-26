#pragma once

#include <string>
#include <vector>

namespace h5b::platform {

struct FileDialogResult {
    std::vector<std::string> paths;
    std::string error;
    bool cancelled = false;
};

bool initialize_file_dialog(std::string &error);
void shutdown_file_dialog();
bool file_dialog_available();

// Opens the native multi-file picker. HDF5 files commonly use various
// extensions, so the dialog offers a filter list plus all files.
FileDialogResult open_files_dialog(const std::string &default_dir);

} // namespace h5b::platform
