// ActivityManager.cpp — see ActivityManager.h.
#include "ActivityManager.h"

#include <algorithm>
#include <set>

namespace Activities {

ActivityManager::ActivityManager(size_t capacity) : capacity_(capacity ? capacity : 1) {}

void ActivityManager::SetDefaultPriority(int type, int priority) {
    std::lock_guard<std::mutex> lock(mutex_);
    defaults_[type] = priority;
}

void ActivityManager::SetPriorityOverride(int type, int priority) {
    std::lock_guard<std::mutex> lock(mutex_);
    overrides_[type] = priority;
}

void ActivityManager::ClearPriorityOverrides() {
    std::lock_guard<std::mutex> lock(mutex_);
    overrides_.clear();
}

int ActivityManager::PriorityLocked(int type) const {
    auto o = overrides_.find(type);
    if (o != overrides_.end()) return o->second;
    auto d = defaults_.find(type);
    return d != defaults_.end() ? d->second : 1000;
}

int ActivityManager::PriorityOf(int type) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return PriorityLocked(type);
}

// Makes room for one more entry by evicting the least important transient
// activity (highest priority number, then oldest). Persistent work is never
// evicted; if only persistent or more important work remains, refuse.
bool ActivityManager::EnsureRoomLocked(int incomingPriority) {
    if (entries_.size() < capacity_) return true;
    auto victim = entries_.end();
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        const Activity& a = it->second.a;
        if (a.lifetime == Lifetime::Persistent) continue;
        const int p = PriorityLocked(a.type);
        if (victim == entries_.end()) {
            victim = it;
            continue;
        }
        const Activity& v = victim->second.a;
        const int vp = PriorityLocked(v.type);
        if (p > vp || (p == vp && a.updatedAt < v.updatedAt)) victim = it;
    }
    if (victim == entries_.end() || PriorityLocked(victim->second.a.type) < incomingPriority) return false;
    entries_.erase(victim);
    return true;
}

void ActivityManager::Sync(const std::vector<SourceCandidate>& live, double now) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::set<std::string> seen;
    for (const SourceCandidate& c : live) {
        seen.insert(c.id);
        auto it = entries_.find(c.id);
        if (it != entries_.end() && it->second.a.origin == Origin::Posted) continue;  // id owned by a posted activity
        if (it == entries_.end()) {
            if (!EnsureRoomLocked(PriorityLocked(c.type))) continue;
            Entry e;
            e.a.id = c.id;
            e.a.type = c.type;
            e.a.createdAt = e.a.updatedAt = now;
            e.a.expiresAt = c.expiresAt;
            e.a.lifetime = c.lifetime;
            e.a.origin = Origin::Source;
            e.a.revision = c.revision;
            entries_.emplace(c.id, std::move(e));
            continue;
        }
        Activity& a = it->second.a;
        if (a.revision != c.revision) {  // a new occurrence (e.g. another volume change)
            a.revision = c.revision;
            a.updatedAt = now;
        }
        a.expiresAt = c.expiresAt;
        a.lifetime = c.lifetime;
    }
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->second.a.origin == Origin::Source && !seen.count(it->first)) it = entries_.erase(it);
        else ++it;
    }
}

bool ActivityManager::Post(Activity activity, double now) {
    if (activity.id.empty()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = entries_.find(activity.id);
    if (it != entries_.end() && it->second.a.origin != Origin::Posted) return false;
    if (it == entries_.end() && !EnsureRoomLocked(PriorityLocked(activity.type))) return false;
    Entry& e = entries_[activity.id];
    const double created = (it != entries_.end()) ? e.a.createdAt : now;
    activity.origin = Origin::Posted;
    activity.createdAt = created;
    activity.updatedAt = now;
    activity.revision = now;
    e.a = std::move(activity);
    e.dismissed = false;
    return true;
}

bool ActivityManager::Update(const std::string& id, const std::string& title, const std::string& subtitle,
                             int progress, double expiresAt, double now) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.a.origin != Origin::Posted) return false;
    Activity& a = it->second.a;
    a.title = title;
    a.subtitle = subtitle;
    a.progress = progress;
    a.expiresAt = expiresAt;
    a.updatedAt = now;
    return true;
}

bool ActivityManager::Complete(const std::string& id) { return Cancel(id); }

bool ActivityManager::Cancel(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.a.origin != Origin::Posted) return false;
    entries_.erase(it);
    return true;
}

bool ActivityManager::Dismiss(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.a.lifetime != Lifetime::Transient) return false;
    it->second.dismissed = true;
    it->second.dismissedRevision = it->second.a.revision;
    return true;
}

bool ActivityManager::Suspend(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = entries_.find(id);
    if (it == entries_.end()) return false;
    it->second.a.suspended = true;
    return true;
}

bool ActivityManager::Resume(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = entries_.find(id);
    if (it == entries_.end()) return false;
    it->second.a.suspended = false;
    return true;
}

std::vector<Activity> ActivityManager::Ranked(double now) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Activity> out;
    for (auto it = entries_.begin(); it != entries_.end();) {
        Entry& e = it->second;
        const bool expired = e.a.expiresAt > 0 && now >= e.a.expiresAt;
        if (expired && e.a.origin == Origin::Posted) {
            it = entries_.erase(it);
            continue;
        }
        if (e.dismissed && e.a.revision != e.dismissedRevision) e.dismissed = false;  // new occurrence
        if (!expired && !e.dismissed && !e.a.suspended) {
            out.push_back(e.a);
            out.back().priority = PriorityLocked(e.a.type);
        }
        ++it;
    }
    std::sort(out.begin(), out.end(), [](const Activity& x, const Activity& y) {
        if (x.priority != y.priority) return x.priority < y.priority;
        if (x.updatedAt != y.updatedAt) return x.updatedAt > y.updatedAt;
        return x.id < y.id;
    });
    return out;
}

std::vector<Activity> ActivityManager::All() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Activity> out;
    for (const auto& kv : entries_) out.push_back(kv.second.a);
    return out;
}

size_t ActivityManager::Size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
}

}  // namespace Activities
