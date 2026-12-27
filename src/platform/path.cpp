#include "platform/path.hpp"

#include <cerrno>
#include <cstdlib>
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
    if (WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(),
                            size, nullptr, nullptr) != size) {
        return {};
    }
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
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                            static_cast<int>(utf8.size()), wide.data(), size) != size) {
        return std::filesystem::path(std::string(utf8));
    }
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

#if defined(_WIN32)
namespace {

bool wide_to_utf8_strict(const wchar_t *wide, std::string &out, std::string &error) {
    out.clear();
    error.clear();
    if (!wide) return true;
    // Passing -1 includes the terminating NUL in the returned required length.
    const int needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, nullptr, 0,
                                           nullptr, nullptr);
    if (needed <= 0) {
        error = "宽字符转换为 UTF-8 失败（Windows 错误码 " +
                std::to_string(static_cast<unsigned long>(GetLastError())) + "）";
        return false;
    }
    std::string buffer(static_cast<size_t>(needed), '\0');
    const int written = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1,
                                            buffer.data(), needed, nullptr, nullptr);
    if (written <= 0) {
        error = "宽字符转换为 UTF-8 失败（Windows 错误码 " +
                std::to_string(static_cast<unsigned long>(GetLastError())) + "）";
        return false;
    }
    if (written > needed || buffer[static_cast<size_t>(written - 1)] != '\0') {
        error = "宽字符转换为 UTF-8 的结果异常（缺少结尾终止符）";
        return false;
    }
    buffer.resize(static_cast<size_t>(written - 1));
    if (buffer.find('\0') != std::string::npos) {
        error = "命令行参数包含意外的内嵌 NUL 字符";
        return false;
    }
    out = std::move(buffer);
    return true;
}

bool utf8_to_wide_strict(const std::string &utf8, std::wstring &wide, std::string &error) {
    wide.clear();
    error.clear();
    if (utf8.empty()) {
        error = "文件路径为空";
        return false;
    }
    const int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                           static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        error = "文件路径不是有效的 UTF-8（Windows 错误码 " +
                std::to_string(static_cast<unsigned long>(GetLastError())) + "）";
        return false;
    }
    wide.assign(static_cast<size_t>(needed), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                            static_cast<int>(utf8.size()), wide.data(), needed) != needed) {
        error = "文件路径 UTF-8 转 UTF-16 失败（Windows 错误码 " +
                std::to_string(static_cast<unsigned long>(GetLastError())) + "）";
        return false;
    }
    return true;
}

// Returns true only when the ANSI code page represents the wide path without
// any substitution and the conversion round-trips exactly.
bool try_lossless_ansi_path(const std::wstring &wide, std::string &ansi) {
    ansi.clear();
    if (wide.empty()) return false;
    BOOL used_default = FALSE;
    const int needed = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide.data(),
                                           static_cast<int>(wide.size()), nullptr, 0, nullptr,
                                           &used_default);
    if (needed <= 0 || used_default) return false;
    std::string candidate(static_cast<size_t>(needed), '\0');
    BOOL used_default_second = FALSE;
    const int written = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide.data(),
                                            static_cast<int>(wide.size()), candidate.data(), needed,
                                            nullptr, &used_default_second);
    if (written != needed || used_default_second) return false;

    // Verify an exact round trip through the ANSI code page.
    const int wide_back_size = MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, candidate.data(),
                                                   static_cast<int>(candidate.size()), nullptr, 0);
    if (wide_back_size <= 0 || static_cast<size_t>(wide_back_size) != wide.size()) return false;
    std::wstring back(static_cast<size_t>(wide_back_size), L'\0');
    if (MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, candidate.data(),
                            static_cast<int>(candidate.size()), back.data(), wide_back_size) !=
        wide_back_size) {
        return false;
    }
    if (back != wide) return false;
    ansi = std::move(candidate);
    return true;
}

} // namespace
#endif

std::string default_settings_path() {
#if defined(_WIN32)
    auto env_utf8 = [](const wchar_t *name) -> std::string {
        const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
        if (needed == 0) return {};
        std::wstring value(static_cast<size_t>(needed), L'\0');
        const DWORD written = GetEnvironmentVariableW(name, value.data(), needed);
        if (written == 0 || written >= needed) return {};
        value.resize(static_cast<size_t>(written));
        return path_to_utf8(std::filesystem::path(value));
    };
    std::string base = env_utf8(L"APPDATA");
    if (base.empty()) base = env_utf8(L"LOCALAPPDATA");
    if (base.empty()) {
        const std::string profile = env_utf8(L"USERPROFILE");
        if (profile.empty()) return {};
        base = profile;
    }
    const auto joined = path_from_utf8(base) / "HDF5Browser" / "settings.conf";
    return path_to_utf8(joined);
#elif defined(__APPLE__)
    const char *home = std::getenv("HOME");
    if (!home || !*home) return {};
    const auto joined = path_from_utf8(home) / "Library" / "Application Support" /
                        "HDF5Browser" / "settings.conf";
    return path_to_utf8(joined);
#else
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path base;
    if (xdg && *xdg) {
        base = path_from_utf8(xdg);
    } else {
        const char *home = std::getenv("HOME");
        if (!home || !*home) return {};
        base = path_from_utf8(home) / ".config";
    }
    return path_to_utf8(base / "hdf5-browser" / "settings.conf");
#endif
}

bool hdf5_file_path_candidates(const std::string &utf8_path,
                               std::vector<std::string> &candidates, std::string &error) {
    candidates.clear();
    error.clear();
#if defined(_WIN32)
    std::wstring wide;
    if (!utf8_to_wide_strict(utf8_path, wide, error)) return false;
    // Prefer UTF-8 first: current HDF5 Windows builds are expected to accept
    // UTF-8 paths consistently. Only if the path is exactly representable in
    // the legacy ANSI code page do we offer it as a lossless fallback for
    // older HDF5 file drivers.
    candidates.push_back(utf8_path);
    std::string ansi;
    if (try_lossless_ansi_path(wide, ansi) && ansi != utf8_path) {
        candidates.push_back(std::move(ansi));
    }
    return true;
#else
    if (utf8_path.empty()) {
        error = "文件路径为空";
        return false;
    }
    candidates.push_back(utf8_path);
    return true;
#endif
}

bool command_line_arguments_utf8(int argc, char **argv, std::vector<std::string> &args,
                                 std::string &error) {
    args.clear();
    error.clear();
#if defined(_WIN32)
    (void)argc;
    (void)argv;
    int count = 0;
    LPWSTR *wide_args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!wide_args) {
        error = "无法解析 Windows 宽字符命令行（错误码 " +
                std::to_string(static_cast<unsigned long>(GetLastError())) + "）";
        return false;
    }
    args.reserve(static_cast<size_t>(count));
    bool ok = true;
    for (int i = 0; i < count; ++i) {
        std::string value;
        if (!wide_to_utf8_strict(wide_args[i], value, error)) {
            error = "命令行参数 #" + std::to_string(i) + " 转换失败：" + error;
            ok = false;
            break;
        }
        args.push_back(std::move(value));
    }
    LocalFree(wide_args);
    if (!ok) {
        args.clear();
        return false;
    }
    return true;
#else
    args.reserve(static_cast<size_t>(argc > 0 ? argc : 0));
    for (int i = 0; i < argc; ++i) {
        args.emplace_back(argv[i] ? argv[i] : "");
    }
    return true;
#endif
}

} // namespace h5b::platform
