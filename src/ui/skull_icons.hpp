// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <imgui.h>

namespace zd::ui::icons {

void drawExplorer(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawBuild(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawVcsBranch(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawSearchAst(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawDebug(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawAiDiamond(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawDocs(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawWrench(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawTerminalPrompt(ImDrawList* dl, ImVec2 center, float size, ImU32 color, ImU32 accent, float stroke = 1.6f);
void drawSettingsGear(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawPlay(ImDrawList* dl, ImVec2 center, float size, ImU32 color);
void drawTestFlask(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawConfigure(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.6f);
void drawMiniSkull(ImDrawList* dl, ImVec2 center, float size, ImU32 bone, ImU32 eyeAccent);
void drawCrossbonesDivider(ImDrawList* dl, ImVec2 center, float halfWidth, ImU32 bone, ImU32 accent);
void drawSidebarToggle(ImDrawList* dl, ImVec2 center, float size, ImU32 color, bool active, float stroke = 1.5f);
void drawFolder(ImDrawList* dl, ImVec2 center, float size, ImU32 color, bool open, float stroke = 1.3f);
void drawPulseWave(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.5f);
void drawShield(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.5f);
void drawExtensions(ImDrawList* dl, ImVec2 center, float size, ImU32 color, float stroke = 1.5f);

} // namespace zd::ui::icons
