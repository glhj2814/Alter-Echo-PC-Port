#include "core/toml_edit.h"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace ae::toml_edit {

namespace {

// toml++ counts lines and code points from 1
size_t Offset(const std::string& text, toml::source_position at) {
    size_t i = text.starts_with("\xEF\xBB\xBF") ? 3 : 0;
    for (toml::source_index line = 1; line < at.line; line++) {
        i = text.find('\n', i);
        if (i == std::string::npos) return text.size();
        i++;
    }
    for (toml::source_index col = 1; col < at.column && i < text.size(); col++) {
        i++;
        while (i < text.size() && (text[i] & 0xC0) == 0x80) i++;
    }
    return i;
}

size_t LineStart(const std::string& text, size_t at) {
    size_t i = at ? text.rfind('\n', at - 1) : std::string::npos;
    return i == std::string::npos ? (text.starts_with("\xEF\xBB\xBF") ? 3 : 0) : i + 1;
}

std::string Newline(const std::string& text) { return text.find("\r\n") != std::string::npos ? "\r\n" : "\n"; }

std::string Shown(const toml::table& t) {
    std::ostringstream s;
    s << t;
    return s.str();
}

// the edit did what was meant and nothing else
bool Check(const std::string& text, const toml::table& want) {
    toml::table now;
    std::string error;
    return Parse(text, now, error) && Shown(now) == Shown(want);
}

}  // namespace

bool Parse(const std::string& text, toml::table& out, std::string& error) {
    try {
        out = toml::parse(text);
        return true;
    } catch (const toml::parse_error& e) {
        error = "line " + std::to_string(e.source().begin.line) + ": " + std::string(e.description());
        return false;
    }
}

bool Set(std::string& text, std::string_view key, std::string_view literal) {
    toml::table before, value;
    std::string error;
    if (!Parse(text, before, error) || !Parse("v = " + std::string(literal), value, error)) return false;
    toml::table want = before;
    want.insert_or_assign(key, *value.get("v"));

    std::string out = text;
    if (const toml::node* node = before.get(key)) {
        size_t from = Offset(text, node->source().begin), to = Offset(text, node->source().end);
        if (to <= from) return false;
        out.replace(from, to - from, literal);
    } else {
        // above the first [table] and the comments that belong to it
        size_t at = text.size();
        for (auto&& [k, v] : before) {
            bool tables = v.is_array_of_tables() || (v.is_table() && !v.as_table()->is_inline());
            if (tables) at = std::min(at, LineStart(text, Offset(text, k.source().begin)));
        }
        while (at && at < text.size()) {
            size_t up = LineStart(text, at - 1);
            if (up >= at) break;
            size_t first = text.find_first_not_of(" \t", up);
            if (text[first] != '#') break;
            at = up;
        }
        std::string nl = Newline(text), line = std::string(key) + " = " + std::string(literal) + nl;
        if (at == text.size() && !text.empty() && text.back() != '\n') line = nl + line;
        out.insert(at, line);
    }
    if (!Check(out, want)) return false;
    text = std::move(out);
    return true;
}

bool Remove(std::string& text, std::string_view key) {
    toml::table before;
    std::string error;
    if (!Parse(text, before, error)) return false;
    const toml::node* node = before.get(key);
    if (!node) return true;
    toml::table want = before;
    want.erase(key);
    size_t from = LineStart(text, Offset(text, node->source().begin));
    size_t to = text.find('\n', Offset(text, node->source().end));
    std::string out = text;
    out.erase(from, to == std::string::npos ? std::string::npos : to + 1 - from);
    if (!Check(out, want)) return false;
    text = std::move(out);
    return true;
}

std::string Quote(std::string_view s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (uint8_t(c) < 0x20 || c == 0x7F) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\u%04X", unsigned(uint8_t(c)));
            out += buf;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

}  // namespace ae::toml_edit
