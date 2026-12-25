// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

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

/// Capability-based compiler, SDK, and C++ package-manager inventory for Foundry.
class ToolchainInventory {
  public:
    void scan();

    const std::vector<ToolchainRecord>& toolchains() const { return toolchains_; }
    const std::vector<PackageManagerStatus>& packageManagers() const { return pkgManagers_; }

    /// Evaluates simple version constraints like ">= 19.40", ">= 18", "= 10.0.26100".
    static bool satisfiesVersionConstraint(const std::string& actualVersion,
                                           const std::string& constraint);

    /// Serializes discovered toolchains as JSON for `zd-resolve`.
    std::string toJson() const;

  private:
    std::vector<ToolchainRecord> toolchains_;
    std::vector<PackageManagerStatus> pkgManagers_;
};

} // namespace zd::toolchains
