// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/pr_studio.hpp"

#include "extensions/cli_exec.hpp"
#include "json.hpp"

#include <algorithm>

namespace zd::extensions {

namespace {

std::string jStr(const nlohmann::json& j, const char* key) {
    if (!j.contains(key) || j[key].is_null()) return {};
    if (j[key].is_string()) return j[key].get<std::string>();
    return {};
}

} // namespace

void PrStudio::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Pull Requests & Review Studio";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"vcs.read", "process.spawn"};
    m.requiresExtensions = {{"zd.vcs.jj", "", true, true}};
    m.provides = {"vcs.prs"};
    m.ownsTargets = {"vcs_prs_panel"};
    m.priority = 49;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.prs";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "PR_STUDIO_READY";
        ev.title = "Pull Requests Studio loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

bool PrStudio::parsePrListJson(const std::string& jsonText,
                               std::vector<PullRequestItem>& out,
                               std::string* errorOut) {
    out.clear();
    nlohmann::json arr;
    try {
        arr = nlohmann::json::parse(jsonText);
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = std::string("Invalid PR JSON: ") + e.what();
        return false;
    }
    if (!arr.is_array()) {
        if (errorOut) *errorOut = "Expected JSON array of pull requests.";
        return false;
    }
    for (const auto& j : arr) {
        if (!j.is_object()) continue;
        PullRequestItem p;
        p.number = j.value("number", 0);
        p.title = jStr(j, "title");
        p.state = jStr(j, "state");
        p.headRefName = jStr(j, "headRefName");
        p.baseRefName = jStr(j, "baseRefName");
        p.url = jStr(j, "url");
        p.body = jStr(j, "body");
        p.reviewDecision = jStr(j, "reviewDecision");
        p.isDraft = j.value("isDraft", false);
        p.additions = j.value("additions", 0);
        p.deletions = j.value("deletions", 0);
        p.changedFiles = j.value("changedFiles", 0);
        if (j.contains("author") && j["author"].is_object()) {
            p.author = jStr(j["author"], "login");
        }
        if (j.contains("statusCheckRollup") && j["statusCheckRollup"].is_array()) {
            for (const auto& chk : j["statusCheckRollup"]) {
                if (!chk.is_object()) continue;
                const std::string conc = jStr(chk, "conclusion");
                const std::string st = jStr(chk, "status");
                if (conc == "SUCCESS") ++p.checksPassed;
                else if (conc == "FAILURE" || conc == "TIMED_OUT" || conc == "CANCELLED") ++p.checksFailed;
                else if (st != "COMPLETED") ++p.checksPending;
            }
        }
        out.push_back(std::move(p));
    }
    return true;
}

PrListResult PrStudio::listPrs(const std::filesystem::path& repoRoot,
                               const std::string& ghExe,
                               const std::string& stateFilter,
                               zd::resolver::OperationCoordinator& coordinator,
                               zd::events::EventHub* pulse,
                               int limit) const {
    PrListResult res;
    if (ghExe.empty()) { res.error = "GitHub CLI (gh) not found."; return res; }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) { res.error = "PR Studio busy."; return res; }
    const std::string state = stateFilter.empty() ? "open" : stateFilter;
    const auto proc = detail::runCliQuiet(
        repoRoot, ghExe,
        {"pr", "list", "--state", state, "--limit", std::to_string(std::clamp(limit, 1, 50)),
         "--json", "number,title,author,state,headRefName,baseRefName,url,body,reviewDecision,isDraft,additions,deletions,changedFiles,statusCheckRollup"});
    coordinator.release(lease);

    if (!proc.started || proc.exitCode != 0) {
        res.error = detail::trimCli(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
        if (res.error.empty()) res.error = "gh pr list failed.";
        if (pulse) {
            zd::events::PulseEvent ev;
            ev.source = "ext.prs";
            ev.category = zd::events::EventCategory::Extension;
            ev.severity = zd::events::EventSeverity::Warning;
            ev.code = "PR_LIST_FAILED";
            ev.title = "Failed to fetch pull requests";
            ev.message = res.error;
            ev.dedupKey = "prs.list.err";
            ev.actions = {"inspect_extensions"};
            pulse->publish(std::move(ev));
        }
        return res;
    }
    res.ok = parsePrListJson(proc.stdoutText, res.items, &res.error);
    return res;
}

PrOpResult PrStudio::checkoutPr(const std::filesystem::path& repoRoot,
                                const std::string& ghExe,
                                int number,
                                zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub* pulse) const {
    PrOpResult res{false, number, "checkout", {}};
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) { res.message = "PR Studio busy."; return res; }
    const auto proc = detail::runCliQuiet(repoRoot, ghExe, {"pr", "checkout", std::to_string(number)});
    coordinator.release(lease);
    res.ok = proc.started && proc.exitCode == 0;
    res.message = res.ok
        ? ("Checked out PR #" + std::to_string(number))
        : detail::trimCli(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.prs";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = res.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = res.ok ? "PR_CHECKED_OUT" : "PR_CHECKOUT_FAILED";
        ev.title = res.message;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return res;
}

PrOpResult PrStudio::commentPr(const std::filesystem::path& repoRoot,
                               const std::string& ghExe,
                               int number,
                               const std::string& body,
                               zd::resolver::OperationCoordinator& coordinator,
                               zd::events::EventHub* pulse) const {
    PrOpResult res{false, number, "comment", {}};
    if (body.empty()) { res.message = "Comment cannot be empty."; return res; }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) { res.message = "PR Studio busy."; return res; }
    const auto proc = detail::runCliQuiet(repoRoot, ghExe, {"pr", "comment", std::to_string(number), "--body", body});
    coordinator.release(lease);
    res.ok = proc.started && proc.exitCode == 0;
    res.message = res.ok
        ? ("Commented on PR #" + std::to_string(number))
        : detail::trimCli(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.prs";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = res.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = res.ok ? "PR_COMMENTED" : "PR_COMMENT_FAILED";
        ev.title = res.message;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return res;
}

PrOpResult PrStudio::mergePr(const std::filesystem::path& repoRoot,
                             const std::string& ghExe,
                             int number,
                             const std::string& method,
                             zd::resolver::OperationCoordinator& coordinator,
                             zd::events::EventHub* pulse) const {
    PrOpResult res{false, number, "merge", {}};
    const std::string flag = (method == "squash") ? "--squash"
                           : (method == "rebase") ? "--rebase"
                                                  : "--merge";
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) { res.message = "PR Studio busy."; return res; }
    const auto proc = detail::runCliQuiet(repoRoot, ghExe, {"pr", "merge", std::to_string(number), flag});
    coordinator.release(lease);
    res.ok = proc.started && proc.exitCode == 0;
    res.message = res.ok
        ? ("Merged PR #" + std::to_string(number) + " (" + method + ")")
        : detail::trimCli(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.prs";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = res.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = res.ok ? "PR_MERGED" : "PR_MERGE_FAILED";
        ev.title = res.message;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return res;
}

PrOpResult PrStudio::fetchPrDiff(const std::filesystem::path& repoRoot,
                                 const std::string& ghExe,
                                 int number,
                                 zd::resolver::OperationCoordinator& coordinator) const {
    PrOpResult res{false, number, "diff", {}};
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) { res.message = "PR Studio busy."; return res; }
    const auto proc = detail::runCliQuiet(repoRoot, ghExe, {"pr", "diff", std::to_string(number)});
    coordinator.release(lease);
    res.ok = proc.started && proc.exitCode == 0;
    res.message = res.ok ? proc.stdoutText : detail::trimCli(proc.stderrText);
    return res;
}

} // namespace zd::extensions
