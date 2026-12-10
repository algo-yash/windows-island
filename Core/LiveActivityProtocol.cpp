// LiveActivityProtocol.cpp — see LiveActivityProtocol.h.
#include "LiveActivityProtocol.h"

#include <windows.h>

#include <set>

#include "../json_lite.h"

namespace LiveActivities {
namespace {

std::string ErrorJson(const std::string& msg) {
    std::string out = "{\"ok\":false,\"error\":\"";
    for (char c : msg) {
        if (c == '"' || c == '\\') out += '\\';
        if ((unsigned char)c >= 0x20) out += c;
    }
    return out + "\"}";
}

bool ValidText(const std::string& s, size_t maxChars) {
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    if (!s.empty() && n == 0) return false;  // not UTF-8
    if ((size_t)n > maxChars) return false;
    for (unsigned char c : s)
        if (c < 0x20 || c == 0x7f) return false;
    return true;
}

bool ValidId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id)
        if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-')) return false;
    return true;
}

}  // namespace

std::string EngineId(const std::string& clientId) { return "ext:" + clientId; }

int EnginePriorityForLevel(int level) {
    static const int map[7] = {1, 15, 128, 138, 118, 98, 150};
    return map[level < 0 ? 0 : (level > 6 ? 6 : level)];
}

void RegisterDefaultPriorities(Activities::ActivityManager& engine) {
    for (int l = 0; l <= 6; ++l) engine.SetDefaultPriority(kTypeBase + l, EnginePriorityForLevel(l));
}

bool ParseRequest(const std::string& json, Request* out, std::string* error) {
    auto fail = [&](const std::string& m) {
        *error = m;
        return false;
    };
    if (json.size() > kMaxMessageBytes) return fail("message too large");
    JsonLite::Value root;
    std::string jerr;
    if (!JsonLite::Parse(json, &root, &jerr, 4)) return fail("invalid JSON: " + jerr);
    if (!root.IsObject()) return fail("request must be a JSON object");
    static const std::set<std::string> known = {"op", "id", "title", "subtitle", "progress", "priority", "persistent", "ttl_seconds", "type"};
    Request r;
    for (const auto& kv : root.object) {
        if (!known.count(kv.first)) return fail("unknown field \"" + kv.first + "\"");
        const JsonLite::Value& v = kv.second;
        const std::string& k = kv.first;
        if (k == "op" || k == "id" || k == "title" || k == "subtitle" || k == "type") {
            if (!v.IsString()) return fail("\"" + k + "\" must be a string");
            if (k == "op") r.op = v.string;
            else if (k == "id") r.id = v.string;
            else if (k == "title") { r.title = v.string; r.hasTitle = true; }
            else if (k == "subtitle") { r.subtitle = v.string; r.hasSubtitle = true; }
            // "type" is accepted for forward compatibility (e.g. "progress"); rendering is generic today.
        } else if (k == "progress" || k == "priority" || k == "ttl_seconds") {
            if (v.type != JsonLite::Value::Type::Number) return fail("\"" + k + "\" must be a number");
            if (k == "progress") {
                if (v.number < 0 || v.number > 100) return fail("\"progress\" must be 0..100");
                r.progress = (int)v.number;
                r.hasProgress = true;
            } else if (k == "priority") {
                if (v.number < 0 || v.number > 6 || v.number != (int)v.number) return fail("\"priority\" must be an integer 0..6");
                r.priority = (int)v.number;
            } else {
                if (v.number < 0 || v.number > 3600) return fail("\"ttl_seconds\" must be 0..3600");
                r.ttlSeconds = v.number;
            }
        } else if (k == "persistent") {
            if (v.type != JsonLite::Value::Type::Bool) return fail("\"persistent\" must be true or false");
            r.persistent = v.boolean;
        }
    }
    static const std::set<std::string> ops = {"create", "update", "complete", "cancel", "ping"};
    if (!ops.count(r.op)) return fail("\"op\" must be create, update, complete, cancel or ping");
    if (r.op != "ping" && !ValidId(r.id)) return fail("\"id\" must be 1-64 characters of A-Z a-z 0-9 . _ -");
    if (r.op == "create" && (!r.hasTitle || r.title.empty())) return fail("\"title\" is required for create");
    if (r.hasTitle && !ValidText(r.title, 80)) return fail("\"title\" must be at most 80 characters of text");
    if (r.hasSubtitle && !ValidText(r.subtitle, 120)) return fail("\"subtitle\" must be at most 120 characters of text");
    *out = r;
    return true;
}

std::string Apply(const Request& r, Activities::ActivityManager& engine, double now, bool* changed) {
    *changed = false;
    if (r.op == "ping") return "{\"ok\":true}";
    const std::string id = EngineId(r.id);
    if (r.op == "complete" || r.op == "cancel") {
        const bool ok = r.op == "complete" ? engine.Complete(id) : engine.Cancel(id);
        *changed = ok;
        return ok ? "{\"ok\":true}" : ErrorJson("no such activity");
    }
    // Existing posted activity with this id?
    Activities::Activity existing;
    bool exists = false;
    size_t external = 0;
    for (const auto& a : engine.All()) {
        if (a.origin != Activities::Origin::Posted) continue;
        ++external;
        if (a.id == id) {
            existing = a;
            exists = true;
        }
    }
    if (r.op == "update") {
        if (!exists) return ErrorJson("no such activity");
        const double expires = r.ttlSeconds > 0 ? now + r.ttlSeconds : existing.expiresAt;
        const bool ok = engine.Update(id, r.hasTitle ? r.title : existing.title, r.hasSubtitle ? r.subtitle : existing.subtitle,
                                      r.hasProgress ? r.progress : existing.progress, expires, now);
        *changed = ok;
        return ok ? "{\"ok\":true}" : ErrorJson("update failed");
    }
    // create (also replaces an existing activity with the same id)
    if (!exists && external >= (size_t)kMaxExternalActivities) return ErrorJson("too many activities (limit 16)");
    Activities::Activity a;
    a.id = id;
    a.type = kTypeBase + r.priority;
    a.title = r.title;
    a.subtitle = r.subtitle;
    a.progress = r.hasProgress ? r.progress : -1;
    a.lifetime = r.persistent ? Activities::Lifetime::Persistent : Activities::Lifetime::Transient;
    const double ttl = r.ttlSeconds > 0 ? r.ttlSeconds : (r.persistent ? 0 : 8);
    a.expiresAt = ttl > 0 ? now + ttl : 0;
    if (!engine.Post(a, now)) return ErrorJson("the island is full of more important activities");
    *changed = true;
    return "{\"ok\":true}";
}

std::string HandleMessage(const std::string& message, Activities::ActivityManager& engine, double now, bool* changed) {
    *changed = false;
    Request r;
    std::string err;
    if (!ParseRequest(message, &r, &err)) return ErrorJson(err);
    return Apply(r, engine, now, changed);
}

}  // namespace LiveActivities
