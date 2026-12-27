// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace zd::events {

enum class EventSeverity {
    Info = 0,
    Success = 1,
    Warning = 2,
    Error = 3,
    Critical = 4
};

enum class EventCategory {
    Activity,
    Problem,
    Extension,
    Toolchain,
    Ai,
    Job,
    System
};

struct PulseEvent {
    std::string id;
    std::string source;        // e.g. "build.cmake", "lsp.clangd", "ext.foundry", "resolve"
    EventCategory category = EventCategory::Activity;
    EventSeverity severity = EventSeverity::Info;
    std::string code;          // stable machine code e.g. "CMAKE_CONFIGURE_FAILED"
    std::string title;
    std::string message;
    std::string workspace;
    std::string correlationId; // links events across a single operation/build/install
    std::string parentEventId; // causal grouping: points at root-cause incident id
    std::string resourceFile;
    int resourceLine = 0;
    std::vector<std::string> actions; // e.g. {"open_source", "inspect_toolchain", "retry"}
    std::string dedupKey;
    std::uint64_t occurrenceCount = 1;
    std::string firstSeen;
    std::string lastSeen;
    bool acknowledged = false;
    bool resolved = false;

    static std::string toJson(const PulseEvent& ev);
    static bool fromJson(const std::string& line, PulseEvent& out);
};

/// Pulse: thread-safe IDE-wide event aggregation, deduplication, causal incident
/// grouping, acknowledgement lifecycle, and persistent JSONL journal.
class EventHub {
  public:
    explicit EventHub(std::size_t maxEvents = 500);

    /// Publishes an event (deduplicating by `dedupKey` when non-empty).
    /// Returns the assigned or updated event ID.
    std::string publish(PulseEvent ev);

    std::vector<PulseEvent> events(bool includeResolved = true) const;
    std::vector<PulseEvent> byCategory(EventCategory cat) const;
    std::vector<PulseEvent> consequencesOf(const std::string& parentId) const;
    /// Returns the newest unresolved Error/Critical root event ID (optionally scoped by correlationId).
    std::string activeIncidentId(const std::string& correlationId = {}) const;
    std::size_t unreadCount() const;
    std::size_t totalCount() const;

    bool acknowledge(const std::string& id);
    void acknowledgeAll();
    bool dismiss(const std::string& id);
    std::size_t clearAcknowledged();
    bool resolve(const std::string& id);
    /// Resolves every unresolved event whose `code` starts with `codePrefix`.
    std::size_t resolveByCodePrefix(const std::string& codePrefix);
    void clear();

    bool saveJournal(const std::filesystem::path& filePath) const;
    bool loadJournal(const std::filesystem::path& filePath);

  private:
    static std::string isoTimestampNow();

    std::size_t maxEvents_;
    mutable std::mutex mutex_;
    std::uint64_t nextSeq_ = 1;
    std::vector<PulseEvent> events_;
};

const char* severityLabel(EventSeverity s);
const char* categoryLabel(EventCategory c);

} // namespace zd::events
