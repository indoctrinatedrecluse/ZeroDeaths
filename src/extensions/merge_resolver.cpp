// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/merge_resolver.hpp"

#include "diff/diff_engine.hpp"
#include "extensions/batch7_common.hpp"
#include "util/win_proc.hpp"

#include <algorithm>
#include <sstream>

namespace zd::extensions {

namespace {

using namespace batch7;

std::string joinLinesWithEol(const std::vector<std::string>& lines, const std::string& eol) {
    std::string out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) out += eol;
        out += lines[i];
    }
    return out;
}

} // namespace

void MergeResolver::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Three-Way Merge Conflict Center";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"workspace.read", "workspace.write", "process.spawn", "diagnostics.publish",
                      "ui.canvas"};
    m.requiresExtensions = {{"zd.vcs.diff_history", "", true, true}};
    m.provides = {"ui.merge_resolver", "ui.merge_conflict_resolution"};
    m.ownsTargets = {"merge_resolver_panel"};
    m.priority = 57;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));
    emitInfo(pulse, kPulseSource, "MERGE_RESOLVER_READY", "Merge Conflict Center loaded",
             {"open_merge_resolver", "inspect_extensions"});
}

std::vector<MergeConflictHunkInfo> MergeResolver::inspectText(const std::string& text) {
    std::vector<MergeConflictHunkInfo> out;
    const auto blocks = zd::diff::DiffEngine::parseConflicts(text);
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        const auto& b = blocks[i];
        MergeConflictHunkInfo info;
        info.index = static_cast<int>(i);
        info.startLine = b.startLine + 1;
        info.endLine = b.endLine;
        info.oursLabel = b.oursLabel;
        info.theirsLabel = b.theirsLabel;
        info.oursLines = b.oursLines;
        info.baseLines = b.baseLines;
        info.theirsLines = b.theirsLines;
        info.hasBase = b.hasBase;
        out.push_back(std::move(info));
    }
    return out;
}

int MergeResolver::countConflicts(const std::string& text) {
    return static_cast<int>(zd::diff::DiffEngine::parseConflicts(text).size());
}

const char* MergeResolver::choiceLabel(MergeChoice choice) {
    switch (choice) {
    case MergeChoice::Undecided: return "Undecided";
    case MergeChoice::Ours: return "Ours";
    case MergeChoice::Theirs: return "Theirs";
    case MergeChoice::Base: return "Base";
    case MergeChoice::Both: return "Both";
    }
    return "Undecided";
}

std::string MergeResolver::resolveAll(const std::string& text,
                                      const std::vector<MergeChoice>& choices,
                                      int* remainingOut,
                                      std::string* errorOut) {
    if (remainingOut) *remainingOut = 0;
    if (errorOut) errorOut->clear();
    const auto blocks = zd::diff::DiffEngine::parseConflicts(text);
    const auto lines = zd::diff::DiffEngine::splitLines(text);
    const std::string eol = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::vector<std::string> out;
    out.reserve(lines.size());
    std::size_t blockIdx = 0;
    int remaining = 0;
    for (std::size_t i = 0; i < lines.size();) {
        if (blockIdx < blocks.size() && i == static_cast<std::size_t>(blocks[blockIdx].startLine)) {
            const auto& b = blocks[blockIdx];
            const MergeChoice choice = blockIdx < choices.size() ? choices[blockIdx] : MergeChoice::Undecided;
            std::vector<std::string> replacement;
            bool resolved = true;
            switch (choice) {
            case MergeChoice::Ours:
                replacement = b.oursLines;
                break;
            case MergeChoice::Theirs:
                replacement = b.theirsLines;
                break;
            case MergeChoice::Both:
                replacement = b.oursLines;
                replacement.insert(replacement.end(), b.theirsLines.begin(), b.theirsLines.end());
                break;
            case MergeChoice::Base:
                if (b.hasBase) {
                    replacement = b.baseLines;
                } else {
                    resolved = false;
                    if (errorOut && errorOut->empty()) {
                        *errorOut = "Conflict #" + std::to_string(blockIdx + 1) +
                                    " has no base section (diff3 markers) to choose from.";
                    }
                }
                break;
            case MergeChoice::Undecided:
            default:
                resolved = false;
                break;
            }
            if (resolved) {
                out.insert(out.end(), replacement.begin(), replacement.end());
            } else {
                // Preserve the original conflict block verbatim.
                const int start = std::max(0, b.startLine);
                const int end = std::min(static_cast<int>(lines.size()), b.endLine);
                for (int l = start; l < end; ++l) out.push_back(lines[static_cast<std::size_t>(l)]);
                ++remaining;
            }
            i = static_cast<std::size_t>(std::max(b.startLine, b.endLine));
            ++blockIdx;
            continue;
        }
        out.push_back(lines[i]);
        ++i;
    }
    if (remainingOut) *remainingOut = remaining;
    std::string result = joinLinesWithEol(out, eol);
    if (!text.empty() && text.back() == '\n' && (result.empty() || result.back() != '\n')) {
        result += eol;
    }
    return result;
}

bool MergeResolver::loadFile(const std::filesystem::path& filePath,
                             std::string& outText,
                             zd::resolver::OperationCoordinator& coordinator,
                             zd::events::EventHub* pulse,
                             std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:merge_resolver:read", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Merge file is locked by an exclusive operation.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "MERGE_READ_BUSY",
                  "Merge file busy", *errorOut, genericPath(filePath), 1, {"open_merge_resolver"},
                  "ext.merge_resolver.read.busy");
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    std::string err;
    const bool ok = readTextFileLimited(filePath, 8u * 1024u * 1024u, outText, &err);
    guard.releaseNow();
    if (!ok) {
        if (errorOut) *errorOut = err;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "MERGE_READ_FAILED",
                  "Could not read conflicted file", err, genericPath(filePath), 1,
                  {"open_merge_resolver"}, "ext.merge_resolver.read.failed");
        return false;
    }
    return true;
}

bool MergeResolver::applyResolution(const std::filesystem::path& filePath,
                                    const std::string& expectedOriginal,
                                    const std::vector<MergeChoice>& choices,
                                    zd::preservation::PreservationService& preservation,
                                    zd::resolver::OperationCoordinator& coordinator,
                                    zd::events::EventHub* pulse,
                                    std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:merge_resolver:write", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Merge file is locked by another operation.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "MERGE_WRITE_BUSY",
                  "Cannot write merge resolution now", *errorOut, genericPath(filePath), 1,
                  {"open_merge_resolver"}, "ext.merge_resolver.write.busy");
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    std::string current;
    std::string err;
    if (!readTextFileLimited(filePath, 8u * 1024u * 1024u, current, &err)) {
        guard.releaseNow();
        if (errorOut) *errorOut = err;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Error, "MERGE_RESOLVE_FAILED",
                  "Failed to read file before resolution", err, genericPath(filePath), 1,
                  {"open_merge_resolver"}, "ext.merge_resolver.resolve.failed");
        return false;
    }
    if (current != expectedOriginal) {
        guard.releaseNow();
        if (errorOut) {
            *errorOut = "File changed on disk since it was loaded; refresh before applying resolutions.";
        }
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "MERGE_STALE",
                  "Conflicted file changed on disk", *errorOut, genericPath(filePath), 1,
                  {"open_merge_resolver"}, "ext.merge_resolver.stale");
        return false;
    }
    int remaining = 0;
    std::string resolveErr;
    const std::string resolved = resolveAll(current, choices, &remaining, &resolveErr);
    if (remaining > 0) {
        guard.releaseNow();
        if (errorOut) {
            *errorOut = resolveErr.empty()
                            ? (std::to_string(remaining) + " conflict(s) remain unresolved.")
                            : resolveErr;
        }
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "MERGE_UNRESOLVED",
                  "Unresolved merge conflicts remain", *errorOut, genericPath(filePath), 1,
                  {"open_merge_resolver"}, "ext.merge_resolver.unresolved");
        return false;
    }
    const auto saved = preservation.atomicSave(filePath, resolved, "merge_resolve");
    guard.releaseNow();
    if (!saved.ok) {
        if (errorOut) *errorOut = saved.error;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Error, "MERGE_RESOLVE_FAILED",
                  "Failed to save resolved merge", saved.error, genericPath(filePath), 1,
                  {"open_merge_resolver"}, "ext.merge_resolver.resolve.failed");
        return false;
    }
    emitInfo(pulse, kPulseSource, "MERGE_RESOLVED",
             "Merge conflicts resolved and saved: " + genericPath(filePath),
             {"open_merge_resolver"});
    return true;
}

MergeVcsInfo MergeResolver::detectVcs(const std::filesystem::path& workspace,
                                      zd::resolver::OperationCoordinator& coordinator,
                                      zd::events::EventHub* pulse) const {
    MergeVcsInfo info;
    if (workspace.empty()) return info;
    std::error_code ec;
    info.isJj = std::filesystem::is_directory(workspace / ".jj", ec);
    const auto git = findTool("git");
    info.isGit = git.has_value();
    if (!info.isGit) {
        if (info.isJj) {
            emitInfo(pulse, kPulseSource, "MERGE_VCS_JJ", "Detected Jujutsu workspace",
                     {"open_merge_resolver"});
        } else {
            emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "MERGE_VCS_MISSING",
                      "Git executable not found for conflict state detection",
                      "Install git on PATH to enable conflicted-file discovery.", {}, 0,
                      {"open_merge_resolver", "inspect_toolchain"}, "ext.merge_resolver.vcs.missing");
        }
        return info;
    }
    const auto lease = coordinator.tryAcquire("ext:merge_resolver:vcs", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "MERGE_VCS_BUSY",
                  "VCS state query busy", "Another VCS operation is active.", {}, 0,
                  {"open_merge_resolver"}, "ext.merge_resolver.vcs.busy");
        return info;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    const auto proc = zd::util::runProcessCapture(git->string(),
                                                  {"status", "--porcelain=v1", "-b"}, workspace,
                                                  15000, 2u * 1024u * 1024u);
    guard.releaseNow();
    if (!proc.started || proc.timedOut || proc.exitCode != 0) {
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "MERGE_VCS_FAILED",
                  "Failed to query git status",
                  trimCopy(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText), {}, 0,
                  {"open_merge_resolver"}, "ext.merge_resolver.vcs.failed");
        return info;
    }
    for (const auto& line : splitLines(proc.stdoutText)) {
        if (line.size() >= 2 && line[0] == '#' && line[1] == '#') {
            info.branch = trimCopy(line.substr(2));
            continue;
        }
        if (line.size() < 4) continue;
        const std::string code = line.substr(0, 2);
        const bool conflict = code == "UU" || code == "AA" || code == "DD" || code == "DU" ||
                              code == "UD" || code == "AU" || code == "UA";
        if (!conflict) continue;
        info.conflictedFiles.push_back(trimCopy(line.substr(3)));
    }
    return info;
}

bool MergeResolver::markResolved(const std::filesystem::path& workspace,
                                 const std::filesystem::path& filePath,
                                 const std::string& vcsKind,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse,
                                 std::string* errorOut) const {
    const std::string kind = toLowerCopy(vcsKind);
    const auto lease = coordinator.tryAcquire("ext:merge_resolver:vcs", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(45));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Another VCS operation is active.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "MERGE_MARK_BUSY",
                  "VCS operation busy", *errorOut, genericPath(filePath), 0, {"open_merge_resolver"},
                  "ext.merge_resolver.mark.busy");
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    std::filesystem::path relative = filePath;
    if (filePath.is_absolute() && !workspace.empty()) {
        std::error_code ec;
        relative = std::filesystem::relative(filePath, workspace, ec);
        if (ec) relative = filePath.filename();
    }
    std::string toolName;
    std::vector<std::string> args;
    if (kind == "jj") {
        toolName = "jj";
        args = {"resolve", "--mark"};
    } else {
        toolName = "git";
        args = {"add", "--", relative.generic_string()};
    }
    const auto exe = findTool(toolName);
    if (!exe) {
        guard.releaseNow();
        if (errorOut) *errorOut = toolName + " executable not found on PATH.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "MERGE_MARK_FAILED",
                  "Cannot mark conflict resolved: VCS tool missing", *errorOut, genericPath(filePath),
                  0, {"open_merge_resolver", "inspect_toolchain"}, "ext.merge_resolver.mark.missing");
        return false;
    }
    const auto proc = zd::util::runProcessCapture(exe->string(), args, workspace, 30000,
                                                  2u * 1024u * 1024u);
    guard.releaseNow();
    if (!proc.started || proc.timedOut || proc.exitCode != 0) {
        std::string detail = trimCopy(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
        if (detail.empty()) detail = "Command failed to start or exited non-zero.";
        if (errorOut) *errorOut = detail;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Error, "MERGE_MARK_FAILED",
                  "Failed to mark conflict resolved", detail, genericPath(filePath), 0,
                  {"open_merge_resolver"}, "ext.merge_resolver.mark.failed");
        return false;
    }
    emitInfo(pulse, kPulseSource, "MERGE_MARKED",
             "Marked resolved in " + toolName + ": " + relative.generic_string(),
             {"open_merge_resolver"});
    return true;
}

} // namespace zd::extensions
