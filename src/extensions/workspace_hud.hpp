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

struct LangLocStat {
    std::string language;
    int files = 0;
    std::uint64_t bytes = 0;
    std::uint64_t lines = 0;
};

struct DiskItemStat {
    std::string relPath;
    std::uint64_t bytes = 0;
};

struct SystemMemStats {
    std::uint64_t totalPhysBytes = 0;
    std::uint64_t availPhysBytes = 0;
    std::uint64_t processWorkingSetBytes = 0;
    std::uint32_t memoryLoadPct = 0;
};

struct WorkspaceHudReport {
    bool ok = false;
    std::uint64_t totalBytes = 0;
    std::uint64_t totalFiles = 0;
    std::uint64_t totalLoc = 0;
    std::vector<LangLocStat> languages;
    std::vector<DiskItemStat> largestFiles;
    std::vector<DiskItemStat> topDirs;
    SystemMemStats mem;
};

/// Real workspace disk, LOC by language & host RAM/process HUD (`zd.ui.perf_hud`).
class WorkspaceHud {
  public:
    static constexpr const char* kExtensionId = "zd.ui.perf_hud";
    static constexpr const char* kResourceKey = "ui.perf_hud";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static SystemMemStats sampleSystemMemory();
    static std::string classifyLanguage(const std::filesystem::path& p);
    static std::string formatBytes(std::uint64_t bytes);

    WorkspaceHudReport scanWorkspace(const std::filesystem::path& workspaceRoot,
                                     zd::resolver::OperationCoordinator& coordinator,
                                     zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
