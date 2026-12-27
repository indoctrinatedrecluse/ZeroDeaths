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

struct BuildMatrixPreset {
    std::string name;
    std::string compiler; // clang++, g++, cl.exe (optional; defaults to cmake's choice)
    std::string buildType = "Debug"; // Debug | Release | RelWithDebInfo | MinSizeRel
    std::string sanitizer = "none";  // none | asan | ubsan | tsan | asan+ubsan
    std::vector<std::string> cmakeArgs;
};

struct BuildMatrixCellResult {
    std::string presetName;
    bool ok = false;
    bool started = false;
    bool skipped = false;
    bool timedOut = false;
    int exitCode = -1;
    double durationMs = 0.0;
    std::string commandLine;
    std::string error;
    std::string outputTail;
};

struct BuildMatrixReport {
    std::vector<BuildMatrixCellResult> cells;
    int passed = 0;
    int failed = 0;
    int skipped = 0;
    double totalDurationMs = 0.0;
};

struct BuildMatrixRunRequest {
    std::filesystem::path workspace;
    std::filesystem::path buildRoot;
    std::vector<BuildMatrixPreset> presets;
    int parallelJobs = 1;
    unsigned long cellTimeoutMs = 300000;
    bool dryRun = false;
};

/// Build & Toolchain Matrix Dashboard (`zd.ui.build_matrix`).
class BuildMatrixDashboard {
  public:
    static constexpr const char* kExtensionId = "zd.ui.build_matrix";
    static constexpr const char* kResourceKey = "ui.build_matrix";
    static constexpr const char* kPulseSource = "ext.build_matrix";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<BuildMatrixPreset> defaultPresets();
    static std::string sanitizerFlags(const std::string& sanitizer);
    static std::string presetSignature(const BuildMatrixPreset& preset);
    static std::vector<std::string> composeConfigureArgs(const BuildMatrixPreset& preset,
                                                         const std::filesystem::path& sourceDir,
                                                         const std::filesystem::path& buildDir);
    static std::string toJson(const BuildMatrixReport& report);

    BuildMatrixReport runMatrix(const BuildMatrixRunRequest& request,
                                zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub* pulse = nullptr) const;

    bool exportReport(const std::filesystem::path& path,
                      const BuildMatrixReport& report,
                      zd::preservation::PreservationService& preservation,
                      zd::resolver::OperationCoordinator& coordinator,
                      zd::events::EventHub* pulse = nullptr,
                      std::string* errorOut = nullptr) const;

    static void cancelActive(zd::resolver::OperationCoordinator& coordinator,
                             zd::events::EventHub* pulse = nullptr);
};

} // namespace zd::extensions
