// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"

#include "json.hpp"

#include <algorithm>
#include <chrono>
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
    json doc = json::parse(line, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return false;

    out.id = doc.value("id", std::string{});
    out.source = doc.value("source", std::string{});
    out.category = static_cast<EventCategory>(doc.value("category", 0));
    out.severity = static_cast<EventSeverity>(doc.value("severity", 0));
    out.code = doc.value("code", std::string{});
    out.title = doc.value("title", std::string{});
    out.message = doc.value("message", std::string{});
    out.workspace = doc.value("workspace", std::string{});
    out.correlationId = doc.value("correlationId", std::string{});
    out.parentEventId = doc.value("parentEventId", std::string{});
    out.resourceFile = doc.value("resourceFile", std::string{});
    out.resourceLine = doc.value("resourceLine", 0);
    out.actions.clear();
    if (doc.contains("actions") && doc["actions"].is_array()) {
        for (const auto& a : doc["actions"]) {
            if (a.is_string()) out.actions.push_back(a.get<std::string>());
        }
    }
    out.dedupKey = doc.value("dedupKey", std::string{});
    out.occurrenceCount = doc.value("occurrenceCount", static_cast<std::uint64_t>(1));
    out.firstSeen = doc.value("firstSeen", std::string{});
    out.lastSeen = doc.value("lastSeen", std::string{});
    out.acknowledged = doc.value("acknowledged", false);
    out.resolved = doc.value("resolved", false);
    return !out.id.empty();
}

EventHub::EventHub(std::size_t maxEvents) : maxEvents_(std::max<std::size_t>(10, maxEvents)) {}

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
    events_.push_back(std::move(ev));
    if (events_.size() > maxEvents_) {
        events_.erase(events_.begin(), events_.begin() + static_cast<std::ptrdiff_t>(events_.size() - maxEvents_));
    }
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
        snap = events_;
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
    std::lock_guard<std::mutex> lock(mutex_);
    events_.clear();
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        PulseEvent ev;
        if (PulseEvent::fromJson(line, ev)) {
            if (ev.id.rfind("ev-", 0) == 0) {
                const std::uint64_t n = std::strtoull(ev.id.c_str() + 3, nullptr, 10);
                if (n >= nextSeq_) nextSeq_ = n + 1;
            }
            events_.push_back(std::move(ev));
        }
    }
    if (events_.size() > maxEvents_) {
        events_.erase(events_.begin(), events_.begin() + static_cast<std::ptrdiff_t>(events_.size() - maxEvents_));
    }
    return true;
}

} // namespace zd::events
