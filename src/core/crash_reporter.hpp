// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "core/version.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::core {

struct DiagnosticsBundleResult {
    bool ok = false;
    std::filesystem::path outputDir;
    std::vector<std::string> filesWritten;
    std::string error;
};

/// Installs crash handlers (Windows SEH minidump + POSIX signals) and exports
/// privacy-safe redacted diagnostics bundles (never reading Secrets or License keys).
class CrashReporter {
  public:
    static std::filesystem::path defaultCrashDir();

    /// Installs process-wide unhandled exception / fatal signal handlers.
    static void install(const std::filesystem::path& crashDir = defaultCrashDir());

    /// Redacts sensitive JSON/text values (API keys, passwords, tokens, license keys).
    static std::string redactSensitiveText(const std::string& input);

    /// Exports a folder containing redacted system info, recent events, crash logs,
    /// and recent IDE logs for bug reports.
    static DiagnosticsBundleResult exportDiagnosticsBundle(
        const std::filesystem::path& outDir,
        const std::filesystem::path& workspaceRoot,
        const std::vector<std::string>& recentLogs = {},
        const std::string& appVersion = ZD_APP_VERSION);

    static std::vector<std::filesystem::path> listCrashReports(
        const std::filesystem::path& crashDir = defaultCrashDir());
};

} // namespace zd::core
