// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/ghost_completer.hpp"
#include "ai/http_client.hpp"
#include "ai/secret_vault.hpp"
#include "cpp/cpp_tools.hpp"
#include "ui/ide_shell.hpp"
#include "ui/ide_shell_internal.hpp"
#include "ui/theme.hpp"
#include "workbench.h"

#include <imgui.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace zd::ui {

namespace {

using shell_internal::readFileText;

bool isRenameableSourceFile(const std::filesystem::path& p) {
    const std::string ext = p.extension().string();
    return zd::cpp::CppTools::isCppSource(p) || zd::cpp::CppTools::isCppHeader(p) ||
           ext == ".c" || ext == ".h" || ext == ".rs" || ext == ".py" ||
           ext == ".js" || ext == ".ts" || ext == ".cs" || ext == ".go" || ext == ".java";
}

} // namespace

void IdeShell::triggerLspGotoDef() {
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) {
        pushToast("Open a file first for Go to Definition", ToastKind::Info);
        return;
    }
    if (!workbench_.lspClient) {
        pushToast("LSP client unavailable", ToastKind::Warning);
        return;
    }
    if (!workbench_.lspClient->isInitialized()) {
        workbench_.lspClient->init(api->path());
        pushToast("Starting language server (clangd) — retry F12 once ready", ToastKind::Info);
        return;
    }
    workbench_.lspClient->bindEditorApi(*api);
    api->requestFocus();
    workbench_.lspClient->gotoDef.get();
}

void IdeShell::triggerLspGotoRef() {
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) {
        pushToast("Open a file first for Find References", ToastKind::Info);
        return;
    }
    if (!workbench_.lspClient) {
        pushToast("LSP client unavailable", ToastKind::Warning);
        return;
    }
    if (!workbench_.lspClient->isInitialized()) {
        workbench_.lspClient->init(api->path());
        pushToast("Starting language server (clangd) — retry Shift+F12 once ready", ToastKind::Info);
        return;
    }
    workbench_.lspClient->bindEditorApi(*api);
    api->requestFocus();
    workbench_.lspClient->gotoRef.get();
}

void IdeShell::triggerLspHover() {
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) return;
    if (!workbench_.lspClient || !workbench_.lspClient->isInitialized()) {
        pushToast("Language server not ready yet", ToastKind::Info);
        return;
    }
    workbench_.lspClient->bindEditorApi(*api);
    api->requestFocus();
    workbench_.lspClient->symbolInfo.get();
}

void IdeShell::triggerLspRestart() {
    auto* api = workbench_.activeApi();
    if (!workbench_.lspClient) return;
    workbench_.lspClient->stopServer();
    if (!workspaceRoot_.empty()) {
        workbench_.lspClient->setWorkspace(workspaceRoot_.string());
    }
    if (api && api->hasPath()) {
        workbench_.lspClient->init(api->path());
        pushToast("Restarted language server for " + std::filesystem::path(api->path()).filename().string(),
                  ToastKind::Success);
    } else {
        pushToast("Stopped language server (open a source file to start)", ToastKind::Info);
    }
}

void IdeShell::openRenameSymbolAtCaret() {
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) {
        pushToast("Open a file first to rename a symbol", ToastKind::Info);
        return;
    }
    int row = 0, col = 0;
    api->getCaret(row, col);
    const std::string ident = zd::ai::GhostCompleter::extractIdentifierAtCaret(api->line(row), col);
    if (ident.empty()) {
        pushToast("Place caret on an identifier to rename (F2)", ToastKind::Info);
        return;
    }
    renameOldSymbol_ = ident;
    std::snprintf(renameNewBuf_, sizeof(renameNewBuf_), "%s", ident.c_str());
    renamePreview_ = {};
    renamePreview_.oldName = ident;
    renamePreview_.newName = ident;
    showRenameModal_ = true;

    // Build fast workspace preview using cached file list
    std::set<std::string> touchedFiles;
    for (const auto& entry : workspaceFileCache_) {
        const auto& p = entry.fullPath;
        if (!isRenameableSourceFile(p)) continue;
        if (renamePreview_.occurrences.size() >= 250) break;
        const std::string text = readFileText(p);
        if (text.find(ident) == std::string::npos) continue;
        std::istringstream iss(text);
        std::string line;
        int lineNum = 0;
        while (std::getline(iss, line)) {
            ++lineNum;
            if (line.find(ident) == std::string::npos) continue;
            std::string dummy;
            if (zd::ai::GhostCompleter::replaceIdentifierWholeWord(line, ident, "__ZD_CHK__", dummy) > 0) {
                renamePreview_.occurrences.push_back({p, lineNum, line});
                touchedFiles.insert(p.generic_string());
                if (renamePreview_.occurrences.size() >= 250) break;
            }
        }
    }
    renamePreview_.filesAffected = touchedFiles.size();
}

void IdeShell::renderRenameSymbolModal() {
    if (!showRenameModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(680.0f, vp->Size.x - 64.0f), std::min(460.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Rename Symbol (Workspace-Wide, WAL Safe) — F2", &showRenameModal_)) {
        ImGui::End();
        return;
    }

    ImGui::Text("Symbol: ");
    ImGui::SameLine();
    ImGui::TextColored(palette::goldVec(), "%s", renameOldSymbol_.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("(%zu match(es) across %zu file(s))",
                        renamePreview_.occurrences.size(), renamePreview_.filesAffected);

    ImGui::SetNextItemWidth(-1.0f);
    const bool enterHit = ImGui::InputText("##zd_ren_new", renameNewBuf_, sizeof(renameNewBuf_),
                                           ImGuiInputTextFlags_EnterReturnsTrue);
    const std::string newName = renameNewBuf_;
    const bool valid = zd::ai::GhostCompleter::isValidIdentifier(newName) && newName != renameOldSymbol_;
    if (!valid && !newName.empty() && newName != renameOldSymbol_) {
        ImGui::TextColored(palette::crimsonVec(), "Identifier must match [A-Za-z_][A-Za-z0-9_]*");
    }

    if (ImGui::BeginChild("##zd_ren_prev", ImVec2(0, -40.0f), true)) {
        for (const auto& occ : renamePreview_.occurrences) {
            std::error_code ec;
            const auto rel = workspaceRoot_.empty() ? occ.file.filename()
                                                    : std::filesystem::relative(occ.file, workspaceRoot_, ec);
            if (ImGui::Selectable((rel.generic_string() + ":" + std::to_string(occ.line) + "  " +
                                   occ.linePreview).c_str())) {
                openFileAtLocation(occ.file, occ.line, 1);
            }
        }
        if (renamePreview_.occurrences.empty()) {
            ImGui::TextDisabled("No whole-word occurrences found in workspace cache.");
        }
    }
    ImGui::EndChild();

    ImGui::BeginDisabled(!valid);
    if (ImGui::Button("Apply Rename (WAL)") || (enterHit && valid)) {
        auto lease = opCoordinator_.tryAcquire("workspace.rename", "zd.lsp.rename",
                                               zd::resolver::LeaseMode::ExclusiveWrite);
        if (!lease.valid()) {
            pushToast("Rename blocked: workspace rename lease is busy", ToastKind::Warning);
        } else {
            std::set<std::filesystem::path> files;
            for (const auto& occ : renamePreview_.occurrences) files.insert(occ.file);
            std::size_t totalReps = 0;
            std::size_t savedFiles = 0;
            for (const auto& fp : files) {
                const std::string src = readFileText(fp);
                std::string dst;
                const std::size_t reps = zd::ai::GhostCompleter::replaceIdentifierWholeWord(
                    src, renameOldSymbol_, newName, dst);
                if (reps > 0) {
                    const auto sr = preservation_.atomicSave(fp, dst, "rename:" + renameOldSymbol_);
                    if (sr.ok) {
                        totalReps += reps;
                        ++savedFiles;
                    }
                }
            }
            opCoordinator_.release(lease);
            if (auto* api = workbench_.activeApi(); api && api->hasPath() && workbench_.fileExplorer) {
                int r = 0, c = 0;
                api->getCaret(r, c);
                workbench_.fileExplorer->loadFileContent(api->path(), [this, r, c]() {
                    if (auto* a = workbench_.activeApi()) a->requestCursorCenter(r, c);
                });
            }
            pushToast("Renamed '" + renameOldSymbol_ + "' -> '" + newName + "' (" +
                          std::to_string(totalReps) + " hits in " + std::to_string(savedFiles) + " files)",
                      ToastKind::Success);
        }
        showRenameModal_ = false;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) showRenameModal_ = false;
    ImGui::End();
}

void IdeShell::triggerGhostCompletion() {
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) {
        pushToast("Open a file for inline ghost-text completion", ToastKind::Info);
        return;
    }
    if (pendingGhost_.has_value()) return;

    const auto route = aiRouter_.selectForTask(zd::ai::TaskKind::InlineCompletion, preferLocal_);
    if (!route) {
        pushToast("No AI provider configured for InlineCompletion (open AI Keys Vault)", ToastKind::Warning);
        return;
    }
    const zd::ai::ProviderConfig* prov = nullptr;
    for (const auto& p : aiRouter_.providers()) {
        if (p.id == route->providerId) {
            prov = &p;
            break;
        }
    }
    if (!prov) return;

    int row = 0, col = 0;
    api->getCaret(row, col);
    std::string prefix, suffix;
    zd::ai::GhostCompleter::sliceContextWindow(api->text(), row, col, prefix, suffix);
    const std::string lineText = api->line(row);
    const std::string linePfx = lineText.substr(0, std::min<std::size_t>(lineText.size(), static_cast<std::size_t>(std::max(0, col))));
    const std::string prompt = zd::ai::GhostCompleter::buildCompletionPrompt(
        api->path(), api->languageId(), prefix, suffix);

    ghostPath_ = api->path();
    ghostRow_ = row;
    ghostCol_ = col;
    ghostLinePrefix_ = linePfx;
    ghostText_.clear();

    const zd::ai::ProviderConfig pCopy = *prov;
    const std::string model = route->model;
    const std::string apiKey = zd::ai::SecretVault::loadApiKey(pCopy.id);
    const std::string epOverride = zd::ai::SecretVault::loadEndpointOverride(pCopy.id);
    pendingGhost_ = std::async(std::launch::async, [pCopy, model, prompt, apiKey, epOverride]() {
        return zd::ai::AiHttpClient::sendPromptWithKey(pCopy, model, prompt, apiKey, epOverride, 12);
    });
    statusMessage_ = "Ghost completion (" + pCopy.displayName + ")...";
}

void IdeShell::tickGhostCompletion() {
    if (pendingGhost_.has_value()) {
        if (pendingGhost_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            const auto resp = pendingGhost_->get();
            pendingGhost_.reset();
            if (resp.ok) {
                const std::string raw = zd::ai::AiHttpClient::extractResponseText(
                    zd::ai::ProviderKind::OpenAiCompatible, resp.body);
                std::string reasoning, answer;
                zd::ai::AiHttpClient::splitReasoningAndAnswer(raw, reasoning, answer);
                ghostText_ = zd::ai::GhostCompleter::sanitizeCompletionText(answer, ghostLinePrefix_, 4);
                if (!ghostText_.empty()) {
                    statusMessage_ = "Ghost suggestion ready (Tab accept, Esc dismiss)";
                } else {
                    statusMessage_ = "No inline completion returned";
                }
            } else {
                statusMessage_ = "Ghost completion failed: " + resp.error;
            }
        }
    }

    // Clear stale ghost suggestion if user switched file or moved caret
    if (!ghostText_.empty()) {
        auto* api = workbench_.activeApi();
        if (!api || !api->hasPath() || api->path() != ghostPath_) {
            ghostText_.clear();
            return;
        }
        int r = 0, c = 0;
        api->getCaret(r, c);
        if (r != ghostRow_ || c != ghostCol_) {
            ghostText_.clear();
        }
    }
}

void IdeShell::renderGhostTextOverlay() {
    if (ghostText_.empty() || showDiffCanvas_ || showLivePreview_) return;
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath() || api->path() != ghostPath_) return;

    // Accept on Tab, dismiss on Esc (only when no other text input has focus)
    if (!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) && !ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ghostText_.clear();
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
            const std::string accept = ghostText_;
            ghostText_.clear();
            if (accept.find('\n') == std::string::npos) {
                ImGui::GetIO().AddInputCharactersUTF8(accept.c_str());
                statusMessage_ = "Accepted inline completion";
            } else {
                ImGui::SetClipboardText(accept.c_str());
                pushToast("Multi-line completion copied to clipboard (Ctrl+V to paste)", ToastKind::Info);
            }
            return;
        }
    }

    const auto& lay = api->layout();
    if (lay.lineHeight <= 0.5f) return;
    const float sx = api->caretScreenX();
    const float sy = lay.textPos.y + static_cast<float>(ghostRow_) * lay.lineHeight;
    if (sy < lay.panePos.y || sy > lay.panePos.y + lay.paneSize.y) return;

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    std::istringstream iss(ghostText_);
    std::string line;
    float y = sy;
    int idx = 0;
    const ImU32 ghostCol = IM_COL32(142, 184, 210, 145);
    while (std::getline(iss, line) && idx < 4) {
        const float x = (idx == 0) ? sx : lay.textPos.x;
        const ImVec2 ts = ImGui::CalcTextSize(line.c_str());
        dl->AddRectFilled(ImVec2(x - 1.0f, y), ImVec2(x + ts.x + 4.0f, y + lay.lineHeight),
                          IM_COL32(18, 28, 38, 130), 2.0f);
        dl->AddText(ImVec2(x, y), ghostCol, line.c_str());
        y += lay.lineHeight;
        ++idx;
    }
    dl->AddText(ImVec2(sx + 6.0f, sy - lay.lineHeight + 2.0f),
                IM_COL32(120, 175, 205, 170), "[Tab accept | Esc dismiss]");
}

} // namespace zd::ui
