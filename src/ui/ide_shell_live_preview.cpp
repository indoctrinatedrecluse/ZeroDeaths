// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/ide_shell.hpp"
#include "ui/ide_shell_internal.hpp"
#include "ui/theme.hpp"
#include "workbench.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <sstream>

namespace zd::ui {

namespace {

using shell_internal::readFileText;

/// Word-wraps styled inline spans across the available width so narrow split panes
/// never clip or overflow paragraphs.
void renderWrappedInlines(const std::vector<zd::docs::InlineSpan>& spans,
                          float fontScale,
                          const std::function<void(const std::string&)>& onOpenLink) {
    ImGui::SetWindowFontScale(fontScale);
    const float maxX = ImGui::GetCursorPosX() + std::max(80.0f, ImGui::GetContentRegionAvail().x);
    bool atLineStart = true;

    auto placeToken = [&](const std::string& token, zd::docs::InlineKind kind, const std::string& url) {
        if (token.empty()) return;
        const ImVec2 ts = ImGui::CalcTextSize(token.c_str());
        const bool isSpaceOnly = std::all_of(token.begin(), token.end(),
                                             [](unsigned char c) { return c == ' ' || c == '\t'; });
        if (!atLineStart && !isSpaceOnly && ImGui::GetCursorPosX() + ts.x > maxX) {
            atLineStart = true; // wrap cleanly to next line
        } else if (!atLineStart) {
            ImGui::SameLine(0.0f, 0.0f);
        }
        if (atLineStart && isSpaceOnly) return;
        atLineStart = false;

        switch (kind) {
        case zd::docs::InlineKind::Text:
            ImGui::TextUnformatted(token.c_str());
            break;
        case zd::docs::InlineKind::Bold:
            ImGui::TextColored(palette::ivoryVec(), "%s", token.c_str());
            break;
        case zd::docs::InlineKind::Italic:
            ImGui::TextColored(ImVec4(0.84f, 0.88f, 0.96f, 0.92f), "%s", token.c_str());
            break;
        case zd::docs::InlineKind::Strike: {
            const ImVec2 a = ImGui::GetCursorScreenPos();
            ImGui::TextDisabled("%s", token.c_str());
            const ImVec2 b = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine(
                ImVec2(a.x, (a.y + b.y) * 0.5f),
                ImVec2(b.x, (a.y + b.y) * 0.5f),
                IM_COL32(160, 160, 160, 220), 1.0f);
            break;
        }
        case zd::docs::InlineKind::Inserted: {
            const ImVec2 a = ImGui::GetCursorScreenPos();
            ImGui::TextColored(palette::emeraldVec(), "%s", token.c_str());
            const ImVec2 b = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine(
                ImVec2(a.x, b.y - 1.0f),
                ImVec2(b.x, b.y - 1.0f),
                palette::kEmerald, 1.0f);
            break;
        }
        case zd::docs::InlineKind::Code: {
            ImDrawList* cdl = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            cdl->AddRectFilled(ImVec2(p.x - 2.0f, p.y - 1.0f),
                               ImVec2(p.x + ts.x + 2.0f, p.y + ts.y + 1.0f),
                               IM_COL32(36, 44, 62, 230), 3.0f);
            ImGui::TextColored(palette::goldVec(), "%s", token.c_str());
            break;
        }
        case zd::docs::InlineKind::Link: {
            ImGui::TextColored(palette::cyanVec(), "%s", token.c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ImGui::SetTooltip("%s", url.c_str());
            }
            if (ImGui::IsItemClicked() && !url.empty()) {
                onOpenLink(url);
            }
            break;
        }
        }
    };

    for (const auto& sp : spans) {
        if (sp.kind == zd::docs::InlineKind::Code || sp.kind == zd::docs::InlineKind::Link) {
            placeToken(sp.text, sp.kind, sp.url);
            continue;
        }
        // Split non-atomic runs into word & whitespace tokens for smooth line wrapping
        std::size_t i = 0;
        while (i < sp.text.size()) {
            const bool isWs = std::isspace(static_cast<unsigned char>(sp.text[i])) != 0;
            std::size_t j = i + 1;
            while (j < sp.text.size() &&
                   (std::isspace(static_cast<unsigned char>(sp.text[j])) != 0) == isWs) {
                ++j;
            }
            std::string tok = sp.text.substr(i, j - i);
            if (tok.find('\n') != std::string::npos) {
                atLineStart = true;
            } else {
                placeToken(tok, sp.kind, sp.url);
            }
            i = j;
        }
    }
    ImGui::SetWindowFontScale(1.0f);
}

} // namespace

ShellRect IdeShell::editorRect() const {
    if (showLivePreview_ && !showDiffCanvas_ && !welcome_.visible) {
        const float halfW = std::max(240.0f, centerRect_.w * 0.5f - 2.0f);
        return {centerRect_.x, centerRect_.y, halfW, centerRect_.h};
    }
    return centerRect_;
}

void IdeShell::openLiveDocPreview(const std::filesystem::path& filePath) {
    const auto kind = zd::docs::detectDocPreviewKind(filePath);
    if (kind == zd::docs::DocPreviewKind::None) return;
    openFileAtLocation(filePath, 1, 1);
    livePreviewFile_ = filePath;
    livePreviewKind_ = kind;
    livePreviewCachedVersion_ = -1;
    livePreviewCachedMtime_ = 0;
    livePreviewTotalLines_ = 1;
    livePreviewBlocks_.clear();
    showDiffCanvas_ = false;
    welcome_.visible = false;
    showLivePreview_ = true;
    pushToast(std::string("Opened side-by-side ") + zd::docs::docPreviewKindLabel(kind) + " preview", ToastKind::Info);
}

void IdeShell::closeLiveDocPreview() {
    showLivePreview_ = false;
    livePreviewKind_ = zd::docs::DocPreviewKind::None;
    livePreviewFile_.clear();
    livePreviewBlocks_.clear();
    livePreviewCachedVersion_ = -1;
    livePreviewCachedMtime_ = 0;
    livePreviewTotalLines_ = 1;
}

void IdeShell::renderLivePreviewPane() {
    if (!showLivePreview_ || livePreviewKind_ == zd::docs::DocPreviewKind::None) return;

    std::string sourceText;
    bool usingLiveBuffer = false;
    int liveVer = -1;
    int caretRow = 0;
    int totalLines = 1;
    if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
        const std::filesystem::path activePath = api->path();
        const auto activeKind = zd::docs::detectDocPreviewKind(activePath);
        if (activeKind != zd::docs::DocPreviewKind::None) {
            if (activePath != livePreviewFile_) {
                livePreviewFile_ = activePath;
                livePreviewKind_ = activeKind;
                livePreviewCachedVersion_ = -1;
                livePreviewCachedMtime_ = 0;
            }
            usingLiveBuffer = true;
            liveVer = api->version();
            if (liveVer != livePreviewCachedVersion_) {
                sourceText = api->text();
                livePreviewBlocks_ = zd::docs::parseDocForPreview(livePreviewKind_, sourceText);
                livePreviewTotalLines_ =
                    std::max(1, static_cast<int>(std::count(sourceText.begin(), sourceText.end(), '\n')) + 1);
                livePreviewCachedVersion_ = liveVer;
            }
            if (livePreviewSyncScroll_) {
                int col = 0;
                api->getCaret(caretRow, col);
                totalLines = livePreviewTotalLines_;
            }
        }
    }

    if (!usingLiveBuffer && !livePreviewFile_.empty()) {
        std::error_code ec;
        const auto mtime = std::filesystem::exists(livePreviewFile_, ec)
                               ? std::filesystem::last_write_time(livePreviewFile_, ec).time_since_epoch().count()
                               : 0;
        if (mtime != livePreviewCachedMtime_ || livePreviewBlocks_.empty()) {
            sourceText = readFileText(livePreviewFile_);
            livePreviewBlocks_ = zd::docs::parseDocForPreview(livePreviewKind_, sourceText);
            livePreviewCachedMtime_ = mtime;
        }
    }

    const float leftW = std::max(240.0f, centerRect_.w * 0.5f - 2.0f);
    const float px = centerRect_.x + leftW + 4.0f;
    const float pw = std::max(180.0f, centerRect_.w - leftW - 4.0f);

    ImDrawList* fgDl = ImGui::GetForegroundDrawList();
    fgDl->AddLine(ImVec2(centerRect_.x + leftW + 1.5f, centerRect_.y),
                  ImVec2(centerRect_.x + leftW + 1.5f, centerRect_.y + centerRect_.h),
                  palette::kCrimson, 1.5f);

    ImGui::SetNextWindowPos(ImVec2(px, centerRect_.y));
    ImGui::SetNextWindowSize(ImVec2(pw, centerRect_.h));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.052f, 0.060f, 0.084f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGuiWindowFlags wf = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                          ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                          ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollbar;
    if (ImGui::Begin("##zd_live_doc_preview", nullptr, wf)) {
        const char* kindLbl = zd::docs::docPreviewKindLabel(livePreviewKind_);
        const ImVec4 badgeCol = (livePreviewKind_ == zd::docs::DocPreviewKind::Markdown)
                                    ? palette::cyanVec()
                                    : palette::goldVec();
        ImGui::TextColored(badgeCol, "[%s]", kindLbl);
        ImGui::SameLine();
        ImGui::TextColored(palette::ivoryVec(), "%s", livePreviewFile_.filename().string().c_str());
        ImGui::SameLine();
        ImGui::TextDisabled(usingLiveBuffer ? "(live)" : "(disk)");
        if (pw >= 450.0f) {
            ImGui::SameLine(std::max(160.0f, pw - 275.0f));
        }
        ImGui::Checkbox("Sync", &livePreviewSyncScroll_);
        ImGui::SameLine();
        if (ImGui::SmallButton("Refresh")) {
            livePreviewCachedVersion_ = -1;
            livePreviewCachedMtime_ = 0;
            livePreviewTotalLines_ = 1;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Close")) {
            closeLiveDocPreview();
        }
        ImGui::Separator();

        auto openLinkCb = [this](const std::string& url) { openUrlInBrowser(url); };

        ImGui::BeginChild("##zd_lp_scroll", ImVec2(0, 0), false);
        if (livePreviewSyncScroll_ && usingLiveBuffer && totalLines > 1) {
            const float ratio = std::clamp(static_cast<float>(caretRow) / static_cast<float>(totalLines - 1), 0.0f, 1.0f);
            const float maxS = ImGui::GetScrollMaxY();
            if (maxS > 0.0f) ImGui::SetScrollY(ratio * maxS);
        }

        int listCounters[8]{};
        for (std::size_t bi = 0; bi < livePreviewBlocks_.size(); ++bi) {
            const auto& blk = livePreviewBlocks_[bi];
            if (blk.kind != zd::docs::BlockKind::NumberedItem) {
                for (int& c : listCounters) c = 0;
            }
            ImGui::PushID(static_cast<int>(bi));
            switch (blk.kind) {
            case zd::docs::BlockKind::Heading: {
                ImGui::Spacing();
                const float scale = (blk.level == 1) ? 1.48f : (blk.level == 2) ? 1.30f :
                                    (blk.level == 3) ? 1.16f : (blk.level == 4) ? 1.08f : 1.0f;
                renderWrappedInlines(blk.inlines, scale, openLinkCb);
                if (blk.level <= 2) {
                    const ImVec2 a = ImGui::GetCursorScreenPos();
                    ImGui::GetWindowDrawList()->AddLine(
                        ImVec2(a.x, a.y), ImVec2(a.x + ImGui::GetContentRegionAvail().x, a.y),
                        (blk.level == 1) ? palette::kCrimson : IM_COL32(72, 86, 118, 220),
                        (blk.level == 1) ? 1.6f : 1.0f);
                    ImGui::Dummy(ImVec2(0, 4.0f));
                }
                break;
            }
            case zd::docs::BlockKind::Paragraph:
                renderWrappedInlines(blk.inlines, 1.0f, openLinkCb);
                ImGui::Spacing();
                break;
            case zd::docs::BlockKind::Rule:
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                break;
            case zd::docs::BlockKind::Quote: {
                const ImVec2 sp = ImGui::GetCursorScreenPos();
                ImGui::Indent(14.0f);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.08f, 0.095f, 0.13f, 0.90f));
                ImGui::BeginChild("##bq", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
                renderWrappedInlines(blk.inlines, 1.0f, openLinkCb);
                ImGui::EndChild();
                ImGui::PopStyleColor();
                const ImVec2 ep = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddRectFilled(
                    ImVec2(sp.x + 2.0f, sp.y), ImVec2(sp.x + 6.0f, ep.y), palette::kCrimson, 2.0f);
                ImGui::Unindent(14.0f);
                ImGui::Spacing();
                break;
            }
            case zd::docs::BlockKind::CodeBlock: {
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.032f, 0.038f, 0.056f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.24f, 0.28f, 0.38f, 0.8f));
                ImGui::BeginChild("##cb", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
                if (!blk.language.empty()) {
                    ImGui::TextColored(palette::cyanVec(), "%s", blk.language.c_str());
                    ImGui::SameLine();
                }
                if (ImGui::SmallButton("Copy")) ImGui::SetClipboardText(blk.rawText.c_str());
                ImGui::Separator();
                ImGui::TextUnformatted(blk.rawText.c_str());
                ImGui::EndChild();
                ImGui::PopStyleColor(2);
                ImGui::Spacing();
                break;
            }
            case zd::docs::BlockKind::BulletItem: {
                ImGui::Indent(10.0f + blk.level * 14.0f);
                if (blk.isTask) {
                    ImGui::TextColored(blk.checked ? palette::emeraldVec() : palette::ashVec(),
                                       blk.checked ? "[x]" : "[ ]");
                } else {
                    ImGui::TextColored(palette::crimsonVec(), "•");
                }
                ImGui::SameLine();
                renderWrappedInlines(blk.inlines, 1.0f, openLinkCb);
                ImGui::Unindent(10.0f + blk.level * 14.0f);
                break;
            }
            case zd::docs::BlockKind::NumberedItem: {
                const int d = std::clamp(blk.level, 0, 7);
                const int num = (blk.number > 0) ? blk.number : (++listCounters[d]);
                ImGui::Indent(10.0f + d * 14.0f);
                ImGui::TextColored(palette::goldVec(), "%d.", num);
                ImGui::SameLine();
                renderWrappedInlines(blk.inlines, 1.0f, openLinkCb);
                ImGui::Unindent(10.0f + d * 14.0f);
                break;
            }
            case zd::docs::BlockKind::Table: {
                if (!blk.tableRows.empty()) {
                    const int cols = static_cast<int>(blk.tableRows[0].size());
                    if (cols > 0 && ImGui::BeginTable("##tbl", cols,
                            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable)) {
                        for (std::size_t r = 0; r < blk.tableRows.size(); ++r) {
                            ImGui::TableNextRow(blk.firstRowIsHeader && r == 0 ? ImGuiTableRowFlags_Headers : 0);
                            for (int c = 0; c < cols; ++c) {
                                ImGui::TableSetColumnIndex(c);
                                if (static_cast<std::size_t>(c) < blk.tableRows[r].size()) {
                                    renderWrappedInlines(blk.tableRows[r][c], 1.0f, openLinkCb);
                                }
                            }
                        }
                        ImGui::EndTable();
                    }
                    ImGui::Spacing();
                }
                break;
            }
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

} // namespace zd::ui
