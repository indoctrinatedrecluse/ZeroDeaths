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

struct TriageToolVersion {
    std::string tool;
    bool found = false;
    std::string path;
    std::string versionLine;
};

struct TriagePulseDigest {
    int total = 0;
    int unresolved = 0;
    int warnings = 0;
    int errors = 0;
    int criticals = 0;
    std::vector<std::string> lines;
};

struct TriageOptions {
    bool includeSessionLogTail = true;
    int sessionTailLines = 200;
    bool includePulseIssues = true;
    bool includeCrashReports = true;
    bool includeToolVersions = true;
    std::vector<std::string> tools = {"cmake", "ninja", "ctest", "clang++", "clang-tidy",
                                      "g++",      "cl",    "git",   "lldb",     "gdb"};
};

struct TriageBundleResult {
    bool ok = false;
    std::string error;
    std::filesystem::path bundleDir;
    std::vector<std::string> files;
    int redactedFiles = 0;
    int toolCountFound = 0;
    std::string summary;
    std::string manifestJson;
};

/// One-Click Diagnostic Bundle / Triage (`zd.quality.triage`).
class DiagnosticTriage {
  public:
    static constexpr const char* kExtensionId = "zd.quality.triage";
    static constexpr const char* kResourceKey = "quality.triage";
    static constexpr const char* kPulseSource = "ext.triage";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::string detectOsDescription();
    static std::string severityName(zd::events::EventSeverity severity);
    static std::string redactForBundle(const std::string& raw, bool* changed = nullptr);
    static TriagePulseDigest summarizePulse(const zd::events::EventHub* pulse);
    static std::string buildEnvironmentReport(const std::filesystem::path& workspace,
                                              const std::vector<TriageToolVersion>& tools,
                                              const std::string& appVersion);
    static std::string buildPulseDigestReport(const TriagePulseDigest& digest);
    static std::string buildSessionLogTail(zd::events::EventHub* pulse, int tailLines);

    std::vector<TriageToolVersion> probeToolVersions(const std::vector<std::string>& tools,
                                                     zd::resolver::OperationCoordinator& coordinator,
                                                     zd::events::EventHub* pulse = nullptr,
                                                     unsigned long timeoutMs = 8000) const;

    TriageBundleResult collectBundle(const std::filesystem::path& outDir,
                                     const std::filesystem::path& workspace,
                                     zd::events::EventHub* pulse,
                                     const TriageOptions& options,
                                     zd::preservation::PreservationService& preservation,
                                     zd::resolver::OperationCoordinator& coordinator) const;
};

} // namespace zd::extensions
