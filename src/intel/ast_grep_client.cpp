// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "intel/ast_grep_client.hpp"

#include "json.hpp"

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
    AstMatch m;
    m.file = item.value("file", std::string{});
    m.text = item.value("text", std::string{});
    m.replacement = item.value("replacement", std::string{});
    m.ruleId = item.value("ruleId", std::string{});
    if (item.contains("range") && item["range"].is_object()) {
        const auto& r = item["range"];
        if (r.contains("start") && r["start"].is_object()) {
            // ast-grep ranges are 0-based; normalize to 1-based for IDE navigation
            m.line = r["start"].value("line", 0) + 1;
            m.column = r["start"].value("column", 0) + 1;
        }
        if (r.contains("end") && r["end"].is_object()) {
            m.endLine = r["end"].value("line", 0) + 1;
            m.endColumn = r["end"].value("column", 0) + 1;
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
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outRead = nullptr, outWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0)) {
        if (errorOut) *errorOut = "Failed to create pipe for ast-grep";
        return {};
    }
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = outWrite;
    si.hStdError = outWrite;

    auto quote = [](const std::wstring& s) {
        if (!s.empty() && s.find_first_of(L" \t\"") == std::wstring::npos) return s;
        return L"\"" + s + L"\"";
    };
    std::wstring cmd = quote(exe.wstring());
    for (const auto& a : args) {
        std::wstring wa(a.begin(), a.end());
        cmd += L" " + quote(wa);
    }
    std::wstring wcwd = cwd.empty() ? std::wstring{} : cwd.wstring();

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                   nullptr, wcwd.empty() ? nullptr : wcwd.c_str(), &si, &pi);
    CloseHandle(outWrite);
    if (!ok) {
        CloseHandle(outRead);
        if (errorOut) *errorOut = "Failed to launch ast-grep: " + exe.string();
        return {};
    }

    std::string out;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(outRead, buf, sizeof(buf), &n, nullptr) && n > 0) {
        out.append(buf, n);
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(outRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return out;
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
    zd::preservation::PreservationService& preservation) {
    zd::preservation::SaveResult res;
    if (match.file.empty() || match.text.empty()) {
        res.error = "Invalid ast-grep match";
        return res;
    }

    std::string content;
    {
        std::ifstream in(match.file, std::ios::binary);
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
    return preservation.atomicSave(match.file, content, "ast-grep-rewrite");
}

} // namespace zd::intel
