// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "util/num_parse.hpp"
#include "build/cmake_project_provider.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>
#include <unordered_map>

namespace zd::build {

namespace {

using json = nlohmann::json;

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string replaceAll(std::string str, const std::string& from, const std::string& to) {
    if (from.empty()) {
        return str;
    }
    std::size_t pos = 0;
    while ((pos = str.find(from, pos)) != std::string::npos) {
        str.replace(pos, from.size(), to);
        pos += to.size();
    }
    return str;
}

std::string expandPresetMacros(std::string value,
                               const std::filesystem::path& sourceDir,
                               const std::string& presetName) {
    value = replaceAll(value, "${sourceDir}", sourceDir.generic_string());
    value = replaceAll(value, "${presetName}", presetName);
    return value;
}

bool containsSanitizerHint(const std::string& text) {
    const std::string low = toLower(text);
    return low.find("asan") != std::string::npos || low.find("ubsan") != std::string::npos ||
           low.find("tsan") != std::string::npos || low.find("msan") != std::string::npos ||
           low.find("fsanitize=") != std::string::npos || low.find("sanitize") != std::string::npos;
}

struct RawPreset {
    std::string name;
    std::string displayName;
    std::string generator;
    std::string binaryDir;
    std::string buildType;
    std::vector<std::string> inherits;
    std::string cacheDump;
    bool hidden = false;
};

void loadPresetFile(const std::filesystem::path& filePath,
                    std::unordered_map<std::string, RawPreset>& out) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) {
        return;
    }
    json doc;
    try {
        in >> doc;
    } catch (...) {
        return;
    }
    if (!doc.contains("configurePresets") || !doc["configurePresets"].is_array()) {
        return;
    }

    try {
        for (const auto& entry : doc["configurePresets"]) {
            if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string()) {
                continue;
            }
            auto strOf = [&entry](const char* k, const std::string& def = {}) -> std::string {
                return (entry.contains(k) && entry[k].is_string()) ? entry[k].get<std::string>() : def;
            };
            RawPreset p;
            p.name = strOf("name");
            p.displayName = strOf("displayName", p.name);
            p.generator = strOf("generator");
            p.binaryDir = strOf("binaryDir");
            p.hidden = entry.contains("hidden") && entry["hidden"].is_boolean() && entry["hidden"].get<bool>();
            if (entry.contains("inherits")) {
                if (entry["inherits"].is_string()) {
                    p.inherits.push_back(entry["inherits"].get<std::string>());
                } else if (entry["inherits"].is_array()) {
                    for (const auto& h : entry["inherits"]) {
                        if (h.is_string()) {
                            p.inherits.push_back(h.get<std::string>());
                        }
                    }
                }
            }
            if (entry.contains("cacheVariables") && entry["cacheVariables"].is_object()) {
                const auto& cv = entry["cacheVariables"];
                p.cacheDump = cv.dump();
                if (cv.contains("CMAKE_BUILD_TYPE") && cv["CMAKE_BUILD_TYPE"].is_string()) {
                    p.buildType = cv["CMAKE_BUILD_TYPE"].get<std::string>();
                }
            }
            out[p.name] = std::move(p);
        }
    } catch (...) {
        // Ignore malformed preset entries
    }
}

void resolveInheritance(const std::string& name,
                        const std::unordered_map<std::string, RawPreset>& rawMap,
                        std::unordered_map<std::string, CMakePresetInfo>& resolved,
                        std::unordered_map<std::string, bool>& visiting,
                        const std::filesystem::path& sourceDir) {
    if (resolved.count(name) || visiting[name]) {
        return;
    }
    auto it = rawMap.find(name);
    if (it == rawMap.end()) {
        return;
    }
    visiting[name] = true;
    const RawPreset& raw = it->second;

    CMakePresetInfo info;
    info.profile.name = raw.name;
    info.profile.configurePreset = raw.name;
    info.profile.buildPreset = raw.name;
    info.profile.testPreset = raw.name;
    info.displayName = raw.displayName;
    info.hidden = raw.hidden;

    std::string combinedHints = raw.name + " " + raw.displayName + " " + raw.cacheDump;

    for (const auto& parentName : raw.inherits) {
        resolveInheritance(parentName, rawMap, resolved, visiting, sourceDir);
        auto pit = resolved.find(parentName);
        if (pit != resolved.end()) {
            if (info.generator.empty()) {
                info.generator = pit->second.generator;
            }
            if (info.binaryDir.empty()) {
                info.binaryDir = pit->second.binaryDir;
            }
            if (info.buildType.empty()) {
                info.buildType = pit->second.buildType;
            }
            if (pit->second.profile.usesSanitizers) {
                info.profile.usesSanitizers = true;
            }
        }
    }

    if (!raw.generator.empty()) {
        info.generator = raw.generator;
    }
    if (!raw.binaryDir.empty()) {
        info.binaryDir = raw.binaryDir;
    }
    if (!raw.buildType.empty()) {
        info.buildType = raw.buildType;
    }
    // Keep `${sourceDir}` and `${presetName}` unexpanded here so child presets
    // inheriting `binaryDir` expand `${presetName}` against their own name.
    if (containsSanitizerHint(combinedHints)) {
        info.profile.usesSanitizers = true;
    }

    visiting[name] = false;
    resolved[name] = std::move(info);
}

std::optional<json> readJsonFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    try {
        json j;
        in >> j;
        return j;
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace

CMakeProjectProvider::CMakeProjectProvider(zd::process::SessionManager* sessions,
                                           std::string cmakeExecutable,
                                           std::string ctestExecutable)
    : sessions_(sessions),
      cmakeExe_(std::move(cmakeExecutable)),
      ctestExe_(std::move(ctestExecutable)) {}

void CMakeProjectProvider::setToolExecutables(std::string cmakeExe, std::string ctestExe) {
    cmakeExe_ = std::move(cmakeExe);
    ctestExe_ = std::move(ctestExe);
}

std::vector<CMakePresetInfo> CMakeProjectProvider::parsePresets(const std::filesystem::path& root) {
    std::unordered_map<std::string, RawPreset> rawMap;
    loadPresetFile(root / "CMakePresets.json", rawMap);
    loadPresetFile(root / "CMakeUserPresets.json", rawMap);

    std::unordered_map<std::string, CMakePresetInfo> resolved;
    std::unordered_map<std::string, bool> visiting;
    for (const auto& [name, _] : rawMap) {
        resolveInheritance(name, rawMap, resolved, visiting, root);
    }

    std::vector<CMakePresetInfo> out;
    for (auto& [_, info] : resolved) {
        if (!info.hidden) {
            if (!info.binaryDir.empty()) {
                info.binaryDir =
                    expandPresetMacros(info.binaryDir.generic_string(), root, info.profile.name);
            }
            out.push_back(std::move(info));
        }
    }
    std::sort(out.begin(), out.end(), [](const CMakePresetInfo& a, const CMakePresetInfo& b) {
        return a.profile.name < b.profile.name;
    });
    return out;
}

bool CMakeProjectProvider::discover(const std::filesystem::path& root) {
    std::error_code ec;
    if (!std::filesystem::exists(root / "CMakeLists.txt", ec)) {
        return false;
    }
    root_ = root;
    presets_ = parsePresets(root);
    targets_.clear();
    sourcesByTarget_.clear();

    if (!presets_.empty()) {
        activeBuildDir_ = presets_.front().binaryDir;
    } else {
        activeBuildDir_ = root_ / "build";
    }

    if (!activeBuildDir_.empty()) {
        std::string err;
        loadFileApiReply(activeBuildDir_, err);
    }
    return true;
}

void CMakeProjectProvider::setActivePreset(const std::string& configurePresetName) {
    for (const auto& p : presets_) {
        if (p.profile.name == configurePresetName) {
            activeBuildDir_ = p.binaryDir;
            std::string err;
            loadFileApiReply(activeBuildDir_, err);
            return;
        }
    }
}

bool CMakeProjectProvider::writeFileApiQuery(const std::filesystem::path& buildDir, std::string& errorOut) {
    std::error_code ec;
    const auto queryDir = buildDir / ".cmake" / "api" / "v1" / "query" / "client-zerodeaths";
    std::filesystem::create_directories(queryDir, ec);
    if (ec) {
        errorOut = "Failed to create CMake File API query directory: " + ec.message();
        return false;
    }

    for (const char* name : {"codemodel-v2", "toolchains-v1", "cmakeFiles-v1", "cache-v2"}) {
        std::ofstream out(queryDir / name, std::ios::binary | std::ios::trunc);
        if (!out) {
            errorOut = std::string("Failed to write query file: ") + name;
            return false;
        }
    }
    return true;
}

bool CMakeProjectProvider::loadFileApiReply(const std::filesystem::path& buildDir, std::string& errorOut) {
    std::error_code ec;
    const auto replyDir = buildDir / ".cmake" / "api" / "v1" / "reply";
    if (!std::filesystem::exists(replyDir, ec)) {
        errorOut = "No CMake File API reply directory found at " + replyDir.string();
        return false;
    }

    // Pick newest index-*.json lexicographically (CMake encodes timestamp in filename)
    std::filesystem::path indexPath;
    for (const auto& entry : std::filesystem::directory_iterator(replyDir, ec)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string fname = entry.path().filename().string();
        if (fname.rfind("index-", 0) == 0 && entry.path().extension() == ".json") {
            if (indexPath.empty() || fname > indexPath.filename().string()) {
                indexPath = entry.path();
            }
        }
    }
    if (indexPath.empty()) {
        errorOut = "No index-*.json found in CMake File API reply directory";
        return false;
    }

    auto indexJson = readJsonFile(indexPath);
    if (!indexJson) {
        errorOut = "Failed to parse " + indexPath.string();
        return false;
    }

    std::string codemodelFile;
    if (indexJson->is_object() && indexJson->contains("reply") && (*indexJson)["reply"].is_object()) {
        const auto& reply = (*indexJson)["reply"];
        if (reply.contains("client-zerodeaths") && reply["client-zerodeaths"].is_object()) {
            const auto& clientReply = reply["client-zerodeaths"];
            if (clientReply.contains("codemodel-v2") && clientReply["codemodel-v2"].is_object() &&
                clientReply["codemodel-v2"].contains("jsonFile") && clientReply["codemodel-v2"]["jsonFile"].is_string()) {
                codemodelFile = clientReply["codemodel-v2"]["jsonFile"].get<std::string>();
            }
        }
    }
    if (codemodelFile.empty() && indexJson->is_object() && indexJson->contains("objects") && (*indexJson)["objects"].is_array()) {
        for (const auto& obj : (*indexJson)["objects"]) {
            if (!obj.is_object()) continue;
            if (obj.contains("kind") && obj["kind"].is_string() && obj["kind"].get<std::string>() == "codemodel" &&
                obj.contains("jsonFile") && obj["jsonFile"].is_string()) {
                codemodelFile = obj["jsonFile"].get<std::string>();
                break;
            }
        }
    }
    if (codemodelFile.empty()) {
        errorOut = "codemodel-v2 reference missing in " + indexPath.string();
        return false;
    }

    auto codemodel = readJsonFile(replyDir / codemodelFile);
    if (!codemodel || !codemodel->contains("configurations") || !(*codemodel)["configurations"].is_array()) {
        errorOut = "Failed to parse codemodel-v2 reply";
        return false;
    }

    targets_.clear();
    sourcesByTarget_.clear();

    const auto& configs = (*codemodel)["configurations"];
    if (configs.empty()) {
        return true;
    }

    const auto& config = configs[0];
    if (!config.contains("targets") || !config["targets"].is_array()) {
        return true;
    }

    try {
        for (const auto& tref : config["targets"]) {
            if (!tref.is_object()) continue;
            const std::string targetJsonFile = (tref.contains("jsonFile") && tref["jsonFile"].is_string())
                                                   ? tref["jsonFile"].get<std::string>() : std::string{};
            if (targetJsonFile.empty()) {
                continue;
            }
            auto tdoc = readJsonFile(replyDir / targetJsonFile);
            if (!tdoc || !tdoc->is_object()) {
                continue;
            }
            auto tStr = [&tdoc](const char* k) -> std::string {
                return (tdoc->contains(k) && (*tdoc)[k].is_string()) ? (*tdoc)[k].get<std::string>() : std::string{};
            };

            zd::core::BuildTarget bt;
            bt.id = tStr("id");
            if (bt.id.empty() && tref.contains("id") && tref["id"].is_string()) {
                bt.id = tref["id"].get<std::string>();
            }
            bt.name = tStr("name");
            if (bt.name.empty() && tref.contains("name") && tref["name"].is_string()) {
                bt.name = tref["name"].get<std::string>();
            }
            bt.type = tStr("type");

            if (tdoc->contains("artifacts") && (*tdoc)["artifacts"].is_array() && !(*tdoc)["artifacts"].empty() &&
                (*tdoc)["artifacts"][0].is_object()) {
                const auto& art = (*tdoc)["artifacts"][0];
                const std::string relArtifact = (art.contains("path") && art["path"].is_string())
                                                    ? art["path"].get<std::string>() : std::string{};
                if (!relArtifact.empty()) {
                    bt.artifactPath = (buildDir / relArtifact).lexically_normal();
                }
            }

            std::vector<std::filesystem::path> srcList;
            if (tdoc->contains("sources") && (*tdoc)["sources"].is_array()) {
                for (const auto& s : (*tdoc)["sources"]) {
                    if (!s.is_object() || !s.contains("path") || !s["path"].is_string()) continue;
                    const std::string p = s["path"].get<std::string>();
                    if (!p.empty()) {
                        srcList.push_back(root_.empty() ? std::filesystem::path(p)
                                                        : (root_ / p).lexically_normal());
                    }
                }
            }
            sourcesByTarget_[bt.id] = std::move(srcList);
            targets_.push_back(std::move(bt));
        }
    } catch (...) {
        errorOut = "Malformed CMake File API reply";
        return false;
    }

    std::sort(targets_.begin(), targets_.end(), [](const zd::core::BuildTarget& a, const zd::core::BuildTarget& b) {
        return a.name < b.name;
    });
    return true;
}

std::vector<CompilerDiagnostic> CMakeProjectProvider::diagnostics() const {
    std::lock_guard<std::mutex> lock(diagnosticsMutex_);
    return diagnostics_;
}

void CMakeProjectProvider::clearDiagnostics() {
    std::lock_guard<std::mutex> lock(diagnosticsMutex_);
    diagnostics_.clear();
}

void CMakeProjectProvider::appendDiagnostic(CompilerDiagnostic diag) {
    std::lock_guard<std::mutex> lock(diagnosticsMutex_);
    diagnostics_.push_back(std::move(diag));
}

zd::core::ProviderResult CMakeProjectProvider::configure(const zd::core::BuildProfile& preset) {
    zd::core::ProviderResult res;
    if (root_.empty()) {
        res.message = "No CMake project discovered";
        return res;
    }

    setActivePreset(preset.configurePreset);
    if (!activeBuildDir_.empty()) {
        std::string qerr;
        writeFileApiQuery(activeBuildDir_, qerr);
    }

    if (!sessions_) {
        res.message = "SessionManager not attached";
        return res;
    }

    clearDiagnostics();
    zd::process::SessionLaunchSpec spec;
    spec.label = "CMake Configure (" + preset.name + ")";
    spec.kind = zd::process::SessionKind::Build;
    spec.executable = cmakeExe_;
    spec.workingDirectory = root_;
    if (!preset.configurePreset.empty()) {
        spec.args = {"--preset", preset.configurePreset};
    } else {
        spec.args = {"-S", root_.string(), "-B", activeBuildDir_.string(), "-G", "Ninja",
                     "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"};
    }

    const auto sid = sessions_->start(spec, [this](std::uint64_t, const std::string& line) {
        if (auto d = parseDiagnosticLine(line)) {
            appendDiagnostic(std::move(*d));
        }
    });
    lastConfigureSessionId_ = sid;
    res.ok = sid != 0;
    res.message = res.ok ? ("Started configure session #" + std::to_string(sid))
                         : "Failed to start configure session";
    return res;
}

std::vector<zd::core::BuildTarget> CMakeProjectProvider::targets() const {
    return targets_;
}

std::vector<std::filesystem::path> CMakeProjectProvider::sources(const std::string& targetId) const {
    auto it = sourcesByTarget_.find(targetId);
    if (it == sourcesByTarget_.end()) {
        return {};
    }
    return it->second;
}

std::optional<std::filesystem::path> CMakeProjectProvider::compilationDatabase() const {
    std::error_code ec;
    if (!activeBuildDir_.empty()) {
        const auto p = activeBuildDir_ / "compile_commands.json";
        if (std::filesystem::exists(p, ec)) {
            return p;
        }
    }
    const auto rootFallback = root_ / "compile_commands.json";
    if (!root_.empty() && std::filesystem::exists(rootFallback, ec)) {
        return rootFallback;
    }
    return std::nullopt;
}

zd::core::ProcessHandle CMakeProjectProvider::build(const zd::core::BuildRequest& req) {
    if (!sessions_ || root_.empty()) {
        return {};
    }
    clearDiagnostics();
    zd::process::SessionLaunchSpec spec;
    spec.label = "Build (" + req.profile.name + ")";
    spec.kind = zd::process::SessionKind::Build;
    spec.executable = cmakeExe_;
    spec.workingDirectory = root_;
    if (!req.profile.buildPreset.empty()) {
        spec.args = {"--build", "--preset", req.profile.buildPreset};
    } else {
        spec.args = {"--build", activeBuildDir_.string()};
    }
    if (!req.targets.empty()) {
        spec.args.push_back("--target");
        for (const auto& t : req.targets) {
            spec.args.push_back(t);
        }
    }
    if (req.jobs > 0) {
        spec.args.push_back("-j");
        spec.args.push_back(std::to_string(req.jobs));
    }

    zd::core::ProcessHandle handle;
    handle.sessionId = sessions_->start(spec, [this](std::uint64_t, const std::string& line) {
        if (auto d = parseDiagnosticLine(line)) {
            appendDiagnostic(std::move(*d));
        }
    });
    lastBuildSessionId_ = handle.sessionId;
    return handle;
}

zd::core::ProcessHandle CMakeProjectProvider::clean(const zd::core::BuildProfile& preset) {
    if (!sessions_ || root_.empty()) {
        return {};
    }
    zd::process::SessionLaunchSpec spec;
    spec.label = "Clean (" + preset.name + ")";
    spec.kind = zd::process::SessionKind::Build;
    spec.executable = cmakeExe_;
    spec.workingDirectory = root_;
    if (!preset.buildPreset.empty()) {
        spec.args = {"--build", "--preset", preset.buildPreset, "--target", "clean"};
    } else {
        spec.args = {"--build", activeBuildDir_.string(), "--target", "clean"};
    }
    zd::core::ProcessHandle handle;
    handle.sessionId = sessions_->start(spec);
    return handle;
}

zd::core::ProcessHandle CMakeProjectProvider::test(const zd::core::TestRequest& req) {
    if (!sessions_ || root_.empty()) {
        return {};
    }
    zd::process::SessionLaunchSpec spec;
    spec.label = "CTest (" + req.profile.name + ")";
    spec.kind = zd::process::SessionKind::Test;
    spec.executable = ctestExe_;
    spec.workingDirectory = root_;
    if (!req.profile.testPreset.empty()) {
        spec.args = {"--preset", req.profile.testPreset, "--output-on-failure"};
    } else {
        spec.args = {"--test-dir", activeBuildDir_.string(), "--output-on-failure"};
    }
    if (!req.filterRegex.empty()) {
        spec.args.push_back("-R");
        spec.args.push_back(req.filterRegex);
    }
    zd::core::ProcessHandle handle;
    handle.sessionId = sessions_->start(spec);
    return handle;
}

zd::core::ProcessHandle CMakeProjectProvider::run(const zd::core::RunRequest& req) {
    if (!sessions_ || !req.target.artifactPath) {
        return {};
    }
    zd::process::SessionLaunchSpec spec;
    spec.label = "Run: " + req.target.name;
    spec.kind = zd::process::SessionKind::Tool;
    spec.executable = req.target.artifactPath->string();
    spec.args = req.args;
    spec.workingDirectory = req.workingDirectory.empty() ? root_ : req.workingDirectory;
    zd::core::ProcessHandle handle;
    handle.sessionId = sessions_->start(spec);
    return handle;
}

std::optional<CompilerDiagnostic> CMakeProjectProvider::parseDiagnosticLine(const std::string& line) {
    // 1. MSVC format: C:\path\file.cpp(42,13): error C2065: 'foo': undeclared identifier
    static const std::regex msvcRe(
        R"(^\s*(.+?)\((\d+)(?:,(\d+))?\)\s*:\s*(fatal error|error|warning|note)\s*([A-Z]+\d+)?\s*:\s*(.+)$)");
    std::smatch m;
    if (std::regex_match(line, m, msvcRe)) {
        CompilerDiagnostic d;
        d.file = m[1].str();
        d.line = zd::util::parseIntOr(m[2].str(), 0);
        d.column = m[3].matched ? zd::util::parseIntOr(m[3].str(), 0) : 0;
        const std::string sev = m[4].str();
        d.severity = (sev.find("error") != std::string::npos) ? "error" : sev;
        d.code = m[5].matched ? m[5].str() : std::string{};
        d.message = m[6].str();
        return d;
    }

    // 2. Clang / GCC format: /path/file.cpp:42:13: error: use of undeclared identifier 'foo' [-Wflag]
    static const std::regex gnuRe(
        R"(^\s*([A-Za-z]:[\\/][^:]+|[^:]+):(\d+):(\d+):\s*(fatal error|error|warning|note):\s*(.+)$)");
    if (std::regex_match(line, m, gnuRe)) {
        CompilerDiagnostic d;
        d.file = m[1].str();
        d.line = zd::util::parseIntOr(m[2].str(), 0);
        d.column = zd::util::parseIntOr(m[3].str(), 0);
        const std::string sev = m[4].str();
        d.severity = (sev.find("error") != std::string::npos) ? "error" : sev;
        d.message = m[5].str();
        return d;
    }

    // 3. MSVC linker format: foo.obj : error LNK2019: unresolved external symbol ...
    static const std::regex lnkRe(
        R"(^\s*(.+?)\s*:\s*(fatal error|error|warning)\s*(LNK\d+)\s*:\s*(.+)$)");
    if (std::regex_match(line, m, lnkRe)) {
        CompilerDiagnostic d;
        d.file = m[1].str();
        const std::string sev = m[2].str();
        d.severity = (sev.find("error") != std::string::npos) ? "error" : sev;
        d.code = m[3].str();
        d.message = m[4].str();
        return d;
    }

    return std::nullopt;
}

} // namespace zd::build
