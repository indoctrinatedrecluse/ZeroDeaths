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

struct CoverageLine {
    int line = 0;
    int hits = 0;
    bool covered = false;
    int branchesTotal = 0;
    int branchesCovered = 0;
    std::string source;
};

struct CoverageFunction {
    std::string name;
    int line = 0;
    int hits = 0;
    bool covered = false;
};

struct FileCoverage {
    std::string path;
    std::vector<CoverageLine> lines;
    std::vector<CoverageFunction> functions;
    int linesTotal = 0;
    int linesCovered = 0;
    int branchesTotal = 0;
    int branchesCovered = 0;
    int functionsTotal = 0;
    int functionsCovered = 0;
    double lineRate() const;
    double branchRate() const;
};

struct CoverageReport {
    bool ok = false;
    std::string format; // "lcov", "gcov", "llvm-cov-json"
    std::string error;
    std::vector<FileCoverage> files;
    int linesTotal = 0;
    int linesCovered = 0;
    int branchesTotal = 0;
    int branchesCovered = 0;
    int functionsTotal = 0;
    int functionsCovered = 0;
    double lineRate() const;
    double branchRate() const;
};

struct ChangedLine {
    std::string file;
    int line = 0;
};

struct DiffCoverageResult {
    int totalChanged = 0;
    int coveredChanged = 0;
    int unmatchedChanged = 0;
    double rate() const;
    std::vector<ChangedLine> uncovered;
};

struct CoverageCommandResult {
    bool ok = false;
    bool started = false;
    bool timedOut = false;
    int exitCode = -1;
    std::string error;
    std::string output;
};

/// Coverage Runner & Diff Coverage (`zd.test.coverage`).
class CoverageStudio {
  public:
    static constexpr const char* kExtensionId = "zd.test.coverage";
    static constexpr const char* kResourceKey = "test.coverage";
    static constexpr const char* kPulseSource = "ext.coverage";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static CoverageReport parseLcovInfo(const std::string& text);
    static FileCoverage parseGcovText(const std::string& gcovText, const std::string& pathHint = {});
    static CoverageReport parseLlvmCovJson(const std::string& jsonText);
    static CoverageReport parseReportText(const std::string& text, const std::string& pathHint = {});
    static std::vector<ChangedLine> parseChangedLinesFromDiff(const std::string& unifiedDiff);
    static DiffCoverageResult computeDiffCoverage(const CoverageReport& report,
                                                  const std::vector<ChangedLine>& changed);
    static std::vector<std::string> uncoveredFunctions(const FileCoverage& file);

    CoverageReport loadReportFile(const std::filesystem::path& filePath,
                                  zd::resolver::OperationCoordinator& coordinator,
                                  zd::events::EventHub* pulse = nullptr,
                                  int thresholdPercent = 0);

    CoverageCommandResult runCoverageCommand(const std::filesystem::path& exe,
                                             const std::vector<std::string>& args,
                                             const std::filesystem::path& cwd,
                                             unsigned long timeoutMs,
                                             zd::resolver::OperationCoordinator& coordinator,
                                             zd::events::EventHub* pulse = nullptr);

    bool exportReportJson(const std::filesystem::path& outPath,
                          const CoverageReport& report,
                          const DiffCoverageResult* diff,
                          zd::preservation::PreservationService& preservation,
                          zd::resolver::OperationCoordinator& coordinator,
                          zd::events::EventHub* pulse = nullptr,
                          std::string* errorOut = nullptr);
};

} // namespace zd::extensions
