// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::ai {

struct RenameOccurrence {
    std::filesystem::path file;
    int line = 0; // 1-based
    std::string linePreview;
};

struct RenamePreview {
    std::string oldName;
    std::string newName;
    std::vector<RenameOccurrence> occurrences;
    std::size_t filesAffected = 0;
};

/// Lightweight inline ghost-text completion & word-boundary symbol rename helpers
/// designed to sit cleanly on top of Ned's EditorApi without patching the submodule.
class GhostCompleter {
  public:
    /// Extracts the C/C++/code identifier under (0-based) `col` in `lineText`.
    static std::string extractIdentifierAtCaret(const std::string& lineText, int col);

    /// Extracts text before and after caret within strict low-latency character budgets.
    static void sliceContextWindow(const std::string& fullText,
                                   int row0,
                                   int col0,
                                   std::string& outPrefix,
                                   std::string& outSuffix,
                                   std::size_t maxPrefixChars = 2000,
                                   std::size_t maxSuffixChars = 800);

    /// Builds a concise FIM-style completion prompt for ModelRouter's InlineCompletion slot.
    static std::string buildCompletionPrompt(const std::string& filePath,
                                             const std::string& languageId,
                                             const std::string& prefix,
                                             const std::string& suffix);

    /// Cleans raw LLM output into insertable ghost text (strips fences, removes prefix echo).
    static std::string sanitizeCompletionText(const std::string& raw,
                                              const std::string& linePrefixBeforeCaret,
                                              int maxLines = 4);

    /// Returns true if `name` is a valid C/C++/code identifier (`[A-Za-z_][A-Za-z0-9_]*`).
    static bool isValidIdentifier(const std::string& name);

    /// Replaces whole-word occurrences of `oldName` with `newName` in `text`.
    /// Returns the number of replacements made.
    static std::size_t replaceIdentifierWholeWord(const std::string& text,
                                                  const std::string& oldName,
                                                  const std::string& newName,
                                                  std::string& outText);
};

} // namespace zd::ai
