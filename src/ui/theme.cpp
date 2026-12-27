// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/theme.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace zd::ui {

void applyZeroDeathsTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();

    style.WindowRounding = 6.0f;
    style.ChildRounding = 5.0f;
    style.FrameRounding = 4.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 8.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 4.0f;

    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.TabBarBorderSize = 1.0f;

    style.WindowPadding = ImVec2(12.0f, 10.0f);
    style.FramePadding = ImVec2(10.0f, 6.5f);
    style.ItemSpacing = ImVec2(9.0f, 7.0f);
    style.ItemInnerSpacing = ImVec2(7.0f, 5.0f);
    style.ScrollbarSize = 11.0f;
    style.IndentSpacing = 18.0f;
    style.GrabMinSize = 12.0f;
    style.SeparatorTextPadding = ImVec2(16.0f, 4.0f);

    ImVec4* c = style.Colors;
    const ImVec4 abyssBg(0.035f, 0.043f, 0.063f, 1.00f);       // #090B10
    const ImVec4 cryptBg(0.051f, 0.063f, 0.090f, 1.00f);       // #0D1017
    const ImVec4 slatePanel(0.075f, 0.090f, 0.125f, 1.00f);    // #131720
    const ImVec4 steelRaised(0.106f, 0.129f, 0.176f, 1.00f);   // #1B212D
    const ImVec4 steelBorder(0.169f, 0.204f, 0.275f, 0.90f);   // #2B3446
    const ImVec4 boneText(0.918f, 0.894f, 0.843f, 1.00f);      // #EAE4D7
    const ImVec4 ashMuted(0.573f, 0.557f, 0.518f, 1.00f);      // #928E84
    const ImVec4 crimson(0.831f, 0.200f, 0.267f, 1.00f);       // #D43344
    const ImVec4 crimsonHover(0.941f, 0.290f, 0.361f, 1.00f);  // #F04A5C
    const ImVec4 crimsonActive(0.557f, 0.110f, 0.165f, 1.00f); // #8E1C2A
    const ImVec4 steelHover(0.149f, 0.184f, 0.251f, 1.00f);    // #262F40

    c[ImGuiCol_Text] = boneText;
    c[ImGuiCol_TextDisabled] = ashMuted;
    c[ImGuiCol_WindowBg] = slatePanel;
    c[ImGuiCol_ChildBg] = cryptBg;
    c[ImGuiCol_PopupBg] = ImVec4(0.090f, 0.106f, 0.149f, 0.98f);
    c[ImGuiCol_Border] = steelBorder;
    c[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.35f);

    c[ImGuiCol_FrameBg] = steelRaised;
    c[ImGuiCol_FrameBgHovered] = steelHover;
    c[ImGuiCol_FrameBgActive] = ImVec4(0.188f, 0.227f, 0.306f, 1.00f);

    c[ImGuiCol_TitleBg] = abyssBg;
    c[ImGuiCol_TitleBgActive] = ImVec4(0.067f, 0.078f, 0.110f, 1.00f);
    c[ImGuiCol_TitleBgCollapsed] = abyssBg;
    c[ImGuiCol_MenuBarBg] = abyssBg;

    c[ImGuiCol_ScrollbarBg] = ImVec4(0.035f, 0.043f, 0.063f, 0.55f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.24f, 0.28f, 0.36f, 0.78f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.38f, 0.42f, 0.50f, 0.92f);
    c[ImGuiCol_ScrollbarGrabActive] = crimson;

    c[ImGuiCol_CheckMark] = crimsonHover;
    c[ImGuiCol_SliderGrab] = crimson;
    c[ImGuiCol_SliderGrabActive] = crimsonHover;

    c[ImGuiCol_Button] = steelRaised;
    c[ImGuiCol_ButtonHovered] = steelHover;
    c[ImGuiCol_ButtonActive] = crimsonActive;

    c[ImGuiCol_Header] = ImVec4(0.133f, 0.161f, 0.220f, 0.92f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.200f, 0.239f, 0.314f, 0.96f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.831f, 0.200f, 0.267f, 0.42f);

    c[ImGuiCol_Separator] = steelBorder;
    c[ImGuiCol_SeparatorHovered] = crimsonHover;
    c[ImGuiCol_SeparatorActive] = crimson;

    c[ImGuiCol_ResizeGrip] = ImVec4(0.28f, 0.31f, 0.38f, 0.30f);
    c[ImGuiCol_ResizeGripHovered] = crimsonHover;
    c[ImGuiCol_ResizeGripActive] = crimson;

    c[ImGuiCol_Tab] = abyssBg;
    c[ImGuiCol_TabHovered] = steelHover;
    c[ImGuiCol_TabSelected] = ImVec4(0.106f, 0.125f, 0.169f, 1.00f);
    c[ImGuiCol_TabSelectedOverline] = crimson;
    c[ImGuiCol_TabDimmed] = abyssBg;
    c[ImGuiCol_TabDimmedSelected] = slatePanel;

    c[ImGuiCol_DockingPreview] = ImVec4(0.831f, 0.200f, 0.267f, 0.42f);
    c[ImGuiCol_DockingEmptyBg] = cryptBg;
    c[ImGuiCol_TextSelectedBg] = ImVec4(0.831f, 0.200f, 0.267f, 0.30f);
    c[ImGuiCol_NavCursor] = crimsonHover;
}

void drawGlowRule(ImDrawList* dl, float x0, float x1, float y, ImU32 accent) {
    if (x1 <= x0 + 4.0f) return;
    const float mid = (x0 + x1) * 0.5f;
    const ImU32 edge = (accent & 0x00FFFFFFu) | 0x00000000u;
    const ImU32 core = (accent & 0x00FFFFFFu) | 0xB8000000u;
    const ImU32 glow = (accent & 0x00FFFFFFu) | 0x2A000000u;
    dl->AddRectFilledMultiColor(ImVec2(x0, y - 1.5f), ImVec2(mid, y + 2.5f), edge, glow, glow, edge);
    dl->AddRectFilledMultiColor(ImVec2(mid, y - 1.5f), ImVec2(x1, y + 2.5f), glow, edge, edge, glow);
    dl->AddRectFilledMultiColor(ImVec2(x0, y), ImVec2(mid, y + 1.2f), edge, core, core, edge);
    dl->AddRectFilledMultiColor(ImVec2(mid, y), ImVec2(x1, y + 1.2f), core, edge, edge, core);
}

void drawCornerFiligree(ImDrawList* dl, ImVec2 minP, ImVec2 maxP, ImU32 col, float len, float stroke) {
    // Top-left
    dl->AddLine(minP, ImVec2(minP.x + len, minP.y), col, stroke);
    dl->AddLine(minP, ImVec2(minP.x, minP.y + len), col, stroke);
    // Top-right
    dl->AddLine(ImVec2(maxP.x, minP.y), ImVec2(maxP.x - len, minP.y), col, stroke);
    dl->AddLine(ImVec2(maxP.x, minP.y), ImVec2(maxP.x, minP.y + len), col, stroke);
    // Bottom-left
    dl->AddLine(ImVec2(minP.x, maxP.y), ImVec2(minP.x + len, maxP.y), col, stroke);
    dl->AddLine(ImVec2(minP.x, maxP.y), ImVec2(minP.x, maxP.y - len), col, stroke);
    // Bottom-right
    dl->AddLine(maxP, ImVec2(maxP.x - len, maxP.y), col, stroke);
    dl->AddLine(maxP, ImVec2(maxP.x, maxP.y - len), col, stroke);
}

void drawStatusDot(ImDrawList* dl, ImVec2 center, float radius, ImU32 col, bool pulse) {
    const float t = static_cast<float>(ImGui::GetTime());
    const float breath = pulse ? (0.55f + 0.45f * std::sin(t * 3.8f)) : 0.75f;
    const auto haloAlpha = static_cast<ImU32>(breath * 80.0f);
    const ImU32 halo = (col & 0x00FFFFFFu) | (haloAlpha << 24);
    dl->AddCircleFilled(center, radius * (pulse ? (1.9f + 0.5f * breath) : 1.75f), halo, 12);
    dl->AddCircleFilled(center, radius, col, 12);
}

void drawBadgePill(ImDrawList* dl, ImVec2 center, const char* text, ImU32 bgCol, ImU32 fgCol) {
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float pw = std::max(ts.y + 2.0f, ts.x + 8.0f);
    const float ph = ts.y + 2.0f;
    const ImVec2 a(center.x - pw * 0.5f, center.y - ph * 0.5f);
    const ImVec2 b(center.x + pw * 0.5f, center.y + ph * 0.5f);
    dl->AddRectFilled(a, b, bgCol, ph * 0.5f);
    dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), fgCol, text);
}

void drawPanelHeader(const char* title, const char* rightHint, ImU32 accent) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 sp = ImGui::GetCursorScreenPos();
    const float availW = ImGui::GetContentRegionAvail().x;
    const float lh = ImGui::GetTextLineHeight();
    drawStatusDot(dl, ImVec2(sp.x + 5.0f, sp.y + lh * 0.5f), 2.8f, accent, false);
    const float titleStartX = ImGui::GetCursorPosX() + 14.0f;
    ImGui::SetCursorPosX(titleStartX);
    ImGui::TextColored(palette::ivoryVec(), "%s", title);
    const float titleW = ImGui::CalcTextSize(title).x;
    if (rightHint && rightHint[0] != '\0') {
        const float rw = ImGui::CalcTextSize(rightHint).x;
        const float gap = 10.0f;
        const float used = 14.0f + titleW + gap;
        const float remain = availW - used;
        if (remain >= rw) {
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::SetCursorPosX(sp.x - ImGui::GetWindowPos().x + availW - rw);
            ImGui::TextDisabled("%s", rightHint);
        } else if (remain >= 34.0f) {
            const float clipX0 = sp.x + used;
            const float clipX1 = sp.x + availW;
            dl->PushClipRect(ImVec2(clipX0, sp.y), ImVec2(clipX1, sp.y + lh + 2.0f), true);
            dl->AddText(ImVec2(clipX0, sp.y), palette::kAsh, rightHint);
            dl->PopClipRect();
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            if (mouse.x >= clipX0 && mouse.x <= clipX1 && mouse.y >= sp.y && mouse.y <= sp.y + lh + 2.0f &&
                ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
                ImGui::SetTooltip("%s", rightHint);
            }
        }
    }
    const ImVec2 endSp = ImGui::GetCursorScreenPos();
    drawGlowRule(dl, sp.x, sp.x + availW, std::max(sp.y + lh + 3.0f, endSp.y - 1.0f), accent);
    ImGui::Dummy(ImVec2(0.0f, 3.0f));
}

void renderKeycapChip(const char* text, bool sameLineAfter) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const ImVec2 sp = ImGui::GetCursorScreenPos();
    const float px = 5.5f;
    const float py = 1.5f;
    const ImVec2 b(sp.x + ts.x + px * 2.0f, sp.y + ts.y + py * 2.0f);
    dl->AddRectFilled(sp, b, IM_COL32(28, 34, 48, 255), 3.0f);
    dl->AddRect(sp, b, IM_COL32(76, 90, 118, 200), 3.0f, 0, 1.0f);
    dl->AddText(ImVec2(sp.x + px, sp.y + py), palette::kBone, text);
    ImGui::Dummy(ImVec2(b.x - sp.x, b.y - sp.y));
    if (sameLineAfter) ImGui::SameLine(0.0f, 6.0f);
}

void drawModalBackdrop(float alpha) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* bg = ImGui::GetBackgroundDrawList(vp);
    const auto a = static_cast<ImU32>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f);
    bg->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
                      IM_COL32(4, 6, 10, a));
}

void wrapSameLine(float nextItemWidth, float spacing) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const float sp = (spacing < 0.0f) ? st.ItemSpacing.x : spacing;
    const float rightLimit = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    const float lastEnd = ImGui::GetItemRectMax().x;
    if (lastEnd + sp + nextItemWidth <= rightLimit) {
        ImGui::SameLine(0.0f, sp);
    }
}

void wrapBeforeButton(const char* label, float spacing) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const char* hash = label;
    while (*hash && !(hash[0] == '#' && hash[1] == '#')) ++hash;
    const ImVec2 ts = ImGui::CalcTextSize(label, hash);
    const float bw = ts.x + st.FramePadding.x * 2.0f + 4.0f;
    wrapSameLine(bw, spacing);
}

bool beginHiddenScroll(const char* id, ImVec2 size, bool border, ImGuiWindowFlags flags) {
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 0.0f);
    return ImGui::BeginChild(id, size, border ? ImGuiChildFlags_Borders : ImGuiChildFlags_None, flags);
}

void endHiddenScroll() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

} // namespace zd::ui
