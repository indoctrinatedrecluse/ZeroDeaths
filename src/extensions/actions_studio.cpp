// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "extensions/actions_studio.hpp"

#include "json.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::extensions {

namespace {

struct ProcOutput {
    bool started = false;
    int exitCode = -1;
    std::string stdoutText;
    std::string stderrText;
};

std::string quoteArg(const std::string& arg) {
    if (arg.find_first_of(" \t\"") == std::string::npos) return arg;
    std::string out = "\"";
    for (char c : arg) {
        if (c == '"') out += "\\\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

ProcOutput runGhCommand(const std::filesystem::path& cwd,
                        const std::string& ghExe,
                        const std::vector<std::string>& args,
                        unsigned long timeoutMs = 15000) {
    ProcOutput res;
    if (ghExe.empty()) {
        res.stderrText = "GitHub CLI (gh) not found.";
        return res;
    }
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outR = nullptr, outW = nullptr;
    HANDLE errR = nullptr, errW = nullptr;
    if (!CreatePipe(&outR, &outW, &sa, 0)) {
        res.stderrText = "Failed to create stdout pipe.";
        return res;
    }
    if (!CreatePipe(&errR, &errW, &sa, 0)) {
        CloseHandle(outR);
        CloseHandle(outW);
        res.stderrText = "Failed to create stderr pipe.";
        return res;
    }
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);

    std::string cmd = quoteArg(ghExe);
    for (const auto& a : args) {
        cmd.push_back(' ');
        cmd += quoteArg(a);
    }

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = outW;
    si.hStdError = errW;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr,
                                   cwd.empty() ? nullptr : cwd.string().c_str(),
                                   &si, &pi);
    CloseHandle(outW);
    CloseHandle(errW);
    if (!ok) {
        CloseHandle(outR);
        CloseHandle(errR);
        res.stderrText = "Failed to launch gh CLI.";
        return res;
    }
    res.started = true;

    auto drainPipe = [](HANDLE h, std::string& dst) {
        DWORD avail = 0;
        char buf[4096];
        while (PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD n = 0;
            const DWORD want = std::min<DWORD>(avail, sizeof(buf));
            if (!ReadFile(h, buf, want, &n, nullptr) || n == 0) break;
            dst.append(buf, n);
        }
    };

    const DWORD startTick = GetTickCount();
    while (true) {
        drainPipe(outR, res.stdoutText);
        drainPipe(errR, res.stderrText);
        const DWORD waitRes = WaitForSingleObject(pi.hProcess, 40);
        if (waitRes == WAIT_OBJECT_0) break;
        if (GetTickCount() - startTick > timeoutMs) {
            TerminateProcess(pi.hProcess, 1);
            res.stderrText = "gh command timed out.";
            break;
        }
    }
    drainPipe(outR, res.stdoutText);
    drainPipe(errR, res.stderrText);

    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    res.exitCode = static_cast<int>(code);

    CloseHandle(outR);
    CloseHandle(errR);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
#else
    (void)cwd; (void)args; (void)timeoutMs;
    res.stderrText = "gh subprocess helper is currently Windows-only.";
#endif
    return res;
}

std::string trimCopy(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    std::size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) {
        ++i;
    }
    return s.substr(i);
}

bool parseIsoUtc(const std::string& iso, std::int64_t& epochSec) {
    if (iso.size() < 19) return false;
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (std::sscanf(iso.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &s) != 6) {
        return false;
    }
    std::tm t{};
    t.tm_year = y - 1900;
    t.tm_mon = mo - 1;
    t.tm_mday = d;
    t.tm_hour = h;
    t.tm_min = mi;
    t.tm_sec = s;
#ifdef _WIN32
    epochSec = static_cast<std::int64_t>(_mkgmtime(&t));
#else
    epochSec = static_cast<std::int64_t>(timegm(&t));
#endif
    return epochSec >= 0;
}

std::string safeString(const nlohmann::json& j, const char* key) {
    if (!j.contains(key) || j[key].is_null()) return {};
    if (j[key].is_string()) return j[key].get<std::string>();
    return {};
}

} // namespace

void ActionsStudio::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "GitHub Actions Studio";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"vcs.read", "process.spawn"};
    m.requiresExtensions = {{"zd.vcs.jj", "", true, true}};
    m.provides = {"vcs.actions"};
    m.ownsTargets = {"vcs_actions_panel"};
    m.priority = 48;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.actions";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "ACTIONS_STUDIO_READY";
        ev.title = "GitHub Actions Studio loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

ActionsOpResult ActionsStudio::installGhSilent(const zd::toolchains::ToolchainInventory& inventory,
                                                zd::resolver::OperationCoordinator& coordinator,
                                                zd::events::EventHub* pulse) const {
    ActionsOpResult result;
    result.action = "install_gh";
    const auto* ghStatus = inventory.findTool("gh");
    const std::string mgrName = ghStatus ? ghStatus->installManager : std::string{};
    const auto* mgrStatus = mgrName.empty() ? nullptr : inventory.findTool(mgrName);
    const auto args = zd::toolchains::ToolchainInventory::silentInstallArgs("gh", mgrName);
    if (!mgrStatus || !mgrStatus->found || args.empty()) {
        result.message = "No supported package manager (winget/brew/apt-get) detected. Install GitHub CLI from https://cli.github.com/";
        return result;
    }
    auto lease = coordinator.tryAcquire("sdk.tool.gh", kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        result.message = "GitHub CLI installation already in progress.";
        return result;
    }
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.actions";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "GH_CLI_INSTALLING";
        ev.title = "Installing GitHub CLI silently via " + mgrName + "...";
        ev.actions = {"inspect_toolchain"};
        pulse->publish(std::move(ev));
    }
    const ProcOutput proc = runGhCommand({}, mgrStatus->path.string(), args, 180000);
    coordinator.release(lease);

    result.ok = proc.started && proc.exitCode == 0;
    result.message = result.ok
        ? "Installed GitHub CLI (gh) via " + mgrName + ". Sign in with 'gh auth login' if needed."
        : trimCopy(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
    if (result.message.empty()) result.message = "Silent GitHub CLI installation failed.";

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.actions";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = result.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = result.ok ? "GH_CLI_INSTALLED" : "GH_CLI_INSTALL_FAILED";
        ev.title = result.message;
        ev.actions = {"inspect_toolchain"};
        pulse->publish(std::move(ev));
    }
    return result;
}

std::string ActionsStudio::formatDuration(const std::string& startedAt, const std::string& completedAt) {
    std::int64_t t0 = 0, t1 = 0;
    if (!parseIsoUtc(startedAt, t0)) return {};
    if (!parseIsoUtc(completedAt, t1) || t1 < t0) return {};
    const std::int64_t diff = t1 - t0;
    if (diff < 60) return std::to_string(diff) + "s";
    const std::int64_t mins = diff / 60;
    const std::int64_t secs = diff % 60;
    if (mins < 60) return std::to_string(mins) + "m " + std::to_string(secs) + "s";
    const std::int64_t hrs = mins / 60;
    return std::to_string(hrs) + "h " + std::to_string(mins % 60) + "m";
}

bool ActionsStudio::parseRunsJson(const std::string& jsonText,
                                  std::vector<WorkflowRun>& out,
                                  std::string* errorOut) {
    out.clear();
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(jsonText);
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = std::string("Invalid runs JSON: ") + e.what();
        return false;
    }
    if (!parsed.is_array()) {
        if (errorOut) *errorOut = "Expected JSON array of workflow runs.";
        return false;
    }
    out.reserve(parsed.size());
    for (const auto& item : parsed) {
        if (!item.is_object()) continue;
        WorkflowRun r;
        r.databaseId = item.value("databaseId", static_cast<std::int64_t>(0));
        r.workflowName = safeString(item, "workflowName");
        r.displayTitle = safeString(item, "displayTitle");
        r.status = safeString(item, "status");
        r.conclusion = safeString(item, "conclusion");
        r.headBranch = safeString(item, "headBranch");
        r.headSha = safeString(item, "headSha");
        r.event = safeString(item, "event");
        r.createdAt = safeString(item, "createdAt");
        r.updatedAt = safeString(item, "updatedAt");
        r.url = safeString(item, "url");
        if (r.workflowName.empty()) r.workflowName = "Workflow";
        out.push_back(std::move(r));
    }
    return true;
}

bool ActionsStudio::parseRunJobsJson(const std::string& jsonText,
                                     std::vector<WorkflowJob>& outJobs,
                                     std::string* outStatus,
                                     std::string* outConclusion,
                                     std::string* outUrl,
                                     std::string* errorOut) {
    outJobs.clear();
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(jsonText);
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = std::string("Invalid jobs JSON: ") + e.what();
        return false;
    }
    if (!parsed.is_object()) {
        if (errorOut) *errorOut = "Expected JSON object for workflow run view.";
        return false;
    }
    if (outStatus) *outStatus = safeString(parsed, "status");
    if (outConclusion) *outConclusion = safeString(parsed, "conclusion");
    if (outUrl) *outUrl = safeString(parsed, "url");

    if (!parsed.contains("jobs") || !parsed["jobs"].is_array()) {
        return true;
    }
    for (const auto& j : parsed["jobs"]) {
        if (!j.is_object()) continue;
        WorkflowJob job;
        job.databaseId = j.value("databaseId", static_cast<std::int64_t>(0));
        job.name = safeString(j, "name");
        job.status = safeString(j, "status");
        job.conclusion = safeString(j, "conclusion");
        job.startedAt = safeString(j, "startedAt");
        job.completedAt = safeString(j, "completedAt");
        job.url = safeString(j, "url");
        if (j.contains("steps") && j["steps"].is_array()) {
            for (const auto& s : j["steps"]) {
                if (!s.is_object()) continue;
                WorkflowStep step;
                step.number = s.value("number", 0);
                step.name = safeString(s, "name");
                step.status = safeString(s, "status");
                step.conclusion = safeString(s, "conclusion");
                step.startedAt = safeString(s, "startedAt");
                step.completedAt = safeString(s, "completedAt");
                job.steps.push_back(std::move(step));
            }
        }
        outJobs.push_back(std::move(job));
    }
    return true;
}

ActionsFetchResult ActionsStudio::fetchRuns(const std::filesystem::path& repoRoot,
                                            const std::string& ghExe,
                                            zd::resolver::OperationCoordinator& coordinator,
                                            zd::events::EventHub* pulse,
                                            int limit) const {
    ActionsFetchResult result;
    if (ghExe.empty()) {
        result.error = "GitHub CLI (gh) not installed or not on PATH.";
        return result;
    }
    if (repoRoot.empty()) {
        result.error = "No workspace open.";
        return result;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) {
        result.error = "Actions resource busy; retry shortly.";
        return result;
    }
    const ProcOutput proc = runGhCommand(
        repoRoot, ghExe,
        {"run", "list", "--limit", std::to_string(std::clamp(limit, 1, 50)),
         "--json", "databaseId,workflowName,displayTitle,status,conclusion,headBranch,event,createdAt,updatedAt,url,headSha"});
    coordinator.release(lease);

    if (!proc.started || proc.exitCode != 0) {
        result.error = trimCopy(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
        if (result.error.empty()) result.error = "gh run list failed.";
        if (pulse) {
            zd::events::PulseEvent ev;
            ev.source = "ext.actions";
            ev.category = zd::events::EventCategory::Extension;
            ev.severity = zd::events::EventSeverity::Warning;
            ev.code = "ACTIONS_LIST_FAILED";
            ev.title = "Failed to fetch Actions runs";
            ev.message = result.error;
            ev.dedupKey = "actions.list.err";
            ev.actions = {"inspect_extensions"};
            pulse->publish(std::move(ev));
        }
        return result;
    }

    if (!parseRunsJson(proc.stdoutText, result.runs, &result.error)) {
        return result;
    }
    result.ok = true;
    return result;
}

ActionsJobsResult ActionsStudio::fetchRunJobs(const std::filesystem::path& repoRoot,
                                              const std::string& ghExe,
                                              std::int64_t runId,
                                              zd::resolver::OperationCoordinator& coordinator,
                                              zd::events::EventHub* /*pulse*/) const {
    ActionsJobsResult result;
    result.runId = runId;
    if (ghExe.empty()) {
        result.error = "GitHub CLI (gh) not found.";
        return result;
    }
    if (runId <= 0) {
        result.error = "Invalid workflow run ID.";
        return result;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) {
        result.error = "Actions resource busy.";
        return result;
    }
    const ProcOutput proc = runGhCommand(
        repoRoot, ghExe,
        {"run", "view", std::to_string(runId), "--json", "jobs,status,conclusion,url"});
    coordinator.release(lease);

    if (!proc.started || proc.exitCode != 0) {
        result.error = trimCopy(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
        if (result.error.empty()) result.error = "gh run view failed.";
        return result;
    }
    if (!parseRunJobsJson(proc.stdoutText, result.jobs, &result.status,
                          &result.conclusion, &result.url, &result.error)) {
        return result;
    }
    result.ok = true;
    return result;
}

ActionsOpResult ActionsStudio::cancelRun(const std::filesystem::path& repoRoot,
                                         const std::string& ghExe,
                                         std::int64_t runId,
                                         zd::resolver::OperationCoordinator& coordinator,
                                         zd::events::EventHub* pulse) const {
    ActionsOpResult result;
    result.runId = runId;
    result.action = "cancel";
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        result.message = "Actions resource locked by another operation.";
        return result;
    }
    const ProcOutput proc = runGhCommand(repoRoot, ghExe, {"run", "cancel", std::to_string(runId)});
    coordinator.release(lease);

    result.ok = proc.started && proc.exitCode == 0;
    result.message = result.ok
        ? ("Cancelled workflow run #" + std::to_string(runId))
        : trimCopy(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
    if (result.message.empty()) result.message = "Failed to cancel run.";

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.actions";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = result.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = result.ok ? "ACTIONS_RUN_CANCELLED" : "ACTIONS_CANCEL_FAILED";
        ev.title = result.message;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return result;
}

ActionsOpResult ActionsStudio::rerunRun(const std::filesystem::path& repoRoot,
                                        const std::string& ghExe,
                                        std::int64_t runId,
                                        bool failedOnly,
                                        zd::resolver::OperationCoordinator& coordinator,
                                        zd::events::EventHub* pulse) const {
    ActionsOpResult result;
    result.runId = runId;
    result.action = failedOnly ? "rerun_failed" : "rerun_all";
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        result.message = "Actions resource locked by another operation.";
        return result;
    }
    std::vector<std::string> args = {"run", "rerun", std::to_string(runId)};
    if (failedOnly) args.push_back("--failed");
    const ProcOutput proc = runGhCommand(repoRoot, ghExe, args);
    coordinator.release(lease);

    result.ok = proc.started && proc.exitCode == 0;
    result.message = result.ok
        ? (std::string(failedOnly ? "Rerunning failed jobs in #" : "Rerunning all jobs in #") +
           std::to_string(runId))
        : trimCopy(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
    if (result.message.empty()) result.message = "Failed to rerun workflow.";

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.actions";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = result.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = result.ok ? "ACTIONS_RUN_RERUN" : "ACTIONS_RERUN_FAILED";
        ev.title = result.message;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return result;
}

} // namespace zd::extensions
