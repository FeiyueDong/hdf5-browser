#include "platform/path.hpp"

#include <cerrno>
#include <cstring>
#include <system_error>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace h5b::platform {

std::string path_to_utf8(const std::filesystem::path &path) {
#if defined(_WIN32)
    const std::wstring wide = path.wstring();
    if (wide.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(), size,
                        nullptr, nullptr);
    return result;
#else
    return path.string();
#endif
}

std::filesystem::path path_from_utf8(std::string_view utf8) {
#if defined(_WIN32)
    if (utf8.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                         static_cast<int>(utf8.size()), nullptr, 0);
    if (size <= 0) return std::filesystem::path(std::string(utf8));
    std::wstring wide(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                        static_cast<int>(utf8.size()), wide.data(), size);
    return std::filesystem::path(wide);
#else
    return std::filesystem::path(std::string(utf8));
#endif
}

std::string canonical_file_path(const std::string &utf8_path) {
    if (utf8_path.empty()) return {};
    std::error_code ec;
    const auto path = path_from_utf8(utf8_path);
    auto absolute = std::filesystem::absolute(path, ec);
    if (ec) absolute = path;
    auto canonical = std::filesystem::weakly_canonical(absolute, ec);
    if (ec) canonical = absolute.lexically_normal();
    return path_to_utf8(canonical);
}

std::string hdf5_file_path(const std::string &utf8_path, std::string *error) {
#if defined(_WIN32)
    if (error) error->clear();
    if (utf8_path.empty()) {
        if (error) *error = "文件路径为空";
        return {};
    }
    // UTF-8 -> UTF-16.
    const int wide_size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8_path.data(),
                                              static_cast<int>(utf8_path.size()), nullptr, 0);
    if (wide_size <= 0) {
        if (error) *error = "文件路径不是有效的 UTF-8";
        return {};
    }
    std::wstring wide(static_cast<size_t>(wide_size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8_path.data(),
                        static_cast<int>(utf8_path.size()), wide.data(), wide_size);

    // UTF-16 -> ANSI code page for HDF5's narrow file driver.
    BOOL used_default = FALSE;
    const int ansi_size = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide.data(),
                                              wide_size, nullptr, 0, nullptr, &used_default);
    if (ansi_size <= 0 || used_default) {
        if (error) {
            *error = "文件路径包含当前系统 ANSI 代码页无法表示的字符（HDF5 窄字符文件接口限制）";
        }
        return {};
    }
    std::string result(static_cast<size_t>(ansi_size), '\0');
    BOOL used_default2 = FALSE;
    WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide.data(), wide_size, result.data(),
                        ansi_size, nullptr, &used_default2);
    if (used_default2) {
        if (error) *error = "文件路径编码转换失败";
        return {};
    }
    return result;
#else
    (void)error;
    return utf8_path;
#endif
}

std::vector<std::string> command_line_arguments_utf8(int argc, char **argv) {
    std::vector<std::string> args;
#if defined(_WIN32)
    (void)argc;
    (void)argv;
    int count = 0;
    LPWSTR *wide_args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!wide_args) return args;
    for (int i = 0; i < count; ++i) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide_args[i], -1, nullptr, 0, nullptr, nullptr);
        if (size <= 1) {
            args.emplace_back();
            continue;
        }
        std::string value(static_cast<size_t>(size - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide_args[i], -1, value.data(), size - 1, nullptr, nullptr);
        args.push_back(std::move(value));
    }
    LocalFree(wide_args);
#else
    args.reserve(static_cast<size_t>(argc > 0 ? argc : 0));
    for (int i = 0; i < argc; ++i) {
        if (argv[i]) args.emplace_back(argv[i]);
    }
#endif
    return args;
}

} // namespace h5b::platform
