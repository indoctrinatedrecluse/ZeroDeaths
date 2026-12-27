// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace zd::core {

struct BuildProfile {
    std::string name;
    std::string configurePreset;
    std::string buildPreset;
    std::string testPreset;
    bool usesSanitizers = false;
};

struct BuildTarget {
    std::string id;
    std::string name;
    std::string type; // e.g. EXECUTABLE, STATIC_LIBRARY, SHARED_LIBRARY
    std::optional<std::filesystem::path> artifactPath;
};

struct BuildRequest {
    BuildProfile profile;
    std::vector<std::string> targets; // empty = default/all
    int jobs = 0;                     // 0 = backend default
};

struct TestRequest {
    BuildProfile profile;
    std::string filterRegex;
};

struct RunRequest {
    BuildTarget target;
    std::vector<std::string> args;
    std::filesystem::path workingDirectory;
};

struct ProcessHandle {
    std::uint64_t sessionId = 0;
    bool valid() const { return sessionId != 0; }
};

struct ProviderResult {
    bool ok = false;
    std::string message;
};

/// Abstract build-system contract so CMake + Ninja (Phase 1) can be extended
/// later with Meson, Bazel, or Buck2 without coupling the UI to one backend.
class ProjectProvider {
  public:
    virtual ~ProjectProvider() = default;

    virtual std::string name() const = 0;
    virtual bool discover(const std::filesystem::path& root) = 0;
    virtual ProviderResult configure(const BuildProfile& preset) = 0;
    virtual std::vector<BuildTarget> targets() const = 0;
    virtual std::vector<std::filesystem::path> sources(const std::string& targetId) const = 0;
    virtual std::optional<std::filesystem::path> compilationDatabase() const = 0;
    virtual ProcessHandle build(const BuildRequest& req) = 0;
    virtual ProcessHandle clean(const BuildProfile& preset) = 0;
    virtual ProcessHandle test(const TestRequest& req) = 0;
    virtual ProcessHandle run(const RunRequest& req) = 0;
};

} // namespace zd::core
