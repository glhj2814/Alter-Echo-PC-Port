#pragma once
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ae::json {

// just enough JSON to read a reply
class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    double number = 0;  // a bool's 0 or 1 too
    std::string string;
    std::vector<Value> items;
    std::vector<std::pair<std::string, Value>> members;

    const Value& operator[](std::string_view key) const;  // a Null when missing
    std::string Text() const { return type == Type::String ? string : std::string(); }
    double Number() const { return type == Type::Number ? number : 0; }
};
bool Parse(std::string_view text, Value& out);

}  // namespace ae::json
