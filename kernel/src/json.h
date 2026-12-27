// As much JSON as the kernel's protocol needs: reading the strings of a flat object, and writing strings.
//

#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <string>

namespace neptune {

class Json {
public:
    // The members of an object whose values are strings; others are skipped. Nothing if it isn't an object.
    static std::optional<std::map<std::string, std::string>> strings(const std::string& text) {
        Json json(text);
        std::map<std::string, std::string> members;
        if (!json.take('{')) return {};
        if (json.take('}')) return members;
        do {
            const auto name = json.string();
            if (!name || !json.take(':')) return {};
            if (json.peek() != '"') {
                if (!json.skip()) return {};
            } else if (const auto value = json.string()) {
                members[*name] = *value;
            } else {
                return {};
            }
        } while (json.take(','));
        if (!json.take('}')) return {};
        return members;
    }

    // A string literal. Bytes that aren't UTF-8 become U+FFFD: a cell can print anything.
    static std::string quote(const std::string& text) {
        std::string out = "\"";
        for (size_t i = 0; i < text.size();) {
            const unsigned char c = text[i];
            if (c >= 0x80) {
                const size_t n = character(text, i);
                out += n ? text.substr(i, n) : "\\ufffd";
                i += n ? n : 1;
                continue;
            }
            i++;
            if (c == '"' || c == '\\') {
                out += '\\';
                out += c;
            } else if (c == '\n') {
                out += "\\n";
            } else if (c < 0x20) {
                char escape[8];
                snprintf(escape, sizeof escape, "\\u%04x", c);
                out += escape;
            } else {
                out += c;
            }
        }
        return out + "\"";
    }

    // The length of the UTF-8 character at `i`, or 0 if it's not a (whole) one.
    static size_t character(const std::string& text, size_t i) {
        const unsigned char c = text[i];
        const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        if (!n || i + n > text.size()) return 0;
        for (size_t k = 1; k < n; k++) if ((text[i + k] & 0xC0) != 0x80) return 0;
        const unsigned char next = n > 2 ? text[i + 1] : 0x80;
        const bool invalid = (c == 0xE0 && next < 0xA0) || (c == 0xED && next >= 0xA0) || (c == 0xF0 && next < 0x90) || (c == 0xF4 && next >= 0x90);
        return invalid ? 0 : n;
    }

private:
    const std::string& text;
    size_t at = 0;

    explicit Json(const std::string& text) : text(text) {}

    char peek() {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r')) at++;
        return at < text.size() ? text[at] : 0;
    }
    bool take(char c) {
        if (peek() != c) return false;
        at++;
        return true;
    }

    std::optional<unsigned> hex() {
        if (at + 4 > text.size()) return {};
        const std::string digits = text.substr(at, 4);
        if (digits.find_first_not_of("0123456789abcdefABCDEF") != digits.npos) return {};
        at += 4;
        return (unsigned)strtoul(digits.c_str(), nullptr, 16);
    }

    std::optional<std::string> string() {
        if (!take('"')) return {};
        std::string out;
        while (at < text.size()) {
            const char c = text[at++];
            if (c == '"') return out;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at == text.size()) return {};
            const char e = text[at++];
            if (e != 'u') {
                static const std::string from = "\"\\/bfnrt", to = "\"\\/\b\f\n\r\t";
                const size_t i = from.find(e);
                if (i == from.npos) return {};
                out += to[i];
                continue;
            }
            auto code = hex();
            if (!code) return {};
            if (*code >= 0xD800 && *code < 0xDC00 && text.compare(at, 2, "\\u") == 0) {   // the first half of a pair
                at += 2;
                const auto low = hex();
                if (!low) return {};
                code = 0x10000 + ((*code - 0xD800) << 10) + (*low - 0xDC00);
            }
            const unsigned u = *code;
            if (u < 0x80) out += (char)u;
            else if (u < 0x800) (out += (char)(0xC0 | u >> 6)) += (char)(0x80 | (u & 0x3F));
            else if (u < 0x10000) ((out += (char)(0xE0 | u >> 12)) += (char)(0x80 | (u >> 6 & 0x3F))) += (char)(0x80 | (u & 0x3F));
            else (((out += (char)(0xF0 | u >> 18)) += (char)(0x80 | (u >> 12 & 0x3F))) += (char)(0x80 | (u >> 6 & 0x3F))) += (char)(0x80 | (u & 0x3F));
        }
        return {};
    }

    // Skips a value of any kind.
    bool skip() {
        int depth = 0;
        do {
            const char c = peek();
            if (!c) return false;
            if (c == '"') {
                if (!string()) return false;
            } else if (c == '{' || c == '[') {
                depth++;
                at++;
            } else if (c == '}' || c == ']') {
                depth--;
                at++;
            } else if (c == ',' || c == ':') {
                at++;
            } else {
                while (at < text.size() && !strchr(",:]} \t\r\n", text[at])) at++;
            }
        } while (depth > 0);
        return true;
    }
};

}  // namespace neptune
