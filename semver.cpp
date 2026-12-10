// semver.cpp — see semver.h.
#include "semver.h"

#include <cctype>

namespace SemVer {
namespace {

bool IsNumeric(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!isdigit((unsigned char)c)) return false;
    return true;
}

bool ParseNumber(const std::string& s, int* out) {
    if (!IsNumeric(s) || s.size() > 9 || (s.size() > 1 && s[0] == '0')) return false;
    *out = std::stoi(s);
    return true;
}

std::vector<std::string> Split(const std::string& s, char sep) {
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        size_t p = s.find(sep, start);
        parts.push_back(s.substr(start, p == std::string::npos ? std::string::npos : p - start));
        if (p == std::string::npos) break;
        start = p + 1;
    }
    return parts;
}

}  // namespace

std::string Version::ToString() const {
    std::string s = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
    for (size_t i = 0; i < pre.size(); ++i) s += (i == 0 ? "-" : ".") + pre[i];
    return s;
}

bool Parse(const std::string& textIn, Version* out) {
    if (textIn.empty() || textIn.size() > 64) return false;
    std::string text = textIn;
    if (text[0] == 'v' || text[0] == 'V') text = text.substr(1);
    size_t plus = text.find('+');
    if (plus != std::string::npos) text = text.substr(0, plus);
    std::string core = text, pre;
    size_t dash = text.find('-');
    if (dash != std::string::npos) {
        core = text.substr(0, dash);
        pre = text.substr(dash + 1);
        if (pre.empty()) return false;
    }
    auto nums = Split(core, '.');
    Version v;
    if (nums.size() != 3 || !ParseNumber(nums[0], &v.major) || !ParseNumber(nums[1], &v.minor) ||
        !ParseNumber(nums[2], &v.patch)) {
        return false;
    }
    if (!pre.empty()) {
        for (const auto& id : Split(pre, '.')) {
            if (id.empty()) return false;
            for (char c : id)
                if (!(isalnum((unsigned char)c) || c == '-')) return false;
            if (IsNumeric(id) && id.size() > 1 && id[0] == '0') return false;
            v.pre.push_back(id);
        }
    }
    *out = v;
    return true;
}

int Compare(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    if (a.pre.empty() || b.pre.empty()) {
        if (a.pre.empty() && b.pre.empty()) return 0;
        return a.pre.empty() ? 1 : -1;  // a release outranks its pre-releases
    }
    for (size_t i = 0; i < a.pre.size() && i < b.pre.size(); ++i) {
        const std::string &x = a.pre[i], &y = b.pre[i];
        const bool xn = IsNumeric(x), yn = IsNumeric(y);
        if (xn && yn) {
            if (x.size() != y.size()) return x.size() < y.size() ? -1 : 1;
            if (x != y) return x < y ? -1 : 1;
        } else if (xn != yn) {
            return xn ? -1 : 1;  // numeric identifiers have lower precedence
        } else if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    if (a.pre.size() != b.pre.size()) return a.pre.size() < b.pre.size() ? -1 : 1;
    return 0;
}

}  // namespace SemVer
