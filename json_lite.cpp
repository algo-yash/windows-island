// json_lite.cpp — see json_lite.h.
#include "json_lite.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

namespace JsonLite {

const Value* Value::Get(const std::string& key) const {
    if (type != Type::Object) return nullptr;
    for (const auto& kv : object)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

namespace {

struct Parser {
    const std::string& s;
    size_t i = 0;
    size_t maxDepth;
    std::string err;

    void Ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }
    bool Fail(const char* msg) {
        if (err.empty()) err = std::string(msg) + " at offset " + std::to_string(i);
        return false;
    }
    bool Lit(const char* word) {
        size_t n = strlen(word);
        if (s.compare(i, n, word) != 0) return Fail("invalid literal");
        i += n;
        return true;
    }
    static void AppendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) {
            out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F));
        } else {
            out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F));
        }
    }
    bool Hex4(unsigned* cp) {
        if (i + 4 > s.size()) return Fail("truncated \\u escape");
        unsigned v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
            else return Fail("bad \\u escape");
        }
        *cp = v;
        return true;
    }
    bool String(std::string* out) {
        ++i;  // opening quote
        while (i < s.size()) {
            unsigned char c = (unsigned char)s[i];
            if (c == '"') { ++i; return true; }
            if (c < 0x20) return Fail("control character in string");
            if (c != '\\') { *out += (char)c; ++i; continue; }
            if (++i >= s.size()) break;
            char e = s[i++];
            switch (e) {
                case '"': *out += '"'; break;
                case '\\': *out += '\\'; break;
                case '/': *out += '/'; break;
                case 'b': *out += '\b'; break;
                case 'f': *out += '\f'; break;
                case 'n': *out += '\n'; break;
                case 'r': *out += '\r'; break;
                case 't': *out += '\t'; break;
                case 'u': {
                    unsigned cp;
                    if (!Hex4(&cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        unsigned lo;
                        if (i + 2 > s.size() || s[i] != '\\' || s[i + 1] != 'u') return Fail("unpaired surrogate");
                        i += 2;
                        if (!Hex4(&lo) || lo < 0xDC00 || lo > 0xDFFF) return Fail("unpaired surrogate");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return Fail("unpaired surrogate");
                    }
                    AppendUtf8(*out, cp);
                    break;
                }
                default: return Fail("bad escape");
            }
        }
        return Fail("unterminated string");
    }
    bool Number(double* out) {
        size_t start = i;
        if (s[i] == '-') ++i;
        if (i >= s.size()) return Fail("bad number");
        if (s[i] == '0') ++i;
        else if (s[i] >= '1' && s[i] <= '9') while (i < s.size() && isdigit((unsigned char)s[i])) ++i;
        else return Fail("bad number");
        if (i < s.size() && s[i] == '.') {
            ++i;
            if (i >= s.size() || !isdigit((unsigned char)s[i])) return Fail("bad number");
            while (i < s.size() && isdigit((unsigned char)s[i])) ++i;
        }
        if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
            ++i;
            if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
            if (i >= s.size() || !isdigit((unsigned char)s[i])) return Fail("bad number");
            while (i < s.size() && isdigit((unsigned char)s[i])) ++i;
        }
        *out = strtod(s.substr(start, i - start).c_str(), nullptr);
        return true;
    }
    bool ParseValue(Value* v, size_t depth) {
        if (depth > maxDepth) return Fail("nesting too deep");
        Ws();
        if (i >= s.size()) return Fail("unexpected end");
        char c = s[i];
        if (c == '{') {
            v->type = Value::Type::Object;
            ++i;
            Ws();
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            for (;;) {
                Ws();
                if (i >= s.size() || s[i] != '"') return Fail("expected key");
                std::string key;
                if (!String(&key)) return false;
                Ws();
                if (i >= s.size() || s[i] != ':') return Fail("expected ':'");
                ++i;
                Value child;
                if (!ParseValue(&child, depth + 1)) return false;
                v->object.emplace_back(std::move(key), std::move(child));
                Ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; return true; }
                return Fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            v->type = Value::Type::Array;
            ++i;
            Ws();
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            for (;;) {
                Value child;
                if (!ParseValue(&child, depth + 1)) return false;
                v->array.push_back(std::move(child));
                Ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; return true; }
                return Fail("expected ',' or ']'");
            }
        }
        if (c == '"') { v->type = Value::Type::String; return String(&v->string); }
        if (c == 't') { v->type = Value::Type::Bool; v->boolean = true; return Lit("true"); }
        if (c == 'f') { v->type = Value::Type::Bool; return Lit("false"); }
        if (c == 'n') { v->type = Value::Type::Null; return Lit("null"); }
        if (c == '-' || (c >= '0' && c <= '9')) { v->type = Value::Type::Number; return Number(&v->number); }
        return Fail("unexpected character");
    }
};

}  // namespace

bool Parse(const std::string& text, Value* out, std::string* err, size_t maxDepth) {
    Parser p{text, 0, maxDepth, {}};
    size_t start = 0;
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) {
        start = 3;  // tolerate a UTF-8 BOM
    }
    p.i = start;
    *out = Value{};
    bool ok = p.ParseValue(out, 0);
    if (ok) {
        p.Ws();
        if (p.i != text.size()) ok = p.Fail("trailing characters");
    }
    if (!ok && err) *err = p.err;
    return ok;
}

}  // namespace JsonLite
