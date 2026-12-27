// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "cpp/cpp_tools.hpp"
#include "ui/ide_shell.hpp"
#include "ui/ide_shell_internal.hpp"
#include "ui/theme.hpp"
#include "workbench.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace zd::ui {

namespace {
constexpr ImU32 kCrimson = palette::kCrimson;
constexpr ImU32 kSteel   = palette::kSteel;
constexpr ImU32 kBone    = palette::kBone;
constexpr ImU32 kAsh     = palette::kAsh;
constexpr ImU32 kGold    = palette::kGold;
constexpr ImU32 kEmerald = palette::kEmerald;
constexpr ImU32 kCyan    = palette::kCyan;
constexpr ImU32 kIvory   = palette::kIvory;
} // namespace

void IdeShell::renderSidebarExtensions() {
    ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "FOUNDRY & RESOLVE");
    ImGui::Separator();

    if (ImGui::Button("Analyze Conflicts")) runConflictAnalysis();
    ImGui::SameLine();
    if (ImGui::Button("Rescan SDKs")) {
        toolchainInv_.scan();
        publishToolchainDiagnostics();
        pushToast("Toolchain inventory updated", ToastKind::Info);
    }

    ImGui::TextColored(lastPlan_.valid ? ImVec4(0.37f, 0.85f, 0.51f, 1.0f)
                                       : ImVec4(0.95f, 0.32f, 0.35f, 1.0f),
                       "%s", lastPlan_.rawSummary.c_str());
    for (const auto& issue : extManager_.lastScanIssues()) {
        ImGui::TextColored(palette::goldVec(), "Extension issue: %s", issue.message.c_str());
    }

    if (ImGui::CollapsingHeader("Extensions", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##zd_ext_filter", "Filter extensions...", extFilterBuf_, sizeof(extFilterBuf_));
        static const char* kKinds[] = {"All", "UI", "Tool", "Anlz", "Core"};
        for (int ki = 0; ki < 5; ++ki) {
            if (ki > 0) wrapBeforeButton(kKinds[ki]);
            const bool active = (extKindFilter_ == ki);
            if (active) ImGui::PushStyleColor(ImGuiCol_Button, palette::crimsonVec(0.85f));
            if (ImGui::SmallButton(kKinds[ki])) extKindFilter_ = ki;
            if (active) ImGui::PopStyleColor();
        }
        std::string efLow = extFilterBuf_;
        std::transform(efLow.begin(), efLow.end(), efLow.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (beginHiddenScroll("##zd_ext_scroll", ImVec2(0, 270.0f), true)) {
        for (const auto& m : extManager_.manifests()) {
            if (extKindFilter_ == 1 && m.kind != zd::extensions::ExtensionKind::IdeFeature) continue;
            if (extKindFilter_ == 2 &&
                m.kind != zd::extensions::ExtensionKind::ToolIntegration &&
                m.kind != zd::extensions::ExtensionKind::BuildProvider) continue;
            if (extKindFilter_ == 3 && m.kind != zd::extensions::ExtensionKind::Analyzer) continue;
            if (extKindFilter_ == 4 &&
                m.kind != zd::extensions::ExtensionKind::CompilerToolchain &&
                m.kind != zd::extensions::ExtensionKind::Sdk &&
                m.kind != zd::extensions::ExtensionKind::LanguageService &&
                m.kind != zd::extensions::ExtensionKind::Debugger &&
                m.kind != zd::extensions::ExtensionKind::AiProvider) continue;
            if (!efLow.empty()) {
                std::string hay = m.displayName + " " + m.id;
                std::transform(hay.begin(), hay.end(), hay.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (hay.find(efLow) == std::string::npos) continue;
            }
            bool en = (m.state == zd::extensions::LifecycleState::Enabled);
            if (ImGui::Checkbox((m.displayName + "##ex_" + m.id).c_str(), &en)) {
                extManager_.setEnabled(m.id, en);
                runConflictAnalysis();
            }
            ImGui::SameLine();
            ImGui::TextDisabled("[%s]", zd::extensions::extensionKindLabel(m.kind));
            const bool gatedLocked = zd::licensing::LicenseManager::isExtensionGated(m.id) &&
                                     !licenseMgr_.canUseExtension(m.id);
            if (gatedLocked) {
                wrapBeforeButton("PRO");
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.30f, 0.08f, 0.90f));
                if (ImGui::SmallButton(("PRO##lg_" + m.id).c_str())) {
                    showLicenseModalMgr_ = true;
                    pushToast("Paid license required for " + m.displayName, ToastKind::Warning);
                }
                ImGui::PopStyleColor();
            } else if (m.id == zd::extensions::LanguagePack::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_lp");
                if (ImGui::SmallButton("Open##ext_open_lp")) {
                    languagePack_.probeInstalled(opCoordinator_, &pulse_);
                    showLanguagesModal_ = true;
                }
            } else if (m.id == zd::extensions::SnippetManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_sn");
                if (ImGui::SmallButton("Open##ext_open_sn")) showSnippetsModal_ = true;
            } else if (m.id == zd::extensions::TaskRunner::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_tk");
                if (ImGui::SmallButton("Open##ext_open_tk")) showTasksModal_ = true;
            } else if (m.id == zd::extensions::BookmarkManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_bm");
                if (ImGui::SmallButton("Open##ext_open_bm")) showBookmarksModal_ = true;
            } else if (m.id == zd::extensions::TodoScanner::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_td");
                if (ImGui::SmallButton("Open##ext_open_td")) {
                    showTodosModal_ = true;
                    if (todoItems_.empty() && !pendingTodoScan_.has_value()) startAsyncTodoScan();
                }
            } else if (m.id == zd::extensions::ThemeStudio::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_th");
                if (ImGui::SmallButton("Open##ext_open_th")) showThemesModal_ = true;
            } else if (m.id == zd::extensions::KeybindManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_kb");
                if (ImGui::SmallButton("Open##ext_open_kb")) showKeybindsModal_ = true;
            } else if (m.id == zd::extensions::IncludeManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_in");
                if (ImGui::SmallButton("Open##ext_open_in")) {
                    showIncludesModal_ = true;
                    if (includeReport_.headersScanned == 0 && !pendingIncludeScan_.has_value()) startAsyncIncludeScan();
                }
            } else if (m.id == zd::extensions::EnvProfileManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ev");
                if (ImGui::SmallButton("Open##ext_open_ev")) showEnvModal_ = true;
            } else if (m.id == zd::extensions::LicenseChecker::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_lc");
                if (ImGui::SmallButton("Open##ext_open_lc")) {
                    showLicenseModal_ = true;
                    if (licenseReport_.filesScanned == 0 && !pendingLicenseScan_.has_value()) startAsyncLicenseScan();
                }
            } else if (m.id == zd::extensions::HexViewer::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_hx");
                if (ImGui::SmallButton("Open##ext_open_hx")) showHexModal_ = true;
            } else if (m.id == zd::extensions::ScratchpadManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_sp");
                if (ImGui::SmallButton("Open##ext_open_sp")) showScratchpadModal_ = true;
            } else if (m.id == zd::extensions::BreadcrumbsExtension::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_bc");
                if (ImGui::SmallButton("Open##ext_open_bc")) showBreadcrumbsModal_ = true;
            } else if (m.id == zd::extensions::RegexLab::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_rx");
                if (ImGui::SmallButton("Open##ext_open_rx")) showRegexLabModal_ = true;
            } else if (m.id == zd::extensions::LayoutPresetManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ly");
                if (ImGui::SmallButton("Open##ext_open_ly")) showLayoutsModal_ = true;
            } else if (m.id == zd::extensions::FileTimeline::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_tl");
                if (ImGui::SmallButton("Open##ext_open_tl")) {
                    showTimelineModal_ = true;
                    startAsyncTimelineLoad();
                }
            } else if (m.id == zd::extensions::PackageBridge::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_pk");
                if (ImGui::SmallButton("Open##ext_open_pk")) {
                    pkgReport_ = packageBridge_.discover(workspaceRoot_, opCoordinator_, &pulse_);
                    showPkgModal_ = true;
                }
            } else if (m.id == zd::extensions::TestFrameworkAdapter::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ta");
                if (ImGui::SmallButton("Open##ext_open_ta")) {
                    showTestAdaptersModal_ = true;
                    if (discoveredTests_.empty() && !pendingTestDiscovery_.has_value()) startAsyncTestDiscovery();
                }
            } else if (m.id == zd::extensions::CompilerExplorerBridge::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ce");
                if (ImGui::SmallButton("Open##ext_open_ce")) showExplorerModal_ = true;
            } else if (m.id == zd::extensions::CrashDumpAnalyzer::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_cd");
                if (ImGui::SmallButton("Open##ext_open_cd")) showCrashDumpModal_ = true;
            } else if (m.id == zd::extensions::DocGenerator::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_dg");
                if (ImGui::SmallButton("Open##ext_open_dg")) showDocGenModal_ = true;
            } else if (m.id == zd::extensions::TelemetryStrip::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_tm");
                if (ImGui::SmallButton("Open##ext_open_tm")) showTelemetryModal_ = true;
            } else if (m.id == zd::extensions::BinarySizeAnalyzer::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_bl");
                if (ImGui::SmallButton("Open##ext_open_bl")) showBloatModal_ = true;
            } else if (m.id == zd::extensions::FormatStudio::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_fs");
                if (ImGui::SmallButton("Open##ext_open_fs")) showFormatStudioModal_ = true;
            } else if (m.id == zd::extensions::CMakeGraphInspector::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_cg");
                if (ImGui::SmallButton("Open##ext_open_cg")) {
                    cmakeGraphReport_ = cmakeGraph_.inspectFile(workspaceRoot_ / "CMakeLists.txt", opCoordinator_, &pulse_);
                    showCMakeGraphModal_ = true;
                }
            } else if (m.id == zd::extensions::ClipboardRing::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_cr");
                if (ImGui::SmallButton("Open##ext_open_cr")) showClipboardRingModal_ = true;
            } else if (m.id == zd::extensions::ProjectHealthAudit::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ha");
                if (ImGui::SmallButton("Open##ext_open_ha")) showHealthAuditModal_ = true;
            } else if (m.id == zd::extensions::DocsBrowser::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_db");
                if (ImGui::SmallButton("Open##ext_open_db")) showDocsBrowserModal_ = true;
            } else if (m.id == zd::extensions::ActionsStudio::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ac");
                if (ImGui::SmallButton("Open##ext_open_ac")) {
                    activeSidebar_ = SidebarView::Vcs;
                    sidebarOpen_ = true;
                    vcsActiveTab_ = 5;
                    if (!cachedGhExe_.empty() && !actionRunsLoaded_) startAsyncActionsRefresh();
                }
            } else if (m.id == zd::extensions::PrStudio::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_pr");
                if (ImGui::SmallButton("Open##ext_open_pr")) showPrStudioModal_ = true;
            } else if (m.id == zd::extensions::IssuesTracker::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_is");
                if (ImGui::SmallButton("Open##ext_open_is")) showIssuesModal_ = true;
            } else if (m.id == zd::extensions::SymbolInspector::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_sy");
                if (ImGui::SmallButton("Open##ext_open_sy")) showSymbolInspectorModal_ = true;
            } else if (m.id == zd::extensions::BenchTracker::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_bt");
                if (ImGui::SmallButton("Open##ext_open_bt")) showBenchTrackerModal_ = true;
            } else if (m.id == zd::extensions::RestClient::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_rs");
                if (ImGui::SmallButton("Open##ext_open_rs")) showRestClientModal_ = true;
            } else if (m.id == zd::extensions::CodeMinimap::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_mm");
                if (ImGui::SmallButton("Open##ext_open_mm")) showMinimapModal_ = true;
            } else if (m.id == zd::extensions::GitHeatmap::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_hm");
                if (ImGui::SmallButton("Open##ext_open_hm")) showGitHeatmapModal_ = true;
            } else if (m.id == zd::extensions::DepMatrixAnalyzer::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_dm");
                if (ImGui::SmallButton("Open##ext_open_dm")) showDepMatrixModal_ = true;
            } else if (m.id == zd::extensions::LogViewer::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_lv");
                if (ImGui::SmallButton("Open##ext_open_lv")) showLogViewerModal_ = true;
            } else if (m.id == zd::extensions::WorkspaceHud::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_wh");
                if (ImGui::SmallButton("Open##ext_open_wh")) showWorkspaceHudModal_ = true;
            } else if (m.id == zd::extensions::AiChatSuite::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_aic");
                if (ImGui::SmallButton("Open##ext_open_aic")) { activeAiTab_ = 0; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; }
            } else if (m.id == zd::extensions::AiChatSuite::kAntigravityId && en) {
                wrapBeforeButton("Open##ext_open_agy");
                if (ImGui::SmallButton("Open##ext_open_agy")) { activeAiTab_ = 1; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); }
            } else if (m.id == zd::extensions::AiChatSuite::kQoderId && en) {
                wrapBeforeButton("Open##ext_open_qod");
                if (ImGui::SmallButton("Open##ext_open_qod")) { activeAiTab_ = 2; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); }
            } else if (m.id == zd::extensions::AiChatSuite::kCopilotId && en) {
                wrapBeforeButton("Open##ext_open_cop");
                if (ImGui::SmallButton("Open##ext_open_cop")) { activeAiTab_ = 3; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); }
            }
        }
        }
        endHiddenScroll();
        ImGui::Separator();
        ImGui::TextDisabled("WASM (Extism): %s  |  %zu found",
                            zd::extensions::WasmExtensionHost::isExtismEnabled() ? "on" : "off",
                            discoveredWasmPlugins_.size());
        for (const auto& wp : discoveredWasmPlugins_) {
            ImGui::BulletText("%s (%s, %zu B)", wp.id.c_str(),
                              wp.validWasmHeader ? "valid wasm" : "bad hdr",
                              wp.sizeBytes);
        }
        ImGui::TextDisabled("Lua: %s  |  %zu found  |  %zu logs",
                            zd::ext::LuaPluginHost::isLuaEnabled() ? "enabled" : "off",
                            discoveredLuaPlugins_.size(),
                            luaHost_.logs().size());
        if (zd::ext::LuaPluginHost::isLuaEnabled()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Reload##lua_rel")) {
                reloadLuaPlugins(true);
            }
        }
        for (const auto& lp : discoveredLuaPlugins_) {
            ImGui::BulletText("%s.lua (%s)", lp.id.c_str(), lp.loaded ? "loaded" : "idle");
        }
        if (!luaHost_.logs().empty() && ImGui::TreeNode("Lua Logs")) {
            for (const auto& line : luaHost_.logs()) {
                ImGui::TextDisabled("  %s", line.c_str());
            }
            ImGui::TreePop();
        }
    }

    if (ImGui::CollapsingHeader("Toolchain Inventory", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& diag : toolchainInv_.diagnostics()) {
            ImGui::TextColored(palette::goldVec(), "! %s", diag.message.c_str());
        }
        for (const auto& t : toolchainInv_.toolchains()) {
            ImGui::BulletText("%s %s (%s)", t.compilerFamily.c_str(), t.version.c_str(),
                              t.complete ? "ready" : "incomplete");
            if (!t.sdkName.empty()) {
                ImGui::TextDisabled("    SDK: %s %s  |  %s", t.sdkName.c_str(),
                                    t.sdkVersion.c_str(), t.linker.c_str());
            }
        }
        for (const auto& pm : toolchainInv_.packageManagers()) {
            ImGui::TextDisabled("  %s: %s", pm.name.c_str(), pm.found ? "found" : "not found");
        }
    }

    if (!lastPlan_.conflicts.empty() && ImGui::CollapsingHeader("Conflicts & Fixes", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& c : lastPlan_.conflicts) {
            ImVec4 col = (c.severity == "error") ? ImVec4(0.95f, 0.32f, 0.35f, 1.0f)
                                                 : ImVec4(0.95f, 0.78f, 0.30f, 1.0f);
            ImGui::TextColored(col, "[%s] %s", c.kind.c_str(), c.summary.c_str());
            for (const auto& a : c.suggestedActions) {
                ImGui::TextDisabled("  -> %s", a.c_str());
            }
        }
    }

    // Visual Conflict Graph (blueprint grid, corner filigree, curved Bezier edges, compact filter for 30+ nodes)
    if (!lastPlan_.nodes.empty() && ImGui::CollapsingHeader("Conflict Graph", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Checkbox("Active Deps/Conflicts Only", &graphCompactMode_);
        std::vector<const zd::extensions::GraphNode*> drawNodes;
        std::unordered_map<std::string, bool> connected;
        for (const auto& e : lastPlan_.edges) {
            connected[e.from] = true;
            connected[e.to] = true;
        }
        for (const auto& nd : lastPlan_.nodes) {
            if (!graphCompactMode_ || nd.hasConflict || connected[nd.id] || nd.kind == "compiler" || nd.kind == "sdk") {
                drawNodes.push_back(&nd);
            }
        }
        if (drawNodes.empty()) {
            for (const auto& nd : lastPlan_.nodes) drawNodes.push_back(&nd);
        }

        const ImVec2 canvasSize(std::max(180.0f, ImGui::GetContentRegionAvail().x), 240.0f);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 canvasEnd(origin.x + canvasSize.x, origin.y + canvasSize.y);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(origin, canvasEnd, palette::kAbyss, 6.0f);
        for (float gx = 18.0f; gx < canvasSize.x; gx += 18.0f) {
            dl->AddLine(ImVec2(origin.x + gx, origin.y), ImVec2(origin.x + gx, canvasEnd.y), IM_COL32(255, 255, 255, 8));
        }
        for (float gy = 18.0f; gy < canvasSize.y; gy += 18.0f) {
            dl->AddLine(ImVec2(origin.x, origin.y + gy), ImVec2(canvasEnd.x, origin.y + gy), IM_COL32(255, 255, 255, 8));
        }
        dl->AddRect(origin, canvasEnd, palette::kSteel, 6.0f);
        drawCornerFiligree(dl, ImVec2(origin.x + 2.0f, origin.y + 2.0f),
                           ImVec2(canvasEnd.x - 2.0f, canvasEnd.y - 2.0f),
                           lastPlan_.valid ? IM_COL32(86, 214, 138, 120) : IM_COL32(240, 74, 92, 160), 10.0f, 1.2f);

        std::unordered_map<std::string, ImVec2> pos;
        const std::size_t n = drawNodes.size();
        const float cx = origin.x + canvasSize.x * 0.5f;
        const float cy = origin.y + canvasSize.y * 0.5f;
        const float rx = canvasSize.x * 0.36f;
        const float ry = canvasSize.y * 0.36f;
        for (std::size_t i = 0; i < n; ++i) {
            const float ang = -1.570796f + (6.2831853f * static_cast<float>(i)) / static_cast<float>(std::max<std::size_t>(1, n));
            pos[drawNodes[i]->id] = ImVec2(cx + std::cos(ang) * rx, cy + std::sin(ang) * ry);
        }
        for (const auto& e : lastPlan_.edges) {
            auto itA = pos.find(e.from);
            auto itB = pos.find(e.to);
            if (itA == pos.end() || itB == pos.end()) continue;
            const ImVec2 a = itA->second;
            const ImVec2 b = itB->second;
            const ImVec2 mid((a.x + b.x) * 0.5f + (cx - (a.x + b.x) * 0.5f) * 0.25f,
                             (a.y + b.y) * 0.5f + (cy - (a.y + b.y) * 0.5f) * 0.25f);
            const ImU32 ec = e.conflict ? palette::kCrimsonHot : IM_COL32(110, 128, 154, 175);
            if (e.conflict) {
                dl->AddBezierQuadratic(a, mid, b, IM_COL32(240, 74, 92, 55), 5.5f);
            }
            dl->AddBezierQuadratic(a, mid, b, ec, e.conflict ? 2.1f : 1.15f);
        }
        const bool crowded = (n > 18);
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        for (const auto* ndp : drawNodes) {
            const auto& nd = *ndp;
            const ImVec2 p = pos[nd.id];
            ImU32 rim = palette::kIceBlue;
            if (nd.kind == "compiler") rim = palette::kGold;
            else if (nd.kind == "sdk") rim = palette::kCyan;
            else if (nd.kind == "target") rim = palette::kAmethyst;
            if (nd.hasConflict) rim = palette::kCrimsonHot;

            if (nd.hasConflict) {
                drawStatusDot(dl, p, 7.5f, palette::kCrimsonHot, true);
            }
            dl->AddCircleFilled(p, crowded ? 5.5f : 7.0f, nd.hasConflict ? palette::kCrimsonDeep : palette::kRaised, 16);
            dl->AddCircle(p, crowded ? 5.5f : 7.0f, rim, 16, nd.hasConflict ? 2.0f : 1.4f);

            const float dx = mouse.x - p.x;
            const float dy = mouse.y - p.y;
            const bool hov = ((dx * dx + dy * dy) <= 121.0f) && ImGui::IsWindowHovered();
            if (!crowded || nd.hasConflict || hov) {
                std::string shortLbl = nd.id;
                const auto dot = shortLbl.rfind('.');
                if (dot != std::string::npos) shortLbl = shortLbl.substr(dot + 1);
                if (shortLbl.size() > 10) shortLbl.resize(10);
                const ImVec2 ts = ImGui::CalcTextSize(shortLbl.c_str());
                dl->AddText(ImVec2(p.x - ts.x * 0.5f, p.y + (crowded ? 7.0f : 9.0f)),
                            (nd.hasConflict || hov) ? palette::kIvory : palette::kBone, shortLbl.c_str());
            }
            if (hov) {
                int edgeCount = 0;
                for (const auto& e : lastPlan_.edges) {
                    if (e.from == nd.id || e.to == nd.id) ++edgeCount;
                }
                ImGui::SetTooltip("%s\nKind: %s\nStatus: %s\nEdges: %d",
                                  nd.id.c_str(), nd.kind.c_str(),
                                  nd.hasConflict ? "CONFLICT" : "ok", edgeCount);
            }
        }
        ImGui::Dummy(canvasSize);
        ImGui::TextDisabled("Showing %zu/%zu nodes  •  Hover node for details", n, lastPlan_.nodes.size());
    }
}

bool IdeShell::closeTopModal() {
    if (showCmdPalette_) { showCmdPalette_ = false; return true; }
    if (showGhInstallPrompt_) { showGhInstallPrompt_ = false; return true; }
    if (showBpCondModal_) { showBpCondModal_ = false; return true; }
    if (showSettings_) { showSettings_ = false; return true; }
    if (showAbout_) { showAbout_ = false; return true; }
    if (showCppPreviewModal_) { showCppPreviewModal_ = false; return true; }
    if (showDocsBrowserModal_) { showDocsBrowserModal_ = false; return true; }
    if (showKeybindsModal_) { showKeybindsModal_ = false; return true; }
    if (showPrStudioModal_) { showPrStudioModal_ = false; return true; }
    if (showIssuesModal_) { showIssuesModal_ = false; return true; }
    if (showSymbolInspectorModal_) { showSymbolInspectorModal_ = false; return true; }
    if (showBenchTrackerModal_) { showBenchTrackerModal_ = false; return true; }
    if (showRestClientModal_) { showRestClientModal_ = false; return true; }
    if (showMinimapModal_) { showMinimapModal_ = false; return true; }
    if (showGitHeatmapModal_) { showGitHeatmapModal_ = false; return true; }
    if (showDepMatrixModal_) { showDepMatrixModal_ = false; return true; }
    if (showLogViewerModal_) { showLogViewerModal_ = false; return true; }
    if (showWorkspaceHudModal_) { showWorkspaceHudModal_ = false; return true; }
    if (showDiffCanvas_) { showDiffCanvas_ = false; return true; }
    if (showArchMapCanvas_) { showArchMapCanvas_ = false; return true; }
    if (showMissionsModal_) { showMissionsModal_ = false; return true; }
    if (showMemRegsModal_) { showMemRegsModal_ = false; return true; }
    if (showFaultTimelineModal_) { showFaultTimelineModal_ = false; return true; }
    if (showBuildOptModal_) { showBuildOptModal_ = false; return true; }
    if (showPipelinesModal_) { showPipelinesModal_ = false; return true; }
    if (showSqliteModal_) { showSqliteModal_ = false; return true; }
    if (showSocketModal_) { showSocketModal_ = false; return true; }
    if (showDiffHistoryModal_) { showDiffHistoryModal_ = false; return true; }
    if (showShaderModal_) { showShaderModal_ = false; return true; }
    if (showStructLayoutModal_) { showStructLayoutModal_ = false; return true; }
    if (showFlameModal_) { showFlameModal_ = false; return true; }
    if (showStaticAnalysisModal_) { showStaticAnalysisModal_ = false; return true; }
    if (showCoverageModal_) { showCoverageModal_ = false; return true; }
    if (showAbiGuardModal_) { showAbiGuardModal_ = false; return true; }
    if (showPreprocessorModal_) { showPreprocessorModal_ = false; return true; }
    if (showFuzzModal_) { showFuzzModal_ = false; return true; }
    if (showMergeModal_) { showMergeModal_ = false; return true; }
    if (showBuildMatrixModal_) { showBuildMatrixModal_ = false; return true; }
    if (showTriageModal_) { showTriageModal_ = false; return true; }
    if (showLivePreview_) { closeLiveDocPreview(); return true; }
    if (showApiKeyVaultModal_) { showApiKeyVaultModal_ = false; return true; }
    if (showAiHistoryModal_) { showAiHistoryModal_ = false; return true; }
    if (showLicenseModalMgr_) { showLicenseModalMgr_ = false; return true; }
    if (showUpdaterModal_) { showUpdaterModal_ = false; return true; }
    if (showLanguagesModal_) { showLanguagesModal_ = false; return true; }
    if (showSnippetsModal_) { showSnippetsModal_ = false; return true; }
    if (showTasksModal_) { showTasksModal_ = false; return true; }
    if (showBookmarksModal_) { showBookmarksModal_ = false; return true; }
    if (showTodosModal_) { showTodosModal_ = false; return true; }
    if (showThemesModal_) { showThemesModal_ = false; return true; }
    if (showIncludesModal_) { showIncludesModal_ = false; return true; }
    if (showEnvModal_) { showEnvModal_ = false; return true; }
    if (showLicenseModal_) { showLicenseModal_ = false; return true; }
    if (showHexModal_) { showHexModal_ = false; return true; }
    if (showScratchpadModal_) { showScratchpadModal_ = false; return true; }
    if (showBreadcrumbsModal_) { showBreadcrumbsModal_ = false; return true; }
    if (showRegexLabModal_) { showRegexLabModal_ = false; return true; }
    if (showLayoutsModal_) { showLayoutsModal_ = false; return true; }
    if (showTimelineModal_) { showTimelineModal_ = false; return true; }
    if (showPkgModal_) { showPkgModal_ = false; return true; }
    if (showTestAdaptersModal_) { showTestAdaptersModal_ = false; return true; }
    if (showExplorerModal_) { showExplorerModal_ = false; return true; }
    if (showCrashDumpModal_) { showCrashDumpModal_ = false; return true; }
    if (showDocGenModal_) { showDocGenModal_ = false; return true; }
    if (showTelemetryModal_) { showTelemetryModal_ = false; return true; }
    if (showBloatModal_) { showBloatModal_ = false; return true; }
    if (showFormatStudioModal_) { showFormatStudioModal_ = false; return true; }
    if (showCMakeGraphModal_) { showCMakeGraphModal_ = false; return true; }
    if (showClipboardRingModal_) { showClipboardRingModal_ = false; return true; }
    if (showHealthAuditModal_) { showHealthAuditModal_ = false; return true; }
    return false;
}

std::string IdeShell::pulseRedirectLabel(const zd::events::PulseEvent& ev) const {
    if (!ev.resourceFile.empty()) {
        return "Open " + std::filesystem::path(ev.resourceFile).filename().string() +
               ":" + std::to_string(std::max(1, ev.resourceLine));
    }
    const std::string& src = ev.source;
    if (src == "ext.actions") return "Open Git Studio -> Actions";
    if (src == "ext.prs") return "Open Pull Requests Studio";
    if (src == "ext.issues") return "Open Issues Tracker";
    if (src == "ext.symbols") return "Open Binary Symbol Inspector";
    if (src == "ext.bench_tracker") return "Open Benchmark Tracker";
    if (src == "ext.rest") return "Open REST API Client";
    if (src == "ext.minimap") return "Open Code Minimap";
    if (src == "ext.git_heatmap") return "Open Git Churn Heatmap";
    if (src == "ext.dep_matrix") return "Open Dependency Matrix";
    if (src == "ext.log_viewer") return "Open Log Viewer";
    if (src == "ide.logging" || src == "ide.session") return "Open Log Viewer";
    if (src == "ext.workspace_hud") return "Open Workspace HUD";
    if (src == "ext.docs_browser") return "Open Documentation Browser";
    if (src == "ext.snippets") return "Open Snippets Manager";
    if (src == "ext.tasks") return "Open Tasks Runner";
    if (src == "ext.bookmarks") return "Open Bookmarks";
    if (src == "ext.todos") return "Open TODO Scanner";
    if (src == "ext.themes") return "Open Theme Studio";
    if (src == "ext.keybinds") return "Open Keyboard Shortcuts";
    if (src == "ext.includes") return "Open Include Manager";
    if (src == "ext.env") return "Open Env Profiles";
    if (src == "ext.license") return "Open License / SPDX Checker";
    if (src == "ext.hexview") return "Open Hex Inspector";
    if (src == "ext.scratchpad") return "Open Scratchpad";
    if (src == "ext.breadcrumbs") return "Open Breadcrumbs";
    if (src == "ext.regexlab") return "Open Regex Lab";
    if (src == "ext.layouts") return "Open Layout Presets";
    if (src == "ext.timeline") return "Open File Timeline";
    if (src == "ext.pkg") return "Open Package Bridge";
    if (src == "ext.test_adapters") return "Open Test Adapters";
    if (src == "ext.explorer") return "Open Compiler Explorer";
    if (src == "ext.crashdump") return "Open Crash Dump Analyzer";
    if (src == "ext.docs") return "Open Doxygen Generator";
    if (src == "ext.telemetry") return "Open Telemetry Strip";
    if (src == "ext.bloat") return "Open Binary Size Analyzer";
    if (src == "ext.format_studio") return "Open Format Studio";
    if (src == "ext.cmake_graph") return "Open CMake Graph";
    if (src == "ext.clipboard_ring") return "Open Clipboard Ring";
    if (src == "ext.health_audit") return "Open Project Health Audit";
    if (src == "ext.missions") return "Open Agent Worktree Missions";
    if (src == "ext.arch_map") return "Open Architecture & Runtime Map";
    if (src == "ext.mem_regs") return "Open Memory & Register Inspector";
    if (src == "ext.fault_timeline") return "Open Fault Timeline & Self-Heal";
    if (src == "ext.build_opt") return "Open Header Optimizer & PCH Studio";
    if (src == "ext.pipelines") return "Open Automation Pipelines";
    if (src == "ext.sqlite_browser") return "Open SQLite & DB Browser";
    if (src == "ext.socket_monitor") return "Open Network & Socket Monitor";
    if (src == "ext.diff_history") return "Open File History & Commit Diff";
    if (src == "ext.shader_preview") return "Open Shader Lab";
    if (src == "ext.struct_layout") return "Open Struct Padding Visualizer";
    if (src == "ext.profiler_flame") return "Open Trace & Flamegraph Viewer";
    if (src == "ext.static_analysis") return "Open Static Analysis Studio";
    if (src == "ext.coverage") return "Open Coverage Runner";
    if (src == "ext.abi_guard") return "Open ABI Compatibility Checker";
    if (src == "ext.preprocessor") return "Open Preprocessor & Macro Explorer";
    if (src == "ext.fuzz_lab") return "Open Fuzz Lab";
    if (src == "ext.merge_resolver") return "Open Merge Conflict Center";
    if (src == "ext.build_matrix") return "Open Build Matrix Dashboard";
    if (src == "ext.triage") return "Open Diagnostic Triage";
    if (src.rfind("build.", 0) == 0 || src == "compiler" || src.rfind("lsp.", 0) == 0) return "Open Problems Tab";
    if (src == "ide.workspace") return "Open Explorer";
    if (src == "resolve" || src.rfind("ext.", 0) == 0) return "Open Foundry / Resolve";
    if (ev.category == zd::events::EventCategory::Toolchain) return "Open Toolchain Inventory";
    if (ev.category == zd::events::EventCategory::Ai) return "Open AI Studio";
    if (ev.category == zd::events::EventCategory::Job) return "Open Terminal / Jobs";
    return "Open Foundry / Resolve";
}

void IdeShell::redirectPulseEvent(const zd::events::PulseEvent& ev) {
    pulse_.acknowledge(ev.id);
    if (!ev.resourceFile.empty()) {
        openFileAtLocation(ev.resourceFile, std::max(1, ev.resourceLine), 1);
        return;
    }
    const std::string& src = ev.source;
    if (src == "ext.actions") {
        activeSidebar_ = SidebarView::Vcs; sidebarOpen_ = true; vcsActiveTab_ = 5;
        if (!cachedGhExe_.empty() && !actionRunsLoaded_) startAsyncActionsRefresh();
        return;
    }
    if (src == "ext.prs") { showPrStudioModal_ = true; return; }
    if (src == "ext.issues") { showIssuesModal_ = true; return; }
    if (src == "ext.symbols") { showSymbolInspectorModal_ = true; return; }
    if (src == "ext.bench_tracker") { showBenchTrackerModal_ = true; return; }
    if (src == "ext.rest") { showRestClientModal_ = true; return; }
    if (src == "ext.minimap") { showMinimapModal_ = true; return; }
    if (src == "ext.git_heatmap") { showGitHeatmapModal_ = true; return; }
    if (src == "ext.dep_matrix") { showDepMatrixModal_ = true; return; }
    if (src == "ext.log_viewer") { showLogViewerModal_ = true; return; }
    if (src == "ide.logging" || src == "ide.session") { showLogViewerModal_ = true; return; }
    if (src == "ext.workspace_hud") { showWorkspaceHudModal_ = true; return; }
    if (src == "ext.docs_browser") { showDocsBrowserModal_ = true; return; }
    if (src == "ext.snippets") { showSnippetsModal_ = true; return; }
    if (src == "ext.tasks") { showTasksModal_ = true; return; }
    if (src == "ext.bookmarks") { showBookmarksModal_ = true; return; }
    if (src == "ext.todos") { showTodosModal_ = true; return; }
    if (src == "ext.themes") { showThemesModal_ = true; return; }
    if (src == "ext.keybinds") { showKeybindsModal_ = true; return; }
    if (src == "ext.includes") { showIncludesModal_ = true; return; }
    if (src == "ext.env") { showEnvModal_ = true; return; }
    if (src == "ext.license") { showLicenseModal_ = true; return; }
    if (src == "ext.hexview") { showHexModal_ = true; return; }
    if (src == "ext.scratchpad") { showScratchpadModal_ = true; return; }
    if (src == "ext.breadcrumbs") { showBreadcrumbsModal_ = true; return; }
    if (src == "ext.regexlab") { showRegexLabModal_ = true; return; }
    if (src == "ext.layouts") { showLayoutsModal_ = true; return; }
    if (src == "ext.timeline") { showTimelineModal_ = true; startAsyncTimelineLoad(); return; }
    if (src == "ext.pkg") { showPkgModal_ = true; return; }
    if (src == "ext.test_adapters") { showTestAdaptersModal_ = true; return; }
    if (src == "ext.explorer") { showExplorerModal_ = true; return; }
    if (src == "ext.crashdump") { showCrashDumpModal_ = true; return; }
    if (src == "ext.docs") { showDocGenModal_ = true; return; }
    if (src == "ext.telemetry") { showTelemetryModal_ = true; return; }
    if (src == "ext.bloat") { showBloatModal_ = true; return; }
    if (src == "ext.format_studio") { showFormatStudioModal_ = true; return; }
    if (src == "ext.cmake_graph") { showCMakeGraphModal_ = true; return; }
    if (src == "ext.clipboard_ring") { showClipboardRingModal_ = true; return; }
    if (src == "ext.health_audit") { showHealthAuditModal_ = true; return; }
    if (src == "ext.missions") { showMissionsModal_ = true; return; }
    if (src == "ext.arch_map") { openArchMapCanvas(); return; }
    if (src == "ext.mem_regs") { showMemRegsModal_ = true; return; }
    if (src == "ext.fault_timeline") { showFaultTimelineModal_ = true; return; }
    if (src == "ext.build_opt") { showBuildOptModal_ = true; return; }
    if (src == "ext.pipelines") { showPipelinesModal_ = true; return; }
    if (src == "ext.sqlite_browser") { showSqliteModal_ = true; return; }
    if (src == "ext.socket_monitor") { showSocketModal_ = true; return; }
    if (src == "ext.diff_history") { showDiffHistoryModal_ = true; return; }
    if (src == "ext.shader_preview") { showShaderModal_ = true; return; }
    if (src == "ext.struct_layout") { showStructLayoutModal_ = true; return; }
    if (src == "ext.profiler_flame") { showFlameModal_ = true; return; }
    if (src == "ext.static_analysis") { showStaticAnalysisModal_ = true; return; }
    if (src == "ext.coverage") { showCoverageModal_ = true; return; }
    if (src == "ext.abi_guard") { showAbiGuardModal_ = true; return; }
    if (src == "ext.preprocessor") { showPreprocessorModal_ = true; return; }
    if (src == "ext.fuzz_lab") { showFuzzModal_ = true; return; }
    if (src == "ext.merge_resolver") { showMergeModal_ = true; return; }
    if (src == "ext.build_matrix") { showBuildMatrixModal_ = true; return; }
    if (src == "ext.triage") { showTriageModal_ = true; return; }
    if (src.rfind("build.", 0) == 0 || src == "compiler" || src.rfind("lsp.", 0) == 0) {
        openBottomTab(BottomTab::Problems);
        return;
    }
    if (src == "ide.workspace") {
        activeSidebar_ = SidebarView::Explorer; sidebarOpen_ = true;
        return;
    }
    if (ev.category == zd::events::EventCategory::Toolchain) {
        activeSidebar_ = SidebarView::Toolchain; sidebarOpen_ = true;
        return;
    }
    if (ev.category == zd::events::EventCategory::Ai) {
        activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true;
        return;
    }
    if (ev.category == zd::events::EventCategory::Job) {
        openBottomTab(BottomTab::Terminal);
        return;
    }
    activeSidebar_ = SidebarView::Extensions; sidebarOpen_ = true;
}

void IdeShell::renderBottomNotifications() {
    auto savePulse = [this]() {
        if (!workspaceRoot_.empty()) {
            pulse_.saveJournal(workspaceRoot_ / ".zerodeaths" / "events.jsonl");
        }
    };
    auto filterBtn = [&](const char* label, int val) {
        const bool active = (pulseCategoryFilter_ == val);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.784f, 0.196f, 0.255f, 0.85f));
        if (ImGui::SmallButton(label)) pulseCategoryFilter_ = val;
        if (active) ImGui::PopStyleColor();
    };
    filterBtn("All", -1);
    wrapBeforeButton("Problems"); filterBtn("Problems", static_cast<int>(zd::events::EventCategory::Problem));
    wrapBeforeButton("Extensions"); filterBtn("Extensions", static_cast<int>(zd::events::EventCategory::Extension));
    wrapBeforeButton("Toolchains"); filterBtn("Toolchains", static_cast<int>(zd::events::EventCategory::Toolchain));
    wrapBeforeButton("AI"); filterBtn("AI", static_cast<int>(zd::events::EventCategory::Ai));
    wrapBeforeButton("Jobs"); filterBtn("Jobs", static_cast<int>(zd::events::EventCategory::Job));

    wrapBeforeButton("Session Log");
    if (ImGui::SmallButton("Session Log##pulse_sl")) {
        pulse_.flushSessionLog();
        auto sp = pulse_.sessionLogPath();
        if (sp.empty()) sp = zd::events::EventHub::defaultSessionLogPath();
        std::snprintf(logPathBuf_, sizeof(logPathBuf_), "%s", sp.string().c_str());
        logResult_ = logViewer_.loadFile(sp, opCoordinator_, &pulse_);
        showLogViewerModal_ = true;
    }
    if (ImGui::IsItemHovered()) {
        const auto sp = pulse_.sessionLogPath().empty() ? zd::events::EventHub::defaultSessionLogPath()
                                                        : pulse_.sessionLogPath();
        ImGui::SetTooltip("Open this session's full log (info/success included)\n%s", sp.string().c_str());
    }

    wrapBeforeButton("Resolved");
    ImGui::Checkbox("Resolved##pulse_sr", &pulseShowResolved_);
    wrapBeforeButton("Ack All");
    if (ImGui::SmallButton("Ack All")) { pulse_.acknowledgeAll(); savePulse(); }
    wrapBeforeButton("Clear Acked");
    if (ImGui::SmallButton("Clear Acked")) { pulse_.clearAcknowledged(); savePulse(); }
    wrapBeforeButton("Clear All");
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.14f, 0.18f, 0.85f));
    if (ImGui::SmallButton("Clear All")) { pulse_.clear(); savePulse(); }
    ImGui::PopStyleColor();

    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##zd_pulse_flt", "Filter notifications by title, source, file, or code...",
                             pulseFilterBuf_, sizeof(pulseFilterBuf_));

    std::string qLow = pulseFilterBuf_;
    std::transform(qLow.begin(), qLow.end(), qLow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    const auto list = pulse_.events(pulseShowResolved_);
    std::unordered_map<std::string, bool> presentIds;
    for (const auto& e : list) presentIds[e.id] = true;

    std::string pendingDismissId;
    const zd::events::PulseEvent* pendingRedirectEv = nullptr;

    auto matchesFilter = [&](const zd::events::PulseEvent& ev) -> bool {
        if (pulseCategoryFilter_ >= 0 && static_cast<int>(ev.category) != pulseCategoryFilter_) return false;
        if (!qLow.empty()) {
            std::string hay = ev.title + " " + ev.message + " " + ev.source + " " + ev.code + " " + ev.resourceFile;
            std::transform(hay.begin(), hay.end(), hay.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (hay.find(qLow) == std::string::npos) return false;
        }
        return true;
    };

    if (beginHiddenScroll("##zd_pulse_list", ImVec2(0, 0), true)) {
        if (list.empty()) {
            ImGui::TextDisabled("No issues or warnings recorded.");
            ImGui::TextDisabled("Info/success logs are written to the per-session log (click Session Log above).");
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        auto drawEventRow = [&](const zd::events::PulseEvent& ev, bool indented) {
            if (indented) ImGui::Indent(16.0f);
            ImU32 accentU32 = palette::kIceBlue;
            if (ev.severity == zd::events::EventSeverity::Success) accentU32 = palette::kEmerald;
            else if (ev.severity == zd::events::EventSeverity::Warning) accentU32 = palette::kGold;
            else if (ev.severity >= zd::events::EventSeverity::Error) accentU32 = palette::kCrimsonHot;

            const ImVec2 rowStart = ImGui::GetCursorScreenPos();
            const float availW = std::max(140.0f, ImGui::GetContentRegionAvail().x);
            const float rightBtnsW = ev.acknowledged ? 82.0f : 122.0f;
            const float clickW = std::max(80.0f, availW - rightBtnsW);
            const float rowH = ImGui::GetTextLineHeight() + 8.0f;

            // Left accent stripe
            dl->AddRectFilled(rowStart, ImVec2(rowStart.x + 3.0f, rowStart.y + rowH),
                              ev.acknowledged ? (accentU32 & 0x66FFFFFFu) : accentU32, 1.5f);

            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 7.0f);
            std::string rowText = std::string("[") + zd::events::severityLabel(ev.severity) + "]" +
                                  (ev.acknowledged ? " " : "* ") + ev.title +
                                  "  (" + ev.source +
                                  (ev.occurrenceCount > 1 ? (", x" + std::to_string(ev.occurrenceCount)) : "") + ")";
            if (ImGui::Selectable((rowText + "##psel_" + ev.id).c_str(), false, 0, ImVec2(clickW - 8.0f, rowH))) {
                pendingRedirectEv = &ev;
            }
            if (ImGui::IsItemHovered()) {
                const std::string dest = pulseRedirectLabel(ev);
                ImGui::SetTooltip("%s\nSource: %s | Code: %s%s\nClick to %s",
                                  ev.message.empty() ? ev.title.c_str() : ev.message.c_str(),
                                  ev.source.c_str(), ev.code.c_str(),
                                  ev.resourceFile.empty() ? "" : ("\nFile: " + ev.resourceFile + ":" + std::to_string(ev.resourceLine)).c_str(),
                                  dest.c_str());
            }

            // Right-side action buttons (always visible, never clipped off screen)
            ImGui::SameLine(0.0f, 4.0f);
            if (!ev.acknowledged) {
                if (ImGui::SmallButton(("Ack##pa_" + ev.id).c_str())) {
                    pulse_.acknowledge(ev.id);
                    savePulse();
                }
                ImGui::SameLine(0.0f, 3.0f);
            }
            if (ImGui::SmallButton(("Go##pg_" + ev.id).c_str())) {
                pendingRedirectEv = &ev;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", pulseRedirectLabel(ev).c_str());
            }
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton(("X##pd_" + ev.id).c_str())) {
                pendingDismissId = ev.id;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Dismiss notification");
            }
            if (indented) ImGui::Unindent(16.0f);
        };

        int rendered = 0;
        for (int i = static_cast<int>(list.size()) - 1; i >= 0; --i) {
            const auto& ev = list[static_cast<std::size_t>(i)];
            // Only skip children whose parent is currently present in the visible list
            if (!ev.parentEventId.empty() && presentIds.count(ev.parentEventId) > 0) continue;
            if (!matchesFilter(ev)) continue;

            ++rendered;
            const auto children = pulse_.consequencesOf(ev.id);
            if (!children.empty()) {
                const std::string hdr = ev.title + " (" + std::to_string(children.size()) +
                                        " linked)##inc_" + ev.id;
                if (ImGui::TreeNodeEx(hdr.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                    drawEventRow(ev, false);
                    for (const auto& ch : children) {
                        drawEventRow(ch, true);
                    }
                    ImGui::TreePop();
                }
            } else {
                drawEventRow(ev, false);
            }
        }
        if (rendered == 0 && !list.empty()) {
            ImGui::TextDisabled("No notifications match the current filter.");
        }
    }
    endHiddenScroll();

    // Perform redirect / dismiss after iteration so references remain valid
    if (pendingRedirectEv) {
        const zd::events::PulseEvent copy = *pendingRedirectEv;
        redirectPulseEvent(copy);
        savePulse();
    }
    if (!pendingDismissId.empty()) {
        pulse_.dismiss(pendingDismissId);
        savePulse();
    }
}

void IdeShell::renderCommandPaletteModal() {
    if (!showCmdPalette_) return;
    if (workbench_.fileExplorer && workbench_.fileExplorer->fileFinder.showFFWindow) {
        workbench_.fileExplorer->fileFinder.showFFWindow = false;
        workbench_.fileExplorer->setEditorsBlockInput(false);
    }

    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float defaultW = std::min(720.0f, vp->Size.x - 48.0f);
    const float defaultH = std::min(500.0f, vp->Size.y - 120.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + 76.0f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(defaultW, defaultH), ImGuiCond_Appearing);
    const ImGuiWindowFlags pFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    if (!ImGui::Begin("Unified Palette  —  Files, Commands, Symbols & Extensions", &showCmdPalette_, pFlags)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimson);
    if (paletteNeedsFocus_) {
        ImGui::SetKeyboardFocusHere();
        paletteNeedsFocus_ = false;
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##zd_cmd_filter",
                             "Type to search anything  ( > commands   @ symbols   : line )",
                             cmdFilterBuf_, sizeof(cmdFilterBuf_));
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        showCmdPalette_ = false;
        ImGui::End();
        return;
    }

    // Dynamic scope filter pills
    static const char* kScopes[] = {"All", "Files", "Cmds >", "Ext", "Symbols @", "Git", "TUI"};
    for (int si = 0; si < 7; ++si) {
        if (si > 0) wrapBeforeButton(kScopes[si], 4.0f);
        const bool active = (paletteScopeIdx_ == si);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, palette::crimsonVec(0.88f));
        if (ImGui::SmallButton(kScopes[si])) {
            paletteScopeIdx_ = si;
            paletteSelectedIdx_ = 0;
            paletteNeedsFocus_ = true;
            // Keep prefix aligned with Commands / Symbols pill clicks
            if (si == 2 && cmdFilterBuf_[0] != '>') {
                std::string cur = cmdFilterBuf_;
                if (!cur.empty() && (cur[0] == '@' || cur[0] == ':')) cur.erase(0, 1);
                std::snprintf(cmdFilterBuf_, sizeof(cmdFilterBuf_), ">%s", cur.c_str());
            } else if (si == 4 && cmdFilterBuf_[0] != '@') {
                std::string cur = cmdFilterBuf_;
                if (!cur.empty() && (cur[0] == '>' || cur[0] == ':')) cur.erase(0, 1);
                std::snprintf(cmdFilterBuf_, sizeof(cmdFilterBuf_), "@%s", cur.c_str());
            } else if (si != 2 && si != 4 && (cmdFilterBuf_[0] == '>' || cmdFilterBuf_[0] == '@')) {
                std::string cur = cmdFilterBuf_ + 1;
                std::snprintf(cmdFilterBuf_, sizeof(cmdFilterBuf_), "%s", cur.c_str());
            }
        }
        if (active) ImGui::PopStyleColor();
    }
    ImGui::Separator();

    // Determine effective mode from prefix or active scope pill
    std::string rawQ = cmdFilterBuf_;
    if (rawQ != paletteLastQuery_) {
        paletteLastQuery_ = rawQ;
        paletteSelectedIdx_ = 0;
    }

    int effectiveScope = paletteScopeIdx_;
    bool goToLineMode = false;
    int targetLineNum = 0;
    std::string needle = rawQ;
    if (!needle.empty() && needle[0] == '>') {
        effectiveScope = 2;
        needle.erase(0, 1);
    } else if (!needle.empty() && needle[0] == '@') {
        effectiveScope = 4;
        needle.erase(0, 1);
    } else if (!needle.empty() && needle[0] == ':') {
        goToLineMode = true;
        needle.erase(0, 1);
        targetLineNum = std::max(1, static_cast<int>(std::strtol(needle.c_str(), nullptr, 10)));
    }
    while (!needle.empty() && std::isspace(static_cast<unsigned char>(needle.front()))) needle.erase(needle.begin());
    std::string qLow = needle;
    std::transform(qLow.begin(), qLow.end(), qLow.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    // Fuzzy subsequence scorer (prefix > word start > substring > ordered subsequence)
    auto scoreFuzzy = [&](const std::string& cat, const std::string& lbl) -> int {
        if (qLow.empty()) return 1;
        std::string lLow = lbl;
        std::transform(lLow.begin(), lLow.end(), lLow.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lLow.rfind(qLow, 0) == 0) return 1000 - static_cast<int>(lLow.size());
        const auto pos = lLow.find(qLow);
        if (pos != std::string::npos) {
            const bool wordBoundary = (pos == 0) || !std::isalnum(static_cast<unsigned char>(lLow[pos - 1]));
            return (wordBoundary ? 700 : 500) - static_cast<int>(pos);
        }
        std::string hay = cat + " " + lbl;
        std::transform(hay.begin(), hay.end(), hay.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (hay.find(qLow) != std::string::npos) return 350;

        // Ordered fuzzy subsequence on label
        std::size_t qi = 0;
        int score = 100;
        int prevMatch = -2;
        for (std::size_t hi = 0; hi < lLow.size() && qi < qLow.size(); ++hi) {
            if (lLow[hi] == qLow[qi]) {
                if (static_cast<int>(hi) == prevMatch + 1) score += 12;
                else if (hi == 0 || !std::isalnum(static_cast<unsigned char>(lLow[hi - 1]))) score += 8;
                prevMatch = static_cast<int>(hi);
                ++qi;
            }
        }
        return (qi == qLow.size()) ? score : 0;
    };

    struct PaletteItem {
        std::string category;
        std::string label;
        std::string shortcut;
        int score = 0;
        std::function<void()> run;
    };

    std::vector<PaletteItem> items;
    std::unordered_map<std::string, bool> seenLabels;
    auto isExtCat = [](const std::string& cat) {
        return cat == "Snippets" || cat == "Tasks" || cat == "Bookmarks" || cat == "TODOs" ||
               cat == "Themes" || cat == "Keybinds" || cat == "Includes" || cat == "Env" ||
               cat == "License" || cat == "Hex" || cat == "Scratchpad" || cat == "Breadcrumbs" ||
               cat == "Regex" || cat == "Layouts" || cat == "Timeline" || cat == "Packages" ||
               cat == "Tests" || cat == "Explorer" || cat == "CrashDump" || cat == "Docs" ||
               cat == "Telemetry" || cat == "Bloat" || cat == "Format" || cat == "CMake" ||
               cat == "Clipboard" || cat == "Health";
    };

    auto allowCat = [&](const std::string& cat) -> bool {
        if (goToLineMode) return cat == "Line";
        if (effectiveScope == 0) return true;
        if (effectiveScope == 1) return cat == "File";
        if (effectiveScope == 2) return cat != "File" && cat != "Symbol";
        if (effectiveScope == 3) return isExtCat(cat);
        if (effectiveScope == 4) return cat == "Symbol";
        if (effectiveScope == 5) return cat == "Git" || cat == "Timeline";
        if (effectiveScope == 6) return cat == "TUI" || cat == "Terminal";
        return true;
    };

    auto add = [&](std::string cat, std::string lbl, std::string sc, std::function<void()> fn) {
        if (!allowCat(cat)) return;
        const int scVal = scoreFuzzy(cat, lbl);
        if (scVal <= 0) return;
        const std::string key = cat + "|" + lbl;
        if (seenLabels.count(key)) return;
        seenLabels[key] = true;
        items.push_back({std::move(cat), std::move(lbl), std::move(sc), scVal, std::move(fn)});
    };

    // Go-to-line mode (`:123`)
    if (goToLineMode) {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            const std::string fp = api->path();
            items.push_back({"Line", "Go to line " + std::to_string(targetLineNum) + " in " +
                                         std::filesystem::path(fp).filename().string(),
                             "Enter", 2000, [this, fp, targetLineNum]() { openFileAtLocation(fp, targetLineNum, 1); }});
        } else {
            items.push_back({"Line", "No active file open to jump to line", "", 1, []() {}});
        }
    }

    // Active-file C/C++ Symbols (`@` or All)
    if (!goToLineMode && (effectiveScope == 0 || effectiveScope == 4)) {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            const std::string fp = api->path();
            if (fp != cppCachePath_ || api->version() != cppCacheVersion_) {
                const std::string src = api->text();
                cppOutlineCache_ = zd::cpp::CppTools::parseOutline(src);
                cppIncludesCache_ = zd::cpp::CppTools::parseIncludes(src);
                cppCachePath_ = fp;
                cppCacheVersion_ = api->version();
            }
            for (const auto& sym : cppOutlineCache_) {
                add("Symbol", sym.name + "  [" + sym.kind + "] :" + std::to_string(sym.line),
                    "", [this, fp, ln = sym.line]() { openFileAtLocation(fp, ln, 1); });
            }
        }
    }

    if (!goToLineMode && effectiveScope != 1 && effectiveScope != 4) {
    // Build & Debug
    add("Build", "Configure (CMake)", "", [&]() { triggerConfigure(); });
    add("Build", "Build Project", keybindManager_.chordFor("zd.build.run"), [&]() { triggerBuild(); });
    add("Build", "Build & Run Target", "", [&]() { triggerBuildAndRun(); });
    add("Build", "Run Selected Target", keybindManager_.chordFor("zd.run.no_debug"), [&]() { triggerRunSelectedTarget(); });
    add("Build", "Run CTest", "", [&]() { triggerTest(); });
    add("Debug", "Start Debugging (With Breakpoints)", keybindManager_.chordFor("zd.debug.start"), [&]() { triggerStartDebugging(true); });
    add("Debug", "Start Debugging (No Breakpoints)", "", [&]() { triggerStartDebugging(false); });
    add("Debug", "Stop Debugging", keybindManager_.chordFor("zd.debug.stop"), [&]() { triggerStopDebugging(); });
    add("Debug", "Toggle Breakpoint at Caret", keybindManager_.chordFor("zd.debug.toggle_bp"), [&]() { toggleBreakpointAtCaret(); });

    // C/C++
    add("LSP", "Go to Definition (clangd)", "F12", [&]() { triggerLspGotoDef(); });
    add("LSP", "Find All References (clangd)", "Shift+F12", [&]() { triggerLspGotoRef(); });
    add("LSP", "Show Symbol Hover Info (clangd)", "Ctrl+I", [&]() { triggerLspHover(); });
    add("LSP", "Rename Symbol at Caret (WAL)", "F2", [&]() { openRenameSymbolAtCaret(); });
    add("LSP", "Restart Language Server (clangd)", "", [&]() { triggerLspRestart(); });
    add("AI", "Trigger Inline Ghost-Text Completion", "Alt+\\", [&]() { triggerGhostCompletion(); });
    add("C++", "Switch Header / Source", keybindManager_.chordFor("zd.cpp.switch_hs"), [&]() { switchHeaderSourceActive(); });
    add("C++", "Run Active Single File", keybindManager_.chordFor("zd.cpp.run_single"), [&]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) runSingleFile(api->path(), false);
    });
    add("C++", "Run Active Single File (ASan + UBSan)", "", [&]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) runSingleFile(api->path(), true);
    });
    add("C++", "Debug Active Single File (lldb-dap)", "", [&]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) debugSingleFile(api->path());
    });
    add("C++", "View Assembly (-S -O2)", "", [&]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) previewCppTransform(api->path(), true);
    });
    add("C++", "View Preprocessed (-E)", "", [&]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) previewCppTransform(api->path(), false);
    });
    add("C++", "Format Active File (clang-format)", "", [&]() { triggerFormatActiveFile(); });
    add("C++", "Lint Active File (clang-tidy)", "", [&]() { triggerTidyActiveFile(); });

    // Git Studio
    add("Git", "Open Git Studio", keybindManager_.chordFor("zd.vcs.studio"), [&]() { selectSidebar(SidebarView::Vcs); refreshVcs(); });
    add("Git", "Refresh Status, Graph & Branches", "", [&]() { refreshVcs(); });
    add("Git", "Stage All", "", [&]() { vcs_.stageAll(); refreshVcs(); });
    add("Git", "Unstage All", "", [&]() { vcs_.unstageAll(); refreshVcs(); });
    add("Git", "Undo Last jj Operation", "", [&]() { vcs_.undoLastOperation(); refreshVcs(); });
    if (!cachedGitExe_.empty()) {
        add("Git", "Fetch All", "", [this]() { launchCommandInTerminal("git fetch", cachedGitExe_, {"fetch", "--all", "--prune"}); });
        add("Git", "Pull --rebase", "", [this]() { launchCommandInTerminal("git pull", cachedGitExe_, {"pull", "--rebase"}); });
        add("Git", "Push", "", [this]() { launchCommandInTerminal("git push", cachedGitExe_, {"push"}); });
    }

    // Views & Core
    if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
        const auto pk = zd::docs::detectDocPreviewKind(api->path());
        if (pk == zd::docs::DocPreviewKind::Markdown) {
            add("Preview", "Toggle Live Markdown Preview (Side-by-Side)", "", [this, p = api->path()]() {
                if (showLivePreview_ && livePreviewFile_ == p) closeLiveDocPreview();
                else openLiveDocPreview(p);
            });
        } else if (pk == zd::docs::DocPreviewKind::Textile) {
            add("Preview", "Toggle Live Textile Preview (Side-by-Side)", "", [this, p = api->path()]() {
                if (showLivePreview_ && livePreviewFile_ == p) closeLiveDocPreview();
                else openLiveDocPreview(p);
            });
        }
    }
    add("View", "Explorer", "", [&]() { selectSidebar(SidebarView::Explorer); });
    add("View", "Search & Replace", keybindManager_.chordFor("zd.search"), [&]() { activeSidebar_ = SidebarView::Intel; sidebarOpen_ = true; });
    add("View", "Terminal / Sessions", keybindManager_.chordFor("zd.terminal.toggle"), [&]() { openBottomTab(BottomTab::Terminal); });
    add("View", "Problems", "", [&]() { openBottomTab(BottomTab::Problems); });
    add("View", "Diff & Merge", "", [&]() { openBottomTab(BottomTab::Diff); });
    add("View", "Tests & Sanitizers", "", [&]() { openBottomTab(BottomTab::Tests); });
    add("View", "Pulse Notifications", "", [&]() { openBottomTab(BottomTab::Notifications); });
    add("View", "Foundry & Resolve (Extensions / Conflicts)", "", [&]() { selectSidebar(SidebarView::Extensions); });
    add("View", "Welcome Screen", "", [&]() { welcome_.visible = true; });
    add("View", "Settings", "", [&]() { showSettings_ = true; });
    add("View", "Analyze Extension Conflicts", "", [&]() { runConflictAnalysis(); });
    add("View", "Rescan Workspace & Toolchain", "", [&]() {
        refreshToolchain();
        if (!workspaceRoot_.empty()) setWorkspaceRoot(workspaceRoot_);
    });

    // All Registered Extensions (Batches 1–5 + Snippets)
    add("Snippets", "Open Snippet Manager", keybindManager_.chordFor("zd.ext.snippets"), [&]() { showSnippetsModal_ = true; });
    for (const auto& sn : snippetManager_.all()) {
        add("Snippets", "Insert: " + sn.title + " [" + sn.prefix + "]", "",
            [this, sn]() { insertSnippetIntoEditor(sn); });
    }
    add("Tasks", "Open Tasks Runner", keybindManager_.chordFor("zd.ext.tasks"), [&]() { showTasksModal_ = true; });
    for (const auto& tk : taskRunner_.all()) {
        add("Tasks", "Run: " + tk.label, "", [this, tk]() { runTaskEntry(tk); });
    }
    add("Bookmarks", "Open Bookmarks", keybindManager_.chordFor("zd.ext.bookmarks"), [&]() { showBookmarksModal_ = true; });
    add("Bookmarks", "Toggle Bookmark at Caret", "", [this]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            int row = 0, col = 0;
            api->getCaret(row, col);
            bool added = false;
            std::string err;
            if (bookmarkManager_.toggle(api->path(), row + 1, "", opCoordinator_, pulse_, &added, &err)) {
                bookmarkManager_.saveToFile(workspaceRoot_ / ".zerodeaths" / "bookmarks.json", preservation_, opCoordinator_, pulse_, &err);
                pushToast(added ? "Bookmark added" : "Bookmark removed", ToastKind::Info);
            }
        }
    });
    for (const auto& bm : bookmarkManager_.all()) {
        add("Bookmarks", "Jump: " + bm.label, "", [this, bm]() { openFileAtLocation(bm.file, bm.line, 1); });
    }
    add("TODOs", "Open TODO / FIXME Explorer", "", [&]() {
        showTodosModal_ = true;
        if (todoItems_.empty() && !pendingTodoScan_.has_value()) startAsyncTodoScan();
    });
    add("TODOs", "Rescan Workspace TODOs", "", [&]() { startAsyncTodoScan(); });
    add("Themes", "Open Theme & Accent Studio", "", [&]() { showThemesModal_ = true; });
    for (const auto& th : themeStudio_.presets()) {
        add("Themes", "Apply: " + th.name, "", [this, th]() {
            std::string err;
            if (themeStudio_.applyPreset(th.id, opCoordinator_, pulse_, &err)) {
                applyThemeToImGui(themeStudio_.active());
                themeStudio_.saveToFile(workspaceRoot_ / ".zerodeaths" / "theme.json", preservation_, opCoordinator_, pulse_, &err);
                pushToast("Applied theme: " + th.name, ToastKind::Success);
            }
        });
    }
    add("Keybinds", "Open Keybind & Shortcut Remapper", "Ctrl+Shift+K", [&]() { showKeybindsModal_ = true; });
    add("Docs", "Open Searchable Documentation Browser", "F1", [&]() { showDocsBrowserModal_ = true; });
    add("VCS", "Open GitHub Actions Workflow Runs", "", [&]() {
        activeSidebar_ = SidebarView::Vcs;
        sidebarOpen_ = true;
        vcsActiveTab_ = 5;
        if (!cachedGhExe_.empty() && !actionRunsLoaded_) startAsyncActionsRefresh();
    });
    add("VCS", "Refresh GitHub Actions Workflow Runs", "", [&]() {
        activeSidebar_ = SidebarView::Vcs;
        sidebarOpen_ = true;
        vcsActiveTab_ = 5;
        if (cachedGhExe_.empty()) showGhInstallPrompt_ = true;
        else startAsyncActionsRefresh();
    });
    add("VCS", "Open Pull Requests & Review Studio", "", [&]() { showPrStudioModal_ = true; });
    add("VCS", "Open GitHub Issues & Triage Tracker", "", [&]() { showIssuesModal_ = true; });
    add("Debug", "Open Binary PE/ELF & Symbol Inspector", "", [&]() { showSymbolInspectorModal_ = true; });
    add("Perf", "Open Build Time & Benchmark Regression Tracker", "", [&]() { showBenchTrackerModal_ = true; });
    add("Net", "Open HTTP / REST API Client Lab", "", [&]() { showRestClientModal_ = true; });
    add("View", "Open Live Code & Diagnostics Minimap", "", [&]() { showMinimapModal_ = true; });
    add("VCS", "Open Repo Churn & Contributor Heatmap", "", [&]() { showGitHeatmapModal_ = true; });
    add("C++", "Open Header / Module Dependency Matrix", "", [&]() { showDepMatrixModal_ = true; });
    add("Tools", "Open Structured Log & JSONL Stream Viewer", "", [&]() { showLogViewerModal_ = true; });
    add("View", "Open Workspace Disk, LOC & Process HUD", "", [&]() { showWorkspaceHudModal_ = true; });
    add("AI", "Open AI Chat (Left Pane)", "", [&]() { activeAiTab_ = 0; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; });
    add("AI", "Open Antigravity ACP Client (Left Pane)", "", [&]() { activeAiTab_ = 1; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); });
    add("AI", "Open Qoder CLI Agent (Left Pane)", "", [&]() { activeAiTab_ = 2; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); });
    add("AI", "Open GitHub Copilot CLI Agent (Left Pane)", "", [&]() { activeAiTab_ = 3; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); });
    add("AI", "Open Encrypted API Keys & Endpoints Vault", "", [&]() { showApiKeyVaultModal_ = true; });
    add("AI", "Open Workspace AI Chat History", "", [&]() { archivedChats_ = chatHistoryStore_.listChats(currentWsHistoryKey_); showAiHistoryModal_ = true; });
    add("AI", "Start New AI Chat (Archive Current)", "", [&]() { startNewAiChat(); });
    add("AI", "Open Autonomous Agent Worktree Missions", "", [&]() { showMissionsModal_ = true; });
    add("Map", "Open Interactive Architecture & Runtime Map", "", [&]() { openArchMapCanvas(); });
    add("Map", "Architecture Map: Blast-Radius / Churn Lens", "", [&]() { openArchMapCanvas(zd::extensions::MapLens::ChurnAndRisk); });
    add("Map", "Architecture Map: Live Debug / Trace Lens", "", [&]() { openArchMapCanvas(zd::extensions::MapLens::LiveDebug); });
    add("Debug", "Open Memory & Register Inspector", "", [&]() { showMemRegsModal_ = true; });
    add("Quality", "Open Fault Timeline & Self-Heal Fixer", "", [&]() { showFaultTimelineModal_ = true; });
    add("C++", "Open Header Optimizer & PCH/Unity Studio", "", [&]() { showBuildOptModal_ = true; });
    add("Tasks", "Open Multi-Step Automation Pipelines", "", [&]() { showPipelinesModal_ = true; });
    add("Data", "Open SQLite & Local Database Browser", "", [&]() { showSqliteModal_ = true; });
    add("Net", "Open Local Network, Port & Socket Monitor", "", [&]() {
        showSocketModal_ = true;
        if (socketEntries_.empty()) socketEntries_ = socketMonitor_.scanActiveSockets(opCoordinator_, &pulse_);
    });
    add("VCS", "Open Git/JJ File History & Commit Diff", "", [&]() { showDiffHistoryModal_ = true; });
    add("UI", "Open Shader Lab (GLSL/HLSL Preview & Validator)", "", [&]() {
        showShaderModal_ = true;
        if (shaderAnalysis_.uniforms.empty()) shaderAnalysis_ = zd::extensions::ShaderPreview::analyzeSource(shaderSourceBuf_);
    });
    add("C++", "Open Struct Padding & Memory Layout Visualizer", "", [&]() {
        showStructLayoutModal_ = true;
        if (structReports_.empty()) structReports_ = zd::extensions::StructLayoutAnalyzer::analyzeCode(structCodeBuf_);
    });
    add("Perf", "Open Trace & Flamegraph Viewer", "", [&]() { showFlameModal_ = true; });
    add("Languages", "Open Polyglot Language Pack (26 Languages)", "", [&]() {
        languagePack_.probeInstalled(opCoordinator_, &pulse_);
        showLanguagesModal_ = true;
    });
    add("Help", "Manage License (Trial / USER / DEV / ADMIN)", "", [&]() { showLicenseModalMgr_ = true; });
    add("Help", "Check for Updates", "", [&]() { showUpdaterModal_ = true; startAsyncUpdateCheck(true); });
    add("Help", "Export Diagnostics Bundle (Redacted)", "", [&]() { exportDiagnosticsBundle(); });
    add("AI", "Launch Agent in Isolated Workspace (jj/Git)", "", [&]() { launchAiInIsolatedWorkspace(); });
    add("Includes", "Open Header / Include Guard Manager", "", [&]() {
        showIncludesModal_ = true;
        if (includeReport_.headersScanned == 0 && !pendingIncludeScan_.has_value()) startAsyncIncludeScan();
    });
    add("Env", "Open Environment & Profile Switcher", "", [&]() { showEnvModal_ = true; });
    add("License", "Open License & SPDX Header Checker", "", [&]() {
        showLicenseModal_ = true;
        if (licenseReport_.filesScanned == 0 && !pendingLicenseScan_.has_value()) startAsyncLicenseScan();
    });
    add("Hex", "Open Hex & Binary Inspector", "", [&]() { showHexModal_ = true; });
    add("Scratchpad", "Open Scratchpad & Quick Notes", "", [&]() { showScratchpadModal_ = true; });
    add("Breadcrumbs", "Open Breadcrumbs & Symbol Bar", "", [&]() { showBreadcrumbsModal_ = true; });
    add("Regex", "Open Regex & Format Tester Lab", "", [&]() { showRegexLabModal_ = true; });
    add("Layouts", "Open Session & Layout Presets", "", [&]() { showLayoutsModal_ = true; });
    for (const auto& lp : layoutPresets_.all()) {
        add("Layouts", "Apply Layout: " + lp.name, "", [this, lp]() { applyLayoutPreset(lp); });
    }
    add("Timeline", "Open Git Blame & File Timeline", "", [&]() {
        showTimelineModal_ = true;
        startAsyncTimelineLoad();
    });
    add("Packages", "Open Package Bridge (vcpkg + Conan)", "", [&]() {
        pkgReport_ = packageBridge_.discover(workspaceRoot_, opCoordinator_, &pulse_);
        showPkgModal_ = true;
    });
    add("Tests", "Open Test Framework Adapter (GTest/Catch2/doctest)", "", [&]() {
        showTestAdaptersModal_ = true;
        if (discoveredTests_.empty() && !pendingTestDiscovery_.has_value()) startAsyncTestDiscovery();
    });
    add("Explorer", "Open Macro & Compiler Explorer (ASM / PP / LLVM IR)", "", [&]() { showExplorerModal_ = true; });
    add("CrashDump", "Open Crash Dump & Core Analyzer (WinDbg / LLDB)", "", [&]() { showCrashDumpModal_ = true; });
    add("Docs", "Open Doxygen / Docstring Generator", "", [&]() { showDocGenModal_ = true; });
    add("Telemetry", "Open Live Memory & Perf Telemetry", "", [&]() { showTelemetryModal_ = true; });
    add("Bloat", "Open Binary Size & Symbol Map Analyzer", "", [&]() { showBloatModal_ = true; });
    add("Format", "Open Clang-Format Style Designer", "", [&]() { showFormatStudioModal_ = true; });
    add("CMake", "Open CMake Target & Link Inspector", "", [&]() {
        cmakeGraphReport_ = cmakeGraph_.inspectFile(workspaceRoot_ / "CMakeLists.txt", opCoordinator_, &pulse_);
        showCMakeGraphModal_ = true;
    });
    add("Clipboard", "Open Clipboard Ring & Paste History", "", [&]() { showClipboardRingModal_ = true; });
    add("Health", "Open Project Health & Audit Dashboard", "", [&]() { showHealthAuditModal_ = true; });
    add("C++", "Open Clang-Tidy / Cppcheck / Static Analyzer Studio", "", [&]() { showStaticAnalysisModal_ = true; });
    add("Tests", "Open Coverage Runner & Diff Coverage", "", [&]() { showCoverageModal_ = true; });
    add("C++", "Open ABI & Public API Compatibility Checker", "", [&]() { showAbiGuardModal_ = true; });
    add("C++", "Open Preprocessor & Macro Expansion Explorer", "", [&]() { showPreprocessorModal_ = true; });
    add("Tests", "Open LibFuzzer / AFL Harness & Corpus Manager", "", [&]() { showFuzzModal_ = true; });
    add("VCS", "Open Three-Way Merge Conflict Center", "", [&]() { showMergeModal_ = true; });
    add("Build", "Open Build & Toolchain Matrix Dashboard", "", [&]() { showBuildMatrixModal_ = true; });
    add("Quality", "Open Diagnostic Bundle & Triage", "", [&]() { showTriageModal_ = true; });

    // Terminal & ir TUI Apps
    add("Terminal", "New Shell Session", "", [&]() { launchNewShell(); });
    add("Terminal", "Toggle TUI Mode", "", [&]() { terminalTuiMode_ = !terminalTuiMode_; openBottomTab(BottomTab::Terminal); });
    if (!cachedIrExe_.empty()) {
        for (const char* tool : {"pmon", "nettop", "fm", "gitv", "gitinfo", "sysinfo", "envv", "dua", "dbview", "request"}) {
            std::string t = tool;
            add("TUI", "ir " + t, "", [this, t]() { launchCommandInTerminal("ir " + t, cachedIrExe_, {t}, true); });
        }
        add("TUI", "ir edit (active file)", "", [this]() {
            if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
                launchCommandInTerminal("ir edit", cachedIrExe_, {"edit", api->path()}, true);
            }
        });
    }

    // Plugin commands (use stripped query so > prefix works)
    for (const auto& c : plugins_.searchCommands(needle)) {
        add(c.category, c.title, "", [this, id = c.id]() { plugins_.executeCommand(id); });
    }
    }

    // Workspace files (unified quick-open across all files, precomputed relPath)
    if (!goToLineMode && (effectiveScope == 0 || effectiveScope == 1)) {
        int fileHits = 0;
        const int maxFiles = (effectiveScope == 1) ? 80 : 40;
        for (const auto& cf : workspaceFileCache_) {
            if (effectiveScope == 0 && qLow.empty() && fileHits >= 12) break;
            if (fileHits >= maxFiles) break;
            const int scVal = scoreFuzzy("file", cf.relPath);
            if (scVal > 0) {
                // Slight boost when user specifically asked for Files or typed a path/extension
                const int boost = (effectiveScope == 1 || qLow.find('.') != std::string::npos || qLow.find('/') != std::string::npos) ? 200 : 0;
                items.push_back({"File", cf.relPath, "", scVal + boost, [this, fp = cf.fullPath]() { openFileAtLocation(fp, 1, 1); }});
                ++fileHits;
            }
        }
    }

    // Sort dynamically by relevance score when filtering
    if (!qLow.empty()) {
        std::stable_sort(items.begin(), items.end(), [](const PaletteItem& a, const PaletteItem& b) {
            return a.score > b.score;
        });
    }

    bool scrollToSelected = false;
    if (!items.empty()) {
        paletteSelectedIdx_ = std::clamp(paletteSelectedIdx_, 0, static_cast<int>(items.size()) - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) {
            paletteSelectedIdx_ = (paletteSelectedIdx_ + 1) % static_cast<int>(items.size());
            scrollToSelected = true;
        } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) {
            paletteSelectedIdx_ = (paletteSelectedIdx_ - 1 + static_cast<int>(items.size())) % static_cast<int>(items.size());
            scrollToSelected = true;
        } else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
            items[paletteSelectedIdx_].run();
            showCmdPalette_ = false;
            ImGui::End();
            return;
        }
    }

    // Dynamically compute widest badge so pills NEVER overlap labels at any font scale
    float maxBadgeW = 54.0f;
    for (const auto& it : items) {
        maxBadgeW = std::max(maxBadgeW, ImGui::CalcTextSize(it.category.c_str()).x + 16.0f);
    }
    const float labelStartX = maxBadgeW + 14.0f;
    const float listH = std::max(120.0f, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() - 6.0f);

    if (beginHiddenScroll("##zd_cp_list", ImVec2(0, listH), false)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float rowW = ImGui::GetContentRegionAvail().x;
        const float rowH = std::max(26.0f, ImGui::GetTextLineHeight() + 9.0f);
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const auto& it = items[i];
            const bool sel = (i == paletteSelectedIdx_);
            if (sel) ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.831f, 0.200f, 0.267f, 0.34f));
            if (ImGui::Selectable(("##cp_" + std::to_string(i)).c_str(), sel, 0, ImVec2(rowW, rowH))) {
                it.run();
                showCmdPalette_ = false;
            }
            if (sel) {
                ImGui::PopStyleColor();
                if (scrollToSelected) ImGui::SetScrollHereY(0.5f);
            }

            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            if (sel) {
                dl->AddRectFilled(a, ImVec2(a.x + 3.0f, b.y), palette::kCrimsonHot, 1.0f);
            }
            ImU32 catCol = palette::kAsh;
            if (it.category == "Build") catCol = palette::kCrimsonHot;
            else if (it.category == "Debug") catCol = palette::kEmerald;
            else if (it.category == "C++") catCol = palette::kIceBlue;
            else if (it.category == "Git") catCol = palette::kGold;
            else if (it.category == "TUI" || it.category == "Terminal") catCol = palette::kCyan;
            else if (it.category == "Snippets") catCol = palette::kEmerald;
            else if (it.category == "Tasks") catCol = palette::kGold;
            else if (it.category == "Bookmarks") catCol = palette::kCyan;
            else if (it.category == "TODOs") catCol = palette::kCrimsonHot;
            else if (it.category == "Themes") catCol = palette::kAmethyst;
            else if (it.category == "Keybinds") catCol = palette::kIceBlue;
            else if (it.category == "Includes" || it.category == "License") catCol = palette::kGold;
            else if (it.category == "Env" || it.category == "Hex" || it.category == "Scratchpad") catCol = palette::kCyan;
            else if (it.category == "Breadcrumbs" || it.category == "Layouts" || it.category == "Packages") catCol = palette::kEmerald;
            else if (it.category == "Regex" || it.category == "Timeline") catCol = palette::kAmethyst;
            else if (it.category == "Tests" || it.category == "Docs") catCol = palette::kIceBlue;
            else if (it.category == "Explorer" || it.category == "CrashDump" || it.category == "Telemetry") catCol = palette::kCrimsonHot;
            else if (it.category == "Bloat" || it.category == "CMake") catCol = palette::kGold;
            else if (it.category == "Format" || it.category == "Clipboard") catCol = palette::kCyan;
            else if (it.category == "Health") catCol = palette::kEmerald;
            else if (it.category == "File" || it.category == "Symbol" || it.category == "Line") catCol = palette::kAmethyst;

            const float midY = (a.y + b.y) * 0.5f;
            drawBadgePill(dl, ImVec2(a.x + maxBadgeW * 0.5f + 4.0f, midY), it.category.c_str(),
                          (catCol & 0x00FFFFFFu) | 0x36000000u, catCol);

            float rightReserve = 12.0f;
            if (!it.shortcut.empty()) {
                rightReserve = ImGui::CalcTextSize(it.shortcut.c_str()).x + 26.0f;
            }
            dl->PushClipRect(ImVec2(a.x + labelStartX, a.y), ImVec2(b.x - rightReserve, b.y), true);
            dl->AddText(ImVec2(a.x + labelStartX, midY - ImGui::GetTextLineHeight() * 0.5f),
                        sel ? palette::kIvory : palette::kBone, it.label.c_str());
            dl->PopClipRect();

            if (!it.shortcut.empty()) {
                const ImVec2 ks = ImGui::CalcTextSize(it.shortcut.c_str());
                const ImVec2 kb(b.x - 8.0f, midY + ks.y * 0.5f + 1.5f);
                const ImVec2 ka(kb.x - ks.x - 10.0f, midY - ks.y * 0.5f - 1.5f);
                dl->AddRectFilled(ka, kb, IM_COL32(28, 34, 48, 255), 3.0f);
                dl->AddRect(ka, kb, IM_COL32(72, 86, 112, 200), 3.0f);
                dl->AddText(ImVec2(ka.x + 5.0f, ka.y + 1.5f), palette::kBone, it.shortcut.c_str());
            }
        }
        if (items.empty()) ImGui::TextDisabled("No matching files, commands, or symbols.");
    }
    endHiddenScroll();
    ImGui::Separator();
    ImGui::TextDisabled("%zu result(s)   •   Ctrl+P All/Files   •   Ctrl+Shift+P Commands   •   @ Symbol   •   : Line",
                        items.size());
    ImGui::End();
}


} // namespace zd::ui
