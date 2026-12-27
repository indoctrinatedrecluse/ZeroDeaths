// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace zd::extensions {

struct MacroDef {
    std::string name;
    bool functionLike = false;
    std::string params;
    std::string body;
    std::string file;
    int line = 0;
    bool active = true;
};

struct ConditionalDirective {
    int line = 0;
    std::string kind; // if, ifdef, ifndef, elif, else, endif
    std::string expression;
    bool active = false;
};

struct PreprocessorAnalysis {
    std::string file;
    std::vector<MacroDef> macros;
    std::vector<ConditionalDirective> conditionals;
    std::vector<std::string> warnings;
    int activeMacros = 0;
    int activeConditionals = 0;
};

struct ConfigMatrixEntry {
    std::string file;
    int macroCount = 0;
    int conditionalCount = 0;
    int activeConditionalCount = 0;
    std::vector<std::string> macroNames;
};

struct PreprocessorRunResult {
    bool ok = false;
    bool started = false;
    bool timedOut = false;
    int exitCode = -1;
    std::string error;
    std::string output;
};

/// Preprocessor & Macro Expansion Explorer (`zd.cpp.preprocessor`).
class PreprocessorExplorer {
  public:
    static constexpr const char* kExtensionId = "zd.cpp.preprocessor";
    static constexpr const char* kResourceKey = "cpp.preprocessor";
    static constexpr const char* kPulseSource = "ext.preprocessor";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<MacroDef> extractMacros(const std::string& source,
                                               const std::string& fileLabel = {});
    static PreprocessorAnalysis analyzeSource(const std::string& source,
                                              const std::string& fileLabel = {},
                                              const std::map<std::string, std::string>& defines = {});
    static std::string expandMacros(const std::string& source,
                                    const std::map<std::string, std::string>& defines = {},
                                    bool stripComments = true,
                                    int maxDepth = 16);
    static std::vector<std::string> traceExpansions(const std::string& source,
                                                    const std::map<std::string, std::string>& defines = {});
    static std::vector<ConfigMatrixEntry> buildConfigMatrix(
        const std::vector<std::pair<std::string, std::string>>& files,
        const std::map<std::string, std::string>& defines = {});
    static bool evaluateCondition(const std::string& expression,
                                  const std::map<std::string, std::string>& defines);

    PreprocessorAnalysis analyzeFile(const std::filesystem::path& filePath,
                                     const std::map<std::string, std::string>& defines,
                                     zd::resolver::OperationCoordinator& coordinator,
                                     zd::events::EventHub* pulse = nullptr) const;

    PreprocessorRunResult runCompilerPreprocess(const std::filesystem::path& file,
                                                const std::string& compilerExe,
                                                const std::vector<std::string>& extraArgs,
                                                const std::filesystem::path& cwd,
                                                unsigned long timeoutMs,
                                                zd::resolver::OperationCoordinator& coordinator,
                                                zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
