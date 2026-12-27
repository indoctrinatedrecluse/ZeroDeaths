// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/issues_tracker.hpp"

#include "extensions/cli_exec.hpp"
#include "json.hpp"

#include <algorithm>
#include <cctype>

namespace zd::extensions {

namespace {

std::string jStr(const nlohmann::json& j, const char* key) {
    if (!j.contains(key) || j[key].is_null()) return {};
    if (j[key].is_string()) return j[key].get<std::string>();
    return {};
}

} // namespace

void IssuesTracker::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "GitHub Issues & Triage Tracker";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"vcs.read", "process.spawn"};
    m.requiresExtensions = {{"zd.vcs.jj", "", true, true}};
    m.provides = {"vcs.issues"};
    m.ownsTargets = {"vcs_issues_panel"};
    m.priority = 49;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.issues";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "ISSUES_TRACKER_READY";
        ev.title = "GitHub Issues Tracker loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

bool IssuesTracker::parseIssuesJson(const std::string& jsonText,
                                    std::vector<GitHubIssue>& out,
                                    std::string* errorOut) {
    out.clear();
    nlohmann::json arr;
    try {
        arr = nlohmann::json::parse(jsonText);
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = std::string("Invalid issues JSON: ") + e.what();
        return false;
    }
    if (!arr.is_array()) {
        if (errorOut) *errorOut = "Expected JSON array of issues.";
        return false;
    }
    for (const auto& j : arr) {
        if (!j.is_object()) continue;
        GitHubIssue it;
        it.number = j.value("number", 0);
        it.title = jStr(j, "title");
        it.state = jStr(j, "state");
        it.url = jStr(j, "url");
        it.body = jStr(j, "body");
        it.createdAt = jStr(j, "createdAt");
        if (j.contains("author") && j["author"].is_object()) {
            it.author = jStr(j["author"], "login");
        }
        if (j.contains("labels") && j["labels"].is_array()) {
            for (const auto& l : j["labels"]) {
                if (l.is_object()) {
                    const std::string nm = jStr(l, "name");
                    if (!nm.empty()) it.labels.push_back(nm);
                }
            }
        }
        if (j.contains("comments") && j["comments"].is_array()) {
            it.commentCount = static_cast<int>(j["comments"].size());
        }
        out.push_back(std::move(it));
    }
    return true;
}

std::string IssuesTracker::suggestBranchName(int number, const std::string& title) {
    std::string slug;
    bool prevDash = false;
    for (unsigned char c : title) {
        if (std::isalnum(c)) {
            slug.push_back(static_cast<char>(std::tolower(c)));
            prevDash = false;
        } else if (!prevDash && !slug.empty()) {
            slug.push_back('-');
            prevDash = true;
        }
        if (slug.size() >= 36) break;
    }
    while (!slug.empty() && slug.back() == '-') slug.pop_back();
    if (slug.empty()) slug = "work";
    return "issue/" + std::to_string(number) + "-" + slug;
}

IssuesListResult IssuesTracker::listIssues(const std::filesystem::path& repoRoot,
                                           const std::string& ghExe,
                                           const std::string& stateFilter,
                                           const std::string& labelFilter,
                                           zd::resolver::OperationCoordinator& coordinator,
                                           zd::events::EventHub* pulse,
                                           int limit) const {
    IssuesListResult res;
    if (ghExe.empty()) { res.error = "GitHub CLI (gh) not found."; return res; }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) { res.error = "Issues Tracker busy."; return res; }
    std::vector<std::string> args = {
        "issue", "list", "--state", stateFilter.empty() ? "open" : stateFilter,
        "--limit", std::to_string(std::clamp(limit, 1, 60)),
        "--json", "number,title,author,state,url,body,createdAt,labels,comments"
    };
    if (!labelFilter.empty()) {
        args.push_back("--label");
        args.push_back(labelFilter);
    }
    const auto proc = detail::runCliQuiet(repoRoot, ghExe, args);
    coordinator.release(lease);

    if (!proc.started || proc.exitCode != 0) {
        res.error = detail::trimCli(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
        if (res.error.empty()) res.error = "gh issue list failed.";
        if (pulse) {
            zd::events::PulseEvent ev;
            ev.source = "ext.issues";
            ev.category = zd::events::EventCategory::Extension;
            ev.severity = zd::events::EventSeverity::Warning;
            ev.code = "ISSUES_LIST_FAILED";
            ev.title = "Failed to fetch GitHub issues";
            ev.message = res.error;
            ev.dedupKey = "issues.list.err";
            ev.actions = {"inspect_extensions"};
            pulse->publish(std::move(ev));
        }
        return res;
    }
    res.ok = parseIssuesJson(proc.stdoutText, res.items, &res.error);
    return res;
}

IssueOpResult IssuesTracker::createIssue(const std::filesystem::path& repoRoot,
                                         const std::string& ghExe,
                                         const std::string& title,
                                         const std::string& body,
                                         const std::string& label,
                                         zd::resolver::OperationCoordinator& coordinator,
                                         zd::events::EventHub* pulse) const {
    IssueOpResult res{false, 0, "create", {}};
    if (title.empty()) { res.message = "Issue title is required."; return res; }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) { res.message = "Issues Tracker busy."; return res; }
    std::vector<std::string> args = {"issue", "create", "--title", title, "--body", body.empty() ? " " : body};
    if (!label.empty()) {
        args.push_back("--label");
        args.push_back(label);
    }
    const auto proc = detail::runCliQuiet(repoRoot, ghExe, args);
    coordinator.release(lease);
    res.ok = proc.started && proc.exitCode == 0;
    res.message = res.ok
        ? ("Created issue: " + title)
        : detail::trimCli(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.issues";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = res.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = res.ok ? "ISSUE_CREATED" : "ISSUE_CREATE_FAILED";
        ev.title = res.message;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return res;
}

IssueOpResult IssuesTracker::setIssueState(const std::filesystem::path& repoRoot,
                                           const std::string& ghExe,
                                           int number,
                                           bool reopen,
                                           zd::resolver::OperationCoordinator& coordinator,
                                           zd::events::EventHub* pulse) const {
    IssueOpResult res{false, number, reopen ? "reopen" : "close", {}};
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) { res.message = "Issues Tracker busy."; return res; }
    const auto proc = detail::runCliQuiet(repoRoot, ghExe,
                                          {"issue", reopen ? "reopen" : "close", std::to_string(number)});
    coordinator.release(lease);
    res.ok = proc.started && proc.exitCode == 0;
    res.message = res.ok
        ? (std::string(reopen ? "Reopened issue #" : "Closed issue #") + std::to_string(number))
        : detail::trimCli(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.issues";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = res.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = res.ok ? "ISSUE_STATE_CHANGED" : "ISSUE_STATE_FAILED";
        ev.title = res.message;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return res;
}

IssueOpResult IssuesTracker::commentIssue(const std::filesystem::path& repoRoot,
                                          const std::string& ghExe,
                                          int number,
                                          const std::string& body,
                                          zd::resolver::OperationCoordinator& coordinator,
                                          zd::events::EventHub* pulse) const {
    IssueOpResult res{false, number, "comment", {}};
    if (body.empty()) { res.message = "Comment cannot be empty."; return res; }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) { res.message = "Issues Tracker busy."; return res; }
    const auto proc = detail::runCliQuiet(repoRoot, ghExe,
                                          {"issue", "comment", std::to_string(number), "--body", body});
    coordinator.release(lease);
    res.ok = proc.started && proc.exitCode == 0;
    res.message = res.ok
        ? ("Commented on issue #" + std::to_string(number))
        : detail::trimCli(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.issues";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = res.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = res.ok ? "ISSUE_COMMENTED" : "ISSUE_COMMENT_FAILED";
        ev.title = res.message;
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return res;
}

} // namespace zd::extensions
