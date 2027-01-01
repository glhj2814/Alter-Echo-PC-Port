#pragma once
#include <cstddef>
#include <cstring>

namespace logx {

// hands text on a character at a time without the folders in it, of a path only the last name stays: what a player sends must
// not tell where they keep things, Windows' user name is in it. No memory of its own, a crash report calls it too
template <class Put>
void WithoutFolders(const char* text, size_t n, Put put) {
    auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    for (size_t i = 0; i < n; i++) {
        const bool path = i + 2 < n && letter(text[i]) && (!i || !letter(text[i - 1])) && text[i + 1] == ':' &&
                          (text[i + 2] == '\\' || text[i + 2] == '/');
        if (path) {
            for (size_t k = i + 2; k < n && !std::strchr("\r\n\"<>|*?", text[k]); k++) {
                if (text[k] == '\\' || text[k] == '/') i = k;
            }
            for (const char* c = "<folder>"; *c; c++) put(*c);
        }
        put(text[i]);
    }
}

}  // namespace logx
