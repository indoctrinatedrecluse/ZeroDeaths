// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "preservation/preservation_service.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace zd::diff {

enum class DiffLineKind {
    Context,
    Added,
    Removed
};

struct DiffLine {
    DiffLineKind kind = DiffLineKind::Context;
    int oldLine = 0; // 1-based, 0 if Added
    int newLine = 0; // 1-based, 0 if Removed
    std::string text;
};

struct DiffHunk {
    int oldStart = 0;
    int oldCount = 0;
    int newStart = 0;
    int newCount = 0;
    std::vector<DiffLine> lines;
};

enum class ConflictResolution {
    Ours,
    Theirs,
    Base,
    Both
};

struct ConflictBlock {
    int startLine = 0; // 0-based inclusive in original lines
    int endLine = 0;   // 0-based exclusive in original lines
    std::string oursLabel;
    std::string theirsLabel;
    std::vector<std::string> oursLines;
    std::vector<std::string> baseLines; // populated when diff3 `|||||||` marker exists
    std::vector<std::string> theirsLines;
    bool hasBase = false;
};

enum class AstChangeKind {
    Added,
    Removed,
    Modified,
    Moved,
    Renamed,
    Unknown
};

struct AstDiffEntry {
    AstChangeKind kind = AstChangeKind::Unknown;
    std::string symbol;
    std::string nodeType;
    int oldLine = 0;
    int newLine = 0;
    std::string detail;
};

struct AstDiffSummary {
    std::size_t added = 0;
    std::size_t removed = 0;
    std::size_t modified = 0;
    std::size_t moved = 0;
    std::size_t renamed = 0;
    std::size_t other = 0;
};

enum class DiffMode {
    LineDiff,
    DiffmanticAst,
    Difftastic
};

struct InlineSpan {
    std::size_t start = 0;
    std::size_t length = 0;
};

struct SideBySideRow {
    bool isHunkHeader = false;
    std::string hunkLabel;
    bool hasLeft = false;
    int leftLine = 0;
    DiffLineKind leftKind = DiffLineKind::Context;
    std::string leftText;
    std::vector<InlineSpan> leftHighlights;
    bool hasRight = false;
    int rightLine = 0;
    DiffLineKind rightKind = DiffLineKind::Context;
    std::string rightText;
    std::vector<InlineSpan> rightHighlights;
};

struct DiffStats {
    std::size_t added = 0;
    std::size_t removed = 0;
    std::size_t hunks = 0;
};

struct FileDiffDocument {
    std::string relativePath;
    std::string statusBadge = "M"; // "M", "A", "D", "R"
    std::vector<DiffHunk> hunks;
    DiffStats stats;
    std::vector<AstDiffEntry> astDiff;
};

/// Unified diff, 3-way merge conflict resolution, and optional AST diff engine
/// supporting `diffmantic` (MIT, JSON AST diff) and `difftastic` (MIT, CLI syntax diff).
class DiffEngine {
  public:
    static std::vector<std::string> splitLines(const std::string& text);

    /// Computes a pure C++20 line diff (LCS-based) grouped into contextual hunks.
    static std::vector<DiffHunk> computeLineDiff(const std::string& before,
                                                 const std::string& after,
                                                 int contextLines = 3);

    /// Computes word/character intra-line changed spans between two paired lines.
    static void computeIntraLineHighlights(const std::string& beforeLine,
                                           const std::string& afterLine,
                                           std::vector<InlineSpan>& leftOut,
                                           std::vector<InlineSpan>& rightOut);

    /// Converts contextual hunks into aligned side-by-side rows with intra-line highlights.
    static std::vector<SideBySideRow> computeSplitRows(const std::vector<DiffHunk>& hunks);

    /// Counts added lines, removed lines, and hunk totals.
    static DiffStats computeStats(const std::vector<DiffHunk>& hunks);

    /// Parses standard unified diff (`git diff` / `gh pr diff`) into multi-file diff documents.
    static std::vector<FileDiffDocument> parseUnifiedDiffText(const std::string& unifiedDiff);

    /// Parses standard Git/diff3 conflict blocks (`<<<<<<<`, `|||||||`, `=======`, `>>>>>>>`).
    static std::vector<ConflictBlock> parseConflicts(const std::string& text);

    /// Produces resolved file content by replacing `conflictIndex` with the chosen resolution.
    static std::optional<std::string> resolveConflict(const std::string& text,
                                                      std::size_t conflictIndex,
                                                      ConflictResolution resolution);

    /// Resolves a conflict directly on disk via `PreservationService::atomicSave` (creates backup!).
    static zd::preservation::SaveResult resolveConflictAtomic(const std::filesystem::path& filePath,
                                                              std::size_t conflictIndex,
                                                              ConflictResolution resolution,
                                                              zd::preservation::PreservationService& preservation);

    /// Parses JSON output from `HarshK97/diffmantic` (`diffm -f json`).
    static std::vector<AstDiffEntry> parseDiffmanticJson(const std::string& jsonText);

    /// Tallies AST diff counts by change kind for the Diff & Merge header.
    static AstDiffSummary summarizeAstDiff(const std::vector<AstDiffEntry>& entries);

    /// Runs optional external `diffmantic` CLI on two files and parses JSON AST entries.
    static std::vector<AstDiffEntry> runDiffmantic(const std::filesystem::path& diffmanticExe,
                                                   const std::filesystem::path& beforeFile,
                                                   const std::filesystem::path& afterFile,
                                                   std::string* errorOut = nullptr);

    /// Runs optional external `difftastic` CLI and returns rendered text output.
    static std::string runDifftastic(const std::filesystem::path& difftasticExe,
                                     const std::filesystem::path& beforeFile,
                                     const std::filesystem::path& afterFile,
                                     std::string* errorOut = nullptr);
};

const char* astChangeKindLabel(AstChangeKind kind);

} // namespace zd::diff
