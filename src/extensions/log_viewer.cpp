// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/log_viewer.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <initializer_list>
#include <sstream>

namespace zd::extensions {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

LogLevel detectLevelText(const std::string& s) {
    const std::string low = toLower(s);
    if (low.find("fatal") != std::string::npos || low.find("critical") != std::string::npos) return LogLevel::Fatal;
    if (low.find("error") != std::string::npos || low.find("[err]") != std::string::npos) return LogLevel::Error;
    if (low.find("warn") != std::string::npos) return LogLevel::Warn;
    if (low.find("success") != std::string::npos) return LogLevel::Info;
    if (low.find("info") != std::string::npos) return LogLevel::Info;
    if (low.find("debug") != std::string::npos) return LogLevel::Debug;
    if (low.find("trace") != std::string::npos) return LogLevel::Trace;
    return LogLevel::Unknown;
}

} // namespace

void LogViewer::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Structured Log & JSONL Stream Viewer";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"workspace.read"};
    m.provides = {"ui.log_viewer"};
    m.ownsTargets = {"log_viewer_panel"};
    m.priority = 54;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.log_viewer";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "LOG_VIEWER_READY";
        ev.title = "Structured Log Viewer loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

const char* LogViewer::levelLabel(LogLevel level) {
    switch (level) {
    case LogLevel::Trace: return "TRACE";
    case LogLevel::Debug: return "DEBUG";
    case LogLevel::Info: return "INFO";
    case LogLevel::Warn: return "WARN";
    case LogLevel::Error: return "ERROR";
    case LogLevel::Fatal: return "FATAL";
    case LogLevel::Unknown: return "LOG";
    }
    return "LOG";
}

StructuredLogRow LogViewer::parseLine(const std::string& line, int lineNumber) {
    StructuredLogRow row;
    row.lineNumber = lineNumber;
    row.raw = line;
    if (!line.empty() && line.front() == '{' && line.back() == '}') {
        try {
            const auto j = nlohmann::json::parse(line);
            if (j.is_object()) {
                row.isJson = true;
                if (j.contains("severity") && j["severity"].is_string()) {
                    row.level = detectLevelText(j["severity"].get<std::string>());
                } else if (j.contains("level") && j["level"].is_string()) {
                    row.level = detectLevelText(j["level"].get<std::string>());
                } else if (j.contains("level") && j["level"].is_number_integer()) {
                    const int lv = j["level"].get<int>();
                    row.level = (lv >= 50) ? LogLevel::Error : (lv >= 40) ? LogLevel::Warn
                              : (lv >= 30) ? LogLevel::Info : LogLevel::Debug;
                }
                if (j.contains("timestamp") && j["timestamp"].is_string()) row.timestamp = j["timestamp"].get<std::string>();
                else if (j.contains("time") && j["time"].is_string()) row.timestamp = j["time"].get<std::string>();
                else if (j.contains("occurredAt") && j["occurredAt"].is_string()) row.timestamp = j["occurredAt"].get<std::string>();
                if (j.contains("source") && j["source"].is_string()) row.source = j["source"].get<std::string>();
                else if (j.contains("logger") && j["logger"].is_string()) row.source = j["logger"].get<std::string>();
                auto readStr = [&](std::initializer_list<const char*> keys) -> std::string {
                    for (const char* key : keys) {
                        if (j.contains(key) && j[key].is_string()) {
                            const auto v = j[key].get<std::string>();
                            if (!v.empty()) return v;
                        }
                    }
                    return {};
                };
                row.message = readStr({"message", "title", "msg"});
                if (row.message.empty()) row.message = line;
                return row;
            }
        } catch (...) {
        }
    }
    row.level = detectLevelText(line);
    row.message = line;
    return row;
}

LogLoadResult LogViewer::parseText(const std::string& text,
                                   const std::string& label,
                                   std::size_t maxRows) {
    LogLoadResult res;
    res.ok = true;
    res.filePath = label;
    std::istringstream iss(text);
    std::string line;
    int lineNo = 0;
    while (std::getline(iss, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        auto row = parseLine(line, lineNo);
        if (row.level == LogLevel::Info) ++res.infoCount;
        else if (row.level == LogLevel::Warn) ++res.warnCount;
        else if (row.level == LogLevel::Error || row.level == LogLevel::Fatal) ++res.errorCount;
        res.rows.push_back(std::move(row));
        if (res.rows.size() > maxRows) {
            res.rows.erase(res.rows.begin());
        }
    }
    return res;
}

LogLoadResult LogViewer::loadFile(const std::filesystem::path& filePath,
                                  zd::resolver::OperationCoordinator& coordinator,
                                  zd::events::EventHub* pulse,
                                  std::size_t maxRows) const {
    LogLoadResult res;
    res.filePath = filePath.string();
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) { res.error = "Log Viewer busy."; return res; }
    std::ifstream in(filePath, std::ios::binary);
    if (!in) {
        coordinator.release(lease);
        res.error = "Could not open log file: " + filePath.string();
        return res;
    }
    std::error_code sizeEc;
    constexpr std::uintmax_t kMaxReadBytes = 16ull * 1024ull * 1024ull;
    const auto fileSize = std::filesystem::file_size(filePath, sizeEc);
    if (!sizeEc && fileSize > kMaxReadBytes) {
        in.seekg(static_cast<std::streamoff>(fileSize - kMaxReadBytes), std::ios::beg);
        in.clear();
        std::string firstLine;
        std::getline(in, firstLine); // discard potentially partial first line
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    coordinator.release(lease);

    res = parseText(ss.str(), filePath.string(), maxRows);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.log_viewer";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "LOG_FILE_LOADED";
        ev.title = "Loaded " + std::to_string(res.rows.size()) + " log row(s)";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return res;
}

} // namespace zd::extensions
