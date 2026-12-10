// version.h — single source of truth for the standalone build's version.
//
// Used by the C++ sources, resources/app.rc (VERSIONINFO) and the release
// tooling (scripts/get-version.ps1 parses the DI_VERSION_* numbers). The
// string form is spelled out literally because rc.exe cannot stringize.
// version_check.cpp static_asserts that the two forms agree.
#pragma once

#define DI_VERSION_MAJOR 1
#define DI_VERSION_MINOR 5
#define DI_VERSION_PATCH 0
#define DI_VERSION_STRING "1.5.0"
#define DI_VERSION_WSTRING L"1.5.0"

// SemVer pre-release suffix without the dash ("beta.1"), set by CI for beta
// tags (v1.5.0-beta.1). Empty for stable builds. The numeric parts above stay
// the VERSIONINFO / installer version.
#ifndef DI_VERSION_PRERELEASE
#define DI_VERSION_PRERELEASE ""
#endif

// Release channel this binary was built for: "stable" or "beta".
#ifndef DI_RELEASE_CHANNEL
#define DI_RELEASE_CHANNEL "stable"
#endif

#define DI_PRODUCT_NAME "Dynamic Island for Windows"
#define DI_PRODUCT_WNAME L"Dynamic Island for Windows"
#define DI_PUBLISHER "Dynamic Island for Windows contributors"
#define DI_EXE_NAME "dynamic-island.exe"

// Per-user identifiers (registry value names, window class, mutex).
#define DI_APP_ID L"DynamicIslandForWindows"
#define DI_HOST_WINDOW_CLASS L"DynamicIslandHostWindow"
#define DI_INSTANCE_MUTEX L"DynamicIslandForWindows_Standalone"
#define DI_ACTIVATE_MESSAGE L"DynamicIslandForWindows.Activate"

// GitHub repository ("owner/name") whose Releases carry release-manifest.json.
// Empty = update checks disabled in this build (Settings > System says so).
// Release builds set it with /DDI_UPDATE_REPO=L\"owner/name\" or by editing here.
#ifndef DI_UPDATE_REPO
#define DI_UPDATE_REPO L""
#endif

// Settings schema written to settings.ini as Meta.SchemaVersion. Bump when a
// key changes meaning in a way older builds would misread.
#define DI_SETTINGS_SCHEMA_VERSION 1
