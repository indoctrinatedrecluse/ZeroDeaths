// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "core/project_provider.hpp"
#include "process/session_manager.hpp"

#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace zd::build {

struct CompilerDiagnostic {
    std::string file;
    int line = 0;   // 1-based
    int column = 0; // 1-based (0 if unknown)
    std::string severity; // "error", "warning", "note"
    std::string code;     // e.g. "C2065", "LNK2019", "-Wunused-variable"
    std::string message;
};

struct CMakePresetInfo {
    zd::core::BuildProfile profile;
    std::string displayName;
    std::string generator;
    std::filesystem::path binaryDir;
    std::string buildType;
    bool hidden = false;
};

/// CMake (Presets + File API) + Ninja implementation of `ProjectProvider`.
class CMakeProjectProvider final : public zd::core::ProjectProvider {
  public:
    explicit CMakeProjectProvider(zd::process::SessionManager* sessions = nullptr,
                                  std::string cmakeExecutable = "cmake",
                                  std::string ctestExecutable = "ctest");

    void setSessionManager(zd::process::SessionManager* sessions) { sessions_ = sessions; }
    void setToolExecutables(std::string cmakeExe, std::string ctestExe);

    std::string name() const override { return "CMake + Ninja"; }
    bool discover(const std::filesystem::path& root) override;
    zd::core::ProviderResult configure(const zd::core::BuildProfile& preset) override;
    std::vector<zd::core::BuildTarget> targets() const override;
    std::vector<std::filesystem::path> sources(const std::string& targetId) const override;
    std::optional<std::filesystem::path> compilationDatabase() const override;
    zd::core::ProcessHandle build(const zd::core::BuildRequest& req) override;
    zd::core::ProcessHandle clean(const zd::core::BuildProfile& preset) override;
    zd::core::ProcessHandle test(const zd::core::TestRequest& req) override;
    zd::core::ProcessHandle run(const zd::core::RunRequest& req) override;

    const std::filesystem::path& root() const { return root_; }
    const std::vector<CMakePresetInfo>& presets() const { return presets_; }
    const std::filesystem::path& activeBuildDir() const { return activeBuildDir_; }
    /// Thread-safe snapshot of parsed compiler/linker diagnostics.
    std::vector<CompilerDiagnostic> diagnostics() const;
    void clearDiagnostics();
    void appendDiagnostic(CompilerDiagnostic diag);
    std::uint64_t lastConfigureSessionId() const { return lastConfigureSessionId_; }
    std::uint64_t lastBuildSessionId() const { return lastBuildSessionId_; }

    /// Writes CMake File API v1 query files into `<buildDir>/.cmake/api/v1/query/client-zerodeaths/`.
    static bool writeFileApiQuery(const std::filesystem::path& buildDir, std::string& errorOut);

    /// Parses CMake File API reply directory (`<buildDir>/.cmake/api/v1/reply/`).
    bool loadFileApiReply(const std::filesystem::path& buildDir, std::string& errorOut);

    /// Parses `CMakePresets.json` (and optional `CMakeUserPresets.json`) under `root`.
    static std::vector<CMakePresetInfo> parsePresets(const std::filesystem::path& root);

    /// Parses a single MSVC, Clang, GCC, or linker output line into a diagnostic if matched.
    static std::optional<CompilerDiagnostic> parseDiagnosticLine(const std::string& line);

    void setActivePreset(const std::string& configurePresetName);

  private:
    zd::process::SessionManager* sessions_ = nullptr;
    std::string cmakeExe_;
    std::string ctestExe_;
    std::filesystem::path root_;
    std::filesystem::path activeBuildDir_;
    std::vector<CMakePresetInfo> presets_;
    std::vector<zd::core::BuildTarget> targets_;
    std::unordered_map<std::string, std::vector<std::filesystem::path>> sourcesByTarget_;
    mutable std::mutex diagnosticsMutex_;
    std::vector<CompilerDiagnostic> diagnostics_;
    std::uint64_t lastConfigureSessionId_ = 0;
    std::uint64_t lastBuildSessionId_ = 0;
};

} // namespace zd::build
