// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/ide_shell.hpp"
#include "ui/ide_shell_internal.hpp"
#include "ui/theme.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

namespace zd::ui {

namespace {

std::vector<std::string> splitWhitespaceArgs(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    bool inQuotes = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '"') {
            inQuotes = !inQuotes;
        } else if (!inQuotes && (c == ' ' || c == '\t')) {
            if (!cur.empty()) {
                out.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

std::string joinArgs(const std::vector<std::string>& args) {
    std::string out;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i > 0) out.push_back(' ');
        if (args[i].find(' ') != std::string::npos) out += "\"" + args[i] + "\"";
        else out += args[i];
    }
    return out;
}

void drawAccentHeader(const char* title, const char* hint, ImU32 color) {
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

} // namespace

void IdeShell::renderMemRegsModal() {
    if (!showMemRegsModal_) return;

    // Drain any async DAP evaluation payloads
    {
        std::string pendingMem;
        std::string pendingRegs;
        bool hasMem = false;
        bool hasRegs = false;
        {
            std::lock_guard<std::mutex> lock(memRegsMutex_);
            if (!memRegsPendingMem_.empty()) {
                pendingMem = std::move(memRegsPendingMem_);
                memRegsPendingMem_.clear();
                hasMem = true;
            }
            if (!memRegsPendingRegs_.empty()) {
                pendingRegs = std::move(memRegsPendingRegs_);
                memRegsPendingRegs_.clear();
                hasRegs = true;
            }
        }
        if (hasMem) {
            std::snprintf(memDumpInputBuf_, sizeof(memDumpInputBuf_), "%s", pendingMem.c_str());
            memPrevBytes_ = memCurrBytes_;
            memCurrBytes_ = zd::extensions::MemRegsInspector::parseHexDumpBytes(pendingMem, &memBaseAddr_);
            memDiffMask_ = zd::extensions::MemRegsInspector::diffBytes(memPrevBytes_, memCurrBytes_);
            if (memSelectedOffset_ >= static_cast<int>(memCurrBytes_.size())) memSelectedOffset_ = 0;
        }
        if (hasRegs) {
            std::snprintf(regsInputBuf_, sizeof(regsInputBuf_), "%s", pendingRegs.c_str());
            memRegsSnapshots_ = zd::extensions::MemRegsInspector::parseRegisters(pendingRegs, memRegsSnapshots_);
        }
    }

    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(1020.0f, 680.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);

    if (!ImGui::Begin("Memory & Register Inspector (zd.debug.mem_regs)", &showMemRegsModal_)) {
        ImGui::End();
        return;
    }
    drawAccentHeader("MEMORY & REGISTER INSPECTOR",
                     dap_.isRunning() ? "DAP Live Connected" : "Offline / Paste Dump Mode",
                     palette::kCrimson);

    // Controls bar
    ImGui::SetNextItemWidth(220.0f);
    ImGui::InputTextWithHint("##mr_expr", "Address or expr (e.g. &buf)", memExprBuf_, sizeof(memExprBuf_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(76.0f);
    ImGui::InputInt("Bytes##mr", &memByteCount_, 16, 64);
    memByteCount_ = std::clamp(memByteCount_, 16, 1024);
    ImGui::SameLine();
    if (ImGui::Button("Eval Mem in DAP")) {
        if (!dap_.isRunning()) {
            pushToast("Start a debug session (F5) to evaluate live memory", ToastKind::Warning);
        } else {
            const std::string expr = memExprBuf_[0] ? memExprBuf_ : "$sp";
            const std::string cmd = "memory read -c " + std::to_string(memByteCount_) + " " + expr;
            std::int64_t frameId = 0;
            {
                std::lock_guard<std::mutex> lock(dapEventsMutex_);
                frameId = activeFrameId_;
            }
            dap_.evaluateExpression(cmd, frameId, "repl", [this](bool ok, const nlohmann::json& resp) {
                auto entry = zd::debug::DapClient::parseEvaluateResponse("mem", ok, resp);
                std::lock_guard<std::mutex> lock(memRegsMutex_);
                memRegsPendingMem_ = entry.value;
            });
            pushToast("Requested memory read via DAP: " + expr, ToastKind::Info);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Eval Regs in DAP")) {
        if (!dap_.isRunning()) {
            pushToast("Start a debug session (F5) to read live registers", ToastKind::Warning);
        } else {
            std::int64_t frameId = 0;
            {
                std::lock_guard<std::mutex> lock(dapEventsMutex_);
                frameId = activeFrameId_;
            }
            dap_.evaluateExpression("register read", frameId, "repl", [this](bool ok, const nlohmann::json& resp) {
                auto entry = zd::debug::DapClient::parseEvaluateResponse("regs", ok, resp);
                std::lock_guard<std::mutex> lock(memRegsMutex_);
                memRegsPendingRegs_ = entry.value;
            });
            pushToast("Requested register read via DAP", ToastKind::Info);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Pin Watch")) {
        if (memExprBuf_[0]) {
            zd::extensions::MemoryWatchPin pin;
            pin.label = memExprBuf_;
            pin.exprOrAddress = memExprBuf_;
            pin.byteCount = static_cast<std::size_t>(memByteCount_);
            memRegsInspector_.addPin(std::move(pin));
            if (!workspaceRoot_.empty()) {
                std::string err;
                memRegsInspector_.savePins(workspaceRoot_ / ".zerodeaths" / "mem_pins.json",
                                           preservation_, opCoordinator_, &pulse_, &err);
            }
        }
    }

    ImGui::Spacing();
    if (ImGui::BeginTabBar("##mr_tabs")) {
        if (ImGui::BeginTabItem("Hex + ASCII Dump")) {
            if (ImGui::CollapsingHeader("Paste / Edit Raw Hex Dump")) {
                ImGui::InputTextMultiline("##mr_raw_hex", memDumpInputBuf_, sizeof(memDumpInputBuf_),
                                          ImVec2(-1, 90));
                if (ImGui::Button("Parse & Diff Hex")) {
                    memPrevBytes_ = memCurrBytes_;
                    memCurrBytes_ = zd::extensions::MemRegsInspector::parseHexDumpBytes(memDumpInputBuf_, &memBaseAddr_);
                    memDiffMask_ = zd::extensions::MemRegsInspector::diffBytes(memPrevBytes_, memCurrBytes_);
                    if (memSelectedOffset_ >= static_cast<int>(memCurrBytes_.size())) memSelectedOffset_ = 0;
                }
                ImGui::SameLine();
                if (ImGui::Button("Clear Snapshot Diff")) {
                    memPrevBytes_.clear();
                    memDiffMask_.assign(memCurrBytes_.size(), false);
                }
            }

            // Hex + ASCII grid
            ImGui::BeginChild("##mr_grid", ImVec2(0, -108.0f), ImGuiChildFlags_Borders);
            if (memCurrBytes_.empty()) {
                ImGui::TextDisabled("No memory bytes loaded. Click 'Eval Mem in DAP' or paste a hex dump above.");
            } else {
                const std::size_t rows = (memCurrBytes_.size() + 15) / 16;
                for (std::size_t r = 0; r < rows; ++r) {
                    const std::uint64_t rowAddr = memBaseAddr_ + r * 16;
                    ImGui::TextColored(ImVec4(0.65f, 0.70f, 0.80f, 1.0f), "0x%08llX:",
                                       static_cast<unsigned long long>(rowAddr));
                    ImGui::SameLine();
                    std::string ascii;
                    for (std::size_t c = 0; c < 16; ++c) {
                        const std::size_t idx = r * 16 + c;
                        if (idx >= memCurrBytes_.size()) {
                            ImGui::TextUnformatted("  ");
                            ascii.push_back(' ');
                        } else {
                            const std::uint8_t b = memCurrBytes_[idx];
                            const bool changed = (idx < memDiffMask_.size() && memDiffMask_[idx]);
                            const bool selected = (static_cast<int>(idx) == memSelectedOffset_);
                            char byteStr[8];
                            std::snprintf(byteStr, sizeof(byteStr), "%02X##%zu", b, idx);
                            if (selected) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.78f, 0.30f, 1.0f));
                            else if (changed) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.94f, 0.30f, 0.36f, 1.0f));
                            if (ImGui::Selectable(byteStr, selected, 0, ImVec2(22.0f, 0.0f))) {
                                memSelectedOffset_ = static_cast<int>(idx);
                            }
                            if (selected || changed) ImGui::PopStyleColor();
                            ascii.push_back(std::isprint(b) ? static_cast<char>(b) : '.');
                        }
                        if (c < 15) ImGui::SameLine(0.0f, c == 7 ? 10.0f : 4.0f);
                    }
                    ImGui::SameLine(0.0f, 14.0f);
                    ImGui::TextDisabled("|%s|", ascii.c_str());
                }
            }
            ImGui::EndChild();

            // Scalar decoder strip
            ImGui::BeginChild("##mr_scalars", ImVec2(0, 0), ImGuiChildFlags_Borders);
            if (!memCurrBytes_.empty() && memSelectedOffset_ >= 0 &&
                static_cast<std::size_t>(memSelectedOffset_) < memCurrBytes_.size()) {
                const auto sc = zd::extensions::MemRegsInspector::decodeAt(
                    memCurrBytes_, static_cast<std::size_t>(memSelectedOffset_));
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(palette::kGold),
                                   "Offset +0x%X (0x%llX)", memSelectedOffset_,
                                   static_cast<unsigned long long>(memBaseAddr_ + memSelectedOffset_));
                ImGui::Text("u8: %u (0x%02X)   u16: %u   u32: %u   i32: %d",
                            sc.u8, sc.u8, sc.u16, sc.u32, sc.i32);
                ImGui::Text("u64: %llu (0x%llX)   f32: %.6g   f64: %.10g",
                            static_cast<unsigned long long>(sc.u64),
                            static_cast<unsigned long long>(sc.u64), sc.f32, sc.f64);
            } else {
                ImGui::TextDisabled("Click any byte in the grid to decode little-endian scalars (u8/u16/u32/i32/u64/f32/f64).");
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Registers")) {
            if (ImGui::CollapsingHeader("Paste / Edit Raw Register Output")) {
                ImGui::InputTextMultiline("##mr_raw_regs", regsInputBuf_, sizeof(regsInputBuf_),
                                          ImVec2(-1, 90));
                if (ImGui::Button("Parse & Diff Regs")) {
                    memRegsSnapshots_ = zd::extensions::MemRegsInspector::parseRegisters(
                        regsInputBuf_, memRegsSnapshots_);
                }
            }
            if (ImGui::BeginTable("##mr_regs_tbl", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Register", ImGuiTableColumnFlags_WidthFixed, 120.0f);
                ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Delta", ImGuiTableColumnFlags_WidthFixed, 90.0f);
                ImGui::TableHeadersRow();
                for (const auto& r : memRegsSnapshots_) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(r.name.c_str());
                    ImGui::TableSetColumnIndex(1);
                    if (r.changed) ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.30f, 1.0f), "%s", r.valueHex.c_str());
                    else ImGui::TextUnformatted(r.valueHex.c_str());
                    ImGui::TableSetColumnIndex(2);
                    if (r.changed) ImGui::TextColored(ImVec4(0.94f, 0.30f, 0.36f, 1.0f), "CHANGED");
                    else ImGui::TextDisabled("-");
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Pinned Watches")) {
            const auto& pins = memRegsInspector_.pins();
            if (pins.empty()) {
                ImGui::TextDisabled("No pinned memory watches yet. Use 'Pin Watch' above.");
            }
            int removeIdx = -1;
            for (std::size_t i = 0; i < pins.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                ImGui::Text("%s  (%s, %zu bytes)", pins[i].label.c_str(),
                            pins[i].exprOrAddress.c_str(), pins[i].byteCount);
                ImGui::SameLine();
                if (ImGui::SmallButton("Load")) {
                    std::snprintf(memExprBuf_, sizeof(memExprBuf_), "%s", pins[i].exprOrAddress.c_str());
                    memByteCount_ = static_cast<int>(pins[i].byteCount);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Remove")) removeIdx = static_cast<int>(i);
                ImGui::PopID();
            }
            if (removeIdx >= 0) {
                memRegsInspector_.removePin(static_cast<std::size_t>(removeIdx));
                if (!workspaceRoot_.empty()) {
                    std::string err;
                    memRegsInspector_.savePins(workspaceRoot_ / ".zerodeaths" / "mem_pins.json",
                                               preservation_, opCoordinator_, &pulse_, &err);
                }
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::End();
}

void IdeShell::renderFaultTimelineModal() {
    if (!showFaultTimelineModal_) return;
    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(960.0f, 660.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);

    if (!ImGui::Begin("Fault Timeline & Self-Heal Fixer (zd.quality.fault_timeline)", &showFaultTimelineModal_)) {
        ImGui::End();
        return;
    }
    drawAccentHeader("FAULT TIMELINE & SELF-HEAL FIXER",
                     "ASan / UBSan / TSan / MSan / SEH / LLDB", palette::kCrimson);

    if (ImGui::CollapsingHeader("Ingest Crash or Sanitizer Log", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::InputTextMultiline("##ft_log", faultLogInputBuf_, sizeof(faultLogInputBuf_), ImVec2(-1, 110));
        if (ImGui::Button("Classify & Add to Timeline")) {
            const auto parsed = zd::extensions::FaultTimeline::parseAndClassify(faultLogInputBuf_);
            if (parsed.empty()) {
                pushToast("No recognized sanitizer or crash signature found in log", ToastKind::Warning);
            } else {
                for (const auto& r : parsed) faultTimeline_.ingest(r, &pulse_);
                if (!workspaceRoot_.empty()) {
                    std::string err;
                    faultTimeline_.saveToFile(workspaceRoot_ / ".zerodeaths" / "fault_timeline.json",
                                              preservation_, opCoordinator_, &pulse_, &err);
                }
                pushToast("Classified " + std::to_string(parsed.size()) + " fault(s)", ToastKind::Success);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Timeline")) {
            faultTimeline_.clear();
            if (!workspaceRoot_.empty()) {
                std::string err;
                faultTimeline_.saveToFile(workspaceRoot_ / ".zerodeaths" / "fault_timeline.json",
                                          preservation_, opCoordinator_, &pulse_, &err);
            }
        }
    }

    ImGui::Spacing();
    ImGui::BeginChild("##ft_list", ImVec2(0, 0), ImGuiChildFlags_Borders);
    const auto& recs = faultTimeline_.records();
    if (recs.empty()) {
        ImGui::TextDisabled("No faults recorded yet. Paste a crash/sanitizer trace above to classify and self-heal.");
    }
    for (std::size_t i = 0; i < recs.size(); ++i) {
        const auto& r = recs[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::BeginChild("##ft_card", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
        const ImVec4 sevCol = (r.severity == "critical") ? ImVec4(0.95f, 0.28f, 0.34f, 1.0f)
                            : (r.severity == "warning") ? ImVec4(0.95f, 0.78f, 0.30f, 1.0f)
                                                        : ImVec4(0.96f, 0.55f, 0.26f, 1.0f);
        ImGui::TextColored(sevCol, "[%s] %s  (x%d)", r.severity.c_str(), r.kind.c_str(), r.occurrences);
        ImGui::TextWrapped("%s", r.summary.c_str());
        if (!r.file.empty()) {
            ImGui::TextDisabled("Location: %s:%d", r.file.c_str(), r.line);
            ImGui::SameLine();
            if (ImGui::SmallButton("Jump to Source")) {
                std::filesystem::path target(r.file);
                if (target.is_relative() && !workspaceRoot_.empty()) target = workspaceRoot_ / target;
                openFileAtLocation(target, std::max(1, r.line), 1);
            }
            ImGui::SameLine();
        }
        if (ImGui::SmallButton("Launch Fix Mission")) {
            const std::string title = "Fix " + r.kind + (r.file.empty() ? "" : " in " + std::filesystem::path(r.file).filename().string());
            const std::string prompt = zd::extensions::FaultTimeline::buildFixMissionPrompt(r);
            openNewMissionWithGoal(title, prompt, r.file);
        }
        ImGui::EndChild();
        ImGui::Spacing();
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::End();
}

void IdeShell::renderBuildOptModal() {
    if (!showBuildOptModal_) return;
    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(980.0f, 660.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);

    if (!ImGui::Begin("C++ Header Optimizer & PCH/Unity Studio (zd.cpp.build_opt)", &showBuildOptModal_)) {
        ImGui::End();
        return;
    }
    drawAccentHeader("C++ HEADER OPTIMIZER & PCH/UNITY STUDIO",
                     "Include Fan-In, Public Heavy Headers & Unity Advisor", palette::kGold);

    ImGui::SetNextItemWidth(110.0f);
    ImGui::InputInt("PCH Threshold", &buildOptPchThreshold_);
    buildOptPchThreshold_ = std::clamp(buildOptPchThreshold_, 2, 50);
    ImGui::SameLine();
    if (ImGui::Button("Analyze Workspace")) {
        if (workspaceRoot_.empty()) {
            pushToast("Open a workspace first", ToastKind::Warning);
        } else {
            std::vector<std::filesystem::path> files;
            files.reserve(workspaceFileCache_.size());
            for (const auto& f : workspaceFileCache_) files.push_back(f.fullPath);
            buildOptReport_ = buildOptimizer_.analyzeWorkspace(
                workspaceRoot_, files, opCoordinator_, &pulse_, buildOptPchThreshold_);
            pushToast("Scanned " + std::to_string(buildOptReport_.filesScanned) + " C/C++ file(s)",
                      ToastKind::Success);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Copy CMake Snippet") && !buildOptReport_.generatedPchCmake.empty()) {
        ImGui::SetClipboardText(buildOptReport_.generatedPchCmake.c_str());
        pushToast("Copied zd_pch.cmake snippet to clipboard", ToastKind::Info);
    }
    ImGui::SameLine();
    if (ImGui::Button("Write cmake/zd_pch.cmake (WAL)") && !buildOptReport_.generatedPchCmake.empty()) {
        if (!workspaceRoot_.empty()) {
            std::string err;
            const auto out = workspaceRoot_ / "cmake" / "zd_pch.cmake";
            if (buildOptimizer_.writePchCmake(out, buildOptReport_.generatedPchCmake,
                                              preservation_, opCoordinator_, &pulse_, &err)) {
                pushToast("Saved " + out.generic_string() + " atomically", ToastKind::Success);
            } else {
                pushToast("Write failed: " + err, ToastKind::Error);
            }
        }
    }

    ImGui::TextDisabled("Files scanned: %d  |  Top headers: %zu  |  Heavy public warnings: %zu  |  Unity groups: %zu",
                        buildOptReport_.filesScanned, buildOptReport_.topHeaders.size(),
                        buildOptReport_.publicWarnings.size(), buildOptReport_.unityGroups.size());
    ImGui::Spacing();

    if (ImGui::BeginTabBar("##bo_tabs")) {
        if (ImGui::BeginTabItem("PCH Candidates & Fan-In")) {
            if (ImGui::BeginTable("##bo_hdr_tbl", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Header", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Includes", ImGuiTableColumnFlags_WidthFixed, 80.0f);
                ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, 100.0f);
                ImGui::TableSetupColumn("PCH Advice", ImGuiTableColumnFlags_WidthFixed, 110.0f);
                ImGui::TableHeadersRow();
                for (const auto& h : buildOptReport_.topHeaders) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(h.header.c_str());
                    ImGui::TableSetColumnIndex(1);
                    ImGui::Text("%d", h.includeCount);
                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextDisabled(h.isStdHeader ? (h.isHeavyHeader ? "std (heavy)" : "std")
                                                      : (h.isHeavyHeader ? "heavy" : "local"));
                    ImGui::TableSetColumnIndex(3);
                    if (h.recommendPch) ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.30f, 1.0f), "ADD TO PCH");
                    else ImGui::TextDisabled("-");
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Heavy Public Header Warnings")) {
            ImGui::BeginChild("##bo_pub", ImVec2(0, 0), ImGuiChildFlags_Borders);
            if (buildOptReport_.publicWarnings.empty()) {
                ImGui::TextDisabled("No heavy public header warnings found (or click Analyze Workspace).");
            }
            for (const auto& w : buildOptReport_.publicWarnings) {
                ImGui::TextColored(ImVec4(0.94f, 0.30f, 0.36f, 1.0f), "%s:%d", w.publicHeader.c_str(), w.line);
                ImGui::SameLine();
                ImGui::Text("includes heavy <%s>", w.heavyInclude.c_str());
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Unity Build Groups")) {
            ImGui::BeginChild("##bo_unity", ImVec2(0, 0), ImGuiChildFlags_Borders);
            if (buildOptReport_.unityGroups.empty()) {
                ImGui::TextDisabled("No directories with >= 3 C/C++ source files found.");
            }
            for (const auto& g : buildOptReport_.unityGroups) {
                ImGui::BeginChild(g.directory.c_str(), ImVec2(0, 0),
                                  ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(palette::kGold), "%s (%zu TUs)",
                                   g.directory.c_str(), g.sourceFiles.size());
                for (const auto& sf : g.sourceFiles) ImGui::BulletText("%s", sf.c_str());
                ImGui::EndChild();
                ImGui::Spacing();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Generated zd_pch.cmake")) {
            ImGui::BeginChild("##bo_cmake", ImVec2(0, 0), ImGuiChildFlags_Borders);
            ImGui::TextUnformatted(buildOptReport_.generatedPchCmake.empty()
                                       ? "// Run 'Analyze Workspace' to generate cmake/zd_pch.cmake."
                                       : buildOptReport_.generatedPchCmake.c_str());
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::End();
}

void IdeShell::tickPipelines() {
    if (activePipelineFuture_.has_value() &&
        activePipelineFuture_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const bool ok = activePipelineFuture_->get();
        activePipelineFuture_.reset();
        pipelineCancelFlag_.store(false);
        pushToast(ok ? "Automation pipeline succeeded" : "Automation pipeline finished with errors",
                  ok ? ToastKind::Success : ToastKind::Warning);
    }
}

void IdeShell::renderPipelinesModal() {
    if (!showPipelinesModal_) return;
    shell_internal::drawModalBackdrop(0.54f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz = shell_internal::clampModalSize(960.0f, 660.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);

    if (!ImGui::Begin("Multi-Step Automation Pipelines (zd.tasks.pipelines)", &showPipelinesModal_)) {
        ImGui::End();
        return;
    }
    drawAccentHeader("MULTI-STEP AUTOMATION PIPELINES",
                     activePipelineFuture_.has_value() ? "Running..." : "Idle",
                     palette::kCrimson);

    auto& pipes = pipelineRunner_.pipelines();
    if (pipes.empty()) pipelineRunner_.seedBuiltins();
    selectedPipelineIdx_ = std::clamp(selectedPipelineIdx_, 0, std::max(0, static_cast<int>(pipes.size()) - 1));
    const bool isRunning = activePipelineFuture_.has_value();

    // Left selector pane
    ImGui::BeginChild("##pl_left", ImVec2(240.0f, 0.0f), ImGuiChildFlags_Borders);
    for (int i = 0; i < static_cast<int>(pipes.size()); ++i) {
        if (ImGui::Selectable(pipes[i].name.c_str(), selectedPipelineIdx_ == i)) {
            selectedPipelineIdx_ = i;
        }
    }
    ImGui::Separator();
    ImGui::BeginDisabled(isRunning);
    if (ImGui::Button("+ New Pipeline", ImVec2(-1, 0))) {
        zd::extensions::AutomationPipeline np;
        np.id = "custom-" + std::to_string(pipes.size() + 1);
        np.name = "Custom Pipeline " + std::to_string(pipes.size() + 1);
        np.stopOnError = true;
        pipelineRunner_.upsertPipeline(std::move(np));
        selectedPipelineIdx_ = static_cast<int>(pipes.size()) - 1;
    }
    ImGui::EndDisabled();
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##pl_right", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    if (!pipes.empty()) {
        auto& cur = pipes[selectedPipelineIdx_];
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(palette::kGold), "%s", cur.name.c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(isRunning);
        ImGui::Checkbox("Stop on Error", &cur.stopOnError);
        ImGui::EndDisabled();

        if (!isRunning) {
            if (ImGui::Button("Run Pipeline")) {
                pipelineCancelFlag_.store(false);
                const std::string pid = cur.id;
                const auto cwd = workspaceRoot_;
                activePipelineFuture_ = std::async(std::launch::async, [this, pid, cwd]() {
                    return pipelineRunner_.runPipeline(pid, cwd, opCoordinator_, &pipelineCancelFlag_, &pulse_);
                });
            }
        } else {
            if (ImGui::Button("Cancel")) {
                pipelineCancelFlag_.store(true);
            }
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(isRunning);
        if (ImGui::Button("Save Pipelines (WAL)") && !workspaceRoot_.empty()) {
            std::string err;
            if (pipelineRunner_.saveToFile(workspaceRoot_ / ".zerodeaths" / "pipelines.json",
                                           preservation_, opCoordinator_, &pulse_, &err)) {
                pushToast("Saved pipelines.json atomically via WAL", ToastKind::Success);
            } else {
                pushToast("Save failed: " + err, ToastKind::Error);
            }
        }
        ImGui::EndDisabled();

        ImGui::Separator();
        int moveUp = -1, moveDown = -1, removeIdx = -1;
        ImGui::BeginDisabled(isRunning);
        for (int i = 0; i < static_cast<int>(cur.steps.size()); ++i) {
            auto& st = cur.steps[i];
            ImGui::PushID(i);
            ImGui::BeginChild("##pl_step", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
            const char* badge = !st.ran ? "PENDING" : (st.passed ? "PASS" : "FAIL");
            const ImVec4 col = !st.ran ? ImVec4(0.65f, 0.70f, 0.78f, 1.0f)
                             : (st.passed ? ImVec4(0.30f, 0.85f, 0.45f, 1.0f)
                                          : ImVec4(0.95f, 0.28f, 0.34f, 1.0f));
            ImGui::TextColored(col, "[%s] %d. %s", badge, i + 1, st.label.c_str());
            if (st.ran) {
                ImGui::SameLine();
                ImGui::TextDisabled("  (rc=%d, %.2fs)", st.lastExitCode, st.lastDurationSec);
            }
            ImGui::TextDisabled("  %s %s", st.executable.c_str(), joinArgs(st.args).c_str());
            if (ImGui::SmallButton("Up") && i > 0) moveUp = i;
            ImGui::SameLine();
            if (ImGui::SmallButton("Down") && i + 1 < static_cast<int>(cur.steps.size())) moveDown = i;
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete")) removeIdx = i;
            if (!st.lastOutputTail.empty() && ImGui::CollapsingHeader("Output Tail")) {
                ImGui::TextWrapped("%s", st.lastOutputTail.c_str());
            }
            ImGui::EndChild();
            ImGui::PopID();
        }
        if (moveUp > 0) std::swap(cur.steps[moveUp], cur.steps[moveUp - 1]);
        if (moveDown >= 0 && moveDown + 1 < static_cast<int>(cur.steps.size())) {
            std::swap(cur.steps[moveDown], cur.steps[moveDown + 1]);
        }
        if (removeIdx >= 0) {
            cur.steps.erase(cur.steps.begin() + removeIdx);
        }

        ImGui::Separator();
        ImGui::TextUnformatted("Add Step");
        ImGui::SetNextItemWidth(160.0f);
        ImGui::InputTextWithHint("##pl_s_lbl", "Label", pipelineNewStepLabel_, sizeof(pipelineNewStepLabel_));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110.0f);
        ImGui::InputTextWithHint("##pl_s_exe", "Executable", pipelineNewStepExe_, sizeof(pipelineNewStepExe_));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-90.0f);
        ImGui::InputTextWithHint("##pl_s_args", "Args (space-separated)", pipelineNewStepArgs_, sizeof(pipelineNewStepArgs_));
        ImGui::SameLine();
        if (ImGui::Button("Add") && pipelineNewStepExe_[0]) {
            zd::extensions::PipelineStep st;
            st.label = pipelineNewStepLabel_[0] ? pipelineNewStepLabel_ : pipelineNewStepExe_;
            st.executable = pipelineNewStepExe_;
            st.args = splitWhitespaceArgs(pipelineNewStepArgs_);
            cur.steps.push_back(std::move(st));
            pipelineNewStepLabel_[0] = '\0';
            pipelineNewStepExe_[0] = '\0';
            pipelineNewStepArgs_[0] = '\0';
        }
        ImGui::EndDisabled();
    }
    ImGui::EndChild();
    ImGui::End();
}

} // namespace zd::ui
