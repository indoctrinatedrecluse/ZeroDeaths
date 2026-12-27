// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "core/ide_state.hpp"

#include "json.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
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
        {"editor", {
            {"lastActiveFile", state.lastActiveFile},
            {"lastCaretRow", state.lastCaretRow},
            {"lastCaretCol", state.lastCaretCol},
            {"openFiles", state.openFiles},
            {"livePreviewOpen", state.livePreviewOpen},
            {"livePreviewFile", state.livePreviewFile},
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

    IdeWorkspaceState tmp = out;
    try {
        if (doc.contains("layout") && doc["layout"].is_object()) {
            const auto& l = doc["layout"];
            tmp.sidebarOpen = l.value("sidebarOpen", tmp.sidebarOpen);
            tmp.bottomOpen = l.value("bottomOpen", tmp.bottomOpen);
            tmp.sidebarWidth = l.value("sidebarWidth", tmp.sidebarWidth);
            tmp.bottomHeight = l.value("bottomHeight", tmp.bottomHeight);
            tmp.activeSidebar = l.value("activeSidebar", tmp.activeSidebar);
            tmp.activeBottom = l.value("activeBottom", tmp.activeBottom);
        }

        if (doc.contains("build") && doc["build"].is_object()) {
            const auto& b = doc["build"];
            tmp.activePreset = b.value("activePreset", std::string{});
            tmp.selectedTargetId = b.value("selectedTargetId", std::string{});
        }

        if (doc.contains("debug") && doc["debug"].is_object()) {
            const auto& d = doc["debug"];
            tmp.debugStopOnEntry = d.value("stopOnEntry", false);
            tmp.breakpoints.clear();
            if (d.contains("breakpoints") && d["breakpoints"].is_array()) {
                for (const auto& item : d["breakpoints"]) {
                    if (!item.is_object()) continue;
                    zd::debug::Breakpoint bp;
                    bp.file = item.value("file", std::string{});
                    bp.line = item.value("line", 1);
                    bp.enabled = item.value("enabled", true);
                    bp.condition = item.value("condition", std::string{});
                    if (!bp.file.empty() && bp.line > 0) {
                        tmp.breakpoints.push_back(std::move(bp));
                    }
                }
            }
            tmp.watchExpressions.clear();
            if (d.contains("watchExpressions") && d["watchExpressions"].is_array()) {
                for (const auto& w : d["watchExpressions"]) {
                    if (w.is_string()) {
                        tmp.watchExpressions.push_back(w.get<std::string>());
                    }
                }
            }
        }

        if (doc.contains("ai") && doc["ai"].is_object()) {
            const auto& a = doc["ai"];
            tmp.preferLocalAi = a.value("preferLocal", false);
            tmp.aiModelOverride = a.value("modelOverride", std::string{});
            tmp.modelRouterJson = a.value("modelRouterJson", std::string{});
        }
        if (doc.contains("preferences") && doc["preferences"].is_object()) {
            const auto& p = doc["preferences"];
            tmp.formatOnSave = p.value("formatOnSave", false);
            tmp.showToasts = p.value("showToasts", true);
        }
        if (doc.contains("editor") && doc["editor"].is_object()) {
            const auto& e = doc["editor"];
            tmp.lastActiveFile = e.value("lastActiveFile", std::string{});
            tmp.lastCaretRow = e.value("lastCaretRow", 0);
            tmp.lastCaretCol = e.value("lastCaretCol", 0);
            tmp.livePreviewOpen = e.value("livePreviewOpen", false);
            tmp.livePreviewFile = e.value("livePreviewFile", std::string{});
            tmp.openFiles.clear();
            if (e.contains("openFiles") && e["openFiles"].is_array()) {
                for (const auto& f : e["openFiles"]) {
                    if (f.is_string()) tmp.openFiles.push_back(f.get<std::string>());
                }
            }
        }
    } catch (...) {
        return false;
    }
    out = std::move(tmp);
    return true;
}

std::filesystem::path GlobalSessionState::defaultPath() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) > 0) {
        return std::filesystem::path(buf) / "ZeroDeaths" / "session.json";
    }
#else
    if (const char* home = std::getenv("HOME")) {
        return std::filesystem::path(home) / ".config" / "zerodeaths" / "session.json";
    }
#endif
    return std::filesystem::current_path() / ".zerodeaths" / "session.json";
}

bool GlobalSessionState::save(const GlobalSessionState& state) {
    const auto path = defaultPath();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    json doc = {
        {"version", 1},
        {"lastWorkspace", state.lastWorkspace},
        {"recentWorkspaces", state.recentWorkspaces},
        {"uiScale", state.uiScale},
        {"trustedWorkspaces", state.trustedWorkspaces},
    };
    static std::atomic<std::uint64_t> tmpCounter{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto tmp = path.string() + ".zd-tmp." + std::to_string(stamp) + "." +
                     std::to_string(tmpCounter.fetch_add(1, std::memory_order_relaxed));
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << doc.dump(2);
        out.flush();
        if (!out) return false;
    }
#ifdef _WIN32
    return MoveFileExW(std::filesystem::path(tmp).c_str(),
                       path.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
#else
    std::filesystem::rename(tmp, path, ec);
    return !ec;
#endif
}

bool GlobalSessionState::load(GlobalSessionState& out) {
    const auto path = defaultPath();
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    json doc;
    try {
        doc = json::parse(ss.str());
    } catch (...) {
        return false;
    }
    if (!doc.is_object()) return false;
    try {
        out.lastWorkspace = doc.value("lastWorkspace", std::string{});
        out.uiScale = doc.value("uiScale", 1.42f);
        out.recentWorkspaces.clear();
        if (doc.contains("recentWorkspaces") && doc["recentWorkspaces"].is_array()) {
            for (const auto& r : doc["recentWorkspaces"]) {
                if (r.is_string()) out.recentWorkspaces.push_back(r.get<std::string>());
            }
        }
        out.trustedWorkspaces.clear();
        if (doc.contains("trustedWorkspaces") && doc["trustedWorkspaces"].is_array()) {
            for (const auto& t : doc["trustedWorkspaces"]) {
                if (t.is_string()) out.trustedWorkspaces.push_back(t.get<std::string>());
            }
        }
    } catch (...) {
        return false;
    }
    return true;
}

void GlobalSessionState::recordWorkspace(const std::filesystem::path& ws) {
    if (ws.empty()) return;
    std::error_code ec;
    if (!std::filesystem::is_directory(ws, ec)) return;
    GlobalSessionState st;
    load(st);
    const std::string s = ws.lexically_normal().string();
    st.lastWorkspace = s;
    std::vector<std::string> next;
    next.push_back(s);
    for (const auto& r : st.recentWorkspaces) {
        if (r != s && next.size() < 10) next.push_back(r);
    }
    st.recentWorkspaces = std::move(next);
    save(st);
}

std::string GlobalSessionState::normalizeWorkspaceKey(const std::filesystem::path& ws) {
    if (ws.empty()) return {};
    std::error_code ec;
    std::filesystem::path norm = std::filesystem::weakly_canonical(ws, ec);
    if (ec || norm.empty()) {
        norm = ws.lexically_normal();
    }
    std::string key = norm.generic_string();
    while (key.size() > 1 && key.back() == '/') {
        key.pop_back();
    }
#ifdef _WIN32
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
#endif
    return key;
}

bool GlobalSessionState::isWorkspaceTrusted(const std::filesystem::path& ws) {
    const std::string key = normalizeWorkspaceKey(ws);
    if (key.empty()) return false;
    GlobalSessionState st;
    if (!load(st)) return false;
    return std::find(st.trustedWorkspaces.begin(), st.trustedWorkspaces.end(), key) !=
           st.trustedWorkspaces.end();
}

void GlobalSessionState::setWorkspaceTrusted(const std::filesystem::path& ws, bool trusted) {
    const std::string key = normalizeWorkspaceKey(ws);
    if (key.empty()) return;
    GlobalSessionState st;
    load(st);
    auto it = std::find(st.trustedWorkspaces.begin(), st.trustedWorkspaces.end(), key);
    if (trusted) {
        if (it == st.trustedWorkspaces.end()) st.trustedWorkspaces.push_back(key);
    } else if (it != st.trustedWorkspaces.end()) {
        st.trustedWorkspaces.erase(it);
    } else {
        return;
    }
    // Preserve lastWorkspace / recentWorkspaces if the session file was unreadable.
    if (st.lastWorkspace.empty()) {
        st.lastWorkspace = ws.lexically_normal().string();
    }
    save(st);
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
