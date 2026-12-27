// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/triage.hpp"

#include "core/crash_reporter.hpp"
#include "core/version.hpp"
#include "extensions/batch7_common.hpp"
#include "util/win_proc.hpp"

#include "json.hpp"

#include <cstdlib>
#include <sstream>

namespace zd::extensions {

namespace {

using namespace batch7;

std::string firstNonEmptyLine(const std::string& text) {
    for (const auto& line : splitLines(text)) {
        const std::string t = trimCopy(line);
        if (!t.empty()) return t.size() > 160 ? t.substr(0, 160) : t;
    }
    return {};
}

std::string toolVersionsMarkdown(const std::vector<TriageToolVersion>& tools) {
    std::ostringstream ss;
    ss << "# Toolchain Versions\n\n";
    if (tools.empty()) {
        ss << "No tool probes were requested.\n";
        return ss.str();
    }
    ss << "| Tool | Found | Path | Version |\n";
    ss << "| --- | --- | --- | --- |\n";
    for (const auto& t : tools) {
        ss << "| " << t.tool << " | " << (t.found ? "yes" : "no") << " | " << t.path << " | "
           << (t.versionLine.empty() ? "-" : t.versionLine) << " |\n";
    }
    return ss.str();
}

} // namespace

void DiagnosticTriage::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Diagnostic Bundle & Triage";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"workspace.read", "workspace.write", "process.spawn", "diagnostics.publish",
                      "ui.canvas"};
    m.requiresExtensions = {{"zd.debug.crashdump", "", true, true}};
    m.provides = {"quality.triage", "quality.diagnostic_bundle"};
    m.ownsTargets = {"triage_panel"};
    m.priority = 55;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));
    emitInfo(pulse, kPulseSource, "TRIAGE_READY", "Diagnostic Triage loaded",
             {"open_triage", "inspect_extensions"});
}

std::string DiagnosticTriage::detectOsDescription() {
    const char* arch = std::getenv("PROCESSOR_ARCHITECTURE");
    std::string archStr = (arch && *arch) ? arch : "";
#if defined(_WIN32)
    std::string os = "Windows";
#elif defined(__APPLE__)
    std::string os = "macOS";
#elif defined(__linux__)
    std::string os = "Linux";
#else
    std::string os = "Unknown OS";
#endif
#if defined(_M_X64) || defined(__x86_64__)
    if (archStr.empty()) archStr = "x86_64";
#elif defined(_M_ARM64) || defined(__aarch64__)
    if (archStr.empty()) archStr = "arm64";
#elif defined(_M_IX86) || defined(__i386__)
    if (archStr.empty()) archStr = "x86";
#endif
    return archStr.empty() ? os : (os + " (" + archStr + ")");
}

std::string DiagnosticTriage::severityName(zd::events::EventSeverity severity) {
    switch (severity) {
    case zd::events::EventSeverity::Info: return "Info";
    case zd::events::EventSeverity::Success: return "Success";
    case zd::events::EventSeverity::Warning: return "Warning";
    case zd::events::EventSeverity::Error: return "Error";
    case zd::events::EventSeverity::Critical: return "Critical";
    }
    return "Info";
}

std::string DiagnosticTriage::redactForBundle(const std::string& raw, bool* changed) {
    std::string out = zd::core::CrashReporter::redactSensitiveText(raw);
    if (changed) *changed = (out != raw);
    return out;
}

TriagePulseDigest DiagnosticTriage::summarizePulse(const zd::events::EventHub* pulse) {
    TriagePulseDigest digest;
    if (!pulse) return digest;
    const auto all = pulse->events(true);
    std::vector<std::string> issueLines;
    for (const auto& ev : all) {
        if (ev.severity == zd::events::EventSeverity::Info ||
            ev.severity == zd::events::EventSeverity::Success) {
            if (!ev.forceNotify) continue;
        }
        ++digest.total;
        if (!ev.resolved) ++digest.unresolved;
        if (ev.severity == zd::events::EventSeverity::Warning) ++digest.warnings;
        else if (ev.severity == zd::events::EventSeverity::Error) ++digest.errors;
        else if (ev.severity == zd::events::EventSeverity::Critical) ++digest.criticals;
        std::string line = "[" + severityName(ev.severity) + "]";
        if (ev.resolved) line += "[resolved]";
        else if (ev.acknowledged) line += "[ack]";
        line += "[" + ev.source + "][" + ev.code + "] " + ev.title;
        if (!ev.message.empty()) line += " - " + ev.message;
        if (!ev.resourceFile.empty()) {
            line += " (" + ev.resourceFile;
            if (ev.resourceLine > 0) line += ":" + std::to_string(ev.resourceLine);
            line += ")";
        }
        issueLines.push_back(std::move(line));
    }
    const std::size_t maxLines = 100;
    const std::size_t start = issueLines.size() > maxLines ? issueLines.size() - maxLines : 0;
    digest.lines.assign(issueLines.begin() + static_cast<std::ptrdiff_t>(start), issueLines.end());
    return digest;
}

std::string DiagnosticTriage::buildEnvironmentReport(const std::filesystem::path& workspace,
                                                     const std::vector<TriageToolVersion>& tools,
                                                     const std::string& appVersion) {
    std::ostringstream ss;
    ss << "# Zero Deaths Triage Environment\n\n";
    ss << "- Application version: " << appVersion << "\n";
    ss << "- Operating system: " << detectOsDescription() << "\n";
    ss << "- Workspace: " << (workspace.empty() ? "(none)" : genericPath(workspace)) << "\n";
    int found = 0;
    for (const auto& t : tools) if (t.found) ++found;
    ss << "- Toolchain probes: " << found << " / " << tools.size() << " found\n";
    return ss.str();
}

std::string DiagnosticTriage::buildPulseDigestReport(const TriagePulseDigest& digest) {
    std::ostringstream ss;
    ss << "# Pulse Issues Digest\n\n";
    ss << "- Warnings: " << digest.warnings << "\n";
    ss << "- Errors: " << digest.errors << "\n";
    ss << "- Critical: " << digest.criticals << "\n";
    ss << "- Unresolved: " << digest.unresolved << " / " << digest.total << "\n\n";
    ss << "## Recent Issues\n\n";
    if (digest.lines.empty()) {
        ss << "No Pulse issues recorded in this session.\n";
    } else {
        for (const auto& l : digest.lines) ss << "- " << l << "\n";
    }
    return ss.str();
}

std::string DiagnosticTriage::buildSessionLogTail(zd::events::EventHub* pulse,
                                                  int tailLines) {
    if (!pulse) return "// Pulse session log unavailable.\n";
    pulse->flushSessionLog();
    const auto path = pulse->sessionLogPath();
    if (path.empty()) return "// No session log file configured.\n";
    std::string text;
    std::string err;
    if (!readTextFileLimited(path, 2u * 1024u * 1024u, text, &err)) {
        return "// Session log not readable: " + err + "\n";
    }
    const auto lines = splitLines(text);
    const int keep = std::max(1, tailLines);
    const std::size_t start =
        lines.size() > static_cast<std::size_t>(keep) ? lines.size() - static_cast<std::size_t>(keep) : 0;
    std::string out;
    for (std::size_t i = start; i < lines.size(); ++i) {
        out += lines[i];
        out += "\n";
    }
    if (out.empty()) out = "// Session log is empty.\n";
    return out;
}

std::vector<TriageToolVersion> DiagnosticTriage::probeToolVersions(
    const std::vector<std::string>& tools,
    zd::resolver::OperationCoordinator& coordinator,
    zd::events::EventHub* pulse,
    unsigned long timeoutMs) const {
    std::vector<TriageToolVersion> out;
    if (tools.empty()) return out;
    const auto lease = coordinator.tryAcquire("ext:triage:probe", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead,
                                              std::chrono::seconds(90));
    if (!lease.valid()) {
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "TRIAGE_PROBE_BUSY",
                  "Toolchain probe busy", "Another triage probe is holding the lease.", {}, 0,
                  {"open_triage"}, "ext.triage.probe.busy");
        return out;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    for (const auto& name : tools) {
        TriageToolVersion tv;
        tv.tool = name;
        const auto resolved = findTool(name);
        if (!resolved) {
            out.push_back(std::move(tv));
            continue;
        }
        tv.found = true;
        tv.path = genericPath(*resolved);
        const std::string low = toLowerCopy(resolved->filename().string());
        std::vector<std::string> args;
        if (low != "cl" && low != "cl.exe" && low != "clang-cl.exe" && low != "clang-cl") {
            args.push_back("--version");
        }
        const auto proc = zd::util::runProcessCapture(resolved->string(), args, {}, timeoutMs,
                                                      32u * 1024u);
        std::string combined = proc.stdoutText;
        if (!proc.stderrText.empty()) {
            if (!combined.empty()) combined += "\n";
            combined += proc.stderrText;
        }
        tv.versionLine = firstNonEmptyLine(combined);
        if (tv.versionLine.empty()) {
            if (!proc.started) tv.versionLine = "failed to start";
            else if (proc.timedOut) tv.versionLine = "version query timed out";
            else if (proc.exitCode != 0) tv.versionLine = "exit code " + std::to_string(proc.exitCode);
        }
        out.push_back(std::move(tv));
    }
    guard.releaseNow();
    return out;
}

TriageBundleResult DiagnosticTriage::collectBundle(const std::filesystem::path& outDir,
                                                   const std::filesystem::path& workspace,
                                                   zd::events::EventHub* pulse,
                                                   const TriageOptions& options,
                                                   zd::preservation::PreservationService& preservation,
                                                   zd::resolver::OperationCoordinator& coordinator) const {
    TriageBundleResult res;
    res.bundleDir = outDir.empty() ? (workspace.empty() ? std::filesystem::path(".zd_triage_bundle")
                                                        : workspace / ".zd_triage_bundle")
                                   : outDir;
    std::error_code ec;
    if (!workspace.empty() && !std::filesystem::is_directory(workspace, ec)) {
        res.error = "Workspace directory does not exist: " + genericPath(workspace);
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "TRIAGE_WORKSPACE_INVALID",
                  "Triage workspace is invalid", res.error, genericPath(workspace), 0,
                  {"open_triage"}, "ext.triage.workspace.invalid");
        return res;
    }
    const auto lease = coordinator.tryAcquire("ext:triage:collect", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(120));
    if (!lease.valid()) {
        res.error = "Diagnostic bundle collection is already running.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning, "TRIAGE_BUSY",
                  "Diagnostic bundle busy", res.error, {}, 0, {"open_triage"}, "ext.triage.busy");
        return res;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    std::filesystem::create_directories(res.bundleDir, ec);
    if (!std::filesystem::is_directory(res.bundleDir, ec)) {
        guard.releaseNow();
        res.error = "Unable to create bundle directory: " + genericPath(res.bundleDir);
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Error, "TRIAGE_WRITE_FAILED",
                  "Unable to create diagnostic bundle directory", res.error,
                  genericPath(res.bundleDir), 1, {"open_triage"}, "ext.triage.write.failed");
        return res;
    }

    std::string firstWriteError;
    auto writeBundleFile = [&](const std::string& name, const std::string& raw) {
        bool changed = false;
        const std::string redacted = redactForBundle(raw, &changed);
        if (changed) ++res.redactedFiles;
        const auto path = res.bundleDir / name;
        const auto saved = preservation.atomicSave(path, redacted, "triage_bundle");
        if (!saved.ok) {
            if (firstWriteError.empty()) firstWriteError = name + ": " + saved.error;
            return;
        }
        res.files.push_back(genericPath(path));
    };

    std::vector<TriageToolVersion> tools;
    if (options.includeToolVersions) {
        tools = probeToolVersions(options.tools, coordinator, pulse);
        for (const auto& t : tools) {
            if (t.found) ++res.toolCountFound;
            else {
                emitInfo(pulse, kPulseSource, "TRIAGE_TOOL_NOT_FOUND",
                         "Tool not found during triage: " + t.tool, {"inspect_toolchain"});
            }
        }
    }

    writeBundleFile("environment.md", buildEnvironmentReport(workspace, tools, ZD_APP_VERSION));
    if (options.includeToolVersions) {
        writeBundleFile("toolchain.md", toolVersionsMarkdown(tools));
    }

    TriagePulseDigest digest;
    if (options.includePulseIssues) {
        digest = summarizePulse(pulse);
        writeBundleFile("pulse-issues.md", buildPulseDigestReport(digest));
    }

    if (options.includeSessionLogTail) {
        std::string tail = buildSessionLogTail(pulse, options.sessionTailLines);
        std::string content = "// Last " + std::to_string(std::max(1, options.sessionTailLines)) +
                              " session log record(s), redacted on export.\n" + tail;
        writeBundleFile("session-log-tail.log", content);
    }

    if (options.includeCrashReports) {
        std::ostringstream ss;
        ss << "# Crash Report Overview\n\n";
        const auto crashes = zd::core::CrashReporter::listCrashReports();
        if (crashes.empty()) {
            ss << "No crash reports found.\n\n";
        } else {
            ss << "| File | Size (bytes) |\n| --- | --- |\n";
            for (const auto& c : crashes) {
                std::error_code sec;
                const auto sz = std::filesystem::file_size(c, sec);
                ss << "| " << genericPath(c) << " | " << (sec ? 0ULL : static_cast<unsigned long long>(sz))
                   << " |\n";
            }
            ss << "\n";
        }
        const auto core = zd::core::CrashReporter::exportDiagnosticsBundle(
            res.bundleDir / "core-diagnostics", workspace, {}, ZD_APP_VERSION);
        if (core.ok) {
            ss << "Core diagnostics export: " << core.filesWritten.size() << " file(s).\n";
            for (const auto& f : core.filesWritten) {
                res.files.push_back(genericPath(res.bundleDir / "core-diagnostics" / f));
            }
        } else {
            ss << "Core diagnostics export failed: " << core.error << "\n";
        }
        writeBundleFile("crash-reports.md", ss.str());
    }

    nlohmann::json manifest;
    manifest["version"] = 1;
    manifest["appVersion"] = ZD_APP_VERSION;
    manifest["workspace"] = workspace.empty() ? "" : genericPath(workspace);
    manifest["os"] = detectOsDescription();
    manifest["toolsFound"] = res.toolCountFound;
    manifest["pulseTotal"] = digest.total;
    manifest["pulseUnresolved"] = digest.unresolved;
    manifest["pulseWarnings"] = digest.warnings;
    manifest["pulseErrors"] = digest.errors;
    manifest["pulseCriticals"] = digest.criticals;
    manifest["files"] = res.files;
    res.manifestJson = manifest.dump(2) + "\n";
    writeBundleFile("manifest.json", res.manifestJson);
    guard.releaseNow();

    if (!firstWriteError.empty()) {
        res.error = firstWriteError;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Error, "TRIAGE_WRITE_FAILED",
                  "Diagnostic bundle write failed", res.error, genericPath(res.bundleDir), 1,
                  {"open_triage"}, "ext.triage.write.failed");
        return res;
    }
    res.ok = true;
    res.summary = std::to_string(res.files.size()) + " file(s), " +
                  std::to_string(res.redactedFiles) + " redacted, " + std::to_string(digest.total) +
                  " Pulse issue(s)";
    if (pulse) pulse->resolveByCodePrefix("TRIAGE_WRITE_FAILED");
    emitInfo(pulse, kPulseSource, "TRIAGE_BUNDLE_READY",
             "Diagnostic bundle ready: " + genericPath(res.bundleDir) + " (" + res.summary + ")",
             {"open_triage"});
    return res;
}

} // namespace zd::extensions
