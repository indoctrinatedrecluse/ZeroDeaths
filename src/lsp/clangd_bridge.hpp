// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace zd::lsp {

struct ToolStatus {
    std::string id;
    std::string displayName;
    bool found = false;
    std::filesystem::path path;
};

struct ToolchainReport {
    ToolStatus cmake;
    ToolStatus ninja;
    ToolStatus ctest;
    ToolStatus clangd;
    ToolStatus clangFormat;
    ToolStatus clangTidy;
    ToolStatus lldbDap;
    ToolStatus jj;
    ToolStatus git;
    ToolStatus diffmantic;
    ToolStatus difftastic;
    ToolStatus astGrep;
    ToolStatus tracyCapture;
    ToolStatus semgrep;

    std::vector<ToolStatus> all() const;
};

/// Discovers installed C/C++ build, semantic, debug, and VCS tools across PATH
/// and standard Windows SDK / Visual Studio / LLVM locations.
ToolchainReport discoverToolchain();

/// Searches PATH and `extraDirs` for `executableName` (adds `.exe` automatically on Windows).
std::optional<std::filesystem::path> findExecutable(const std::string& executableName,
                                                    const std::vector<std::filesystem::path>& extraDirs = {});

/// Generates or updates a minimal `.clangd` snippet pointing at `compileCommandsDir`
/// only when a project does not already supply one, keeping `clangd` synced with CMake.
bool ensureClangdConfig(const std::filesystem::path& workspaceRoot,
                        const std::filesystem::path& compileCommandsDir,
                        std::string& messageOut);

struct TidyDiagnostic {
    std::string severity; // "error", "warning", "note"
    std::string file;
    int line = 1;
    int column = 1;
    std::string check;
    std::string message;
};

std::vector<std::string> buildClangFormatArgs(const std::filesystem::path& filePath,
                                              bool inPlace = false);
std::vector<std::string> buildClangTidyArgs(const std::filesystem::path& filePath,
                                            const std::filesystem::path& compileCommandsDir = {});
std::vector<TidyDiagnostic> parseClangTidyOutput(const std::string& rawOutput);

} // namespace zd::lsp
