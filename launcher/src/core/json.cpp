#include "core/json.h"

#include <charconv>
#include <cstdint>

namespace ae::json {

const Value& Value::operator[](std::string_view key) const {
    static const Value none;
    for (auto& [k, v] : members)
        if (k == key) return v;
    return none;
}

namespace {

struct Reader {
    std::string_view s;
    size_t at = 0;

    void Space() {
        while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' || s[at] == '\r')) at++;
    }
    bool Take(char c) {
        Space();
        if (at >= s.size() || s[at] != c) return false;
        at++;
        return true;
    }
    bool Word(std::string_view w) {
        if (s.substr(at, w.size()) != w) return false;
        at += w.size();
        return true;
    }
    bool Hex(uint32_t& v) {
        if (at + 4 > s.size()) return false;
        auto r = std::from_chars(s.data() + at, s.data() + at + 4, v, 16);
        at += 4;
        return r.ec == std::errc() && r.ptr == s.data() + at;
    }
    bool String(std::string& out) {
        if (!Take('"')) return false;
        while (at < s.size()) {
            char c = s[at++];
            if (c == '"') return true;
            if (uint8_t(c) < 0x20) return false;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at >= s.size()) return false;
            switch (c = s[at++]) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b':
                case 'f': break;
                case '"':
                case '\\':
                case '/': out += c; break;
                case 'u': {
                    uint32_t u = 0, low = 0;
                    if (!Hex(u)) return false;
                    if (u >= 0xD800 && u < 0xDC00) {
                        if (!Word("\\u") || !Hex(low) || low < 0xDC00 || low > 0xDFFF) return false;
                        u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
                    }
                    if (u < 0x80) out += char(u);
                    else if (u < 0x800) (out += char(0xC0 | (u >> 6))) += char(0x80 | (u & 63));
                    else if (u < 0x10000) ((out += char(0xE0 | (u >> 12))) += char(0x80 | ((u >> 6) & 63))) += char(0x80 | (u & 63));
                    else (((out += char(0xF0 | (u >> 18))) += char(0x80 | ((u >> 12) & 63))) += char(0x80 | ((u >> 6) & 63))) += char(0x80 | (u & 63));
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool Read(Value& v, int depth) {
        if (depth > 64) return false;
        Space();
        if (at >= s.size()) return false;
        char c = s[at];
        if (c == '"') {
            v.type = Value::Type::String;
            return String(v.string);
        }
        if (c == '[') {
            at++;
            v.type = Value::Type::Array;
            if (Take(']')) return true;
            do {
                if (!Read(v.items.emplace_back(), depth + 1)) return false;
            } while (Take(','));
            return Take(']');
        }
        if (c == '{') {
            at++;
            v.type = Value::Type::Object;
            if (Take('}')) return true;
            do {
                auto& m = v.members.emplace_back();
                if (!String(m.first) || !Take(':') || !Read(m.second, depth + 1)) return false;
            } while (Take(','));
            return Take('}');
        }
        if (Word("null")) return true;
        if (Word("true") || Word("false")) {
            v.type = Value::Type::Bool;
            v.number = c == 't';
            return true;
        }
        v.type = Value::Type::Number;
        auto r = std::from_chars(s.data() + at, s.data() + s.size(), v.number);
        if (r.ec != std::errc()) return false;
        at = size_t(r.ptr - s.data());
        return true;
    }
};

}  // namespace

bool Parse(std::string_view text, Value& out) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    Reader r{text};
    out = {};
    if (!r.Read(out, 0)) return false;
    r.Space();
    return r.at == text.size();
}

}  // namespace ae::json
