// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "logging/logger.hpp"

#include "json.hpp"

#include <spdlog/common.h>
#include <spdlog/details/log_msg.h>
#include <spdlog/formatter.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>

namespace zd::logging {

namespace {

using json = nlohmann::json;

spdlog::level::level_enum toSpdlogLevel(Level level) {
    switch (level) {
    case Level::Trace: return spdlog::level::trace;
    case Level::Debug: return spdlog::level::debug;
    case Level::Info: return spdlog::level::info;
    case Level::Success: return spdlog::level::info;
    case Level::Warning: return spdlog::level::warn;
    case Level::Error: return spdlog::level::err;
    case Level::Critical: return spdlog::level::critical;
    }
    return spdlog::level::info;
}

/// spdlog formatter that emits each log message payload as one JSONL line.
/// Structured fields are serialized once by SessionLog::write before handing the
/// payload to spdlog, so escaping stays in nlohmann/json.
class JsonLineFormatter final : public spdlog::formatter {
  public:
    void format(const spdlog::details::log_msg& msg, spdlog::memory_buf_t& dest) override {
        dest.append(msg.payload.data(), msg.payload.data() + msg.payload.size());
        dest.push_back('\n');
    }

    std::unique_ptr<spdlog::formatter> clone() const override {
        return std::make_unique<JsonLineFormatter>();
    }
};

std::mutex gBootstrapMutex;
std::shared_ptr<spdlog::logger> gBootstrapLogger;

} // namespace

const char* levelLabel(Level level) {
    switch (level) {
    case Level::Trace: return "trace";
    case Level::Debug: return "debug";
    case Level::Info: return "info";
    case Level::Success: return "success";
    case Level::Warning: return "warning";
    case Level::Error: return "error";
    case Level::Critical: return "critical";
    }
    return "info";
}

SessionLog::SessionLog() = default;

SessionLog::~SessionLog() {
    close();
}

void SessionLog::closeLocked() {
    if (logger_) {
        try {
            logger_->flush();
        } catch (...) {
        }
        logger_.reset();
    }
}

std::filesystem::path SessionLog::defaultPath() {
#ifdef _WIN32
    if (const char* local = std::getenv("LOCALAPPDATA")) {
        if (*local) return std::filesystem::path(local) / "ZeroDeaths" / "logs" / "session.log";
    }
#else
    if (const char* state = std::getenv("XDG_STATE_HOME")) {
        if (*state) return std::filesystem::path(state) / "zerodeaths" / "logs" / "session.log";
    }
    if (const char* home = std::getenv("HOME")) {
        if (*home) return std::filesystem::path(home) / ".local" / "state" / "zerodeaths" / "logs" / "session.log";
    }
#endif
    return std::filesystem::temp_directory_path() / "ZeroDeaths" / "logs" / "session.log";
}

bool SessionLog::open(const std::filesystem::path& filePath) {
    std::lock_guard<std::mutex> lock(mutex_);
    closeLocked();
    path_ = filePath.empty() ? defaultPath() : filePath;
    entries_ = 0;

    std::error_code ec;
    if (path_.has_parent_path()) {
        std::filesystem::create_directories(path_.parent_path(), ec);
    }
    try {
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path_.string(), true);
        auto logger = std::make_shared<spdlog::logger>("zd.session", std::move(sink));
        logger->set_level(spdlog::level::trace);
        logger->set_formatter(std::make_unique<JsonLineFormatter>());
        logger->flush_on(spdlog::level::trace);
        logger->set_error_handler([](const std::string& msg) {
            std::fprintf(stderr, "[ZeroDeaths logging] %s\n", msg.c_str());
        });
        logger_ = std::move(logger);
        return true;
    } catch (const std::exception& ex) {
        logger_.reset();
        std::fprintf(stderr, "[ZeroDeaths logging] failed to open '%s': %s\n",
                     path_.string().c_str(), ex.what());
        return false;
    }
}

void SessionLog::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    closeLocked();
}

bool SessionLog::isOpen() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return logger_ != nullptr;
}

void SessionLog::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!logger_) return;
    try {
        logger_->flush();
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "[ZeroDeaths logging] flush failed: %s\n", ex.what());
    }
}

std::filesystem::path SessionLog::filePath() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return path_;
}

std::uint64_t SessionLog::entryCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_;
}

void SessionLog::write(const Record& record) {
    std::lock_guard<std::mutex> lock(mutex_);
    ++entries_;
    if (!logger_) return;

    try {
        const std::string severity = record.severity.empty() ? levelLabel(record.level) : record.severity;
        json line = {
            {"timestamp", record.timestamp},
            {"severity", severity},
            {"category", record.category},
            {"source", record.source},
            {"code", record.code},
            {"title", record.title},
            {"message", record.message},
            {"eventId", record.eventId},
            {"workspace", record.workspace},
            {"correlationId", record.correlationId},
            {"parentEventId", record.parentEventId},
            {"dedupKey", record.dedupKey},
            {"occurrenceCount", record.occurrenceCount == 0 ? 1 : record.occurrenceCount},
            {"resourceFile", record.resourceFile},
            {"resourceLine", record.resourceLine},
            {"actions", record.actions},
            {"acknowledged", record.acknowledged},
            {"resolved", record.resolved},
        };
        const std::string payload = line.dump();
        logger_->log(spdlog::source_loc{}, toSpdlogLevel(record.level),
                     spdlog::string_view_t{payload.data(), payload.size()});
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "[ZeroDeaths logging] write failed: %s\n", ex.what());
    }
}

void initBootstrapLogger(const std::string& name) {
    std::lock_guard<std::mutex> lock(gBootstrapMutex);
    if (gBootstrapLogger) return;
    try {
        auto sink = std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
        auto logger = std::make_shared<spdlog::logger>(name, std::move(sink));
        logger->set_level(spdlog::level::info);
        logger->set_pattern("[%Y-%m-%dT%H:%M:%S%z] [%l] %v");
        logger->flush_on(spdlog::level::info);
        logger->set_error_handler([](const std::string& msg) {
            std::fprintf(stderr, "[ZeroDeaths logging] %s\n", msg.c_str());
        });
        gBootstrapLogger = std::move(logger);
    } catch (const std::exception& ex) {
        gBootstrapLogger.reset();
        std::fprintf(stderr, "[ZeroDeaths logging] bootstrap logger init failed: %s\n", ex.what());
    }
}

void shutdownBootstrapLogger() {
    std::lock_guard<std::mutex> lock(gBootstrapMutex);
    gBootstrapLogger.reset();
}

void logBootstrap(Level level, std::string_view code, std::string_view message) {
    std::shared_ptr<spdlog::logger> logger;
    {
        std::lock_guard<std::mutex> lock(gBootstrapMutex);
        logger = gBootstrapLogger;
    }
    const std::string text = "[" + std::string(code) + "] " + std::string(message);
    if (!logger) {
        std::fprintf(stderr, "Zero Deaths: %s\n", text.c_str());
        return;
    }
    try {
        logger->log(toSpdlogLevel(level), spdlog::string_view_t{text.data(), text.size()});
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "Zero Deaths: %s (log error: %s)\n", text.c_str(), ex.what());
    }
}

} // namespace zd::logging
