// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "preservation/preservation_service.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::intel {

struct AstMatch {
    std::string file;
    int line = 0;   // 1-based
    int column = 0; // 1-based
    int endLine = 0;
    int endColumn = 0;
    std::string text;
    std::string replacement;
    std::string ruleId;
};

/// Optional out-of-process adapter for `ast-grep` (MIT, Tree-sitter structural search & rewrite).
/// Routes disk writes through `PreservationService::atomicSave` so every rewrite has a WAL backup.
class AstGrepClient {
  public:
    explicit AstGrepClient(std::filesystem::path executable = {});

    void setExecutable(std::filesystem::path executable) { exe_ = std::move(executable); }
    bool isAvailable() const { return !exe_.empty(); }
    const std::filesystem::path& executable() const { return exe_; }

    /// Runs `ast-grep run --pattern <pattern> --lang <lang> --json=compact` under `root`.
    std::vector<AstMatch> search(const std::filesystem::path& root,
                                 const std::string& pattern,
                                 const std::string& language = "cpp",
                                 std::string* errorOut = nullptr) const;

    /// Parses JSON array or JSONL stream output from `ast-grep`.
    static std::vector<AstMatch> parseJsonOutput(const std::string& raw);

    /// Applies an in-place literal replacement for a single match safely via `PreservationService`.
    static zd::preservation::SaveResult applyReplacementAtomic(
        const AstMatch& match,
        const std::string& replacementText,
        zd::preservation::PreservationService& preservation,
        const std::filesystem::path& root = {});

  private:
    std::filesystem::path exe_;
};

} // namespace zd::intel
