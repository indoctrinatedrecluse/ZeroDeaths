// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "core/crash_reporter.hpp"
#include "core/version.hpp"
#include "ui/ide_shell.hpp"
#include "ui/ide_shell_internal.hpp"
#include "ui/theme.hpp"
#include "workbench.h"
#ifdef _WIN32
#include "util/windows_window.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace zd::ui {

namespace {

using shell_internal::currentExeDir;
using shell_internal::normalizeNewlines;
using shell_internal::readFileText;

constexpr const char* kUntitledSentinel = "__ZD_UNTITLED__";

} // namespace

void IdeShell::drawLicenseBadge(ImDrawList* dl, ImVec2 center, bool compact) const {
    const auto& st = licenseMgr_.state();
    std::string label = (st.tier == zd::licensing::LicenseTier::Trial)
        ? ("TRIAL " + std::to_string(st.daysRemaining) + "d")
        : zd::licensing::LicenseManager::tierLabel(st.tier);
    const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
    const float w = ts.x + (compact ? 14.0f : 22.0f);
    const float h = ts.y + (compact ? 6.0f : 10.0f);
    const ImVec2 a(center.x - w * 0.5f, center.y - h * 0.5f);
    const ImVec2 b(center.x + w * 0.5f, center.y + h * 0.5f);

    if (st.tier == zd::licensing::LicenseTier::Admin) {
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 2.8f);
        const ImU32 halo = IM_COL32(236, 190, 78, static_cast<int>(45 + 45 * pulse));
        dl->AddRectFilled(ImVec2(a.x - 2.0f, a.y - 2.0f), ImVec2(b.x + 2.0f, b.y + 2.0f), halo, 7.0f);
        dl->AddRectFilled(a, b, IM_COL32(72, 16, 24, 245), 5.0f);
        dl->AddRect(a, b, palette::kGold, 5.0f, 0, 1.6f);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), palette::kGold, label.c_str());
    } else if (st.tier == zd::licensing::LicenseTier::Dev) {
        dl->AddRectFilled(a, b, IM_COL32(34, 28, 56, 240), 5.0f);
        dl->AddRect(a, b, palette::kAmethyst, 5.0f, 0, 1.3f);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), palette::kCyan, label.c_str());
    } else if (st.tier == zd::licensing::LicenseTier::User) {
        dl->AddRectFilled(a, b, IM_COL32(20, 42, 66, 235), 5.0f);
        dl->AddRect(a, b, palette::kIceBlue, 5.0f, 0, 1.1f);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), palette::kIvory, label.c_str());
    } else if (st.tier == zd::licensing::LicenseTier::Expired) {
        dl->AddRectFilled(a, b, IM_COL32(90, 20, 26, 235), 5.0f);
        dl->AddRect(a, b, palette::kCrimsonHot, 5.0f, 0, 1.2f);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), palette::kIvory, label.c_str());
    } else {
        dl->AddRectFilled(a, b, IM_COL32(34, 38, 48, 220), 5.0f);
        dl->AddRect(a, b, palette::kSteelBright, 5.0f, 0, 1.0f);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), palette::kBone, label.c_str());
    }
}

void IdeShell::renderLicenseManagerModal() {
    if (!showLicenseModalMgr_) return;
    if (!licInitialized_) {
        std::snprintf(licKeyBuf_, sizeof(licKeyBuf_), "%s", licenseMgr_.state().licenseKey.c_str());
        std::snprintf(licUserBuf_, sizeof(licUserBuf_), "%s", licenseMgr_.state().username.c_str());
        licInitialized_ = true;
    }

    drawModalBackdrop(0.55f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(760.0f, vp->Size.x - 64.0f), std::min(620.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Zero Deaths License Manager", &showLicenseModalMgr_)) {
        ImGui::End();
        return;
    }

    const auto& st = licenseMgr_.state();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 bp = ImGui::GetCursorScreenPos();
    drawLicenseBadge(dl, ImVec2(bp.x + 56.0f, bp.y + 16.0f), false);
    ImGui::Dummy(ImVec2(124.0f, 32.0f));
    ImGui::SameLine();
    ImGui::TextColored(st.valid ? palette::emeraldVec() : palette::crimsonVec(),
                       "%s", st.lastStatusMessage.c_str());

    ImGui::TextDisabled("HWID: %s", st.hwid.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Copy HWID")) {
        ImGui::SetClipboardText(st.hwid.c_str());
        pushToast("Copied HWID to clipboard", ToastKind::Info);
    }
    if (!st.username.empty()) ImGui::Text("Assigned User: %s", st.username.c_str());
    if (!st.expiresAtIso.empty()) ImGui::Text("Expires: %s", st.expiresAtIso.c_str());
    ImGui::Separator();

    ImGui::SetNextItemWidth(-96.0f);
    ImGui::InputTextWithHint("##lic_key", "ADM-xxxx-xxxx-xxxx | DEV-xxxx-xxxx-xxxx | USER-xxxx-xxxx-xxxx",
                             licKeyBuf_, sizeof(licKeyBuf_),
                             licKeyRevealed_ ? 0 : ImGuiInputTextFlags_Password);
    ImGui::SameLine();
    if (ImGui::SmallButton(licKeyRevealed_ ? "Hide" : "Reveal")) licKeyRevealed_ = !licKeyRevealed_;

    const auto draftTier = zd::licensing::LicenseManager::tierFromPrefix(licKeyBuf_);
    ImGui::InputTextWithHint("##lic_user", "Assigned Username", licUserBuf_, sizeof(licUserBuf_));
    if (draftTier != zd::licensing::LicenseTier::Admin) {
        ImGui::InputTextWithHint("##lic_pass", "Password (required for USER & DEV licenses)",
                                 licPassBuf_, sizeof(licPassBuf_), ImGuiInputTextFlags_Password);
    } else {
        ImGui::TextDisabled("ADM- licenses skip password verification (username + HWID recorded).");
    }

    const bool busy = pendingLicOp_.has_value();
    if (ImGui::Button(busy ? "Working..." : "Activate License") && !busy) {
        const std::string k = licKeyBuf_, u = licUserBuf_, pw = licPassBuf_;
        pendingLicOp_ = std::async(std::launch::async, [this, k, u, pw]() {
            return licenseMgr_.activate(k, u, pw, ZD_APP_VERSION);
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Revalidate") && !busy) {
        pendingLicOp_ = std::async(std::launch::async, [this]() {
            return licenseMgr_.revalidate();
        });
    }
    if (st.isPaid()) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.58f, 0.16f, 0.20f, 0.90f));
        if (ImGui::Button("Remove License") && !busy) {
            const std::string pw = licPassBuf_;
            pendingLicOp_ = std::async(std::launch::async, [this, pw]() {
                return licenseMgr_.removeLicense(pw);
            });
        }
        ImGui::PopStyleColor();
    }
    if (!licFeedbackMsg_.empty()) {
        ImGui::TextColored(licFeedbackOk_ ? palette::emeraldVec() : palette::crimsonVec(),
                           "%s", licFeedbackMsg_.c_str());
    }

    ImGui::Separator();
    ImGui::TextColored(palette::ivoryVec(), "License Agreement & Third-Party Acknowledgements");
    if (beginHiddenScroll("##zd_full_license_txt", ImVec2(0, 0), true)) {
        const std::filesystem::path exeLic = currentExeDir() / "LICENSE";
        const std::string licTxt = readFileText(std::filesystem::exists(exeLic) ? exeLic
                                              : (workspaceRoot_.empty() ? "LICENSE" : (workspaceRoot_ / "LICENSE")));
        ImGui::TextWrapped("%s", licTxt.empty()
                                     ? "Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.\nContact: abmitra1999@gmail.com"
                                     : licTxt.c_str());
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::startAsyncUpdateCheck(bool manual) {
    if (pendingUpdateCheck_.has_value()) return;
    pendingUpdateCheck_ = std::async(std::launch::async, [this]() {
        return autoUpdater_.checkForUpdates(ZD_APP_VERSION);
    });
    if (manual) pushToast("Checking for Zero Deaths updates...", ToastKind::Info);
}

void IdeShell::renderUpdaterModal() {
    if (!showUpdaterModal_) return;
    drawModalBackdrop(0.52f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(680.0f, vp->Size.x - 64.0f), std::min(500.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Zero Deaths Updater", &showUpdaterModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimson);

    if (pendingUpdateCheck_.has_value()) {
        ImGui::TextColored(palette::cyanVec(), "Checking GitHub Releases...");
    } else if (!updateInfo_.error.empty()) {
        ImGui::TextColored(palette::goldVec(), "%s", updateInfo_.error.c_str());
    } else if (updateInfo_.updateAvailable) {
        ImGui::TextColored(palette::emeraldVec(), "Update Available:  v%s  ->  v%s",
                           updateInfo_.currentVersion.c_str(), updateInfo_.latestVersion.c_str());
    } else if (updateInfo_.checked) {
        ImGui::TextColored(palette::emeraldVec(), "You are up to date (v%s).",
                           updateInfo_.currentVersion.c_str());
    }

    if (ImGui::SmallButton("Check Again") && !pendingUpdateCheck_.has_value()) {
        startAsyncUpdateCheck(true);
    }
    ImGui::Separator();

    if (!updateInfo_.releaseNotesMarkdown.empty()) {
        ImGui::TextColored(palette::ivoryVec(), "Release Notes");
        if (beginHiddenScroll("##zd_upd_notes", ImVec2(0, 220.0f), true)) {
            std::istringstream iss(updateInfo_.releaseNotesMarkdown);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.rfind("# ", 0) == 0) {
                    ImGui::TextColored(palette::goldVec(), "%s", line.substr(2).c_str());
                } else if (line.rfind("## ", 0) == 0) {
                    ImGui::TextColored(palette::cyanVec(), "%s", line.substr(3).c_str());
                } else if (line.rfind("### ", 0) == 0) {
                    ImGui::TextColored(palette::ivoryVec(), "%s", line.substr(4).c_str());
                } else if (line.rfind("- ", 0) == 0 || line.rfind("* ", 0) == 0) {
                    ImGui::BulletText("%s", line.substr(2).c_str());
                } else {
                    ImGui::TextWrapped("%s", line.c_str());
                }
            }
        }
        endHiddenScroll();
    }

    if (updateDownload_.active.load() || updateDownload_.finished.load()) {
        const auto dlNow = updateDownload_.downloadedBytes.load();
        const auto dlTot = updateDownload_.totalBytes.load();
        const float frac = (dlTot > 0) ? static_cast<float>(dlNow) / static_cast<float>(dlTot) : 0.0f;
        char pbuf[96]{};
        std::snprintf(pbuf, sizeof(pbuf), "%s / %s (%.0f%%)",
                      zd::extensions::WorkspaceHud::formatBytes(dlNow).c_str(),
                      zd::extensions::WorkspaceHud::formatBytes(dlTot).c_str(),
                      frac * 100.0f);
        ImGui::ProgressBar(frac, ImVec2(-1, 22.0f), pbuf);
        if (updateDownload_.finished.load() && updateDownload_.ok.load()) {
            if (updateDownload_.verified.load()) {
                ImGui::TextColored(palette::emeraldVec(), "Integrity verified (SHA-256 & publisher signature).");
                if (ImGui::Button("Install & Restart")) {
                    acp_.stopAgentProcess();
                    triggerStopDebugging();
                    saveState();
                    forceExitApproved_ = true;
                    zd::updater::AutoUpdater::launchInstallerAndCleanup(updateDownload_.savedPath);
#ifdef _WIN32
                    windowsClose();
#endif
                }
            } else {
                ImGui::TextColored(palette::crimsonVec(),
                                   "Update blocked: integrity could not be verified. %s",
                                   updateDownload_.error.c_str());
            }
        } else if (updateDownload_.finished.load() && !updateDownload_.ok.load() && !updateDownload_.error.empty()) {
            ImGui::TextColored(palette::crimsonVec(), "Update rejected: %s", updateDownload_.error.c_str());
        }
    } else if (updateInfo_.updateAvailable && !updateInfo_.downloadUrl.empty()) {
        if (ImGui::Button("Download & Update")) {
            const auto dest = std::filesystem::temp_directory_path() / "ZeroDeathsUpdater" /
                              (updateInfo_.assetName.empty() ? "ZeroDeaths-Setup-win-x64.exe" : updateInfo_.assetName);
            const std::string url = updateInfo_.downloadUrl;
            const std::string expSha = updateInfo_.expectedSha256;
            pendingUpdateDownload_ = std::async(std::launch::async, [this, url, dest, expSha]() {
                return autoUpdater_.downloadUpdate(url, dest, updateDownload_, expSha);
            });
        }
    } else if (updateInfo_.updateAvailable && !updateInfo_.htmlUrl.empty()) {
        if (ImGui::Button("Open Release Page")) openUrlInBrowser(updateInfo_.htmlUrl);
    }
    ImGui::End();
}

void IdeShell::renderLanguagesModal() {
    if (!showLanguagesModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(820.0f, vp->Size.x - 64.0f), std::min(560.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Polyglot Language Pack (26 Languages — Free in Trial)", &showLanguagesModal_)) {
        ImGui::End();
        return;
    }
    if (ImGui::SmallButton("Rescan Compilers / Runtimes")) {
        languagePack_.probeInstalled(opCoordinator_, &pulse_);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("All language support, syntax highlighting & starter snippets are unlocked in Trial mode.");
    ImGui::Separator();

    if (ImGui::BeginTable("##zd_lang_tbl", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("Language", ImGuiTableColumnFlags_WidthFixed, 140.0f);
        ImGui::TableSetupColumn("Compiler / Runtime", ImGuiTableColumnFlags_WidthFixed, 140.0f);
        ImGui::TableSetupColumn("LSP", ImGuiTableColumnFlags_WidthFixed, 150.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 88.0f);
        ImGui::TableSetupColumn("Snippet", ImGuiTableColumnFlags_WidthFixed, 86.0f);
        ImGui::TableHeadersRow();
        for (const auto& l : languagePack_.languages()) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(l.displayName.c_str());
            ImGui::TableSetColumnIndex(1); ImGui::TextDisabled("%s", l.compilerOrRuntime.c_str());
            ImGui::TableSetColumnIndex(2); ImGui::TextDisabled("%s", l.lspServer.c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::TextColored(l.installed ? palette::emeraldVec() : palette::ashVec(),
                               l.installed ? "Installed" : "Missing");
            ImGui::TableSetColumnIndex(4);
            if (ImGui::SmallButton(("Copy##ls_" + l.id).c_str())) {
                ImGui::SetClipboardText(l.starterSnippet.c_str());
                pushToast("Copied " + l.displayName + " starter snippet", ToastKind::Success);
            }
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

bool IdeShell::isBufferModifiedVsDisk(const std::filesystem::path& path, const std::string& bufferText) {
    if (path.empty()) {
        return !bufferText.empty();
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return !bufferText.empty();
    }
    const std::string disk = readFileText(path);
    return normalizeNewlines(bufferText) != normalizeNewlines(disk);
}

int IdeShell::confirmCloseTab(const std::string& path, const std::string& bufferText) {
    const std::string key = path.empty() ? std::string(kUntitledSentinel) : path;
    if (!approvedCloseTabPath_.empty() && approvedCloseTabPath_ == key) {
        const int act = approvedCloseTabAction_;
        approvedCloseTabPath_.clear();
        approvedCloseTabAction_ = -1;
        return act;
    }
    // Clean / AI auto-saved (matching disk) -> close immediately without prompt
    if (!isBufferModifiedVsDisk(path, bufferText)) {
        return 1;
    }
    pendingCloseTabPath_ = key;
    unsavedFilesList_ = {path.empty() ? "Untitled" : path};
    unsavedModalForExit_ = false;
    showUnsavedModal_ = true;
    return 2;
}

std::string IdeShell::takePendingCloseTabPath(int* outAction) {
    if (approvedCloseTabPath_.empty()) return {};
    if (outAction) *outAction = approvedCloseTabAction_;
    return approvedCloseTabPath_;
}

void IdeShell::syncOpenTabSnapshot(const std::vector<std::pair<std::string, std::string>>& tabs) {
    openTabSnapshot_ = tabs;
}

bool IdeShell::consumeSaveAllRequest() {
    if (!saveAllRequested_) return false;
    saveAllRequested_ = false;
    return true;
}

bool IdeShell::requestExitWithSafetyPrompt() {
    if (forceExitApproved_) return false;
    std::vector<std::string> dirty;
    std::string activePath;
    if (auto* api = workbench_.activeApi()) {
        activePath = api->hasPath() ? api->path() : std::string{};
        if (isBufferModifiedVsDisk(activePath, api->text())) {
            dirty.push_back(activePath.empty() ? "Untitled" : activePath);
        }
    }
    for (const auto& [tp, buf] : openTabSnapshot_) {
        if (tp == activePath) continue;
        if (isBufferModifiedVsDisk(tp, buf)) {
            dirty.push_back(tp.empty() ? "Untitled" : tp);
        }
    }
    if (dirty.empty()) {
        saveState();
        forceExitApproved_ = true;
        return false;
    }
    unsavedFilesList_ = std::move(dirty);
    unsavedModalForExit_ = true;
    showUnsavedModal_ = true;
    return true;
}

void IdeShell::renderUnsavedChangesModal() {
    if (!showUnsavedModal_) return;
    ImGui::OpenPopup("##zd_unsaved_modal");
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(540.0f, 0.0f), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("##zd_unsaved_modal", &showUnsavedModal_,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::TextColored(palette::crimsonVec(),
                           unsavedModalForExit_ ? "UNSAVED CHANGES BEFORE EXIT"
                                                : "UNSAVED CHANGES IN FILE");
        ImGui::Separator();
        ImGui::TextWrapped("%s", unsavedModalForExit_
                                     ? "The following open file(s) have unsaved modifications. Save them before exiting?"
                                     : "This file has unsaved modifications. Do you want to save before closing?");
        ImGui::Spacing();
        for (const auto& f : unsavedFilesList_) {
            ImGui::BulletText("%s", std::filesystem::path(f).filename().string().c_str());
        }
        ImGui::Spacing();
        ImGui::Separator();
        if (unsavedModalForExit_) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.52f, 0.34f, 0.96f));
            if (ImGui::Button("Save All & Exit")) {
                saveAllRequested_ = true;
                exitAfterSaveAll_ = true;
                exitAfterSaveAllFrames_ = 2;
                showUnsavedModal_ = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.20f, 0.24f, 0.96f));
            if (ImGui::Button("Discard & Exit")) {
                saveState();
                forceExitApproved_ = true;
                showUnsavedModal_ = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                showUnsavedModal_ = false;
                ImGui::CloseCurrentPopup();
            }
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.52f, 0.34f, 0.96f));
            if (ImGui::Button("Save & Close")) {
                approvedCloseTabPath_ = pendingCloseTabPath_;
                approvedCloseTabAction_ = 0;
                pendingCloseTabPath_.clear();
                showUnsavedModal_ = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.20f, 0.24f, 0.96f));
            if (ImGui::Button("Discard & Close")) {
                approvedCloseTabPath_ = pendingCloseTabPath_;
                approvedCloseTabAction_ = 1;
                pendingCloseTabPath_.clear();
                showUnsavedModal_ = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                pendingCloseTabPath_.clear();
                showUnsavedModal_ = false;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
}

void IdeShell::renderFileOpModal() {
    if (!showFileOpModal_ || fileOpTarget_.empty()) return;
    ImGui::OpenPopup("##zd_file_op_modal");
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(480.0f, 0.0f), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("##zd_file_op_modal", &showFileOpModal_,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
        return;
    }

    const std::string origName = fileOpTarget_.filename().string();
    auto validLeafName = [](const char* raw) -> bool {
        const std::string n = raw ? std::string(raw) : std::string{};
        if (n.empty() || n == "." || n == ".." || n.size() > 255) return false;
        if (n.back() == ' ' || n.back() == '.') return false;
        for (unsigned char c : n) {
            if (c < 0x20 || c == 0x7F) return false;
            if (c == '/' || c == '\\' || c == ':') return false;
        }
        return true;
    };
    if (fileOpKind_ == 1) {
        ImGui::TextColored(palette::goldVec(), "RENAME FILE");
        ImGui::TextDisabled("%s", origName.c_str());
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText("##fo_name", fileOpNameBuf_, sizeof(fileOpNameBuf_));
        if (ImGui::Button("Rename") && fileOpNameBuf_[0] != '\0') {
            if (!validLeafName(fileOpNameBuf_)) {
                pushToast("Invalid file name (no path separators or reserved characters)", ToastKind::Error);
                showFileOpModal_ = false;
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                return;
            }
            auto lease = opCoordinator_.tryAcquire("fs:" + fileOpTarget_.generic_string(), "zd.explorer",
                                                   zd::resolver::LeaseMode::ExclusiveWrite);
            if (!lease.valid()) {
                pushToast("File is busy; try again", ToastKind::Warning);
                showFileOpModal_ = false;
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                return;
            }
            std::error_code ec;
            const auto dest = fileOpTarget_.parent_path() / fileOpNameBuf_;
            std::filesystem::rename(fileOpTarget_, dest, ec);
            opCoordinator_.release(lease);
            if (!ec) {
                refreshWorkspaceFileCache();
                refreshVcs();
                openFileAtLocation(dest, 1, 1);
                pushToast("Renamed to " + std::string(fileOpNameBuf_), ToastKind::Success);
            } else {
                pushToast("Rename failed: " + ec.message(), ToastKind::Error);
            }
            showFileOpModal_ = false;
            ImGui::CloseCurrentPopup();
        }
    } else if (fileOpKind_ == 2) {
        ImGui::TextColored(palette::cyanVec(), "DUPLICATE FILE");
        ImGui::TextDisabled("From: %s", origName.c_str());
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText("##fo_dup", fileOpNameBuf_, sizeof(fileOpNameBuf_));
        if (ImGui::Button("Duplicate") && fileOpNameBuf_[0] != '\0') {
            if (!validLeafName(fileOpNameBuf_)) {
                pushToast("Invalid file name (no path separators or reserved characters)", ToastKind::Error);
                showFileOpModal_ = false;
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                return;
            }
            const auto dest = fileOpTarget_.parent_path() / fileOpNameBuf_;
            const std::string content = readFileText(fileOpTarget_);
            const auto res = preservation_.atomicSave(dest, content, "duplicate");
            if (res.ok) {
                refreshWorkspaceFileCache();
                refreshVcs();
                openFileAtLocation(dest, 1, 1);
                pushToast("Duplicated to " + std::string(fileOpNameBuf_), ToastKind::Success);
            } else {
                pushToast("Duplicate failed: " + res.error, ToastKind::Error);
            }
            showFileOpModal_ = false;
            ImGui::CloseCurrentPopup();
        }
    } else if (fileOpKind_ == 3) {
        ImGui::TextColored(palette::crimsonVec(), "DELETE FILE");
        ImGui::TextWrapped("Delete '%s'? A WAL recovery backup will be saved first.", origName.c_str());
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.20f, 0.24f, 0.96f));
        if (ImGui::Button("Delete")) {
            auto lease = opCoordinator_.tryAcquire("fs:" + fileOpTarget_.generic_string(), "zd.explorer",
                                                   zd::resolver::LeaseMode::ExclusiveWrite);
            // Save a WAL snapshot for recoverability before removing
            (void)preservation_.recordSnapshot(fileOpTarget_, readFileText(fileOpTarget_), "pre-delete");
            std::error_code ec;
            const bool removed = std::filesystem::remove(fileOpTarget_, ec);
            if (lease.valid()) opCoordinator_.release(lease);
            if (removed && !ec) {
                refreshWorkspaceFileCache();
                refreshVcs();
                pushToast("Deleted " + origName + " (WAL backup kept)", ToastKind::Warning);
            } else {
                pushToast("Delete failed: " + ec.message(), ToastKind::Error);
            }
            showFileOpModal_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        showFileOpModal_ = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void IdeShell::exportDiagnosticsBundle() {
    std::vector<std::string> logs;
    if (!statusMessage_.empty()) logs.push_back("status: " + statusMessage_);
    for (const auto& ev : pulse_.events()) {
        logs.push_back("[" + ev.source + "][" + ev.code + "] " + ev.title + " — " + ev.message);
    }
    {
        pulse_.flushSessionLog();
        const auto sp = pulse_.sessionLogPath();
        if (!sp.empty()) {
            std::ifstream in(sp);
            std::vector<std::string> sessionLines;
            std::string line;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty()) sessionLines.push_back(std::move(line));
            }
            const std::size_t start =
                sessionLines.size() > 400 ? sessionLines.size() - 400 : 0;
            for (std::size_t i = start; i < sessionLines.size(); ++i) {
                logs.push_back("session: " + sessionLines[i]);
            }
        }
    }
    const auto outDir = zd::core::CrashReporter::defaultCrashDir().parent_path() / "diagnostics_bundle";
    const auto res = zd::core::CrashReporter::exportDiagnosticsBundle(outDir, workspaceRoot_, logs, ZD_APP_VERSION);
    if (res.ok) {
        pushToast("Exported redacted diagnostics (" + std::to_string(res.filesWritten.size()) + " files)",
                  ToastKind::Success);
#ifdef _WIN32
        ShellExecuteA(nullptr, "open", outDir.string().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#endif
    } else {
        pushToast("Diagnostics export failed: " + res.error, ToastKind::Error);
    }
}

void IdeShell::launchAiInIsolatedWorkspace() {
    if (workspaceRoot_.empty()) {
        pushToast("Open a workspace first to isolate an AI agent", ToastKind::Warning);
        return;
    }
    const std::string wsName = "agent-" + std::to_string(workspaces_.size() + 1);
    const auto targetPath = workspaceRoot_.parent_path() / (workspaceRoot_.filename().string() + "-" + wsName);
    auto res = vcs_.createWorkspace(wsName, targetPath, zd::vcs::WorkspaceRole::Agent);
    if (!res.ok) {
        pushToast("Isolated workspace failed: " + res.stderrText, ToastKind::Error);
        return;
    }
    acp_.createSession(wsName, targetPath);
    refreshVcs();
    activeSidebar_ = SidebarView::Ai;
    sidebarOpen_ = true;
    pushToast("Created isolated agent workspace: " + targetPath.filename().string(), ToastKind::Success);
}

} // namespace zd::ui
