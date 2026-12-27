// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/ide_shell.hpp"

#include "extensions/batch7_common.hpp"
#include "ui/ide_shell_internal.hpp"
#include "ui/theme.hpp"
#include "workbench.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace zd::ui {

namespace {

void drawBatchHeader(const char* title, const char* hint, ImU32 color) {
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, color);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color), "%s", title);
    if (hint && hint[0]) {
        ImGui::SameLine();
        ImGui::TextDisabled("  |  %s", hint);
    }
    ImGui::Separator();
}

bool beginBatchModal(const char* title, bool* open, float w, float h) {
    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(w, h);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(
        ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f, vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f),
        ImGuiCond_Appearing);
    if (!ImGui::Begin(title, open, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return false;
    }
    return true;
}

void readOnlyBox(const char* id, const std::string& text, ImVec2 size) {
    std::vector<char> buf(text.begin(), text.end());
    buf.push_back('\0');
    ImGui::InputTextMultiline(id, buf.data(), buf.size(), size, ImGuiInputTextFlags_ReadOnly);
}

std::filesystem::path resolveUiPath(const std::filesystem::path& workspace, const char* value) {
    std::filesystem::path p(value ? value : "");
    if (p.is_relative() && !workspace.empty()) p = workspace / p;
    return p.lexically_normal();
}

std::map<std::string, std::string> parseDefinesUi(const char* text) {
    std::map<std::string, std::string> out;
    std::string s = text ? text : "";
    for (char& c : s) {
        if (c == ';' || c == ',' || c == '\t' || c == '\n' || c == '\r') c = ' ';
    }
    std::istringstream iss(s);
    std::string tok;
    while (iss >> tok) {
        if (tok.rfind("-D", 0) == 0) tok = tok.substr(2);
        if (tok.empty()) continue;
        const auto eq = tok.find('=');
        if (eq == std::string::npos) out[tok] = "";
        else out[tok.substr(0, eq)] = tok.substr(eq + 1);
    }
    return out;
}

std::string percentLabel(double rate) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f%%", rate * 100.0);
    return buf;
}

const char* const kBuildTypeNames[] = {"Debug", "Release", "RelWithDebInfo", "MinSizeRel"};
const char* const kSanitizerNames[] = {"none", "asan", "ubsan", "tsan", "asan+ubsan"};

} // namespace

// ---------------------------------------------------------------------------
// 1. Clang-Tidy / cppcheck / Clang Static Analyzer Studio (zd.cpp.static_analysis)
// ---------------------------------------------------------------------------
void IdeShell::renderStaticAnalysisModal() {
    if (!showStaticAnalysisModal_) return;
    if (!beginBatchModal("Static Analysis Studio (zd.cpp.static_analysis)", &showStaticAnalysisModal_,
                         1060.0f, 720.0f)) {
        return;
    }
    drawBatchHeader("STATIC ANALYSIS STUDIO",
                    "clang-tidy / cppcheck with file:line redirects and fix preview",
                    palette::kGold);

    const char* toolNames[] = {"clang-tidy", "cppcheck"};
    ImGui::SetNextItemWidth(150.0f);
    ImGui::Combo("Tool", &staticAnalysisToolIdx_, toolNames, 2);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-220.0f);
    ImGui::InputTextWithHint("##sa_file", "Source file (absolute or workspace-relative)...",
                             staticAnalysisFileBuf_, sizeof(staticAnalysisFileBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Run Analysis")) {
        const auto filePath = resolveUiPath(workspaceRoot_, staticAnalysisFileBuf_);
        if (staticAnalysisFileBuf_[0] == '\0') {
            staticAnalysisStatus_ = "Provide a source file to analyze.";
            pushToast(staticAnalysisStatus_, ToastKind::Warning);
        } else if (staticAnalysisToolIdx_ == 0) {
            const auto buildDir = staticAnalysisBuildDirBuf_[0] == '\0'
                                      ? std::filesystem::path{}
                                      : resolveUiPath(workspaceRoot_, staticAnalysisBuildDirBuf_);
            staticAnalysisReport_ = staticAnalysis_.runClangTidy(
                filePath, buildDir, staticAnalysisChecksBuf_, "clang-tidy",
                workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_, 60000,
                opCoordinator_, &pulse_);
            staticAnalysisStatus_ =
                staticAnalysisReport_.ok
                    ? ("clang-tidy completed: " + std::to_string(staticAnalysisReport_.errorCount) +
                       " error(s), " + std::to_string(staticAnalysisReport_.warningCount) + " warning(s).")
                    : ("clang-tidy: " + staticAnalysisReport_.error);
            pushToast(staticAnalysisStatus_, staticAnalysisReport_.ok ? ToastKind::Success : ToastKind::Warning);
        } else {
            staticAnalysisReport_ = staticAnalysis_.runCppcheck(
                filePath, "cppcheck",
                workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_, 60000,
                opCoordinator_, &pulse_);
            staticAnalysisStatus_ =
                staticAnalysisReport_.ok
                    ? ("cppcheck completed: " + std::to_string(staticAnalysisReport_.errorCount) +
                       " error(s), " + std::to_string(staticAnalysisReport_.warningCount) + " warning(s).")
                    : ("cppcheck: " + staticAnalysisReport_.error);
            pushToast(staticAnalysisStatus_, staticAnalysisReport_.ok ? ToastKind::Success : ToastKind::Warning);
        }
    }
    ImGui::SetNextItemWidth(360.0f);
    ImGui::InputTextWithHint("##sa_build", "CMake build dir for clang-tidy (-p) (optional)...",
                             staticAnalysisBuildDirBuf_, sizeof(staticAnalysisBuildDirBuf_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##sa_checks", "clang-tidy checks e.g. bugprone-*,modernize-*",
                             staticAnalysisChecksBuf_, sizeof(staticAnalysisChecksBuf_));
    if (!staticAnalysisStatus_.empty()) ImGui::TextDisabled("%s", staticAnalysisStatus_.c_str());
    ImGui::TextDisabled("Command: %s", staticAnalysisReport_.commandLine.c_str());

    if (ImGui::BeginChild("##sa_findings", ImVec2(0, 240), true)) {
        if (ImGui::BeginTable("##sa_table", 5,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupColumn("Severity", ImGuiTableColumnFlags_WidthFixed, 80);
            ImGui::TableSetupColumn("Check", ImGuiTableColumnFlags_WidthFixed, 150);
            ImGui::TableSetupColumn("Location", ImGuiTableColumnFlags_WidthFixed, 190);
            ImGui::TableSetupColumn("Message", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("##go", ImGuiTableColumnFlags_WidthFixed, 48);
            ImGui::TableHeadersRow();
            for (std::size_t i = 0; i < staticAnalysisReport_.findings.size(); ++i) {
                const auto& f = staticAnalysisReport_.findings[i];
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImVec4 col = ImVec4(0.55f, 0.85f, 0.95f, 1.0f);
                if (f.severity == "error" || f.severity == "fatal error") col = ImVec4(0.95f, 0.35f, 0.40f, 1.0f);
                else if (f.severity == "warning") col = ImVec4(0.95f, 0.78f, 0.35f, 1.0f);
                ImGui::TextColored(col, "%s", f.severity.c_str());
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(f.check.c_str());
                ImGui::TableSetColumnIndex(2);
                ImGui::Text("%s:%d:%d", f.file.c_str(), f.line, f.column);
                ImGui::TableSetColumnIndex(3);
                ImGui::TextWrapped("%s", f.message.c_str());
                ImGui::TableSetColumnIndex(4);
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::SmallButton("Go") && !f.file.empty()) {
                    std::filesystem::path p(f.file);
                    if (p.is_relative() && !workspaceRoot_.empty()) p = workspaceRoot_ / p;
                    openFileAtLocation(p, std::max(1, f.line), std::max(1, f.column));
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    if (ImGui::CollapsingHeader("Raw analyzer output")) {
        readOnlyBox("##sa_raw", staticAnalysisReport_.rawOutput, ImVec2(-1, 110));
    }

    ImGui::SeparatorText("clang-tidy --fix diff preview (export-fixes YAML)");
    ImGui::SetNextItemWidth(-170.0f);
    ImGui::InputTextWithHint("##sa_fixes", "Path to clang-tidy --export-fixes YAML file...",
                             staticAnalysisFixesPathBuf_, sizeof(staticAnalysisFixesPathBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Load Fixes")) {
        const auto p = resolveUiPath(workspaceRoot_, staticAnalysisFixesPathBuf_);
        std::string text;
        std::string err;
        if (zd::extensions::batch7::readTextFileLimited(p, 8u * 1024u * 1024u, text, &err)) {
            std::string parseErr;
            staticAnalysisFixReplacements_ =
                zd::extensions::StaticAnalysisStudio::parseExportFixesYaml(text, &parseErr);
            staticAnalysisStatus_ =
                parseErr.empty()
                    ? ("Loaded " + std::to_string(staticAnalysisFixReplacements_.size()) +
                       " replacement(s) from YAML.")
                    : ("YAML: " + parseErr);
            pushToast(staticAnalysisStatus_,
                      parseErr.empty() ? ToastKind::Success : ToastKind::Warning);
        } else {
            staticAnalysisStatus_ = err;
            pushToast("Fix YAML read failed: " + err, ToastKind::Warning);
        }
    }
    if (ImGui::Button("Preview Fix")) {
        const auto filePath = resolveUiPath(workspaceRoot_, staticAnalysisFileBuf_);
        staticAnalysisFixPreview_ = zd::extensions::StaticAnalysisStudio::previewFix(
            filePath, staticAnalysisFixReplacements_);
        staticAnalysisStatus_ =
            staticAnalysisFixPreview_.ok
                ? ("Preview ready: " + std::to_string(staticAnalysisFixPreview_.appliedReplacements) +
                   " replacement(s).")
                : ("Preview failed: " + staticAnalysisFixPreview_.error);
        pushToast(staticAnalysisStatus_,
                  staticAnalysisFixPreview_.ok ? ToastKind::Success : ToastKind::Warning);
    }
    ImGui::SameLine();
    if (ImGui::Button("Apply Fixes to File")) {
        const auto filePath = resolveUiPath(workspaceRoot_, staticAnalysisFileBuf_);
        std::string err;
        const bool ok = staticAnalysis_.applyFixesToFile(filePath, staticAnalysisFixReplacements_,
                                                         preservation_, opCoordinator_, &pulse_, &err);
        staticAnalysisStatus_ = ok ? "Fixes applied and saved atomically." : ("Apply failed: " + err);
        pushToast(staticAnalysisStatus_, ok ? ToastKind::Success : ToastKind::Warning);
    }
    if (!staticAnalysisFixPreview_.unifiedPreview.empty()) {
        readOnlyBox("##sa_fix_preview", staticAnalysisFixPreview_.unifiedPreview, ImVec2(-1, 130));
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 2. Coverage Runner & Diff Coverage (zd.test.coverage)
// ---------------------------------------------------------------------------
void IdeShell::renderCoverageModal() {
    if (!showCoverageModal_) return;
    if (!beginBatchModal("Coverage Runner & Diff Coverage (zd.test.coverage)", &showCoverageModal_,
                         1080.0f, 740.0f)) {
        return;
    }
    drawBatchHeader("COVERAGE RUNNER & DIFF COVERAGE",
                    "lcov / gcov / llvm-cov JSON with line heatmaps and diff coverage",
                    palette::kEmerald);

    ImGui::SetNextItemWidth(-190.0f);
    ImGui::InputTextWithHint("##cov_path", "Coverage report path (.info, .lcov, .gcov, llvm-cov JSON)...",
                             coverageReportPathBuf_, sizeof(coverageReportPathBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Load Report")) {
        const auto p = resolveUiPath(workspaceRoot_, coverageReportPathBuf_);
        coverageReport_ = coverageStudio_.loadReportFile(p, opCoordinator_, &pulse_, coverageThreshold_);
        coverageStatus_ =
            coverageReport_.ok
                ? ("Loaded " + coverageReport_.format + ": " + percentLabel(coverageReport_.lineRate()) +
                   " lines, " + percentLabel(coverageReport_.branchRate()) + " branches.")
                : ("Load failed: " + coverageReport_.error);
        pushToast(coverageStatus_, coverageReport_.ok ? ToastKind::Success : ToastKind::Warning);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110.0f);
    ImGui::InputInt("Min %", &coverageThreshold_);
    if (coverageThreshold_ < 0) coverageThreshold_ = 0;

    if (coverageReport_.ok) {
        std::ostringstream summary;
        summary << "Lines " << coverageReport_.linesCovered << "/" << coverageReport_.linesTotal
                << " (" << percentLabel(coverageReport_.lineRate()) << ")   Branches "
                << coverageReport_.branchesCovered << "/" << coverageReport_.branchesTotal << " ("
                << percentLabel(coverageReport_.branchRate()) << ")   Functions "
                << coverageReport_.functionsCovered << "/" << coverageReport_.functionsTotal
                << "   Files " << coverageReport_.files.size();
        ImGui::TextColored(ImVec4(0.55f, 0.90f, 0.65f, 1.0f), "%s", summary.str().c_str());
    }
    if (!coverageStatus_.empty()) ImGui::TextDisabled("%s", coverageStatus_.c_str());

    // Diff coverage
    ImGui::SeparatorText("Diff Coverage (unified diff added lines)");
    ImGui::SetNextItemWidth(-190.0f);
    ImGui::InputTextWithHint("##cov_diff", "Unified diff file path (git diff -U0 output)...",
                             coverageDiffPathBuf_, sizeof(coverageDiffPathBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Compute Diff Coverage")) {
        const auto p = resolveUiPath(workspaceRoot_, coverageDiffPathBuf_);
        std::string diffText;
        std::string err;
        if (coverageReport_.ok && zd::extensions::batch7::readTextFileLimited(p, 16u * 1024u * 1024u, diffText, &err)) {
            const auto changed = zd::extensions::CoverageStudio::parseChangedLinesFromDiff(diffText);
            coverageDiffResult_ = zd::extensions::CoverageStudio::computeDiffCoverage(coverageReport_, changed);
            coverageStatus_ =
                "Diff coverage: " + percentLabel(coverageDiffResult_.rate()) + " (" +
                std::to_string(coverageDiffResult_.coveredChanged) + "/" +
                std::to_string(coverageDiffResult_.totalChanged) + " changed executable lines; " +
                std::to_string(coverageDiffResult_.unmatchedChanged) + " unmatched).";
            pushToast(coverageStatus_, ToastKind::Info);
            if (!coverageExportPathBuf_[0]) {
                const auto def = (workspaceRoot_.empty() ? std::filesystem::path(".")
                                                         : workspaceRoot_ / ".zerodeaths") /
                                 "coverage-normalized.json";
                std::snprintf(coverageExportPathBuf_, sizeof(coverageExportPathBuf_), "%s",
                              def.generic_string().c_str());
            }
        } else {
            coverageStatus_ = coverageReport_.ok ? ("Diff read failed: " + err)
                                                 : "Load a coverage report before computing diff coverage.";
            pushToast(coverageStatus_, ToastKind::Warning);
        }
    }
    if (coverageDiffResult_.totalChanged > 0 || coverageDiffResult_.unmatchedChanged > 0) {
        ImGui::Text("Changed executable lines covered: %d / %d (rate %s)", coverageDiffResult_.coveredChanged,
                    coverageDiffResult_.totalChanged, percentLabel(coverageDiffResult_.rate()).c_str());
        for (const auto& u : coverageDiffResult_.uncovered) {
            ImGui::Bullet();
            ImGui::SameLine();
            ImGui::TextDisabled("uncovered: %s:%d", u.file.c_str(), u.line);
        }
    }

    // Heatmap
    ImGui::SeparatorText("Line & Branch Heatmap");
    if (ImGui::BeginChild("##cov_files", ImVec2(0, 230), true)) {
        int fileShown = 0;
        for (const auto& f : coverageReport_.files) {
            if (++fileShown > 300) {
                ImGui::TextDisabled("... %zu more file(s)", coverageReport_.files.size() - 299);
                break;
            }
            ImGui::PushID(f.path.c_str());
            std::string label = f.path + "  [" + percentLabel(f.lineRate()) + " lines / " +
                                percentLabel(f.branchRate()) + " branches]";
            if (ImGui::TreeNode(label.c_str())) {
                int linesShown = 0;
                for (const auto& l : f.lines) {
                    if (++linesShown > 400) {
                        ImGui::TextDisabled("... %zu more line(s)", f.lines.size() - 399);
                        break;
                    }
                    ImU32 col = palette::kCrimson;
                    if (l.covered) {
                        col = (l.branchesTotal > 0 && l.branchesCovered < l.branchesTotal)
                                  ? palette::kGold
                                  : palette::kEmerald;
                    }
                    std::string row = "L" + std::to_string(l.line) + "  hits=" +
                                      std::to_string(l.hits) + "  " + l.source;
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
                    if (ImGui::Selectable(row.c_str())) {
                        std::filesystem::path p(f.path);
                        if (p.is_relative() && !workspaceRoot_.empty()) p = workspaceRoot_ / p;
                        openFileAtLocation(p, std::max(1, l.line), 1);
                    }
                    ImGui::PopStyleColor();
                }
                if (!f.functions.empty()) {
                    ImGui::Separator();
                    int fnShown = 0;
                    for (const auto& fn : f.functions) {
                        if (!fn.covered) {
                            ImGui::TextColored(ImVec4(0.95f, 0.40f, 0.45f, 1.0f),
                                               "uncovered function: %s (line %d)", fn.name.c_str(), fn.line);
                            if (++fnShown >= 40) break;
                        }
                    }
                    if (fnShown == 0) ImGui::TextDisabled("All recorded functions covered.");
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (coverageReport_.files.empty()) ImGui::TextDisabled("No files in loaded report.");
    }
    ImGui::EndChild();

    // Runner & export
    ImGui::SeparatorText("Run Coverage Tool & Export");
    ImGui::SetNextItemWidth(190.0f);
    ImGui::InputTextWithHint("##cov_exe", "Executable (e.g. gcovr, llvm-cov)...", coverageRunExeBuf_,
                             sizeof(coverageRunExeBuf_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-190.0f);
    ImGui::InputTextWithHint("##cov_args", "Arguments (quote paths with spaces)", coverageRunArgsBuf_,
                             sizeof(coverageRunArgsBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Run Tool")) {
        std::filesystem::path exe(coverageRunExeBuf_);
        if (exe.is_relative() && !workspaceRoot_.empty()) {
            const auto candidate = workspaceRoot_ / exe;
            std::error_code ec;
            if (std::filesystem::is_regular_file(candidate, ec)) exe = candidate;
        }
        const auto args = zd::extensions::batch7::tokenizeCommandLine(coverageRunArgsBuf_);
        const auto run = coverageStudio_.runCoverageCommand(
            exe, args, workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_,
            300000, opCoordinator_, &pulse_);
        coverageStatus_ = run.ok ? ("Tool completed; output " + std::to_string(run.output.size()) + " bytes.")
                                 : ("Tool failed: " + run.error);
        pushToast(coverageStatus_, run.ok ? ToastKind::Success : ToastKind::Warning);
    }
    ImGui::SetNextItemWidth(-140.0f);
    ImGui::InputTextWithHint("##cov_export", "Export normalized JSON path...", coverageExportPathBuf_,
                             sizeof(coverageExportPathBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Export JSON")) {
        const auto outPath = resolveUiPath(workspaceRoot_, coverageExportPathBuf_);
        std::string err;
        const bool ok = coverageStudio_.exportReportJson(
            outPath, coverageReport_,
            (coverageDiffResult_.totalChanged > 0 ? &coverageDiffResult_ : nullptr), preservation_,
            opCoordinator_, &pulse_, &err);
        coverageStatus_ = ok ? ("Exported " + outPath.generic_string()) : ("Export failed: " + err);
        pushToast(coverageStatus_, ok ? ToastKind::Success : ToastKind::Warning);
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 3. ABI & Public API Compatibility Checker (zd.cpp.abi_guard)
// ---------------------------------------------------------------------------
void IdeShell::renderAbiGuardModal() {
    if (!showAbiGuardModal_) return;
    if (!beginBatchModal("ABI & Public API Compatibility Checker (zd.cpp.abi_guard)",
                         &showAbiGuardModal_, 1060.0f, 700.0f)) {
        return;
    }
    drawBatchHeader("ABI & PUBLIC API COMPATIBILITY CHECKER",
                    "exported symbol diff, struct layout, saved baseline JSON", palette::kCyan);

    ImGui::SetNextItemWidth(-170.0f);
    ImGui::InputTextWithHint("##abi_header", "Public header file path...", abiHeaderPathBuf_,
                             sizeof(abiHeaderPathBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Capture Current")) {
        if (abiHeaderPathBuf_[0] == '\0') {
            abiStatus_ = "Provide a public header file to capture.";
            pushToast(abiStatus_, ToastKind::Warning);
        } else {
            const auto header = resolveUiPath(workspaceRoot_, abiHeaderPathBuf_);
            std::string dump;
            std::string dumpErr;
            if (abiSymbolDumpPathBuf_[0] != '\0') {
                zd::extensions::batch7::readTextFileLimited(
                    resolveUiPath(workspaceRoot_, abiSymbolDumpPathBuf_), 8u * 1024u * 1024u, dump,
                    &dumpErr);
            }
            std::error_code ec;
            if (!std::filesystem::is_regular_file(header, ec)) {
                abiStatus_ = "Header not found: " + header.generic_string();
                pushToast(abiStatus_, ToastKind::Warning);
            } else {
                abiCurrent_ = zd::extensions::AbiGuard::capture({header}, dump, header.filename().string());
                abiStatus_ = "Captured " + std::to_string(abiCurrent_.symbols.size()) + " symbol(s), " +
                             std::to_string(abiCurrent_.structs.size()) + " struct(s)" +
                             (dumpErr.empty() ? "." : " (" + dumpErr + ")");
                pushToast(abiStatus_, ToastKind::Success);
            }
        }
    }
    ImGui::SetNextItemWidth(-170.0f);
    ImGui::InputTextWithHint("##abi_dump", "Symbol dump file (nm / dumpbin / objdump output, optional)...",
                             abiSymbolDumpPathBuf_, sizeof(abiSymbolDumpPathBuf_));
    ImGui::SameLine();
    ImGui::TextDisabled("Symbols: %zu", abiCurrent_.symbols.size());

    ImGui::SetNextItemWidth(-300.0f);
    ImGui::InputTextWithHint("##abi_baseline", "Baseline JSON path...", abiBaselinePathBuf_,
                             sizeof(abiBaselinePathBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Save Baseline")) {
        const auto p = resolveUiPath(workspaceRoot_, abiBaselinePathBuf_);
        std::string err;
        const bool ok = abiGuard_.saveBaseline(p, abiCurrent_, preservation_, opCoordinator_, &pulse_, &err);
        abiStatus_ = ok ? ("Saved baseline: " + p.generic_string()) : ("Save baseline failed: " + err);
        pushToast(abiStatus_, ok ? ToastKind::Success : ToastKind::Warning);
    }
    ImGui::SameLine();
    if (ImGui::Button("Load Baseline")) {
        const auto p = resolveUiPath(workspaceRoot_, abiBaselinePathBuf_);
        std::string err;
        const bool ok = abiGuard_.loadBaseline(p, abiBaseline_, opCoordinator_, &pulse_, &err);
        abiStatus_ = ok ? ("Loaded baseline: " + abiBaseline_.label) : ("Load baseline failed: " + err);
        pushToast(abiStatus_, ok ? ToastKind::Success : ToastKind::Warning);
    }
    ImGui::SameLine();
    if (ImGui::Button("Compare")) {
        if (!abiBaseline_.ok || !abiCurrent_.ok) {
            abiStatus_ = "Capture current ABI and load a baseline before comparing.";
            pushToast(abiStatus_, ToastKind::Warning);
        } else {
            abiComparison_ = abiGuard_.compareAndNotify(abiBaseline_, abiCurrent_, &pulse_);
            abiStatus_ = "Comparison: " + std::to_string(abiComparison_.breaking) + " breaking, " +
                         std::to_string(abiComparison_.warnings) + " warning(s), " +
                         std::to_string(abiComparison_.info) + " info.";
            pushToast(abiStatus_, abiComparison_.breaking > 0 ? ToastKind::Warning : ToastKind::Success);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Export Report")) {
        const auto reportPath = (workspaceRoot_.empty() ? std::filesystem::path(".")
                                                       : workspaceRoot_ / ".zerodeaths") /
                                "abi_report.md";
        std::string err;
        const bool ok = abiGuard_.exportReport(reportPath, abiComparison_, abiBaseline_.label,
                                               abiCurrent_.label, preservation_, opCoordinator_, &pulse_,
                                               &err);
        abiStatus_ = ok ? ("Exported " + reportPath.generic_string()) : ("Export failed: " + err);
        pushToast(abiStatus_, ok ? ToastKind::Success : ToastKind::Warning);
    }
    if (!abiStatus_.empty()) ImGui::TextDisabled("%s", abiStatus_.c_str());

    std::ostringstream totals;
    totals << "Baseline: " << (abiBaseline_.ok ? abiBaseline_.label : "(not loaded)")
           << "   Current: " << (abiCurrent_.ok ? abiCurrent_.label : "(not captured)")
           << "   Breaking: " << abiComparison_.breaking << "   Warnings: " << abiComparison_.warnings
           << "   Info: " << abiComparison_.info;
    ImGui::TextUnformatted(totals.str().c_str());

    if (ImGui::BeginChild("##abi_findings", ImVec2(0, -1), true)) {
        if (ImGui::BeginTable("##abi_table", 5,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupColumn("Severity", ImGuiTableColumnFlags_WidthFixed, 90);
            ImGui::TableSetupColumn("Category", ImGuiTableColumnFlags_WidthFixed, 140);
            ImGui::TableSetupColumn("Subject", ImGuiTableColumnFlags_WidthFixed, 180);
            ImGui::TableSetupColumn("Detail", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("##go", ImGuiTableColumnFlags_WidthFixed, 48);
            ImGui::TableHeadersRow();
            for (std::size_t i = 0; i < abiComparison_.findings.size(); ++i) {
                const auto& f = abiComparison_.findings[i];
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImVec4 col(0.55f, 0.85f, 0.95f, 1.0f);
                if (f.severity == zd::extensions::AbiSeverity::Breaking)
                    col = ImVec4(0.95f, 0.32f, 0.38f, 1.0f);
                else if (f.severity == zd::extensions::AbiSeverity::Warning)
                    col = ImVec4(0.95f, 0.78f, 0.35f, 1.0f);
                ImGui::TextColored(col, "%s", zd::extensions::AbiGuard::severityLabel(f.severity));
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(f.category.c_str());
                ImGui::TableSetColumnIndex(2);
                ImGui::TextWrapped("%s", f.subject.c_str());
                ImGui::TableSetColumnIndex(3);
                ImGui::TextWrapped("%s", f.detail.c_str());
                ImGui::TableSetColumnIndex(4);
                if (!f.resourceFile.empty()) {
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::SmallButton("Go")) {
                        openFileAtLocation(resolveUiPath(workspaceRoot_, f.resourceFile.c_str()),
                                           std::max(1, f.resourceLine), 1);
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }
        if (abiComparison_.findings.empty()) {
            ImGui::TextDisabled("No ABI differences recorded yet. Capture current, load baseline, then Compare.");
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 4. Preprocessor & Macro Expansion Explorer (zd.cpp.preprocessor)
// ---------------------------------------------------------------------------
void IdeShell::renderPreprocessorModal() {
    if (!showPreprocessorModal_) return;
    if (!beginBatchModal("Preprocessor & Macro Expansion Explorer (zd.cpp.preprocessor)",
                         &showPreprocessorModal_, 1080.0f, 720.0f)) {
        return;
    }
    drawBatchHeader("PREPROCESSOR & MACRO EXPANSION EXPLORER",
                    "macros, active #ifdef config, macro traces and compiler -E output",
                    palette::kGold);

    ImGui::SetNextItemWidth(-230.0f);
    ImGui::InputTextWithHint("##pp_file", "Source file path...", preprocessorFileBuf_,
                             sizeof(preprocessorFileBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Analyze Source")) {
        if (preprocessorFileBuf_[0] == '\0') {
            preprocessorStatus_ = "Provide a source file.";
            pushToast(preprocessorStatus_, ToastKind::Warning);
        } else {
            const auto p = resolveUiPath(workspaceRoot_, preprocessorFileBuf_);
            const auto defines = parseDefinesUi(preprocessorDefinesBuf_);
            preprocessorAnalysis_ = preprocessor_.analyzeFile(p, defines, opCoordinator_, &pulse_);
            std::string src;
            std::string err;
            if (zd::extensions::batch7::readTextFileLimited(p, 16u * 1024u * 1024u, src, &err)) {
                preprocessorExpanded_ =
                    zd::extensions::PreprocessorExplorer::expandMacros(src, defines, true, 16);
                preprocessorTrace_ =
                    zd::extensions::PreprocessorExplorer::traceExpansions(src, defines);
                preprocessorStatus_ = "Analyzed: " + std::to_string(preprocessorAnalysis_.macros.size()) +
                                      " macro(s), " + std::to_string(preprocessorAnalysis_.conditionals.size()) +
                                      " conditional(s), " + std::to_string(preprocessorAnalysis_.warnings.size()) +
                                      " warning(s).";
                pushToast(preprocessorStatus_, preprocessorAnalysis_.warnings.empty()
                                                    ? ToastKind::Success
                                                    : ToastKind::Warning);
            } else {
                preprocessorStatus_ = err;
                pushToast(preprocessorStatus_, ToastKind::Warning);
            }
        }
    }
    ImGui::SetNextItemWidth(180.0f);
    ImGui::InputTextWithHint("##pp_compiler", "Compiler.exe", preprocessorCompilerBuf_,
                             sizeof(preprocessorCompilerBuf_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-430.0f);
    ImGui::InputTextWithHint("##pp_defs", "Defines e.g. NDEBUG=1;UNICODE", preprocessorDefinesBuf_,
                             sizeof(preprocessorDefinesBuf_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-140.0f);
    ImGui::InputTextWithHint("##pp_args", "Extra compiler args", preprocessorExtraArgsBuf_,
                             sizeof(preprocessorExtraArgsBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Run -E")) {
        const auto p = resolveUiPath(workspaceRoot_, preprocessorFileBuf_);
        const auto extra = zd::extensions::batch7::tokenizeCommandLine(preprocessorExtraArgsBuf_);
        preprocessorRun_ = preprocessor_.runCompilerPreprocess(
            p, preprocessorCompilerBuf_, extra,
            workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_, 30000,
            opCoordinator_, &pulse_);
        preprocessorStatus_ =
            preprocessorRun_.ok
                ? ("Preprocessor output captured (" + std::to_string(preprocessorRun_.output.size()) + " bytes).")
                : ("Preprocessor failed: " + preprocessorRun_.error);
        pushToast(preprocessorStatus_, preprocessorRun_.ok ? ToastKind::Success : ToastKind::Warning);
    }
    if (!preprocessorStatus_.empty()) ImGui::TextDisabled("%s", preprocessorStatus_.c_str());

    if (ImGui::BeginTabBar("##pp_tabs")) {
        if (ImGui::BeginTabItem("Macros")) {
            if (ImGui::BeginTable("##pp_macros", 5,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 170);
                ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, 80);
                ImGui::TableSetupColumn("Params", ImGuiTableColumnFlags_WidthFixed, 120);
                ImGui::TableSetupColumn("Body", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Line / Active", ImGuiTableColumnFlags_WidthFixed, 120);
                ImGui::TableHeadersRow();
                for (const auto& m : preprocessorAnalysis_.macros) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(m.name.c_str());
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(m.functionLike ? "function" : "object");
                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextUnformatted(m.params.c_str());
                    ImGui::TableSetColumnIndex(3);
                    ImGui::TextWrapped("%s", m.body.c_str());
                    ImGui::TableSetColumnIndex(4);
                    ImGui::Text("%d  %s", m.line, m.active ? "active" : "inactive");
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Conditionals")) {
            if (ImGui::BeginTable("##pp_conds", 4,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Line", ImGuiTableColumnFlags_WidthFixed, 70);
                ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, 90);
                ImGui::TableSetupColumn("Expression", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Active", ImGuiTableColumnFlags_WidthFixed, 70);
                ImGui::TableHeadersRow();
                for (const auto& c : preprocessorAnalysis_.conditionals) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::Text("%d", c.line);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(c.kind.c_str());
                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextWrapped("%s", c.expression.c_str());
                    ImGui::TableSetColumnIndex(3);
                    ImVec4 col = c.active ? ImVec4(0.55f, 0.90f, 0.65f, 1.0f)
                                          : ImVec4(0.70f, 0.70f, 0.70f, 1.0f);
                    ImGui::TextColored(col, "%s", c.active ? "active" : "inactive");
                }
                ImGui::EndTable();
            }
            for (const auto& w : preprocessorAnalysis_.warnings) {
                ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "warning: %s", w.c_str());
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Expanded")) {
            readOnlyBox("##pp_expanded", preprocessorExpanded_, ImVec2(-1, -1));
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Trace")) {
            if (ImGui::BeginChild("##pp_trace", ImVec2(0, -1), true)) {
                for (const auto& t : preprocessorTrace_) ImGui::TextUnformatted(t.c_str());
                if (preprocessorTrace_.empty())
                    ImGui::TextDisabled("Run Analyze Source to record macro expansion traces.");
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Compiler -E Output")) {
            readOnlyBox("##pp_out", preprocessorRun_.output, ImVec2(-1, -1));
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 5. LibFuzzer/AFL Harness & Corpus Manager (zd.cpp.fuzz_lab)
// ---------------------------------------------------------------------------
void IdeShell::renderFuzzLabModal() {
    if (!showFuzzModal_) return;
    if (!beginBatchModal("LibFuzzer / AFL Harness & Corpus Manager (zd.cpp.fuzz_lab)",
                         &showFuzzModal_, 1100.0f, 760.0f)) {
        return;
    }
    drawBatchHeader("LIBFUZZER / AFL HARNESS & CORPUS MANAGER",
                    "scaffold targets, inspect/import corpora, run and dedupe crashes",
                    palette::kCrimson);

    const char* engines[] = {"libfuzzer", "afl", "standalone"};
    ImGui::SetNextItemWidth(140.0f);
    ImGui::Combo("Engine", &fuzzEngineIdx_, engines, 3);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    ImGui::InputInt("Max sec", &fuzzMaxTime_);
    if (fuzzMaxTime_ < 1) fuzzMaxTime_ = 1;
    ImGui::SameLine();
    if (ImGui::Button("Discover Targets")) {
        fuzzTargets_ = zd::extensions::FuzzLab::discoverTargets(workspaceRoot_);
        fuzzStatus_ = "Discovered " + std::to_string(fuzzTargets_.size()) + " fuzz target source(s).";
        pushToast(fuzzStatus_, ToastKind::Info);
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel Active Leases")) {
        zd::extensions::FuzzLab::cancelActiveRun(opCoordinator_, &pulse_);
        fuzzStatus_ = "Cancelled Fuzz Lab leases.";
    }

    ImGui::SetNextItemWidth(-260.0f);
    ImGui::InputTextWithHint("##fz_exe", "Target executable (libfuzzer binary or afl-fuzz)...",
                             fuzzTargetExeBuf_, sizeof(fuzzTargetExeBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Run Target")) {
        zd::extensions::FuzzRunConfig cfg;
        cfg.engine = engines[std::clamp(fuzzEngineIdx_, 0, 2)];
        cfg.targetExe = fuzzTargetExeBuf_;
        cfg.targetBinary = fuzzTargetBinaryBuf_;
        cfg.extraArgs = zd::extensions::batch7::tokenizeCommandLine(fuzzExtraArgsBuf_);
        cfg.corpusDir = fuzzCorpusDirBuf_;
        cfg.artifactDir = fuzzArtifactDirBuf_;
        cfg.maxTotalTimeSec = fuzzMaxTime_;
        const unsigned long timeoutMs =
            static_cast<unsigned long>(std::max(60, fuzzMaxTime_ + 30) * 1000);
        fuzzRunResult_ = fuzzLab_.runTarget(
            cfg, workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_,
            timeoutMs, opCoordinator_, &pulse_);
        fuzzCrashes_ = fuzzRunResult_.crashes;
        fuzzStatus_ = fuzzRunResult_.ok
                          ? ("Fuzz run completed; " + std::to_string(fuzzCrashes_.size()) +
                             " deduped crash artifact(s).")
                          : ("Fuzz run failed: " + fuzzRunResult_.error);
        pushToast(fuzzStatus_, fuzzRunResult_.ok ? ToastKind::Success : ToastKind::Warning);
    }
    if (fuzzEngineIdx_ == 1) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##fz_bin", "Instrumented target binary for afl-fuzz (`-- <binary>`)...",
                                 fuzzTargetBinaryBuf_, sizeof(fuzzTargetBinaryBuf_));
    }
    ImGui::SetNextItemWidth(-260.0f);
    ImGui::InputTextWithHint("##fz_corpus", "Corpus dir (blank -> <workspace>/corpus)", fuzzCorpusDirBuf_,
                             sizeof(fuzzCorpusDirBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Inspect Corpus")) {
        const auto corpusDir = fuzzCorpusDirBuf_[0] != '\0'
                                   ? resolveUiPath(workspaceRoot_, fuzzCorpusDirBuf_)
                                   : (workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_) / "corpus";
        fuzzCorpusStats_ = zd::extensions::FuzzLab::inspectCorpus(corpusDir);
        const auto artifactDir = fuzzArtifactDirBuf_[0] != '\0'
                                     ? resolveUiPath(workspaceRoot_, fuzzArtifactDirBuf_)
                                     : (workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_) / "fuzz_artifacts";
        fuzzCrashes_ = zd::extensions::FuzzLab::collectCrashArtifacts(artifactDir);
        fuzzStatus_ = "Corpus: " + std::to_string(fuzzCorpusStats_.files) + " file(s), " +
                      std::to_string(fuzzCorpusStats_.totalBytes) + " byte(s); " +
                      std::to_string(fuzzCrashes_.size()) + " deduped crash artifact(s).";
        pushToast(fuzzStatus_, ToastKind::Info);
    }
    ImGui::SetNextItemWidth(-260.0f);
    ImGui::InputTextWithHint("##fz_artifacts", "Artifact dir (blank -> <workspace>/fuzz_artifacts)",
                             fuzzArtifactDirBuf_, sizeof(fuzzArtifactDirBuf_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##fz_extra", "Extra target args", fuzzExtraArgsBuf_,
                             sizeof(fuzzExtraArgsBuf_));

    ImGui::SeparatorText("Scaffold Harness & Import Corpus");
    ImGui::SetNextItemWidth(160.0f);
    ImGui::InputTextWithHint("##fz_sname", "Target name", fuzzScaffoldNameBuf_,
                             sizeof(fuzzScaffoldNameBuf_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(260.0f);
    ImGui::InputTextWithHint("##fz_ssig", "Entry signature (comment hint)", fuzzScaffoldSigBuf_,
                             sizeof(fuzzScaffoldSigBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Scaffold Harness")) {
        std::string err;
        const bool ok = fuzzLab_.scaffoldTarget(
            workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_,
            fuzzScaffoldNameBuf_, fuzzScaffoldSigBuf_, engines[std::clamp(fuzzEngineIdx_, 0, 2)],
            preservation_, opCoordinator_, &pulse_, &err);
        fuzzStatus_ = ok ? ("Scaffolded " + std::string(fuzzScaffoldNameBuf_) + "_fuzz.cpp")
                         : ("Scaffold failed: " + err);
        pushToast(fuzzStatus_, ok ? ToastKind::Success : ToastKind::Warning);
    }
    ImGui::SetNextItemWidth(-190.0f);
    ImGui::InputTextWithHint("##fz_import", "Seed corpus source directory to import...",
                             fuzzImportSourceBuf_, sizeof(fuzzImportSourceBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Import Seeds")) {
        const auto dest = fuzzCorpusDirBuf_[0] != '\0'
                              ? resolveUiPath(workspaceRoot_, fuzzCorpusDirBuf_)
                              : (workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_) / "corpus";
        int imported = 0;
        std::string err;
        const bool ok = fuzzLab_.importCorpus(resolveUiPath(workspaceRoot_, fuzzImportSourceBuf_), dest,
                                              preservation_, opCoordinator_, &pulse_, &imported, &err);
        fuzzStatus_ = ok ? ("Imported " + std::to_string(imported) + " seed file(s).")
                         : ("Import failed: " + err);
        pushToast(fuzzStatus_, ok ? ToastKind::Success : ToastKind::Warning);
    }
    if (!fuzzStatus_.empty()) ImGui::TextDisabled("%s", fuzzStatus_.c_str());

    if (ImGui::BeginTabBar("##fz_tabs")) {
        if (ImGui::BeginTabItem("Targets")) {
            if (ImGui::BeginTable("##fz_targets", 4,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 150);
                ImGui::TableSetupColumn("Engine", ImGuiTableColumnFlags_WidthFixed, 90);
                ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Corpus", ImGuiTableColumnFlags_WidthFixed, 48);
                ImGui::TableHeadersRow();
                for (std::size_t i = 0; i < fuzzTargets_.size(); ++i) {
                    const auto& t = fuzzTargets_[i];
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(t.name.c_str());
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(t.engine.c_str());
                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextWrapped("%s", t.path.c_str());
                    ImGui::TableSetColumnIndex(3);
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::SmallButton("Open")) openFileAtLocation(t.path, 1, 1);
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            if (fuzzTargets_.empty())
                ImGui::TextDisabled("Click Discover Targets to scan the workspace for fuzz harnesses.");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Corpus")) {
            ImGui::Text("Files: %d   Total bytes: %d", fuzzCorpusStats_.files, fuzzCorpusStats_.totalBytes);
            if (ImGui::BeginTable("##fz_corpus_tbl", 2,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Seed", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Bytes", ImGuiTableColumnFlags_WidthFixed, 90);
                ImGui::TableHeadersRow();
                int shown = 0;
                for (const auto& e : fuzzCorpusStats_.entries) {
                    if (++shown > 300) break;
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(e.first.c_str());
                    ImGui::TableSetColumnIndex(1);
                    ImGui::Text("%zu", e.second);
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Crashes")) {
            if (ImGui::BeginTable("##fz_crashes", 4,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Signal", ImGuiTableColumnFlags_WidthFixed, 80);
                ImGui::TableSetupColumn("Hash", ImGuiTableColumnFlags_WidthFixed, 120);
                ImGui::TableSetupColumn("Summary", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("##open", ImGuiTableColumnFlags_WidthFixed, 48);
                ImGui::TableHeadersRow();
                for (std::size_t i = 0; i < fuzzCrashes_.size(); ++i) {
                    const auto& c = fuzzCrashes_[i];
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(ImVec4(0.95f, 0.38f, 0.42f, 1.0f), "%s", c.signal.c_str());
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(c.hash.substr(0, 12).c_str());
                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextWrapped("%s", c.stackSummary.c_str());
                    ImGui::TableSetColumnIndex(3);
                    std::error_code ec;
                    if (!c.artifactPath.empty() &&
                        std::filesystem::is_regular_file(c.artifactPath, ec)) {
                        ImGui::PushID(static_cast<int>(i));
                        if (ImGui::SmallButton("Open")) openFileAtLocation(c.artifactPath, 1, 1);
                        ImGui::PopID();
                    }
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Output")) {
            readOnlyBox("##fz_out", fuzzRunResult_.output, ImVec2(-1, -1));
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 6. Three-Way Merge Conflict Center (zd.ui.merge_resolver)
// ---------------------------------------------------------------------------
void IdeShell::renderMergeResolverModal() {
    if (!showMergeModal_) return;
    if (!beginBatchModal("Three-Way Merge Conflict Center (zd.ui.merge_resolver)", &showMergeModal_,
                         1100.0f, 760.0f)) {
        return;
    }
    drawBatchHeader("THREE-WAY MERGE CONFLICT CENTER",
                    "accept ours/theirs/both/base per hunk with full preview and WAL saves",
                    palette::kCyan);

    auto loadMergedFile = [&](const std::filesystem::path& p) {
        std::string err;
        if (!mergeResolver_.loadFile(p, mergeOriginal_, opCoordinator_, &pulse_, &err)) {
            mergeStatus_ = err;
            pushToast("Load failed: " + err, ToastKind::Warning);
            return;
        }
        mergeConflicts_ = zd::extensions::MergeResolver::inspectText(mergeOriginal_);
        mergeChoices_.assign(mergeConflicts_.size(), zd::extensions::MergeChoice::Undecided);
        mergePreview_ = mergeOriginal_;
        mergeConfirmMark_ = false;
        mergeStatus_ = "Loaded " + p.filename().string() + ": " +
                       std::to_string(mergeConflicts_.size()) + " conflict hunk(s).";
        pushToast(mergeStatus_, mergeConflicts_.empty() ? ToastKind::Info : ToastKind::Warning);
    };
    auto refreshPreview = [&]() {
        int remaining = 0;
        std::string err;
        mergePreview_ = zd::extensions::MergeResolver::resolveAll(mergeOriginal_, mergeChoices_,
                                                                  &remaining, &err);
        mergeStatus_ = std::to_string(remaining) + " conflict(s) remaining unresolved." +
                       (err.empty() ? "" : (" " + err));
    };

    ImGui::SetNextItemWidth(-330.0f);
    ImGui::InputTextWithHint("##mr_file", "Conflicted file path...", mergeFileBuf_,
                             sizeof(mergeFileBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Load File")) {
        if (mergeFileBuf_[0] == '\0') {
            mergeStatus_ = "Provide a conflicted file path.";
            pushToast(mergeStatus_, ToastKind::Warning);
        } else {
            loadMergedFile(resolveUiPath(workspaceRoot_, mergeFileBuf_));
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Scan VCS Conflicts")) {
        mergeVcs_ = mergeResolver_.detectVcs(workspaceRoot_, opCoordinator_, &pulse_);
        mergeStatus_ = std::string(mergeVcs_.isGit ? "git" : "no-git") +
                       (mergeVcs_.isJj ? " + jj" : "") + "; " +
                       std::to_string(mergeVcs_.conflictedFiles.size()) + " conflicted file(s) reported" +
                       (mergeVcs_.branch.empty() ? "." : (" on " + mergeVcs_.branch + "."));
        pushToast(mergeStatus_, mergeVcs_.conflictedFiles.empty() ? ToastKind::Info : ToastKind::Warning);
    }
    if (mergeVcs_.isGit || mergeVcs_.isJj) {
        ImGui::TextDisabled("VCS: %s%s%s", mergeVcs_.isGit ? "git" : "", mergeVcs_.isJj ? (mergeVcs_.isGit ? " + jj" : "jj") : "",
                            mergeVcs_.branch.empty() ? "" : ("   branch/status: " + mergeVcs_.branch).c_str());
        for (std::size_t i = 0; i < mergeVcs_.conflictedFiles.size() && i < 24; ++i) {
            const auto& rel = mergeVcs_.conflictedFiles[i];
            ImGui::Bullet();
            ImGui::SameLine();
            ImGui::TextUnformatted(rel.c_str());
            ImGui::SameLine();
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::SmallButton("Load")) {
                const auto full = workspaceRoot_.empty() ? std::filesystem::path(rel)
                                                         : workspaceRoot_ / rel;
                std::snprintf(mergeFileBuf_, sizeof(mergeFileBuf_), "%s", rel.c_str());
                loadMergedFile(full);
            }
            ImGui::PopID();
        }
    }
    if (!mergeStatus_.empty()) ImGui::TextDisabled("%s", mergeStatus_.c_str());

    if (ImGui::BeginChild("##mr_hunks", ImVec2(0, 260), true)) {
        if (mergeConflicts_.empty()) {
            ImGui::TextDisabled("Load a file with conflict markers (<<<<<<< / ======= / >>>>>>>).");
        }
        for (std::size_t i = 0; i < mergeConflicts_.size(); ++i) {
            const auto& h = mergeConflicts_[i];
            const auto choice = i < mergeChoices_.size() ? mergeChoices_[i]
                                                         : zd::extensions::MergeChoice::Undecided;
            ImGui::PushID(static_cast<int>(i));
            std::string header = "Conflict #" + std::to_string(i + 1) + " (lines " +
                                 std::to_string(h.startLine) + "-" + std::to_string(h.endLine) +
                                 ") - " + zd::extensions::MergeResolver::choiceLabel(choice);
            if (ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::Button("Ours")) {
                    mergeChoices_[i] = zd::extensions::MergeChoice::Ours;
                    refreshPreview();
                }
                ImGui::SameLine();
                if (ImGui::Button("Theirs")) {
                    mergeChoices_[i] = zd::extensions::MergeChoice::Theirs;
                    refreshPreview();
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(!h.hasBase);
                if (ImGui::Button("Base")) {
                    mergeChoices_[i] = zd::extensions::MergeChoice::Base;
                    refreshPreview();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Both")) {
                    mergeChoices_[i] = zd::extensions::MergeChoice::Both;
                    refreshPreview();
                }
                ImGui::SameLine();
                if (ImGui::Button("Undecided")) {
                    mergeChoices_[i] = zd::extensions::MergeChoice::Undecided;
                    refreshPreview();
                }
                std::ostringstream hunks;
                hunks << "--- Ours (" << (h.oursLabel.empty() ? "HEAD" : h.oursLabel) << ") ---\n";
                for (const auto& l : h.oursLines) hunks << l << "\n";
                if (h.hasBase) {
                    hunks << "--- Base ---\n";
                    for (const auto& l : h.baseLines) hunks << l << "\n";
                }
                hunks << "--- Theirs (" << (h.theirsLabel.empty() ? "incoming" : h.theirsLabel) << ") ---\n";
                for (const auto& l : h.theirsLines) hunks << l << "\n";
                readOnlyBox("##hunk_view", hunks.str(), ImVec2(-1, 140));
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    if (ImGui::Button("Apply Resolution & Save (WAL)")) {
        if (mergeOriginal_.empty()) {
            mergeStatus_ = "Load a conflicted file first.";
            pushToast(mergeStatus_, ToastKind::Warning);
        } else {
            std::string err;
            const auto p = resolveUiPath(workspaceRoot_, mergeFileBuf_);
            const bool ok = mergeResolver_.applyResolution(p, mergeOriginal_, mergeChoices_, preservation_,
                                                           opCoordinator_, &pulse_, &err);
            mergeStatus_ = ok ? ("Resolved and saved: " + p.generic_string()) : ("Apply failed: " + err);
            pushToast(mergeStatus_, ok ? ToastKind::Success : ToastKind::Warning);
            if (ok) {
                mergeOriginal_ = mergePreview_;
                mergeConflicts_ = zd::extensions::MergeResolver::inspectText(mergeOriginal_);
                mergeChoices_.assign(mergeConflicts_.size(), zd::extensions::MergeChoice::Undecided);
                mergeConfirmMark_ = false;
            }
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!(mergeVcs_.isGit || mergeVcs_.isJj));
    if (ImGui::Button("Mark Resolved in VCS...")) {
        mergeConfirmMark_ = true;
    }
    ImGui::EndDisabled();
    if (mergeConfirmMark_) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "This runs `%s` on %s.",
                           mergeVcs_.isJj ? "jj resolve --mark" : "git add --", mergeFileBuf_);
        ImGui::SameLine();
        if (ImGui::Button("Confirm Mark Resolved")) {
            std::string err;
            const auto p = resolveUiPath(workspaceRoot_, mergeFileBuf_);
            const bool ok = mergeResolver_.markResolved(workspaceRoot_, p,
                                                        mergeVcs_.isJj ? "jj" : "git", opCoordinator_,
                                                        &pulse_, &err);
            mergeStatus_ = ok ? "Marked resolved in VCS." : ("VCS mark failed: " + err);
            pushToast(mergeStatus_, ok ? ToastKind::Success : ToastKind::Warning);
            mergeConfirmMark_ = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel Mark")) mergeConfirmMark_ = false;
    }

    ImGui::SeparatorText("Resolved Preview");
    readOnlyBox("##mr_preview", mergePreview_, ImVec2(-1, -1));
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 7. Build & Toolchain Matrix Dashboard (zd.ui.build_matrix)
// ---------------------------------------------------------------------------
void IdeShell::renderBuildMatrixModal() {
    if (!showBuildMatrixModal_) return;
    if (!beginBatchModal("Build & Toolchain Matrix Dashboard (zd.ui.build_matrix)",
                         &showBuildMatrixModal_, 1120.0f, 760.0f)) {
        return;
    }
    drawBatchHeader("BUILD & TOOLCHAIN MATRIX DASHBOARD",
                    "compiler x config x sanitizer presets with durations and failures",
                    palette::kGold);

    auto loadDefaults = [&]() {
        buildMatrixPresets_.clear();
        for (const auto& p : zd::extensions::BuildMatrixDashboard::defaultPresets()) {
            Batch7BuildPresetUi ui;
            ui.enabled = true;
            std::snprintf(ui.name, sizeof(ui.name), "%s", p.name.c_str());
            std::snprintf(ui.compiler, sizeof(ui.compiler), "%s", p.compiler.c_str());
            ui.buildTypeIdx = 0;
            for (int i = 0; i < 4; ++i) {
                if (p.buildType == kBuildTypeNames[i]) ui.buildTypeIdx = i;
            }
            ui.sanitizerIdx = 0;
            for (int i = 0; i < 5; ++i) {
                if (p.sanitizer == kSanitizerNames[i]) ui.sanitizerIdx = i;
            }
            buildMatrixPresets_.push_back(ui);
        }
        buildMatrixPresetsInitialized_ = true;
    };
    if (!buildMatrixPresetsInitialized_) loadDefaults();

    ImGui::SetNextItemWidth(360.0f);
    ImGui::InputTextWithHint("##bm_root", "Build root dir (blank -> <workspace>/build/matrix)",
                             buildMatrixBuildRootBuf_, sizeof(buildMatrixBuildRootBuf_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100.0f);
    ImGui::InputInt("Parallel", &buildMatrixJobs_);
    if (buildMatrixJobs_ < 1) buildMatrixJobs_ = 1;
    ImGui::SameLine();
    ImGui::Checkbox("Dry run", &buildMatrixDryRun_);
    ImGui::SameLine();
    if (ImGui::Button("Add Preset")) {
        Batch7BuildPresetUi ui;
        ui.enabled = true;
        std::snprintf(ui.name, sizeof(ui.name), "Custom-%d", static_cast<int>(buildMatrixPresets_.size()) + 1);
        std::snprintf(ui.compiler, sizeof(ui.compiler), "clang++");
        buildMatrixPresets_.push_back(ui);
    }
    ImGui::SameLine();
    if (ImGui::Button("Load Defaults")) loadDefaults();
    ImGui::SameLine();
    if (ImGui::Button("Run Matrix")) {
        zd::extensions::BuildMatrixRunRequest req;
        req.workspace = workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_;
        req.buildRoot = buildMatrixBuildRootBuf_[0] == '\0'
                            ? std::filesystem::path{}
                            : resolveUiPath(workspaceRoot_, buildMatrixBuildRootBuf_);
        req.parallelJobs = buildMatrixJobs_;
        req.cellTimeoutMs = 300000;
        req.dryRun = buildMatrixDryRun_;
        for (const auto& ui : buildMatrixPresets_) {
            if (!ui.enabled) continue;
            zd::extensions::BuildMatrixPreset p;
            p.name = ui.name;
            p.compiler = ui.compiler;
            p.buildType = kBuildTypeNames[std::clamp(ui.buildTypeIdx, 0, 3)];
            p.sanitizer = kSanitizerNames[std::clamp(ui.sanitizerIdx, 0, 4)];
            req.presets.push_back(std::move(p));
        }
        buildMatrixReport_ = buildMatrix_.runMatrix(req, opCoordinator_, &pulse_);
        buildMatrixSelectedCell_ = buildMatrixReport_.cells.empty() ? -1 : 0;
        buildMatrixStatus_ = "Matrix: " + std::to_string(buildMatrixReport_.passed) + " passed, " +
                             std::to_string(buildMatrixReport_.failed) + " failed, " +
                             std::to_string(buildMatrixReport_.skipped) + " skipped in " +
                             std::to_string(static_cast<long long>(buildMatrixReport_.totalDurationMs)) +
                             " ms.";
        pushToast(buildMatrixStatus_, buildMatrixReport_.failed > 0 ? ToastKind::Warning : ToastKind::Success);
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        zd::extensions::BuildMatrixDashboard::cancelActive(opCoordinator_, &pulse_);
        buildMatrixStatus_ = "Cancelled active Build Matrix leases.";
        pushToast(buildMatrixStatus_, ToastKind::Info);
    }

    if (ImGui::BeginChild("##bm_presets", ImVec2(0, 190), true)) {
        if (ImGui::BeginTable("##bm_ptable", 5,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed, 34);
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Compiler", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Build Type", ImGuiTableColumnFlags_WidthFixed, 140);
            ImGui::TableSetupColumn("Sanitizer", ImGuiTableColumnFlags_WidthFixed, 120);
            ImGui::TableHeadersRow();
            for (std::size_t i = 0; i < buildMatrixPresets_.size(); ++i) {
                auto& ui = buildMatrixPresets_[i];
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Checkbox("##on", &ui.enabled);
                ImGui::TableSetColumnIndex(1);
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::InputText("##name", ui.name, sizeof(ui.name));
                ImGui::TableSetColumnIndex(2);
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::InputText("##compiler", ui.compiler, sizeof(ui.compiler));
                ImGui::TableSetColumnIndex(3);
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::Combo("##btype", &ui.buildTypeIdx, kBuildTypeNames, 4);
                ImGui::TableSetColumnIndex(4);
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::Combo("##san", &ui.sanitizerIdx, kSanitizerNames, 5);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::SetNextItemWidth(-180.0f);
    ImGui::InputTextWithHint("##bm_export", "Report JSON export path...",
                             buildMatrixExportPathBuf_, sizeof(buildMatrixExportPathBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Export Report")) {
        const auto p = buildMatrixExportPathBuf_[0] == '\0'
                           ? ((workspaceRoot_.empty() ? std::filesystem::path(".")
                                                      : workspaceRoot_ / ".zerodeaths") /
                              "build_matrix_report.json")
                           : resolveUiPath(workspaceRoot_, buildMatrixExportPathBuf_);
        std::string err;
        const bool ok = buildMatrix_.exportReport(p, buildMatrixReport_, preservation_, opCoordinator_,
                                                  &pulse_, &err);
        buildMatrixStatus_ = ok ? ("Exported " + p.generic_string()) : ("Export failed: " + err);
        pushToast(buildMatrixStatus_, ok ? ToastKind::Success : ToastKind::Warning);
    }
    if (!buildMatrixStatus_.empty()) ImGui::TextDisabled("%s", buildMatrixStatus_.c_str());

    if (ImGui::BeginChild("##bm_results", ImVec2(0, 150), true)) {
        if (ImGui::BeginTable("##bm_rtable", 5,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupColumn("Preset", ImGuiTableColumnFlags_WidthFixed, 190);
            ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 70);
            ImGui::TableSetupColumn("Duration (ms)", ImGuiTableColumnFlags_WidthFixed, 100);
            ImGui::TableSetupColumn("Exit", ImGuiTableColumnFlags_WidthFixed, 60);
            ImGui::TableSetupColumn("Error", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            for (std::size_t i = 0; i < buildMatrixReport_.cells.size(); ++i) {
                const auto& c = buildMatrixReport_.cells[i];
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                const bool selected = (buildMatrixSelectedCell_ == static_cast<int>(i));
                if (ImGui::Selectable(c.presetName.c_str(), selected,
                                      ImGuiSelectableFlags_SpanAllColumns)) {
                    buildMatrixSelectedCell_ = static_cast<int>(i);
                }
                ImGui::TableSetColumnIndex(1);
                const char* st = c.skipped ? "SKIP" : (c.ok ? "PASS" : "FAIL");
                ImVec4 col = c.skipped ? ImVec4(0.75f, 0.75f, 0.75f, 1.0f)
                                       : (c.ok ? ImVec4(0.50f, 0.90f, 0.62f, 1.0f)
                                               : ImVec4(0.95f, 0.38f, 0.42f, 1.0f));
                ImGui::TextColored(col, "%s", st);
                ImGui::TableSetColumnIndex(2);
                ImGui::Text("%.0f", c.durationMs);
                ImGui::TableSetColumnIndex(3);
                ImGui::Text("%d", c.exitCode);
                ImGui::TableSetColumnIndex(4);
                ImGui::TextWrapped("%s", c.error.c_str());
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    if (buildMatrixSelectedCell_ >= 0 &&
        buildMatrixSelectedCell_ < static_cast<int>(buildMatrixReport_.cells.size())) {
        const auto& c = buildMatrixReport_.cells[static_cast<std::size_t>(buildMatrixSelectedCell_)];
        ImGui::TextDisabled("Command: %s", c.commandLine.c_str());
        readOnlyBox("##bm_output", c.outputTail, ImVec2(-1, -1));
    } else {
        ImGui::TextDisabled("Run the matrix to see per-cell status, durations, errors and output tails.");
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 8. Diagnostic Bundle & Triage (zd.quality.triage)
// ---------------------------------------------------------------------------
void IdeShell::renderTriageModal() {
    if (!showTriageModal_) return;
    if (!beginBatchModal("Diagnostic Bundle & Triage (zd.quality.triage)", &showTriageModal_,
                         1020.0f, 700.0f)) {
        return;
    }
    drawBatchHeader("DIAGNOSTIC BUNDLE & TRIAGE",
                    "environment, toolchain versions, session log tail, Pulse issues (redacted)",
                    palette::kCyan);

    ImGui::Checkbox("Tool versions", &triageIncludeTools_);
    ImGui::SameLine();
    ImGui::Checkbox("Session log tail", &triageIncludeSessionTail_);
    ImGui::SameLine();
    ImGui::Checkbox("Pulse issues", &triageIncludePulse_);
    ImGui::SameLine();
    ImGui::Checkbox("Crash reports", &triageIncludeCrashes_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    ImGui::InputInt("Tail lines", &triageTailLines_);
    if (triageTailLines_ < 10) triageTailLines_ = 10;

    ImGui::SetNextItemWidth(-330.0f);
    ImGui::InputTextWithHint("##tr_out", "Output bundle dir (blank -> <workspace>/.zerodeaths/triage_bundle)...",
                             triageOutDirBuf_, sizeof(triageOutDirBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Collect Bundle")) {
        zd::extensions::TriageOptions options;
        options.includeToolVersions = triageIncludeTools_;
        options.includeSessionLogTail = triageIncludeSessionTail_;
        options.includePulseIssues = triageIncludePulse_;
        options.includeCrashReports = triageIncludeCrashes_;
        options.sessionTailLines = triageTailLines_;
        const auto ws = workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_;
        const auto outDir = triageOutDirBuf_[0] == '\0' ? (ws / ".zerodeaths" / "triage_bundle")
                                                        : resolveUiPath(workspaceRoot_, triageOutDirBuf_);
        triageResult_ = diagnosticTriage_.collectBundle(outDir, workspaceRoot_, &pulse_, options,
                                                        preservation_, opCoordinator_);
        triageStatus_ = triageResult_.ok ? ("Bundle ready: " + triageResult_.summary)
                                         : ("Triage failed: " + triageResult_.error);
        pushToast(triageStatus_, triageResult_.ok ? ToastKind::Success : ToastKind::Warning);
    }
    ImGui::SameLine();
    if (ImGui::Button("Probe Toolchains")) {
        zd::extensions::TriageOptions options;
        options.tools = {"cmake", "ninja", "ctest", "clang++", "clang-tidy", "g++", "cl", "git", "lldb", "gdb"};
        triageTools_ = diagnosticTriage_.probeToolVersions(options.tools, opCoordinator_, &pulse_);
        int found = 0;
        for (const auto& t : triageTools_) if (t.found) ++found;
        triageStatus_ = "Toolchain probe: " + std::to_string(found) + " / " +
                        std::to_string(triageTools_.size()) + " found.";
        pushToast(triageStatus_, ToastKind::Info);
    }
    if (!triageStatus_.empty()) ImGui::TextDisabled("%s", triageStatus_.c_str());

    if (ImGui::BeginTabBar("##tr_tabs")) {
        if (ImGui::BeginTabItem("Bundle Files")) {
            if (triageResult_.files.empty()) {
                ImGui::TextDisabled("Collect a bundle to populate diagnostic files.");
            }
            for (const auto& f : triageResult_.files) {
                const std::string name = std::filesystem::path(f).filename().string();
                if (ImGui::Selectable((name + "   " + f).c_str())) {
                    std::error_code ec;
                    if (std::filesystem::is_regular_file(f, ec)) openFileAtLocation(f, 1, 1);
                }
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Tool Versions")) {
            if (ImGui::BeginTable("##tr_tools", 4,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Tool", ImGuiTableColumnFlags_WidthFixed, 120);
                ImGui::TableSetupColumn("Found", ImGuiTableColumnFlags_WidthFixed, 60);
                ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthFixed, 280);
                ImGui::TableSetupColumn("Version", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();
                for (const auto& t : triageTools_) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(t.tool.c_str());
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextColored(t.found ? ImVec4(0.50f, 0.90f, 0.62f, 1.0f)
                                               : ImVec4(0.95f, 0.60f, 0.35f, 1.0f),
                                       "%s", t.found ? "yes" : "no");
                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextWrapped("%s", t.path.c_str());
                    ImGui::TableSetColumnIndex(3);
                    ImGui::TextWrapped("%s", t.versionLine.c_str());
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Manifest")) {
            readOnlyBox("##tr_manifest", triageResult_.manifestJson, ImVec2(-1, -1));
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

} // namespace zd::ui
