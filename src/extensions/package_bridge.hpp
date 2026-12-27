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

struct PackageDependency {
    std::string manager; // "vcpkg", "conan"
    std::string name;
    std::string version;
    std::string sourceFile;
};

struct PackageManifestReport {
    std::vector<std::string> manifestFiles;
    std::vector<PackageDependency> dependencies;
    std::string summary;
};

/// Package / Dependency Bridge for vcpkg & Conan (`zd.pkg.deps`).
class PackageBridge {
  public:
    static constexpr const char* kExtensionId = "zd.pkg.deps";
    static constexpr const char* kResourceKey = "pkg.manifest";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<PackageDependency> parseVcpkgJson(const std::string& jsonText, const std::string& file);
    static std::vector<PackageDependency> parseConanfileTxt(const std::string& text, const std::string& file);

    PackageManifestReport discover(const std::filesystem::path& workspaceRoot,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
