// semver.h — Semantic Versioning 2.0.0 parsing and precedence.
#pragma once

#include <string>
#include <vector>

namespace SemVer {

struct Version {
    int major = 0, minor = 0, patch = 0;
    std::vector<std::string> pre;  // "beta.2" -> {"beta", "2"}; empty = release
    bool IsPrerelease() const { return !pre.empty(); }
    std::string ToString() const;
};

// Accepts "1.4.0", "v1.4.0", "1.5.0-beta.2", "1.5.0+build.7" (build metadata ignored).
bool Parse(const std::string& text, Version* out);
// <0, 0, >0 per SemVer precedence (1.0.0-alpha < 1.0.0-alpha.1 < 1.0.0-beta < 1.0.0).
int Compare(const Version& a, const Version& b);

}  // namespace SemVer
