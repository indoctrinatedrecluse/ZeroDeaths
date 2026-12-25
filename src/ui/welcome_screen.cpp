// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ui/welcome_screen.hpp"

#include "ui/skull_icons.hpp"

#include <GL/glew.h>
#include <imgui.h>

#include "stb_image.h"

#include <algorithm>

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

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.047f, 0.055f, 0.075f, 1.00f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoDocking;

    if (ImGui::Begin("##zd_welcome_screen", nullptr, flags)) {
        const ImVec2 winSize = ImGui::GetWindowSize();
        const ImVec2 wp = ImGui::GetWindowPos();
        const float cx = winSize.x * 0.5f;
        const float logoSize = std::clamp(std::min(winSize.x, winSize.y) * 0.28f, 96.0f, 168.0f);
        float cy = std::max(24.0f, (winSize.y - (logoSize + 240.0f)) * 0.42f);

        if (logoTexture_ != 0) {
            ImGui::SetCursorPos(ImVec2(cx - logoSize * 0.5f, cy));
            ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(logoTexture_)),
                         ImVec2(logoSize, logoSize));
            cy += logoSize + 18.0f;
        }

        const char* title = "ZERO DEATHS";
        ImGui::SetWindowFontScale(1.85f);
        const ImVec2 ts = ImGui::CalcTextSize(title);
        ImGui::SetCursorPos(ImVec2(cx - ts.x * 0.5f, cy));
        ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "%s", title);
        ImGui::SetWindowFontScale(1.0f);
        cy += ts.y + 8.0f;

        const char* subtitle = "C/C++ IDE  •  Tree-sitter  •  clangd  •  lldb-dap  •  CMake + Ninja  •  Jujutsu";
        const ImVec2 ss = ImGui::CalcTextSize(subtitle);
        ImGui::SetCursorPos(ImVec2(cx - ss.x * 0.5f, cy));
        ImGui::TextColored(ImVec4(0.557f, 0.541f, 0.502f, 1.0f), "%s", subtitle);
        cy += ss.y + 18.0f;

        // Stylized skull & crossbones divider
        icons::drawCrossbonesDivider(ImGui::GetWindowDrawList(),
                                     ImVec2(wp.x + cx, wp.y + cy),
                                     std::min(190.0f, winSize.x * 0.30f),
                                     IM_COL32(234, 228, 215, 220),
                                     IM_COL32(200, 50, 65, 255));
        cy += 26.0f;

        // Responsive action grid (3 columns if wide, 2 if medium)
        const int cols = (winSize.x >= 680.0f) ? 3 : 2;
        const float gap = 12.0f;
        const float btnW = std::min(210.0f, (winSize.x - 64.0f - gap * (cols - 1)) / cols);
        const float btnH = 40.0f;
        const float rowW = btnW * cols + gap * (cols - 1);
        const float startX = cx - rowW * 0.5f;

        struct ActionItem {
            const char* label;
            std::function<void()> fn;
            bool accent;
        };
        const ActionItem actions[6] = {
            {"Build & Targets", callbacks.onOpenBuild, true},
            {"Workspace Studio", callbacks.onOpenVcsStudio, false},
            {"Intel & Tests", callbacks.onOpenIntel, false},
            {"AI Agents (ACP/MCP)", callbacks.onOpenAi, false},
            {"Docs & Extras", callbacks.onOpenExtras, false},
            {"Toolchain Status", callbacks.onOpenToolchain, false},
        };

        for (int i = 0; i < 6; ++i) {
            const int col = i % cols;
            const int row = i / cols;
            ImGui::SetCursorPos(ImVec2(startX + col * (btnW + gap), cy + row * (btnH + gap)));
            if (actions[i].accent) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.784f, 0.196f, 0.255f, 0.92f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.878f, 0.282f, 0.337f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.620f, 0.145f, 0.195f, 1.00f));
            }
            if (ImGui::Button(actions[i].label, ImVec2(btnW, btnH))) {
                visible = false;
                if (actions[i].fn) actions[i].fn();
            }
            if (actions[i].accent) {
                ImGui::PopStyleColor(3);
            }
        }

        const int totalRows = (6 + cols - 1) / cols;
        cy += totalRows * (btnH + gap) + 14.0f;

        const char* enterLabel = "Enter Editor Canvas";
        const ImVec2 es = ImGui::CalcTextSize(enterLabel);
        ImGui::SetCursorPos(ImVec2(cx - (es.x + 28.0f) * 0.5f, cy));
        if (ImGui::Button(enterLabel, ImVec2(es.x + 28.0f, 30.0f))) {
            visible = false;
            if (callbacks.onDismiss) callbacks.onDismiss();
        }

        const char* footer =
            "Zero Deaths  •  Apache-2.0 License  •  Editor core: Ned (MIT)  •  THIRD_PARTY_NOTICES.md";
        const ImVec2 fs = ImGui::CalcTextSize(footer);
        ImGui::SetCursorPos(ImVec2(cx - fs.x * 0.5f, winSize.y - fs.y - 16.0f));
        ImGui::TextDisabled("%s", footer);
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void WelcomeScreen::render(const WelcomeCallbacks& callbacks) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    renderInRect(vp->Pos.x, vp->Pos.y, vp->Size.x, vp->Size.y, callbacks);
}

} // namespace zd::ui
