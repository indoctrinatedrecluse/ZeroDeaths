// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <imgui.h>

namespace zd::ui {

/// Unified Skull & Bones obsidian / platinum bone / forged steel / crimson ember palette.
namespace palette {

// Packed ImU32 tokens (ABGR)
inline constexpr ImU32 kAbyss       = IM_COL32(9, 11, 16, 255);
inline constexpr ImU32 kCrypt       = IM_COL32(13, 16, 23, 255);
inline constexpr ImU32 kSlate       = IM_COL32(19, 23, 32, 255);
inline constexpr ImU32 kRaised      = IM_COL32(27, 33, 45, 255);
inline constexpr ImU32 kHover       = IM_COL32(38, 47, 64, 255);
inline constexpr ImU32 kSteel       = IM_COL32(43, 52, 70, 230);
inline constexpr ImU32 kSteelBright = IM_COL32(72, 86, 112, 255);

inline constexpr ImU32 kIvory       = IM_COL32(246, 241, 230, 255);
inline constexpr ImU32 kBone        = IM_COL32(234, 228, 215, 255);
inline constexpr ImU32 kAsh         = IM_COL32(146, 142, 132, 255);
inline constexpr ImU32 kDim         = IM_COL32(92, 98, 112, 255);

inline constexpr ImU32 kCrimson     = IM_COL32(212, 51, 68, 255);
inline constexpr ImU32 kCrimsonHot  = IM_COL32(240, 74, 92, 255);
inline constexpr ImU32 kCrimsonDeep = IM_COL32(142, 28, 42, 255);
inline constexpr ImU32 kGold        = IM_COL32(236, 190, 78, 255);
inline constexpr ImU32 kEmerald     = IM_COL32(86, 214, 138, 255);
inline constexpr ImU32 kCyan        = IM_COL32(86, 194, 214, 255);
inline constexpr ImU32 kAmethyst    = IM_COL32(184, 142, 232, 255);
inline constexpr ImU32 kIceBlue     = IM_COL32(118, 184, 250, 255);

// ImVec4 convenience helpers
inline constexpr ImVec4 boneVec(float a = 1.0f)    { return ImVec4(0.918f, 0.894f, 0.843f, a); }
inline constexpr ImVec4 ivoryVec(float a = 1.0f)   { return ImVec4(0.965f, 0.945f, 0.902f, a); }
inline constexpr ImVec4 ashVec(float a = 1.0f)     { return ImVec4(0.573f, 0.557f, 0.518f, a); }
inline constexpr ImVec4 crimsonVec(float a = 1.0f) { return ImVec4(0.831f, 0.200f, 0.267f, a); }
inline constexpr ImVec4 goldVec(float a = 1.0f)    { return ImVec4(0.925f, 0.745f, 0.306f, a); }
inline constexpr ImVec4 emeraldVec(float a = 1.0f) { return ImVec4(0.337f, 0.839f, 0.541f, a); }
inline constexpr ImVec4 cyanVec(float a = 1.0f)    { return ImVec4(0.337f, 0.761f, 0.839f, a); }
inline constexpr ImVec4 blueVec(float a = 1.0f)    { return ImVec4(0.463f, 0.722f, 0.980f, a); }
inline constexpr ImVec4 purpleVec(float a = 1.0f)  { return ImVec4(0.722f, 0.557f, 0.910f, a); }

} // namespace palette

/// Applies the Zero Deaths obsidian / platinum / crimson ImGui theme and metrics.
void applyZeroDeathsTheme();

/// Draws a tapering horizontal hairline rule with a subtle center accent highlight.
void drawGlowRule(ImDrawList* dl, float x0, float x1, float y, ImU32 accent = palette::kCrimson);

/// Draws subtle gothic/industrial L-corner filigree brackets around a rect.
void drawCornerFiligree(ImDrawList* dl, ImVec2 minP, ImVec2 maxP, ImU32 col, float len = 9.0f, float stroke = 1.2f);

/// Draws a glowing status dot (optionally breathing via ImGui::GetTime()).
void drawStatusDot(ImDrawList* dl, ImVec2 center, float radius, ImU32 col, bool pulse = false);

/// Draws a compact rounded badge pill (e.g. unread count, dirty count) centered at `center`.
void drawBadgePill(ImDrawList* dl, ImVec2 center, const char* text, ImU32 bgCol, ImU32 fgCol = palette::kIvory);

/// Draws a sculpted uppercase sidebar/panel header with crimson ember dot and glow divider.
void drawPanelHeader(const char* title, const char* rightHint = nullptr, ImU32 accent = palette::kCrimson);

/// Renders an inline engraved keycap chip (e.g. "Ctrl+Shift+P").
void renderKeycapChip(const char* text, bool sameLineAfter = false);

/// Renders a dark translucent backdrop dim behind floating modals.
void drawModalBackdrop(float alpha = 0.52f);

/// Places the next widget on the same line only if `nextItemWidth` fits within
/// `ImGui::GetContentRegionAvail().x`; otherwise wraps cleanly to the next line.
void wrapSameLine(float nextItemWidth, float spacing = -1.0f);

/// Convenience wrapper for text buttons/pills that auto-wraps neatly inside narrow panes.
void wrapBeforeButton(const char* label, float spacing = -1.0f);

/// Opens a scrollable child region with zero visible scrollbar width (mouse-wheel still scrolls).
bool beginHiddenScroll(const char* id, ImVec2 size = ImVec2(0.0f, 0.0f), bool border = false, ImGuiWindowFlags flags = 0);

/// Closes a region opened by `beginHiddenScroll`.
void endHiddenScroll();

} // namespace zd::ui
