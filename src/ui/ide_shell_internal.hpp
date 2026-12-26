// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <imgui.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::ui::shell_internal {

inline std::filesystem::path currentExeDir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        return std::filesystem::path(buf).parent_path();
    }
#endif
    return std::filesystem::current_path();
}

inline std::string readFileText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in.is_open()) return {};
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

inline std::string normalizeNewlines(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            if (i + 1 < s.size() && s[i + 1] == '\n') continue;
            out.push_back('\n');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

inline bool beginHiddenScroll(const char* id, ImVec2 size = ImVec2(0, 0),
                              bool border = false, ImGuiWindowFlags flags = 0) {
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 0.0f);
    return ImGui::BeginChild(id, size, border, flags);
}

inline void endHiddenScroll() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

inline void drawModalBackdrop(float alpha = 0.50f) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
                      IM_COL32(4, 6, 10, static_cast<int>(alpha * 255.0f)));
}

inline ImVec2 clampModalSize(float desiredW, float desiredH, float marginX = 48.0f, float marginY = 64.0f) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float maxW = std::max(260.0f, vp->Size.x - marginX);
    const float maxH = std::max(200.0f, vp->Size.y - marginY);
    return ImVec2(std::min(desiredW, maxW), std::min(desiredH, maxH));
}

} // namespace zd::ui::shell_internal
