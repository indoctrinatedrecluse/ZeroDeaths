// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace zd::toolchains {

struct ToolchainRecord {
    std::string id;
    std::string compilerFamily; // "msvc", "clang", "clang-cl", "gcc"
    std::string version;
    std::filesystem::path path;
    std::string host;
    std::string target;
    std::string linker;
    std::string sdkName;
    std::string sdkVersion;
    std::string runtime;
    std::string stdlib;
    std::vector<std::string> capabilities;
    std::string environment;
    bool complete = true; // false if compiler exists without headers/SDK/linker
};

struct PackageManagerStatus {
    std::string name; // "vcpkg", "conan"
    bool found = false;
    std::filesystem::path path;
};

struct ExternalToolStatus {
    std::string name;           // e.g. "gh", "winget"
    bool found = false;
    std::filesystem::path path;
    std::string installManager; // e.g. "winget", "brew", "apt"
    std::string installArgs;    // silent non-interactive install args
};

struct ToolchainDiagnostic {
    std::string code;
    std::string severity; // "warning" or "error"
    std::string title;
    std::string message;
    std::vector<std::string> actions;
};

/// Capability-based compiler, SDK, and C++ package-manager inventory for Foundry.
class ToolchainInventory {
  public:
    void scan();

    const std::vector<ToolchainRecord>& toolchains() const { return toolchains_; }
    const std::vector<PackageManagerStatus>& packageManagers() const { return pkgManagers_; }
    const std::vector<ExternalToolStatus>& externalTools() const { return externalTools_; }
    const ExternalToolStatus* findTool(const std::string& name) const;
    /// Actionable issues discovered by the last scan (missing compiler, incomplete SDK/linker setup).
    std::vector<ToolchainDiagnostic> diagnostics() const;
    static std::vector<std::string> silentInstallArgs(const std::string& toolName,
                                                      const std::string& managerName);

    /// Evaluates simple version constraints like ">= 19.40", ">= 18", "= 10.0.26100".
    static bool satisfiesVersionConstraint(const std::string& actualVersion,
                                           const std::string& constraint);

    /// Serializes discovered toolchains as JSON for `zd-resolve`.
    std::string toJson() const;

  private:
    std::vector<ToolchainRecord> toolchains_;
    std::vector<PackageManagerStatus> pkgManagers_;
    std::vector<ExternalToolStatus> externalTools_;
};

} // namespace zd::toolchains
