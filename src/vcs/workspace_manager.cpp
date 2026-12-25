// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "vcs/workspace_manager.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::vcs {

namespace {

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    std::size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) {
        ++start;
    }
    return s.substr(start);
}

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::vector<std::string> splitChar(const std::string& s, char delim) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= s.size()) {
        const std::size_t pos = s.find(delim, start);
        if (pos == std::string::npos) {
            parts.push_back(s.substr(start));
            break;
        }
        parts.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

#ifdef _WIN32
std::wstring utf8ToWide(const std::string& input) {
    if (input.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), out.data(), needed);
    return out;
}

std::wstring quoteArg(const std::string& arg) {
    std::wstring w = utf8ToWide(arg);
    if (!w.empty() && w.find_first_of(L" \t\"") == std::wstring::npos) {
        return w;
    }
    std::wstring out;
    out.push_back(L'"');
    std::size_t backslashes = 0;
    for (wchar_t ch : w) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out.push_back(ch);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::string readPipeAll(HANDLE h) {
    std::string out;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) {
        out.append(buf, n);
    }
    return out;
}
#endif

} // namespace

const char* repoKindLabel(RepoKind kind) {
    switch (kind) {
    case RepoKind::None: return "None";
    case RepoKind::GitOnly: return "Git-only";
    case RepoKind::JjOnly: return "Jujutsu (jj)";
    case RepoKind::ColocatedJjGit: return "Colocated jj + Git";
    }
    return "Unknown";
}

const char* workspaceRoleLabel(WorkspaceRole role) {
    switch (role) {
    case WorkspaceRole::Primary: return "Primary";
    case WorkspaceRole::Feature: return "Feature";
    case WorkspaceRole::Bugfix: return "Bugfix";
    case WorkspaceRole::Agent: return "Agent";
    }
    return "Feature";
}

WorkspaceManager::WorkspaceManager(std::string jjExecutable, std::string gitExecutable)
    : jjExe_(std::move(jjExecutable)), gitExe_(std::move(gitExecutable)) {}

void WorkspaceManager::setTools(std::string jjExe, std::string gitExe, bool jjAvailable, bool gitAvailable) {
    jjExe_ = std::move(jjExe);
    gitExe_ = std::move(gitExe);
    jjAvailable_ = jjAvailable;
    gitAvailable_ = gitAvailable;
}

RepoKind WorkspaceManager::detectRepoKind(const std::filesystem::path& dir) {
    if (dir.empty()) {
        return RepoKind::None;
    }
    std::error_code ec;
    const bool hasJj = std::filesystem::exists(dir / ".jj", ec);
    const bool hasGit = std::filesystem::exists(dir / ".git", ec);
    if (hasJj && hasGit) return RepoKind::ColocatedJjGit;
    if (hasJj) return RepoKind::JjOnly;
    if (hasGit) return RepoKind::GitOnly;
    return RepoKind::None;
}

void WorkspaceManager::setRepositoryRoot(const std::filesystem::path& root) {
    root_ = root;
    repoKind_ = detectRepoKind(root_);
}

WorkspaceRole WorkspaceManager::inferRoleFromName(const std::string& name, bool isPrimary) {
    if (isPrimary || name == "default" || name == "main" || name == "master") {
        return WorkspaceRole::Primary;
    }
    const std::string low = toLower(name);
    if (low.find("agent") != std::string::npos || low.find("ai") != std::string::npos) {
        return WorkspaceRole::Agent;
    }
    if (low.find("fix") != std::string::npos || low.find("bug") != std::string::npos) {
        return WorkspaceRole::Bugfix;
    }
    return WorkspaceRole::Feature;
}

VcsCommandResult WorkspaceManager::runCommand(const std::string& exe,
                                              const std::vector<std::string>& args,
                                              const std::filesystem::path& cwd) const {
    VcsCommandResult res;
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outRead = nullptr, outWrite = nullptr;
    HANDLE errRead = nullptr, errWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0) || !CreatePipe(&errRead, &errWrite, &sa, 0)) {
        if (outRead) CloseHandle(outRead);
        if (outWrite) CloseHandle(outWrite);
        if (errRead) CloseHandle(errRead);
        if (errWrite) CloseHandle(errWrite);
        res.stderrText = "Failed to create pipes";
        return res;
    }
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = outWrite;
    si.hStdError = errWrite;
    si.hStdInput = nullptr;

    std::wstring cmd = quoteArg(exe);
    for (const auto& a : args) {
        cmd.push_back(L' ');
        cmd += quoteArg(a);
    }
    std::wstring wcwd = cwd.empty() ? std::wstring{} : cwd.wstring();

    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessW(nullptr,
                                        cmd.data(),
                                        nullptr,
                                        nullptr,
                                        TRUE,
                                        CREATE_NO_WINDOW,
                                        nullptr,
                                        wcwd.empty() ? nullptr : wcwd.c_str(),
                                        &si,
                                        &pi);
    CloseHandle(outWrite);
    CloseHandle(errWrite);

    if (!created) {
        const DWORD err = GetLastError();
        CloseHandle(outRead);
        CloseHandle(errRead);
        res.stderrText = "Failed to launch '" + exe + "' (error " + std::to_string(err) + ")";
        return res;
    }

    res.stdoutText = readPipeAll(outRead);
    res.stderrText = readPipeAll(errRead);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    res.exitCode = static_cast<int>(code);
    res.ok = (res.exitCode == 0);

    CloseHandle(outRead);
    CloseHandle(errRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
#else
    (void)exe;
    (void)args;
    (void)cwd;
    res.stderrText = "POSIX VCS process runner pending Linux/macOS pass";
#endif
    return res;
}

VcsCommandResult WorkspaceManager::initColocatedJj() {
    if (!jjAvailable_) {
        VcsCommandResult r;
        r.stderrText = "Jujutsu (jj) is not installed on PATH";
        return r;
    }
    auto res = runCommand(jjExe_, {"git", "init", "--colocate"}, root_);
    if (res.ok) {
        repoKind_ = detectRepoKind(root_);
    }
    return res;
}

std::vector<WorkspaceInfo> WorkspaceManager::listWorkspaces() const {
    if (root_.empty() || repoKind_ == RepoKind::None) {
        return {};
    }
    if ((repoKind_ == RepoKind::ColocatedJjGit || repoKind_ == RepoKind::JjOnly) && jjAvailable_) {
        auto res = runCommand(jjExe_, {"workspace", "list"}, root_);
        if (res.ok) {
            return parseJjWorkspaces(res.stdoutText, root_);
        }
    }
    if (gitAvailable_) {
        auto res = runCommand(gitExe_, {"worktree", "list", "--porcelain"}, root_);
        if (res.ok) {
            return parseGitWorktreesPorcelain(res.stdoutText);
        }
    }
    return {};
}

VcsCommandResult WorkspaceManager::createWorkspace(const std::string& name,
                                                   const std::filesystem::path& targetPath,
                                                   WorkspaceRole /*role*/) {
    if (root_.empty()) {
        VcsCommandResult r;
        r.stderrText = "No repository root set";
        return r;
    }
    if ((repoKind_ == RepoKind::ColocatedJjGit || repoKind_ == RepoKind::JjOnly) && jjAvailable_) {
        return runCommand(jjExe_, {"workspace", "add", targetPath.string(), "--name", name}, root_);
    }
    if (gitAvailable_ && (repoKind_ == RepoKind::GitOnly || repoKind_ == RepoKind::ColocatedJjGit)) {
        return runCommand(gitExe_, {"worktree", "add", "-b", name, targetPath.string()}, root_);
    }
    VcsCommandResult r;
    r.stderrText = "No compatible VCS executable available to create workspace";
    return r;
}

VcsCommandResult WorkspaceManager::removeWorkspace(const WorkspaceInfo& ws) {
    if (ws.isPrimary) {
        VcsCommandResult r;
        r.stderrText = "Refusing to remove primary workspace";
        return r;
    }
    if ((repoKind_ == RepoKind::ColocatedJjGit || repoKind_ == RepoKind::JjOnly) && jjAvailable_) {
        return runCommand(jjExe_, {"workspace", "forget", ws.name}, root_);
    }
    if (gitAvailable_) {
        return runCommand(gitExe_, {"worktree", "remove", ws.path.string()}, root_);
    }
    VcsCommandResult r;
    r.stderrText = "No compatible VCS executable available to remove workspace";
    return r;
}

std::vector<StatusEntry> WorkspaceManager::readStatus() const {
    if (root_.empty() || repoKind_ == RepoKind::None) {
        return {};
    }
    if ((repoKind_ == RepoKind::ColocatedJjGit || repoKind_ == RepoKind::JjOnly) && jjAvailable_) {
        auto res = runCommand(jjExe_, {"status"}, root_);
        if (res.ok) {
            return parseJjStatus(res.stdoutText);
        }
    }
    if (gitAvailable_) {
        auto res = runCommand(gitExe_, {"status", "--porcelain=v1"}, root_);
        if (res.ok) {
            return parseGitStatusPorcelain(res.stdoutText);
        }
    }
    return {};
}

std::vector<LogEntry> WorkspaceManager::readLog(std::size_t maxEntries) const {
    if (root_.empty() || repoKind_ == RepoKind::None) {
        return {};
    }
    if ((repoKind_ == RepoKind::ColocatedJjGit || repoKind_ == RepoKind::JjOnly) && jjAvailable_) {
        const std::string tmpl =
            R"(change_id.short() ++ "\t" ++ author.name() ++ "\t" ++ description.first_line() ++ "\t" ++ if(current_working_copy, "@", "") ++ "\n")";
        auto res = runCommand(jjExe_, {"log", "--no-graph", "-n", std::to_string(maxEntries), "-T", tmpl}, root_);
        if (res.ok) {
            return parseDelimitedLog(res.stdoutText);
        }
    }
    if (gitAvailable_) {
        auto res = runCommand(gitExe_, {"log", "-n", std::to_string(maxEntries),
                                       "--pretty=format:%h%x09%an%x09%s%x09%ad", "--date=short"}, root_);
        if (res.ok) {
            return parseDelimitedLog(res.stdoutText);
        }
    }
    return {};
}

std::vector<OpLogEntry> WorkspaceManager::readOpLog(std::size_t maxEntries) const {
    if (!jjAvailable_ || (repoKind_ != RepoKind::ColocatedJjGit && repoKind_ != RepoKind::JjOnly)) {
        return {};
    }
    const std::string tmpl = R"(id.short() ++ "\t" ++ time.start() ++ "\t" ++ description.first_line() ++ "\n")";
    auto res = runCommand(jjExe_, {"op", "log", "--no-graph", "-n", std::to_string(maxEntries), "-T", tmpl}, root_);
    if (!res.ok) {
        return {};
    }
    return parseJjOpLog(res.stdoutText);
}

VcsCommandResult WorkspaceManager::undoLastOperation() {
    if (!jjAvailable_ || (repoKind_ != RepoKind::ColocatedJjGit && repoKind_ != RepoKind::JjOnly)) {
        VcsCommandResult r;
        r.stderrText = "Operation undo requires Jujutsu (jj)";
        return r;
    }
    return runCommand(jjExe_, {"undo"}, root_);
}

VcsCommandResult WorkspaceManager::readHeadFile(const std::string& relativePath) const {
    if ((repoKind_ == RepoKind::ColocatedJjGit || repoKind_ == RepoKind::JjOnly) && jjAvailable_) {
        auto res = runCommand(jjExe_, {"file", "show", "-r", "@-", relativePath}, root_);
        if (res.ok) {
            return res;
        }
    }
    if (gitAvailable_) {
        return runCommand(gitExe_, {"show", "HEAD:" + relativePath}, root_);
    }
    VcsCommandResult r;
    r.stderrText = "No VCS executable available";
    return r;
}

VcsCommandResult WorkspaceManager::commitOrDescribe(const std::string& message) {
    if (message.empty()) {
        VcsCommandResult r;
        r.stderrText = "Commit message cannot be empty";
        return r;
    }
    if ((repoKind_ == RepoKind::ColocatedJjGit || repoKind_ == RepoKind::JjOnly) && jjAvailable_) {
        return runCommand(jjExe_, {"describe", "-m", message}, root_);
    }
    if (gitAvailable_ && repoKind_ == RepoKind::GitOnly) {
        auto addRes = runCommand(gitExe_, {"add", "-A"}, root_);
        if (!addRes.ok) return addRes;
        return runCommand(gitExe_, {"commit", "-m", message}, root_);
    }
    VcsCommandResult r;
    r.stderrText = "No VCS executable available";
    return r;
}

VcsCommandResult WorkspaceManager::newChange(const std::string& message) {
    if ((repoKind_ == RepoKind::ColocatedJjGit || repoKind_ == RepoKind::JjOnly) && jjAvailable_) {
        if (message.empty()) {
            return runCommand(jjExe_, {"new"}, root_);
        }
        return runCommand(jjExe_, {"new", "-m", message}, root_);
    }
    VcsCommandResult r;
    r.stderrText = "New change requires Jujutsu (jj)";
    return r;
}

VcsCommandResult WorkspaceManager::discardFile(const std::string& relativePath) {
    if (relativePath.empty()) {
        VcsCommandResult r;
        r.stderrText = "No file specified";
        return r;
    }
    if ((repoKind_ == RepoKind::ColocatedJjGit || repoKind_ == RepoKind::JjOnly) && jjAvailable_) {
        return runCommand(jjExe_, {"restore", relativePath}, root_);
    }
    if (gitAvailable_) {
        return runCommand(gitExe_, {"checkout", "--", relativePath}, root_);
    }
    VcsCommandResult r;
    r.stderrText = "No VCS executable available";
    return r;
}

VcsCommandResult WorkspaceManager::stageFile(const std::string& relativePath) {
    if (!gitAvailable_) {
        VcsCommandResult r;
        r.stderrText = "Staging requires git";
        return r;
    }
    return runCommand(gitExe_, {"add", "--", relativePath}, root_);
}

VcsCommandResult WorkspaceManager::unstageFile(const std::string& relativePath) {
    if (!gitAvailable_) {
        VcsCommandResult r;
        r.stderrText = "Unstaging requires git";
        return r;
    }
    return runCommand(gitExe_, {"reset", "HEAD", "--", relativePath}, root_);
}

VcsCommandResult WorkspaceManager::stageAll() {
    if (!gitAvailable_) {
        VcsCommandResult r;
        r.stderrText = "Staging requires git";
        return r;
    }
    return runCommand(gitExe_, {"add", "-A"}, root_);
}

VcsCommandResult WorkspaceManager::unstageAll() {
    if (!gitAvailable_) {
        VcsCommandResult r;
        r.stderrText = "Unstaging requires git";
        return r;
    }
    return runCommand(gitExe_, {"reset", "HEAD"}, root_);
}

std::vector<BranchInfo> WorkspaceManager::listBranches() const {
    if (!gitAvailable_ || root_.empty()) return {};
    auto res = runCommand(gitExe_, {"branch", "-a", "--format=%(HEAD)%09%(refname:short)"}, root_);
    if (!res.ok) return {};
    return parseGitBranches(res.stdoutText);
}

VcsCommandResult WorkspaceManager::createBranch(const std::string& name) {
    if (!gitAvailable_ || name.empty()) {
        VcsCommandResult r;
        r.stderrText = "Branch name required";
        return r;
    }
    return runCommand(gitExe_, {"checkout", "-b", name}, root_);
}

VcsCommandResult WorkspaceManager::checkoutBranch(const std::string& name) {
    if (!gitAvailable_ || name.empty()) {
        VcsCommandResult r;
        r.stderrText = "Branch name required";
        return r;
    }
    return runCommand(gitExe_, {"checkout", name}, root_);
}

VcsCommandResult WorkspaceManager::stashPush(const std::string& message) {
    if (!gitAvailable_) {
        VcsCommandResult r;
        r.stderrText = "Stash requires git";
        return r;
    }
    if (message.empty()) return runCommand(gitExe_, {"stash", "push"}, root_);
    return runCommand(gitExe_, {"stash", "push", "-m", message}, root_);
}

VcsCommandResult WorkspaceManager::stashPop() {
    if (!gitAvailable_) {
        VcsCommandResult r;
        r.stderrText = "Stash requires git";
        return r;
    }
    return runCommand(gitExe_, {"stash", "pop"}, root_);
}

VcsCommandResult WorkspaceManager::jjSquash() {
    if (!jjAvailable_) {
        VcsCommandResult r;
        r.stderrText = "jj squash requires Jujutsu";
        return r;
    }
    return runCommand(jjExe_, {"squash"}, root_);
}

VcsCommandResult WorkspaceManager::readCommitDiff(const std::string& commitId) const {
    if (commitId.empty()) {
        VcsCommandResult r;
        r.stderrText = "No commit selected";
        return r;
    }
    if ((repoKind_ == RepoKind::ColocatedJjGit || repoKind_ == RepoKind::JjOnly) && jjAvailable_) {
        auto res = runCommand(jjExe_, {"show", "--git", "-r", commitId}, root_);
        if (res.ok) return res;
    }
    if (gitAvailable_) {
        return runCommand(gitExe_, {"show", "--stat", "-p", commitId}, root_);
    }
    VcsCommandResult r;
    r.stderrText = "No VCS executable available";
    return r;
}

std::vector<LogEntry> WorkspaceManager::readGraphLog(std::size_t maxEntries) const {
    if (root_.empty() || repoKind_ == RepoKind::None) return {};
    if (gitAvailable_ && (repoKind_ == RepoKind::GitOnly || repoKind_ == RepoKind::ColocatedJjGit)) {
        auto res = runCommand(gitExe_, {
            "log", "--all", "-n", std::to_string(maxEntries),
            "--pretty=format:%h%x09%p%x09%an%x09%s%x09%ad%x09%D", "--date=short"
        }, root_);
        if (res.ok) return parseGitGraphLog(res.stdoutText);
    }
    return readLog(maxEntries);
}

std::vector<LogEntry> WorkspaceManager::parseGitGraphLog(const std::string& output) {
    std::vector<LogEntry> out;
    std::istringstream iss(output);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        auto cols = splitChar(line, '\t');
        if (cols.size() < 4) continue;
        LogEntry e;
        e.id = cols[0];
        if (!cols[1].empty()) {
            e.parents = splitChar(cols[1], ' ');
        }
        e.author = cols[2];
        e.summary = cols[3];
        if (cols.size() >= 5) e.timestamp = cols[4];
        if (cols.size() >= 6) e.refs = cols[5];
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<BranchInfo> WorkspaceManager::parseGitBranches(const std::string& output) {
    std::vector<BranchInfo> out;
    std::istringstream iss(output);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        auto cols = splitChar(line, '\t');
        if (cols.size() < 2) continue;
        BranchInfo b;
        b.isCurrent = (trim(cols[0]) == "*");
        b.name = trim(cols[1]);
        b.isRemote = (b.name.rfind("origin/", 0) == 0);
        if (!b.name.empty()) out.push_back(std::move(b));
    }
    return out;
}

std::vector<WorkspaceInfo> WorkspaceManager::parseJjWorkspaces(const std::string& output,
                                                               const std::filesystem::path& repoRoot) {
    std::vector<WorkspaceInfo> out;
    std::istringstream iss(output);
    std::string line;
    bool first = true;
    while (std::getline(iss, line)) {
        line = trim(line);
        if (line.empty()) continue;
        // Format: "default: abcdef12 (empty) ..." or "agent-1: 1234abcd ..."
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        WorkspaceInfo ws;
        ws.name = trim(line.substr(0, colon));
        std::string rest = trim(line.substr(colon + 1));
        const std::size_t space = rest.find(' ');
        ws.headRef = (space == std::string::npos) ? rest : rest.substr(0, space);
        ws.isPrimary = (ws.name == "default" || first);
        ws.path = ws.isPrimary ? repoRoot : (repoRoot.parent_path() / ws.name);
        ws.role = inferRoleFromName(ws.name, ws.isPrimary);
        out.push_back(std::move(ws));
        first = false;
    }
    return out;
}

std::vector<WorkspaceInfo> WorkspaceManager::parseGitWorktreesPorcelain(const std::string& output) {
    std::vector<WorkspaceInfo> out;
    std::istringstream iss(output);
    std::string line;
    WorkspaceInfo cur;
    bool active = false;
    bool first = true;

    auto flush = [&]() {
        if (!active) return;
        cur.isPrimary = first;
        if (cur.name.empty()) {
            cur.name = cur.path.filename().string();
        }
        cur.role = inferRoleFromName(cur.name, cur.isPrimary);
        out.push_back(cur);
        cur = {};
        active = false;
        first = false;
    };

    while (std::getline(iss, line)) {
        line = trim(line);
        if (line.empty()) {
            flush();
            continue;
        }
        if (line.rfind("worktree ", 0) == 0) {
            flush();
            active = true;
            cur.path = line.substr(9);
        } else if (line.rfind("HEAD ", 0) == 0) {
            if (cur.headRef.empty()) {
                cur.headRef = line.substr(5, 8);
            }
        } else if (line.rfind("branch ", 0) == 0) {
            std::string ref = line.substr(7);
            const std::string prefix = "refs/heads/";
            if (ref.rfind(prefix, 0) == 0) {
                ref = ref.substr(prefix.size());
            }
            cur.name = ref;
            cur.headRef = ref;
        } else if (line == "detached" && cur.name.empty()) {
            cur.name = cur.path.filename().string();
        }
    }
    flush();
    return out;
}

std::vector<StatusEntry> WorkspaceManager::parseGitStatusPorcelain(const std::string& output) {
    std::vector<StatusEntry> out;
    std::istringstream iss(output);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 4) continue;
        const std::string xy = line.substr(0, 2);
        StatusEntry e;
        e.path = line.substr(3);
        e.code = trim(xy);
        e.staged = (xy[0] != ' ' && xy[0] != '?' && xy[0] != '!');
        e.conflicted = (xy == "UU" || xy == "AA" || xy == "DD" || xy == "AU" || xy == "UA" || xy == "DU" || xy == "UD");
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<StatusEntry> WorkspaceManager::parseJjStatus(const std::string& output) {
    std::vector<StatusEntry> out;
    std::istringstream iss(output);
    std::string line;
    bool inConflicts = false;
    while (std::getline(iss, line)) {
        const std::string t = trim(line);
        if (t.empty()) continue;
        if (t.find("There are unresolved conflicts") != std::string::npos) {
            inConflicts = true;
            continue;
        }
        if (t.size() >= 3 && (t[0] == 'M' || t[0] == 'A' || t[0] == 'D' || t[0] == 'C' || t[0] == 'R') && t[1] == ' ') {
            StatusEntry e;
            e.code = std::string(1, t[0]);
            e.path = trim(t.substr(2));
            e.conflicted = (t[0] == 'C' || inConflicts);
            out.push_back(std::move(e));
        }
    }
    return out;
}

std::vector<LogEntry> WorkspaceManager::parseDelimitedLog(const std::string& output) {
    std::vector<LogEntry> out;
    std::istringstream iss(output);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        auto cols = splitChar(line, '\t');
        if (cols.size() < 3) continue;
        LogEntry e;
        e.id = cols[0];
        e.author = cols[1];
        e.summary = cols[2];
        if (cols.size() >= 4) {
            if (cols[3] == "@") {
                e.isWorkingCopy = true;
            } else {
                e.timestamp = cols[3];
            }
        }
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<OpLogEntry> WorkspaceManager::parseJjOpLog(const std::string& output) {
    std::vector<OpLogEntry> out;
    std::istringstream iss(output);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        auto cols = splitChar(line, '\t');
        if (cols.size() < 3) continue;
        OpLogEntry e;
        e.opId = cols[0];
        e.timestamp = cols[1];
        e.description = cols[2];
        out.push_back(std::move(e));
    }
    return out;
}

} // namespace zd::vcs
