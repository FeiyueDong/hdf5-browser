#include "core/error.hpp"

#include <hdf5.h>

#include <algorithm>
#include <mutex>
#include <vector>

namespace h5b::core {
namespace {

thread_local std::vector<std::string> tls_error_messages;

std::string trim_message(const char *text) {
    if (!text) return {};
    std::string value(text);
    // HDF5 messages often end with a newline.
    while (!value.empty() && (value.back() == '\n' || value.back() == '\r' || value.back() == ' ' ||
                              value.back() == '\t')) {
        value.pop_back();
    }
    std::size_t begin = 0;
    while (begin < value.size() && (value[begin] == ' ' || value[begin] == '\t')) ++begin;
    if (begin > 0) value.erase(0, begin);
    return value;
}

herr_t walk_error_stack(unsigned /*n*/, const H5E_error2_t *desc, void * /*client_data*/) {
    if (!desc) return 0;
    std::string text = trim_message(desc->desc);
    if (text.empty()) return 0;
    if (text.size() > 400) text.resize(400);
    if (std::find(tls_error_messages.begin(), tls_error_messages.end(), text) ==
        tls_error_messages.end()) {
        tls_error_messages.push_back(std::move(text));
    }
    return 0;
}

herr_t capture_error_handler(hid_t /*estack*/, void * /*client_data*/) {
    // Preserve only a compact summary; never print the HDF5 stack to stderr.
    (void)H5Ewalk2(H5E_DEFAULT, H5E_WALK_UPWARD, walk_error_stack, nullptr);
    return 0;
}

} // namespace

void ensure_hdf5_initialized() {
    static std::once_flag once;
    std::call_once(once, [] {
        (void)H5open();
        (void)H5Eset_auto2(H5E_DEFAULT, capture_error_handler, nullptr);
        // Policy: never load dynamic filter/VOL/VFD plugins from a file or the
        // environment. Built-in filters (deflate, shuffle, ...) stay available.
        (void)H5PLset_loading_state(0);
    });
}

const std::string &hdf5_version_string() {
    static const std::string version = [] {
        ensure_hdf5_initialized();
        unsigned major = 0, minor = 0, release = 0;
        if (H5get_libversion(&major, &minor, &release) < 0) return std::string("unknown");
        return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(release);
    }();
    return version;
}

void clear_hdf5_errors() { tls_error_messages.clear(); }

std::string take_hdf5_error() {
    // Keep only the most specific description: user-visible errors should be
    // concise rather than a full HDF5 internal call stack.
    std::string result = tls_error_messages.empty() ? std::string() : tls_error_messages.front();
    tls_error_messages.clear();
    return result;
}

std::string peek_hdf5_error() {
    return tls_error_messages.empty() ? std::string() : tls_error_messages.front();
}

std::string hdf5_error_or(const std::string &fallback) {
    std::string detail = take_hdf5_error();
    if (detail.empty()) return fallback;
    return fallback + "（" + detail + "）";
}

} // namespace h5b::core
