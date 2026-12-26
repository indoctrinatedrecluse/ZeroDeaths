// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "diff/diff_engine.hpp"
#include "ui/ide_shell.hpp"
#include "ui/ide_shell_internal.hpp"
#include "ui/theme.hpp"
#include "workbench.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace zd::ui {

namespace {

void drawSixHeader(const char* title, const char* hint, ImU32 color) {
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

ImU32 hashFrameColor(const std::string& name) {
    std::size_t h = std::hash<std::string>{}(name);
    const int r = 135 + static_cast<int>(h % 105);
    const int g = 55 + static_cast<int>((h >> 8) % 120);
    const int b = 70 + static_cast<int>((h >> 16) % 140);
    return IM_COL32(r, g, b, 235);
}

} // namespace

// ---------------------------------------------------------------------------
// 1. Functional: SQLite & Local Database Browser (zd.db.sqlite_browser)
// ---------------------------------------------------------------------------
void IdeShell::renderSqliteBrowserModal() {
    if (!showSqliteModal_) return;
    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(1020.0f, 680.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);

    if (!ImGui::Begin("SQLite & Local Database Browser (zd.db.sqlite_browser)", &showSqliteModal_)) {
        ImGui::End();
        return;
    }
    drawSixHeader("SQLITE & LOCAL DATABASE BROWSER",
                  sqliteHeader_.validSqlite ? "SQLite3 Header Valid" : "Header / Query Inspector",
                  palette::kGold);

    ImGui::SetNextItemWidth(-330.0f);
    ImGui::InputTextWithHint("##sq_path", "Path to .db / .sqlite / .sqlite3 file...", sqliteDbPathBuf_, sizeof(sqliteDbPathBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Inspect Header")) {
        std::filesystem::path p(sqliteDbPathBuf_);
        if (p.is_relative() && !workspaceRoot_.empty()) p = workspaceRoot_ / p;
        sqliteHeader_ = zd::extensions::SqliteBrowser::inspectHeader(p);
        if (sqliteHeader_.validSqlite) {
            pushToast("Valid SQLite3 DB (" + std::to_string(sqliteHeader_.pageSize) + "B pages)", ToastKind::Success);
        } else {
            pushToast("Not a valid SQLite3 file or missing", ToastKind::Warning);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Load Schema")) {
        std::filesystem::path p(sqliteDbPathBuf_);
        if (p.is_relative() && !workspaceRoot_.empty()) p = workspaceRoot_ / p;
        sqliteHeader_ = zd::extensions::SqliteBrowser::inspectHeader(p);
        sqliteResult_ = sqliteBrowser_.loadSchema(p, opCoordinator_, &pulse_);
    }

    if (sqliteHeader_.validSqlite) {
        ImGui::TextDisabled("Format: %s  |  Page Size: %uB  |  Pages: %u  |  Size: %lluB  |  Encoding: %u  |  UserVer: %u",
                            sqliteHeader_.headerText.c_str(), sqliteHeader_.pageSize,
                            sqliteHeader_.pageCount, static_cast<unsigned long long>(sqliteHeader_.fileBytes),
                            sqliteHeader_.textEncoding, sqliteHeader_.userVersion);
    }

    ImGui::InputTextMultiline("##sq_sql", sqliteQueryBuf_, sizeof(sqliteQueryBuf_), ImVec2(-1, 68));
    if (ImGui::Button("Run Query")) {
        std::filesystem::path p(sqliteDbPathBuf_);
        if (p.is_relative() && !workspaceRoot_.empty()) p = workspaceRoot_ / p;
        sqliteResult_ = sqliteBrowser_.executeQuery(p, sqliteQueryBuf_, opCoordinator_, &pulse_, 250);
    }
    ImGui::SameLine();
    if (ImGui::Button("Export CSV (WAL)") && sqliteResult_.ok && !sqliteResult_.columns.empty()) {
        const auto out = (workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_) /
                         ".zerodeaths" / "sqlite_export.csv";
        std::string err;
        if (sqliteBrowser_.exportCsv(out, sqliteResult_, preservation_, opCoordinator_, &pulse_, &err)) {
            pushToast("Exported " + out.generic_string(), ToastKind::Success);
        } else {
            pushToast("Export failed: " + err, ToastKind::Error);
        }
    }
    if (!sqliteResult_.error.empty()) {
        ImGui::TextColored(ImVec4(0.95f, 0.32f, 0.36f, 1.0f), "%s", sqliteResult_.error.c_str());
    }

    ImGui::Separator();
    if (sqliteResult_.ok && !sqliteResult_.columns.empty()) {
        const int colCount = std::min<int>(static_cast<int>(sqliteResult_.columns.size()), 12);
        if (ImGui::BeginTable("##sq_tbl", colCount, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY)) {
            for (int c = 0; c < colCount; ++c) {
                ImGui::TableSetupColumn(sqliteResult_.columns[c].c_str());
            }
            ImGui::TableHeadersRow();
            for (const auto& row : sqliteResult_.rows) {
                ImGui::TableNextRow();
                for (int c = 0; c < colCount && c < static_cast<int>(row.size()); ++c) {
                    ImGui::TableSetColumnIndex(c);
                    ImGui::TextUnformatted(row[c].c_str());
                }
            }
            ImGui::EndTable();
        }
    } else {
        ImGui::TextDisabled("Enter a .db/.sqlite path and click 'Inspect Header' or 'Load Schema'.");
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 2. Functional: Local Network, Port & Socket Monitor (zd.net.socket_monitor)
// ---------------------------------------------------------------------------
void IdeShell::renderSocketMonitorModal() {
    if (!showSocketModal_) return;
    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(1020.0f, 660.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);

    if (!ImGui::Begin("Local Network, Port & Socket Monitor (zd.net.socket_monitor)", &showSocketModal_)) {
        ImGui::End();
        return;
    }
    drawSixHeader("NETWORK, PORT & SOCKET MONITOR",
                  "Live TCP/UDP Listeners & Dev Ports", palette::kCrimson);

    if (ImGui::Button("Refresh Sockets")) {
        socketEntries_ = socketMonitor_.scanActiveSockets(opCoordinator_, &pulse_);
    }
    ImGui::SameLine();
    ImGui::Checkbox("Listening Only", &socketListenOnly_);
    ImGui::SameLine();
    ImGui::Checkbox("Dev Ports Only", &socketDevOnly_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220.0f);
    ImGui::InputTextWithHint("##sk_flt", "Filter port / process / state...", socketFilterBuf_, sizeof(socketFilterBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Export JSON (WAL)") && !socketEntries_.empty()) {
        const auto out = (workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_) /
                         ".zerodeaths" / "sockets_snapshot.json";
        std::string err;
        if (socketMonitor_.exportSnapshotJson(out, socketEntries_, preservation_, opCoordinator_, &pulse_, &err)) {
            pushToast("Saved " + out.generic_string(), ToastKind::Success);
        }
    }

    ImGui::Separator();
    const std::string flt = socketFilterBuf_;
    if (ImGui::BeginTable("##sk_tbl", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("Proto", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableSetupColumn("Local Address", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Remote Address", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 110.0f);
        ImGui::TableSetupColumn("PID", ImGuiTableColumnFlags_WidthFixed, 75.0f);
        ImGui::TableSetupColumn("Process", ImGuiTableColumnFlags_WidthFixed, 160.0f);
        ImGui::TableHeadersRow();
        for (const auto& e : socketEntries_) {
            if (socketListenOnly_ && e.state != "LISTENING" && e.state != "BOUND") continue;
            if (socketDevOnly_ && !e.isDevPort) continue;
            if (!flt.empty()) {
                const std::string hay = e.localAddr + ":" + std::to_string(e.localPort) + " " +
                                        e.processName + " " + e.state + " " + std::to_string(e.pid);
                if (hay.find(flt) == std::string::npos) continue;
            }
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(e.protocol.c_str());
            ImGui::TableSetColumnIndex(1);
            if (e.isDevPort) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(palette::kGold), "%s:%u [DEV]",
                                                e.localAddr.c_str(), e.localPort);
            else ImGui::Text("%s:%u", e.localAddr.c_str(), e.localPort);
            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%s:%u", e.remoteAddr.c_str(), e.remotePort);
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(e.state.c_str());
            ImGui::TableSetColumnIndex(4);
            ImGui::Text("%u", e.pid);
            ImGui::TableSetColumnIndex(5);
            ImGui::TextUnformatted(e.processName.empty() ? "-" : e.processName.c_str());
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 3. Functional: Git/JJ File History & Commit Diff (zd.vcs.diff_history)
// ---------------------------------------------------------------------------
void IdeShell::renderDiffHistoryModal() {
    if (!showDiffHistoryModal_) return;
    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(1020.0f, 680.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);

    if (!ImGui::Begin("Git/JJ File History & Commit Diff (zd.vcs.diff_history)", &showDiffHistoryModal_)) {
        ImGui::End();
        return;
    }
    drawSixHeader("FILE HISTORY & COMMIT COMPARE",
                  "Click A & B commits to diff on Editor Canvas", palette::kCrimson);

    ImGui::SetNextItemWidth(-280.0f);
    ImGui::InputTextWithHint("##dh_file", "Relative file path (empty = whole repo)...", diffHistFileBuf_, sizeof(diffHistFileBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Use Active File")) {
        if (auto* api = workbench_.activeApi(); api && api->hasPath() && !workspaceRoot_.empty()) {
            std::error_code ec;
            auto rel = std::filesystem::relative(api->path(), workspaceRoot_, ec);
            if (!ec) std::snprintf(diffHistFileBuf_, sizeof(diffHistFileBuf_), "%s", rel.generic_string().c_str());
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Load History")) {
        if (!workspaceRoot_.empty()) {
            diffHistEntries_ = diffHistory_.loadHistory(workspaceRoot_, diffHistFileBuf_, opCoordinator_, &pulse_, 60);
            diffHistSelA_ = diffHistEntries_.size() > 1 ? 1 : -1;
            diffHistSelB_ = !diffHistEntries_.empty() ? 0 : -1;
        }
    }

    if (diffHistSelA_ >= 0 && diffHistSelB_ >= 0 &&
        diffHistSelA_ < static_cast<int>(diffHistEntries_.size()) &&
        diffHistSelB_ < static_cast<int>(diffHistEntries_.size())) {
        const auto& a = diffHistEntries_[diffHistSelA_];
        const auto& b = diffHistEntries_[diffHistSelB_];
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(palette::kGold),
                           "Compare A: %s  <->  B: %s", a.shortHash.c_str(), b.shortHash.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Load Diff")) {
            diffHistPatch_ = diffHistory_.diffRevisions(
                workspaceRoot_, a.hash, b.hash, diffHistFileBuf_, opCoordinator_, &pulse_);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Open in Diff Canvas") && diffHistFileBuf_[0]) {
            const std::string left = diffHistory_.readFileAtRevision(workspaceRoot_, a.hash, diffHistFileBuf_, opCoordinator_);
            const std::string right = diffHistory_.readFileAtRevision(workspaceRoot_, b.hash, diffHistFileBuf_, opCoordinator_);
            openFileDiffOnCanvas(diffHistFileBuf_, left, right);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Export Patch (WAL)") && !diffHistPatch_.empty()) {
            const auto out = workspaceRoot_ / ".zerodeaths" / ("diff_" + a.shortHash + "_" + b.shortHash + ".patch");
            std::string err;
            if (diffHistory_.exportPatch(out, diffHistPatch_, preservation_, opCoordinator_, &pulse_, &err)) {
                pushToast("Saved " + out.generic_string(), ToastKind::Success);
            }
        }
    }

    ImGui::BeginChild("##dh_commits", ImVec2(0, 230.0f), ImGuiChildFlags_Borders);
    if (diffHistEntries_.empty()) {
        ImGui::TextDisabled("Click 'Load History' to inspect commit revisions.");
    }
    for (int i = 0; i < static_cast<int>(diffHistEntries_.size()); ++i) {
        const auto& e = diffHistEntries_[i];
        ImGui::PushID(i);
        if (ImGui::SmallButton(diffHistSelA_ == i ? "[A]" : " A ")) diffHistSelA_ = i;
        ImGui::SameLine();
        if (ImGui::SmallButton(diffHistSelB_ == i ? "[B]" : " B ")) diffHistSelB_ = i;
        ImGui::SameLine();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(palette::kGold), "%s", e.shortHash.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%s  %s", e.date.c_str(), e.author.c_str());
        ImGui::SameLine();
        ImGui::TextUnformatted(e.subject.c_str());
        ImGui::PopID();
    }
    ImGui::EndChild();

    ImGui::BeginChild("##dh_patch", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (diffHistPatch_.empty()) {
        ImGui::TextDisabled("Select A and B commits and click 'Load Diff'.");
    } else {
        std::istringstream iss(diffHistPatch_);
        std::string line;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.front() == '+' && line.rfind("+++", 0) != 0)
                ImGui::TextColored(ImVec4(0.32f, 0.88f, 0.48f, 1.0f), "%s", line.c_str());
            else if (!line.empty() && line.front() == '-' && line.rfind("---", 0) != 0)
                ImGui::TextColored(ImVec4(0.95f, 0.32f, 0.36f, 1.0f), "%s", line.c_str());
            else if (line.rfind("@@", 0) == 0)
                ImGui::TextColored(ImVec4(0.45f, 0.78f, 0.98f, 1.0f), "%s", line.c_str());
            else
                ImGui::TextUnformatted(line.c_str());
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 4. UI: Shader Lab — GLSL/HLSL Preview & Validator (zd.ui.shader_preview)
// ---------------------------------------------------------------------------
void IdeShell::renderShaderPreviewModal() {
    if (!showShaderModal_) return;
    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(1020.0f, 680.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);

    if (!ImGui::Begin("Shader Lab — GLSL/HLSL Preview & Validator (zd.ui.shader_preview)", &showShaderModal_)) {
        ImGui::End();
        return;
    }
    drawSixHeader("SHADER LAB", shaderAnalysis_.language.empty() ? "GLSL / HLSL" : shaderAnalysis_.language.c_str(),
                  palette::kGold);

    if (ImGui::Button("Analyze & Validate")) {
        std::filesystem::path sp;
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) sp = api->path();
        shaderAnalysis_ = shaderPreview_.validateWithTooling(shaderSourceBuf_, sp, opCoordinator_, &pulse_);
    }
    ImGui::SameLine();
    if (ImGui::Button("Load Active Buffer")) {
        if (auto* api = workbench_.activeApi()) {
            const std::string txt = api->text();
            std::snprintf(shaderSourceBuf_, sizeof(shaderSourceBuf_), "%s", txt.c_str());
            shaderAnalysis_ = zd::extensions::ShaderPreview::analyzeSource(
                shaderSourceBuf_, api->hasPath() ? std::filesystem::path(api->path()).extension().string() : ".frag");
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Save Preset (WAL)") && !workspaceRoot_.empty()) {
        const auto out = workspaceRoot_ / ".zerodeaths" / "shader_preset.json";
        std::string err;
        if (shaderPreview_.savePreset(out, shaderAnalysis_.uniforms, preservation_, opCoordinator_, &pulse_, &err)) {
            pushToast("Saved shader preset to " + out.generic_string(), ToastKind::Success);
        }
    }

    ImGui::BeginChild("##sh_left", ImVec2(500.0f, 0.0f), ImGuiChildFlags_Borders);
    ImGui::TextDisabled("Shader Source (GLSL / HLSL)");
    ImGui::InputTextMultiline("##sh_src", shaderSourceBuf_, sizeof(shaderSourceBuf_), ImVec2(-1, -140.0f));
    ImGui::Separator();
    ImGui::TextDisabled("Diagnostics (%zu)%s", shaderAnalysis_.diagnostics.size(),
                        shaderAnalysis_.externalValidatorRan ? (" [" + shaderAnalysis_.validatorName + "]").c_str() : "");
    for (const auto& d : shaderAnalysis_.diagnostics) {
        const ImVec4 c = (d.severity == "error") ? ImVec4(0.95f, 0.30f, 0.36f, 1.0f) : ImVec4(0.95f, 0.78f, 0.30f, 1.0f);
        ImGui::TextColored(c, "L%d [%s]: %s", d.line, d.severity.c_str(), d.message.c_str());
    }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##sh_right", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(palette::kGold), "Procedural Uniform Preview");
    const ImVec2 canvasPos = ImGui::GetCursorScreenPos();
    const float pw = std::max(180.0f, ImGui::GetContentRegionAvail().x);
    const float ph = 180.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(canvasPos, ImVec2(canvasPos.x + pw, canvasPos.y + ph), IM_COL32(10, 12, 18, 255), 8.0f);
    const float t = static_cast<float>(ImGui::GetTime());
    float cr = 0.83f, cg = 0.20f, cb = 0.27f;
    if (!shaderAnalysis_.uniforms.empty()) {
        cr = shaderAnalysis_.uniforms[0].value[0];
        cg = shaderAnalysis_.uniforms[0].value[1];
        cb = shaderAnalysis_.uniforms[0].value[2];
    }
    constexpr int kCols = 24;
    constexpr int kRows = 12;
    const float cw = pw / kCols;
    const float ch = ph / kRows;
    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            const float u = static_cast<float>(c) / kCols;
            const float v = static_cast<float>(r) / kRows;
            const float wave = 0.5f + 0.5f * std::sin((u * 6.28f) + t * 1.6f + std::cos(v * 6.28f));
            const int rr = std::clamp(static_cast<int>((cr * 0.65f + u * 0.35f) * wave * 255.0f), 0, 255);
            const int gg = std::clamp(static_cast<int>((cg * 0.55f + v * 0.45f) * (0.4f + 0.6f * wave) * 255.0f), 0, 255);
            const int bb = std::clamp(static_cast<int>((cb * 0.65f + (1.0f - u) * 0.35f) * 220.0f), 0, 255);
            dl->AddRectFilled(ImVec2(canvasPos.x + c * cw, canvasPos.y + r * ch),
                              ImVec2(canvasPos.x + (c + 1) * cw + 1.0f, canvasPos.y + (r + 1) * ch + 1.0f),
                              IM_COL32(rr, gg, bb, 255));
        }
    }
    dl->AddRect(canvasPos, ImVec2(canvasPos.x + pw, canvasPos.y + ph), palette::kCrimson, 8.0f);
    ImGui::Dummy(ImVec2(pw, ph + 8.0f));

    ImGui::TextDisabled("Parsed Uniforms (%zu)", shaderAnalysis_.uniforms.size());
    for (auto& u : shaderAnalysis_.uniforms) {
        ImGui::PushID(u.name.c_str());
        if (u.type.find("vec4") != std::string::npos || u.type.find("float4") != std::string::npos ||
            u.type.find("vec3") != std::string::npos || u.type.find("float3") != std::string::npos) {
            ImGui::ColorEdit4((u.name + " (" + u.type + ")").c_str(), u.value);
        } else {
            ImGui::SliderFloat((u.name + " (" + u.type + ")").c_str(), &u.value[0], 0.0f, 1.0f);
        }
        ImGui::PopID();
    }
    if (!shaderAnalysis_.entryPoints.empty()) {
        ImGui::Separator();
        ImGui::TextDisabled("Entry Points:");
        for (const auto& ep : shaderAnalysis_.entryPoints) ImGui::BulletText("%s", ep.c_str());
    }
    ImGui::EndChild();
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 5. UI: C/C++ Struct Padding & Memory Layout Visualizer (zd.ui.struct_layout)
// ---------------------------------------------------------------------------
void IdeShell::renderStructLayoutModal() {
    if (!showStructLayoutModal_) return;
    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(1020.0f, 680.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);

    if (!ImGui::Begin("C/C++ Struct Padding & Memory Layout Visualizer (zd.ui.struct_layout)", &showStructLayoutModal_)) {
        ImGui::End();
        return;
    }
    drawSixHeader("STRUCT PADDING & 64B CACHE-LINE VISUALIZER",
                  "Exact offsets, padding holes & optimal reorder", palette::kGold);

    ImGui::SetNextItemWidth(100.0f);
    ImGui::InputInt("#pragma pack (0=natural)", &structPackValue_, 1, 2);
    structPackValue_ = std::clamp(structPackValue_, 0, 16);
    ImGui::SameLine();
    if (ImGui::Button("Analyze Code")) {
        structReports_ = zd::extensions::StructLayoutAnalyzer::analyzeCode(
            structCodeBuf_, static_cast<std::size_t>(structPackValue_), 8);
    }
    ImGui::SameLine();
    if (ImGui::Button("Load Active Buffer")) {
        if (auto* api = workbench_.activeApi()) {
            std::snprintf(structCodeBuf_, sizeof(structCodeBuf_), "%s", api->text().c_str());
            structReports_ = zd::extensions::StructLayoutAnalyzer::analyzeCode(
                structCodeBuf_, static_cast<std::size_t>(structPackValue_), 8);
        }
    }

    ImGui::InputTextMultiline("##sl_code", structCodeBuf_, sizeof(structCodeBuf_), ImVec2(-1, 130.0f));
    ImGui::Separator();

    ImGui::BeginChild("##sl_results", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (structReports_.empty()) {
        ImGui::TextDisabled("Paste a C/C++ struct/class above and click 'Analyze Code'.");
    }
    for (const auto& rep : structReports_) {
        ImGui::PushID(rep.structName.c_str());
        const double wastePct = rep.totalSize > 0 ? (100.0 * rep.totalPadding / rep.totalSize) : 0.0;
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(palette::kGold),
                           "struct %s  —  Size: %zuB  Align: %zuB  Padding: %zuB (%.1f%%)  Cache Lines: %zu  Optimal: %zuB",
                           rep.structName.c_str(), rep.totalSize, rep.maxAlign,
                           rep.totalPadding, wastePct, rep.cacheLines, rep.optimalSize);

        // Draw color-coded byte grid (64 bytes per cache line row, up to 256 bytes shown)
        const std::size_t displayBytes = std::min<std::size_t>(rep.totalSize, 256);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float availW = std::max(320.0f, ImGui::GetContentRegionAvail().x - 12.0f);
        const float cellW = std::min(16.0f, availW / 64.0f);
        const float rowH = 18.0f;
        const std::size_t rows = (displayBytes + 63) / 64;
        ImDrawList* dl = ImGui::GetWindowDrawList();

        auto fieldAt = [&](std::size_t b) -> const zd::extensions::StructFieldLayout* {
            for (const auto& f : rep.fields) {
                const std::size_t fEnd = f.offsetBytes + f.sizeBytes * std::max<std::size_t>(1, f.arrayCount);
                if (b >= f.offsetBytes && b < fEnd) return &f;
            }
            return nullptr;
        };

        for (std::size_t b = 0; b < displayBytes; ++b) {
            const std::size_t r = b / 64;
            const std::size_t c = b % 64;
            const auto* fld = fieldAt(b);
            const ImU32 col = fld ? hashFrameColor(fld->name) : IM_COL32(210, 48, 62, 160);
            const ImVec2 a(p0.x + c * cellW, p0.y + r * (rowH + 6.0f));
            const ImVec2 e(a.x + cellW - 1.0f, a.y + rowH);
            dl->AddRectFilled(a, e, col, 2.0f);
            if (ImGui::IsMouseHoveringRect(a, e)) {
                ImGui::SetTooltip("Byte +%zu: %s", b,
                                  fld ? (fld->type + " " + fld->name).c_str() : "PADDING (wasted byte)");
            }
        }
        ImGui::Dummy(ImVec2(availW, rows * (rowH + 6.0f) + 6.0f));
        ImGui::TextDisabled("Legend: colored = field bytes  |  crimson = padding holes  |  1 row = 64B cache line");

        if (rep.optimalSize < rep.totalSize) {
            if (ImGui::SmallButton("Copy Optimal Reordered Struct")) {
                ImGui::SetClipboardText(rep.reorderedSnippet.c_str());
                pushToast("Copied optimal struct layout (saves " + std::to_string(rep.totalSize - rep.optimalSize) + "B)",
                          ToastKind::Success);
            }
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::End();
}

// ---------------------------------------------------------------------------
// 6. UI: Trace & Flamegraph Viewer (zd.ui.profiler_flame)
// ---------------------------------------------------------------------------
void IdeShell::renderProfilerFlameModal() {
    if (!showFlameModal_) return;
    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(1040.0f, 680.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);

    if (!ImGui::Begin("Trace & Flamegraph Viewer (zd.ui.profiler_flame)", &showFlameModal_)) {
        ImGui::End();
        return;
    }
    drawSixHeader("TRACE & FLAMEGRAPH VIEWER",
                  "Chrome Trace JSON / Clang -ftime-trace / CSV", palette::kCrimson);

    ImGui::SetNextItemWidth(-360.0f);
    ImGui::InputTextWithHint("##fl_path", "Path to trace.json or spans.csv...", flamePathBuf_, sizeof(flamePathBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Load Trace File")) {
        std::filesystem::path p(flamePathBuf_);
        if (p.is_relative() && !workspaceRoot_.empty()) p = workspaceRoot_ / p;
        flameReport_ = flameViewer_.loadTraceFile(p, opCoordinator_, &pulse_);
    }
    ImGui::SameLine();
    if (ImGui::Button("Load Sample")) {
        const std::string sample =
            R"({"traceEvents":[)"
            R"({"name":"Frame","ph":"X","ts":0,"dur":16000,"tid":1},)"
            R"({"name":"UpdatePhysics","ph":"X","ts":500,"dur":5200,"tid":1},)"
            R"({"name":"Broadphase","ph":"X","ts":800,"dur":1900,"tid":1},)"
            R"({"name":"Narrowphase","ph":"X","ts":2900,"dur":2400,"tid":1},)"
            R"({"name":"RenderScene","ph":"X","ts":6000,"dur":8800,"tid":1},)"
            R"({"name":"ShadowPass","ph":"X","ts":6200,"dur":3100,"tid":1},)"
            R"({"name":"GeometryPass","ph":"X","ts":9500,"dur":4900,"tid":1}]})";
        flameReport_ = zd::extensions::ProfilerFlameViewer::parseTraceText(sample);
    }
    ImGui::SameLine();
    if (ImGui::Button("Export CSV (WAL)") && !flameReport_.hotspots.empty()) {
        const auto out = (workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_) /
                         ".zerodeaths" / "flame_hotspots.csv";
        std::string err;
        if (flameViewer_.exportHotspotsCsv(out, flameReport_, preservation_, opCoordinator_, &pulse_, &err)) {
            pushToast("Saved " + out.generic_string(), ToastKind::Success);
        }
    }

    // Flamegraph canvas
    ImGui::BeginChild("##fl_canvas", ImVec2(0, 290.0f), ImGuiChildFlags_Borders);
    if (flameReport_.spans.empty()) {
        ImGui::TextDisabled("Load a Chrome Trace JSON / -ftime-trace / CSV file or click 'Load Sample'.");
    } else {
        const double totalDur = std::max(1.0, flameReport_.maxEndUs - flameReport_.minStartUs);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float canvasW = std::max(300.0f, ImGui::GetContentRegionAvail().x - 8.0f);
        const float barH = 24.0f;
        const float gap = 4.0f;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (const auto& s : flameReport_.spans) {
            const float x0 = p0.x + static_cast<float>((s.startUs - flameReport_.minStartUs) / totalDur) * canvasW;
            const float w = std::max(3.0f, static_cast<float>(s.durationUs / totalDur) * canvasW);
            const float y0 = p0.y + static_cast<float>(s.depth) * (barH + gap);
            const ImVec2 a(x0, y0);
            const ImVec2 b(x0 + w, y0 + barH);
            dl->AddRectFilled(a, b, hashFrameColor(s.name), 3.0f);
            dl->AddRect(a, b, IM_COL32(15, 18, 24, 220), 3.0f);
            if (w > 34.0f) {
                dl->AddText(ImVec2(x0 + 4.0f, y0 + 4.0f), IM_COL32(250, 250, 252, 255), s.name.c_str());
            }
            if (ImGui::IsMouseHoveringRect(a, b)) {
                const double pct = (s.durationUs / totalDur) * 100.0;
                ImGui::SetTooltip("%s\nTotal: %.1f us (%.1f%%)\nSelf: %.1f us  |  Depth: %d",
                                  s.name.c_str(), s.durationUs, pct, s.selfUs, s.depth);
            }
        }
        ImGui::Dummy(ImVec2(canvasW, static_cast<float>(flameReport_.maxDepth + 1) * (barH + gap) + 10.0f));
    }
    ImGui::EndChild();

    // Hotspots table
    if (ImGui::BeginTable("##fl_hot", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("Function / Span", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Calls", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("Self (us)", ImGuiTableColumnFlags_WidthFixed, 100.0f);
        ImGui::TableSetupColumn("Total (us)", ImGuiTableColumnFlags_WidthFixed, 100.0f);
        ImGui::TableSetupColumn("Max (us)", ImGuiTableColumnFlags_WidthFixed, 100.0f);
        ImGui::TableHeadersRow();
        for (const auto& h : flameReport_.hotspots) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(h.name.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::Text("%d", h.callCount);
            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%.1f", h.selfUs);
            ImGui::TableSetColumnIndex(3);
            ImGui::Text("%.1f", h.totalUs);
            ImGui::TableSetColumnIndex(4);
            ImGui::Text("%.1f", h.maxUs);
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

} // namespace zd::ui
