// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct CrashFrame {
    std::string raw;
    std::string file;
    int line = 0;
};

/// Crash Dump & Core Analyzer (`zd.debug.crashdump`).
class CrashDumpAnalyzer {
  public:
    static constexpr const char* kExtensionId = "zd.debug.crashdump";
    static constexpr const char* kResourceKey = "debug.dump";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<std::string> buildWinDbgArgs(const std::filesystem::path& dumpPath);
    static std::vector<std::string> buildLldbCoreArgs(const std::filesystem::path& corePath,
                                                      const std::filesystem::path& binaryPath = {});
    static std::vector<CrashFrame> parseFrames(const std::string& logText);

    bool inspectFileHeader(const std::filesystem::path& dumpPath,
                           std::string& formatOut,
                           std::uint64_t& sizeOut,
                           zd::resolver::OperationCoordinator& coordinator,
                           zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
