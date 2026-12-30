#pragma once
#include <string>
#include <string_view>

#include <toml++/toml.hpp>

// Changes single values in a TOML file's text, so comments, order and unknown keys stay as they are.
namespace ae::toml_edit {

bool Parse(const std::string& text, toml::table& out, std::string& error);  // error names the line
// a top level key's value; added before the first [table] when missing. False, text unchanged, when it cannot be done
bool Set(std::string& text, std::string_view key, std::string_view literal);
bool Remove(std::string& text, std::string_view key);  // the key's line with its comment; true when it was not there
std::string Quote(std::string_view s);                 // a TOML string literal

}  // namespace ae::toml_edit
