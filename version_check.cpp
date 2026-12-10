// version_check.cpp — compile-time check that version.h's numeric and string
// forms agree, plus the runtime accessors used by the UI and updater.
#include "version.h"

#include <string>

namespace {

constexpr bool StrEq(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

#define DI_STR2(x) #x
#define DI_STR(x) DI_STR2(x)
static_assert(StrEq(DI_VERSION_STRING,
                    DI_STR(DI_VERSION_MAJOR) "." DI_STR(DI_VERSION_MINOR) "." DI_STR(DI_VERSION_PATCH)),
              "version.h: DI_VERSION_STRING does not match DI_VERSION_MAJOR/MINOR/PATCH");

}  // namespace

const wchar_t* DiVersionString() { return DI_VERSION_WSTRING; }

// Full SemVer, e.g. "1.5.0" or "1.5.0-beta.1" (what the updater compares).
std::string DiFullVersion() {
    std::string v = DI_VERSION_STRING;
    if (DI_VERSION_PRERELEASE[0]) v += std::string("-") + DI_VERSION_PRERELEASE;
    return v;
}

const wchar_t* DiArchitecture() {
#if defined(_M_ARM64)
    return L"arm64";
#elif defined(_M_X64)
    return L"x64";
#else
    return L"x86";
#endif
}
