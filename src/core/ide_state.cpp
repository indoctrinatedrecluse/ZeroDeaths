// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "core/ide_state.hpp"

#include "json.hpp"

#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::core {

namespace {

using json = nlohmann::json;

} // namespace

std::string IdeWorkspaceState::toJson(const IdeWorkspaceState& state) {
    json bpArr = json::array();
    for (const auto& bp : state.breakpoints) {
        bpArr.push_back({
            {"file", bp.file},
            {"line", bp.line},
            {"enabled", bp.enabled},
            {"condition", bp.condition},
        });
    }
    json doc = {
        {"version", 1},
        {"layout", {
            {"sidebarOpen", state.sidebarOpen},
            {"bottomOpen", state.bottomOpen},
            {"sidebarWidth", state.sidebarWidth},
            {"bottomHeight", state.bottomHeight},
            {"activeSidebar", state.activeSidebar},
            {"activeBottom", state.activeBottom},
        }},
        {"build", {
            {"activePreset", state.activePreset},
            {"selectedTargetId", state.selectedTargetId},
        }},
        {"debug", {
            {"stopOnEntry", state.debugStopOnEntry},
            {"breakpoints", std::move(bpArr)},
            {"watchExpressions", state.watchExpressions},
        }},
        {"ai", {
            {"preferLocal", state.preferLocalAi},
            {"modelOverride", state.aiModelOverride},
            {"modelRouterJson", state.modelRouterJson},
        }},
        {"preferences", {
            {"formatOnSave", state.formatOnSave},
            {"showToasts", state.showToasts},
        }},
    };
    return doc.dump(2);
}

bool IdeWorkspaceState::fromJson(const std::string& jsonText, IdeWorkspaceState& out) {
    json doc;
    try {
        doc = json::parse(jsonText);
    } catch (...) {
        return false;
    }
    if (!doc.is_object()) {
        return false;
    }

    if (doc.contains("layout") && doc["layout"].is_object()) {
        const auto& l = doc["layout"];
        out.sidebarOpen = l.value("sidebarOpen", out.sidebarOpen);
        out.bottomOpen = l.value("bottomOpen", out.bottomOpen);
        out.sidebarWidth = l.value("sidebarWidth", out.sidebarWidth);
        out.bottomHeight = l.value("bottomHeight", out.bottomHeight);
        out.activeSidebar = l.value("activeSidebar", out.activeSidebar);
        out.activeBottom = l.value("activeBottom", out.activeBottom);
    }

    if (doc.contains("build") && doc["build"].is_object()) {
        const auto& b = doc["build"];
        out.activePreset = b.value("activePreset", std::string{});
        out.selectedTargetId = b.value("selectedTargetId", std::string{});
    }

    if (doc.contains("debug") && doc["debug"].is_object()) {
        const auto& d = doc["debug"];
        out.debugStopOnEntry = d.value("stopOnEntry", false);
        out.breakpoints.clear();
        if (d.contains("breakpoints") && d["breakpoints"].is_array()) {
            for (const auto& item : d["breakpoints"]) {
                if (!item.is_object()) continue;
                zd::debug::Breakpoint bp;
                bp.file = item.value("file", std::string{});
                bp.line = item.value("line", 1);
                bp.enabled = item.value("enabled", true);
                bp.condition = item.value("condition", std::string{});
                if (!bp.file.empty() && bp.line > 0) {
                    out.breakpoints.push_back(std::move(bp));
                }
            }
        }
        out.watchExpressions.clear();
        if (d.contains("watchExpressions") && d["watchExpressions"].is_array()) {
            for (const auto& w : d["watchExpressions"]) {
                if (w.is_string()) {
                    out.watchExpressions.push_back(w.get<std::string>());
                }
            }
        }
    }

    if (doc.contains("ai") && doc["ai"].is_object()) {
        const auto& a = doc["ai"];
        out.preferLocalAi = a.value("preferLocal", false);
        out.aiModelOverride = a.value("modelOverride", std::string{});
        out.modelRouterJson = a.value("modelRouterJson", std::string{});
    }
    if (doc.contains("preferences") && doc["preferences"].is_object()) {
        const auto& p = doc["preferences"];
        out.formatOnSave = p.value("formatOnSave", false);
        out.showToasts = p.value("showToasts", true);
    }
    return true;
}

bool IdeWorkspaceState::saveToFile(const std::filesystem::path& filePath, const IdeWorkspaceState& state) {
    std::error_code ec;
    if (filePath.has_parent_path()) {
        std::filesystem::create_directories(filePath.parent_path(), ec);
    }
    const auto tmp = filePath.string() + ".zd-tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out << toJson(state);
        out.flush();
        if (!out) {
            return false;
        }
    }
#ifdef _WIN32
    return MoveFileExW(std::filesystem::path(tmp).c_str(),
                       filePath.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
#else
    std::filesystem::rename(tmp, filePath, ec);
    return !ec;
#endif
}

bool IdeWorkspaceState::loadFromFile(const std::filesystem::path& filePath, IdeWorkspaceState& out) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return fromJson(ss.str(), out);
}

} // namespace zd::core
