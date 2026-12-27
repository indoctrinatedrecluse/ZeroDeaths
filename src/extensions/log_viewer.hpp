// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

enum class LogLevel {
    Trace,
    Debug,
    Info,
    Warn,
    Error,
    Fatal,
    Unknown
};

struct StructuredLogRow {
    int lineNumber = 0;
    LogLevel level = LogLevel::Unknown;
    std::string timestamp;
    std::string source;
    std::string message;
    std::string raw;
    bool isJson = false;
};

struct LogLoadResult {
    bool ok = false;
    std::string error;
    std::string filePath;
    int infoCount = 0;
    int warnCount = 0;
    int errorCount = 0;
    std::vector<StructuredLogRow> rows;
};

/// Real `.log`/`.jsonl` structured log viewer & filter engine (`zd.ui.log_viewer`).
class LogViewer {
  public:
    static constexpr const char* kExtensionId = "zd.ui.log_viewer";
    static constexpr const char* kResourceKey = "ui.log_viewer";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static StructuredLogRow parseLine(const std::string& line, int lineNumber);
    static LogLoadResult parseText(const std::string& text,
                                   const std::string& label = {},
                                   std::size_t maxRows = 1500);

    LogLoadResult loadFile(const std::filesystem::path& filePath,
                           zd::resolver::OperationCoordinator& coordinator,
                           zd::events::EventHub* pulse = nullptr,
                           std::size_t maxRows = 1500) const;

    static const char* levelLabel(LogLevel level);
};

} // namespace zd::extensions
