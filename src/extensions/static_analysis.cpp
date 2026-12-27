// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/static_analysis.hpp"

#include "diff/diff_engine.hpp"
#include "extensions/batch7_common.hpp"
#include "util/win_proc.hpp"

#include <algorithm>
#include <regex>

namespace zd::extensions {

namespace {

using namespace batch7;

std::string normalizeSeverity(const std::string& raw) {
    const std::string s = toLowerCopy(trimCopy(raw));
    if (s == "fatal error" || s == "error") return "error";
    if (s == "warning" || s == "style" || s == "performance" || s == "portability") return s;
    if (s == "note" || s == "information" || s == "info") return "note";
    return s.empty() ? "warning" : s;
}

void stripTrailingCheck(StaticFinding& f) {
    const std::string msg = trimCopy(f.message);
    if (!msg.empty() && msg.back() == ']') {
        const auto pos = msg.rfind('[');
        if (pos != std::string::npos && pos + 1 < msg.size() - 1) {
            f.check = trimCopy(msg.substr(pos + 1, msg.size() - pos - 2));
            f.message = trimCopy(msg.substr(0, pos));
            return;
        }
    }
    f.message = msg;
}

std::vector<StaticFinding> parseAny(const std::string& output, const char* defaultTool) {
    std::vector<StaticFinding> findings;
    static const std::regex kColonPattern(
        R"(^(.+):([0-9]+):([0-9]+):\s*(fatal error|error|warning|style|performance|portability|information|note)\s*:\s*(.*)$)",
        std::regex::ECMAScript);
    static const std::regex kMsvcPattern(
        R"(^(.+)\(([0-9]+)(?:,([0-9]+))?\):\s*(fatal error|error|warning|note)(?:\s+[A-Z]+[0-9]+)?\s*:\s*(.*)$)",
        std::regex::ECMAScript);

    for (const auto& rawLine : splitLines(output)) {
        const std::string line = trimCopy(rawLine);
        if (line.empty()) continue;
        std::smatch m;
        StaticFinding f;
        f.tool = defaultTool ? defaultTool : "";
        if (std::regex_match(line, m, kColonPattern)) {
            f.file = m[1].str();
            f.line = parseInt(m[2].str(), 0);
            f.column = parseInt(m[3].str(), 0);
            f.severity = normalizeSeverity(m[4].str());
            f.message = m[5].str();
            stripTrailingCheck(f);
            findings.push_back(std::move(f));
        } else if (std::regex_match(line, m, kMsvcPattern)) {
            f.file = m[1].str();
            f.line = parseInt(m[2].str(), 0);
            f.column = m[3].matched ? parseInt(m[3].str(), 0) : 0;
            f.severity = normalizeSeverity(m[4].str());
            f.message = trimCopy(m[5].str());
            findings.push_back(std::move(f));
        }
    }
    return findings;
}

std::string yamlUnquote(const std::string& raw) {
    std::string s = trimCopy(raw);
    if (s.size() >= 2 && s.front() == '\'' && s.back() == '\'') {
        std::string out;
        for (std::size_t i = 1; i + 1 < s.size(); ++i) {
            if (s[i] == '\'' && i + 2 < s.size() && s[i + 1] == '\'') {
                out.push_back('\'');
                ++i;
            } else {
                out.push_back(s[i]);
            }
        }
        return out;
    }
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        std::string out;
        for (std::size_t i = 1; i + 1 < s.size(); ++i) {
            char c = s[i];
            if (c == '\\' && i + 2 < s.size()) {
                const char n = s[i + 1];
                if (n == 'n') { out.push_back('\n'); ++i; continue; }
                if (n == 't') { out.push_back('\t'); ++i; continue; }
                if (n == 'r') { out.push_back('\r'); ++i; continue; }
                if (n == '"' || n == '\\' || n == '\'') { out.push_back(n); ++i; continue; }
            }
            out.push_back(c);
        }
        return out;
    }
    // Strip trailing YAML comment for unquoted scalars.
    const auto hash = s.find(" #");
    if (hash != std::string::npos) s = trimCopy(s.substr(0, hash));
    return s;
}

std::string formatCommandLine(const std::string& exe, const std::vector<std::string>& args) {
    std::string out = exe;
    for (const auto& a : args) {
        out.push_back(' ');
        if (a.find_first_of(" \t\"") != std::string::npos) {
            out.push_back('"');
            for (char c : a) {
                if (c == '"') out.push_back('\\');
                out.push_back(c);
            }
            out.push_back('"');
        } else {
            out.append(a);
        }
    }
    return out;
}

bool sameTargetPath(const std::string& candidate, const std::filesystem::path& target) {
    if (candidate.empty()) return true;
    if (pathBaseName(candidate) == target.filename().string()) return true;
    std::error_code ec;
    const auto c = std::filesystem::weakly_canonical(std::filesystem::path(candidate), ec);
    if (ec) return genericPath(std::filesystem::path(candidate)) == genericPath(target);
    const auto t = std::filesystem::weakly_canonical(target, ec);
    return !ec && c == t;
}

} // namespace

void StaticAnalysisStudio::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Clang-Tidy / cppcheck / Clang Static Analyzer Studio";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"cpp.analyze", "workspace.read", "workspace.write", "process.spawn",
                      "diagnostics.publish", "ui.canvas"};
    m.requiresExtensions = {{"zd.build.cmake", "", true, true},
                            {"zd.lsp.clangd", "", true, true}};
    m.provides = {"cpp.static_analysis", "cpp.fix_preview"};
    m.ownsTargets = {"static_analysis_panel"};
    m.priority = 63;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));
    emitInfo(pulse, kPulseSource, "STATIC_ANALYSIS_READY",
             "Static Analysis Studio loaded", {"open_static_analysis", "inspect_extensions"});
}

std::vector<StaticFinding> StaticAnalysisStudio::parseClangTidyOutput(const std::string& output) {
    return parseAny(output, "clang-tidy");
}

std::vector<StaticFinding> StaticAnalysisStudio::parseCppcheckOutput(const std::string& output) {
    return parseAny(output, "cppcheck");
}

std::vector<StaticFinding> StaticAnalysisStudio::parseCompilerOutput(const std::string& output) {
    return parseAny(output, "compiler");
}

std::vector<StaticTextReplacement> StaticAnalysisStudio::parseExportFixesYaml(
    const std::string& yaml, std::string* errorOut) {
    std::vector<StaticTextReplacement> out;
    bool inReplacements = false;
    StaticTextReplacement cur;
    bool hasCur = false;
    auto flush = [&]() {
        if (hasCur && !cur.filePath.empty()) out.push_back(cur);
        cur = StaticTextReplacement{};
        hasCur = false;
    };

    for (const auto& rawLine : splitLines(yaml)) {
        const std::string line = trimCopy(rawLine);
        if (line.empty()) continue;
        if (line == "Replacements:" || line.rfind("Replacements:", 0) == 0) {
            flush();
            inReplacements = true;
            continue;
        }
        if (!inReplacements) continue;
        if (line == "Diagnostics:" || line == "---" || line == "...") {
            if (line != "---" || hasCur) flush();
            if (line == "Diagnostics:" || line == "...") inReplacements = false;
            continue;
        }
        std::string work = line;
        if (work.rfind("- ", 0) == 0) {
            work = trimCopy(work.substr(2));
        }
        if (work.rfind("FilePath:", 0) == 0) {
            if (hasCur && cur.filePath != yamlUnquote(work.substr(9))) flush();
            cur.filePath = yamlUnquote(work.substr(9));
            hasCur = true;
            continue;
        }
        if (!hasCur) continue;
        if (work.rfind("Offset:", 0) == 0) {
            cur.offset = parseSize(yamlUnquote(work.substr(7)), 0);
        } else if (work.rfind("Length:", 0) == 0) {
            cur.length = parseSize(yamlUnquote(work.substr(7)), 0);
        } else if (work.rfind("ReplacementText:", 0) == 0) {
            cur.replacement = yamlUnquote(work.substr(16));
        } else if (work.rfind("Message:", 0) == 0 || work.rfind("DiagnosticName:", 0) == 0) {
            // Some exports interleave metadata; keep collecting replacements.
        }
    }
    flush();
    if (out.empty() && errorOut) *errorOut = "No replacements found in clang-tidy fixes YAML.";
    return out;
}

std::string StaticAnalysisStudio::applyReplacements(
    const std::string& source, const std::vector<StaticTextReplacement>& replacements,
    std::string* errorOut, std::size_t* appliedCount) {
    if (appliedCount) *appliedCount = 0;
    std::vector<StaticTextReplacement> sorted = replacements;
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        if (a.offset != b.offset) return a.offset > b.offset;
        return a.length > b.length;
    });
    std::string result = source;
    std::size_t floorOffset = source.size();
    for (const auto& r : sorted) {
        if (r.offset > source.size() || r.length > source.size() - r.offset) {
            if (errorOut) *errorOut = "Replacement range out of bounds.";
            return {};
        }
        if (r.offset + r.length > floorOffset) {
            if (errorOut) *errorOut = "Overlapping replacements detected.";
            return {};
        }
        result.replace(r.offset, r.length, r.replacement);
        floorOffset = r.offset;
    }
    if (appliedCount) *appliedCount = sorted.size();
    return result;
}

std::string StaticAnalysisStudio::buildUnifiedPreview(const std::string& original,
                                                      const std::string& modified,
                                                      const std::string& label) {
    const auto hunks = zd::diff::DiffEngine::computeLineDiff(original, modified, 2);
    std::string out;
    out += "--- a/" + label + "\n+++ b/" + label + "\n";
    for (const auto& h : hunks) {
        out += "@@ -" + std::to_string(h.oldStart) + "," + std::to_string(h.oldCount) +
               " +" + std::to_string(h.newStart) + "," + std::to_string(h.newCount) + " @@\n";
        for (const auto& l : h.lines) {
            if (l.kind == zd::diff::DiffLineKind::Added) out += "+";
            else if (l.kind == zd::diff::DiffLineKind::Removed) out += "-";
            else out += " ";
            out += l.text;
            out += "\n";
        }
    }
    if (hunks.empty()) out += "(no textual diff)\n";
    return out;
}

StaticFixPreview StaticAnalysisStudio::previewFix(
    const std::filesystem::path& filePath,
    const std::vector<StaticTextReplacement>& replacements) {
    StaticFixPreview p;
    p.filePath = genericPath(filePath);
    std::string err;
    if (!readTextFileLimited(filePath, 16u * 1024u * 1024u, p.original, &err)) {
        p.error = err;
        return p;
    }
    std::vector<StaticTextReplacement> matching;
    for (const auto& r : replacements) {
        if (sameTargetPath(r.filePath, filePath)) matching.push_back(r);
    }
    if (matching.empty()) {
        p.error = "No replacements target " + filePath.filename().string() + ".";
        return p;
    }
    std::size_t applied = 0;
    p.modified = applyReplacements(p.original, matching, &err, &applied);
    if (!err.empty()) {
        p.error = err;
        return p;
    }
    p.appliedReplacements = applied;
    p.unifiedPreview = buildUnifiedPreview(p.original, p.modified, filePath.filename().string());
    p.ok = true;
    return p;
}

std::string StaticAnalysisStudio::summarizeFindings(const std::vector<StaticFinding>& findings) {
    int errors = 0, warnings = 0, notes = 0;
    for (const auto& f : findings) {
        if (f.severity == "error") ++errors;
        else if (f.severity == "note") ++notes;
        else ++warnings;
    }
    return std::to_string(errors) + " error(s), " + std::to_string(warnings) +
           " warning(s), " + std::to_string(notes) + " note(s)";
}

StaticAnalysisReport StaticAnalysisStudio::runExternal(
    const std::string& toolLabel, const std::filesystem::path& exe,
    const std::vector<std::string>& args, const std::filesystem::path& cwd,
    unsigned long timeoutMs, zd::resolver::OperationCoordinator& coordinator,
    zd::events::EventHub* pulse) {
    StaticAnalysisReport rep;
    rep.tool = toolLabel;
    auto resolved = findTool(exe.string());
    if (!resolved) {
        rep.toolMissing = true;
        rep.error = toolLabel + " executable not found: " + exe.string() +
                    ". Install it or set its path in the Static Analysis Studio.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "STATIC_TOOL_MISSING", toolLabel + " not found", rep.error, {}, 0,
                  {"open_static_analysis", "inspect_toolchain"}, "ext.static_analysis.tool.missing." + toolLabel);
        return rep;
    }
    const auto lease = coordinator.tryAcquire("ext:static_analysis:run", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead,
                                              std::chrono::seconds(60));
    if (!lease.valid()) {
        rep.error = "Another static analysis operation is currently running.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "STATIC_ANALYSIS_BUSY", "Static analysis busy", rep.error, {}, 0,
                  {"open_static_analysis"}, "ext.static_analysis.busy");
        return rep;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    rep.commandLine = formatCommandLine(resolved->string(), args);
    const auto proc = zd::util::runProcessCapture(resolved->string(), args, cwd, timeoutMs,
                                                  4u * 1024u * 1024u);
    guard.releaseNow();

    rep.exitCode = proc.exitCode;
    rep.timedOut = proc.timedOut;
    if (!proc.started) {
        rep.error = "Failed to start " + toolLabel + ": " +
                    (proc.stderrText.empty() ? "spawn error" : proc.stderrText);
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "STATIC_TOOL_FAILED", toolLabel + " failed to start", rep.error, {}, 0,
                  {"open_static_analysis"}, "ext.static_analysis.tool.failed." + toolLabel);
        return rep;
    }
    rep.rawOutput = proc.stdoutText;
    if (!proc.stderrText.empty()) {
        if (!rep.rawOutput.empty()) rep.rawOutput += "\n";
        rep.rawOutput += proc.stderrText;
    }
    if (rep.rawOutput.size() > 256u * 1024u) rep.rawOutput.resize(256u * 1024u);

    auto findings = parseAny(proc.stderrText + "\n" + proc.stdoutText, toolLabel.c_str());
    for (auto& f : findings) f.tool = toolLabel;
    rep.findings = std::move(findings);
    for (const auto& f : rep.findings) {
        if (f.severity == "error") ++rep.errorCount;
        else if (f.severity != "note") ++rep.warningCount;
    }
    rep.ok = !proc.timedOut;
    if (proc.timedOut) {
        rep.error = toolLabel + " timed out after " + std::to_string(timeoutMs) + " ms.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "STATIC_ANALYSIS_TIMEOUT", toolLabel + " timed out", rep.error,
                  rep.findings.empty() ? std::string{} : rep.findings.front().file,
                  rep.findings.empty() ? 0 : rep.findings.front().line,
                  {"open_static_analysis"}, "ext.static_analysis.timeout." + toolLabel);
        return rep;
    }
    if (rep.findings.empty() && proc.exitCode != 0) {
        std::string tail = trimCopy(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
        if (tail.size() > 400) tail.resize(400);
        rep.error = toolLabel + " exited with code " + std::to_string(proc.exitCode) +
                    (tail.empty() ? "." : ": " + tail);
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "STATIC_TOOL_EXIT", toolLabel + " failed", rep.error, {}, 0,
                  {"open_static_analysis"}, "ext.static_analysis.exit." + toolLabel);
        return rep;
    }
    if (!rep.findings.empty()) {
        const StaticFinding* top = &rep.findings.front();
        for (const auto& f : rep.findings) {
            if (f.severity == "error") { top = &f; break; }
        }
        const auto sev = rep.errorCount > 0 ? zd::events::EventSeverity::Warning
                                            : zd::events::EventSeverity::Warning;
        emitIssue(pulse, kPulseSource, sev,
                  rep.errorCount > 0 ? "STATIC_ANALYSIS_ERRORS" : "STATIC_ANALYSIS_WARNINGS",
                  toolLabel + ": " + summarizeFindings(rep.findings),
                  top->check.empty() ? top->message : "[" + top->check + "] " + top->message,
                  top->file, top->line,
                  {"open_static_analysis", "inspect_problems"}, "ext.static_analysis.issues." + toolLabel);
    } else {
        if (pulse) {
            pulse->resolveByCodePrefix("STATIC_ANALYSIS_ERRORS");
            pulse->resolveByCodePrefix("STATIC_ANALYSIS_WARNINGS");
        }
        emitInfo(pulse, kPulseSource, "STATIC_ANALYSIS_CLEAN",
                 toolLabel + " reported no issues", {"open_static_analysis"});
    }
    return rep;
}

StaticAnalysisReport StaticAnalysisStudio::runClangTidy(
    const std::filesystem::path& file, const std::filesystem::path& buildDir,
    const std::string& checks, const std::string& clangTidyExe,
    const std::filesystem::path& cwd, unsigned long timeoutMs,
    zd::resolver::OperationCoordinator& coordinator, zd::events::EventHub* pulse) {
    std::vector<std::string> args;
    if (!buildDir.empty()) args.push_back("-p=" + buildDir.string());
    if (!checks.empty()) args.push_back("-checks=" + checks);
    args.push_back("--quiet");
    args.push_back(file.string());
    const std::string exe = clangTidyExe.empty() ? "clang-tidy" : clangTidyExe;
    return runExternal("clang-tidy", exe, args, cwd, timeoutMs, coordinator, pulse);
}

StaticAnalysisReport StaticAnalysisStudio::runCppcheck(
    const std::filesystem::path& target, const std::string& cppcheckExe,
    const std::filesystem::path& cwd, unsigned long timeoutMs,
    zd::resolver::OperationCoordinator& coordinator, zd::events::EventHub* pulse) {
    std::vector<std::string> args = {
        "--enable=warning,style,performance,portability",
        "--inline-suppr",
        "--quiet",
        "--template={file}:{line}:{column}: {severity}: {message} [{id}]",
        target.string(),
    };
    const std::string exe = cppcheckExe.empty() ? "cppcheck" : cppcheckExe;
    return runExternal("cppcheck", exe, args, cwd, timeoutMs, coordinator, pulse);
}

bool StaticAnalysisStudio::applyFixesToFile(
    const std::filesystem::path& filePath,
    const std::vector<StaticTextReplacement>& replacements,
    zd::preservation::PreservationService& preservation,
    zd::resolver::OperationCoordinator& coordinator,
    zd::events::EventHub* pulse, std::string* errorOut) {
    const auto lease = coordinator.tryAcquire("ext:static_analysis:fix", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "File is locked by another exclusive operation.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "STATIC_FIX_BUSY", "Static analysis fix blocked by lease",
                  "Another operation holds an exclusive write lease.", genericPath(filePath), 1,
                  {"open_static_analysis"}, "ext.static_analysis.fix.busy");
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    std::string original;
    std::string err;
    if (!readTextFileLimited(filePath, 16u * 1024u * 1024u, original, &err)) {
        if (errorOut) *errorOut = err;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "STATIC_FIX_READ_FAILED", "Could not read file for static analysis fix",
                  err, genericPath(filePath), 1, {"open_static_analysis"});
        return false;
    }
    std::vector<StaticTextReplacement> matching;
    for (const auto& r : replacements) {
        if (sameTargetPath(r.filePath, filePath)) matching.push_back(r);
    }
    if (matching.empty()) {
        if (errorOut) *errorOut = "No replacements target the selected file.";
        return false;
    }
    std::size_t applied = 0;
    std::string modified = applyReplacements(original, matching, &err, &applied);
    if (!err.empty()) {
        if (errorOut) *errorOut = err;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "STATIC_FIX_REPLACE_FAILED", "Static analysis fix preview failed",
                  err, genericPath(filePath), 1, {"open_static_analysis"});
        return false;
    }
    const auto saved = preservation.atomicSave(filePath, modified, "static_analysis_fix");
    guard.releaseNow();
    if (!saved.ok) {
        if (errorOut) *errorOut = saved.error;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Error,
                  "STATIC_FIX_SAVE_FAILED", "Could not apply static analysis fix",
                  saved.error, genericPath(filePath), 1, {"open_static_analysis"});
        return false;
    }
    emitInfo(pulse, kPulseSource, "STATIC_FIX_APPLIED",
             "Applied " + std::to_string(applied) + " static-analysis replacement(s) to " +
                 filePath.filename().string(),
             {"open_static_analysis"});
    return true;
}

} // namespace zd::extensions
