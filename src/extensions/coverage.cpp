// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/coverage.hpp"

#include "extensions/batch7_common.hpp"
#include "json.hpp"
#include "util/win_proc.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <regex>
#include <unordered_map>

namespace zd::extensions {

namespace {

using namespace batch7;
using json = nlohmann::json;

std::string lowerPath(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    return toLowerCopy(s);
}

bool pathMatches(const std::string& a, const std::string& b) {
    const std::string la = lowerPath(a);
    const std::string lb = lowerPath(b);
    if (la.empty() || lb.empty()) return false;
    if (la == lb) return true;
    if (la.size() < lb.size() && lb.compare(lb.size() - la.size(), la.size(), la) == 0 &&
        lb[lb.size() - la.size() - 1] == '/') return true;
    if (lb.size() < la.size() && la.compare(la.size() - lb.size(), lb.size(), lb) == 0 &&
        la[la.size() - lb.size() - 1] == '/') return true;
    return pathBaseName(la) == pathBaseName(lb);
}

void finalizeFile(FileCoverage& f) {
    f.linesTotal = static_cast<int>(f.lines.size());
    f.linesCovered = 0;
    f.branchesTotal = 0;
    f.branchesCovered = 0;
    for (const auto& l : f.lines) {
        if (l.covered) ++f.linesCovered;
        f.branchesTotal += l.branchesTotal;
        f.branchesCovered += l.branchesCovered;
    }
    f.functionsTotal = static_cast<int>(f.functions.size());
    f.functionsCovered = 0;
    for (const auto& fn : f.functions) {
        if (fn.covered || fn.hits > 0) ++f.functionsCovered;
    }
}

void finalizeReport(CoverageReport& r) {
    r.linesTotal = r.linesCovered = r.branchesTotal = r.branchesCovered = 0;
    r.functionsTotal = r.functionsCovered = 0;
    for (auto& f : r.files) {
        finalizeFile(f);
        r.linesTotal += f.linesTotal;
        r.linesCovered += f.linesCovered;
        r.branchesTotal += f.branchesTotal;
        r.branchesCovered += f.branchesCovered;
        r.functionsTotal += f.functionsTotal;
        r.functionsCovered += f.functionsCovered;
    }
}

void readLlvmSummary(const json& obj, int& linesTotal, int& linesCovered,
                     int& branchesTotal, int& branchesCovered,
                     int& functionsTotal, int& functionsCovered) {
    auto readMetric = [&](const char* key, int& total, int& covered) {
        const auto it = obj.find(key);
        if (it == obj.end() || !it->is_object()) return;
        const auto t = it->find("total");
        const auto c = it->find("covered");
        if (t != it->end() && t->is_number_integer()) total = t->get<int>();
        if (c != it->end() && c->is_number_integer()) covered = c->get<int>();
    };
    readMetric("lines", linesTotal, linesCovered);
    readMetric("branches", branchesTotal, branchesCovered);
    readMetric("functions", functionsTotal, functionsCovered);
}

} // namespace

double FileCoverage::lineRate() const {
    return linesTotal > 0 ? static_cast<double>(linesCovered) / static_cast<double>(linesTotal) : 0.0;
}

double FileCoverage::branchRate() const {
    return branchesTotal > 0 ? static_cast<double>(branchesCovered) / static_cast<double>(branchesTotal) : 0.0;
}

double CoverageReport::lineRate() const {
    return linesTotal > 0 ? static_cast<double>(linesCovered) / static_cast<double>(linesTotal) : 0.0;
}

double CoverageReport::branchRate() const {
    return branchesTotal > 0 ? static_cast<double>(branchesCovered) / static_cast<double>(branchesTotal) : 0.0;
}

double DiffCoverageResult::rate() const {
    return totalChanged > 0 ? static_cast<double>(coveredChanged) / static_cast<double>(totalChanged) : 0.0;
}

void CoverageStudio::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Coverage Runner & Diff Coverage";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"test.coverage", "workspace.read", "workspace.write", "process.spawn",
                      "diagnostics.publish", "ui.canvas"};
    m.requiresExtensions = {{"zd.test.adapters", "", true, true},
                            {"zd.build.cmake", "", true, true}};
    m.provides = {"test.coverage", "test.diff_coverage"};
    m.ownsTargets = {"coverage_panel"};
    m.priority = 61;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));
    emitInfo(pulse, kPulseSource, "COVERAGE_STUDIO_READY", "Coverage Runner loaded",
             {"open_coverage", "inspect_extensions"});
}

CoverageReport CoverageStudio::parseLcovInfo(const std::string& text) {
    CoverageReport report;
    report.format = "lcov";
    FileCoverage cur;
    bool hasRecord = false;
    std::vector<std::pair<int, std::string>> fnDefs;
    std::unordered_map<std::string, int> fnHits;

    auto commit = [&]() {
        if (!cur.path.empty()) {
            // Attach function definitions with their hit counts.
            for (const auto& [lineNo, name] : fnDefs) {
                CoverageFunction fn;
                fn.name = name;
                fn.line = lineNo;
                auto it = fnHits.find(name);
                fn.hits = (it != fnHits.end()) ? it->second : 0;
                fn.covered = fn.hits > 0;
                cur.functions.push_back(std::move(fn));
            }
            for (const auto& [name, hits] : fnHits) {
                bool present = false;
                for (const auto& fn : cur.functions) {
                    if (fn.name == name) { present = true; break; }
                }
                if (!present) cur.functions.push_back({name, 0, hits, hits > 0});
            }
            finalizeFile(cur);
            report.files.push_back(std::move(cur));
        }
        cur = FileCoverage{};
        fnDefs.clear();
        fnHits.clear();
        hasRecord = false;
    };

    for (const auto& rawLine : splitLines(text)) {
        const std::string line = trimCopy(rawLine);
        if (line.empty()) continue;
        if (line == "end_of_record") {
            commit();
            continue;
        }
        if (line.rfind("SF:", 0) == 0) {
            if (hasRecord) commit();
            cur.path = trimCopy(line.substr(3));
            hasRecord = true;
            continue;
        }
        if (!hasRecord) continue;
        if (line.rfind("DA:", 0) == 0) {
            const std::string rest = line.substr(3);
            const auto comma = rest.find(',');
            const int lineNo = parseInt(trimCopy(comma == std::string::npos ? rest : rest.substr(0, comma)), 0);
            const int hits = (comma == std::string::npos) ? 0 : parseInt(trimCopy(rest.substr(comma + 1)), 0);
            if (lineNo <= 0) continue;
            CoverageLine entry;
            entry.line = lineNo;
            entry.hits = hits;
            entry.covered = hits > 0;
            cur.lines.push_back(std::move(entry));
        } else if (line.rfind("BRDA:", 0) == 0) {
            const std::string rest = line.substr(5);
            std::vector<std::string> parts;
            std::size_t start = 0;
            while (start <= rest.size()) {
                const auto c = rest.find(',', start);
                parts.push_back(rest.substr(start, c == std::string::npos ? std::string::npos : c - start));
                if (c == std::string::npos) break;
                start = c + 1;
            }
            if (parts.size() < 4) continue;
            const int lineNo = parseInt(trimCopy(parts[0]), 0);
            const std::string taken = trimCopy(parts[3]);
            const bool branchCovered = !(taken == "-" || taken == "0" || taken.empty());
            bool found = false;
            for (auto& l : cur.lines) {
                if (l.line == lineNo) {
                    ++l.branchesTotal;
                    if (branchCovered) ++l.branchesCovered;
                    found = true;
                    break;
                }
            }
            if (!found && lineNo > 0) {
                CoverageLine entry;
                entry.line = lineNo;
                entry.branchesTotal = 1;
                entry.branchesCovered = branchCovered ? 1 : 0;
                cur.lines.push_back(std::move(entry));
            }
        } else if (line.rfind("FN:", 0) == 0) {
            const std::string rest = line.substr(3);
            const auto comma = rest.find(',');
            if (comma != std::string::npos) {
                fnDefs.push_back({parseInt(trimCopy(rest.substr(0, comma)), 0),
                                  trimCopy(rest.substr(comma + 1))});
            }
        } else if (line.rfind("FNDA:", 0) == 0) {
            const std::string rest = line.substr(5);
            const auto comma = rest.find(',');
            if (comma != std::string::npos) {
                fnHits[trimCopy(rest.substr(comma + 1))] =
                    parseInt(trimCopy(rest.substr(0, comma)), 0);
            }
        }
    }
    if (hasRecord) commit();
    report.ok = !report.files.empty();
    if (!report.ok) report.error = "LCOV input contains no SF: records.";
    else finalizeReport(report);
    return report;
}

FileCoverage CoverageStudio::parseGcovText(const std::string& gcovText, const std::string& pathHint) {
    FileCoverage f;
    f.path = pathHint;
    static const std::regex kFunc(R"(^function\s+(.+?)\s+called\s+([0-9]+))");
    static const std::regex kBranch(R"(^branch\s+[0-9]+\s+taken\s+(\S+))");
    std::size_t lastLineIdx = static_cast<std::size_t>(-1);

    for (const auto& rawLine : splitLines(gcovText)) {
        const std::string line = trimCopy(rawLine);
        if (line.empty()) continue;
        std::smatch m;
        if (std::regex_search(line, m, kFunc)) {
            CoverageFunction fn;
            fn.name = trimCopy(m[1].str());
            fn.hits = parseInt(m[2].str(), 0);
            fn.covered = fn.hits > 0;
            f.functions.push_back(std::move(fn));
            continue;
        }
        if (std::regex_search(line, m, kBranch)) {
            if (lastLineIdx != static_cast<std::size_t>(-1) && lastLineIdx < f.lines.size()) {
                const std::string taken = toLowerCopy(m[1].str());
                bool covered = false;
                if (taken != "never" && !taken.empty() && taken[0] != '0') {
                    const int pct = parseInt(taken, 1);
                    covered = pct > 0;
                }
                ++f.lines[lastLineIdx].branchesTotal;
                if (covered) ++f.lines[lastLineIdx].branchesCovered;
            }
            continue;
        }
        const auto firstColon = line.find(':');
        if (firstColon == std::string::npos) continue;
        const auto secondColon = line.find(':', firstColon + 1);
        if (secondColon == std::string::npos) continue;
        const std::string countToken = trimCopy(line.substr(0, firstColon));
        if (countToken == "-") continue;
        const int lineNo = parseInt(trimCopy(line.substr(firstColon + 1, secondColon - firstColon - 1)), 0);
        if (lineNo <= 0) continue;
        CoverageLine entry;
        entry.line = lineNo;
        entry.source = line.substr(secondColon + 1);
        if (!entry.source.empty() && entry.source.front() == ' ') entry.source.erase(0, 1);
        if (!countToken.empty() && (countToken[0] == '#' || countToken[0] == '=')) {
            entry.hits = 0;
            entry.covered = false;
        } else {
            std::string numeric;
            for (char c : countToken) {
                if (std::isdigit(static_cast<unsigned char>(c))) numeric.push_back(c);
                else break;
            }
            entry.hits = parseInt(numeric, 0);
            entry.covered = entry.hits > 0;
        }
        f.lines.push_back(std::move(entry));
        lastLineIdx = f.lines.size() - 1;
        if (f.path.empty()) {
            const auto srcPos = line.find("Source:");
            if (srcPos != std::string::npos) f.path = line.substr(srcPos + 7);
        }
    }
    finalizeFile(f);
    return f;
}

CoverageReport CoverageStudio::parseLlvmCovJson(const std::string& jsonText) {
    CoverageReport report;
    report.format = "llvm-cov-json";
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        report.error = "Invalid LLVM coverage JSON.";
        return report;
    }
    const json* filesArr = nullptr;
    if (doc.contains("data") && doc["data"].is_array() && !doc["data"].empty() &&
        doc["data"][0].is_object() && doc["data"][0].contains("files") &&
        doc["data"][0]["files"].is_array()) {
        filesArr = &doc["data"][0]["files"];
    } else if (doc.contains("files") && doc["files"].is_array()) {
        filesArr = &doc["files"];
    }
    if (!filesArr) {
        report.error = "No 'data[].files' array found in LLVM coverage JSON.";
        return report;
    }

    for (const auto& fobj : *filesArr) {
        if (!fobj.is_object()) continue;
        FileCoverage f;
        if (fobj.contains("filename") && fobj["filename"].is_string()) {
            f.path = fobj["filename"].get<std::string>();
        }
        std::map<int, int> lineHits;
        if (fobj.contains("segments") && fobj["segments"].is_array()) {
            for (const auto& seg : fobj["segments"]) {
                if (!seg.is_array() || seg.size() < 4) continue;
                if (!seg[0].is_number_integer() || !seg[2].is_number_integer() || !seg[3].is_boolean()) continue;
                if (!seg[3].get<bool>()) continue;
                const int lineNo = seg[0].get<int>();
                const int count = seg[2].get<int>();
                if (lineNo <= 0) continue;
                auto it = lineHits.find(lineNo);
                if (it == lineHits.end() || count > it->second) lineHits[lineNo] = count;
            }
        }
        for (const auto& [lineNo, hits] : lineHits) {
            CoverageLine entry;
            entry.line = lineNo;
            entry.hits = hits;
            entry.covered = hits > 0;
            f.lines.push_back(std::move(entry));
        }
        if (fobj.contains("summary") && fobj["summary"].is_object()) {
            int lt = 0, lc = 0, bt = 0, bc = 0, ft = 0, fc = 0;
            readLlvmSummary(fobj["summary"], lt, lc, bt, bc, ft, fc);
            if (lt > 0 && f.lines.empty()) {
                // Summary-only JSON: no per-line data available.
                f.linesTotal = lt;
                f.linesCovered = lc;
            }
        }
        finalizeFile(f);
        if (f.linesTotal == 0 && f.lines.empty()) {
            if (fobj.contains("summary") && fobj["summary"].is_object()) {
                int lt = 0, lc = 0, bt = 0, bc = 0, ft = 0, fc = 0;
                readLlvmSummary(fobj["summary"], lt, lc, bt, bc, ft, fc);
                f.linesTotal = lt;
                f.linesCovered = lc;
            }
        }
        report.files.push_back(std::move(f));
    }
    if (report.files.empty()) {
        report.error = "LLVM coverage JSON contains no files.";
        return report;
    }
    report.ok = true;
    // Preserve per-file summary totals when available (branch/function details).
    finalizeReport(report);
    for (std::size_t i = 0; i < report.files.size() && i < filesArr->size(); ++i) {
        const auto& fobj = (*filesArr)[i];
        if (!fobj.is_object() || !fobj.contains("summary") || !fobj["summary"].is_object()) continue;
        int lt = 0, lc = 0, bt = 0, bc = 0, ft = 0, fc = 0;
        readLlvmSummary(fobj["summary"], lt, lc, bt, bc, ft, fc);
        report.files[i].linesTotal = lt > 0 ? lt : report.files[i].linesTotal;
        report.files[i].linesCovered = lt > 0 ? lc : report.files[i].linesCovered;
        report.files[i].branchesTotal = bt;
        report.files[i].branchesCovered = bc;
        report.files[i].functionsTotal = ft;
        report.files[i].functionsCovered = fc;
    }
    report.linesTotal = report.linesCovered = report.branchesTotal = report.branchesCovered = 0;
    report.functionsTotal = report.functionsCovered = 0;
    for (const auto& f : report.files) {
        report.linesTotal += f.linesTotal;
        report.linesCovered += f.linesCovered;
        report.branchesTotal += f.branchesTotal;
        report.branchesCovered += f.branchesCovered;
        report.functionsTotal += f.functionsTotal;
        report.functionsCovered += f.functionsCovered;
    }
    return report;
}

CoverageReport CoverageStudio::parseReportText(const std::string& text, const std::string& pathHint) {
    const std::string trimmed = trimCopy(text);
    if (trimmed.empty()) {
        CoverageReport r;
        r.error = "Coverage report is empty.";
        return r;
    }
    if (trimmed.front() == '{' || trimmed.front() == '[') {
        CoverageReport r = parseLlvmCovJson(text);
        if (r.ok) return r;
    }
    if (trimmed.find("SF:") != std::string::npos &&
        (trimmed.rfind("TN:", 0) == 0 || trimmed.find("\nSF:") != std::string::npos ||
         trimmed.find("end_of_record") != std::string::npos)) {
        return parseLcovInfo(text);
    }
    if (trimmed.find("#####") != std::string::npos || trimmed.find("Source:") != std::string::npos ||
        trimmed.find("called") != std::string::npos) {
        CoverageReport r;
        r.format = "gcov";
        FileCoverage f = parseGcovText(text, pathHint);
        if (!f.path.empty()) f.path = pathHint.empty() ? f.path : pathHint;
        r.files.push_back(std::move(f));
        r.ok = !r.files.empty();
        if (!r.ok) r.error = "GCOV text contained no executable lines.";
        else finalizeReport(r);
        return r;
    }
    return parseLcovInfo(text);
}

std::vector<ChangedLine> CoverageStudio::parseChangedLinesFromDiff(const std::string& unifiedDiff) {
    std::vector<ChangedLine> out;
    static const std::regex kHunk(R"(^@@\s+-[0-9]+(?:,[0-9]+)?\s+\+([0-9]+)(?:,[0-9]+)?\s+@@)");
    std::string currentFile;
    int newLine = 0;
    bool inHunk = false;
    for (const auto& line : splitLines(unifiedDiff)) {
        if (line.rfind("diff --git ", 0) == 0) {
            inHunk = false;
            continue;
        }
        if (line.rfind("+++ ", 0) == 0) {
            std::string p = trimCopy(line.substr(4));
            if (p.rfind("b/", 0) == 0) p = p.substr(2);
            currentFile = (p == "/dev/null") ? std::string{} : p;
            inHunk = false;
            continue;
        }
        if (line.rfind("--- ", 0) == 0) continue;
        std::smatch m;
        if (std::regex_search(line, m, kHunk)) {
            newLine = parseInt(m[1].str(), 0);
            inHunk = true;
            continue;
        }
        if (!inHunk || currentFile.empty()) continue;
        if (line.rfind("+", 0) == 0 && line.rfind("+++", 0) != 0) {
            out.push_back({currentFile, newLine});
            ++newLine;
        } else if (line.rfind("-", 0) == 0 && line.rfind("---", 0) != 0) {
            // removed old line: new line counter unchanged
        } else if (!line.empty() && (line[0] == ' ' || line[0] == '\t')) {
            ++newLine;
        } else if (!line.empty() && line[0] == '\\') {
            // "\ No newline at end of file"
        } else {
            inHunk = false;
        }
    }
    return out;
}

DiffCoverageResult CoverageStudio::computeDiffCoverage(const CoverageReport& report,
                                                       const std::vector<ChangedLine>& changed) {
    DiffCoverageResult diff;
    for (const auto& cl : changed) {
        const FileCoverage* matched = nullptr;
        for (const auto& f : report.files) {
            if (pathMatches(f.path, cl.file)) { matched = &f; break; }
        }
        if (!matched) {
            ++diff.unmatchedChanged;
            continue;
        }
        const CoverageLine* line = nullptr;
        for (const auto& l : matched->lines) {
            if (l.line == cl.line) { line = &l; break; }
        }
        if (!line) {
            ++diff.unmatchedChanged;
            continue;
        }
        ++diff.totalChanged;
        if (line->covered) {
            ++diff.coveredChanged;
        } else {
            diff.uncovered.push_back(cl);
        }
    }
    return diff;
}

std::vector<std::string> CoverageStudio::uncoveredFunctions(const FileCoverage& file) {
    std::vector<std::string> out;
    for (const auto& fn : file.functions) {
        if (!fn.covered || fn.hits <= 0) out.push_back(fn.name);
    }
    return out;
}

CoverageReport CoverageStudio::loadReportFile(const std::filesystem::path& filePath,
                                              zd::resolver::OperationCoordinator& coordinator,
                                              zd::events::EventHub* pulse,
                                              int thresholdPercent) {
    CoverageReport report;
    const auto lease = coordinator.tryAcquire("ext:coverage:read", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        report.error = "Coverage report is locked by another exclusive operation.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_READ_BUSY", "Coverage report busy", report.error,
                  genericPath(filePath), 1, {"open_coverage"});
        return report;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    std::string text;
    std::string err;
    const bool readOk = readTextFileLimited(filePath, 32u * 1024u * 1024u, text, &err);
    guard.releaseNow();
    if (!readOk) {
        report.error = err;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_READ_FAILED", "Could not read coverage report", err,
                  genericPath(filePath), 1, {"open_coverage"},
                  "ext.coverage.read.failed." + genericPath(filePath));
        return report;
    }
    report = parseReportText(text, filePath.filename().string());
    if (!report.ok) {
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_PARSE_FAILED", "Could not parse coverage report",
                  report.error.empty() ? "Unrecognized coverage format." : report.error,
                  genericPath(filePath), 1, {"open_coverage"},
                  "ext.coverage.parse.failed." + genericPath(filePath));
        return report;
    }
    const double pct = report.lineRate() * 100.0;
    if (thresholdPercent > 0 && pct + 0.0001 < static_cast<double>(thresholdPercent)) {
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_BELOW_THRESHOLD", "Coverage below threshold",
                  "Line coverage " + std::to_string(static_cast<int>(pct)) + "% is below target " +
                      std::to_string(thresholdPercent) + "% (" + std::to_string(report.linesCovered) +
                      "/" + std::to_string(report.linesTotal) + " lines across " +
                      std::to_string(report.files.size()) + " file(s)).",
                  genericPath(filePath), 1, {"open_coverage"}, "ext.coverage.below_threshold");
    } else {
        if (pulse) pulse->resolveByCodePrefix("COVERAGE_BELOW_THRESHOLD");
        emitInfo(pulse, kPulseSource, "COVERAGE_LOADED",
                 "Coverage loaded: " + std::to_string(static_cast<int>(pct)) + "% lines (" +
                     std::to_string(report.files.size()) + " files)",
                 {"open_coverage"});
    }
    return report;
}

CoverageCommandResult CoverageStudio::runCoverageCommand(
    const std::filesystem::path& exe, const std::vector<std::string>& args,
    const std::filesystem::path& cwd, unsigned long timeoutMs,
    zd::resolver::OperationCoordinator& coordinator, zd::events::EventHub* pulse) {
    CoverageCommandResult res;
    const auto resolved = findTool(exe.string());
    if (!resolved) {
        res.error = "Coverage command executable not found: " + exe.string();
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_TOOL_MISSING", "Coverage command tool not found", res.error,
                  {}, 0, {"open_coverage", "inspect_toolchain"},
                  "ext.coverage.tool.missing." + exe.filename().string());
        return res;
    }
    const auto lease = coordinator.tryAcquire("ext:coverage:run", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead,
                                              std::chrono::seconds(600));
    if (!lease.valid()) {
        res.error = "Coverage command cannot start: lease unavailable.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_RUN_BUSY", "Coverage operation busy", res.error, {}, 0,
                  {"open_coverage"}, "ext.coverage.busy");
        return res;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    const auto proc = zd::util::runProcessCapture(resolved->string(), args, cwd, timeoutMs,
                                                  4u * 1024u * 1024u);
    guard.releaseNow();
    res.started = proc.started;
    res.timedOut = proc.timedOut;
    res.exitCode = proc.exitCode;
    res.output = proc.stdoutText;
    if (!proc.stderrText.empty()) {
        if (!res.output.empty()) res.output += "\n";
        res.output += proc.stderrText;
    }
    if (res.output.size() > 262144u) res.output.resize(262144u);
    if (!proc.started) {
        res.error = "Failed to spawn coverage command: " +
                    (proc.stderrText.empty() ? std::string("spawn error") : proc.stderrText);
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_RUN_FAILED", "Coverage command failed to start", res.error, {}, 0,
                  {"open_coverage"}, "ext.coverage.run.failed");
        return res;
    }
    if (proc.timedOut) {
        res.error = "Coverage command timed out after " + std::to_string(timeoutMs) + " ms.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_RUN_TIMEOUT", "Coverage command timed out", res.error, {}, 0,
                  {"open_coverage"}, "ext.coverage.run.timeout");
        return res;
    }
    res.ok = proc.exitCode == 0;
    if (!res.ok) {
        std::string tail = trimCopy(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
        if (tail.size() > 300) tail.resize(300);
        res.error = "Coverage command exited with code " + std::to_string(proc.exitCode) +
                    (tail.empty() ? "." : ": " + tail);
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_RUN_EXIT", "Coverage command failed", res.error, {}, 0,
                  {"open_coverage"}, "ext.coverage.run.exit");
        return res;
    }
    emitInfo(pulse, kPulseSource, "COVERAGE_RUN_OK", "Coverage command completed",
             {"open_coverage"});
    return res;
}

bool CoverageStudio::exportReportJson(const std::filesystem::path& outPath,
                                      const CoverageReport& report,
                                      const DiffCoverageResult* diff,
                                      zd::preservation::PreservationService& preservation,
                                      zd::resolver::OperationCoordinator& coordinator,
                                      zd::events::EventHub* pulse,
                                      std::string* errorOut) {
    const auto lease = coordinator.tryAcquire("ext:coverage:export", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Could not acquire exclusive export lease.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_EXPORT_BUSY", "Coverage export blocked by lease",
                  "Another operation holds the exclusive export lease.", {}, 0,
                  {"open_coverage"}, "ext.coverage.export.busy");
        return false;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    json files = json::array();
    for (const auto& f : report.files) {
        json lines = json::array();
        for (const auto& l : f.lines) {
            lines.push_back({{"line", l.line}, {"hits", l.hits}, {"covered", l.covered},
                             {"branchesTotal", l.branchesTotal}, {"branchesCovered", l.branchesCovered},
                             {"source", l.source}});
        }
        json fns = json::array();
        for (const auto& fn : f.functions) {
            fns.push_back({{"name", fn.name}, {"line", fn.line}, {"hits", fn.hits}, {"covered", fn.covered}});
        }
        files.push_back({{"path", f.path}, {"linesTotal", f.linesTotal}, {"linesCovered", f.linesCovered},
                         {"branchesTotal", f.branchesTotal}, {"branchesCovered", f.branchesCovered},
                         {"functionsTotal", f.functionsTotal}, {"functionsCovered", f.functionsCovered},
                         {"lines", lines}, {"functions", fns}});
    }
    json doc = {
        {"format", report.format},
        {"linesTotal", report.linesTotal},
        {"linesCovered", report.linesCovered},
        {"lineRate", report.lineRate()},
        {"branchesTotal", report.branchesTotal},
        {"branchesCovered", report.branchesCovered},
        {"functionsTotal", report.functionsTotal},
        {"functionsCovered", report.functionsCovered},
        {"files", files},
    };
    if (diff) {
        json uncovered = json::array();
        for (const auto& cl : diff->uncovered) {
            uncovered.push_back({{"file", cl.file}, {"line", cl.line}});
        }
        doc["diffCoverage"] = {
            {"totalChanged", diff->totalChanged},
            {"coveredChanged", diff->coveredChanged},
            {"unmatchedChanged", diff->unmatchedChanged},
            {"rate", diff->rate()},
            {"uncovered", uncovered},
        };
    }
    const auto saved = preservation.atomicSave(outPath, doc.dump(2) + "\n", "coverage_export");
    guard.releaseNow();
    if (!saved.ok) {
        if (errorOut) *errorOut = saved.error;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "COVERAGE_EXPORT_FAILED", "Coverage export failed", saved.error,
                  genericPath(outPath), 1, {"open_coverage"});
        return false;
    }
    emitInfo(pulse, kPulseSource, "COVERAGE_EXPORTED", "Coverage report exported",
             {"open_coverage"});
    return true;
}

} // namespace zd::extensions
