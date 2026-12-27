// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "toolchains/inventory.hpp"

#include "json.hpp"
#include "lsp/clangd_bridge.hpp"
#include "util/win_proc.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>
#include <sstream>

namespace zd::toolchains {

namespace {

using json = nlohmann::json;

std::vector<int> parseVersionTuple(const std::string& v) {
    std::vector<int> parts;
    std::string cur;
    for (char ch : v) {
        if (std::isdigit(static_cast<unsigned char>(ch))) {
            cur.push_back(ch);
        } else if (!cur.empty()) {
            parts.push_back(std::atoi(cur.c_str()));
            cur.clear();
        }
    }
    if (!cur.empty()) parts.push_back(std::atoi(cur.c_str()));
    return parts;
}

int compareVersions(const std::vector<int>& a, const std::vector<int>& b) {
    const std::size_t n = std::max(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int av = (i < a.size()) ? a[i] : 0;
        const int bv = (i < b.size()) ? b[i] : 0;
        if (av != bv) return (av < bv) ? -1 : 1;
    }
    return 0;
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string captureFirstLine(const std::string& exe, const std::vector<std::string>& args) {
    const auto out = zd::util::runProcessCapture(exe, args, {}, 8000);
    if (!out.started) return {};
    std::string text = out.stdoutText.empty() ? out.stderrText : out.stdoutText;
    const std::size_t cut = text.find_first_of(std::string(1, static_cast<char>(13)) + static_cast<char>(10));
    if (cut != std::string::npos) text.resize(cut);
    return trim(text);
}

std::string extractFirstSemver(const std::string& line) {
    std::string out;
    bool started = false;
    for (char ch : line) {
        if (std::isdigit(static_cast<unsigned char>(ch))) {
            out.push_back(ch);
            started = true;
        } else if (started && ch == '.') {
            out.push_back(ch);
        } else if (started) {
            break;
        }
    }
    while (!out.empty() && out.back() == '.') out.pop_back();
    return out;
}

std::string detectNewestWindowsSdk() {
#ifdef _WIN32
    const std::filesystem::path incRoot("C:\\Program Files (x86)\\Windows Kits\\10\\Include");
    std::error_code ec;
    if (!std::filesystem::is_directory(incRoot, ec)) return {};
    std::vector<std::string> vers;
    for (const auto& entry : std::filesystem::directory_iterator(incRoot, ec)) {
        if (!entry.is_directory(ec)) continue;
        const std::string name = entry.path().filename().string();
        if (name.rfind("10.0.", 0) == 0) vers.push_back(name);
    }
    if (vers.empty()) return {};
    std::sort(vers.begin(), vers.end(), [](const std::string& a, const std::string& b) {
        const auto ta = parseVersionTuple(a);
        const auto tb = parseVersionTuple(b);
        const int cmp = compareVersions(ta, tb);
        return cmp != 0 ? cmp < 0 : a < b;
    });
    return vers.back();
#else
    return {};
#endif
}

} // namespace

bool ToolchainInventory::satisfiesVersionConstraint(const std::string& actualVersion,
                                                    const std::string& constraint) {
    const std::string c = trim(constraint);
    if (c.empty()) return true;

    std::string op;
    std::string target = c;
    if (c.rfind(">=", 0) == 0) { op = ">="; target = trim(c.substr(2)); }
    else if (c.rfind("<=", 0) == 0) { op = "<="; target = trim(c.substr(2)); }
    else if (c.rfind("==", 0) == 0) { op = "=="; target = trim(c.substr(2)); }
    else if (c.rfind(">", 0) == 0) { op = ">"; target = trim(c.substr(1)); }
    else if (c.rfind("<", 0) == 0) { op = "<"; target = trim(c.substr(1)); }
    else if (c.rfind("=", 0) == 0) { op = "=="; target = trim(c.substr(1)); }
    else if (c.rfind("!=", 0) == 0 || c.rfind("~", 0) == 0 || c.rfind("^", 0) == 0) {
        return false; // unsupported constraint operator: fail closed
    }
    else { op = ">="; }

    const auto a = parseVersionTuple(actualVersion);
    const auto b = parseVersionTuple(target);
    if (a.empty() || b.empty()) return false;
    const int cmp = compareVersions(a, b);
    if (op == ">=") return cmp >= 0;
    if (op == "<=") return cmp <= 0;
    if (op == "==") return cmp == 0;
    if (op == ">") return cmp > 0;
    if (op == "<") return cmp < 0;
    return false;
}

void ToolchainInventory::scan() {
    toolchains_.clear();
    pkgManagers_.clear();
    externalTools_.clear();

    const std::string winSdk = detectNewestWindowsSdk();

#ifdef _WIN32
    // 1. Discover MSVC toolsets via Visual Studio standard roots
    std::set<std::string> seenMsvcVersions;
    for (const char* edition : {"Enterprise", "Professional", "Community", "BuildTools"}) {
        for (const char* year : {"18", "2022"}) {
            const std::filesystem::path msvcRoot =
                std::filesystem::path("C:\\Program Files\\Microsoft Visual Studio") / year / edition /
                "VC" / "Tools" / "MSVC";
            std::error_code ec;
            if (!std::filesystem::is_directory(msvcRoot, ec)) continue;
            for (const auto& entry : std::filesystem::directory_iterator(msvcRoot, ec)) {
                if (!entry.is_directory(ec)) continue;
                const std::string ver = entry.path().filename().string();
                const auto clExe = entry.path() / "bin" / "Hostx64" / "x64" / "cl.exe";
                if (!std::filesystem::is_regular_file(clExe, ec)) continue;
                if (!seenMsvcVersions.insert(ver).second) continue;
                ToolchainRecord rec;
                rec.id = "msvc-" + ver + "-x64";
                rec.compilerFamily = "msvc";
                rec.version = ver;
                rec.path = clExe;
                rec.host = "x86_64-pc-windows-msvc";
                rec.target = "x86_64-pc-windows-msvc";
                rec.linker = "link.exe";
                rec.sdkName = winSdk.empty() ? "" : "Windows SDK";
                rec.sdkVersion = winSdk;
                rec.runtime = "MSVC";
                rec.stdlib = "MSVC STL";
                rec.capabilities = {"c", "c++", "c++20", "pdb", "msbuild"};
                rec.environment = "vcvars64";
                rec.complete = !winSdk.empty();
                toolchains_.push_back(std::move(rec));
            }
        }
    }

    // 2. Discover LLVM clang++ / clang-cl
    const auto lldLink = zd::lsp::findExecutable("lld-link", {"C:\\Program Files\\LLVM\\bin"});
    if (auto clangxx = zd::lsp::findExecutable("clang++", {"C:\\Program Files\\LLVM\\bin"})) {
        const std::string line = captureFirstLine(clangxx->string(), {"--version"});
        ToolchainRecord rec;
        rec.version = extractFirstSemver(line);
        rec.id = "clang-" + (rec.version.empty() ? "unknown" : rec.version) + "-x64";
        rec.compilerFamily = "clang";
        rec.path = *clangxx;
        rec.host = "x86_64-pc-windows-msvc";
        rec.target = "x86_64-pc-windows-msvc";
        rec.linker = lldLink.has_value() ? "lld-link" : "link.exe";
        rec.sdkName = winSdk.empty() ? "" : "Windows SDK";
        rec.sdkVersion = winSdk;
        rec.runtime = "MSVC";
        rec.stdlib = "MSVC STL";
        rec.capabilities = {"c", "c++", "c++20", "codeview", "dwarf", "sanitizers"};
        rec.environment = "direct";
        rec.complete = !winSdk.empty();
        toolchains_.push_back(std::move(rec));
    }
    if (auto clangCl = zd::lsp::findExecutable("clang-cl", {"C:\\Program Files\\LLVM\\bin"})) {
        const std::string line = captureFirstLine(clangCl->string(), {"--version"});
        ToolchainRecord rec;
        rec.version = extractFirstSemver(line);
        rec.id = "clang-cl-" + (rec.version.empty() ? "unknown" : rec.version) + "-x64";
        rec.compilerFamily = "clang-cl";
        rec.path = *clangCl;
        rec.host = "x86_64-pc-windows-msvc";
        rec.target = "x86_64-pc-windows-msvc";
        rec.linker = lldLink.has_value() ? "lld-link" : "link.exe";
        rec.sdkName = winSdk.empty() ? "" : "Windows SDK";
        rec.sdkVersion = winSdk;
        rec.runtime = "MSVC";
        rec.stdlib = "MSVC STL";
        rec.capabilities = {"c", "c++", "c++20", "clang-cl", "lld-link"};
        rec.environment = "vcvars64";
        rec.complete = !winSdk.empty();
        toolchains_.push_back(std::move(rec));
    }
#else
    if (auto clangxx = zd::lsp::findExecutable("clang++", {"/usr/bin", "/usr/local/bin"})) {
        const std::string line = captureFirstLine(clangxx->string(), {"--version"});
        const auto lld = zd::lsp::findExecutable("lld", {"/usr/bin", "/usr/local/bin"});
        ToolchainRecord rec;
        rec.version = extractFirstSemver(line);
        rec.id = "clang-" + (rec.version.empty() ? "unknown" : rec.version) + "-host";
        rec.compilerFamily = "clang";
        rec.path = *clangxx;
        rec.host = "x86_64-unknown-linux-gnu";
        rec.target = "x86_64-unknown-linux-gnu";
        rec.linker = lld.has_value() ? "lld" : "ld";
        rec.runtime = "libstdc++";
        rec.stdlib = "libstdc++";
        rec.capabilities = {"c", "c++", "c++20", "dwarf", "sanitizers"};
        rec.environment = "direct";
        rec.complete = !rec.version.empty();
        toolchains_.push_back(std::move(rec));
    }
#endif

    // 3. GCC / MinGW if installed
    if (auto gxx = zd::lsp::findExecutable("g++")) {
        const std::string line = captureFirstLine(gxx->string(), {"--version"});
        ToolchainRecord rec;
        rec.version = extractFirstSemver(line);
        rec.id = "gcc-" + (rec.version.empty() ? "unknown" : rec.version);
        rec.compilerFamily = "gcc";
        rec.path = *gxx;
        rec.linker = "ld";
        rec.runtime = "libstdc++";
        rec.stdlib = "libstdc++";
        rec.capabilities = {"c", "c++", "c++20"};
        rec.environment = "direct";
        rec.complete = true;
        toolchains_.push_back(std::move(rec));
    }

    // 4. Package managers (vcpkg / conan)
    PackageManagerStatus vcpkg{"vcpkg", false, {}};
    if (const char* root = std::getenv("VCPKG_ROOT")) {
#ifdef _WIN32
        const std::filesystem::path exe = std::filesystem::path(root) / "vcpkg.exe";
#else
        const std::filesystem::path exe = std::filesystem::path(root) / "vcpkg";
#endif
        std::error_code ec;
        if (std::filesystem::is_regular_file(exe, ec)) {
            vcpkg.found = true;
            vcpkg.path = exe;
        }
    }
    if (!vcpkg.found) {
        if (auto p = zd::lsp::findExecutable("vcpkg")) {
            vcpkg.found = true;
            vcpkg.path = *p;
        }
    }
    pkgManagers_.push_back(std::move(vcpkg));

    PackageManagerStatus conan{"conan", false, {}};
    if (auto p = zd::lsp::findExecutable("conan")) {
        conan.found = true;
        conan.path = *p;
    }
    pkgManagers_.push_back(std::move(conan));

    // 5. Auxiliary developer CLI tools & system package installer (used by extensions like zd.vcs.actions)
    std::string sysMgr;
    std::filesystem::path sysMgrPath;
#ifdef _WIN32
    if (auto p = zd::lsp::findExecutable("winget")) {
        sysMgr = "winget";
        sysMgrPath = *p;
    }
    externalTools_.push_back({"winget", !sysMgr.empty(), sysMgrPath, "", ""});

    ExternalToolStatus gh;
    gh.name = "gh";
    gh.installManager = sysMgr;
    gh.installArgs = "install --id GitHub.cli -e --silent --accept-package-agreements --accept-source-agreements";
    if (auto p = zd::lsp::findExecutable("gh", {
            "C:\\Program Files\\GitHub CLI",
            "C:\\Program Files (x86)\\GitHub CLI",
        })) {
        gh.found = true;
        gh.path = *p;
    }
    externalTools_.push_back(std::move(gh));
#else
    if (auto p = zd::lsp::findExecutable("brew")) {
        sysMgr = "brew";
        sysMgrPath = *p;
    } else if (auto p = zd::lsp::findExecutable("apt-get")) {
        sysMgr = "apt-get";
        sysMgrPath = *p;
    }
    externalTools_.push_back({sysMgr.empty() ? "brew" : sysMgr, !sysMgr.empty(), sysMgrPath, "", ""});

    ExternalToolStatus gh;
    gh.name = "gh";
    gh.installManager = sysMgr;
    gh.installArgs = (sysMgr == "brew") ? "install gh" : "install -y gh";
    if (auto p = zd::lsp::findExecutable("gh")) {
        gh.found = true;
        gh.path = *p;
    }
    externalTools_.push_back(std::move(gh));
#endif
}

const ExternalToolStatus* ToolchainInventory::findTool(const std::string& name) const {
    for (const auto& t : externalTools_) {
        if (t.name == name) return &t;
    }
    return nullptr;
}

std::vector<ToolchainDiagnostic> ToolchainInventory::diagnostics() const {
    std::vector<ToolchainDiagnostic> out;
    if (toolchains_.empty()) {
        out.push_back({
            "NO_COMPILER_DETECTED", "warning",
            "No C/C++ compiler detected",
            "No MSVC, Clang, or GCC toolchain was found. Install a compiler or add it to PATH so "
            "Zero Deaths can build, lint, and debug C/C++ projects.",
            {"inspect_toolchain", "open_settings"},
        });
        return out;
    }
    bool anyComplete = false;
    for (const auto& t : toolchains_) {
        if (t.complete) {
            anyComplete = true;
            continue;
        }
        std::string missing;
        if (t.compilerFamily == "msvc" || t.compilerFamily == "clang" || t.compilerFamily == "clang-cl") {
            if (t.sdkName.empty() || t.sdkVersion.empty()) missing = "Windows SDK headers/libraries";
        }
        if (missing.empty()) missing = "required SDK or linker components";
        out.push_back({
            "TOOLCHAIN_INCOMPLETE", "warning",
            "Incomplete " + t.compilerFamily + " toolchain",
            t.compilerFamily + " " + t.version + " at " + t.path.string() +
                " is missing " + missing + ".",
            {"inspect_toolchain", "open_settings"},
        });
    }
    if (!anyComplete) {
        out.push_back({
            "NO_COMPILER_DETECTED", "warning",
            "No usable C/C++ compiler detected",
            "Compiler binaries were found, but none have a complete SDK/linker setup for building.",
            {"inspect_toolchain", "open_settings"},
        });
    }
    return out;
}

std::vector<std::string> ToolchainInventory::silentInstallArgs(const std::string& toolName,
                                                               const std::string& managerName) {
    if (toolName == "gh") {
        if (managerName == "winget") {
            return {"install", "--id", "GitHub.cli", "-e", "--silent",
                    "--accept-package-agreements", "--accept-source-agreements"};
        }
        if (managerName == "brew") return {"install", "gh"};
        if (managerName == "apt-get") return {"install", "-y", "gh"};
    }
    return {};
}

std::string ToolchainInventory::toJson() const {
    json arr = json::array();
    for (const auto& t : toolchains_) {
        arr.push_back({
            {"id", t.id},
            {"compilerFamily", t.compilerFamily},
            {"version", t.version},
            {"path", t.path.generic_string()},
            {"host", t.host},
            {"target", t.target},
            {"linker", t.linker},
            {"sdkName", t.sdkName},
            {"sdkVersion", t.sdkVersion},
            {"runtime", t.runtime},
            {"stdlib", t.stdlib},
            {"capabilities", t.capabilities},
            {"complete", t.complete},
        });
    }
    return arr.dump(2);
}

} // namespace zd::toolchains
