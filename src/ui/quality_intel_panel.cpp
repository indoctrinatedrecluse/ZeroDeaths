// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/quality_intel_panel.hpp"

#include <imgui.h>

namespace zd::ui {

QualityIntelPanel::QualityIntelPanel(zd::intel::AstGrepClient& astGrep,
                                     zd::intel::ScipIndex& scip,
                                     zd::preservation::PreservationService& preservation,
                                     zd::process::SessionManager& sessions)
    : astGrep_(astGrep),
      scip_(scip),
      preservation_(preservation),
      sessions_(sessions) {}

void QualityIntelPanel::render() {
    if (!showPanel) {
        return;
    }
    ImGui::SetNextWindowPos(ImVec2(60.0f, 96.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(760.0f, 480.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Intelligence, Profiling & Tests", &showPanel)) {
        ImGui::End();
        return;
    }

    if (!statusMsg_.empty()) {
        ImGui::TextColored(ImVec4(0.85f, 0.85f, 0.55f, 1.0f), "%s", statusMsg_.c_str());
    }

    if (ImGui::BeginTabBar("zd_p3_tabs")) {
        if (ImGui::BeginTabItem("Structural Search (ast-grep)")) {
            renderAstGrepTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Semantic Explorer (SCIP)")) {
            renderScipTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Tests & Benchmarks")) {
            renderTestsBenchmarksTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Sanitizers & Tracy")) {
            renderSanitizersProfilerTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::End();
}

void QualityIntelPanel::renderAstGrepTab() {
    if (!astGrep_.isAvailable()) {
        ImGui::TextDisabled("ast-grep (sg) not found on PATH.");
    }
    ImGui::InputText("C++ Pattern", patternBuf_, sizeof(patternBuf_));
    ImGui::InputText("Replacement", replaceBuf_, sizeof(replaceBuf_));
    if (ImGui::Button("Search AST") && patternBuf_[0] != '\0') {
        std::string err;
        astMatches_ = astGrep_.search(workspaceRoot_, patternBuf_, "cpp", &err);
        statusMsg_ = err.empty()
                         ? ("Found " + std::to_string(astMatches_.size()) + " AST matches")
                         : err;
    }
    ImGui::Separator();
    for (std::size_t i = 0; i < astMatches_.size(); ++i) {
        const auto& m = astMatches_[i];
        if (ImGui::Selectable((m.file + ":" + std::to_string(m.line) + ":" +
                               std::to_string(m.column) + "  " + m.text + "##agm" +
                               std::to_string(i)).c_str())) {
            if (onOpenLocation_) onOpenLocation_(m.file, m.line, m.column);
        }
        if (replaceBuf_[0] != '\0') {
            ImGui::SameLine();
            if (ImGui::SmallButton(("Apply##ag" + std::to_string(i)).c_str())) {
                auto r = zd::intel::AstGrepClient::applyReplacementAtomic(
                    m, replaceBuf_, preservation_, workspaceRoot_);
                statusMsg_ = r.ok ? "Applied rewrite atomically (WAL backup saved)" : r.error;
            }
        }
    }
}

void QualityIntelPanel::renderScipTab() {
    ImGui::Text("Indexed symbols: %zu | occurrences: %zu", scip_.symbolCount(), scip_.occurrenceCount());
    ImGui::InputText("Filter", scipQueryBuf_, sizeof(scipQueryBuf_));
    auto syms = scip_.findSymbols(scipQueryBuf_);
    ImGui::Separator();
    for (const auto& s : syms) {
        if (ImGui::TreeNode(s.symbol.c_str(), "%s [%s] (%s:%d)",
                            s.displayName.c_str(), s.kind.c_str(), s.file.c_str(), s.line)) {
            if (!s.file.empty() && ImGui::SmallButton(("Open Definition##" + s.symbol).c_str())) {
                if (onOpenLocation_) onOpenLocation_(s.file, s.line, s.column);
            }
            const auto refs = scip_.referencesTo(s.symbol);
            ImGui::Text("References: %zu", refs.size());
            for (std::size_t ri = 0; ri < refs.size(); ++ri) {
                const auto& ref = refs[ri];
                if (ImGui::Selectable(("  " + ref.file + ":" + std::to_string(ref.line) +
                                       "##ref" + s.symbol + std::to_string(ri)).c_str())) {
                    if (onOpenLocation_) onOpenLocation_(ref.file, ref.line, ref.column);
                }
            }
            const auto deps = scip_.dependenciesOf(s.symbol);
            for (const auto& d : deps) {
                ImGui::BulletText("-> %s (%s)", d.targetSymbol.c_str(), d.kind.c_str());
            }
            const auto rev = scip_.dependentsOf(s.symbol);
            for (const auto& r : rev) {
                ImGui::BulletText("<- %s", r.c_str());
            }
            ImGui::TreePop();
        }
    }
}

void QualityIntelPanel::renderTestsBenchmarksTab() {
    ImGui::Text("Unit Tests (%zu)", testResults_.size());
    for (const auto& tc : testResults_) {
        ImVec4 col = tc.passed ? ImVec4(0.35f, 0.90f, 0.45f, 1.0f) : ImVec4(1.0f, 0.35f, 0.35f, 1.0f);
        ImGui::TextColored(col, "[%s] %s.%s (%.3fs)",
                           tc.passed ? "PASS" : "FAIL",
                           tc.suite.c_str(), tc.name.c_str(), tc.timeSeconds);
    }
    ImGui::Separator();
    ImGui::Text("Benchmark Deltas (%zu)", benchDeltas_.size());
    for (const auto& d : benchDeltas_) {
        ImVec4 col = d.isRegression ? ImVec4(1.0f, 0.40f, 0.35f, 1.0f)
                                    : ImVec4(0.40f, 0.90f, 0.55f, 1.0f);
        ImGui::TextColored(col, "%s: %.1fns -> %.1fns (%+.1f%%)",
                           d.name.c_str(), d.baselineNs, d.currentNs, d.percentChange);
    }
}

void QualityIntelPanel::renderSanitizersProfilerTab() {
    if (tracyCaptureExe_.empty()) {
        ImGui::TextDisabled("tracy-capture not found on PATH.");
    } else if (ImGui::Button("Start Tracy Capture (10s)")) {
        const auto outTrace = workspaceRoot_ / ".zerodeaths" / "capture.tracy";
        std::filesystem::create_directories(outTrace.parent_path());
        zd::process::SessionLaunchSpec spec;
        spec.label = "Tracy Capture";
        spec.kind = zd::process::SessionKind::Tool;
        spec.executable = tracyCaptureExe_.string();
        spec.args = zd::quality::QualityTools::buildTracyCaptureArgs(outTrace, 8086, 10);
        spec.workingDirectory = workspaceRoot_;
        sessions_.start(spec);
        statusMsg_ = "Started Tracy capture -> " + outTrace.string();
    }

    ImGui::Separator();
    ImGui::InputTextMultiline("Paste ASan/UBSan/TSan Log", sanitizerInputBuf_,
                              sizeof(sanitizerInputBuf_), ImVec2(-1, 100));
    if (ImGui::Button("Parse Sanitizer Report")) {
        sanitizerReports_ = zd::quality::QualityTools::parseSanitizerReports(sanitizerInputBuf_);
        statusMsg_ = "Parsed " + std::to_string(sanitizerReports_.size()) + " sanitizer report(s)";
    }

    for (const auto& rep : sanitizerReports_) {
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "[%s] %s",
                           rep.sanitizer.c_str(), rep.summary.c_str());
        for (std::size_t fi = 0; fi < rep.frames.size(); ++fi) {
            const auto& f = rep.frames[fi];
            const std::string label = "#" + std::to_string(f.index) + " " + f.function +
                                      "  " + f.file + ":" + std::to_string(f.line) +
                                      ":" + std::to_string(f.column) + "##sf" + std::to_string(fi);
            if (ImGui::Selectable(label.c_str())) {
                if (onOpenLocation_) onOpenLocation_(f.file, f.line, f.column);
            }
        }
    }
}

} // namespace zd::ui
