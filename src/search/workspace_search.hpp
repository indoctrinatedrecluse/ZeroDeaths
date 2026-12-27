// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "preservation/preservation_service.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::search {

struct SearchOptions {
    std::string query;
    bool caseSensitive = false;
    bool wholeWord = false;
    bool useRegex = false;
    bool multiline = false;
    std::string includeGlobs; // semicolon/comma separated, e.g. "*.cpp;*.hpp"
    std::string excludeDirs = ".git;.jj;build;target;node_modules;.zerodeaths;vcpkg_installed";
    std::size_t maxTotalMatches = 500;
};

struct SearchMatch {
    std::size_t byteOffset = 0;
    std::size_t length = 0;
    int line = 1;     // 1-based start line
    int endLine = 1;  // 1-based end line
    int column = 1;   // 1-based start col
    std::string preview;
};

struct SearchFileResult {
    std::filesystem::path file;
    std::string relativePath;
    std::vector<SearchMatch> matches;
};

struct SearchReport {
    std::vector<SearchFileResult> files;
    std::size_t totalMatches = 0;
    std::size_t filesScanned = 0;
    std::string error;
};

struct ReplaceSummary {
    bool ok = true;
    std::size_t filesModified = 0;
    std::size_t replacementsMade = 0;
    std::string error;
};

/// Workspace-wide plain/regex/multiline search & atomic WAL-backed replace,
/// plus multiline block editing transforms.
class WorkspaceSearch {
  public:
    static SearchReport search(const std::filesystem::path& root, const SearchOptions& opts);
    static SearchFileResult searchText(const std::string& content,
                                       const std::filesystem::path& filePath,
                                       const std::string& relPath,
                                       const SearchOptions& opts,
                                       std::string* errorOut = nullptr);

    static ReplaceSummary replaceInFileAtomic(const std::filesystem::path& filePath,
                                              const SearchOptions& opts,
                                              const std::string& replacement,
                                              zd::preservation::PreservationService& preservation);

    static ReplaceSummary replaceAllAtomic(const SearchReport& report,
                                           const SearchOptions& opts,
                                           const std::string& replacement,
                                           zd::preservation::PreservationService& preservation);

    // Pure multiline editing transforms (for quick multi-line refactors / edits)
    static std::string transformIndent(const std::string& text, int spaces = 4);
    static std::string transformDedent(const std::string& text, int spaces = 4);
    static std::string transformToggleLineComment(const std::string& text, const std::string& prefix = "// ");
    static std::string transformSortUniqueLines(const std::string& text);
    static std::string transformWrapLines(const std::string& text,
                                          const std::string& prefix,
                                          const std::string& suffix);
    static std::string unescapeControlSequences(const std::string& input);
};

} // namespace zd::search
