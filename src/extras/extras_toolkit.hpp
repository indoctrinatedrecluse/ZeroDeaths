// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extras {

struct DocsetEntry {
    std::string name;
    std::string type;   // e.g. "Class", "Function", "Method"
    std::string docset; // docset name
    std::filesystem::path documentPath;
};

struct SemgrepFinding {
    std::string checkId;
    std::string file;
    int line = 0;
    std::string severity;
    std::string message;
};

/// Clean-room Phase 5 helpers for external/optional tools (no copyleft linking):
/// - Native Dash-format docset reader (independent of GPL Zeal)
/// - Doxygen (GPL-2.0 CLI) & Sphinx (BSD-2-Clause CLI) arg builders
/// - WinDbg crash dump launcher args (Windows external tool)
/// - libFuzzer & optional AFL++ (AGPL-3.0 external CLI) arg builders
/// - Optional Semgrep CE (LGPL-2.1 external CLI) JSON output parser
class ExtrasToolkit {
  public:
    /// Scans `docsetsRoot` for `<Name>.docset/Contents/Resources/Documents/` folders
    /// and indexes optional `zerodeaths_index.json` or HTML filenames.
    static std::vector<DocsetEntry> scanDashDocsets(const std::filesystem::path& docsetsRoot);
    static std::vector<DocsetEntry> searchDocsets(const std::vector<DocsetEntry>& index,
                                                  const std::string& query);

    static std::vector<std::string> buildDoxygenArgs(const std::filesystem::path& doxyfilePath);
    static std::vector<std::string> buildSphinxArgs(const std::filesystem::path& sourceDir,
                                                    const std::filesystem::path& buildDir);
    static std::vector<std::string> buildWinDbgDumpArgs(const std::filesystem::path& dumpFile,
                                                        const std::string& symbolPath = {});
    static std::vector<std::string> buildLibFuzzerArgs(const std::filesystem::path& corpusDir,
                                                       int maxRuns = 0);
    static std::vector<std::string> buildAflFuzzArgs(const std::filesystem::path& inputDir,
                                                     const std::filesystem::path& outputDir,
                                                     const std::filesystem::path& targetExe);

    static std::vector<SemgrepFinding> parseSemgrepJson(const std::string& jsonText);
};

} // namespace zd::extras
