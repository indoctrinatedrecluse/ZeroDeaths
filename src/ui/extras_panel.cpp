// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/extras_panel.hpp"

#include "build/extra_providers.hpp"

#include <imgui.h>

namespace zd::ui {

ExtrasPanel::ExtrasPanel(zd::ext::PluginRegistry& plugins) : plugins_(plugins) {}

void ExtrasPanel::setWorkspaceRoot(const std::filesystem::path& root) {
    workspaceRoot_ = root;
    detectedBuildSystems_ = zd::build::detectProjectBuildSystems(root);
    docsetIndex_ = zd::extras::ExtrasToolkit::scanDashDocsets(root / ".zerodeaths" / "docsets");
}

void ExtrasPanel::render() {
    if (!showPanel) {
        return;
    }
    ImGui::SetNextWindowPos(ImVec2(108.0f, 120.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(640.0f, 440.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Extensions, Docs & Extras", &showPanel)) {
        ImGui::End();
        return;
    }

    if (!statusMsg_.empty()) {
        ImGui::TextColored(ImVec4(0.85f, 0.85f, 0.55f, 1.0f), "%s", statusMsg_.c_str());
    }

    if (ImGui::BeginTabBar("zd_p5_tabs")) {
        if (ImGui::BeginTabItem("Commands & Plugins")) {
            renderCommandsTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Docs (Dash / Doxygen / Sphinx)")) {
            renderDocsTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Builds, Fuzz & WinDbg")) {
            renderExtrasTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::End();
}

void ExtrasPanel::renderCommandsTab() {
    ImGui::Text("Registered Commands: %zu (Lua 5.4 host seam)", plugins_.commandCount());
    ImGui::InputText("Filter", cmdFilterBuf_, sizeof(cmdFilterBuf_));
    auto cmds = plugins_.searchCommands(cmdFilterBuf_);
    ImGui::Separator();
    for (const auto& c : cmds) {
        if (ImGui::Button(("Run##" + c.id).c_str())) {
            const bool ok = plugins_.executeCommand(c.id);
            statusMsg_ = ok ? ("Ran " + c.title) : ("Failed: " + c.title);
        }
        ImGui::SameLine();
        ImGui::Text("[%s] %s", c.category.c_str(), c.title.c_str());
    }
}

void ExtrasPanel::renderDocsTab() {
    ImGui::Text("Indexed Dash Docset Entries: %zu (clean-room, zero GPL Zeal)", docsetIndex_.size());
    ImGui::InputText("Symbol Query", docQueryBuf_, sizeof(docQueryBuf_));
    auto hits = zd::extras::ExtrasToolkit::searchDocsets(docsetIndex_, docQueryBuf_);
    ImGui::Separator();
    for (const auto& h : hits) {
        ImGui::BulletText("[%s / %s] %s", h.docset.c_str(), h.type.c_str(), h.name.c_str());
    }
}

void ExtrasPanel::renderExtrasTab() {
    ImGui::Text("Detected Build Systems:");
    if (detectedBuildSystems_.empty()) {
        ImGui::TextDisabled("  (none detected in workspace root)");
    } else {
        for (const auto& b : detectedBuildSystems_) {
            ImGui::BulletText("%s", b.c_str());
        }
    }

    ImGui::Separator();
    ImGui::InputText("Crash Dump (.dmp)", dumpPathBuf_, sizeof(dumpPathBuf_));
    if (ImGui::Button("Preview WinDbg Args") && dumpPathBuf_[0] != '\0') {
        auto args = zd::extras::ExtrasToolkit::buildWinDbgDumpArgs(dumpPathBuf_);
        statusMsg_ = "windbgx";
        for (const auto& a : args) {
            statusMsg_ += " " + a;
        }
    }

    ImGui::Separator();
    ImGui::InputTextMultiline("Semgrep JSON Output", semgrepJsonBuf_,
                              sizeof(semgrepJsonBuf_), ImVec2(-1, 80));
    if (ImGui::Button("Parse Semgrep Findings")) {
        semgrepFindings_ = zd::extras::ExtrasToolkit::parseSemgrepJson(semgrepJsonBuf_);
        statusMsg_ = "Parsed " + std::to_string(semgrepFindings_.size()) + " semgrep finding(s)";
    }
    for (const auto& f : semgrepFindings_) {
        ImGui::BulletText("[%s] %s:%d (%s) %s",
                          f.severity.c_str(), f.file.c_str(), f.line,
                          f.checkId.c_str(), f.message.c_str());
    }
}

} // namespace zd::ui
