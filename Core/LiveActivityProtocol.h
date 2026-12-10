// LiveActivityProtocol.h — JSON protocol for the Live Activities API.
//
// One request per pipe message (UTF-8 JSON object, at most 8 KB):
//   {"op":"create","id":"build-001","title":"Building application",
//    "subtitle":"Release configuration","progress":67,"priority":2,"persistent":true}
//   {"op":"update","id":"build-001","progress":80}
//   {"op":"complete","id":"build-001"}      {"op":"cancel","id":"build-001"}
//   {"op":"ping"}
// Response (one message): {"ok":true} or {"ok":false,"error":"..."}
//
// Fields: id [A-Za-z0-9._-]{1,64}; title <=80 chars (required for create);
// subtitle <=120; progress 0..100 (omit for none); priority 0..6 (P0 critical …
// P6 lowest, default 4); persistent (default true): false makes it a transient
// alert shown for ttl_seconds (default 8, max 3600); ttl_seconds also expires
// a persistent activity. Unknown fields are rejected (catches typos).
#pragma once

#include <string>

#include "ActivityManager.h"

namespace LiveActivities {

constexpr int kTypeBase = 1000;          // activity type = kTypeBase + priority level
constexpr int kMaxExternalActivities = 16;
constexpr size_t kMaxMessageBytes = 8192;

struct Request {
    std::string op;
    std::string id;
    std::string title, subtitle;
    bool hasTitle = false, hasSubtitle = false, hasProgress = false;
    int progress = -1;
    int priority = 4;
    bool persistent = true;
    double ttlSeconds = 0;
};

bool ParseRequest(const std::string& json, Request* out, std::string* error);

// Engine priority for a P0..P6 level, placed among the built-ins
// (P0 above everything, P2 with timers, P3 with media, P4 with downloads,
// P5 with notifications, P6 below media).
int EnginePriorityForLevel(int level);
void RegisterDefaultPriorities(Activities::ActivityManager& engine);

// Applies a request; returns the JSON response. `changed` is set when the
// visible state may have changed.
std::string Apply(const Request& req, Activities::ActivityManager& engine, double now, bool* changed);
std::string HandleMessage(const std::string& message, Activities::ActivityManager& engine, double now, bool* changed);

std::string EngineId(const std::string& clientId);  // "ext:" + id

}  // namespace LiveActivities
