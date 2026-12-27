// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace spdlog {
class logger;
}

namespace zd::logging {

enum class Level {
    Trace = 0,
    Debug = 1,
    Info = 2,
    Success = 3,
    Warning = 4,
    Error = 5,
    Critical = 6
};

const char* levelLabel(Level level);

/// Structured log record shared by the IDE's logging surface and Pulse notifications.
/// Fields mirror PulseEvent so a single record can be written to the session log and,
/// for Warning/Error/Critical, forwarded to the notification centre with clickable
/// `resourceFile`/`resourceLine`/`actions` redirect metadata.
struct Record {
    std::string timestamp;
    Level level = Level::Info;
    std::string severity; // optional explicit label; derived from level when empty
    std::string category;
    std::string source;
    std::string code;
    std::string title;
    std::string message;
    std::string eventId;
    std::string workspace;
    std::string correlationId;
    std::string parentEventId;
    std::string dedupKey;
    std::uint64_t occurrenceCount = 1;
    std::string resourceFile;
    int resourceLine = 0;
    std::vector<std::string> actions;
    bool acknowledged = false;
    bool resolved = false;
};

/// Per-session JSONL log writer backed by spdlog. The file is truncated when the
/// session opens, flushed after every record, and failures never propagate to the
/// IDE (spdlog errors fall back to stderr).
class SessionLog {
  public:
    SessionLog();
    ~SessionLog();

    SessionLog(const SessionLog&) = delete;
    SessionLog& operator=(const SessionLog&) = delete;

    bool open(const std::filesystem::path& filePath);
    void close();
    bool isOpen() const;
    void flush();
    std::filesystem::path filePath() const;
    std::uint64_t entryCount() const;

    /// Appends one structured JSONL record through spdlog. Safe to call when closed
    /// (the entry is counted but not written).
    void write(const Record& record);

    static std::filesystem::path defaultPath();

  private:
    void closeLocked();

    mutable std::mutex mutex_;
    std::shared_ptr<spdlog::logger> logger_;
    std::filesystem::path path_;
    std::uint64_t entries_ = 0;
};

/// Process-wide spdlog bootstrap logger used before the IDE shell/EventHub exists
/// (startup failures and early lifecycle diagnostics).
void initBootstrapLogger(const std::string& name = "ZeroDeaths");
void shutdownBootstrapLogger();
void logBootstrap(Level level, std::string_view code, std::string_view message);

} // namespace zd::logging
