// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/ide_shell.hpp"
#include "ui/ide_shell_internal.hpp"
#include "ui/theme.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <unordered_map>
#include <unordered_set>

namespace zd::ui {

namespace {

using shell_internal::readFileText;

std::vector<std::string> splitLinesSimple(const std::string& s) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (pos <= s.size()) {
        const auto nl = s.find('\n', pos);
        if (nl == std::string::npos) {
            std::string tail = s.substr(pos);
            if (!tail.empty() && tail.back() == '\r') tail.pop_back();
            out.push_back(std::move(tail));
            break;
        }
        std::string line = s.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(std::move(line));
        pos = nl + 1;
    }
    return out;
}

std::string joinLinesSimple(const std::vector<std::string>& lines, const std::string& eol = "\n") {
    std::string out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) out += eol;
        out += lines[i];
    }
    return out;
}

/// Reverts a single diff hunk in `diskText` (replaces new-side lines back with old-side lines).
std::string revertSingleHunk(const std::string& diskText, const zd::diff::DiffHunk& h) {
    auto lines = splitLinesSimple(diskText);
    const std::size_t startIdx = (h.newStart > 0) ? static_cast<std::size_t>(h.newStart - 1) : 0;
    std::size_t removeCount = 0;
    std::vector<std::string> replacement;
    for (const auto& l : h.lines) {
        if (l.kind == zd::diff::DiffLineKind::Context) {
            ++removeCount;
            replacement.push_back(l.text);
        } else if (l.kind == zd::diff::DiffLineKind::Added) {
            ++removeCount;
        } else if (l.kind == zd::diff::DiffLineKind::Removed) {
            replacement.push_back(l.text);
        }
    }
    if (startIdx <= lines.size()) {
        const std::size_t endIdx = std::min(lines.size(), startIdx + removeCount);
        lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(startIdx),
                    lines.begin() + static_cast<std::ptrdiff_t>(endIdx));
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(startIdx),
                     replacement.begin(), replacement.end());
    }
    const std::string eol = diskText.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    return joinLinesSimple(lines, eol);
}

} // namespace

void IdeShell::openFileDiffOnCanvas(const std::string& pathOrRel,
                                    const std::string& beforeOpt,
                                    const std::string& afterOpt) {
    if (pathOrRel.empty()) return;
    std::filesystem::path fullPath = pathOrRel;
    std::string rel = pathOrRel;
    if (fullPath.is_relative() && !workspaceRoot_.empty()) {
        fullPath = (workspaceRoot_ / fullPath).lexically_normal();
    } else if (!workspaceRoot_.empty()) {
        std::error_code ec;
        const auto rp = std::filesystem::relative(fullPath, workspaceRoot_, ec);
        if (!ec) rel = rp.generic_string();
    }
    std::string beforeText = beforeOpt;
    std::string afterText = afterOpt;
    if (afterText.empty()) afterText = readFileText(fullPath);
    if (beforeText.empty() && vcs_.isGitAvailable()) {
        const auto headRes = vcs_.readHeadFile(rel);
        if (headRes.ok) beforeText = headRes.stdoutText;
    }

    zd::diff::FileDiffDocument doc;
    doc.relativePath = rel;
    doc.statusBadge = beforeText.empty() && !afterText.empty() ? "A"
                    : (!beforeText.empty() && afterText.empty() ? "D" : "M");
    doc.hunks = zd::diff::DiffEngine::computeLineDiff(beforeText, afterText, 3);
    doc.stats = zd::diff::DiffEngine::computeStats(doc.hunks);
    openMultiDiffOnCanvas(rel, {std::move(doc)}, false);
}

void IdeShell::openMultiDiffOnCanvas(const std::string& title,
                                     std::vector<zd::diff::FileDiffDocument> docs,
                                     bool showAll) {
    diffCanvasTitle_ = title;
    diffCanvasDocs_ = std::move(docs);
    diffCanvasSelectedIdx_ = 0;
    diffCanvasShowAll_ = showAll && (diffCanvasDocs_.size() > 1);
    diffCanvasScrollHunk_ = -1;
    diffCanvasNeedsScroll_ = false;
    acceptedHunkKeys_.clear();
    showDiffCanvas_ = true;
    welcome_.visible = false;
}

void IdeShell::openAiReviewAllOnCanvas(const zd::ai::ChatBubbleMessage& msg) {
    std::vector<zd::diff::FileDiffDocument> docs;
    std::unordered_map<std::string, std::size_t> seen;
    for (const auto& tb : msg.tools) {
        if (tb.kind != "write" || tb.targetPath.empty()) continue;
        std::filesystem::path fullPath = tb.targetPath;
        std::string rel = tb.targetPath;
        if (fullPath.is_relative() && !workspaceRoot_.empty()) {
            fullPath = (workspaceRoot_ / fullPath).lexically_normal();
        } else if (!workspaceRoot_.empty()) {
            std::error_code ec;
            const auto rp = std::filesystem::relative(fullPath, workspaceRoot_, ec);
            if (!ec) rel = rp.generic_string();
        }
        std::string beforeText = tb.beforeText;
        std::string afterText = tb.afterText.empty() ? readFileText(fullPath) : tb.afterText;
        if (beforeText.empty() && vcs_.isGitAvailable()) {
            const auto headRes = vcs_.readHeadFile(rel);
            if (headRes.ok) beforeText = headRes.stdoutText;
        }
        zd::diff::FileDiffDocument doc;
        doc.relativePath = rel;
        doc.statusBadge = beforeText.empty() && !afterText.empty() ? "A"
                        : (!beforeText.empty() && afterText.empty() ? "D" : "M");
        doc.hunks = zd::diff::DiffEngine::computeLineDiff(beforeText, afterText, 3);
        doc.stats = zd::diff::DiffEngine::computeStats(doc.hunks);

        if (auto it = seen.find(rel); it != seen.end()) {
            docs[it->second] = std::move(doc);
        } else {
            seen[rel] = docs.size();
            docs.push_back(std::move(doc));
        }
    }
    if (docs.empty()) {
        pushToast("No modified/created files in this run to review.", ToastKind::Info);
        return;
    }
    openMultiDiffOnCanvas("AI Run Total Review (" + std::to_string(docs.size()) + " file(s))",
                          std::move(docs), true);
}

void IdeShell::renderEditorDiffCanvas() {
    ImGui::SetNextWindowPos(ImVec2(centerRect_.x, centerRect_.y));
    ImGui::SetNextWindowSize(ImVec2(centerRect_.w, centerRect_.h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.043f, 0.051f, 0.071f, 1.0f));

    if (!ImGui::Begin("##zd_editor_diff_canvas", nullptr,
                      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                          ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        return;
    }

    std::size_t totalAdded = 0, totalRemoved = 0, totalHunks = 0;
    for (const auto& d : diffCanvasDocs_) {
        totalAdded += d.stats.added;
        totalRemoved += d.stats.removed;
        totalHunks += d.stats.hunks;
    }

    ImGui::TextColored(palette::ivoryVec(), "DIFF REVIEW  ");
    ImGui::SameLine();
    ImGui::TextColored(palette::cyanVec(), "%s", diffCanvasTitle_.c_str());
    ImGui::SameLine(0.0f, 14.0f);
    ImGui::TextColored(palette::emeraldVec(), "+%zu", totalAdded);
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextColored(palette::crimsonVec(), "-%zu", totalRemoved);
    ImGui::SameLine(0.0f, 14.0f);

    if (ImGui::SmallButton(diffCanvasSplitMode_ ? "[Split]" : "Split")) diffCanvasSplitMode_ = true;
    ImGui::SameLine();
    if (ImGui::SmallButton(!diffCanvasSplitMode_ ? "[Inline]" : "Inline")) diffCanvasSplitMode_ = false;

    if (diffCanvasDocs_.size() > 1) {
        ImGui::SameLine(0.0f, 10.0f);
        if (ImGui::SmallButton(diffCanvasShowAll_ ? "[All Files]" : "All Files")) {
            diffCanvasShowAll_ = true;
        }
    }
    if (totalHunks > 0) {
        ImGui::SameLine(0.0f, 10.0f);
        if (ImGui::SmallButton("Prev Hunk")) {
            diffCanvasScrollHunk_ = std::max(0, diffCanvasScrollHunk_ - 1);
            diffCanvasNeedsScroll_ = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Next Hunk")) {
            diffCanvasScrollHunk_ = (diffCanvasScrollHunk_ + 1) % static_cast<int>(totalHunks);
            diffCanvasNeedsScroll_ = true;
        }
    }
    if (!diffCanvasDocs_.empty()) {
        const int idx = std::clamp(diffCanvasSelectedIdx_, 0, static_cast<int>(diffCanvasDocs_.size()) - 1);
        ImGui::SameLine(0.0f, 10.0f);
        if (ImGui::SmallButton("Open File")) {
            const auto p = diffCanvasDocs_[idx].relativePath;
            showDiffCanvas_ = false;
            openFileAtLocation(p, 1, 1);
        }
    }
    ImGui::SameLine(ImGui::GetWindowWidth() - 108.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.60f, 0.16f, 0.22f, 0.90f));
    if (ImGui::SmallButton("Close (Esc)")) showDiffCanvas_ = false;
    ImGui::PopStyleColor();

    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetCursorScreenPos().y + 2.0f, palette::kCrimson);
    ImGui::Dummy(ImVec2(0, 6.0f));

    auto drawHighlightedText = [](ImDrawList* dl, ImVec2 pos, const std::string& text,
                                  const std::vector<zd::diff::InlineSpan>& spans,
                                  ImU32 highlightBg, ImU32 fg) {
        const float lineH = ImGui::GetTextLineHeight();
        for (const auto& sp : spans) {
            if (sp.start >= text.size() || sp.length == 0) continue;
            const std::size_t end = std::min(text.size(), sp.start + sp.length);
            const float x0 = pos.x + ImGui::CalcTextSize(text.c_str(), text.c_str() + sp.start).x;
            const float x1 = pos.x + ImGui::CalcTextSize(text.c_str(), text.c_str() + end).x;
            dl->AddRectFilled(ImVec2(x0 - 1.0f, pos.y), ImVec2(x1 + 1.0f, pos.y + lineH + 2.0f),
                              highlightBg, 2.0f);
        }
        dl->AddText(pos, fg, text.c_str());
    };

    struct PendingHunkRevert {
        std::size_t docIdx = 0;
        std::size_t hunkIdx = 0;
    };
    std::optional<PendingHunkRevert> pendingRevert;

    const bool showFileRail = (diffCanvasDocs_.size() > 1);
    const float railW = showFileRail ? 235.0f : 0.0f;
    if (showFileRail) {
        ImGui::BeginChild("##zd_dc_files", ImVec2(railW, 0), true);
        ImGui::TextDisabled("FILES (%zu)", diffCanvasDocs_.size());
        ImGui::Separator();
        for (std::size_t fi = 0; fi < diffCanvasDocs_.size(); ++fi) {
            const auto& d = diffCanvasDocs_[fi];
            const bool sel = (!diffCanvasShowAll_ && diffCanvasSelectedIdx_ == static_cast<int>(fi));
            const ImVec4 bc = (d.statusBadge == "A") ? palette::emeraldVec()
                            : (d.statusBadge == "D") ? palette::crimsonVec()
                                                     : palette::goldVec();
            ImGui::TextColored(bc, "[%s]", d.statusBadge.c_str());
            ImGui::SameLine();
            const std::string lbl = std::filesystem::path(d.relativePath).filename().string() +
                                    "##dcf_" + std::to_string(fi);
            if (ImGui::Selectable(lbl.c_str(), sel)) {
                diffCanvasSelectedIdx_ = static_cast<int>(fi);
                diffCanvasShowAll_ = false;
            }
            ImGui::TextDisabled("    +%zu / -%zu  %s", d.stats.added, d.stats.removed, d.relativePath.c_str());
        }
        ImGui::EndChild();
        ImGui::SameLine();
    }

    if (beginHiddenScroll("##zd_dc_scroll", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        int hunkCursor = 0;
        const float lineH = ImGui::GetTextLineHeight() + 4.0f;
        const float gutterW = 48.0f;

        auto renderOneDoc = [&](std::size_t docIdx, const zd::diff::FileDiffDocument& doc) {
            const ImVec2 hp = ImGui::GetCursorScreenPos();
            const float fullW = std::max(400.0f, ImGui::GetContentRegionAvail().x);
            dl->AddRectFilled(hp, ImVec2(hp.x + fullW, hp.y + lineH + 4.0f), IM_COL32(22, 27, 38, 255), 4.0f);
            dl->AddLine(ImVec2(hp.x, hp.y + lineH + 4.0f), ImVec2(hp.x + fullW, hp.y + lineH + 4.0f), palette::kSteel);
            ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + 10.0f, ImGui::GetCursorPosY() + 3.0f));
            ImGui::TextColored(palette::ivoryVec(), "[%s] %s", doc.statusBadge.c_str(), doc.relativePath.c_str());
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(palette::emeraldVec(), "+%zu", doc.stats.added);
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::TextColored(palette::crimsonVec(), "-%zu", doc.stats.removed);
            ImGui::SameLine(0.0f, 14.0f);
            if (ImGui::SmallButton(("Open##dco_" + doc.relativePath).c_str())) {
                showDiffCanvas_ = false;
                openFileAtLocation(doc.relativePath, 1, 1);
            }
            ImGui::Dummy(ImVec2(0, 6.0f));

            if (doc.hunks.empty()) {
                ImGui::TextDisabled("  (No textual differences detected.)");
                ImGui::Spacing();
                return;
            }

            if (diffCanvasSplitMode_) {
                const auto rows = zd::diff::DiffEngine::computeSplitRows(doc.hunks);
                const float colW = std::max(280.0f, (ImGui::GetContentRegionAvail().x - 10.0f) * 0.5f);
                std::size_t hIdx = 0;
                for (const auto& r : rows) {
                    if (r.isHunkHeader) {
                        if (diffCanvasNeedsScroll_ && hunkCursor == diffCanvasScrollHunk_) {
                            ImGui::SetScrollHereY(0.15f);
                            diffCanvasNeedsScroll_ = false;
                        }
                        const std::string hKey = doc.relativePath + "#" + std::to_string(hIdx);
                        const bool accepted = (acceptedHunkKeys_.count(hKey) > 0);
                        const ImVec2 sp = ImGui::GetCursorScreenPos();
                        dl->AddRectFilled(sp, ImVec2(sp.x + colW * 2.0f + 6.0f, sp.y + lineH + 4.0f),
                                          accepted ? IM_COL32(20, 56, 36, 220) : IM_COL32(28, 36, 52, 240));
                        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8.0f);
                        ImGui::TextColored(accepted ? palette::emeraldVec() : palette::cyanVec(),
                                           "%s%s", r.hunkLabel.c_str(), accepted ? "  [Accepted]" : "");
                        ImGui::SameLine(0.0f, 12.0f);
                        if (!accepted) {
                            if (ImGui::SmallButton(("Accept Hunk##ah_" + hKey).c_str())) {
                                acceptedHunkKeys_.insert(hKey);
                            }
                            ImGui::SameLine();
                            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.56f, 0.16f, 0.22f, 0.90f));
                            if (ImGui::SmallButton(("Reject Hunk##rh_" + hKey).c_str())) {
                                pendingRevert = PendingHunkRevert{docIdx, hIdx};
                            }
                            ImGui::PopStyleColor();
                        }
                        ++hunkCursor;
                        ++hIdx;
                        continue;
                    }
                    const ImVec2 sp = ImGui::GetCursorScreenPos();
                    const float rightX = sp.x + colW + 4.0f;

                    const ImU32 lBg = !r.hasLeft ? IM_COL32(14, 17, 24, 180)
                                    : (r.leftKind == zd::diff::DiffLineKind::Removed)
                                          ? IM_COL32(88, 26, 32, 165)
                                          : IM_COL32(12, 15, 22, 255);
                    dl->AddRectFilled(sp, ImVec2(sp.x + colW, sp.y + lineH), lBg);
                    if (r.hasLeft) {
                        char ln[16]{};
                        std::snprintf(ln, sizeof(ln), "%4d", r.leftLine);
                        dl->AddText(ImVec2(sp.x + 4.0f, sp.y + 2.0f), palette::kDim, ln);
                        drawHighlightedText(dl, ImVec2(sp.x + gutterW, sp.y + 2.0f),
                                            r.leftText, r.leftHighlights,
                                            IM_COL32(185, 48, 60, 175),
                                            r.leftKind == zd::diff::DiffLineKind::Removed
                                                ? palette::kIvory : palette::kBone);
                    }
                    dl->AddLine(ImVec2(sp.x + colW + 2.0f, sp.y), ImVec2(sp.x + colW + 2.0f, sp.y + lineH),
                                palette::kSteel);

                    const ImU32 rBg = !r.hasRight ? IM_COL32(14, 17, 24, 180)
                                    : (r.rightKind == zd::diff::DiffLineKind::Added)
                                          ? IM_COL32(22, 74, 44, 165)
                                          : IM_COL32(12, 15, 22, 255);
                    dl->AddRectFilled(ImVec2(rightX, sp.y), ImVec2(rightX + colW, sp.y + lineH), rBg);
                    if (r.hasRight) {
                        char rn[16]{};
                        std::snprintf(rn, sizeof(rn), "%4d", r.rightLine);
                        dl->AddText(ImVec2(rightX + 4.0f, sp.y + 2.0f), palette::kDim, rn);
                        drawHighlightedText(dl, ImVec2(rightX + gutterW, sp.y + 2.0f),
                                            r.rightText, r.rightHighlights,
                                            IM_COL32(46, 158, 86, 175),
                                            r.rightKind == zd::diff::DiffLineKind::Added
                                                ? palette::kIvory : palette::kBone);
                    }
                    ImGui::Dummy(ImVec2(colW * 2.0f + 6.0f, lineH));
                }
            } else {
                const float rowW = std::max(500.0f, ImGui::GetContentRegionAvail().x);
                for (std::size_t hIdx = 0; hIdx < doc.hunks.size(); ++hIdx) {
                    const auto& h = doc.hunks[hIdx];
                    if (diffCanvasNeedsScroll_ && hunkCursor == diffCanvasScrollHunk_) {
                        ImGui::SetScrollHereY(0.15f);
                        diffCanvasNeedsScroll_ = false;
                    }
                    const std::string hKey = doc.relativePath + "#" + std::to_string(hIdx);
                    const bool accepted = (acceptedHunkKeys_.count(hKey) > 0);
                    const ImVec2 hp2 = ImGui::GetCursorScreenPos();
                    const std::string hLbl = "@@ -" + std::to_string(h.oldStart) + "," + std::to_string(h.oldCount) +
                                             " +" + std::to_string(h.newStart) + "," + std::to_string(h.newCount) + " @@";
                    dl->AddRectFilled(hp2, ImVec2(hp2.x + rowW, hp2.y + lineH + 4.0f),
                                      accepted ? IM_COL32(20, 56, 36, 220) : IM_COL32(28, 36, 52, 240));
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8.0f);
                    ImGui::TextColored(accepted ? palette::emeraldVec() : palette::cyanVec(),
                                       "%s%s", hLbl.c_str(), accepted ? "  [Accepted]" : "");
                    ImGui::SameLine(0.0f, 12.0f);
                    if (!accepted) {
                        if (ImGui::SmallButton(("Accept Hunk##iah_" + hKey).c_str())) {
                            acceptedHunkKeys_.insert(hKey);
                        }
                        ImGui::SameLine();
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.56f, 0.16f, 0.22f, 0.90f));
                        if (ImGui::SmallButton(("Reject Hunk##irh_" + hKey).c_str())) {
                            pendingRevert = PendingHunkRevert{docIdx, hIdx};
                        }
                        ImGui::PopStyleColor();
                    }
                    ++hunkCursor;

                    for (const auto& l : h.lines) {
                        const ImVec2 sp = ImGui::GetCursorScreenPos();
                        const ImU32 bg = (l.kind == zd::diff::DiffLineKind::Added) ? IM_COL32(22, 74, 44, 165)
                                       : (l.kind == zd::diff::DiffLineKind::Removed) ? IM_COL32(88, 26, 32, 165)
                                                                                     : IM_COL32(12, 15, 22, 255);
                        dl->AddRectFilled(sp, ImVec2(sp.x + rowW, sp.y + lineH), bg);
                        char gbuf[24]{};
                        std::snprintf(gbuf, sizeof(gbuf), "%4s %4s %c",
                                      l.oldLine > 0 ? std::to_string(l.oldLine).c_str() : "",
                                      l.newLine > 0 ? std::to_string(l.newLine).c_str() : "",
                                      l.kind == zd::diff::DiffLineKind::Added ? '+' :
                                      l.kind == zd::diff::DiffLineKind::Removed ? '-' : ' ');
                        dl->AddText(ImVec2(sp.x + 4.0f, sp.y + 2.0f), palette::kDim, gbuf);
                        dl->AddText(ImVec2(sp.x + 96.0f, sp.y + 2.0f),
                                    l.kind == zd::diff::DiffLineKind::Context ? palette::kBone : palette::kIvory,
                                    l.text.c_str());
                        ImGui::Dummy(ImVec2(rowW, lineH));
                    }
                }
            }
            ImGui::Spacing();
        };

        if (diffCanvasShowAll_) {
            for (std::size_t di = 0; di < diffCanvasDocs_.size(); ++di) renderOneDoc(di, diffCanvasDocs_[di]);
        } else if (!diffCanvasDocs_.empty()) {
            const std::size_t idx = static_cast<std::size_t>(
                std::clamp(diffCanvasSelectedIdx_, 0, static_cast<int>(diffCanvasDocs_.size()) - 1));
            renderOneDoc(idx, diffCanvasDocs_[idx]);
        }
    }
    endHiddenScroll();

    // Apply deferred single-hunk revert atomically under bounded resource lease
    if (pendingRevert.has_value() && pendingRevert->docIdx < diffCanvasDocs_.size()) {
        auto& doc = diffCanvasDocs_[pendingRevert->docIdx];
        if (pendingRevert->hunkIdx < doc.hunks.size()) {
            const std::filesystem::path fullPath = workspaceRoot_.empty()
                                                       ? std::filesystem::path(doc.relativePath)
                                                       : (workspaceRoot_ / doc.relativePath).lexically_normal();
            auto lease = opCoordinator_.tryAcquire("file." + doc.relativePath, "diff-canvas",
                                                   zd::resolver::LeaseMode::ExclusiveWrite);
            if (lease.valid()) {
                const std::string curDisk = readFileText(fullPath);
                const std::string reverted = revertSingleHunk(curDisk, doc.hunks[pendingRevert->hunkIdx]);
                const auto sr = preservation_.atomicSave(fullPath, reverted, "diff-hunk-revert");
                if (sr.ok) {
                    std::string beforeText;
                    if (vcs_.isGitAvailable()) {
                        const auto headRes = vcs_.readHeadFile(doc.relativePath);
                        if (headRes.ok) beforeText = headRes.stdoutText;
                    }
                    doc.hunks = zd::diff::DiffEngine::computeLineDiff(beforeText, reverted, 3);
                    doc.stats = zd::diff::DiffEngine::computeStats(doc.hunks);
                    acceptedHunkKeys_.clear();
                    pushToast("Reverted hunk in " + doc.relativePath + " (WAL backed up)", ToastKind::Success);
                } else {
                    pushToast("Failed to revert hunk: " + sr.error, ToastKind::Error);
                }
            }
        }
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

} // namespace zd::ui
