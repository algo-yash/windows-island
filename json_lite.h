// json_lite.h — small, strict JSON parser (RFC 8259) for update manifests and
// the GitHub releases API. Depth- and size-limited; no external dependency.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace JsonLite {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool boolean = false;
    double number = 0;
    std::string string;  // UTF-8
    std::vector<Value> array;
    std::vector<std::pair<std::string, Value>> object;

    const Value* Get(const std::string& key) const;  // object member or nullptr
    bool IsString() const { return type == Type::String; }
    bool IsObject() const { return type == Type::Object; }
    bool IsArray() const { return type == Type::Array; }
};

// Rejects trailing garbage, duplicate-free is not enforced (last wins on Get is
// NOT guaranteed — Get returns the first match).
bool Parse(const std::string& text, Value* out, std::string* err, size_t maxDepth = 32);

}  // namespace JsonLite
