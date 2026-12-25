// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ui/theme.hpp"

#include <imgui.h>

namespace zd::ui {

void applyZeroDeathsTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();

    style.WindowRounding = 6.0f;
    style.ChildRounding = 5.0f;
    style.FrameRounding = 5.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 5.0f;

    style.WindowBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.TabBarBorderSize = 1.0f;

    style.WindowPadding = ImVec2(10.0f, 10.0f);
    style.FramePadding = ImVec2(8.0f, 5.0f);
    style.ItemSpacing = ImVec2(8.0f, 6.0f);
    style.ItemInnerSpacing = ImVec2(6.0f, 4.0f);
    style.ScrollbarSize = 12.0f;

    ImVec4* c = style.Colors;
    // Palette aligned with Zero Deaths skull emblem (#0E1117 obsidian, #E6EDF3 bone, #E04F5F crimson)
    const ImVec4 obsidianBg(0.055f, 0.067f, 0.090f, 1.00f);   // #0E1117
    const ImVec4 panelBg(0.082f, 0.098f, 0.133f, 0.98f);      // #151922
    const ImVec4 elevatedBg(0.114f, 0.137f, 0.184f, 1.00f);   // #1D232F
    const ImVec4 borderSubtle(0.200f, 0.255f, 0.320f, 0.72f); // faint steel/ice rim
    const ImVec4 textBone(0.902f, 0.929f, 0.953f, 1.00f);     // #E6EDF3
    const ImVec4 textMuted(0.545f, 0.580f, 0.620f, 1.00f);    // #8B949E
    const ImVec4 crimson(0.878f, 0.310f, 0.373f, 1.00f);      // #E04F5F
    const ImVec4 crimsonHover(0.933f, 0.396f, 0.455f, 1.00f);
    const ImVec4 crimsonActive(0.750f, 0.220f, 0.280f, 1.00f);
    const ImVec4 iceBlue(0.231f, 0.373f, 0.478f, 0.85f);

    c[ImGuiCol_Text] = textBone;
    c[ImGuiCol_TextDisabled] = textMuted;
    c[ImGuiCol_WindowBg] = panelBg;
    c[ImGuiCol_ChildBg] = obsidianBg;
    c[ImGuiCol_PopupBg] = elevatedBg;
    c[ImGuiCol_Border] = borderSubtle;
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);

    c[ImGuiCol_FrameBg] = elevatedBg;
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.155f, 0.188f, 0.250f, 1.00f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.185f, 0.224f, 0.295f, 1.00f);

    c[ImGuiCol_TitleBg] = obsidianBg;
    c[ImGuiCol_TitleBgActive] = ImVec4(0.098f, 0.118f, 0.157f, 1.00f);
    c[ImGuiCol_TitleBgCollapsed] = obsidianBg;
    c[ImGuiCol_MenuBarBg] = ImVec4(0.070f, 0.086f, 0.118f, 1.00f);

    c[ImGuiCol_ScrollbarBg] = obsidianBg;
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.24f, 0.28f, 0.34f, 0.85f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.32f, 0.38f, 0.46f, 0.95f);
    c[ImGuiCol_ScrollbarGrabActive] = crimson;

    c[ImGuiCol_CheckMark] = crimson;
    c[ImGuiCol_SliderGrab] = crimson;
    c[ImGuiCol_SliderGrabActive] = crimsonHover;

    c[ImGuiCol_Button] = elevatedBg;
    c[ImGuiCol_ButtonHovered] = iceBlue;
    c[ImGuiCol_ButtonActive] = crimsonActive;

    c[ImGuiCol_Header] = ImVec4(0.145f, 0.176f, 0.235f, 0.90f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.210f, 0.275f, 0.355f, 0.95f);
    c[ImGuiCol_HeaderActive] = crimsonActive;

    c[ImGuiCol_Separator] = borderSubtle;
    c[ImGuiCol_SeparatorHovered] = iceBlue;
    c[ImGuiCol_SeparatorActive] = crimson;

    c[ImGuiCol_ResizeGrip] = ImVec4(0.28f, 0.34f, 0.42f, 0.35f);
    c[ImGuiCol_ResizeGripHovered] = iceBlue;
    c[ImGuiCol_ResizeGripActive] = crimson;

    c[ImGuiCol_Tab] = obsidianBg;
    c[ImGuiCol_TabHovered] = ImVec4(0.19f, 0.24f, 0.31f, 1.00f);
    c[ImGuiCol_TabSelected] = elevatedBg;
    c[ImGuiCol_TabSelectedOverline] = crimson;
    c[ImGuiCol_TabDimmed] = obsidianBg;
    c[ImGuiCol_TabDimmedSelected] = panelBg;

    c[ImGuiCol_DockingPreview] = ImVec4(0.878f, 0.310f, 0.373f, 0.45f);
    c[ImGuiCol_DockingEmptyBg] = obsidianBg;
    c[ImGuiCol_TextSelectedBg] = ImVec4(0.231f, 0.373f, 0.478f, 0.55f);
    c[ImGuiCol_NavCursor] = crimson;
}

} // namespace zd::ui
