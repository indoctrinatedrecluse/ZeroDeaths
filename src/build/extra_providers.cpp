// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "build/extra_providers.hpp"

namespace zd::build {

namespace {

bool existsFile(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::exists(p, ec);
}

zd::core::ProcessHandle startTool(zd::process::SessionManager* sessions,
                                  const std::string& label,
                                  zd::process::SessionKind kind,
                                  const std::string& exe,
                                  const std::vector<std::string>& args,
                                  const std::filesystem::path& cwd) {
    if (!sessions || cwd.empty()) {
        return {};
    }
    zd::process::SessionLaunchSpec spec;
    spec.label = label;
    spec.kind = kind;
    spec.executable = exe;
    spec.args = args;
    spec.workingDirectory = cwd;
    return {sessions->start(spec)};
}

} // namespace

// --- Meson ---
MesonProjectProvider::MesonProjectProvider(zd::process::SessionManager* sessions, std::string mesonExe)
    : sessions_(sessions), mesonExe_(std::move(mesonExe)) {}

bool MesonProjectProvider::discover(const std::filesystem::path& root) {
    if (!existsFile(root / "meson.build")) return false;
    root_ = root;
    return true;
}

zd::core::ProviderResult MesonProjectProvider::configure(const zd::core::BuildProfile& preset) {
    const std::string buildDir = preset.name.empty() ? "builddir" : ("build-" + preset.name);
    auto h = startTool(sessions_, "Meson Setup", zd::process::SessionKind::Build,
                       mesonExe_, {"setup", buildDir}, root_);
    return {h.valid(), h.valid() ? ("Started Meson setup session #" + std::to_string(h.sessionId))
                                 : "SessionManager unavailable"};
}

std::optional<std::filesystem::path> MesonProjectProvider::compilationDatabase() const {
    const auto p = root_ / "builddir" / "compile_commands.json";
    return existsFile(p) ? std::optional<std::filesystem::path>(p) : std::nullopt;
}

zd::core::ProcessHandle MesonProjectProvider::build(const zd::core::BuildRequest&) {
    return startTool(sessions_, "Meson Compile", zd::process::SessionKind::Build,
                     mesonExe_, {"compile", "-C", "builddir"}, root_);
}

zd::core::ProcessHandle MesonProjectProvider::clean(const zd::core::BuildProfile&) {
    return startTool(sessions_, "Meson Clean", zd::process::SessionKind::Build,
                     mesonExe_, {"compile", "-C", "builddir", "--clean"}, root_);
}

zd::core::ProcessHandle MesonProjectProvider::test(const zd::core::TestRequest&) {
    return startTool(sessions_, "Meson Test", zd::process::SessionKind::Test,
                     mesonExe_, {"test", "-C", "builddir", "--print-errorlogs"}, root_);
}

zd::core::ProcessHandle MesonProjectProvider::run(const zd::core::RunRequest& req) {
    if (!req.target.artifactPath) return {};
    return startTool(sessions_, "Run: " + req.target.name, zd::process::SessionKind::Tool,
                     req.target.artifactPath->string(), req.args, root_);
}

// --- Bazel ---
BazelProjectProvider::BazelProjectProvider(zd::process::SessionManager* sessions, std::string bazelExe)
    : sessions_(sessions), bazelExe_(std::move(bazelExe)) {}

bool BazelProjectProvider::discover(const std::filesystem::path& root) {
    if (!existsFile(root / "MODULE.bazel") &&
        !existsFile(root / "WORKSPACE") &&
        !existsFile(root / "WORKSPACE.bazel")) {
        return false;
    }
    root_ = root;
    return true;
}

zd::core::ProviderResult BazelProjectProvider::configure(const zd::core::BuildProfile&) {
    return {true, "Bazel configures lazily on build/query"};
}

zd::core::ProcessHandle BazelProjectProvider::build(const zd::core::BuildRequest& req) {
    std::vector<std::string> args = {"build"};
    if (req.targets.empty()) {
        args.push_back("//...");
    } else {
        args.insert(args.end(), req.targets.begin(), req.targets.end());
    }
    return startTool(sessions_, "Bazel Build", zd::process::SessionKind::Build, bazelExe_, args, root_);
}

zd::core::ProcessHandle BazelProjectProvider::clean(const zd::core::BuildProfile&) {
    return startTool(sessions_, "Bazel Clean", zd::process::SessionKind::Build, bazelExe_, {"clean"}, root_);
}

zd::core::ProcessHandle BazelProjectProvider::test(const zd::core::TestRequest& req) {
    std::vector<std::string> args = {"test", req.filterRegex.empty() ? "//..." : req.filterRegex};
    return startTool(sessions_, "Bazel Test", zd::process::SessionKind::Test, bazelExe_, args, root_);
}

zd::core::ProcessHandle BazelProjectProvider::run(const zd::core::RunRequest& req) {
    return startTool(sessions_, "Bazel Run", zd::process::SessionKind::Tool,
                     bazelExe_, {"run", req.target.name}, root_);
}

// --- Buck2 ---
Buck2ProjectProvider::Buck2ProjectProvider(zd::process::SessionManager* sessions, std::string buck2Exe)
    : sessions_(sessions), buck2Exe_(std::move(buck2Exe)) {}

bool Buck2ProjectProvider::discover(const std::filesystem::path& root) {
    if (!existsFile(root / ".buckconfig") && !existsFile(root / "BUCK")) {
        return false;
    }
    root_ = root;
    return true;
}

zd::core::ProviderResult Buck2ProjectProvider::configure(const zd::core::BuildProfile&) {
    return {true, "Buck2 configures hermetic graph automatically"};
}

zd::core::ProcessHandle Buck2ProjectProvider::build(const zd::core::BuildRequest& req) {
    std::vector<std::string> args = {"build"};
    if (req.targets.empty()) {
        args.push_back("//...");
    } else {
        args.insert(args.end(), req.targets.begin(), req.targets.end());
    }
    return startTool(sessions_, "Buck2 Build", zd::process::SessionKind::Build, buck2Exe_, args, root_);
}

zd::core::ProcessHandle Buck2ProjectProvider::clean(const zd::core::BuildProfile&) {
    return startTool(sessions_, "Buck2 Clean", zd::process::SessionKind::Build, buck2Exe_, {"clean"}, root_);
}

zd::core::ProcessHandle Buck2ProjectProvider::test(const zd::core::TestRequest& req) {
    std::vector<std::string> args = {"test", req.filterRegex.empty() ? "//..." : req.filterRegex};
    return startTool(sessions_, "Buck2 Test", zd::process::SessionKind::Test, buck2Exe_, args, root_);
}

zd::core::ProcessHandle Buck2ProjectProvider::run(const zd::core::RunRequest& req) {
    return startTool(sessions_, "Buck2 Run", zd::process::SessionKind::Tool,
                     buck2Exe_, {"run", req.target.name}, root_);
}

std::vector<std::string> detectProjectBuildSystems(const std::filesystem::path& root) {
    std::vector<std::string> found;
    if (existsFile(root / "CMakeLists.txt")) found.push_back("CMake + Ninja");
    MesonProjectProvider meson;
    if (meson.discover(root)) found.push_back(meson.name());
    BazelProjectProvider bazel;
    if (bazel.discover(root)) found.push_back(bazel.name());
    Buck2ProjectProvider buck2;
    if (buck2.discover(root)) found.push_back(buck2.name());
    return found;
}

} // namespace zd::build
