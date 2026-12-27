// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "util/num_parse.hpp"
#include "lsp/clangd_bridge.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <sstream>

namespace zd::lsp {

namespace {

std::vector<std::filesystem::path> splitPathEnv() {
    std::vector<std::filesystem::path> dirs;
    const char* env = std::getenv("PATH");
    if (!env) {
        return dirs;
    }
#ifdef _WIN32
    constexpr char sep = ';';
#else
    constexpr char sep = ':';
#endif
    std::istringstream iss(env);
    std::string entry;
    while (std::getline(iss, entry, sep)) {
        if (!entry.empty()) {
            dirs.emplace_back(entry);
        }
    }
    return dirs;
}

std::vector<std::filesystem::path> platformExtraSearchDirs() {
    std::vector<std::filesystem::path> dirs;
#ifdef _WIN32
    dirs.emplace_back("C:\\Program Files\\LLVM\\bin");
    dirs.emplace_back("C:\\Program Files\\CMake\\bin");
    dirs.emplace_back("C:\\Program Files\\Git\\cmd");
    for (const char* edition : {"Enterprise", "Professional", "Community", "BuildTools"}) {
        for (const char* year : {"18", "2022"}) {
            const std::filesystem::path vsBase =
                std::filesystem::path("C:\\Program Files\\Microsoft Visual Studio") / year / edition;
            dirs.push_back(vsBase / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake" / "CMake" / "bin");
            dirs.push_back(vsBase / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake" / "Ninja");
            dirs.push_back(vsBase / "VC" / "Tools" / "Llvm" / "x64" / "bin");
        }
    }
    if (const char* localApp = std::getenv("LOCALAPPDATA")) {
        dirs.push_back(std::filesystem::path(localApp) / "Microsoft" / "WinGet" / "Links");
        const auto wingetPkgs = std::filesystem::path(localApp) / "Microsoft" / "WinGet" / "Packages";
        std::error_code ec;
        if (std::filesystem::is_directory(wingetPkgs, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(wingetPkgs, ec)) {
                if (entry.is_directory()) {
                    dirs.push_back(entry.path());
                }
            }
        }
    }
    if (const char* userProfile = std::getenv("USERPROFILE")) {
        dirs.push_back(std::filesystem::path(userProfile) / ".local" / "bin");
        dirs.push_back(std::filesystem::path(userProfile) / ".cargo" / "bin");
    }
#else
    dirs.emplace_back("/usr/bin");
    dirs.emplace_back("/usr/local/bin");
    dirs.emplace_back("/opt/homebrew/bin");
#endif
    return dirs;
}

ToolStatus probe(const std::string& id,
                 const std::string& displayName,
                 const std::string& exe,
                 const std::vector<std::filesystem::path>& extraDirs) {
    ToolStatus s;
    s.id = id;
    s.displayName = displayName;
    if (auto p = findExecutable(exe, extraDirs)) {
        s.found = true;
        s.path = std::move(*p);
    }
    return s;
}

} // namespace

std::vector<ToolStatus> ToolchainReport::all() const {
    return {cmake, ninja, ctest, clangd, clangFormat, clangTidy, lldbDap,
            jj, git, diffmantic, difftastic, astGrep, tracyCapture, semgrep};
}

std::optional<std::filesystem::path> findExecutable(const std::string& executableName,
                                                    const std::vector<std::filesystem::path>& extraDirs) {
    std::vector<std::filesystem::path> dirs = splitPathEnv();
    dirs.insert(dirs.end(), extraDirs.begin(), extraDirs.end());

    std::vector<std::string> candidates = {executableName};
#ifdef _WIN32
    if (executableName.size() < 4 ||
        executableName.compare(executableName.size() - 4, 4, ".exe") != 0) {
        candidates.push_back(executableName + ".exe");
    }
#endif

    std::error_code ec;
    for (const auto& dir : dirs) {
        for (const auto& name : candidates) {
            const auto candidate = dir / name;
            if (std::filesystem::is_regular_file(candidate, ec)) {
                return candidate;
            }
        }
    }
    return std::nullopt;
}

ToolchainReport discoverToolchain() {
    const auto extra = platformExtraSearchDirs();
    ToolchainReport r;
    r.cmake = probe("cmake", "CMake", "cmake", extra);
    r.ninja = probe("ninja", "Ninja", "ninja", extra);
    r.ctest = probe("ctest", "CTest", "ctest", extra);
    r.clangd = probe("clangd", "clangd", "clangd", extra);
    r.clangFormat = probe("clang-format", "clang-format", "clang-format", extra);
    r.clangTidy = probe("clang-tidy", "clang-tidy", "clang-tidy", extra);
    r.lldbDap = probe("lldb-dap", "lldb-dap", "lldb-dap", extra);
    r.jj = probe("jj", "Jujutsu (jj)", "jj", extra);
    r.git = probe("git", "Git", "git", extra);
    r.diffmantic = probe("diffm", "diffmantic (AST diff)", "diffm", extra);
    r.difftastic = probe("difft", "difftastic", "difft", extra);
    r.astGrep = probe("sg", "ast-grep (sg)", "sg", extra);
    r.tracyCapture = probe("tracy-capture", "Tracy Capture", "tracy-capture", extra);
    r.semgrep = probe("semgrep", "Semgrep", "semgrep", extra);
    return r;
}

bool ensureClangdConfig(const std::filesystem::path& workspaceRoot,
                        const std::filesystem::path& compileCommandsDir,
                        std::string& messageOut) {
    std::error_code ec;
    const auto cfgPath = workspaceRoot / ".clangd";
    if (std::filesystem::exists(cfgPath, ec)) {
        messageOut = "Existing .clangd preserved at " + cfgPath.string();
        return true;
    }

    const std::string relOrAbs = compileCommandsDir.generic_string();
    std::ofstream out(cfgPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        messageOut = "Failed to write " + cfgPath.string();
        return false;
    }
    out << "# Generated by ZeroDeaths (Phase 1)\n"
        << "CompileFlags:\n"
        << "  CompilationDatabase: " << relOrAbs << "\n";
    out.flush();
    messageOut = "Generated " + cfgPath.string() + " -> " + relOrAbs;
    return true;
}

std::vector<std::string> buildClangFormatArgs(const std::filesystem::path& filePath,
                                              bool inPlace) {
    std::vector<std::string> args;
    if (inPlace) {
        args.push_back("-i");
    }
    args.push_back("--style=file");
    args.push_back("--fallback-style=LLVM");
    args.push_back(filePath.string());
    return args;
}

std::vector<std::string> buildClangTidyArgs(const std::filesystem::path& filePath,
                                            const std::filesystem::path& compileCommandsDir) {
    std::vector<std::string> args;
    if (!compileCommandsDir.empty()) {
        args.push_back("-p");
        args.push_back(compileCommandsDir.string());
    }
    args.push_back(filePath.string());
    return args;
}

std::vector<TidyDiagnostic> parseClangTidyOutput(const std::string& rawOutput) {
    // Matches: path/to/file.cpp:42:10: warning: message [check-name]
    static const std::regex kPattern(R"(^(.+?):(\d+):(\d+):\s*(error|warning|note):\s*(.+?)(?:\s+\[([^\]]+)\])?\s*$)");
    std::vector<TidyDiagnostic> out;
    std::istringstream iss(rawOutput);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::smatch m;
        if (std::regex_match(line, m, kPattern)) {
            TidyDiagnostic d;
            d.file = m[1].str();
            d.line = zd::util::parseIntOr(m[2].str(), 0);
            d.column = zd::util::parseIntOr(m[3].str(), 0);
            d.severity = m[4].str();
            d.message = m[5].str();
            if (m[6].matched) d.check = m[6].str();
            out.push_back(std::move(d));
        }
    }
    return out;
}

} // namespace zd::lsp
