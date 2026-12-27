// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"

#include "json.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::events {

namespace {

using json = nlohmann::json;

} // namespace

const char* severityLabel(EventSeverity s) {
    switch (s) {
    case EventSeverity::Info: return "info";
    case EventSeverity::Success: return "success";
    case EventSeverity::Warning: return "warning";
    case EventSeverity::Error: return "error";
    case EventSeverity::Critical: return "critical";
    }
    return "info";
}

const char* categoryLabel(EventCategory c) {
    switch (c) {
    case EventCategory::Activity: return "activity";
    case EventCategory::Problem: return "problem";
    case EventCategory::Extension: return "extension";
    case EventCategory::Toolchain: return "toolchain";
    case EventCategory::Ai: return "ai";
    case EventCategory::Job: return "job";
    case EventCategory::System: return "system";
    }
    return "activity";
}

std::string PulseEvent::toJson(const PulseEvent& ev) {
    json doc = {
        {"id", ev.id},
        {"source", ev.source},
        {"category", static_cast<int>(ev.category)},
        {"severity", static_cast<int>(ev.severity)},
        {"code", ev.code},
        {"title", ev.title},
        {"message", ev.message},
        {"workspace", ev.workspace},
        {"correlationId", ev.correlationId},
        {"parentEventId", ev.parentEventId},
        {"resourceFile", ev.resourceFile},
        {"resourceLine", ev.resourceLine},
        {"actions", ev.actions},
        {"dedupKey", ev.dedupKey},
        {"occurrenceCount", ev.occurrenceCount},
        {"firstSeen", ev.firstSeen},
        {"lastSeen", ev.lastSeen},
        {"acknowledged", ev.acknowledged},
        {"resolved", ev.resolved},
    };
    return doc.dump();
}

bool PulseEvent::fromJson(const std::string& line, PulseEvent& out) {
    if (line.empty()) return false;
    try {
        json doc = json::parse(line, nullptr, false);
        if (doc.is_discarded() || !doc.is_object()) return false;

        auto getStr = [&](const char* key) -> std::string {
            const auto it = doc.find(key);
            return it != doc.end() && it->is_string() ? it->get<std::string>() : std::string{};
        };
        auto getBool = [&](const char* key, bool fallback) -> bool {
            const auto it = doc.find(key);
            return it != doc.end() && it->is_boolean() ? it->get<bool>() : fallback;
        };
        auto getInt = [&](const char* key, int fallback) -> int {
            const auto it = doc.find(key);
            return it != doc.end() && it->is_number_integer() ? it->get<int>() : fallback;
        };
        auto getU64 = [&](const char* key, std::uint64_t fallback) -> std::uint64_t {
            const auto it = doc.find(key);
            if (it == doc.end()) return fallback;
            if (it->is_number_unsigned()) return it->get<std::uint64_t>();
            if (it->is_number_integer()) {
                const auto v = it->get<long long>();
                return v < 0 ? fallback : static_cast<std::uint64_t>(v);
            }
            return fallback;
        };

        PulseEvent parsed;
        parsed.id = getStr("id");
        if (parsed.id.empty()) return false;
        parsed.source = getStr("source");
        const int cat = getInt("category", 0);
        const int sev = getInt("severity", 0);
        if (cat < static_cast<int>(EventCategory::Activity) || cat > static_cast<int>(EventCategory::System)) return false;
        if (sev < static_cast<int>(EventSeverity::Info) || sev > static_cast<int>(EventSeverity::Critical)) return false;
        parsed.category = static_cast<EventCategory>(cat);
        parsed.severity = static_cast<EventSeverity>(sev);
        parsed.code = getStr("code");
        parsed.title = getStr("title");
        parsed.message = getStr("message");
        parsed.workspace = getStr("workspace");
        parsed.correlationId = getStr("correlationId");
        parsed.parentEventId = getStr("parentEventId");
        parsed.resourceFile = getStr("resourceFile");
        parsed.resourceLine = getInt("resourceLine", 0);
        if (doc.contains("actions") && doc["actions"].is_array()) {
            for (const auto& a : doc["actions"]) {
                if (a.is_string()) parsed.actions.push_back(a.get<std::string>());
            }
        }
        parsed.dedupKey = getStr("dedupKey");
        parsed.occurrenceCount = getU64("occurrenceCount", 1);
        if (parsed.occurrenceCount == 0) parsed.occurrenceCount = 1;
        parsed.firstSeen = getStr("firstSeen");
        parsed.lastSeen = getStr("lastSeen");
        parsed.acknowledged = getBool("acknowledged", false);
        parsed.resolved = getBool("resolved", false);
        parsed.forceNotify = false;
        out = std::move(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

EventHub::EventHub(std::size_t maxEvents) : maxEvents_(std::max<std::size_t>(10, maxEvents)) {}

EventHub::~EventHub() {
    closeSessionLog();
}

std::filesystem::path EventHub::defaultSessionLogPath() {
    return zd::logging::SessionLog::defaultPath();
}

bool EventHub::openSessionLog(const std::filesystem::path& filePath) {
    const auto resolved = filePath.empty() ? defaultSessionLogPath() : filePath;
    const bool ok = sessionLog_.open(resolved);
    if (!ok) {
        PulseEvent ev;
        ev.source = "ide.logging";
        ev.category = EventCategory::System;
        ev.severity = EventSeverity::Warning;
        ev.code = "SESSION_LOG_OPEN_FAILED";
        ev.title = "Session log could not be opened";
        ev.message = "Failed to open per-session log at " + resolved.string() +
                     "; check directory permissions or disk space.";
        ev.actions = {"open_log"};
        ev.dedupKey = "ide.session.log.open.failed";
        publish(std::move(ev));
    } else {
        resolveByCodePrefix("SESSION_LOG_OPEN_FAILED");
    }
    return ok;
}

void EventHub::closeSessionLog() {
    sessionLog_.close();
}

bool EventHub::sessionLogOpen() const {
    return sessionLog_.isOpen();
}

void EventHub::flushSessionLog() {
    sessionLog_.flush();
}

std::filesystem::path EventHub::sessionLogPath() const {
    return sessionLog_.filePath();
}

std::uint64_t EventHub::sessionLogEntryCount() const {
    return sessionLog_.entryCount();
}

void EventHub::writeSessionLogLineLocked(const PulseEvent& ev, const std::string& timestamp) {
    zd::logging::Record record;
    record.timestamp = timestamp;
    switch (ev.severity) {
    case EventSeverity::Info: record.level = zd::logging::Level::Info; break;
    case EventSeverity::Success: record.level = zd::logging::Level::Success; break;
    case EventSeverity::Warning: record.level = zd::logging::Level::Warning; break;
    case EventSeverity::Error: record.level = zd::logging::Level::Error; break;
    case EventSeverity::Critical: record.level = zd::logging::Level::Critical; break;
    }
    record.severity = severityLabel(ev.severity);
    record.category = categoryLabel(ev.category);
    record.source = ev.source;
    record.code = ev.code;
    record.title = ev.title;
    record.message = ev.message;
    record.eventId = ev.id;
    record.workspace = ev.workspace;
    record.correlationId = ev.correlationId;
    record.parentEventId = ev.parentEventId;
    record.dedupKey = ev.dedupKey;
    record.occurrenceCount = ev.occurrenceCount;
    record.resourceFile = ev.resourceFile;
    record.resourceLine = ev.resourceLine;
    record.actions = ev.actions;
    record.acknowledged = ev.acknowledged;
    record.resolved = ev.resolved;
    sessionLog_.write(record);
}

std::string EventHub::isoTimestampNow() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &tt);
#else
    gmtime_r(&tt, &utc);
#endif
    std::ostringstream oss;
    oss << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return oss.str();
}

std::string EventHub::publish(PulseEvent ev) {
    const std::string now = isoTimestampNow();
    std::lock_guard<std::mutex> lock(mutex_);

    const bool isIssue = static_cast<int>(ev.severity) >= static_cast<int>(EventSeverity::Warning);
    const bool storeInCenter = isIssue || ev.forceNotify;

    if (!storeInCenter) {
        if (ev.id.empty()) ev.id = "ev-" + std::to_string(nextSeq_++);
        if (ev.firstSeen.empty()) ev.firstSeen = now;
        ev.lastSeen = now;
        if (ev.occurrenceCount == 0) ev.occurrenceCount = 1;
        writeSessionLogLineLocked(ev, now);
        return ev.id;
    }

    if (!ev.dedupKey.empty()) {
        for (auto& existing : events_) {
            if (existing.dedupKey == ev.dedupKey && !existing.resolved) {
                existing.occurrenceCount += 1;
                existing.lastSeen = now;
                if (!ev.title.empty()) existing.title = ev.title;
                if (!ev.message.empty()) existing.message = ev.message;
                if (!ev.resourceFile.empty()) {
                    existing.resourceFile = ev.resourceFile;
                    existing.resourceLine = ev.resourceLine;
                }
                if (static_cast<int>(ev.severity) > static_cast<int>(existing.severity)) {
                    existing.severity = ev.severity;
                    existing.acknowledged = false;
                }
                ev.id = existing.id;
                ev.lastSeen = now;
                ev.occurrenceCount = existing.occurrenceCount;
                ev.acknowledged = existing.acknowledged;
                writeSessionLogLineLocked(ev, now);
                return existing.id;
            }
        }
    }

    if (ev.id.empty()) {
        ev.id = "ev-" + std::to_string(nextSeq_++);
    }
    if (ev.firstSeen.empty()) ev.firstSeen = now;
    ev.lastSeen = now;
    if (ev.occurrenceCount == 0) ev.occurrenceCount = 1;

    const std::string assigned = ev.id;
    events_.push_back(ev);
    if (events_.size() > maxEvents_) {
        events_.erase(events_.begin(), events_.begin() + static_cast<std::ptrdiff_t>(events_.size() - maxEvents_));
    }
    writeSessionLogLineLocked(ev, now);
    return assigned;
}

std::vector<PulseEvent> EventHub::events(bool includeResolved) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (includeResolved) return events_;
    std::vector<PulseEvent> out;
    for (const auto& e : events_) {
        if (!e.resolved) out.push_back(e);
    }
    return out;
}

std::vector<PulseEvent> EventHub::byCategory(EventCategory cat) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<PulseEvent> out;
    for (const auto& e : events_) {
        if (e.category == cat) out.push_back(e);
    }
    return out;
}

std::vector<PulseEvent> EventHub::consequencesOf(const std::string& parentId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<PulseEvent> out;
    for (const auto& e : events_) {
        if (e.parentEventId == parentId) out.push_back(e);
    }
    return out;
}

std::string EventHub::activeIncidentId(const std::string& correlationId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = events_.rbegin(); it != events_.rend(); ++it) {
        if (it->resolved) continue;
        if (!it->parentEventId.empty()) continue;
        if (it->severity < EventSeverity::Error) continue;
        if (!correlationId.empty() && it->correlationId != correlationId) continue;
        return it->id;
    }
    return {};
}

std::size_t EventHub::unreadCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (const auto& e : events_) {
        if (!e.acknowledged && !e.resolved) ++count;
    }
    return count;
}

std::size_t EventHub::totalCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return events_.size();
}

bool EventHub::acknowledge(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& e : events_) {
        if (e.id == id) {
            e.acknowledged = true;
            return true;
        }
    }
    return false;
}

void EventHub::acknowledgeAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& e : events_) {
        e.acknowledged = true;
    }
}

bool EventHub::dismiss(const std::string& id) {
    if (id.empty()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    const std::size_t before = events_.size();
    events_.erase(std::remove_if(events_.begin(), events_.end(),
                                 [&](const PulseEvent& e) { return e.id == id; }),
                  events_.end());
    if (events_.size() == before) return false;
    // Promote any child events whose root cause was dismissed so they remain visible
    for (auto& e : events_) {
        if (e.parentEventId == id) e.parentEventId.clear();
    }
    return true;
}

std::size_t EventHub::clearAcknowledged() {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::size_t before = events_.size();
    events_.erase(std::remove_if(events_.begin(), events_.end(),
                                 [](const PulseEvent& e) { return e.acknowledged || e.resolved; }),
                  events_.end());
    // Clear dangling parent pointers
    for (auto& e : events_) {
        if (e.parentEventId.empty()) continue;
        bool parentAlive = false;
        for (const auto& p : events_) {
            if (p.id == e.parentEventId) { parentAlive = true; break; }
        }
        if (!parentAlive) e.parentEventId.clear();
    }
    return before - events_.size();
}

bool EventHub::resolve(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& e : events_) {
        if (e.id == id) {
            e.resolved = true;
            e.acknowledged = true;
            return true;
        }
    }
    return false;
}

std::size_t EventHub::resolveByCodePrefix(const std::string& codePrefix) {
    if (codePrefix.empty()) return 0;
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (auto& e : events_) {
        if (!e.resolved && e.code.rfind(codePrefix, 0) == 0) {
            e.resolved = true;
            e.acknowledged = true;
            ++count;
        }
    }
    return count;
}

void EventHub::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    events_.clear();
}

bool EventHub::saveJournal(const std::filesystem::path& filePath) const {
    std::error_code ec;
    if (filePath.has_parent_path()) {
        std::filesystem::create_directories(filePath.parent_path(), ec);
    }
    std::vector<PulseEvent> snap;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& e : events_) {
            if (static_cast<int>(e.severity) >= static_cast<int>(EventSeverity::Warning)) {
                snap.push_back(e);
            }
        }
    }
    const auto tmp = filePath.string() + ".zd-tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        for (const auto& e : snap) {
            out << PulseEvent::toJson(e) << "\n";
        }
        out.flush();
        if (!out) return false;
    }
#ifdef _WIN32
    return MoveFileExW(std::filesystem::path(tmp).c_str(),
                       filePath.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
#else
    std::filesystem::rename(tmp, filePath, ec);
    return !ec;
#endif
}

bool EventHub::loadJournal(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::vector<PulseEvent> loaded;
    std::string line;
    std::uint64_t maxSeq = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        PulseEvent ev;
        if (!PulseEvent::fromJson(line, ev)) continue;
        // Only issues belong in the notification centre; legacy journals may
        // still contain Info/Success chatter that now lives in the session log.
        if (static_cast<int>(ev.severity) < static_cast<int>(EventSeverity::Warning)) continue;
        if (ev.id.rfind("ev-", 0) == 0) {
            const std::uint64_t n = std::strtoull(ev.id.c_str() + 3, nullptr, 10);
            if (n > maxSeq) maxSeq = n;
        }
        loaded.push_back(std::move(ev));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<PulseEvent> sessionLocal;
    for (const auto& e : events_) {
        if (e.forceNotify) sessionLocal.push_back(e);
    }
    events_ = std::move(loaded);
    // Restore session-only forced summaries (e.g. "N extensions loaded") that
    // were emitted this run and are not persisted to the workspace journal.
    for (const auto& e : sessionLocal) {
        const bool dup = std::any_of(events_.begin(), events_.end(),
                                     [&](const PulseEvent& x) { return x.id == e.id || (!e.dedupKey.empty() && x.dedupKey == e.dedupKey && !x.resolved); });
        if (!dup) events_.push_back(e);
    }
    if (maxSeq + 1 > nextSeq_) nextSeq_ = maxSeq + 1;
    if (events_.size() > maxEvents_) {
        events_.erase(events_.begin(), events_.begin() + static_cast<std::ptrdiff_t>(events_.size() - maxEvents_));
    }
    return true;
}

} // namespace zd::events
