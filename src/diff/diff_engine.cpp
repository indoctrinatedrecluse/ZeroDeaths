// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "diff/diff_engine.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace zd::diff {

namespace {

using json = nlohmann::json;

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

AstChangeKind parseAstKind(const std::string& raw) {
    const std::string k = toLower(raw);
    if (k == "added" || k == "add" || k == "insert" || k == "inserted") return AstChangeKind::Added;
    if (k == "removed" || k == "delete" || k == "deleted") return AstChangeKind::Removed;
    if (k == "moved" || k == "move") return AstChangeKind::Moved;
    if (k == "renamed" || k == "rename") return AstChangeKind::Renamed;
    if (k == "modified" || k == "modify" || k == "updated" || k == "changed") return AstChangeKind::Modified;
    return AstChangeKind::Unknown;
}

#ifdef _WIN32
std::string runCliCapture(const std::filesystem::path& exe,
                          const std::vector<std::string>& args,
                          std::string* errorOut) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outRead = nullptr, outWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0)) {
        if (errorOut) *errorOut = "Failed to create pipe";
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

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(outWrite);
    if (!ok) {
        CloseHandle(outRead);
        if (errorOut) *errorOut = "Failed to run " + exe.string();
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

std::string joinLines(const std::vector<std::string>& lines) {
    std::ostringstream oss;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        oss << lines[i];
        if (i + 1 < lines.size()) {
            oss << '\n';
        }
    }
    return oss.str();
}

} // namespace

const char* astChangeKindLabel(AstChangeKind kind) {
    switch (kind) {
    case AstChangeKind::Added: return "Added";
    case AstChangeKind::Removed: return "Removed";
    case AstChangeKind::Modified: return "Modified";
    case AstChangeKind::Moved: return "Moved";
    case AstChangeKind::Renamed: return "Renamed";
    case AstChangeKind::Unknown: return "Changed";
    }
    return "Changed";
}

std::vector<std::string> DiffEngine::splitLines(const std::string& text) {
    std::vector<std::string> lines;
    if (text.empty()) {
        return lines;
    }
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t nl = text.find('\n', start);
        if (nl == std::string::npos) {
            if (start < text.size()) {
                std::string tail = text.substr(start);
                if (!tail.empty() && tail.back() == '\r') tail.pop_back();
                lines.push_back(std::move(tail));
            }
            break;
        }
        std::string line = text.substr(start, nl - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
        start = nl + 1;
    }
    return lines;
}

std::vector<DiffHunk> DiffEngine::computeLineDiff(const std::string& before,
                                                  const std::string& after,
                                                  int contextLines) {
    const auto a = splitLines(before);
    const auto b = splitLines(after);
    const std::size_t m = a.size();
    const std::size_t n = b.size();

    // Trim matching prefix & suffix first to keep DP matrix tiny on large files
    std::size_t prefix = 0;
    while (prefix < m && prefix < n && a[prefix] == b[prefix]) {
        ++prefix;
    }
    std::size_t suffix = 0;
    while (suffix < (m - prefix) && suffix < (n - prefix) &&
           a[m - 1 - suffix] == b[n - 1 - suffix]) {
        ++suffix;
    }

    const std::size_t ma = m - prefix - suffix;
    const std::size_t nb = n - prefix - suffix;

    std::vector<DiffLine> ops;
    ops.reserve(m + n);

    for (std::size_t i = 0; i < prefix; ++i) {
        ops.push_back({DiffLineKind::Context, static_cast<int>(i + 1), static_cast<int>(i + 1), a[i]});
    }

    // LCS DP on trimmed middle window (fall back to replace block if huge)
    constexpr std::size_t kMaxDpCells = 4000000;
    if (ma * nb <= kMaxDpCells) {
        const std::size_t cols = nb + 1;
        std::vector<int> dp((ma + 1) * cols, 0);
        for (std::size_t i = ma; i-- > 0;) {
            for (std::size_t j = nb; j-- > 0;) {
                if (a[prefix + i] == b[prefix + j]) {
                    dp[i * cols + j] = dp[(i + 1) * cols + (j + 1)] + 1;
                } else {
                    dp[i * cols + j] = std::max(dp[(i + 1) * cols + j], dp[i * cols + (j + 1)]);
                }
            }
        }
        std::size_t i = 0, j = 0;
        while (i < ma && j < nb) {
            if (a[prefix + i] == b[prefix + j]) {
                ops.push_back({DiffLineKind::Context,
                               static_cast<int>(prefix + i + 1),
                               static_cast<int>(prefix + j + 1),
                               a[prefix + i]});
                ++i;
                ++j;
            } else if (dp[(i + 1) * cols + j] >= dp[i * cols + (j + 1)]) {
                ops.push_back({DiffLineKind::Removed, static_cast<int>(prefix + i + 1), 0, a[prefix + i]});
                ++i;
            } else {
                ops.push_back({DiffLineKind::Added, 0, static_cast<int>(prefix + j + 1), b[prefix + j]});
                ++j;
            }
        }
        while (i < ma) {
            ops.push_back({DiffLineKind::Removed, static_cast<int>(prefix + i + 1), 0, a[prefix + i]});
            ++i;
        }
        while (j < nb) {
            ops.push_back({DiffLineKind::Added, 0, static_cast<int>(prefix + j + 1), b[prefix + j]});
            ++j;
        }
    } else {
        for (std::size_t i = 0; i < ma; ++i) {
            ops.push_back({DiffLineKind::Removed, static_cast<int>(prefix + i + 1), 0, a[prefix + i]});
        }
        for (std::size_t j = 0; j < nb; ++j) {
            ops.push_back({DiffLineKind::Added, 0, static_cast<int>(prefix + j + 1), b[prefix + j]});
        }
    }

    for (std::size_t k = 0; k < suffix; ++k) {
        const std::size_t ai = m - suffix + k;
        const std::size_t bi = n - suffix + k;
        ops.push_back({DiffLineKind::Context, static_cast<int>(ai + 1), static_cast<int>(bi + 1), a[ai]});
    }

    // Group changed indices into hunks with surrounding context
    std::vector<std::size_t> changed;
    for (std::size_t i = 0; i < ops.size(); ++i) {
        if (ops[i].kind != DiffLineKind::Context) {
            changed.push_back(i);
        }
    }
    if (changed.empty()) {
        return {};
    }

    std::vector<DiffHunk> hunks;
    const std::size_t ctx = static_cast<std::size_t>(std::max(0, contextLines));
    std::size_t idx = 0;
    while (idx < changed.size()) {
        const std::size_t start = changed[idx] > ctx ? changed[idx] - ctx : 0;
        std::size_t end = std::min(ops.size(), changed[idx] + ctx + 1);
        ++idx;
        while (idx < changed.size()) {
            const std::size_t nextStart = changed[idx] > ctx ? changed[idx] - ctx : 0;
            if (nextStart <= end) {
                end = std::min(ops.size(), changed[idx] + ctx + 1);
                ++idx;
            } else {
                break;
            }
        }

        DiffHunk h;
        for (std::size_t p = start; p < end; ++p) {
            const auto& op = ops[p];
            if (op.oldLine > 0) {
                if (h.oldStart == 0) h.oldStart = op.oldLine;
                ++h.oldCount;
            }
            if (op.newLine > 0) {
                if (h.newStart == 0) h.newStart = op.newLine;
                ++h.newCount;
            }
            h.lines.push_back(op);
        }
        hunks.push_back(std::move(h));
    }
    return hunks;
}

std::vector<ConflictBlock> DiffEngine::parseConflicts(const std::string& text) {
    const auto lines = splitLines(text);
    std::vector<ConflictBlock> blocks;

    enum class State { Outside, Ours, Base, Theirs };
    State state = State::Outside;
    ConflictBlock cur;

    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto& line = lines[i];
        if (state == State::Outside) {
            if (line.rfind("<<<<<<<", 0) == 0) {
                cur = {};
                cur.startLine = static_cast<int>(i);
                cur.oursLabel = line.size() > 8 ? line.substr(8) : std::string{};
                state = State::Ours;
            }
        } else if (state == State::Ours) {
            if (line.rfind("|||||||", 0) == 0) {
                cur.hasBase = true;
                state = State::Base;
            } else if (line.rfind("=======", 0) == 0) {
                state = State::Theirs;
            } else {
                cur.oursLines.push_back(line);
            }
        } else if (state == State::Base) {
            if (line.rfind("=======", 0) == 0) {
                state = State::Theirs;
            } else {
                cur.baseLines.push_back(line);
            }
        } else if (state == State::Theirs) {
            if (line.rfind(">>>>>>>", 0) == 0) {
                cur.endLine = static_cast<int>(i + 1);
                cur.theirsLabel = line.size() > 8 ? line.substr(8) : std::string{};
                blocks.push_back(cur);
                state = State::Outside;
            } else {
                cur.theirsLines.push_back(line);
            }
        }
    }
    return blocks;
}

std::optional<std::string> DiffEngine::resolveConflict(const std::string& text,
                                                       std::size_t conflictIndex,
                                                       ConflictResolution resolution) {
    const auto blocks = parseConflicts(text);
    if (conflictIndex >= blocks.size()) {
        return std::nullopt;
    }

    auto lines = splitLines(text);
    const auto& b = blocks[conflictIndex];

    std::vector<std::string> replacement;
    switch (resolution) {
    case ConflictResolution::Ours:
        replacement = b.oursLines;
        break;
    case ConflictResolution::Theirs:
        replacement = b.theirsLines;
        break;
    case ConflictResolution::Base:
        if (!b.hasBase) return std::nullopt;
        replacement = b.baseLines;
        break;
    case ConflictResolution::Both:
        replacement = b.oursLines;
        replacement.insert(replacement.end(), b.theirsLines.begin(), b.theirsLines.end());
        break;
    }

    lines.erase(lines.begin() + b.startLine, lines.begin() + b.endLine);
    lines.insert(lines.begin() + b.startLine, replacement.begin(), replacement.end());

    std::string result = joinLines(lines);
    if (!text.empty() && text.back() == '\n' && (result.empty() || result.back() != '\n')) {
        result.push_back('\n');
    }
    return result;
}

zd::preservation::SaveResult DiffEngine::resolveConflictAtomic(
    const std::filesystem::path& filePath,
    std::size_t conflictIndex,
    ConflictResolution resolution,
    zd::preservation::PreservationService& preservation) {
    zd::preservation::SaveResult res;
    std::string text;
    {
        std::ifstream in(filePath, std::ios::binary);
        if (!in) {
            res.error = "Failed to open conflicted file: " + filePath.string();
            return res;
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        text = ss.str();
    }

    auto resolved = resolveConflict(text, conflictIndex, resolution);
    if (!resolved) {
        res.error = "Invalid conflict index or missing base section";
        return res;
    }
    return preservation.atomicSave(filePath, *resolved, "merge-resolve");
}

std::vector<AstDiffEntry> DiffEngine::parseDiffmanticJson(const std::string& jsonText) {
    std::vector<AstDiffEntry> entries;
    if (jsonText.empty()) {
        return entries;
    }
    json doc;
    try {
        doc = json::parse(jsonText);
    } catch (...) {
        return entries;
    }

    const json* arr = nullptr;
    if (doc.is_array()) {
        arr = &doc;
    } else if (doc.is_object()) {
        for (const char* key : {"actions", "changes", "entries", "diffs", "nodes"}) {
            if (doc.contains(key) && doc[key].is_array()) {
                arr = &doc[key];
                break;
            }
        }
    }
    if (!arr) {
        return entries;
    }

    for (const auto& item : *arr) {
        if (!item.is_object()) continue;
        AstDiffEntry e;
        e.kind = parseAstKind(item.value("action", item.value("kind", item.value("type", item.value("change", std::string{})))));
        e.symbol = item.value("symbol", item.value("name", item.value("identifier", std::string{})));
        e.nodeType = item.value("node_type", item.value("nodeType", std::string{}));
        if (item.contains("node") && item["node"].is_object()) {
            const auto& n = item["node"];
            if (e.nodeType.empty()) e.nodeType = n.value("type", std::string{});
            if (e.symbol.empty()) e.symbol = n.value("label", std::string{});
        }
        e.oldLine = item.value("old_line", item.value("oldLine", 0));
        e.newLine = item.value("new_line", item.value("newLine", 0));
        e.detail = item.value("detail", item.value("message", std::string{}));
        if (e.detail.empty() && (item.contains("old_value") || item.contains("new_value"))) {
            e.detail = item.value("old_value", std::string{}) + " -> " + item.value("new_value", std::string{});
        }
        entries.push_back(std::move(e));
    }
    return entries;
}

AstDiffSummary DiffEngine::summarizeAstDiff(const std::vector<AstDiffEntry>& entries) {
    AstDiffSummary s;
    for (const auto& e : entries) {
        switch (e.kind) {
        case AstChangeKind::Added: ++s.added; break;
        case AstChangeKind::Removed: ++s.removed; break;
        case AstChangeKind::Modified: ++s.modified; break;
        case AstChangeKind::Moved: ++s.moved; break;
        case AstChangeKind::Renamed: ++s.renamed; break;
        default: ++s.other; break;
        }
    }
    return s;
}

#ifndef _WIN32
std::string runCliCapturePosix(const std::filesystem::path& exe,
                               const std::vector<std::string>& args,
                               std::string* errorOut) {
    int pipeFd[2] = {-1, -1};
    if (pipe(pipeFd) != 0) {
        if (errorOut) *errorOut = "pipe() failed";
        return {};
    }
    const pid_t pid = fork();
    if (pid < 0) {
        close(pipeFd[0]);
        close(pipeFd[1]);
        if (errorOut) *errorOut = "fork() failed";
        return {};
    }
    if (pid == 0) {
        dup2(pipeFd[1], STDOUT_FILENO);
        dup2(pipeFd[1], STDERR_FILENO);
        close(pipeFd[0]);
        close(pipeFd[1]);
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(exe.c_str()));
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp(exe.c_str(), argv.data());
        _exit(127);
    }
    close(pipeFd[1]);
    std::string out;
    char buf[4096];
    ssize_t n = 0;
    while ((n = read(pipeFd[0], buf, sizeof(buf))) > 0) {
        out.append(buf, static_cast<std::size_t>(n));
    }
    close(pipeFd[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    return out;
}
#endif

std::vector<AstDiffEntry> DiffEngine::runDiffmantic(const std::filesystem::path& diffmanticExe,
                                                    const std::filesystem::path& beforeFile,
                                                    const std::filesystem::path& afterFile,
                                                    std::string* errorOut) {
#ifdef _WIN32
    const std::string raw = runCliCapture(diffmanticExe, {"-f", "json", beforeFile.string(), afterFile.string()}, errorOut);
    return parseDiffmanticJson(raw);
#else
    const std::string raw = runCliCapturePosix(diffmanticExe, {"-f", "json", beforeFile.string(), afterFile.string()}, errorOut);
    return parseDiffmanticJson(raw);
#endif
}

std::string DiffEngine::runDifftastic(const std::filesystem::path& difftasticExe,
                                      const std::filesystem::path& beforeFile,
                                      const std::filesystem::path& afterFile,
                                      std::string* errorOut) {
#ifdef _WIN32
    return runCliCapture(difftasticExe, {"--color=never", beforeFile.string(), afterFile.string()}, errorOut);
#else
    return runCliCapturePosix(difftasticExe, {"--color=never", beforeFile.string(), afterFile.string()}, errorOut);
#endif
}

void DiffEngine::computeIntraLineHighlights(const std::string& beforeLine,
                                            const std::string& afterLine,
                                            std::vector<InlineSpan>& leftOut,
                                            std::vector<InlineSpan>& rightOut) {
    leftOut.clear();
    rightOut.clear();
    if (beforeLine == afterLine) return;

    const std::size_t maxPref = std::min(beforeLine.size(), afterLine.size());
    std::size_t prefix = 0;
    while (prefix < maxPref && beforeLine[prefix] == afterLine[prefix]) {
        ++prefix;
    }

    std::size_t bEnd = beforeLine.size();
    std::size_t aEnd = afterLine.size();
    while (bEnd > prefix && aEnd > prefix && beforeLine[bEnd - 1] == afterLine[aEnd - 1]) {
        --bEnd;
        --aEnd;
    }

    if (bEnd > prefix) leftOut.push_back({prefix, bEnd - prefix});
    if (aEnd > prefix) rightOut.push_back({prefix, aEnd - prefix});
}

std::vector<SideBySideRow> DiffEngine::computeSplitRows(const std::vector<DiffHunk>& hunks) {
    std::vector<SideBySideRow> rows;
    for (const auto& h : hunks) {
        SideBySideRow hdr;
        hdr.isHunkHeader = true;
        hdr.hunkLabel = "@@ -" + std::to_string(h.oldStart) + "," + std::to_string(h.oldCount) +
                        " +" + std::to_string(h.newStart) + "," + std::to_string(h.newCount) + " @@";
        rows.push_back(std::move(hdr));

        std::size_t i = 0;
        const std::size_t n = h.lines.size();
        while (i < n) {
            if (h.lines[i].kind == DiffLineKind::Context) {
                SideBySideRow r;
                r.hasLeft = r.hasRight = true;
                r.leftLine = h.lines[i].oldLine;
                r.rightLine = h.lines[i].newLine;
                r.leftKind = r.rightKind = DiffLineKind::Context;
                r.leftText = r.rightText = h.lines[i].text;
                rows.push_back(std::move(r));
                ++i;
                continue;
            }

            std::vector<const DiffLine*> removed;
            std::vector<const DiffLine*> added;
            while (i < n && h.lines[i].kind == DiffLineKind::Removed) {
                removed.push_back(&h.lines[i]);
                ++i;
            }
            while (i < n && h.lines[i].kind == DiffLineKind::Added) {
                added.push_back(&h.lines[i]);
                ++i;
            }

            const std::size_t paired = std::max(removed.size(), added.size());
            for (std::size_t k = 0; k < paired; ++k) {
                SideBySideRow r;
                if (k < removed.size()) {
                    r.hasLeft = true;
                    r.leftLine = removed[k]->oldLine;
                    r.leftKind = DiffLineKind::Removed;
                    r.leftText = removed[k]->text;
                }
                if (k < added.size()) {
                    r.hasRight = true;
                    r.rightLine = added[k]->newLine;
                    r.rightKind = DiffLineKind::Added;
                    r.rightText = added[k]->text;
                }
                if (r.hasLeft && r.hasRight) {
                    computeIntraLineHighlights(r.leftText, r.rightText, r.leftHighlights, r.rightHighlights);
                }
                rows.push_back(std::move(r));
            }
        }
    }
    return rows;
}

DiffStats DiffEngine::computeStats(const std::vector<DiffHunk>& hunks) {
    DiffStats st;
    st.hunks = hunks.size();
    for (const auto& h : hunks) {
        for (const auto& l : h.lines) {
            if (l.kind == DiffLineKind::Added) ++st.added;
            else if (l.kind == DiffLineKind::Removed) ++st.removed;
        }
    }
    return st;
}

std::vector<FileDiffDocument> DiffEngine::parseUnifiedDiffText(const std::string& unifiedDiff) {
    std::vector<FileDiffDocument> docs;
    FileDiffDocument* curDoc = nullptr;
    DiffHunk* curHunk = nullptr;
    int oldLine = 0, newLine = 0;

    std::istringstream iss(unifiedDiff);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();

        if (line.rfind("diff --git ", 0) == 0) {
            docs.emplace_back();
            curDoc = &docs.back();
            curHunk = nullptr;
            const auto bPos = line.rfind(" b/");
            if (bPos != std::string::npos) {
                curDoc->relativePath = line.substr(bPos + 3);
            }
            continue;
        }
        if (!curDoc) {
            if (line.rfind("+++ b/", 0) == 0) {
                docs.emplace_back();
                curDoc = &docs.back();
                curDoc->relativePath = line.substr(6);
            }
            continue;
        }
        if (line.rfind("new file mode", 0) == 0) {
            curDoc->statusBadge = "A";
            continue;
        }
        if (line.rfind("deleted file mode", 0) == 0) {
            curDoc->statusBadge = "D";
            continue;
        }
        if (line.rfind("+++ b/", 0) == 0) {
            curDoc->relativePath = line.substr(6);
            continue;
        }
        if (line.rfind("@@ ", 0) == 0) {
            DiffHunk h;
            int os = 0, oc = 1, ns = 0, nc = 1;
            const std::size_t minusPos = line.find('-');
            const std::size_t plusPos = line.find('+');
            if (minusPos != std::string::npos) {
                if (std::sscanf(line.c_str() + minusPos + 1, "%d,%d", &os, &oc) == 1) oc = 1;
            }
            if (plusPos != std::string::npos) {
                if (std::sscanf(line.c_str() + plusPos + 1, "%d,%d", &ns, &nc) == 1) nc = 1;
            }
            h.oldStart = os;
            h.oldCount = oc;
            h.newStart = ns;
            h.newCount = nc;
            oldLine = os;
            newLine = ns;
            curDoc->hunks.push_back(std::move(h));
            curHunk = &curDoc->hunks.back();
            continue;
        }
        if (!curHunk) continue;
        if (!line.empty() && line[0] == '+') {
            curHunk->lines.push_back({DiffLineKind::Added, 0, newLine++, line.substr(1)});
        } else if (!line.empty() && line[0] == '-') {
            curHunk->lines.push_back({DiffLineKind::Removed, oldLine++, 0, line.substr(1)});
        } else if (!line.empty() && line[0] == ' ') {
            curHunk->lines.push_back({DiffLineKind::Context, oldLine++, newLine++, line.substr(1)});
        }
    }
    for (auto& d : docs) d.stats = computeStats(d.hunks);
    return docs;
}

} // namespace zd::diff
