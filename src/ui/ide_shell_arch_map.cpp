// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/architecture_map.hpp"
#include "ui/ide_shell.hpp"
#include "ui/ide_shell_internal.hpp"
#include "ui/theme.hpp"
#include "workbench.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace zd::ui {

void IdeShell::openArchMapCanvas(zd::extensions::MapLens lens) {
    archMapLens_ = lens;
    showArchMapCanvas_ = true;
    showDiffCanvas_ = false;
    rebuildArchMapGraph();
}

void IdeShell::rebuildArchMapGraph() {
    zd::extensions::MapBuildInput inp;
    inp.workspaceRoot = workspaceRoot_;
    inp.maxNodes = 90;

    // 1. Live CMake targets + link dependencies
    for (const auto& t : cmake_.targets()) {
        inp.targetLinks.emplace_back(t.name, std::vector<std::string>{});
    }
    if (!workspaceRoot_.empty()) {
        const auto cmRep = cmakeGraph_.inspectFile(workspaceRoot_ / "CMakeLists.txt", opCoordinator_, nullptr);
        for (const auto& gt : cmRep.targets) {
            bool found = false;
            for (auto& [name, deps] : inp.targetLinks) {
                if (name == gt.name) {
                    deps = gt.linkedLibs;
                    found = true;
                    break;
                }
            }
            if (!found) inp.targetLinks.emplace_back(gt.name, gt.linkedLibs);
        }
    }

    // 2. Source files (prefer C/C++/headers)
    for (const auto& entry : workspaceFileCache_) {
        const std::string ext = entry.fullPath.extension().string();
        if (ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c" ||
            ext == ".hpp" || ext == ".h" || ext == ".hxx" || ext == ".rs") {
            inp.sourceFiles.push_back(entry.relPath);
        }
    }

    // 3. Real Git churn hotspots, compiler diagnostics, and TODO density
    for (const auto& h : heatmapReport_.hotspots) {
        inp.fileChurn[h.path] = h.commits;
    }
    for (const auto& p : collectAllProblems()) {
        std::error_code ec;
        const auto rel = workspaceRoot_.empty() ? std::filesystem::path(p.file).filename()
                                                : std::filesystem::relative(p.file, workspaceRoot_, ec);
        inp.fileDiags[rel.generic_string()] += 1;
    }
    for (const auto& td : todoItems_) {
        std::error_code ec;
        const auto rel = workspaceRoot_.empty() ? std::filesystem::path(td.file).filename()
                                                : std::filesystem::relative(td.file, workspaceRoot_, ec);
        inp.fileTodos[rel.generic_string()] += 1;
    }

    // 4. Live SCIP symbols & paused lldb-dap frames
    inp.scip = &scip_;
    {
        std::lock_guard<std::mutex> lock(dapEventsMutex_);
        inp.debugFrames = debugFrames_;
    }

    archMapGraph_ = archMap_.buildGraph(archMapLens_, inp, opCoordinator_, &pulse_);
    archMapSelectedNodeId_.clear();
}

void IdeShell::fitArchMapView() {
    if (archMapGraph_.nodes.empty()) {
        archMapZoom_ = 1.0f;
        archMapPanX_ = 0.0f;
        archMapPanY_ = 0.0f;
        return;
    }
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    for (const auto& n : archMapGraph_.nodes) {
        minX = std::min(minX, n.x);
        minY = std::min(minY, n.y);
        maxX = std::max(maxX, n.x + 170.0f);
        maxY = std::max(maxY, n.y + 40.0f);
    }
    const float gw = std::max(100.0f, maxX - minX + 80.0f);
    const float gh = std::max(100.0f, maxY - minY + 80.0f);
    const float vw = std::max(200.0f, centerRect_.w);
    const float vh = std::max(160.0f, centerRect_.h - 52.0f);
    archMapZoom_ = std::clamp(std::min(vw / gw, vh / gh), 0.35f, 1.50f);
    archMapPanX_ = -minX * archMapZoom_ + 40.0f;
    archMapPanY_ = -minY * archMapZoom_ + 40.0f;
}

void IdeShell::renderArchMapCanvas() {
    if (!showArchMapCanvas_) return;
    ImGui::SetNextWindowPos(ImVec2(centerRect_.x, centerRect_.y));
    ImGui::SetNextWindowSize(ImVec2(centerRect_.w, centerRect_.h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.043f, 0.055f, 0.078f, 1.0f));

    const ImGuiWindowFlags wflags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoDocking;

    if (!ImGui::Begin("##zd_arch_map_canvas", nullptr, wflags)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        return;
    }

    // Toolbar
    static const zd::extensions::MapLens kLenses[4] = {
        zd::extensions::MapLens::Architecture,
        zd::extensions::MapLens::CallAndSymbol,
        zd::extensions::MapLens::ChurnAndRisk,
        zd::extensions::MapLens::LiveDebug
    };
    for (int i = 0; i < 4; ++i) {
        if (i > 0) ImGui::SameLine();
        const bool sel = (archMapLens_ == kLenses[i]);
        if (sel) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.20f, 0.26f, 0.94f));
            ImGui::PushStyleColor(ImGuiCol_Text, palette::ivoryVec());
        }
        if (ImGui::SmallButton(zd::extensions::ArchitectureMap::lensLabel(kLenses[i]))) {
            archMapLens_ = kLenses[i];
            rebuildArchMapGraph();
            fitArchMapView();
        }
        if (sel) ImGui::PopStyleColor(2);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160.0f);
    ImGui::InputTextWithHint("##am_filter", "Filter nodes...", archMapFilterBuf_, sizeof(archMapFilterBuf_));
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh")) rebuildArchMapGraph();
    ImGui::SameLine();
    if (ImGui::SmallButton("Fit")) fitArchMapView();
    ImGui::SameLine();
    if (ImGui::SmallButton("SVG")) {
        const auto out = workspaceRoot_ / ".zerodeaths" / "arch_map.svg";
        std::string err;
        if (zd::extensions::ArchitectureMap::saveExport(
                out, zd::extensions::ArchitectureMap::exportSvg(archMapGraph_),
                preservation_, opCoordinator_, &pulse_, &err)) {
            pushToast("Exported SVG -> .zerodeaths/arch_map.svg", ToastKind::Success);
        } else {
            pushToast("SVG export failed: " + err, ToastKind::Error);
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Mermaid")) {
        const auto mmd = zd::extensions::ArchitectureMap::exportMermaid(archMapGraph_);
        ImGui::SetClipboardText(mmd.c_str());
        const auto out = workspaceRoot_ / ".zerodeaths" / "arch_map.mmd";
        std::string err;
        zd::extensions::ArchitectureMap::saveExport(out, mmd, preservation_, opCoordinator_, &pulse_, &err);
        pushToast("Mermaid copied & saved to .zerodeaths/arch_map.mmd", ToastKind::Success);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", archMapGraph_.summary.c_str());
    ImGui::SameLine(std::max(120.0f, ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 62.0f));
    if (ImGui::SmallButton("Close")) showArchMapCanvas_ = false;
    ImGui::Separator();

    // Spatial canvas region
    const ImVec2 canvasMin = ImGui::GetCursorScreenPos();
    const ImVec2 canvasSz = ImGui::GetContentRegionAvail();
    const ImVec2 canvasMax(canvasMin.x + canvasSz.x, canvasMin.y + canvasSz.y);

    ImGui::InvisibleButton("##am_surface", ImVec2(std::max(10.0f, canvasSz.x), std::max(10.0f, canvasSz.y)),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const bool surfaceHovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(canvasMin, canvasMax, true);

    // Blueprint grid background
    const float gridStep = 40.0f * archMapZoom_;
    if (gridStep >= 10.0f) {
        const ImU32 gridCol = IM_COL32(36, 46, 62, 72);
        const float ox = std::fmod(archMapPanX_, gridStep);
        const float oy = std::fmod(archMapPanY_, gridStep);
        for (float gx = canvasMin.x + ox; gx < canvasMax.x; gx += gridStep) {
            dl->AddLine(ImVec2(gx, canvasMin.y), ImVec2(gx, canvasMax.y), gridCol);
        }
        for (float gy = canvasMin.y + oy; gy < canvasMax.y; gy += gridStep) {
            dl->AddLine(ImVec2(canvasMin.x, gy), ImVec2(canvasMax.x, gy), gridCol);
        }
    }

    // Mouse-wheel zoom around cursor
    const ImGuiIO& io = ImGui::GetIO();
    if (surfaceHovered && std::fabs(io.MouseWheel) > 0.001f) {
        const float oldZoom = archMapZoom_;
        archMapZoom_ = std::clamp(archMapZoom_ * (io.MouseWheel > 0 ? 1.12f : 0.89f), 0.30f, 2.50f);
        const float ratio = archMapZoom_ / oldZoom;
        const ImVec2 rel(io.MousePos.x - canvasMin.x, io.MousePos.y - canvasMin.y);
        archMapPanX_ = rel.x - (rel.x - archMapPanX_) * ratio;
        archMapPanY_ = rel.y - (rel.y - archMapPanY_) * ratio;
    }

    // Build lookup & filter & BFS blast-radius neighborhood
    std::string filterLow = archMapFilterBuf_;
    std::transform(filterLow.begin(), filterLow.end(), filterLow.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::unordered_map<std::string, int> idToIdx;
    for (int i = 0; i < static_cast<int>(archMapGraph_.nodes.size()); ++i) {
        idToIdx[archMapGraph_.nodes[static_cast<std::size_t>(i)].id] = i;
    }
    const auto nbrs = archMapSelectedNodeId_.empty()
        ? std::unordered_set<std::string>{}
        : zd::extensions::ArchitectureMap::neighborhoodOf(archMapGraph_, archMapSelectedNodeId_, 2);

    auto worldToScreen = [&](float wx, float wy) {
        return ImVec2(canvasMin.x + archMapPanX_ + wx * archMapZoom_,
                      canvasMin.y + archMapPanY_ + wy * archMapZoom_);
    };

    const float nw = 166.0f * archMapZoom_;
    const float nh = 36.0f * archMapZoom_;
    int hoveredIdx = -1;
    for (int i = 0; i < static_cast<int>(archMapGraph_.nodes.size()); ++i) {
        const auto& n = archMapGraph_.nodes[static_cast<std::size_t>(i)];
        const ImVec2 p0 = worldToScreen(n.x, n.y);
        const ImVec2 p1(p0.x + nw, p0.y + nh);
        if (surfaceHovered && io.MousePos.x >= p0.x && io.MousePos.x <= p1.x &&
            io.MousePos.y >= p0.y && io.MousePos.y <= p1.y) {
            hoveredIdx = i;
        }
    }

    // Node dragging vs canvas panning
    if (surfaceHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hoveredIdx >= 0) {
            archMapDragNodeIdx_ = hoveredIdx;
            archMapSelectedNodeId_ = archMapGraph_.nodes[static_cast<std::size_t>(hoveredIdx)].id;
        } else {
            archMapDragNodeIdx_ = -1;
            archMapSelectedNodeId_.clear();
        }
    }
    if (surfaceHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hoveredIdx >= 0) {
        archMapCtxNodeIdx_ = hoveredIdx;
        archMapSelectedNodeId_ = archMapGraph_.nodes[static_cast<std::size_t>(hoveredIdx)].id;
        ImGui::OpenPopup("##am_node_ctx");
    }
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        if (archMapDragNodeIdx_ >= 0 && archMapDragNodeIdx_ < static_cast<int>(archMapGraph_.nodes.size())) {
            auto& dn = archMapGraph_.nodes[static_cast<std::size_t>(archMapDragNodeIdx_)];
            dn.x += io.MouseDelta.x / archMapZoom_;
            dn.y += io.MouseDelta.y / archMapZoom_;
            dn.pinned = true;
        } else if (surfaceHovered) {
            archMapPanX_ += io.MouseDelta.x;
            archMapPanY_ += io.MouseDelta.y;
        }
    } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        archMapDragNodeIdx_ = -1;
    }
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) && surfaceHovered) {
        archMapPanX_ += io.MouseDelta.x;
        archMapPanY_ += io.MouseDelta.y;
    }

    // Draw bezier edges
    const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 3.4f);
    for (const auto& e : archMapGraph_.edges) {
        auto itA = idToIdx.find(e.fromId);
        auto itB = idToIdx.find(e.toId);
        if (itA == idToIdx.end() || itB == idToIdx.end()) continue;
        const auto& a = archMapGraph_.nodes[static_cast<std::size_t>(itA->second)];
        const auto& b = archMapGraph_.nodes[static_cast<std::size_t>(itB->second)];
        const bool dim = !nbrs.empty() && (!nbrs.count(a.id) || !nbrs.count(b.id));
        const ImVec2 p0 = worldToScreen(a.x + 166.0f, a.y + 18.0f);
        const ImVec2 p3 = worldToScreen(b.x, b.y + 18.0f);
        const float ctrl = std::max(36.0f, std::fabs(p3.x - p0.x) * 0.42f);
        ImU32 col = e.isCycle ? IM_COL32(255, 58, 86, dim ? 45 : static_cast<int>(180 + 70 * pulse))
                  : e.isDebugHot ? IM_COL32(244, 196, 78, dim ? 55 : 235)
                  : IM_COL32(102, 134, 174, dim ? 28 : 165);
        dl->AddBezierCubic(p0, ImVec2(p0.x + ctrl, p0.y), ImVec2(p3.x - ctrl, p3.y), p3,
                           col, (e.isCycle || e.isDebugHot) ? 2.2f : 1.3f);
    }

    // Draw nodes
    for (int i = 0; i < static_cast<int>(archMapGraph_.nodes.size()); ++i) {
        const auto& n = archMapGraph_.nodes[static_cast<std::size_t>(i)];
        std::string lblLow = n.label;
        std::transform(lblLow.begin(), lblLow.end(), lblLow.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool filteredOut = !filterLow.empty() && lblLow.find(filterLow) == std::string::npos;
        const bool dim = filteredOut || (!nbrs.empty() && !nbrs.count(n.id));
        const bool sel = (n.id == archMapSelectedNodeId_);

        const ImVec2 p0 = worldToScreen(n.x, n.y);
        const ImVec2 p1(p0.x + nw, p0.y + nh);
        if (p1.x < canvasMin.x || p0.x > canvasMax.x || p1.y < canvasMin.y || p0.y > canvasMax.y) continue;

        // Heat halo for churn/diagnostics/debug
        if (!dim && (n.diagCount > 0 || n.churnScore >= 8 || n.debugFrameIndex >= 0)) {
            const ImU32 halo = (n.diagCount > 0) ? IM_COL32(228, 52, 72, 52)
                             : (n.debugFrameIndex >= 0) ? IM_COL32(244, 196, 78, 60)
                             : IM_COL32(236, 130, 52, 42);
            dl->AddRectFilled(ImVec2(p0.x - 4, p0.y - 4), ImVec2(p1.x + 4, p1.y + 4), halo, 8.0f);
        }

        const ImU32 fill = dim ? IM_COL32(18, 22, 30, 120) : IM_COL32(21, 26, 36, 245);
        const ImU32 rim = sel ? palette::kGold
                        : (n.diagCount > 0) ? palette::kCrimsonHot
                        : (n.debugFrameIndex >= 0) ? palette::kGold
                        : (n.kind == zd::extensions::MapNodeKind::Target) ? palette::kIceBlue
                        : (n.kind == zd::extensions::MapNodeKind::Symbol) ? palette::kAmethyst
                        : IM_COL32(82, 98, 122, dim ? 80 : 210);
        dl->AddRectFilled(p0, p1, fill, 6.0f * archMapZoom_);
        dl->AddRect(p0, p1, rim, 6.0f * archMapZoom_, 0, sel ? 2.2f : 1.3f);

        if (archMapZoom_ >= 0.45f) {
            std::string shortLbl = n.label;
            if (shortLbl.size() > 20) shortLbl = shortLbl.substr(0, 19) + "~";
            dl->AddText(ImVec2(p0.x + 8.0f * archMapZoom_, p0.y + 9.0f * archMapZoom_),
                        dim ? IM_COL32(130, 140, 155, 110) : palette::kIvory, shortLbl.c_str());
        }
    }

    // Double-click to open file
    if (hoveredIdx >= 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        const auto& n = archMapGraph_.nodes[static_cast<std::size_t>(hoveredIdx)];
        if (!n.filePath.empty()) {
            openFileAtLocation(n.filePath, std::max(1, n.line), 1);
            showArchMapCanvas_ = false;
        }
    }

    // Hover metric tooltip
    if (hoveredIdx >= 0) {
        const auto& n = archMapGraph_.nodes[static_cast<std::size_t>(hoveredIdx)];
        ImGui::SetTooltip("%s\nGroup: %s\nChurn: %d  |  Diags: %d  |  TODOs: %d\nDouble-click to open  •  Right-click for actions",
                          n.label.c_str(), n.group.c_str(), n.churnScore, n.diagCount, n.todoCount);
    }

    // Right-click node context menu (ties directly into Mission Runner & Diff Canvas!)
    if (ImGui::BeginPopup("##am_node_ctx")) {
        if (archMapCtxNodeIdx_ >= 0 && archMapCtxNodeIdx_ < static_cast<int>(archMapGraph_.nodes.size())) {
            const auto n = archMapGraph_.nodes[static_cast<std::size_t>(archMapCtxNodeIdx_)];
            ImGui::TextColored(palette::goldVec(), "%s", n.label.c_str());
            ImGui::Separator();
            if (!n.filePath.empty() && ImGui::MenuItem("Open File")) {
                openFileAtLocation(n.filePath, std::max(1, n.line), 1);
                showArchMapCanvas_ = false;
            }
            if (!n.filePath.empty() && ImGui::MenuItem("Start Agent Mission on Node...")) {
                std::error_code ec;
                const auto rel = workspaceRoot_.empty() ? std::filesystem::path(n.filePath).filename()
                                                        : std::filesystem::relative(n.filePath, workspaceRoot_, ec);
                openNewMissionWithGoal("Improve " + n.label,
                                       "Analyze and fix/refactor " + rel.generic_string() +
                                           (n.diagCount > 0 ? " (has diagnostics)" : ""),
                                       rel.generic_string());
            }
            if (!n.filePath.empty() && ImGui::MenuItem("Open Git Diff")) {
                std::error_code ec;
                const auto rel = workspaceRoot_.empty() ? std::filesystem::path(n.filePath).filename()
                                                        : std::filesystem::relative(n.filePath, workspaceRoot_, ec);
                openDiffForFile(rel.generic_string());
                showArchMapCanvas_ = false;
            }
        }
        ImGui::EndPopup();
    }

    // Corner overview minimap
    if (!archMapGraph_.nodes.empty() && canvasSz.x > 320.0f && canvasSz.y > 220.0f) {
        const float mmW = 140.0f, mmH = 88.0f;
        const ImVec2 mmA(canvasMax.x - mmW - 12.0f, canvasMax.y - mmH - 12.0f);
        const ImVec2 mmB(mmA.x + mmW, mmA.y + mmH);
        dl->AddRectFilled(mmA, mmB, IM_COL32(8, 11, 16, 215), 5.0f);
        dl->AddRect(mmA, mmB, palette::kSteel, 5.0f);
        float maxX = 400.0f, maxY = 300.0f;
        for (const auto& n : archMapGraph_.nodes) {
            maxX = std::max(maxX, n.x + 170.0f);
            maxY = std::max(maxY, n.y + 40.0f);
        }
        for (const auto& n : archMapGraph_.nodes) {
            const float mx = mmA.x + 6.0f + (n.x / maxX) * (mmW - 12.0f);
            const float my = mmA.y + 6.0f + (n.y / maxY) * (mmH - 12.0f);
            const ImU32 mc = (n.diagCount > 0) ? palette::kCrimsonHot
                           : (n.debugFrameIndex >= 0) ? palette::kGold
                           : (n.id == archMapSelectedNodeId_) ? palette::kCyan : palette::kAsh;
            dl->AddCircleFilled(ImVec2(mx, my), 2.3f, mc);
        }
    }

    dl->PopClipRect();
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

} // namespace zd::ui
