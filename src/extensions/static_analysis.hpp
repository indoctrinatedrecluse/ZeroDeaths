// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>

#include <cstddef>
#include <string>
#include <vector>

namespace zd::extensions {

struct StaticFinding {
    std::string file;
    int line = 0;
    int column = 0;
    std::string severity; // error, warning, style, performance, note
    std::string check;
    std::string message;
    std::string tool;
};

struct StaticAnalysisReport {
    bool ok = false;
    bool toolMissing = false;
    bool timedOut = false;
    int exitCode = 0;
    int errorCount = 0;
    int warningCount = 0;
    std::string tool;
    std::string commandLine;
    std::string error;
    std::vector<StaticFinding> findings;
    std::string rawOutput;
};

struct StaticTextReplacement {
    std::string filePath;
    std::size_t offset = 0;
    std::size_t length = 0;
    std::string replacement;
};

struct StaticFixPreview {
    bool ok = false;
    std::string error;
    std::string filePath;
    std::string original;
    std::string modified;
    std::string unifiedPreview;
    std::size_t appliedReplacements = 0;
};

/// Clang-Tidy / cppcheck / Clang Static Analyzer Studio (`zd.cpp.static_analysis`).
class StaticAnalysisStudio {
  public:
    static constexpr const char* kExtensionId = "zd.cpp.static_analysis";
    static constexpr const char* kResourceKey = "cpp.static_analysis";
    static constexpr const char* kPulseSource = "ext.static_analysis";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<StaticFinding> parseClangTidyOutput(const std::string& output);
    static std::vector<StaticFinding> parseCppcheckOutput(const std::string& output);
    static std::vector<StaticFinding> parseCompilerOutput(const std::string& output);
    static std::vector<StaticTextReplacement> parseExportFixesYaml(const std::string& yaml,
                                                                  std::string* errorOut = nullptr);
    static std::string applyReplacements(const std::string& source,
                                         const std::vector<StaticTextReplacement>& replacements,
                                         std::string* errorOut = nullptr,
                                         std::size_t* appliedCount = nullptr);
    static StaticFixPreview previewFix(const std::filesystem::path& filePath,
                                       const std::vector<StaticTextReplacement>& replacements);
    static std::string buildUnifiedPreview(const std::string& original,
                                           const std::string& modified,
                                           const std::string& label);
    static std::string summarizeFindings(const std::vector<StaticFinding>& findings);

    StaticAnalysisReport runClangTidy(const std::filesystem::path& file,
                                      const std::filesystem::path& buildDir,
                                      const std::string& checks,
                                      const std::string& clangTidyExe,
                                      const std::filesystem::path& cwd,
                                      unsigned long timeoutMs,
                                      zd::resolver::OperationCoordinator& coordinator,
                                      zd::events::EventHub* pulse = nullptr);

    StaticAnalysisReport runCppcheck(const std::filesystem::path& target,
                                     const std::string& cppcheckExe,
                                     const std::filesystem::path& cwd,
                                     unsigned long timeoutMs,
                                     zd::resolver::OperationCoordinator& coordinator,
                                     zd::events::EventHub* pulse = nullptr);

    StaticAnalysisReport runExternal(const std::string& toolLabel,
                                     const std::filesystem::path& exe,
                                     const std::vector<std::string>& args,
                                     const std::filesystem::path& cwd,
                                     unsigned long timeoutMs,
                                     zd::resolver::OperationCoordinator& coordinator,
                                     zd::events::EventHub* pulse = nullptr);

    static bool applyFixesToFile(const std::filesystem::path& filePath,
                                 const std::vector<StaticTextReplacement>& replacements,
                                 zd::preservation::PreservationService& preservation,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse = nullptr,
                                 std::string* errorOut = nullptr);
};

} // namespace zd::extensions
