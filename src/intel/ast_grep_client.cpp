// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "intel/ast_grep_client.hpp"

#include "json.hpp"
#include "util/win_proc.hpp"

#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::intel {

namespace {

using json = nlohmann::json;

void appendMatchFromJson(const json& item, std::vector<AstMatch>& out) {
    if (!item.is_object()) {
        return;
    }
    auto strField = [&](const char* key) -> std::string {
        return (item.contains(key) && item[key].is_string()) ? item[key].get<std::string>() : std::string{};
    };
    auto intField = [&](const json& j, const char* key) -> int {
        if (!j.contains(key) || !j[key].is_number_integer()) return 0;
        const auto v = j[key].get<std::int64_t>();
        if (v < -1 || v > 100000000) return 0;
        return static_cast<int>(v);
    };
    AstMatch m;
    m.file = strField("file");
    m.text = strField("text");
    m.replacement = strField("replacement");
    m.ruleId = strField("ruleId");
    if (item.contains("range") && item["range"].is_object()) {
        const auto& r = item["range"];
        if (r.contains("start") && r["start"].is_object()) {
            // ast-grep ranges are 0-based; normalize to 1-based for IDE navigation
            m.line = intField(r["start"], "line") + 1;
            m.column = intField(r["start"], "column") + 1;
        }
        if (r.contains("end") && r["end"].is_object()) {
            m.endLine = intField(r["end"], "line") + 1;
            m.endColumn = intField(r["end"], "column") + 1;
        }
    }
    if (!m.file.empty()) {
        out.push_back(std::move(m));
    }
}

#ifdef _WIN32
std::string runAstGrepProcess(const std::filesystem::path& exe,
                              const std::vector<std::string>& args,
                              const std::filesystem::path& cwd,
                              std::string* errorOut) {
    const auto out = zd::util::runProcessCapture(exe.string(), args, cwd, 15000);
    if (!out.started) {
        if (errorOut) *errorOut = "Failed to launch ast-grep: " + exe.string();
        return {};
    }
    return out.stdoutText;
}
#endif

} // namespace

AstGrepClient::AstGrepClient(std::filesystem::path executable)
    : exe_(std::move(executable)) {}

std::vector<AstMatch> AstGrepClient::search(const std::filesystem::path& root,
                                            const std::string& pattern,
                                            const std::string& language,
                                            std::string* errorOut) const {
    if (exe_.empty()) {
        if (errorOut) *errorOut = "ast-grep (sg) not found on PATH";
        return {};
    }
#ifdef _WIN32
    const std::string raw = runAstGrepProcess(
        exe_,
        {"run", "--pattern", pattern, "--lang", language, "--json=compact"},
        root,
        errorOut);
    return parseJsonOutput(raw);
#else
    (void)root;
    (void)pattern;
    (void)language;
    if (errorOut) *errorOut = "POSIX ast-grep runner pending Linux/macOS pass";
    return {};
#endif
}

std::vector<AstMatch> AstGrepClient::parseJsonOutput(const std::string& raw) {
    std::vector<AstMatch> matches;
    if (raw.empty()) {
        return matches;
    }

    // Try full JSON array/object first
    try {
        json parsed = json::parse(raw);
        if (parsed.is_array()) {
            for (const auto& item : parsed) {
                appendMatchFromJson(item, matches);
            }
            return matches;
        }
        if (parsed.is_object()) {
            appendMatchFromJson(parsed, matches);
            return matches;
        }
    } catch (...) {
        // Fall back to JSONL stream parsing
    }

    std::istringstream iss(raw);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        try {
            json item = json::parse(line);
            appendMatchFromJson(item, matches);
        } catch (...) {
            // Skip non-JSON diagnostic lines
        }
    }
    return matches;
}

zd::preservation::SaveResult AstGrepClient::applyReplacementAtomic(
    const AstMatch& match,
    const std::string& replacementText,
    zd::preservation::PreservationService& preservation,
    const std::filesystem::path& root) {
    zd::preservation::SaveResult res;
    if (match.file.empty() || match.text.empty()) {
        res.error = "Invalid ast-grep match";
        return res;
    }
    if (match.line < 0 || match.column < 0) {
        res.error = "Invalid ast-grep match location";
        return res;
    }
    std::filesystem::path targetPath(match.file);
    if (!root.empty()) {
        std::error_code ec;
        const auto canonRoot = std::filesystem::weakly_canonical(root, ec);
        const auto canonTarget = std::filesystem::weakly_canonical(targetPath, ec);
        if (ec || canonRoot.empty() || canonTarget.empty()) {
            res.error = "Could not resolve match path";
            return res;
        }
        const std::string rootStr = canonRoot.generic_string();
        const std::string targetStr = canonTarget.generic_string();
        if (targetStr.size() <= rootStr.size() || targetStr.compare(0, rootStr.size(), rootStr) != 0 ||
            (rootStr.back() != '/' && targetStr[rootStr.size()] != '/')) {
            res.error = "Match path escapes workspace root: " + match.file;
            return res;
        }
        targetPath = canonTarget;
    }

    std::string content;
    {
        std::ifstream in(targetPath, std::ios::binary);
        if (!in) {
            res.error = "Failed to open match file: " + match.file;
            return res;
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        content = ss.str();
    }

    const std::size_t pos = content.find(match.text);
    if (pos == std::string::npos) {
        res.error = "Match text no longer found in file (stale snapshot)";
        return res;
    }
    content.replace(pos, match.text.size(), replacementText);
    return preservation.atomicSave(targetPath, content, "ast-grep-rewrite");
}

} // namespace zd::intel
