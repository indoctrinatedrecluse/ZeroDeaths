// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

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

} // namespace zd::lsp
