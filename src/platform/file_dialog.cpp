#include "platform/file_dialog.hpp"

#include <nfd.h>

namespace h5b::platform {
namespace {

bool g_nfd_ready = false;

const nfdu8filteritem_t kFilters[] = {
    {"HDF5 文件 (*.h5;*.hdf5;*.hdf;*.he5;*.h5part)", "h5,hdf5,hdf,he5,h5part"},
    {"所有文件 (*.*)", "*"},
};

const char *nullable(const std::string &text) { return text.empty() ? nullptr : text.c_str(); }

} // namespace

bool initialize_file_dialog(std::string &error) {
    const nfdresult_t result = NFD_Init();
    g_nfd_ready = result == NFD_OKAY;
    if (!g_nfd_ready) {
        error = std::string("原生文件对话框初始化失败：") +
                (NFD_GetError() ? NFD_GetError() : "未知错误");
    }
    return g_nfd_ready;
}

void shutdown_file_dialog() {
    if (g_nfd_ready) {
        NFD_Quit();
        g_nfd_ready = false;
    }
}

bool file_dialog_available() { return g_nfd_ready; }

FileDialogResult open_files_dialog(const std::string &default_dir) {
    FileDialogResult result;
    if (!g_nfd_ready) {
        result.error = "原生文件对话框不可用";
        return result;
    }
    const nfdpathset_t *set = nullptr;
    const nfdresult_t status = NFD_OpenDialogMultipleU8(
        &set, kFilters, sizeof(kFilters) / sizeof(kFilters[0]), nullable(default_dir));
    if (status == NFD_CANCEL) {
        result.cancelled = true;
        return result;
    }
    if (status != NFD_OKAY || !set) {
        result.error = std::string("文件对话框错误：") +
                       (NFD_GetError() ? NFD_GetError() : "未知错误");
        return result;
    }
    nfdpathsetsize_t count = 0;
    if (NFD_PathSet_GetCount(set, &count) == NFD_OKAY) {
        for (nfdpathsetsize_t i = 0; i < count; ++i) {
            nfdu8char_t *path = nullptr;
            if (NFD_PathSet_GetPathU8(set, i, &path) == NFD_OKAY && path) {
                result.paths.emplace_back(path);
                NFD_PathSet_FreePathU8(path);
            }
        }
    }
    NFD_PathSet_Free(set);
    return result;
}

} // namespace h5b::platform
