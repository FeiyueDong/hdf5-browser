#include "viewer/text.hpp"

#include <algorithm>
#include <cstdio>

namespace h5b::viewer {

bool utf8_decode_one(std::string_view bytes, size_t pos, uint32_t &codepoint, size_t &length) {
    if (pos >= bytes.size()) return false;
    const auto byte = [&bytes](size_t i) -> uint8_t {
        return static_cast<uint8_t>(bytes[i]);
    };
    const uint8_t b0 = byte(pos);
    if (b0 < 0x80) {
        codepoint = b0;
        length = 1;
        return true;
    }
    if ((b0 & 0xE0) == 0xC0) {
        if (pos + 1 >= bytes.size()) return false;
        const uint8_t b1 = byte(pos + 1);
        if ((b1 & 0xC0) != 0x80) return false;
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x1F) << 6) | (b1 & 0x3F);
        if (cp < 0x80) return false;
        codepoint = cp;
        length = 2;
        return true;
    }
    if ((b0 & 0xF0) == 0xE0) {
        if (pos + 2 >= bytes.size()) return false;
        const uint8_t b1 = byte(pos + 1);
        const uint8_t b2 = byte(pos + 2);
        if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) return false;
        const uint32_t cp =
            (static_cast<uint32_t>(b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F);
        if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        codepoint = cp;
        length = 3;
        return true;
    }
    if ((b0 & 0xF8) == 0xF0) {
        if (pos + 3 >= bytes.size()) return false;
        const uint8_t b1 = byte(pos + 1);
        const uint8_t b2 = byte(pos + 2);
        const uint8_t b3 = byte(pos + 3);
        if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80 || (b3 & 0xC0) != 0x80) return false;
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x07) << 18) |
                            ((b1 & 0x3F) << 12) | ((b2 & 0x3F) << 6) | (b3 & 0x3F);
        if (cp < 0x10000 || cp > 0x10FFFF) return false;
        codepoint = cp;
        length = 4;
        return true;
    }
    return false;
}

bool utf8_is_valid(std::string_view bytes) {
    size_t pos = 0;
    while (pos < bytes.size()) {
        uint32_t cp = 0;
        size_t len = 0;
        if (!utf8_decode_one(bytes, pos, cp, len)) return false;
        pos += len;
    }
    return true;
}

size_t utf8_codepoint_count(std::string_view bytes) {
    size_t count = 0;
    size_t pos = 0;
    while (pos < bytes.size()) {
        uint32_t cp = 0;
        size_t len = 0;
        if (utf8_decode_one(bytes, pos, cp, len)) {
            pos += len;
        } else {
            pos += 1;
        }
        ++count;
    }
    return count;
}

Utf8TruncateResult utf8_truncate_codepoints(std::string_view bytes, size_t max_codepoints) {
    Utf8TruncateResult result;
    size_t pos = 0;
    size_t count = 0;
    while (pos < bytes.size()) {
        uint32_t cp = 0;
        size_t len = 0;
        if (utf8_decode_one(bytes, pos, cp, len)) {
            if (count == max_codepoints) {
                result.truncated = true;
                break;
            }
            pos += len;
        } else {
            if (count == max_codepoints) {
                result.truncated = true;
                break;
            }
            pos += 1;
        }
        ++count;
    }
    result.text.assign(bytes.substr(0, pos));
    return result;
}

std::string sanitize_display_text(std::string_view bytes, bool *had_invalid) {
    std::string out;
    out.reserve(bytes.size());
    bool invalid = false;
    size_t pos = 0;
    char escape[8];
    while (pos < bytes.size()) {
        uint32_t cp = 0;
        size_t len = 0;
        if (!utf8_decode_one(bytes, pos, cp, len)) {
            invalid = true;
            std::snprintf(escape, sizeof(escape), "\\x%02X",
                          static_cast<unsigned>(static_cast<unsigned char>(bytes[pos])));
            out += escape;
            pos += 1;
            continue;
        }
        if (cp == 0) {
            out += "\\0";
        } else if (cp == '\n' || cp == '\r' || cp == '\t') {
            out.append(bytes.substr(pos, len));
        } else if (cp < 0x20 || cp == 0x7F) {
            std::snprintf(escape, sizeof(escape), "\\x%02X", static_cast<unsigned>(cp));
            out += escape;
        } else {
            out.append(bytes.substr(pos, len));
        }
        pos += len;
    }
    if (had_invalid) *had_invalid = invalid;
    return out;
}

std::string single_line_text(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
            out += "\\n";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\t') {
            out += "\\t";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

DecodedString decode_string(const std::string &stored, const core::TypeInfo &type) {
    DecodedString result;
    result.storage_raw = stored;
    result.variable_length = type.variable_length;

    if (type.variable_length) {
        result.logical = stored;
    } else {
        if (type.str_pad == core::StringPad::SpacePad) {
            size_t end = stored.size();
            while (end > 0 && stored[end - 1] == ' ') --end;
            result.logical = stored.substr(0, end);
            result.padded_trimmed = (end != stored.size());
            result.embedded_nul = result.logical.find('\0') != std::string::npos;
        } else {
            // NULLTERM and NULLPAD: content ends at the first NUL byte.
            const size_t nul = stored.find('\0');
            if (nul == std::string::npos) {
                result.logical = stored;
            } else {
                result.logical = stored.substr(0, nul);
                for (size_t i = nul + 1; i < stored.size(); ++i) {
                    if (stored[i] != '\0') {
                        result.trailing_nonzero_after_nul = true;
                        break;
                    }
                }
            }
        }
    }

    if (type.cset == core::StringCset::Ascii) {
        for (unsigned char c : result.logical) {
            if (c >= 0x80) {
                result.cset_mismatch = true;
                break;
            }
        }
    }
    result.invalid_utf8 = !utf8_is_valid(result.logical);
    result.display = sanitize_display_text(result.logical);
    return result;
}

std::string decoded_string_diagnostics(const DecodedString &decoded) {
    std::string notes;
    auto add = [&notes](const std::string &note) {
        if (!notes.empty()) notes += "；";
        notes += note;
    };
    if (decoded.invalid_utf8) add("包含无效 UTF-8 字节（显示已用 \\xNN 转义，原始字节保留）");
    if (decoded.cset_mismatch) add("类型标记为 ASCII，但内容包含非 ASCII 字节");
    if (decoded.trailing_nonzero_after_nul) add("NUL 终止符之后存在非零字节");
    if (decoded.embedded_nul) add("内容中包含 NUL 字节（已转义显示）");
    if (decoded.padded_trimmed) add("已按 SPACEPAD 规则去除尾部空格填充");
    return notes;
}

std::string hex_dump(std::string_view bytes, size_t max_bytes) {
    const size_t shown = std::min(bytes.size(), max_bytes);
    const size_t line_width = 16;
    std::string out;
    char buffer[32];
    out.reserve(shown * 4 + 64);
    for (size_t offset = 0; offset < shown; offset += line_width) {
        std::snprintf(buffer, sizeof(buffer), "%08zX  ", offset);
        out += buffer;
        const size_t line_end = std::min(offset + line_width, shown);
        for (size_t i = offset; i < offset + line_width; ++i) {
            if (i < line_end) {
                std::snprintf(buffer, sizeof(buffer), "%02X ", static_cast<unsigned char>(bytes[i]));
                out += buffer;
            } else {
                out += "   ";
            }
            if (i + 1 == offset + 8) out += ' ';
        }
        out += " |";
        for (size_t i = offset; i < line_end; ++i) {
            const unsigned char c = static_cast<unsigned char>(bytes[i]);
            out.push_back(c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '.');
        }
        out += "|\n";
    }
    if (bytes.size() > shown) {
        out += "… 仅显示前 " + std::to_string(shown) + " 字节，共 " +
               std::to_string(bytes.size()) + " 字节\n";
    }
    return out;
}

namespace {

class JsonFormatter {
public:
    explicit JsonFormatter(std::string_view input) : input_(input) {}

    JsonFormatResult run() {
        JsonFormatResult result;
        if (input_.empty()) {
            result.error = "JSON 文本为空";
            return result;
        }
        if (input_.size() > (512 * 1024)) {
            result.error = "JSON 文本超过格式化大小上限";
            return result;
        }
        if (!utf8_is_valid(input_)) {
            result.error = "JSON 文本不是有效的 UTF-8";
            return result;
        }
        skip_ws();
        if (!parse_value(0)) {
            result.error = error_.empty() ? "JSON 语法错误" : error_;
            return result;
        }
        skip_ws();
        if (pos_ != input_.size()) {
            result.error = "JSON 值之后存在多余内容";
            return result;
        }
        result.ok = true;
        result.formatted = std::move(out_);
        return result;
    }

private:
    static constexpr int kMaxDepth = 64;

    std::string_view input_;
    size_t pos_ = 0;
    std::string out_;
    std::string error_;

    void skip_ws() {
        while (pos_ < input_.size()) {
            const char c = input_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                ++pos_;
            else
                break;
        }
    }

    void indent(int depth) {
        out_.append(static_cast<size_t>(depth) * 2, ' ');
    }

    bool fail(const std::string &message) {
        if (error_.empty()) {
            error_ = message + "（位置 " + std::to_string(pos_) + "）";
        }
        return false;
    }

    bool parse_value(int depth) {
        if (depth > kMaxDepth) return fail("JSON 嵌套层数超过上限");
        skip_ws();
        if (pos_ >= input_.size()) return fail("意外的文本结尾");
        const char c = input_[pos_];
        if (c == '{') return parse_object(depth);
        if (c == '[') return parse_array(depth);
        if (c == '"') return parse_string();
        if (c == 't') return parse_literal("true");
        if (c == 'f') return parse_literal("false");
        if (c == 'n') return parse_literal("null");
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number();
        return fail("无法识别的 JSON 值");
    }

    bool parse_literal(std::string_view literal) {
        if (input_.substr(pos_, literal.size()) != literal) return fail("无效的字面量");
        out_.append(input_.substr(pos_, literal.size()));
        pos_ += literal.size();
        return true;
    }

    bool parse_string() {
        if (pos_ >= input_.size() || input_[pos_] != '"') return fail("缺少字符串起始引号");
        const size_t start = pos_;
        ++pos_;
        while (pos_ < input_.size()) {
            const unsigned char c = static_cast<unsigned char>(input_[pos_]);
            if (c == '"') {
                ++pos_;
                out_.append(input_.substr(start, pos_ - start));
                return true;
            }
            if (c == '\\') {
                if (pos_ + 1 >= input_.size()) return fail("字符串转义不完整");
                const char next = input_[pos_ + 1];
                if (next == '"' || next == '\\' || next == '/' || next == 'b' || next == 'f' ||
                    next == 'n' || next == 'r' || next == 't') {
                    pos_ += 2;
                } else if (next == 'u') {
                    if (pos_ + 6 > input_.size()) return fail("\\u 转义不完整");
                    for (size_t i = pos_ + 2; i < pos_ + 6; ++i) {
                        const char hex = input_[i];
                        const bool ok = (hex >= '0' && hex <= '9') || (hex >= 'a' && hex <= 'f') ||
                                        (hex >= 'A' && hex <= 'F');
                        if (!ok) return fail("\\u 转义包含非十六进制字符");
                    }
                    pos_ += 6;
                } else {
                    return fail("无效的字符串转义");
                }
            } else if (c < 0x20) {
                return fail("字符串中包含未转义的控制字符");
            } else if (c < 0x80) {
                ++pos_;
            } else {
                uint32_t cp = 0;
                size_t len = 0;
                if (!utf8_decode_one(input_, pos_, cp, len)) return fail("字符串中包含无效 UTF-8");
                pos_ += len;
            }
        }
        return fail("字符串未闭合");
    }

    bool parse_number() {
        const size_t start = pos_;
        if (input_[pos_] == '-') ++pos_;
        if (pos_ >= input_.size()) return fail("数字不完整");
        if (input_[pos_] == '0') {
            ++pos_;
        } else if (input_[pos_] >= '1' && input_[pos_] <= '9') {
            while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9') ++pos_;
        } else {
            return fail("无效的数字");
        }
        if (pos_ < input_.size() && input_[pos_] == '.') {
            ++pos_;
            if (pos_ >= input_.size() || input_[pos_] < '0' || input_[pos_] > '9')
                return fail("小数点后缺少数字");
            while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9') ++pos_;
        }
        if (pos_ < input_.size() && (input_[pos_] == 'e' || input_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < input_.size() && (input_[pos_] == '+' || input_[pos_] == '-')) ++pos_;
            if (pos_ >= input_.size() || input_[pos_] < '0' || input_[pos_] > '9')
                return fail("指数部分缺少数字");
            while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9') ++pos_;
        }
        out_.append(input_.substr(start, pos_ - start));
        return true;
    }

    bool parse_array(int depth) {
        ++pos_; // '['
        out_ += '[';
        skip_ws();
        if (pos_ < input_.size() && input_[pos_] == ']') {
            ++pos_;
            out_ += ']';
            return true;
        }
        out_ += '\n';
        while (true) {
            indent(depth + 1);
            if (!parse_value(depth + 1)) return false;
            skip_ws();
            if (pos_ >= input_.size()) return fail("数组未闭合");
            if (input_[pos_] == ',') {
                ++pos_;
                out_ += ",\n";
                continue;
            }
            if (input_[pos_] == ']') {
                ++pos_;
                out_ += '\n';
                indent(depth);
                out_ += ']';
                return true;
            }
            return fail("数组中缺少逗号或右括号");
        }
    }

    bool parse_object(int depth) {
        ++pos_; // '{'
        out_ += '{';
        skip_ws();
        if (pos_ < input_.size() && input_[pos_] == '}') {
            ++pos_;
            out_ += '}';
            return true;
        }
        out_ += '\n';
        while (true) {
            indent(depth + 1);
            skip_ws();
            if (pos_ >= input_.size() || input_[pos_] != '"') return fail("对象的键必须是字符串");
            if (!parse_string()) return false;
            skip_ws();
            if (pos_ >= input_.size() || input_[pos_] != ':') return fail("对象键后缺少冒号");
            ++pos_;
            out_ += ": ";
            if (!parse_value(depth + 1)) return false;
            skip_ws();
            if (pos_ >= input_.size()) return fail("对象未闭合");
            if (input_[pos_] == ',') {
                ++pos_;
                out_ += ",\n";
                continue;
            }
            if (input_[pos_] == '}') {
                ++pos_;
                out_ += '\n';
                indent(depth);
                out_ += '}';
                return true;
            }
            return fail("对象中缺少逗号或右花括号");
        }
    }
};

} // namespace

JsonFormatResult format_json(std::string_view input, size_t max_input_bytes) {
    if (input.size() > max_input_bytes) {
        JsonFormatResult result;
        result.error = "JSON 文本超过格式化大小上限";
        return result;
    }
    JsonFormatter formatter(input);
    return formatter.run();
}

} // namespace h5b::viewer
