// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ui/welcome_screen.hpp"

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

void WelcomeScreen::render(const WelcomeCallbacks& callbacks) {
    if (!visible) {
        return;
    }

    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float topOffset = std::max(ImGui::GetFontSize() * 1.9f, 34.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, vp->Pos.y + topOffset));
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x, std::max(100.0f, vp->Size.y - topOffset)));

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.055f, 0.067f, 0.090f, 0.96f));
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoDocking;

    if (ImGui::Begin("##zd_welcome_screen", nullptr, flags)) {
        const ImVec2 winSize = ImGui::GetWindowSize();
        const float cx = winSize.x * 0.5f;
        const float logoSize = std::clamp(winSize.y * 0.24f, 110.0f, 190.0f);
        float y = std::max(32.0f, (winSize.y - 470.0f) * 0.42f);

        if (logoTexture_ != 0) {
            ImGui::SetCursorPos(ImVec2(cx - logoSize * 0.5f, y));
            ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(logoTexture_)),
                         ImVec2(logoSize, logoSize));
            y += logoSize + 20.0f;
        }

        const char* title = "ZERO DEATHS";
        ImGui::SetWindowFontScale(2.0f);
        const ImVec2 ts = ImGui::CalcTextSize(title);
        ImGui::SetCursorPos(ImVec2(cx - ts.x * 0.5f, y));
        ImGui::TextColored(ImVec4(0.902f, 0.929f, 0.953f, 1.0f), "%s", title);
        ImGui::SetWindowFontScale(1.0f);
        y += ts.y + 10.0f;

        const char* subtitle = "C/C++ IDE  •  Tree-sitter  •  clangd  •  lldb-dap  •  CMake + Ninja  •  Jujutsu";
        const ImVec2 ss = ImGui::CalcTextSize(subtitle);
        ImGui::SetCursorPos(ImVec2(cx - ss.x * 0.5f, y));
        ImGui::TextColored(ImVec4(0.545f, 0.580f, 0.620f, 1.0f), "%s", subtitle);
        y += ss.y + 12.0f;

        // Subtle crimson accent bar
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        dl->AddRectFilled(ImVec2(wp.x + cx - 42.0f, wp.y + y),
                          ImVec2(wp.x + cx + 42.0f, wp.y + y + 2.5f),
                          IM_COL32(224, 79, 95, 220), 2.0f);
        y += 28.0f;

        // Action grid (2 x 3)
        const float btnW = 220.0f;
        const float btnH = 42.0f;
        const float gap = 14.0f;
        const float rowW = btnW * 3.0f + gap * 2.0f;
        const float startX = cx - rowW * 0.5f;

        auto drawBtn = [&](int col, int row, const char* label, const std::function<void()>& fn, bool accent = false) {
            ImGui::SetCursorPos(ImVec2(startX + col * (btnW + gap), y + row * (btnH + gap)));
            if (accent) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.878f, 0.310f, 0.373f, 0.90f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.933f, 0.396f, 0.455f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.750f, 0.220f, 0.280f, 1.00f));
            }
            if (ImGui::Button(label, ImVec2(btnW, btnH))) {
                visible = false;
                if (fn) fn();
            }
            if (accent) {
                ImGui::PopStyleColor(3);
            }
        };

        drawBtn(0, 0, "Build & Targets", callbacks.onOpenBuild, true);
        drawBtn(1, 0, "Workspace Studio (jj + Git)", callbacks.onOpenVcsStudio);
        drawBtn(2, 0, "Intelligence & Tests", callbacks.onOpenIntel);

        drawBtn(0, 1, "AI Agents (ACP / MCP)", callbacks.onOpenAi);
        drawBtn(1, 1, "Extensions & Docs", callbacks.onOpenExtras);
        drawBtn(2, 1, "Toolchain Status", callbacks.onOpenToolchain);

        y += (btnH * 2.0f + gap) + 22.0f;
        const char* enterLabel = "Enter Editor Workspace";
        const ImVec2 es = ImGui::CalcTextSize(enterLabel);
        ImGui::SetCursorPos(ImVec2(cx - (es.x + 28.0f) * 0.5f, y));
        if (ImGui::Button(enterLabel, ImVec2(es.x + 28.0f, 32.0f))) {
            visible = false;
            if (callbacks.onDismiss) callbacks.onDismiss();
        }

        // Attribution footer (strictly credits upstream projects under Apache-2.0 / MIT)
        const char* footer =
            "Zero Deaths  •  Apache-2.0 License  •  Editor core: Ned (MIT)  •  See THIRD_PARTY_NOTICES.md";
        const ImVec2 fs = ImGui::CalcTextSize(footer);
        ImGui::SetCursorPos(ImVec2(cx - fs.x * 0.5f, winSize.y - fs.y - 20.0f));
        ImGui::TextDisabled("%s", footer);
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

} // namespace zd::ui
