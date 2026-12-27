// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/skull_icons.hpp"

#include <cmath>

namespace zd::ui::icons {

void drawExplorer(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float r = s * 0.42f;
    // Document with folded corner
    ImVec2 pts[5] = {
        {c.x - r * 0.72f, c.y - r},
        {c.x + r * 0.25f, c.y - r},
        {c.x + r * 0.72f, c.y - r * 0.50f},
        {c.x + r * 0.72f, c.y + r},
        {c.x - r * 0.72f, c.y + r},
    };
    dl->AddPolyline(pts, 5, col, ImDrawFlags_Closed, st);
    dl->AddLine({c.x + r * 0.25f, c.y - r}, {c.x + r * 0.25f, c.y - r * 0.50f}, col, st);
    dl->AddLine({c.x + r * 0.25f, c.y - r * 0.50f}, {c.x + r * 0.72f, c.y - r * 0.50f}, col, st);
    dl->AddLine({c.x - r * 0.38f, c.y + r * 0.1f}, {c.x + r * 0.38f, c.y + r * 0.1f}, col, st * 0.85f);
    dl->AddLine({c.x - r * 0.38f, c.y + r * 0.48f}, {c.x + r * 0.18f, c.y + r * 0.48f}, col, st * 0.85f);
}

void drawBuild(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float r = s * 0.42f;
    // Isometric cube (target/build artifact)
    const ImVec2 top{c.x, c.y - r};
    const ImVec2 tr{c.x + r * 0.88f, c.y - r * 0.45f};
    const ImVec2 br{c.x + r * 0.88f, c.y + r * 0.48f};
    const ImVec2 bot{c.x, c.y + r};
    const ImVec2 bl{c.x - r * 0.88f, c.y + r * 0.48f};
    const ImVec2 tl{c.x - r * 0.88f, c.y - r * 0.45f};
    ImVec2 hex[6] = {top, tr, br, bot, bl, tl};
    dl->AddPolyline(hex, 6, col, ImDrawFlags_Closed, st);
    dl->AddLine(tl, c, col, st * 0.85f);
    dl->AddLine(tr, c, col, st * 0.85f);
    dl->AddLine(c, bot, col, st * 0.85f);
}

void drawVcsBranch(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float r = s * 0.40f;
    const float nr = s * 0.11f;
    const ImVec2 topL{c.x - r * 0.48f, c.y - r * 0.65f};
    const ImVec2 botL{c.x - r * 0.48f, c.y + r * 0.65f};
    const ImVec2 topR{c.x + r * 0.55f, c.y - r * 0.28f};
    dl->AddLine({topL.x, topL.y + nr}, {botL.x, botL.y - nr}, col, st);
    dl->AddBezierCubic({botL.x + nr * 0.5f, botL.y - nr * 1.4f},
                       {topR.x - r * 0.2f, c.y + r * 0.35f},
                       {topR.x, c.y + r * 0.1f},
                       {topR.x, topR.y + nr}, col, st);
    dl->AddCircle(topL, nr, col, 12, st);
    dl->AddCircle(botL, nr, col, 12, st);
    dl->AddCircle(topR, nr, col, 12, st);
}

void drawSearchAst(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float r = s * 0.28f;
    const ImVec2 lc{c.x - s * 0.10f, c.y - s * 0.10f};
    dl->AddCircle(lc, r, col, 18, st);
    dl->AddLine({lc.x + r * 0.72f, lc.y + r * 0.72f},
                {c.x + s * 0.40f, c.y + s * 0.40f}, col, st * 1.15f);
    // Tiny AST node dots inside lens
    dl->AddCircleFilled({lc.x - r * 0.30f, lc.y - r * 0.20f}, st * 0.9f, col);
    dl->AddCircleFilled({lc.x + r * 0.25f, lc.y + r * 0.20f}, st * 0.9f, col);
}

void drawDebug(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float r = s * 0.36f;
    // Crosshair target
    dl->AddCircle(c, r * 0.78f, col, 20, st);
    dl->AddCircleFilled(c, r * 0.20f, col);
    dl->AddLine({c.x - r * 1.12f, c.y}, {c.x - r * 0.48f, c.y}, col, st);
    dl->AddLine({c.x + r * 0.48f, c.y}, {c.x + r * 1.12f, c.y}, col, st);
    dl->AddLine({c.x, c.y - r * 1.12f}, {c.x, c.y - r * 0.48f}, col, st);
    dl->AddLine({c.x, c.y + r * 0.48f}, {c.x, c.y + r * 1.12f}, col, st);
}

void drawAiDiamond(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float r = s * 0.42f;
    ImVec2 pts[4] = {
        {c.x, c.y - r},
        {c.x + r * 0.85f, c.y},
        {c.x, c.y + r},
        {c.x - r * 0.85f, c.y},
    };
    dl->AddPolyline(pts, 4, col, ImDrawFlags_Closed, st);
    dl->AddCircleFilled(c, r * 0.22f, col);
}

void drawDocs(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float w = s * 0.44f;
    const float h = s * 0.36f;
    // Open book
    ImVec2 left[4] = {{c.x, c.y - h * 0.75f}, {c.x - w, c.y - h}, {c.x - w, c.y + h * 0.8f}, {c.x, c.y + h}};
    ImVec2 right[4] = {{c.x, c.y - h * 0.75f}, {c.x + w, c.y - h}, {c.x + w, c.y + h * 0.8f}, {c.x, c.y + h}};
    dl->AddPolyline(left, 4, col, ImDrawFlags_Closed, st);
    dl->AddPolyline(right, 4, col, ImDrawFlags_Closed, st);
}

void drawWrench(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float r = s * 0.40f;
    // Diagonal wrench handle + open jaw
    dl->AddLine({c.x - r * 0.82f, c.y + r * 0.82f}, {c.x + r * 0.25f, c.y - r * 0.25f}, col, st * 1.4f);
    dl->AddCircle({c.x + r * 0.42f, c.y - r * 0.42f}, r * 0.38f, col, 14, st);
    dl->AddCircleFilled({c.x + r * 0.56f, c.y - r * 0.56f}, r * 0.16f, IM_COL32(15, 18, 25, 255));
}

void drawTerminalPrompt(ImDrawList* dl, ImVec2 c, float s, ImU32 col, ImU32 accent, float st) {
    const float hw = s * 0.46f;
    const float hh = s * 0.38f;
    // Crisp beveled terminal frame with chevron + crimson cursor bar
    dl->AddRect({c.x - hw, c.y - hh}, {c.x + hw, c.y + hh}, col, s * 0.12f, 0, st);
    ImVec2 chev[3] = {
        {c.x - hw * 0.52f, c.y - hh * 0.38f},
        {c.x - hw * 0.08f, c.y},
        {c.x - hw * 0.52f, c.y + hh * 0.38f},
    };
    dl->AddPolyline(chev, 3, col, 0, st * 1.15f);
    dl->AddLine({c.x + hw * 0.08f, c.y + hh * 0.38f},
                {c.x + hw * 0.58f, c.y + hh * 0.38f}, accent, st * 1.35f);
}

void drawSettingsGear(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float outer = s * 0.40f;
    const float inner = s * 0.28f;
    dl->AddCircle(c, inner, col, 18, st);
    dl->AddCircle(c, s * 0.12f, col, 12, st * 0.9f);
    for (int i = 0; i < 6; ++i) {
        const float a = static_cast<float>(i) * 3.14159265f / 3.0f;
        const ImVec2 p0{c.x + std::cos(a) * inner, c.y + std::sin(a) * inner};
        const ImVec2 p1{c.x + std::cos(a) * outer, c.y + std::sin(a) * outer};
        dl->AddLine(p0, p1, col, st * 1.35f);
    }
}

void drawPlay(ImDrawList* dl, ImVec2 c, float s, ImU32 col) {
    const float r = s * 0.38f;
    dl->AddTriangleFilled({c.x - r * 0.65f, c.y - r * 0.9f},
                          {c.x - r * 0.65f, c.y + r * 0.9f},
                          {c.x + r * 0.95f, c.y}, col);
}

void drawTestFlask(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float r = s * 0.40f;
    ImVec2 pts[6] = {
        {c.x - r * 0.28f, c.y - r},
        {c.x + r * 0.28f, c.y - r},
        {c.x + r * 0.28f, c.y - r * 0.35f},
        {c.x + r * 0.85f, c.y + r},
        {c.x - r * 0.85f, c.y + r},
        {c.x - r * 0.28f, c.y - r * 0.35f},
    };
    dl->AddPolyline(pts, 6, col, ImDrawFlags_Closed, st);
    dl->AddLine({c.x - r * 0.50f, c.y + r * 0.40f}, {c.x + r * 0.50f, c.y + r * 0.40f}, col, st * 0.9f);
}

void drawConfigure(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float r = s * 0.38f;
    // Sliders glyph (configure presets)
    dl->AddLine({c.x - r, c.y - r * 0.50f}, {c.x + r, c.y - r * 0.50f}, col, st);
    dl->AddCircleFilled({c.x - r * 0.25f, c.y - r * 0.50f}, s * 0.11f, col);
    dl->AddLine({c.x - r, c.y + r * 0.50f}, {c.x + r, c.y + r * 0.50f}, col, st);
    dl->AddCircleFilled({c.x + r * 0.30f, c.y + r * 0.50f}, s * 0.11f, col);
}

void drawMiniSkull(ImDrawList* dl, ImVec2 c, float s, ImU32 bone, ImU32 eyeAccent) {
    const float r = s * 0.36f;
    // Cranium dome + jaw
    dl->AddCircleFilled({c.x, c.y - r * 0.18f}, r * 0.92f, bone, 16);
    dl->AddRectFilled({c.x - r * 0.52f, c.y + r * 0.28f},
                      {c.x + r * 0.52f, c.y + r * 0.98f}, bone, r * 0.18f);
    // Dark recessed eyes with tiny crimson glint
    const ImU32 voidCol = IM_COL32(10, 12, 16, 255);
    const float ex = r * 0.36f;
    const float ey = c.y - r * 0.08f;
    dl->AddCircleFilled({c.x - ex, ey}, r * 0.27f, voidCol, 10);
    dl->AddCircleFilled({c.x + ex, ey}, r * 0.27f, voidCol, 10);
    dl->AddCircleFilled({c.x - ex, ey}, r * 0.09f, eyeAccent, 6);
    dl->AddCircleFilled({c.x + ex, ey}, r * 0.09f, eyeAccent, 6);
    // Nose notch
    dl->AddTriangleFilled({c.x, c.y + r * 0.14f},
                          {c.x - r * 0.14f, c.y + r * 0.42f},
                          {c.x + r * 0.14f, c.y + r * 0.42f}, voidCol);
}

void drawCrossbonesDivider(ImDrawList* dl, ImVec2 c, float halfWidth, ImU32 bone, ImU32 accent) {
    const ImU32 lineCol = (bone & 0x00FFFFFF) | 0x44000000;
    dl->AddLine({c.x - halfWidth, c.y}, {c.x - 24.0f, c.y}, lineCol, 1.2f);
    dl->AddLine({c.x + 24.0f, c.y}, {c.x + halfWidth, c.y}, lineCol, 1.2f);
    // Subtle crossed bones behind mini skull
    dl->AddLine({c.x - 13.0f, c.y - 7.0f}, {c.x + 13.0f, c.y + 7.0f}, bone, 1.8f);
    dl->AddLine({c.x - 13.0f, c.y + 7.0f}, {c.x + 13.0f, c.y - 7.0f}, bone, 1.8f);
    drawMiniSkull(dl, c, 15.0f, bone, accent);
}

void drawSidebarToggle(ImDrawList* dl, ImVec2 c, float s, ImU32 col, bool active, float st) {
    const float hw = s * 0.44f;
    const float hh = s * 0.36f;
    const float split = c.x - hw * 0.30f;
    if (active) {
        dl->AddRectFilled({c.x - hw, c.y - hh}, {split, c.y + hh}, (col & 0x00FFFFFF) | 0x44000000, 1.5f);
    }
    dl->AddRect({c.x - hw, c.y - hh}, {c.x + hw, c.y + hh}, col, 2.0f, 0, st);
    dl->AddLine({split, c.y - hh}, {split, c.y + hh}, col, st);
}

void drawFolder(ImDrawList* dl, ImVec2 c, float s, ImU32 col, bool open, float st) {
    const float hw = s * 0.46f;
    const float hh = s * 0.34f;
    ImVec2 pts[6] = {
        {c.x - hw, c.y - hh},
        {c.x - hw * 0.25f, c.y - hh},
        {c.x - hw * 0.05f, c.y - hh * 0.55f},
        {c.x + hw, c.y - hh * 0.55f},
        {c.x + hw, c.y + hh},
        {c.x - hw, c.y + hh},
    };
    if (open) {
        dl->AddConvexPolyFilled(pts, 6, (col & 0x00FFFFFFu) | 0x3A000000u);
    }
    dl->AddPolyline(pts, 6, col, ImDrawFlags_Closed, st);
}

void drawPulseWave(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float hw = s * 0.48f;
    const float hh = s * 0.38f;
    ImVec2 pts[6] = {
        {c.x - hw, c.y},
        {c.x - hw * 0.42f, c.y},
        {c.x - hw * 0.18f, c.y - hh},
        {c.x + hw * 0.16f, c.y + hh},
        {c.x + hw * 0.42f, c.y},
        {c.x + hw, c.y},
    };
    dl->AddPolyline(pts, 6, col, 0, st);
}

void drawShield(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float hw = s * 0.38f;
    const float hh = s * 0.44f;
    ImVec2 pts[5] = {
        {c.x, c.y - hh},
        {c.x + hw, c.y - hh * 0.62f},
        {c.x + hw * 0.78f, c.y + hh * 0.36f},
        {c.x, c.y + hh},
        {c.x - hw * 0.78f, c.y + hh * 0.36f},
    };
    ImVec2 full[6] = {pts[0], pts[1], pts[2], pts[3], pts[4], {c.x - hw, c.y - hh * 0.62f}};
    dl->AddPolyline(full, 6, col, ImDrawFlags_Closed, st);
}

void drawExtensions(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float st) {
    const float r = s * 0.34f;
    // Four interlocking squares / foundry blocks
    dl->AddRect({c.x - r, c.y - r}, {c.x - 1.0f, c.y - 1.0f}, col, 1.5f, 0, st);
    dl->AddRect({c.x + 1.0f, c.y + 1.0f}, {c.x + r, c.y + r}, col, 1.5f, 0, st);
    dl->AddRect({c.x - r, c.y + 1.0f}, {c.x - 1.0f, c.y + r}, col, 1.5f, 0, st);
    dl->AddRectFilled({c.x + 1.5f, c.y - r - 1.0f}, {c.x + r + 1.0f, c.y - 1.5f}, col, 1.5f);
}

} // namespace zd::ui::icons
