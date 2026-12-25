// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ui/theme.hpp"

#include <imgui.h>

namespace zd::ui {

void applyZeroDeathsTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();

    style.WindowRounding = 0.0f;
    style.ChildRounding = 4.0f;
    style.FrameRounding = 4.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 3.0f;

    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.TabBarBorderSize = 1.0f;

    style.WindowPadding = ImVec2(10.0f, 8.0f);
    style.FramePadding = ImVec2(8.0f, 4.0f);
    style.ItemSpacing = ImVec2(7.0f, 5.0f);
    style.ItemInnerSpacing = ImVec2(5.0f, 4.0f);
    style.ScrollbarSize = 11.0f;

    ImVec4* c = style.Colors;
    // Skull & Bones palette: abyssal obsidian, warm bone ivory, tarnished steel, blood crimson
    const ImVec4 abyssBg(0.039f, 0.047f, 0.063f, 1.00f);       // #0A0C10
    const ImVec4 cryptBg(0.059f, 0.071f, 0.098f, 1.00f);       // #0F1219
    const ImVec4 slatePanel(0.078f, 0.094f, 0.129f, 1.00f);    // #141821
    const ImVec4 steelRaised(0.110f, 0.133f, 0.180f, 1.00f);   // #1C222E
    const ImVec4 steelBorder(0.180f, 0.212f, 0.275f, 0.85f);   // #2E3646
    const ImVec4 boneText(0.918f, 0.894f, 0.843f, 1.00f);      // #EAE4D7
    const ImVec4 ashMuted(0.557f, 0.541f, 0.502f, 1.00f);      // #8E8A80
    const ImVec4 crimson(0.784f, 0.196f, 0.255f, 1.00f);       // #C83241
    const ImVec4 crimsonHover(0.878f, 0.282f, 0.337f, 1.00f);  // #E04856
    const ImVec4 crimsonActive(0.620f, 0.145f, 0.195f, 1.00f);
    const ImVec4 steelHover(0.165f, 0.200f, 0.268f, 1.00f);

    c[ImGuiCol_Text] = boneText;
    c[ImGuiCol_TextDisabled] = ashMuted;
    c[ImGuiCol_WindowBg] = slatePanel;
    c[ImGuiCol_ChildBg] = cryptBg;
    c[ImGuiCol_PopupBg] = steelRaised;
    c[ImGuiCol_Border] = steelBorder;
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);

    c[ImGuiCol_FrameBg] = steelRaised;
    c[ImGuiCol_FrameBgHovered] = steelHover;
    c[ImGuiCol_FrameBgActive] = ImVec4(0.200f, 0.235f, 0.305f, 1.00f);

    c[ImGuiCol_TitleBg] = abyssBg;
    c[ImGuiCol_TitleBgActive] = slatePanel;
    c[ImGuiCol_TitleBgCollapsed] = abyssBg;
    c[ImGuiCol_MenuBarBg] = abyssBg;

    c[ImGuiCol_ScrollbarBg] = abyssBg;
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.24f, 0.27f, 0.33f, 0.85f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.36f, 0.39f, 0.45f, 0.95f);
    c[ImGuiCol_ScrollbarGrabActive] = crimson;

    c[ImGuiCol_CheckMark] = crimsonHover;
    c[ImGuiCol_SliderGrab] = crimson;
    c[ImGuiCol_SliderGrabActive] = crimsonHover;

    c[ImGuiCol_Button] = steelRaised;
    c[ImGuiCol_ButtonHovered] = steelHover;
    c[ImGuiCol_ButtonActive] = crimsonActive;

    c[ImGuiCol_Header] = ImVec4(0.145f, 0.172f, 0.228f, 0.92f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.220f, 0.248f, 0.310f, 0.96f);
    c[ImGuiCol_HeaderActive] = crimsonActive;

    c[ImGuiCol_Separator] = steelBorder;
    c[ImGuiCol_SeparatorHovered] = crimsonHover;
    c[ImGuiCol_SeparatorActive] = crimson;

    c[ImGuiCol_ResizeGrip] = ImVec4(0.28f, 0.31f, 0.38f, 0.35f);
    c[ImGuiCol_ResizeGripHovered] = crimsonHover;
    c[ImGuiCol_ResizeGripActive] = crimson;

    c[ImGuiCol_Tab] = abyssBg;
    c[ImGuiCol_TabHovered] = steelHover;
    c[ImGuiCol_TabSelected] = cryptBg;
    c[ImGuiCol_TabSelectedOverline] = crimson;
    c[ImGuiCol_TabDimmed] = abyssBg;
    c[ImGuiCol_TabDimmedSelected] = slatePanel;

    c[ImGuiCol_DockingPreview] = ImVec4(0.784f, 0.196f, 0.255f, 0.45f);
    c[ImGuiCol_DockingEmptyBg] = cryptBg;
    c[ImGuiCol_TextSelectedBg] = ImVec4(0.784f, 0.196f, 0.255f, 0.32f);
    c[ImGuiCol_NavCursor] = crimsonHover;
}

} // namespace zd::ui
