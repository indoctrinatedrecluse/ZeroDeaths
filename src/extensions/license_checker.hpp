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

struct LicenseFinding {
    std::string file;
    std::string relPath;
    std::string status; // "missing", "non_permissive"
    std::string detectedSpdx;
};

struct LicenseReport {
    int filesScanned = 0;
    int compliant = 0;
    int missing = 0;
    int nonPermissive = 0;
    std::vector<LicenseFinding> findings;
};

/// License & SPDX Header Compliance Checker (`zd.quality.license`).
class LicenseChecker {
  public:
    static constexpr const char* kExtensionId = "zd.quality.license";
    static constexpr const char* kResourceKey = "workspace.license_scan";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::string extractSpdx(const std::string& text);
    static bool isPermissiveSpdx(const std::string& spdx);

    LicenseReport scanFiles(const std::filesystem::path& workspaceRoot,
                            const std::vector<std::filesystem::path>& files,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub* pulse = nullptr) const;

    bool prependProprietaryHeaderAtomic(const std::filesystem::path& filePath,
                                        zd::preservation::PreservationService& preservation,
                                        zd::resolver::OperationCoordinator& coordinator,
                                        zd::events::EventHub& pulse,
                                        std::string* errorOut = nullptr) const;
};

} // namespace zd::extensions
