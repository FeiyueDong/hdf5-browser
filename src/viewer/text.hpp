#pragma once

#include "core/types.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace h5b::viewer {

// Strict UTF-8 decoding: rejects overlong forms, surrogates and > U+10FFFF.
bool utf8_decode_one(std::string_view bytes, size_t pos, uint32_t &codepoint, size_t &length);
bool utf8_is_valid(std::string_view bytes);
size_t utf8_codepoint_count(std::string_view bytes);

struct Utf8TruncateResult {
    std::string text;
    bool truncated = false;
};
Utf8TruncateResult utf8_truncate_codepoints(std::string_view bytes, size_t max_codepoints);

// Produces display-safe UTF-8: invalid bytes become visible "\\xNN" escapes,
// NUL bytes become "\\0" and non-printable control bytes are escaped as
// "\\xNN" so raw content is never silently lost. Newlines/tabs are preserved.
std::string sanitize_display_text(std::string_view bytes, bool *had_invalid = nullptr);

// Collapses CR/LF/TAB to visible escapes or spaces for single-line preview.
std::string single_line_text(std::string_view text);

struct DecodedString {
    std::string storage_raw; // all bytes as stored (fixed strings keep padding)
    std::string logical;     // bytes after applying HDF5 padding rules
    std::string display;     // display-safe UTF-8 text derived from logical bytes
    bool variable_length = false;
    bool padded_trimmed = false;
    bool invalid_utf8 = false;
    bool cset_mismatch = false; // declared ASCII but contains non-ASCII bytes
    bool embedded_nul = false;  // NUL inside logical content (e.g. SPACEPAD)
    bool trailing_nonzero_after_nul =
        false; // bytes after the first NUL terminator are not zero padding
};

DecodedString decode_string(const std::string &stored, const core::TypeInfo &type);

// Human-readable notes about encoding/padding anomalies; empty when clean.
std::string decoded_string_diagnostics(const DecodedString &decoded);

// Hex + printable ASCII dump for raw byte inspection.
std::string hex_dump(std::string_view bytes, size_t max_bytes = 256);

struct JsonFormatResult {
    bool ok = false;
    std::string formatted;
    std::string error;
};

// Validates and pretty-prints JSON while copying every token lexeme verbatim
// (numbers, escape sequences and key order are never rewritten).
JsonFormatResult format_json(std::string_view input, size_t max_input_bytes = 512 * 1024);

} // namespace h5b::viewer
