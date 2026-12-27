// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct IncludeFinding {
    std::string file;
    std::string relPath;
    std::string kind; // "missing_guard", "cycle"
    std::string detail;
};

struct IncludeReport {
    int headersScanned = 0;
    int missingGuards = 0;
    int cyclesFound = 0;
    std::vector<IncludeFinding> findings;
};

/// Header / Include Guard & Cycle Analyzer (`zd.cpp.includes`).
class IncludeManager {
  public:
    static constexpr const char* kExtensionId = "zd.cpp.includes";
    static constexpr const char* kResourceKey = "cpp.headers";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static bool hasIncludeGuard(const std::string& headerText);
    static std::vector<std::string> extractLocalIncludes(const std::string& sourceText);

    IncludeReport analyzeHeaders(const std::filesystem::path& workspaceRoot,
                                 const std::vector<std::filesystem::path>& files,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse = nullptr) const;

    bool insertPragmaOnceAtomic(const std::filesystem::path& headerPath,
                                zd::preservation::PreservationService& preservation,
                                zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub& pulse,
                                std::string* errorOut = nullptr) const;
};

} // namespace zd::extensions
