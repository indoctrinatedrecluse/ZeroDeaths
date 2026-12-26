// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/diff_history.hpp"

#include "extensions/cli_exec.hpp"

#include <algorithm>
#include <sstream>

namespace zd::extensions {

namespace {

void emitDiffHistEvent(zd::events::EventHub* pulse,
                       zd::events::EventSeverity sev,
                       const std::string& code,
                       const std::string& title,
                       const std::string& msg,
                       const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.diff_history";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.dedupKey = dedupKey;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

} // namespace

void DiffHistory::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Git/JJ File History & Commit Diff";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"vcs.read", "diff.review", "workspace.write"};
    m.requiresExtensions = {
        {"zd.vcs.jj", "", true, true},
    };
    m.provides = {"vcs.file_history", "vcs.commit_compare"};
    m.ownsTargets = {"diff_history_panel"};
    m.priority = 61;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));

    emitDiffHistEvent(pulse, zd::events::EventSeverity::Info, "DIFF_HISTORY_READY",
                      "Diff History & Commit Compare loaded",
                      "Browse file/repo history and compare any two commits on the inline Diff Canvas.",
                      "ext.diff_history.ready");
}

std::vector<CommitHistoryEntry> DiffHistory::parseGitLogOutput(const std::string& rawOutput) {
    std::vector<CommitHistoryEntry> out;
    std::istringstream iss(rawOutput);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::vector<std::string> parts;
        std::size_t start = 0;
        for (int i = 0; i < 4; ++i) {
            const auto pos = line.find('|', start);
            if (pos == std::string::npos) break;
            parts.push_back(line.substr(start, pos - start));
            start = pos + 1;
        }
        parts.push_back(line.substr(start));
        if (parts.size() < 5) continue;
        out.push_back({parts[0], parts[1], parts[2], parts[3], parts[4]});
    }
    return out;
}

std::vector<CommitHistoryEntry> DiffHistory::loadHistory(
    const std::filesystem::path& repoRoot,
    const std::string& relFile,
    zd::resolver::OperationCoordinator& coordinator,
    zd::events::EventHub* pulse,
    int maxCount) const {
    const auto lease = coordinator.tryAcquire("ext:diff_history:read", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};

    std::vector<std::string> args = {
        "log",
        "-n", std::to_string(std::clamp(maxCount, 1, 200)),
        "--format=%H|%h|%an|%cs|%s",
    };
    if (!relFile.empty()) {
        args.push_back("--");
        args.push_back(relFile);
    }
    const auto r = detail::runCliQuiet(repoRoot, "git", args, 8000);
    coordinator.release(lease);

    if (!r.started || r.exitCode != 0) {
        emitDiffHistEvent(pulse, zd::events::EventSeverity::Warning, "DIFF_HISTORY_LOG_FAILED",
                          "Could not read git log",
                          r.stderrText.empty() ? "git log failed." : detail::trimCli(r.stderrText));
        return {};
    }
    return parseGitLogOutput(r.stdoutText);
}

std::string DiffHistory::readFileAtRevision(const std::filesystem::path& repoRoot,
                                            const std::string& rev,
                                            const std::string& relFile,
                                            zd::resolver::OperationCoordinator& coordinator) const {
    if (rev.empty() || relFile.empty()) return {};
    const auto lease = coordinator.tryAcquire("ext:diff_history:read", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};
    std::string norm = relFile;
    std::replace(norm.begin(), norm.end(), '\\', '/');
    const auto r = detail::runCliQuiet(repoRoot, "git", {"show", rev + ":" + norm}, 8000);
    coordinator.release(lease);
    return (r.started && r.exitCode == 0) ? r.stdoutText : std::string{};
}

std::string DiffHistory::diffRevisions(const std::filesystem::path& repoRoot,
                                       const std::string& revA,
                                       const std::string& revB,
                                       const std::string& relFile,
                                       zd::resolver::OperationCoordinator& coordinator,
                                       zd::events::EventHub* pulse) const {
    if (revA.empty() || revB.empty()) return {};
    const auto lease = coordinator.tryAcquire("ext:diff_history:read", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};

    std::vector<std::string> args = {"diff", revA, revB};
    if (!relFile.empty()) {
        args.push_back("--");
        args.push_back(relFile);
    }
    const auto r = detail::runCliQuiet(repoRoot, "git", args, 10000);
    coordinator.release(lease);
    if (!r.started || r.exitCode != 0) {
        emitDiffHistEvent(pulse, zd::events::EventSeverity::Error, "DIFF_HISTORY_DIFF_FAILED",
                          "Revision diff failed", detail::trimCli(r.stderrText));
        return {};
    }
    return r.stdoutText;
}

bool DiffHistory::exportPatch(const std::filesystem::path& outPath,
                              const std::string& patchText,
                              zd::preservation::PreservationService& preservation,
                              zd::resolver::OperationCoordinator& coordinator,
                              zd::events::EventHub* pulse,
                              std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:diff_history:export", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Patch export lease busy.";
        return false;
    }
    const auto res = preservation.atomicSave(outPath, patchText, "diff_history_patch");
    coordinator.release(lease);
    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        emitDiffHistEvent(pulse, zd::events::EventSeverity::Error, "DIFF_HISTORY_EXPORT_FAILED",
                          "Failed to export patch", res.error);
        return false;
    }
    emitDiffHistEvent(pulse, zd::events::EventSeverity::Success, "DIFF_HISTORY_EXPORT_OK",
                      "Exported patch", outPath.generic_string() + " saved atomically via WAL.");
    return true;
}

} // namespace zd::extensions
