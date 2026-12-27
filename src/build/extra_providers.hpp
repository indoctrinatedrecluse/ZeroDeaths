// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "core/project_provider.hpp"
#include "process/session_manager.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::build {

/// Lightweight `ProjectProvider` implementation for Meson projects (`meson.build`).
class MesonProjectProvider final : public zd::core::ProjectProvider {
  public:
    explicit MesonProjectProvider(zd::process::SessionManager* sessions = nullptr,
                                  std::string mesonExe = "meson");
    std::string name() const override { return "Meson"; }
    bool discover(const std::filesystem::path& root) override;
    zd::core::ProviderResult configure(const zd::core::BuildProfile& preset) override;
    std::vector<zd::core::BuildTarget> targets() const override { return {}; }
    std::vector<std::filesystem::path> sources(const std::string&) const override { return {}; }
    std::optional<std::filesystem::path> compilationDatabase() const override;
    zd::core::ProcessHandle build(const zd::core::BuildRequest& req) override;
    zd::core::ProcessHandle clean(const zd::core::BuildProfile& preset) override;
    zd::core::ProcessHandle test(const zd::core::TestRequest& req) override;
    zd::core::ProcessHandle run(const zd::core::RunRequest& req) override;

  private:
    zd::process::SessionManager* sessions_ = nullptr;
    std::string mesonExe_;
    std::filesystem::path root_;
};

/// Lightweight `ProjectProvider` implementation for Bazel workspaces (`MODULE.bazel` / `WORKSPACE`).
class BazelProjectProvider final : public zd::core::ProjectProvider {
  public:
    explicit BazelProjectProvider(zd::process::SessionManager* sessions = nullptr,
                                  std::string bazelExe = "bazel");
    std::string name() const override { return "Bazel"; }
    bool discover(const std::filesystem::path& root) override;
    zd::core::ProviderResult configure(const zd::core::BuildProfile& preset) override;
    std::vector<zd::core::BuildTarget> targets() const override { return {}; }
    std::vector<std::filesystem::path> sources(const std::string&) const override { return {}; }
    std::optional<std::filesystem::path> compilationDatabase() const override { return std::nullopt; }
    zd::core::ProcessHandle build(const zd::core::BuildRequest& req) override;
    zd::core::ProcessHandle clean(const zd::core::BuildProfile& preset) override;
    zd::core::ProcessHandle test(const zd::core::TestRequest& req) override;
    zd::core::ProcessHandle run(const zd::core::RunRequest& req) override;

  private:
    zd::process::SessionManager* sessions_ = nullptr;
    std::string bazelExe_;
    std::filesystem::path root_;
};

/// Lightweight `ProjectProvider` implementation for Buck2 projects (`BUCK` / `.buckconfig`).
class Buck2ProjectProvider final : public zd::core::ProjectProvider {
  public:
    explicit Buck2ProjectProvider(zd::process::SessionManager* sessions = nullptr,
                                  std::string buck2Exe = "buck2");
    std::string name() const override { return "Buck2"; }
    bool discover(const std::filesystem::path& root) override;
    zd::core::ProviderResult configure(const zd::core::BuildProfile& preset) override;
    std::vector<zd::core::BuildTarget> targets() const override { return {}; }
    std::vector<std::filesystem::path> sources(const std::string&) const override { return {}; }
    std::optional<std::filesystem::path> compilationDatabase() const override { return std::nullopt; }
    zd::core::ProcessHandle build(const zd::core::BuildRequest& req) override;
    zd::core::ProcessHandle clean(const zd::core::BuildProfile& preset) override;
    zd::core::ProcessHandle test(const zd::core::TestRequest& req) override;
    zd::core::ProcessHandle run(const zd::core::RunRequest& req) override;

  private:
    zd::process::SessionManager* sessions_ = nullptr;
    std::string buck2Exe_;
    std::filesystem::path root_;
};

/// Returns names of all detected build systems under `root` (e.g. "CMake + Ninja", "Meson", "Bazel", "Buck2").
std::vector<std::string> detectProjectBuildSystems(const std::filesystem::path& root);

} // namespace zd::build
