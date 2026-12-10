// ActivityManager.h — priority-based activity engine.
//
// Replaces the hard-coded `if` order in ChooseActivities() with data:
// every activity has an id, a type, a configurable priority, a lifecycle
// (created / updated / expires), a lifetime policy (transient or persistent)
// and can be dismissed or suspended. Rendering asks for Ranked(): element 0
// is the primary pill, the rest are secondary indicators.
//
// Two ways in:
//  - Sync(): built-in sources (media, volume, battery, ...) are re-declared
//    from the current snapshot; anything a source no longer reports is removed.
//  - Post()/Update()/Complete()/Cancel(): explicit lifecycle, for activities
//    that come from outside (Live Activities API, plugins).
//
// No Win32/Direct2D dependency; thread-safe (one internal mutex).
#pragma once

#include <cstddef>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace Activities {

enum class Lifetime {
    Transient,   // alert-like: expires, can be dismissed (volume, notification, device)
    Persistent,  // ongoing: stays until its source ends (media, timer, download)
};

enum class Origin { Source, Posted };

struct Activity {
    std::string id;
    int type = 0;              // caller's type id (IslandKind for built-ins)
    int priority = 0;          // lower = more important
    double createdAt = 0;      // seconds, caller's clock
    double updatedAt = 0;
    double expiresAt = 0;      // 0 = no expiry
    Lifetime lifetime = Lifetime::Transient;
    Origin origin = Origin::Source;
    double revision = 0;       // changes when the source reports a *new* occurrence
    bool suspended = false;
    // Posted activities only (Live Activities API); built-ins render from their own state.
    std::string title, subtitle;
    int progress = -1;         // 0..100, -1 = none
};

struct SourceCandidate {
    int type = 0;
    std::string id;
    double expiresAt = 0;
    Lifetime lifetime = Lifetime::Transient;
    double revision = 0;       // e.g. the event's expiresAt; equal revision = same occurrence
};

class ActivityManager {
public:
    explicit ActivityManager(size_t capacity = 64);

    // Priorities: defaults come from the host, overrides from settings.
    void SetDefaultPriority(int type, int priority);
    void SetPriorityOverride(int type, int priority);
    void ClearPriorityOverrides();
    int PriorityOf(int type) const;

    // Reconciles built-in sources. New ids / new revisions are (re)created;
    // source activities missing from `live` are removed. Posted ones are untouched.
    void Sync(const std::vector<SourceCandidate>& live, double now);

    // Explicit lifecycle. Post fails (false) when the id exists with another
    // origin, or when the engine is full of higher-priority/persistent work.
    bool Post(Activity activity, double now);
    bool Update(const std::string& id, const std::string& title, const std::string& subtitle, int progress,
                double expiresAt, double now);
    bool Complete(const std::string& id);  // finished normally
    bool Cancel(const std::string& id);    // abandoned

    // Hides a transient activity until its source reports a new occurrence.
    // Persistent activities cannot be dismissed (returns false).
    bool Dismiss(const std::string& id);
    bool Suspend(const std::string& id);
    bool Resume(const std::string& id);

    // Visible activities, most important first: priority, then most recently
    // updated, then id (deterministic). Expired posted activities are purged.
    std::vector<Activity> Ranked(double now);
    std::vector<Activity> All() const;  // including suspended/dismissed (diagnostics)
    size_t Size() const;

private:
    struct Entry {
        Activity a;
        bool dismissed = false;
        double dismissedRevision = 0;
    };
    bool EnsureRoomLocked(int incomingPriority);
    int PriorityLocked(int type) const;

    mutable std::mutex mutex_;
    size_t capacity_;
    std::map<std::string, Entry> entries_;
    std::map<int, int> defaults_, overrides_;
};

}  // namespace Activities
