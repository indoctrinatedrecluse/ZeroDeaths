// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/welcome_screen.hpp"

#include "ui/skull_icons.hpp"
#include "ui/theme.hpp"

#include <GL/glew.h>
#include <imgui.h>

#include "stb_image.h"

#include <algorithm>
#include <cmath>

namespace zd::ui {

WelcomeScreen::~WelcomeScreen() {
    if (logoTexture_ != 0) {
        glDeleteTextures(1, &logoTexture_);
        logoTexture_ = 0;
    }
}

bool WelcomeScreen::loadLogo(const std::filesystem::path& pngPath) {
    if (logoTexture_ != 0) {
        return true;
    }
    if (loadAttempted_) {
        return false;
    }
    loadAttempted_ = true;

    int w = 0, h = 0, ch = 0;
    unsigned char* pixels = stbi_load(pngPath.string().c_str(), &w, &h, &ch, 4);
    if (!pixels) {
        return false;
    }

    glGenTextures(1, &logoTexture_);
    glBindTexture(GL_TEXTURE_2D, logoTexture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    stbi_image_free(pixels);

    logoWidth_ = w;
    logoHeight_ = h;
    return true;
}

void WelcomeScreen::renderInRect(float x, float y, float w, float h, const WelcomeCallbacks& callbacks) {
    if (!visible || w < 120.0f || h < 120.0f) {
        return;
    }

    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(w, h));

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.035f, 0.043f, 0.063f, 1.00f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoDocking;

    if (ImGui::Begin("##zd_welcome_screen", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 winSize = ImGui::GetWindowSize();
        const ImVec2 wp = ImGui::GetWindowPos();
        const float cx = winSize.x * 0.5f;
        const float t = static_cast<float>(ImGui::GetTime());

        // Subtle architectural obsidian grid backdrop
        const ImU32 gridCol = IM_COL32(255, 255, 255, 7);
        const float gridStep = 36.0f;
        for (float gx = 0.0f; gx < winSize.x; gx += gridStep) {
            dl->AddLine(ImVec2(wp.x + gx, wp.y), ImVec2(wp.x + gx, wp.y + winSize.y), gridCol, 1.0f);
        }
        for (float gy = 0.0f; gy < winSize.y; gy += gridStep) {
            dl->AddLine(ImVec2(wp.x, wp.y + gy), ImVec2(wp.x + winSize.x, wp.y + gy), gridCol, 1.0f);
        }

        // Top & bottom crimson vignette glow washes
        dl->AddRectFilledMultiColor(
            wp, ImVec2(wp.x + winSize.x, wp.y + 130.0f),
            IM_COL32(160, 28, 44, 38), IM_COL32(160, 28, 44, 38),
            IM_COL32(9, 11, 16, 0), IM_COL32(9, 11, 16, 0));
        dl->AddRectFilledMultiColor(
            ImVec2(wp.x, wp.y + winSize.y - 110.0f), ImVec2(wp.x + winSize.x, wp.y + winSize.y),
            IM_COL32(9, 11, 16, 0), IM_COL32(9, 11, 16, 0),
            IM_COL32(160, 28, 44, 24), IM_COL32(160, 28, 44, 24));

        // Subtle outer corner filigree brackets
        if (winSize.x > 280.0f && winSize.y > 240.0f) {
            drawCornerFiligree(dl, ImVec2(wp.x + 18.0f, wp.y + 18.0f),
                               ImVec2(wp.x + winSize.x - 18.0f, wp.y + winSize.y - 18.0f),
                               IM_COL32(212, 51, 68, 120), 22.0f, 1.4f);
        }

        const float logoSize = std::clamp(std::min(winSize.x, winSize.y) * 0.25f, 92.0f, 152.0f);
        float cy = std::max(26.0f, (winSize.y - (logoSize + 300.0f)) * 0.40f);

        // Breathing ember halo behind skull emblem
        const ImVec2 logoCenter(wp.x + cx, wp.y + cy + logoSize * 0.5f);
        const float breath = 0.5f + 0.5f * std::sin(t * 1.9f);
        for (int ring = 3; ring >= 1; --ring) {
            const float rr = logoSize * (0.48f + 0.14f * static_cast<float>(ring)) + breath * 5.0f;
            const auto alpha = static_cast<ImU32>((14.0f + breath * 14.0f) / static_cast<float>(ring));
            dl->AddCircleFilled(logoCenter, rr, IM_COL32(212, 51, 68, alpha), 48);
        }
        dl->AddCircle(logoCenter, logoSize * 0.56f, IM_COL32(234, 228, 215, 28), 48, 1.0f);
        dl->AddCircle(logoCenter, logoSize * 0.64f, IM_COL32(212, 51, 68, 42), 48, 1.0f);

        if (logoTexture_ != 0) {
            ImGui::SetCursorPos(ImVec2(cx - logoSize * 0.5f, cy));
            ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(logoTexture_)),
                         ImVec2(logoSize, logoSize));
            cy += logoSize + 18.0f;
        } else {
            icons::drawMiniSkull(dl, logoCenter, logoSize * 0.65f, palette::kBone, palette::kCrimsonHot);
            cy += logoSize + 18.0f;
        }

        const char* title = "Z E R O   D E A T H S";
        ImGui::SetWindowFontScale(1.75f);
        const ImVec2 ts = ImGui::CalcTextSize(title);
        ImGui::SetCursorPos(ImVec2(cx - ts.x * 0.5f, cy));
        ImGui::TextColored(palette::ivoryVec(), "%s", title);
        ImGui::SetWindowFontScale(1.0f);
        cy += ts.y + 6.0f;

        const char* subtitle = "C/C++ Systems IDE  •  Tree-sitter  •  clangd  •  lldb-dap  •  CMake + Ninja  •  Jujutsu";
        const ImVec2 ss = ImGui::CalcTextSize(subtitle);
        ImGui::SetCursorPos(ImVec2(std::max(16.0f, cx - ss.x * 0.5f), cy));
        ImGui::TextColored(palette::ashVec(), "%s", subtitle);
        cy += ss.y + 16.0f;

        icons::drawCrossbonesDivider(dl,
                                     ImVec2(wp.x + cx, wp.y + cy),
                                     std::min(220.0f, winSize.x * 0.34f),
                                     palette::kBone,
                                     palette::kCrimsonHot);
        cy += 22.0f;

        struct ActionCard {
            const char* id;
            const char* title;
            const char* desc;
            ImU32 accent;
            int iconKind;
            std::function<void()> fn;
        };
        const ActionCard cards[6] = {
            {"##wc_bld", "Build & Debug", "CMake, Ninja, CTest, lldb-dap", palette::kCrimsonHot, 0, callbacks.onOpenBuild},
            {"##wc_vcs", "Git Studio", "Colocated jj, DAG, Branches", palette::kGold, 1, callbacks.onOpenVcsStudio},
            {"##wc_int", "Search & C++", "Regex, Multiline, ASM, Outline", palette::kIceBlue, 2, callbacks.onOpenIntel},
            {"##wc_ai",  "AI Agents", "ACP v1, MCP, Local & Cloud", palette::kAmethyst, 3, callbacks.onOpenAi},
            {"##wc_ext", "Docs & Extras", "Docsets, Doxygen, Fuzz, WinDbg", palette::kCyan, 4, callbacks.onOpenExtras},
            {"##wc_tc",  "Toolchains", "MSVC, Clang, GCC, SDK Inventory", palette::kEmerald, 5, callbacks.onOpenToolchain},
        };

        // Dynamically size cards to fit text cleanly at any font scale & window size
        float maxTextW = 0.0f;
        float textH = ImGui::GetTextLineHeight();
        for (int i = 0; i < 6; ++i) {
            maxTextW = std::max(maxTextW, ImGui::CalcTextSize(cards[i].title).x);
            maxTextW = std::max(maxTextW, ImGui::CalcTextSize(cards[i].desc).x);
        }
        const float textOffsetX = 46.0f;
        const float padRight = 16.0f;
        const float idealCardW = textOffsetX + maxTextW + padRight;
        const float gap = 12.0f;
        const float availRowW = std::max(220.0f, winSize.x - 72.0f);
        int cols = 1;
        if (availRowW >= idealCardW * 3.0f + gap * 2.0f) cols = 3;
        else if (availRowW >= idealCardW * 2.0f + gap) cols = 2;
        else if (winSize.x >= 720.0f) cols = 2;

        const float cardW = std::min(std::max(240.0f, idealCardW),
                                     (availRowW - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols));
        const float cardH = std::max(60.0f, textH * 2.0f + 26.0f);
        const float rowW = cardW * static_cast<float>(cols) + gap * static_cast<float>(cols - 1);
        const float startX = cx - rowW * 0.5f;

        for (int i = 0; i < 6; ++i) {
            const int col = i % cols;
            const int row = i / cols;
            const float px = startX + static_cast<float>(col) * (cardW + gap);
            const float py = cy + static_cast<float>(row) * (cardH + gap);

            ImGui::SetCursorPos(ImVec2(px, py));
            const bool clicked = ImGui::InvisibleButton(cards[i].id, ImVec2(cardW, cardH));
            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            const bool hov = ImGui::IsItemHovered();

            const ImU32 bgCol = hov ? IM_COL32(29, 36, 50, 248) : IM_COL32(16, 20, 29, 232);
            const ImU32 bdCol = hov ? cards[i].accent : IM_COL32(48, 58, 78, 210);
            dl->AddRectFilled(a, b, bgCol, 6.0f);
            dl->AddRect(a, b, bdCol, 6.0f, 0, hov ? 1.4f : 1.0f);
            // Left accent stripe
            dl->AddRectFilled(ImVec2(a.x + 1.0f, a.y + 8.0f), ImVec2(a.x + 3.5f, b.y - 8.0f),
                              hov ? cards[i].accent : ((cards[i].accent & 0x00FFFFFFu) | 0x88000000u), 2.0f);
            if (hov) {
                drawCornerFiligree(dl, ImVec2(a.x + 2.0f, a.y + 2.0f),
                                   ImVec2(b.x - 2.0f, b.y - 2.0f),
                                   (cards[i].accent & 0x00FFFFFFu) | 0xAA000000u, 7.0f, 1.0f);
            }

            const ImVec2 ic(a.x + 24.0f, (a.y + b.y) * 0.5f);
            const ImU32 iCol = hov ? palette::kIvory : cards[i].accent;
            switch (cards[i].iconKind) {
            case 0: icons::drawBuild(dl, ic, 20.0f, iCol, 1.5f); break;
            case 1: icons::drawVcsBranch(dl, ic, 20.0f, iCol, 1.5f); break;
            case 2: icons::drawSearchAst(dl, ic, 20.0f, iCol, 1.5f); break;
            case 3: icons::drawAiDiamond(dl, ic, 20.0f, iCol, 1.5f); break;
            case 4: icons::drawDocs(dl, ic, 20.0f, iCol, 1.5f); break;
            case 5: icons::drawWrench(dl, ic, 19.0f, iCol, 1.5f); break;
            }

            // Vertically center & hard-clip text inside card bounds so nothing ever spills out
            const float blockH = textH * 2.0f + 4.0f;
            const float textTop = a.y + (cardH - blockH) * 0.5f;
            dl->PushClipRect(ImVec2(a.x + textOffsetX - 2.0f, a.y + 4.0f),
                             ImVec2(b.x - 8.0f, b.y - 4.0f), true);
            dl->AddText(ImVec2(a.x + textOffsetX, textTop), hov ? palette::kIvory : palette::kBone, cards[i].title);
            dl->AddText(ImVec2(a.x + textOffsetX, textTop + textH + 4.0f), palette::kAsh, cards[i].desc);
            dl->PopClipRect();

            if (clicked) {
                visible = false;
                if (cards[i].fn) cards[i].fn();
            }
        }

        const int totalRows = (6 + cols - 1) / cols;
        cy += static_cast<float>(totalRows) * (cardH + gap) + 18.0f;

        // Primary CTA button sized dynamically to label + padding
        const char* enterLabel = "Enter Editor Canvas";
        const ImVec2 es = ImGui::CalcTextSize(enterLabel);
        const float enterW = std::max(210.0f, es.x + 48.0f);
        const float enterH = std::max(36.0f, es.y + 16.0f);
        ImGui::SetCursorPos(ImVec2(cx - enterW * 0.5f, cy));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.831f, 0.200f, 0.267f, 0.90f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.941f, 0.290f, 0.361f, 1.00f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.557f, 0.110f, 0.165f, 1.00f));
        if (ImGui::Button(enterLabel, ImVec2(enterW, enterH))) {
            visible = false;
            if (callbacks.onDismiss) callbacks.onDismiss();
        }
        ImGui::PopStyleColor(3);
        cy += enterH + 18.0f;

        // Dynamically centered keycap cheat-sheet strip
        struct HintPair { const char* key; const char* desc; };
        static const HintPair kHints[] = {
            {"Ctrl+Shift+P", "Palette"},
            {"Ctrl+Shift+F", "Search"},
            {"Ctrl+Shift+G", "Git"},
            {"Alt+O", "H/S"},
            {"F5", "Debug"},
            {"Ctrl+`", "TUI"},
        };
        float stripW = 0.0f;
        for (int i = 0; i < 6; ++i) {
            stripW += ImGui::CalcTextSize(kHints[i].key).x + 11.0f + 6.0f +
                      ImGui::CalcTextSize(kHints[i].desc).x + (i < 5 ? 14.0f : 0.0f);
        }
        if (winSize.x >= stripW + 32.0f && cy + textH + 12.0f < winSize.y - 34.0f) {
            ImGui::SetCursorPos(ImVec2(cx - stripW * 0.5f, cy));
            for (int i = 0; i < 6; ++i) {
                renderKeycapChip(kHints[i].key, true);
                ImGui::TextDisabled("%s", kHints[i].desc);
                if (i < 5) ImGui::SameLine(0, 14);
            }
        }

        const char* footer = "ZERO DEATHS  •  Proprietary  •  Core: Ned (MIT)  •  No Forgiveness, Zero Crashes";
        const ImVec2 fs = ImGui::CalcTextSize(footer);
        ImGui::SetCursorPos(ImVec2(cx - fs.x * 0.5f, winSize.y - fs.y - 16.0f));
        ImGui::TextDisabled("%s", footer);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void WelcomeScreen::render(const WelcomeCallbacks& callbacks) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    renderInRect(vp->Pos.x, vp->Pos.y, vp->Size.x, vp->Size.y, callbacks);
}

} // namespace zd::ui
