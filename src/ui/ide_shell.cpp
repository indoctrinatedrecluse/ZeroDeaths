// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ui/ide_shell.hpp"

#include "build/extra_providers.hpp"
#include "core/ide_state.hpp"
#include "process/ansi_parser.hpp"
#include "ui/skull_icons.hpp"
#include "ui/theme.hpp"
#include "workbench.h"
#ifdef _WIN32
#include "util/windows_window.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#endif

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

namespace zd::ui {

namespace {

constexpr ImU32 kAbyss = IM_COL32(10, 12, 16, 255);
constexpr ImU32 kSlate = IM_COL32(20, 24, 33, 255);
constexpr ImU32 kSteel = IM_COL32(46, 54, 70, 220);
constexpr ImU32 kBone = IM_COL32(234, 228, 215, 255);
constexpr ImU32 kAsh = IM_COL32(142, 138, 128, 255);
constexpr ImU32 kCrimson = IM_COL32(200, 50, 65, 255);
constexpr ImU32 kCrimsonHot = IM_COL32(224, 72, 86, 255);
constexpr ImU32 kOkGreen = IM_COL32(95, 215, 130, 255);
constexpr ImU32 kWarnGold = IM_COL32(240, 195, 78, 255);

const char* sessionStateLabel(zd::process::SessionState s) {
    switch (s) {
    case zd::process::SessionState::Starting: return "starting";
    case zd::process::SessionState::Running: return "running";
    case zd::process::SessionState::Exited: return "exited";
    case zd::process::SessionState::FailedToStart: return "failed";
    }
    return "unknown";
}

std::string readFileText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string normalizePathKey(const std::string& path) {
    if (path.empty()) return {};
    std::error_code ec;
    auto p = std::filesystem::weakly_canonical(std::filesystem::path(path), ec);
    std::string s = ec ? std::filesystem::path(path).lexically_normal().generic_string()
                       : p.generic_string();
#ifdef _WIN32
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
#endif
    return s;
}

// Pure lexical normalization — zero disk syscalls (safe for per-frame comparisons).
std::string fastPathKey(const std::string& path) {
    if (path.empty()) return {};
    std::string s = path;
    std::replace(s.begin(), s.end(), '\\', '/');
#ifdef _WIN32
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
#endif
    return s;
}

std::pair<const char*, ImU32> classifyFileTag(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c") return {"C", palette::kIceBlue};
    if (ext == ".hpp" || ext == ".h" || ext == ".hxx" || ext == ".hh") return {"H", palette::kAmethyst};
    if (ext == ".rs") return {"R", palette::kGold};
    if (ext == ".cmake" || p.filename() == "CMakeLists.txt") return {"M", palette::kCrimsonHot};
    if (ext == ".md" || ext == ".txt") return {"D", palette::kCyan};
    if (ext == ".json" || ext == ".toml" || ext == ".yml" || ext == ".yaml") return {"J", palette::kAsh};
    if (ext == ".ps1" || ext == ".sh") return {"S", palette::kEmerald};
    return {"·", palette::kDim};
}

} // namespace

IdeShell::IdeShell(Workbench& workbench,
                   WelcomeScreen& welcome,
                   zd::process::SessionManager& sessions,
                   zd::build::CMakeProjectProvider& cmake,
                   zd::preservation::PreservationService& preservation,
                   zd::debug::DapClient& dap,
                   zd::vcs::WorkspaceManager& vcs,
                   zd::intel::AstGrepClient& astGrep,
                   zd::intel::ScipIndex& scip,
                   zd::ai::ModelRouter& aiRouter,
                   zd::ai::McpRouter& mcp,
                   zd::ai::AcpSessionManager& acp,
                   zd::ext::PluginRegistry& plugins)
    : workbench_(workbench),
      welcome_(welcome),
      sessions_(sessions),
      cmake_(cmake),
      preservation_(preservation),
      dap_(dap),
      vcs_(vcs),
      astGrep_(astGrep),
      scip_(scip),
      aiRouter_(aiRouter),
      mcp_(mcp),
      acp_(acp),
      plugins_(plugins) {
    refreshToolchain();
    extManager_.registerBuiltinManifests();
    snippetManager_.registerWithIde(extManager_, &pulse_);
    taskRunner_.registerWithIde(extManager_, &pulse_);
    bookmarkManager_.registerWithIde(extManager_, &pulse_);
    todoScanner_.registerWithIde(extManager_, &pulse_);
    themeStudio_.registerWithIde(extManager_, &pulse_);
    keybindManager_.registerWithIde(extManager_, &pulse_);
    includeManager_.registerWithIde(extManager_, &pulse_);
    envProfiles_.registerWithIde(extManager_, &pulse_);
    licenseChecker_.registerWithIde(extManager_, &pulse_);
    hexViewer_.registerWithIde(extManager_, &pulse_);
    scratchpad_.registerWithIde(extManager_, &pulse_);
    breadcrumbsExt_.registerWithIde(extManager_, &pulse_);
    regexLab_.registerWithIde(extManager_, &pulse_);
    layoutPresets_.registerWithIde(extManager_, &pulse_);
    fileTimeline_.registerWithIde(extManager_, &pulse_);
    packageBridge_.registerWithIde(extManager_, &pulse_);
    testAdapters_.registerWithIde(extManager_, &pulse_);
    compilerExplorer_.registerWithIde(extManager_, &pulse_);
    crashDumpAnalyzer_.registerWithIde(extManager_, &pulse_);
    docGenerator_.registerWithIde(extManager_, &pulse_);
    telemetryStrip_.registerWithIde(extManager_, &pulse_);
    binarySizeAnalyzer_.registerWithIde(extManager_, &pulse_);
    formatStudio_.registerWithIde(extManager_, &pulse_);
    cmakeGraph_.registerWithIde(extManager_, &pulse_);
    clipboardRing_.registerWithIde(extManager_, &pulse_);
    healthAudit_.registerWithIde(extManager_, &pulse_);
    docsBrowser_.registerWithIde(extManager_, &pulse_);
    actionsStudio_.registerWithIde(extManager_, &pulse_);
    aiChatSuite_.registerWithIde(extManager_, &pulse_);
    languagePack_.registerWithIde(extManager_, &pulse_);
    zd::updater::AutoUpdater::cleanupOldTempFiles();
    if (!workspaceRoot_.empty()) loadWorkspaceAiHistory();
    prStudio_.registerWithIde(extManager_, &pulse_);
    issuesTracker_.registerWithIde(extManager_, &pulse_);
    symbolInspector_.registerWithIde(extManager_, &pulse_);
    benchTracker_.registerWithIde(extManager_, &pulse_);
    restClient_.registerWithIde(extManager_, &pulse_);
    codeMinimap_.registerWithIde(extManager_, &pulse_);
    gitHeatmap_.registerWithIde(extManager_, &pulse_);
    depMatrix_.registerWithIde(extManager_, &pulse_);
    logViewer_.registerWithIde(extManager_, &pulse_);
    workspaceHud_.registerWithIde(extManager_, &pulse_);
    toolchainInv_.scan();
    if (const auto* gh = toolchainInv_.findTool("gh"); gh && gh->found) {
        cachedGhExe_ = gh->path.string();
    }
    lastPlan_ = extManager_.analyzeConflicts(toolchainInv_, findZdResolveSidecar());
    dap_.setEventCallback([this](const std::string& eventName, const nlohmann::json& body) {
        std::string line = "[DAP] " + eventName;
        if (body.contains("reason") && body["reason"].is_string()) {
            line += " (" + body["reason"].get<std::string>() + ")";
        }
        {
            std::lock_guard<std::mutex> lock(dapEventsMutex_);
            dapEvents_.push_back(line);
            if (dapEvents_.size() > 200) dapEvents_.erase(dapEvents_.begin());

            if (eventName == "output" && body.contains("output") && body["output"].is_string()) {
                debugConsoleLines_.push_back(body["output"].get<std::string>());
                if (debugConsoleLines_.size() > 500) debugConsoleLines_.erase(debugConsoleLines_.begin());
            }
        }

        if (eventName == "initialized") {
            if (debugUseBreakpoints_) {
                syncAllBreakpoints();
            }
            dap_.configurationDone();
        } else if (eventName == "stopped") {
            const std::int64_t tid = body.value("threadId", static_cast<std::int64_t>(0));
            {
                std::lock_guard<std::mutex> lock(dapEventsMutex_);
                debugPaused_ = true;
                activeThreadId_ = tid;
            }
            refreshDebugStoppedState(tid);
        } else if (eventName == "continued") {
            std::lock_guard<std::mutex> lock(dapEventsMutex_);
            debugPaused_ = false;
            pausedFile_.clear();
            pausedLine_ = 0;
        } else if (eventName == "terminated" || eventName == "exited") {
            std::lock_guard<std::mutex> lock(dapEventsMutex_);
            debugPaused_ = false;
            pausedFile_.clear();
            pausedLine_ = 0;
            pendingDebugJump_.active = false;
            debugThreads_.clear();
            debugFrames_.clear();
            debugScopes_.clear();
            debugVariables_.clear();
            pendingDapStatus_ = "Debug session ended";
        }
    });

    acp_.setMessageCallback([this](const nlohmann::json& msg) {
        if (msg.contains("id") && msg["id"].is_number_integer()) {
            const int id = msg["id"].get<int>();
            if (id == 1 && msg.contains("result")) {
                std::string cwdCopy;
                {
                    std::lock_guard<std::mutex> lock(aiChatMutex_);
                    cwdCopy = acpWorkspaceCwd_;
                }
                // Initialize succeeded -> create tracked multi-turn session
                acp_.sendNdjson({
                    {"jsonrpc", "2.0"},
                    {"id", 2},
                    {"method", "session/new"},
                    {"params", {
                        {"cwd", cwdCopy.empty() ? std::string(".") : cwdCopy},
                        {"mcpServers", nlohmann::json::array()},
                    }},
                });
            } else if (id == 2 && msg.contains("result") && msg["result"].is_object()) {
                std::lock_guard<std::mutex> lock(aiChatMutex_);
                acpSessionId_ = msg["result"].value("sessionId", std::string{});
                const std::string line = "[zd-ai] Connected (ACP v1 session " + acpSessionId_ + ")";
                aiChatHistory_.push_back({false, line});
                pendingAcpEvents_.push_back({AcpUiEvent::Kind::Info, "", line, ""});
            } else if (id >= 3) {
                std::lock_guard<std::mutex> lock(aiChatMutex_);
                aiWaitingReply_ = false;
                aiStreamingBubbleOpen_ = false;
                if (msg.contains("error") && msg["error"].is_object()) {
                    const std::string line = "[zd-ai error] " + msg["error"].value("message", std::string{"request failed"});
                    aiChatHistory_.push_back({false, line});
                    pendingAcpEvents_.push_back({AcpUiEvent::Kind::Error, "", line, ""});
                } else {
                    pendingAcpEvents_.push_back({AcpUiEvent::Kind::TurnDone, "", "", ""});
                }
            }
            return;
        }
        // Incoming server-to-client permission request from zd-ai (approval gate)
        if (msg.value("method", std::string{}) == "session/request_permission" &&
            msg.contains("id") && msg.contains("params") && msg["params"].is_object()) {
            const auto& params = msg["params"];
            AcpPermissionCard card;
            card.rpcId = msg["id"];
            if (params.contains("toolCall") && params["toolCall"].is_object()) {
                card.title = params["toolCall"].value("title", std::string{"Tool action requires approval"});
            } else {
                card.title = "Tool action requires approval";
            }
            if (params.contains("options") && params["options"].is_array()) {
                for (const auto& opt : params["options"]) {
                    if (!opt.is_object()) continue;
                    const std::string kind = opt.value("kind", std::string{});
                    const std::string oid = opt.value("optionId", std::string{});
                    if (kind == "allow_once" && !oid.empty()) card.allowOptionId = oid;
                    else if (kind == "reject_once" && !oid.empty()) card.denyOptionId = oid;
                }
            }
            std::lock_guard<std::mutex> lock(aiChatMutex_);
            pendingAcpPermissions_.push_back(std::move(card));
            return;
        }
        if (msg.value("method", std::string{}) == "session/update" &&
            msg.contains("params") && msg["params"].is_object()) {
            const auto& params = msg["params"];
            if (params.contains("update") && params["update"].is_object()) {
                const auto& upd = params["update"];
                const std::string kind = upd.value("sessionUpdate", std::string{});
                if (kind == "tool_call") {
                    const std::string title = upd.value("title", std::string{"tool"});
                    std::string targetPath;
                    if (title.rfind("write_file ", 0) == 0) {
                        const auto jsonStart = title.find('{');
                        if (jsonStart != std::string::npos) {
                            auto parsed = nlohmann::json::parse(title.substr(jsonStart), nullptr, false);
                            if (parsed.is_object()) {
                                targetPath = parsed.value("path", std::string{});
                            }
                        }
                    }
                    std::lock_guard<std::mutex> lock(aiChatMutex_);
                    aiStreamingBubbleOpen_ = false;
                    aiChatHistory_.push_back({false, "[TOOL] " + title});
                    pendingAcpEvents_.push_back({AcpUiEvent::Kind::ToolCall, title, "", targetPath});
                } else if (kind == "agent_message_chunk" &&
                           upd.contains("content") && upd["content"].is_object()) {
                    const std::string text = upd["content"].value("text", std::string{});
                    if (!text.empty()) {
                        std::lock_guard<std::mutex> lock(aiChatMutex_);
                        if (aiStreamingBubbleOpen_ && !aiChatHistory_.empty() && !aiChatHistory_.back().isUser) {
                            aiChatHistory_.back().text += text;
                        } else {
                            aiChatHistory_.push_back({false, text});
                            aiStreamingBubbleOpen_ = true;
                        }
                        pendingAcpEvents_.push_back({AcpUiEvent::Kind::StreamChunk, "", text, ""});
                    }
                }
            }
        }
    });
}

void IdeShell::setWorkspaceRoot(const std::filesystem::path& root) {
    workspaceRoot_ = root;
    {
        std::lock_guard<std::mutex> lock(aiChatMutex_);
        acpWorkspaceCwd_ = root.string();
    }
    workbench_.projectRoot = root.string();
    if (workbench_.fileExplorer) {
        workbench_.fileExplorer->projectRoot = root.string();
        workbench_.fileExplorer->fileTree.refreshFileTree();
    }
    preservation_.setHistoryRoot(root / ".zerodeaths" / "history");
    vcs_.setRepositoryRoot(root);
    refreshVcs();
    refreshWorkspaceFileCache();
    detectedBuildSystems_ = zd::build::detectProjectBuildSystems(root);
    docsetIndex_ = zd::extras::ExtrasToolkit::scanDashDocsets(root / ".zerodeaths" / "docsets");

    if (cmake_.discover(root)) {
        statusMessage_ = "CMake ready: " + root.filename().string();
        if (auto cdb = cmake_.compilationDatabase()) {
            std::string msg;
            zd::lsp::ensureClangdConfig(root, cdb->parent_path(), msg);
        }
    } else {
        statusMessage_ = "Workspace: " + root.filename().string();
    }
    loadState();
    pulse_.loadJournal(root / ".zerodeaths" / "events.jsonl");
    extManager_.scanExtensionsDir(root / "extensions");
    extManager_.scanExtensionsDir(root / ".zerodeaths" / "extensions");
    snippetManager_.registerWithIde(extManager_, &pulse_);
    snippetManager_.loadFromFile(root / ".zerodeaths" / "snippets.json", &pulse_);
    taskRunner_.registerWithIde(extManager_, &pulse_);
    taskRunner_.loadFromFile(root / ".zerodeaths" / "tasks.json", &pulse_);
    bookmarkManager_.registerWithIde(extManager_, &pulse_);
    bookmarkManager_.loadFromFile(root / ".zerodeaths" / "bookmarks.json", &pulse_);
    todoScanner_.registerWithIde(extManager_, &pulse_);
    themeStudio_.registerWithIde(extManager_, &pulse_);
    if (themeStudio_.loadFromFile(root / ".zerodeaths" / "theme.json", &pulse_)) {
        applyThemeToImGui(themeStudio_.active());
    }
    keybindManager_.registerWithIde(extManager_, &pulse_);
    keybindManager_.loadFromFile(root / ".zerodeaths" / "keybinds.json", &pulse_);
    includeManager_.registerWithIde(extManager_, &pulse_);
    envProfiles_.registerWithIde(extManager_, &pulse_);
    envProfiles_.loadFromFile(root / ".zerodeaths" / "env_profiles.json", &pulse_);
    licenseChecker_.registerWithIde(extManager_, &pulse_);
    hexViewer_.registerWithIde(extManager_, &pulse_);
    scratchpad_.registerWithIde(extManager_, &pulse_);
    scratchpad_.loadFromFile(root / ".zerodeaths" / "scratchpad.json", &pulse_);
    breadcrumbsExt_.registerWithIde(extManager_, &pulse_);
    regexLab_.registerWithIde(extManager_, &pulse_);
    layoutPresets_.registerWithIde(extManager_, &pulse_);
    layoutPresets_.loadFromFile(root / ".zerodeaths" / "layouts.json", &pulse_);
    fileTimeline_.registerWithIde(extManager_, &pulse_);
    packageBridge_.registerWithIde(extManager_, &pulse_);
    pkgReport_ = packageBridge_.discover(root, opCoordinator_, &pulse_);
    testAdapters_.registerWithIde(extManager_, &pulse_);
    compilerExplorer_.registerWithIde(extManager_, &pulse_);
    crashDumpAnalyzer_.registerWithIde(extManager_, &pulse_);
    docGenerator_.registerWithIde(extManager_, &pulse_);
    telemetryStrip_.registerWithIde(extManager_, &pulse_);
    binarySizeAnalyzer_.registerWithIde(extManager_, &pulse_);
    formatStudio_.registerWithIde(extManager_, &pulse_);
    cmakeGraph_.registerWithIde(extManager_, &pulse_);
    clipboardRing_.registerWithIde(extManager_, &pulse_);
    healthAudit_.registerWithIde(extManager_, &pulse_);
    docsBrowser_.registerWithIde(extManager_, &pulse_);
    docsBrowser_.indexWorkspaceDocs(root, opCoordinator_, &pulse_);
    actionsStudio_.registerWithIde(extManager_, &pulse_);
    aiChatSuite_.registerWithIde(extManager_, &pulse_);
    languagePack_.registerWithIde(extManager_, &pulse_);
    zd::updater::AutoUpdater::cleanupOldTempFiles();
    if (!workspaceRoot_.empty()) loadWorkspaceAiHistory();
    prStudio_.registerWithIde(extManager_, &pulse_);
    issuesTracker_.registerWithIde(extManager_, &pulse_);
    symbolInspector_.registerWithIde(extManager_, &pulse_);
    benchTracker_.registerWithIde(extManager_, &pulse_);
    benchTracker_.loadFromFile(root / ".zerodeaths" / "bench_history.json", &pulse_);
    restClient_.registerWithIde(extManager_, &pulse_);
    restClient_.loadFromFile(root / ".zerodeaths" / "rest_collection.json", &pulse_);
    codeMinimap_.registerWithIde(extManager_, &pulse_);
    gitHeatmap_.registerWithIde(extManager_, &pulse_);
    depMatrix_.registerWithIde(extManager_, &pulse_);
    logViewer_.registerWithIde(extManager_, &pulse_);
    workspaceHud_.registerWithIde(extManager_, &pulse_);
    discoveredWasmPlugins_ = zd::extensions::WasmExtensionHost::discoverPlugins(root / "plugins");
    {
        auto extraWasm = zd::extensions::WasmExtensionHost::discoverPlugins(root / ".zerodeaths" / "plugins");
        discoveredWasmPlugins_.insert(discoveredWasmPlugins_.end(), extraWasm.begin(), extraWasm.end());
    }
    discoveredLuaPlugins_ = zd::ext::LuaPluginHost::discoverScripts(root / "plugins");
    {
        auto extraLua = zd::ext::LuaPluginHost::discoverScripts(root / ".zerodeaths" / "plugins");
        discoveredLuaPlugins_.insert(discoveredLuaPlugins_.end(), extraLua.begin(), extraLua.end());
    }
    toolchainInv_.scan();
    if (const auto* gh = toolchainInv_.findTool("gh"); gh && gh->found) {
        cachedGhExe_ = gh->path.string();
    } else {
        cachedGhExe_.clear();
    }
    lastPlan_ = extManager_.analyzeConflicts(toolchainInv_, findZdResolveSidecar());
    {
        zd::events::PulseEvent ev;
        ev.source = "ide.workspace";
        ev.category = zd::events::EventCategory::Activity;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "WORKSPACE_OPENED";
        ev.title = "Opened workspace " + root.filename().string();
        ev.message = root.string();
        ev.workspace = root.filename().string();
        ev.dedupKey = "ws.open." + root.filename().string();
        pulse_.publish(std::move(ev));
    }
    plugins_.emitHook({"onProjectOpen", root.string()});
}

void IdeShell::saveState() const {
    if (workspaceRoot_.empty()) return;
    zd::core::IdeWorkspaceState st;
    st.sidebarOpen = sidebarOpen_;
    st.bottomOpen = bottomOpen_;
    st.sidebarWidth = sidebarW_;
    st.bottomHeight = bottomH_;
    st.activeSidebar = static_cast<int>(activeSidebar_);
    st.activeBottom = static_cast<int>(activeBottom_);
    const auto& presets = cmake_.presets();
    if (!presets.empty() && selectedPresetIndex_ >= 0 &&
        selectedPresetIndex_ < static_cast<int>(presets.size())) {
        st.activePreset = presets[selectedPresetIndex_].profile.configurePreset;
    }
    const auto targets = cmake_.targets();
    if (!targets.empty() && selectedTargetIndex_ >= 0 &&
        selectedTargetIndex_ < static_cast<int>(targets.size())) {
        st.selectedTargetId = targets[selectedTargetIndex_].id;
    }
    st.preferLocalAi = preferLocal_;
    st.debugStopOnEntry = debugStopOnEntry_;
    st.formatOnSave = formatOnSave_;
    st.showToasts = showToasts_;
    st.aiModelOverride = aiModelOverrideBuf_;
    st.breakpoints = breakpoints_;
    {
        std::lock_guard<std::mutex> lock(dapEventsMutex_);
        st.watchExpressions = watchExpressions_;
    }
    st.modelRouterJson = aiRouter_.toJson();
    zd::core::IdeWorkspaceState::saveToFile(workspaceRoot_ / ".zerodeaths" / "state.json", st);
    pulse_.saveJournal(workspaceRoot_ / ".zerodeaths" / "events.jsonl");
}

void IdeShell::loadState() {
    if (workspaceRoot_.empty()) return;
    zd::core::IdeWorkspaceState st;
    if (!zd::core::IdeWorkspaceState::loadFromFile(workspaceRoot_ / ".zerodeaths" / "state.json", st)) {
        return;
    }
    sidebarOpen_ = st.sidebarOpen;
    bottomOpen_ = st.bottomOpen;
    sidebarW_ = std::clamp(st.sidebarWidth, kMinSidebarW, kMaxSidebarW);
    bottomH_ = std::clamp(st.bottomHeight, kMinBottomH, kMaxBottomH);
    if (st.activeSidebar >= 0 && st.activeSidebar <= static_cast<int>(SidebarView::Extensions)) {
        activeSidebar_ = static_cast<SidebarView>(st.activeSidebar);
    }
    if (st.activeBottom >= 0 && st.activeBottom <= static_cast<int>(BottomTab::Notifications)) {
        activeBottom_ = static_cast<BottomTab>(st.activeBottom);
    }
    if (!st.activePreset.empty()) {
        const auto& presets = cmake_.presets();
        for (int i = 0; i < static_cast<int>(presets.size()); ++i) {
            if (presets[i].profile.configurePreset == st.activePreset) {
                selectedPresetIndex_ = i;
                cmake_.setActivePreset(st.activePreset);
                break;
            }
        }
    }
    if (!st.selectedTargetId.empty()) {
        const auto targets = cmake_.targets();
        for (int i = 0; i < static_cast<int>(targets.size()); ++i) {
            if (targets[i].id == st.selectedTargetId) {
                selectedTargetIndex_ = i;
                break;
            }
        }
    }
    preferLocal_ = st.preferLocalAi;
    debugStopOnEntry_ = st.debugStopOnEntry;
    formatOnSave_ = st.formatOnSave;
    showToasts_ = st.showToasts;
    std::strncpy(aiModelOverrideBuf_, st.aiModelOverride.c_str(), sizeof(aiModelOverrideBuf_) - 1);
    aiModelOverrideBuf_[sizeof(aiModelOverrideBuf_) - 1] = '\0';
    breakpoints_ = st.breakpoints;
    {
        std::lock_guard<std::mutex> lock(dapEventsMutex_);
        watchExpressions_ = st.watchExpressions;
        watchResults_.clear();
        for (const auto& expr : watchExpressions_) {
            watchResults_.push_back({expr, "<not running>", "", false});
        }
    }
    if (!st.modelRouterJson.empty()) {
        aiRouter_.loadJson(st.modelRouterJson);
    }
}

void IdeShell::refreshToolchain() {
    toolchain_ = zd::lsp::discoverToolchain();
    cachedGitExe_ = toolchain_.git.found ? toolchain_.git.path.string() : std::string{};
    if (auto irExe = zd::lsp::findExecutable("ir")) {
        cachedIrExe_ = irExe->string();
    } else {
        cachedIrExe_.clear();
    }
    cmake_.setToolExecutables(
        toolchain_.cmake.found ? toolchain_.cmake.path.string() : "cmake",
        toolchain_.ctest.found ? toolchain_.ctest.path.string() : "ctest");
    vcs_.setTools(
        toolchain_.jj.found ? toolchain_.jj.path.string() : "jj",
        toolchain_.git.found ? toolchain_.git.path.string() : "git",
        toolchain_.jj.found,
        toolchain_.git.found);
    if (toolchain_.astGrep.found) {
        astGrep_.setExecutable(toolchain_.astGrep.path);
    }
}

void IdeShell::refreshVcs() {
    if (pendingVcsRefresh_.has_value()) {
        vcsRefreshRequested_ = true;
        return;
    }
    // Capture copy of WorkspaceManager (value copy is thread-safe — only root & tool paths).
    zd::vcs::WorkspaceManager vcsCopy = vcs_;
    pendingVcsRefresh_ = std::async(std::launch::async, [vcsCopy]() mutable {
        VcsSnapshot snap;
        snap.workspaces = vcsCopy.listWorkspaces();
        snap.status = vcsCopy.readStatus();
        snap.log = vcsCopy.readLog(30);
        snap.graphLog = vcsCopy.readGraphLog(40);
        snap.branches = vcsCopy.listBranches();
        snap.opLog = vcsCopy.readOpLog(20);
        return snap;
    });
}

void IdeShell::refreshWorkspaceFileCache() {
    workspaceFileCache_.clear();
    explorerTreeDirty_ = true;
    if (workspaceRoot_.empty()) return;
    std::vector<std::filesystem::path> raw;
    std::error_code ec;
    auto it = std::filesystem::recursive_directory_iterator(
        workspaceRoot_, std::filesystem::directory_options::skip_permission_denied, ec);
    const auto end = std::filesystem::recursive_directory_iterator();
    for (; it != end && !ec && raw.size() < 2000; it.increment(ec)) {
        const auto name = it->path().filename().string();
        if (it->is_directory(ec)) {
            if (name == ".git" || name == ".jj" || name == "build" || name == "target" ||
                name == "node_modules" || name == ".zerodeaths" || name == "vcpkg_installed") {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (it->is_regular_file(ec)) {
            raw.push_back(it->path());
        }
    }
    std::sort(raw.begin(), raw.end());
    workspaceFileCache_.reserve(raw.size());
    for (auto& fp : raw) {
        CachedWorkspaceFile cf;
        cf.fileName = fp.filename().string();
        cf.relPath = workspaceRoot_.empty()
                         ? cf.fileName
                         : std::filesystem::relative(fp, workspaceRoot_, ec).generic_string();
        cf.relPathLower = cf.relPath;
        std::transform(cf.relPathLower.begin(), cf.relPathLower.end(), cf.relPathLower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        cf.fastKey = fastPathKey(fp.string());
        const auto [tag, col] = classifyFileTag(fp);
        cf.tag = tag;
        cf.tagColor = col;
        cf.fullPath = std::move(fp);
        workspaceFileCache_.push_back(std::move(cf));
    }
}

void IdeShell::rebuildExplorerTree(const std::string& filterLower) {
    explorerTreeRoot_ = ExplorerTreeNode{};
    explorerTreeRoot_.name = workspaceRoot_.filename().string();
    explorerTreeRoot_.fullPath = workspaceRoot_;
    explorerTreeRoot_.isDir = true;

    for (const auto& cf : workspaceFileCache_) {
        if (!filterLower.empty() && cf.relPathLower.find(filterLower) == std::string::npos) {
            continue;
        }
        ExplorerTreeNode* cur = &explorerTreeRoot_;
        std::filesystem::path acc = workspaceRoot_;
        const std::size_t lastSlash = cf.relPath.rfind('/');
        if (lastSlash != std::string::npos) {
            std::size_t pos = 0;
            while (pos < lastSlash) {
                const std::size_t next = cf.relPath.find('/', pos);
                const std::size_t len = (next == std::string::npos || next > lastSlash) ? (lastSlash - pos) : (next - pos);
                if (len > 0) {
                    const std::string part = cf.relPath.substr(pos, len);
                    if (part != ".") {
                        acc /= part;
                        auto& child = cur->dirs[part];
                        if (child.name.empty()) {
                            child.name = part;
                            child.relPath = cf.relPath.substr(0, pos + len);
                            child.fullPath = acc;
                            child.isDir = true;
                        }
                        cur = &child;
                    }
                }
                if (next == std::string::npos) break;
                pos = next + 1;
            }
        }
        ExplorerTreeNode fn;
        fn.name = cf.fileName;
        fn.fullPath = cf.fullPath;
        fn.relPath = cf.relPath;
        fn.fastKey = cf.fastKey;
        fn.tag = cf.tag;
        fn.tagColor = cf.tagColor;
        fn.isDir = false;
        cur->files.push_back(std::move(fn));
    }
    explorerLastFilter_ = filterLower;
    explorerTreeDirty_ = false;
}

void IdeShell::pollBackgroundState() {
    // Poll async VCS refresh without blocking the UI thread
    if (pendingVcsRefresh_.has_value() &&
        pendingVcsRefresh_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        VcsSnapshot snap = pendingVcsRefresh_->get();
        pendingVcsRefresh_.reset();
        workspaces_ = std::move(snap.workspaces);
        vcsStatus_ = std::move(snap.status);
        vcsLog_ = std::move(snap.log);
        vcsGraphLog_ = std::move(snap.graphLog);
        vcsBranches_ = std::move(snap.branches);
        vcsOpLog_ = std::move(snap.opLog);
        vcsStatusBadgeMap_.clear();
        for (const auto& st : vcsStatus_) {
            vcsStatusBadgeMap_[st.path] = st.code;
        }
        if (vcsRefreshRequested_) {
            vcsRefreshRequested_ = false;
            refreshVcs();
        }
    }

    // Poll async TODO scan results without blocking the UI thread
    if (pendingTodoScan_.has_value() &&
        pendingTodoScan_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        todoItems_ = pendingTodoScan_->get();
        pendingTodoScan_.reset();
        const auto sum = zd::extensions::TodoScanner::summarize(todoItems_);
        pushToast("TODO scan: " + std::to_string(sum.total) + " marker(s) found",
                  (sum.fixmeCount + sum.bugCount > 0) ? ToastKind::Warning : ToastKind::Success);
    }

    if (pendingIncludeScan_.has_value() &&
        pendingIncludeScan_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        includeReport_ = pendingIncludeScan_->get();
        pendingIncludeScan_.reset();
        pushToast("Include scan: " + std::to_string(includeReport_.missingGuards) + " missing guard, " +
                      std::to_string(includeReport_.cyclesFound) + " cycle(s)",
                  (includeReport_.missingGuards > 0 || includeReport_.cyclesFound > 0)
                      ? ToastKind::Warning : ToastKind::Success);
    }

    if (pendingLicenseScan_.has_value() &&
        pendingLicenseScan_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        licenseReport_ = pendingLicenseScan_->get();
        pendingLicenseScan_.reset();
        pushToast("SPDX scan: " + std::to_string(licenseReport_.compliant) + "/" +
                      std::to_string(licenseReport_.filesScanned) + " compliant",
                  (licenseReport_.missing > 0 || licenseReport_.nonPermissive > 0)
                      ? ToastKind::Warning : ToastKind::Success);
    }

    if (pendingTimeline_.has_value() &&
        pendingTimeline_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        timelineEntries_ = pendingTimeline_->get();
        pendingTimeline_.reset();
    }

    if (pendingTestDiscovery_.has_value() &&
        pendingTestDiscovery_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        discoveredTests_ = pendingTestDiscovery_->get();
        pendingTestDiscovery_.reset();
        pushToast("Discovered " + std::to_string(discoveredTests_.size()) + " test case(s)", ToastKind::Success);
    }

    if (pendingActionRuns_.has_value() &&
        pendingActionRuns_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto res = pendingActionRuns_->get();
        pendingActionRuns_.reset();
        actionRunsLoaded_ = true;
        if (res.ok) {
            actionRunsError_.clear();
            // Preserve loaded jobs for runs that still exist with same status
            std::unordered_map<std::int64_t, zd::extensions::WorkflowRun> prev;
            for (auto& oldRun : actionRuns_) {
                if (oldRun.jobsLoaded) prev[oldRun.databaseId] = std::move(oldRun);
            }
            actionRuns_ = std::move(res.runs);
            for (auto& r : actionRuns_) {
                auto it = prev.find(r.databaseId);
                if (it != prev.end() && it->second.status == r.status && it->second.conclusion == r.conclusion) {
                    r.jobs = std::move(it->second.jobs);
                    r.jobsLoaded = true;
                }
            }
            if (selectedActionRunId_ == 0 && !actionRuns_.empty()) {
                selectedActionRunId_ = actionRuns_.front().databaseId;
                startAsyncActionsJobs(selectedActionRunId_);
            } else if (selectedActionRunId_ != 0) {
                for (const auto& r : actionRuns_) {
                    if (r.databaseId == selectedActionRunId_ && !r.jobsLoaded) {
                        startAsyncActionsJobs(selectedActionRunId_);
                        break;
                    }
                }
            }
        } else {
            actionRunsError_ = res.error;
        }
    }

    if (pendingActionJobs_.has_value() &&
        pendingActionJobs_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto res = pendingActionJobs_->get();
        pendingActionJobs_.reset();
        if (res.ok) {
            for (auto& r : actionRuns_) {
                if (r.databaseId == res.runId) {
                    r.jobs = std::move(res.jobs);
                    r.jobsLoaded = true;
                    if (!res.status.empty()) r.status = res.status;
                    if (!res.conclusion.empty()) r.conclusion = res.conclusion;
                    if (!res.url.empty()) r.url = res.url;
                    break;
                }
            }
        } else {
            pushToast("Failed to load run jobs: " + res.error, ToastKind::Warning);
        }
    }

    if (pendingActionOp_.has_value() &&
        pendingActionOp_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto res = pendingActionOp_->get();
        pendingActionOp_.reset();
        pushToast(res.message, res.ok ? ToastKind::Success : ToastKind::Error);
        if (res.action == "install_gh") {
            toolchainInv_.scan();
            if (const auto* gh = toolchainInv_.findTool("gh"); gh && gh->found) {
                cachedGhExe_ = gh->path.string();
                actionRunsError_.clear();
                startAsyncActionsRefresh();
            } else {
                cachedGhExe_.clear();
            }
        } else if (res.ok) {
            startAsyncActionsRefresh();
            if (res.runId != 0) startAsyncActionsJobs(res.runId);
        }
    }

    if (pendingPrList_.has_value() && pendingPrList_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto res = pendingPrList_->get();
        pendingPrList_.reset();
        if (res.ok) { prItems_ = std::move(res.items); prError_.clear(); }
        else { prError_ = res.error; }
    }
    if (pendingPrOp_.has_value() && pendingPrOp_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto res = pendingPrOp_->get();
        pendingPrOp_.reset();
        if (res.action == "diff" && res.ok) {
            prDiffPreview_ = res.message;
        } else {
            pushToast(res.message, res.ok ? ToastKind::Success : ToastKind::Error);
            if (res.ok && res.action != "diff" && !cachedGhExe_.empty()) {
                const auto root = workspaceRoot_;
                const std::string gh = cachedGhExe_;
                static const char* kSt[] = {"open", "closed", "merged", "all"};
                const std::string st = kSt[std::clamp(prStateIdx_, 0, 3)];
                pendingPrList_ = std::async(std::launch::async, [this, root, gh, st]() {
                    return prStudio_.listPrs(root, gh, st, opCoordinator_, &pulse_, 25);
                });
            }
        }
    }
    if (pendingIssueList_.has_value() && pendingIssueList_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto res = pendingIssueList_->get();
        pendingIssueList_.reset();
        if (res.ok) { issueItems_ = std::move(res.items); issueError_.clear(); }
        else { issueError_ = res.error; }
    }
    if (pendingIssueOp_.has_value() && pendingIssueOp_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto res = pendingIssueOp_->get();
        pendingIssueOp_.reset();
        pushToast(res.message, res.ok ? ToastKind::Success : ToastKind::Error);
        if (res.ok && !cachedGhExe_.empty()) {
            const auto root = workspaceRoot_;
            const std::string gh = cachedGhExe_;
            static const char* kSt[] = {"open", "closed", "all"};
            const std::string st = kSt[std::clamp(issueStateIdx_, 0, 2)];
            const std::string lbl = issueLabelFilterBuf_;
            pendingIssueList_ = std::async(std::launch::async, [this, root, gh, st, lbl]() {
                return issuesTracker_.listIssues(root, gh, st, lbl, opCoordinator_, &pulse_, 30);
            });
        }
    }
    if (pendingRestResp_.has_value() && pendingRestResp_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        restLastResp_ = pendingRestResp_->get();
        pendingRestResp_.reset();
        pushToast(restLastResp_.ok
            ? ("HTTP " + std::to_string(restLastResp_.statusCode) + " (" + std::to_string(static_cast<int>(restLastResp_.elapsedMs)) + " ms)")
            : ("HTTP error: " + restLastResp_.error),
            restLastResp_.ok ? ToastKind::Success : ToastKind::Warning);
    }
    if (pendingHeatmap_.has_value() && pendingHeatmap_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        heatmapReport_ = pendingHeatmap_->get();
        pendingHeatmap_.reset();
    }
    if (pendingDepMatrix_.has_value() && pendingDepMatrix_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        depMatrixReport_ = pendingDepMatrix_->get();
        pendingDepMatrix_.reset();
    }
    if (pendingHudScan_.has_value() && pendingHudScan_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        hudReport_ = pendingHudScan_->get();
        pendingHudScan_.reset();
    }
    // Process thread-safe jump and status updates from DAP stopped/exited events
    PendingJump jump;
    std::string dapStatus;
    {
        std::lock_guard<std::mutex> lock(dapEventsMutex_);
        if (pendingDebugJump_.active) {
            jump = pendingDebugJump_;
            pendingDebugJump_.active = false;
        }
        if (!pendingDapStatus_.empty()) {
            dapStatus = std::move(pendingDapStatus_);
            pendingDapStatus_.clear();
        }
    }
    if (!dapStatus.empty()) {
        statusMessage_ = dapStatus;
        pushToast(dapStatus, ToastKind::Info);
    }
    if (jump.active && !jump.file.empty() && jump.line > 0) {
        openFileAtLocation(jump.file, jump.line, jump.column);
    }

    // One-time silent launch check for updates
    if (!startupUpdateChecked_) {
        startupUpdateChecked_ = true;
        startAsyncUpdateCheck(false);
    }

    if (pendingLicOp_.has_value() &&
        pendingLicOp_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto lres = pendingLicOp_->get();
        pendingLicOp_.reset();
        licFeedbackOk_ = lres.ok;
        licFeedbackMsg_ = lres.message;
        pushToast(lres.message, lres.ok ? ToastKind::Success : ToastKind::Warning);
        if (lres.ok) {
            std::snprintf(licKeyBuf_, sizeof(licKeyBuf_), "%s", lres.state.licenseKey.c_str());
            std::snprintf(licUserBuf_, sizeof(licUserBuf_), "%s", lres.state.username.c_str());
            licPassBuf_[0] = '\0';
        }
    }

    if (pendingUpdateCheck_.has_value() &&
        pendingUpdateCheck_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        updateInfo_ = pendingUpdateCheck_->get();
        pendingUpdateCheck_.reset();
        if (updateInfo_.updateAvailable) {
            showUpdaterModal_ = true;
            pushToast("Update available: v" + updateInfo_.latestVersion, ToastKind::Info);
        }
    }

    if (pendingUpdateDownload_.has_value() &&
        pendingUpdateDownload_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const bool ok = pendingUpdateDownload_->get();
        pendingUpdateDownload_.reset();
        if (ok) {
            pushToast("Update downloaded! Ready to install.", ToastKind::Success);
        } else {
            pushToast("Update download failed: " + updateDownload_.error, ToastKind::Error);
        }
    }

    if (pendingModelProbe_.has_value() &&
        pendingModelProbe_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto mres = pendingModelProbe_->get();
        pendingModelProbe_.reset();
        if (mres.ok) {
            aiLiveModels_[mres.providerId] = mres.models;
            aiVaultStatus_[mres.providerId] = "OK (" + std::to_string(mres.models.size()) + " live model(s))";
            if (!mres.models.empty() && aiSelectedProviderId_ == mres.providerId) {
                aiSelectedModel_ = mres.models.front();
            }
            pushToast("Queried " + std::to_string(mres.models.size()) + " live model(s) from " + mres.providerId,
                      ToastKind::Success);
        } else {
            aiVaultStatus_[mres.providerId] = "Failed: " + mres.error;
            pushToast("Connection test failed (" + mres.providerId + "): " + mres.error, ToastKind::Error);
        }
    }

    // Drain live ACP events into bubbly activeChatDoc_ and trigger Auto-Save on AI edits
    {
        std::vector<AcpUiEvent> drained;
        {
            std::lock_guard<std::mutex> lock(aiChatMutex_);
            if (!pendingAcpEvents_.empty()) {
                drained.swap(pendingAcpEvents_);
            }
        }
        bool saveChat = false;
        bool autoSaveTriggered = false;
        for (const auto& ev : drained) {
            auto ensureAssistantMsg = [&]() -> zd::ai::ChatBubbleMessage& {
                if (activeChatDoc_.messages.empty() || activeChatDoc_.messages.back().isUser) {
                    zd::ai::ChatBubbleMessage amsg;
                    amsg.isUser = false;
                    amsg.agentId = zd::extensions::AiChatSuite::kExtensionId;
                    amsg.modelName = aiSelectedModel_.empty() ? "zd-ai" : aiSelectedModel_;
                    activeChatDoc_.messages.push_back(std::move(amsg));
                }
                return activeChatDoc_.messages.back();
            };
            switch (ev.kind) {
            case AcpUiEvent::Kind::Info:
            case AcpUiEvent::Kind::Error: {
                auto& m = ensureAssistantMsg();
                if (!m.text.empty()) m.text += "\n";
                m.text += ev.text;
                saveChat = true;
                break;
            }
            case AcpUiEvent::Kind::ToolCall: {
                auto& m = ensureAssistantMsg();
                zd::ai::ChatToolBubble tb;
                if (ev.title.rfind("write_file", 0) == 0) {
                    tb.kind = "write";
                    tb.targetPath = ev.targetPath;
                    if (!tb.targetPath.empty()) {
                        std::filesystem::path full = tb.targetPath;
                        if (full.is_relative() && !workspaceRoot_.empty()) full = (workspaceRoot_ / full).lexically_normal();
                        tb.beforeText = readFileText(full);
                    }
                    if (aiAutoSave_) {
                        autoSaveTriggered = true;
                    }
                } else if (ev.title.rfind("run_shell", 0) == 0) {
                    tb.kind = "command";
                } else {
                    tb.kind = "tool";
                }
                tb.title = ev.title.size() > 96 ? ev.title.substr(0, 93) + "..." : ev.title;
                tb.detail = ev.title;
                tb.expanded = false;
                m.tools.push_back(std::move(tb));
                saveChat = true;
                break;
            }
            case AcpUiEvent::Kind::StreamChunk: {
                auto& m = ensureAssistantMsg();
                m.text += ev.text;
                break;
            }
            case AcpUiEvent::Kind::TurnDone: {
                // Capture final afterText for any write tool bubbles that just ran
                if (!activeChatDoc_.messages.empty() && !activeChatDoc_.messages.back().isUser) {
                    for (auto& tb : activeChatDoc_.messages.back().tools) {
                        if (tb.kind == "write" && !tb.targetPath.empty() && tb.afterText.empty()) {
                            std::filesystem::path full = tb.targetPath;
                            if (full.is_relative() && !workspaceRoot_.empty()) full = (workspaceRoot_ / full).lexically_normal();
                            tb.afterText = readFileText(full);
                        }
                    }
                }
                saveChat = true;
                if (aiAutoSave_ && !activeChatDoc_.messages.empty() && !activeChatDoc_.messages.back().isUser) {
                    for (const auto& tb : activeChatDoc_.messages.back().tools) {
                        if (tb.kind == "write") {
                            autoSaveTriggered = true;
                            break;
                        }
                    }
                }
                break;
            }
            }
        }
        if (autoSaveTriggered) {
            if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
                api->save();
            }
            explorerTreeDirty_ = true;
            if (workbench_.fileExplorer) {
                workbench_.fileExplorer->fileTree.refreshFileTree();
            }
            statusMessage_ = "AI edits auto-saved";
        }
        if (saveChat) saveActiveAiChat();
    }

    // Poll async HTTP response without blocking the frame
    if (pendingHttp_.has_value() &&
        pendingHttp_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto resp = pendingHttp_->get();
        pendingHttp_.reset();
        statusMessage_ = resp.ok ? ("AI HTTP " + std::to_string(resp.statusCode) + " OK")
                                 : ("AI request failed: " + resp.error);
        zd::ai::ChatBubbleMessage amsg;
        amsg.isUser = false;
        amsg.agentId = zd::extensions::AiChatSuite::kExtensionId;
        amsg.modelName = aiSelectedModel_;
        if (resp.ok && !resp.body.empty()) {
            const std::string full = zd::ai::AiHttpClient::extractResponseText(pendingHttpKind_, resp.body);
            zd::ai::AiHttpClient::splitReasoningAndAnswer(full, amsg.reasoning, amsg.text);
            lastHttpOutput_ = amsg.text;
            std::lock_guard<std::mutex> lock(aiChatMutex_);
            aiChatHistory_.push_back({false, lastHttpOutput_});
        } else {
            amsg.text = resp.body.empty() ? resp.error : resp.body;
            lastHttpOutput_ = amsg.text;
            std::lock_guard<std::mutex> lock(aiChatMutex_);
            aiChatHistory_.push_back({false, "[AI error] " + lastHttpOutput_});
        }
        activeChatDoc_.messages.push_back(std::move(amsg));
        saveActiveAiChat();
    }

    const auto cfgSid = cmake_.lastConfigureSessionId();
    if (cfgSid != 0 && cfgSid != lastHandledConfigureSid_) {
        const auto snap = sessions_.snapshot(cfgSid);
        if (snap.state == zd::process::SessionState::Exited) {
            lastHandledConfigureSid_ = cfgSid;
            if (snap.exitCode == 0 && !cmake_.activeBuildDir().empty()) {
                pulse_.resolveByCodePrefix("CMAKE_CONFIGURE_FAILED");
                std::string err;
                cmake_.loadFileApiReply(cmake_.activeBuildDir(), err);
                if (auto cdb = cmake_.compilationDatabase()) {
                    std::string msg;
                    zd::lsp::ensureClangdConfig(workspaceRoot_, cdb->parent_path(), msg);
                }
                statusMessage_ = "Configure OK — targets & .clangd refreshed";
                pushToast("CMake configure succeeded", ToastKind::Success);
            } else {
                statusMessage_ = "Configure failed (exit " + std::to_string(snap.exitCode) + ")";
                zd::events::PulseEvent rootEv;
                rootEv.source = "build.cmake";
                rootEv.category = zd::events::EventCategory::Problem;
                rootEv.severity = zd::events::EventSeverity::Error;
                rootEv.code = "CMAKE_CONFIGURE_FAILED";
                rootEv.title = statusMessage_;
                rootEv.message = "CMake configuration exited with code " + std::to_string(snap.exitCode);
                rootEv.workspace = workspaceRoot_.filename().string();
                rootEv.correlationId = "cfg-" + std::to_string(cfgSid);
                rootEv.actions = {"retry_configure", "inspect_toolchain"};
                rootEv.dedupKey = "cmake.configure.failed";
                const std::string rootId = pulse_.publish(std::move(rootEv));

                int linked = 0;
                for (const auto& line : snap.lines) {
                    if (linked >= 12) break;
                    if (line.find("CMake Error") != std::string::npos ||
                        line.find("Could not find") != std::string::npos) {
                        zd::events::PulseEvent ch;
                        ch.source = "build.cmake";
                        ch.category = zd::events::EventCategory::Problem;
                        ch.severity = zd::events::EventSeverity::Error;
                        ch.code = "CMAKE_ERROR_DETAIL";
                        ch.title = line;
                        ch.message = line;
                        ch.workspace = workspaceRoot_.filename().string();
                        ch.correlationId = "cfg-" + std::to_string(cfgSid);
                        ch.parentEventId = rootId;
                        pulse_.publish(std::move(ch));
                        ++linked;
                    }
                }
                pushToast(statusMessage_, ToastKind::Error);
                openBottomTab(BottomTab::Problems);
            }
            plugins_.emitHook({"onBuildComplete", "configure:" + std::to_string(snap.exitCode)});
        }
    }

    const auto bldSid = cmake_.lastBuildSessionId();
    if (bldSid != 0 && bldSid != lastHandledBuildSid_) {
        const auto snap = sessions_.snapshot(bldSid);
        if (snap.state == zd::process::SessionState::Exited) {
            lastHandledBuildSid_ = bldSid;
            if (snap.exitCode == 0) {
                pulse_.resolveByCodePrefix("BUILD_FAILED");
                statusMessage_ = "Build succeeded";
                pushToast("Build succeeded", ToastKind::Success);
                if (pendingRunAfterBuild_) {
                    pendingRunAfterBuild_ = false;
                    triggerRunSelectedTarget();
                }
            } else {
                pendingRunAfterBuild_ = false;
                statusMessage_ = "Build failed (exit " + std::to_string(snap.exitCode) + ")";
                const std::string activeParent = pulse_.activeIncidentId();
                zd::events::PulseEvent bldEv;
                bldEv.source = "build.ninja";
                bldEv.category = zd::events::EventCategory::Problem;
                bldEv.severity = zd::events::EventSeverity::Error;
                bldEv.code = "BUILD_FAILED";
                bldEv.title = statusMessage_;
                bldEv.message = "Build exited with code " + std::to_string(snap.exitCode);
                bldEv.workspace = workspaceRoot_.filename().string();
                bldEv.correlationId = "bld-" + std::to_string(bldSid);
                bldEv.parentEventId = activeParent;
                bldEv.dedupKey = "build.failed";
                const std::string bldEvId = pulse_.publish(std::move(bldEv));

                const std::string diagParent = activeParent.empty() ? bldEvId : activeParent;
                int linked = 0;
                for (const auto& d : cmake_.diagnostics()) {
                    if (linked >= 12) break;
                    if (d.severity != "error") continue;
                    zd::events::PulseEvent ch;
                    ch.source = "compiler";
                    ch.category = zd::events::EventCategory::Problem;
                    ch.severity = zd::events::EventSeverity::Error;
                    ch.code = d.code.empty() ? "COMPILER_ERROR" : d.code;
                    ch.title = d.message;
                    ch.message = d.message;
                    ch.resourceFile = d.file;
                    ch.resourceLine = d.line;
                    ch.workspace = workspaceRoot_.filename().string();
                    ch.correlationId = "bld-" + std::to_string(bldSid);
                    ch.parentEventId = diagParent;
                    ch.actions = {"open_source"};
                    pulse_.publish(std::move(ch));
                    ++linked;
                }
                pushToast(statusMessage_, ToastKind::Error);
                openBottomTab(BottomTab::Problems);
            }
            refreshVcs();
            plugins_.emitHook({"onBuildComplete", "build:" + std::to_string(snap.exitCode)});
        }
    }

    if (lastTestSid_ != 0 && lastTestSid_ != lastHandledTestSid_) {
        const auto snap = sessions_.snapshot(lastTestSid_);
        if (snap.state == zd::process::SessionState::Exited) {
            lastHandledTestSid_ = lastTestSid_;
            std::string combined;
            for (const auto& l : snap.lines) {
                combined += l;
                combined.push_back('\n');
            }
            ctestResults_ = zd::quality::QualityTools::parseCtestOutput(combined);
            auto san = zd::quality::QualityTools::parseSanitizerReports(combined);
            if (!san.empty()) {
                sanitizerReports_ = std::move(san);
            }
            int passedCount = 0;
            for (const auto& r : ctestResults_) {
                if (r.passed) ++passedCount;
            }
            if (!ctestResults_.empty()) {
                const bool allOk = (passedCount == static_cast<int>(ctestResults_.size()));
                const std::string msg = "CTest: " + std::to_string(passedCount) + "/" +
                                        std::to_string(ctestResults_.size()) + " passed";
                statusMessage_ = msg;
                pushToast(msg, allOk ? ToastKind::Success : ToastKind::Error);
                openBottomTab(BottomTab::Tests);
            } else {
                pushToast(snap.exitCode == 0 ? "CTest finished (OK)" : "CTest failed",
                          snap.exitCode == 0 ? ToastKind::Success : ToastKind::Error);
            }
        }
    }

    if (lastFormatSid_ != 0 && lastFormatSid_ != lastHandledFormatSid_) {
        const auto snap = sessions_.snapshot(lastFormatSid_);
        if (snap.state == zd::process::SessionState::Exited) {
            lastHandledFormatSid_ = lastFormatSid_;
            if (snap.exitCode == 0 && !pendingFormatFile_.empty()) {
                std::string formatted;
                for (std::size_t i = 0; i < snap.lines.size(); ++i) {
                    if (i > 0) formatted.push_back('\n');
                    formatted += snap.lines[i];
                }
                if (!formatted.empty()) {
                    const auto res = preservation_.atomicSave(pendingFormatFile_, formatted, "clang-format");
                    if (res.ok) {
                        statusMessage_ = "Formatted " + std::filesystem::path(pendingFormatFile_).filename().string();
                        pushToast(statusMessage_, ToastKind::Success);
                        if (workbench_.fileExplorer) {
                            const int savedRow = pendingFormatRow_;
                            const int savedCol = pendingFormatCol_;
                            workbench_.fileExplorer->loadFileContent(pendingFormatFile_, [this, savedRow, savedCol]() {
                                if (auto* api = workbench_.activeApi()) {
                                    api->requestCursorCenter(savedRow, savedCol);
                                }
                            });
                        }
                    } else {
                        statusMessage_ = "Format save failed: " + res.error;
                        pushToast(statusMessage_, ToastKind::Error);
                    }
                }
            } else {
                statusMessage_ = "clang-format failed (exit " + std::to_string(snap.exitCode) + ")";
            }
            pendingFormatFile_.clear();
        }
    }

    if (lastTidySid_ != 0 && lastTidySid_ != lastHandledTidySid_) {
        const auto snap = sessions_.snapshot(lastTidySid_);
        if (snap.state == zd::process::SessionState::Exited) {
            lastHandledTidySid_ = lastTidySid_;
            std::string combined;
            for (const auto& l : snap.lines) {
                combined += l;
                combined.push_back('\n');
            }
            tidyDiagnostics_ = zd::lsp::parseClangTidyOutput(combined);
            statusMessage_ = "clang-tidy: " + std::to_string(tidyDiagnostics_.size()) + " finding(s)";
            if (!tidyDiagnostics_.empty()) {
                const std::string parentId = pulse_.activeIncidentId();
                zd::events::PulseEvent rootTidy;
                rootTidy.source = "lsp.clang-tidy";
                rootTidy.category = zd::events::EventCategory::Problem;
                rootTidy.severity = zd::events::EventSeverity::Warning;
                rootTidy.code = "CLANG_TIDY_FINDINGS";
                rootTidy.title = statusMessage_;
                rootTidy.message = statusMessage_;
                rootTidy.parentEventId = parentId;
                rootTidy.workspace = workspaceRoot_.filename().string();
                rootTidy.dedupKey = "clang-tidy.summary";
                const std::string tidyRootId = pulse_.publish(std::move(rootTidy));
                const std::string groupId = parentId.empty() ? tidyRootId : parentId;
                int linked = 0;
                for (const auto& td : tidyDiagnostics_) {
                    if (linked >= 10) break;
                    zd::events::PulseEvent ch;
                    ch.source = "lsp.clang-tidy";
                    ch.category = zd::events::EventCategory::Problem;
                    ch.severity = (td.severity == "error") ? zd::events::EventSeverity::Error
                                                           : zd::events::EventSeverity::Warning;
                    ch.code = td.check.empty() ? "CLANG_TIDY" : td.check;
                    ch.title = td.message;
                    ch.message = td.message;
                    ch.resourceFile = td.file;
                    ch.resourceLine = td.line;
                    ch.parentEventId = groupId;
                    ch.workspace = workspaceRoot_.filename().string();
                    ch.actions = {"open_source"};
                    pulse_.publish(std::move(ch));
                    ++linked;
                }
            } else {
                pulse_.resolveByCodePrefix("CLANG_TIDY_FINDINGS");
            }
            pushToast(statusMessage_, tidyDiagnostics_.empty() ? ToastKind::Success : ToastKind::Warning);
            if (!tidyDiagnostics_.empty()) {
                openBottomTab(BottomTab::Problems);
            }
        }
    }

    if (lastSingleBuildSid_ != 0 && lastSingleBuildSid_ != lastHandledSingleBuildSid_) {
        const auto snap = sessions_.snapshot(lastSingleBuildSid_);
        if (snap.state == zd::process::SessionState::Exited) {
            lastHandledSingleBuildSid_ = lastSingleBuildSid_;
            if (snap.exitCode == 0 && !pendingSingleBuildExe_.empty()) {
                const auto exe = pendingSingleBuildExe_;
                const bool wantDbg = pendingSingleDebug_;
                pendingSingleBuildExe_.clear();
                pendingSingleDebug_ = false;
                if (wantDbg && toolchain_.lldbDap.found) {
                    if (dap_.launchAdapter(toolchain_.lldbDap.path.string(), {}, workspaceRoot_)) {
                        debugUseBreakpoints_ = true;
                        const auto cwd = workspaceRoot_.empty() ? exe.parent_path() : workspaceRoot_;
                        dap_.initialize("zerodeaths-single", [this, exe, cwd](bool, const nlohmann::json&) {
                            dap_.launchProgram(exe, {}, cwd, false);
                        });
                        openBottomTab(BottomTab::DebugConsole);
                        statusMessage_ = "Debugging " + exe.filename().string();
                        pushToast(statusMessage_, ToastKind::Success);
                    } else {
                        pushToast("Single-file debug failed: " + dap_.lastError(), ToastKind::Error);
                    }
                } else {
                    launchCommandInTerminal("Run " + exe.filename().string(), exe.string(), {}, false);
                    statusMessage_ = "Running " + exe.filename().string();
                }
            } else {
                pendingSingleBuildExe_.clear();
                pendingSingleDebug_ = false;
                pushToast("Single-file compile failed (exit " + std::to_string(snap.exitCode) + ")",
                          ToastKind::Error);
                openBottomTab(BottomTab::Terminal);
            }
        }
    }

    if (lastPreviewSid_ != 0 && lastPreviewSid_ != lastHandledPreviewSid_) {
        const auto snap = sessions_.snapshot(lastPreviewSid_);
        if (snap.state == zd::process::SessionState::Exited) {
            lastHandledPreviewSid_ = lastPreviewSid_;
            std::ostringstream oss;
            for (std::size_t i = 0; i < snap.lines.size() && i < 1500; ++i) {
                oss << snap.lines[i] << '\n';
            }
            lastPreviewText_ = oss.str();
            if (lastPreviewText_.empty()) {
                lastPreviewText_ = "(no output; exit code " + std::to_string(snap.exitCode) + ")";
            }
            showCppPreviewModal_ = true;
        }
    }
}

void IdeShell::openFileAtLocation(const std::filesystem::path& file, int line1, int col1) {
    if (!workbench_.fileExplorer || file.empty()) {
        return;
    }
    std::filesystem::path resolved = file;
    if (resolved.is_relative() && !workspaceRoot_.empty()) {
        resolved = (workspaceRoot_ / resolved).lexically_normal();
    }
    welcome_.visible = false;
    const int row0 = std::max(0, line1 - 1);
    const int col0 = std::max(0, col1 - 1);
    workbench_.fileExplorer->loadFileContent(resolved.string(), [this, row0, col0]() {
        if (auto* api = workbench_.activeApi()) {
            api->requestCursorCenter(row0, col0);
            api->requestFocus();
        }
    });
    statusMessage_ = resolved.filename().string() + ":" + std::to_string(line1);
}

void IdeShell::selectSidebar(SidebarView view) {
    if (sidebarOpen_ && activeSidebar_ == view) {
        sidebarOpen_ = false;
    } else {
        activeSidebar_ = view;
        sidebarOpen_ = true;
    }
}

void IdeShell::openBottomTab(BottomTab tab) {
    activeBottom_ = tab;
    bottomOpen_ = true;
}

void IdeShell::triggerConfigure() {
    const auto& presets = cmake_.presets();
    zd::core::BuildProfile profile;
    if (!presets.empty()) {
        selectedPresetIndex_ = std::clamp(selectedPresetIndex_, 0, static_cast<int>(presets.size()) - 1);
        profile = presets[selectedPresetIndex_].profile;
    }
    auto res = cmake_.configure(profile);
    statusMessage_ = res.message;
    selectedSessionId_ = cmake_.lastConfigureSessionId();
    openBottomTab(BottomTab::Terminal);
}

void IdeShell::triggerBuild() {
    const auto& presets = cmake_.presets();
    zd::core::BuildRequest req;
    if (!presets.empty()) {
        selectedPresetIndex_ = std::clamp(selectedPresetIndex_, 0, static_cast<int>(presets.size()) - 1);
        req.profile = presets[selectedPresetIndex_].profile;
    }
    auto h = cmake_.build(req);
    selectedSessionId_ = h.sessionId;
    statusMessage_ = h.valid() ? "Building..." : "Build failed to launch";
    openBottomTab(BottomTab::Terminal);
}

void IdeShell::triggerBuildAndRun() {
    pendingRunAfterBuild_ = true;
    triggerBuild();
}

void IdeShell::triggerTest() {
    const auto& presets = cmake_.presets();
    zd::core::TestRequest req;
    if (!presets.empty()) {
        selectedPresetIndex_ = std::clamp(selectedPresetIndex_, 0, static_cast<int>(presets.size()) - 1);
        req.profile = presets[selectedPresetIndex_].profile;
    }
    auto h = cmake_.test(req);
    selectedSessionId_ = h.sessionId;
    lastTestSid_ = h.sessionId;
    statusMessage_ = h.valid() ? "Running CTest..." : "CTest failed to launch";
    openBottomTab(BottomTab::Terminal);
}

std::vector<zd::core::BuildTarget> IdeShell::executableTargets() const {
    std::vector<zd::core::BuildTarget> out;
    for (const auto& t : cmake_.targets()) {
        if (t.type == "EXECUTABLE") {
            out.push_back(t);
        }
    }
    return out;
}

int IdeShell::activeExecutableTargetIndex() const {
    const auto all = cmake_.targets();
    if (selectedTargetIndex_ >= 0 && selectedTargetIndex_ < static_cast<int>(all.size()) &&
        all[selectedTargetIndex_].type == "EXECUTABLE") {
        const auto& targetId = all[selectedTargetIndex_].id;
        const auto exes = executableTargets();
        for (int i = 0; i < static_cast<int>(exes.size()); ++i) {
            if (exes[i].id == targetId) return i;
        }
    }
    return 0;
}

void IdeShell::triggerRunSelectedTarget() {
    const auto exes = executableTargets();
    if (exes.empty()) {
        statusMessage_ = "No executable target discovered — run Configure first";
        return;
    }
    const int idx = std::clamp(activeExecutableTargetIndex(), 0, static_cast<int>(exes.size()) - 1);
    const auto& t = exes[idx];
    if (!t.artifactPath) {
        statusMessage_ = "Target '" + t.name + "' has no artifact path — build first";
        return;
    }
    zd::core::RunRequest req;
    req.target = t;
    req.workingDirectory = workspaceRoot_;
    auto h = cmake_.run(req);
    selectedSessionId_ = h.sessionId;
    statusMessage_ = "Running " + t.name + " (no debugger)";
    openBottomTab(BottomTab::Terminal);
}

void IdeShell::addBreakpointAtCaret() {
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) {
        statusMessage_ = "No active file open for breakpoint";
        return;
    }
    int row0 = 0, col0 = 0;
    api->getCaret(row0, col0);
    zd::debug::Breakpoint bp;
    bp.file = api->path();
    bp.line = row0 + 1;
    bp.enabled = true;
    breakpoints_.push_back(bp);
    if (dap_.isRunning() && debugUseBreakpoints_) {
        syncAllBreakpoints();
    }
    saveState();
    statusMessage_ = "Breakpoint added at " + std::filesystem::path(bp.file).filename().string() +
                     ":" + std::to_string(bp.line);
}

int IdeShell::hasBreakpointAtLine(const std::string& path, int line1) const {
    if (path.empty() || line1 <= 0) return 0;
    const std::string key = normalizePathKey(path);
    for (const auto& bp : breakpoints_) {
        if (bp.line == line1 && normalizePathKey(bp.file) == key) {
            if (!bp.enabled) return 2;
            return bp.condition.empty() ? 1 : 3;
        }
    }
    return 0;
}

void IdeShell::toggleBreakpointAtLine(const std::string& path, int line1) {
    if (path.empty() || line1 <= 0) return;
    const std::string key = normalizePathKey(path);
    for (auto it = breakpoints_.begin(); it != breakpoints_.end(); ++it) {
        if (it->line == line1 && normalizePathKey(it->file) == key) {
            breakpoints_.erase(it);
            if (dap_.isRunning() && debugUseBreakpoints_) {
                syncAllBreakpoints();
            }
            saveState();
            statusMessage_ = "Breakpoint removed at " + std::filesystem::path(path).filename().string() +
                             ":" + std::to_string(line1);
            return;
        }
    }
    zd::debug::Breakpoint bp;
    bp.file = path;
    bp.line = line1;
    bp.enabled = true;
    breakpoints_.push_back(bp);
    if (dap_.isRunning() && debugUseBreakpoints_) {
        syncAllBreakpoints();
    }
    saveState();
    statusMessage_ = "Breakpoint added at " + std::filesystem::path(path).filename().string() +
                     ":" + std::to_string(line1);
}

bool IdeShell::isExecutionLine(const std::string& path, int line1) const {
    if (path.empty() || line1 <= 0) return false;
    std::lock_guard<std::mutex> lock(dapEventsMutex_);
    if (!debugPaused_ || pausedLine_ != line1 || pausedFile_.empty()) return false;
    return normalizePathKey(path) == normalizePathKey(pausedFile_);
}

void IdeShell::openBreakpointConditionEditor(const std::string& path, int line1) {
    const std::string key = normalizePathKey(path);
    for (const auto& bp : breakpoints_) {
        if (bp.line == line1 && normalizePathKey(bp.file) == key) {
            editBpFile_ = bp.file;
            editBpLine_ = bp.line;
            editBpEnabled_ = bp.enabled;
            std::strncpy(editBpCondBuf_, bp.condition.c_str(), sizeof(editBpCondBuf_) - 1);
            editBpCondBuf_[sizeof(editBpCondBuf_) - 1] = '\0';
            showBpCondModal_ = true;
            return;
        }
    }
}

void IdeShell::triggerFormatActiveFile() {
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) {
        statusMessage_ = "No active file open to format";
        return;
    }
    if (!toolchain_.clangFormat.found) {
        statusMessage_ = "clang-format not found — install LLVM";
        return;
    }
    api->save();
    pendingFormatFile_ = api->path();
    api->getCaret(pendingFormatRow_, pendingFormatCol_);
    zd::process::SessionLaunchSpec spec;
    spec.label = "clang-format";
    spec.kind = zd::process::SessionKind::Tool;
    spec.executable = toolchain_.clangFormat.path.string();
    spec.args = zd::lsp::buildClangFormatArgs(pendingFormatFile_, false);
    spec.workingDirectory = workspaceRoot_;
    lastFormatSid_ = sessions_.start(spec);
    statusMessage_ = "Formatting " + std::filesystem::path(pendingFormatFile_).filename().string() + "...";
}

void IdeShell::triggerTidyActiveFile() {
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) {
        statusMessage_ = "No active file open to lint";
        return;
    }
    if (!toolchain_.clangTidy.found) {
        statusMessage_ = "clang-tidy not found — install LLVM";
        return;
    }
    api->save();
    std::filesystem::path cdbDir;
    if (auto cdb = cmake_.compilationDatabase()) {
        cdbDir = cdb->parent_path();
    }
    zd::process::SessionLaunchSpec spec;
    spec.label = "clang-tidy";
    spec.kind = zd::process::SessionKind::Tool;
    spec.executable = toolchain_.clangTidy.path.string();
    spec.args = zd::lsp::buildClangTidyArgs(api->path(), cdbDir);
    spec.workingDirectory = workspaceRoot_;
    lastTidySid_ = sessions_.start(spec);
    selectedSessionId_ = lastTidySid_;
    openBottomTab(BottomTab::Terminal);
    statusMessage_ = "Running clang-tidy on " + std::filesystem::path(api->path()).filename().string() + "...";
}

void IdeShell::toggleBreakpointAtCaret() {
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) {
        statusMessage_ = "No active file open for breakpoint";
        return;
    }
    int row0 = 0, col0 = 0;
    api->getCaret(row0, col0);
    toggleBreakpointAtLine(api->path(), row0 + 1);
}

void IdeShell::syncAllBreakpoints() {
    if (!dap_.isRunning()) {
        return;
    }
    std::unordered_map<std::string, std::vector<zd::debug::Breakpoint>> byFile;
    for (const auto& bp : breakpoints_) {
        byFile[bp.file].push_back(bp);
    }
    for (const auto& [file, list] : byFile) {
        dap_.setBreakpoints(file, list);
    }
}

void IdeShell::refreshDebugStoppedState(std::int64_t threadId) {
    dap_.requestThreads([this, threadId](bool ok, const nlohmann::json& resp) {
        if (!ok) return;
        auto threads = zd::debug::DapClient::parseThreadsResponse(resp);
        std::int64_t chosenTid = threadId;
        if (chosenTid == 0 && !threads.empty()) {
            chosenTid = threads.front().id;
        }
        {
            std::lock_guard<std::mutex> lock(dapEventsMutex_);
            debugThreads_ = std::move(threads);
            activeThreadId_ = chosenTid;
        }
        if (chosenTid != 0) {
            dap_.requestStackTrace(chosenTid, [this](bool stOk, const nlohmann::json& stResp) {
                if (!stOk) return;
                auto frames = zd::debug::DapClient::parseStackTraceResponse(stResp);
                std::int64_t topFrameId = 0;
                if (!frames.empty()) {
                    topFrameId = frames.front().id;
                    if (!frames.front().sourcePath.empty() && frames.front().line > 0) {
                        std::lock_guard<std::mutex> lock(dapEventsMutex_);
                        pausedFile_ = frames.front().sourcePath;
                        pausedLine_ = frames.front().line;
                        pendingDebugJump_ = {true, frames.front().sourcePath,
                                             frames.front().line, std::max(1, frames.front().column)};
                    }
                }
                {
                    std::lock_guard<std::mutex> lock(dapEventsMutex_);
                    debugFrames_ = std::move(frames);
                    activeFrameId_ = topFrameId;
                }
                if (topFrameId != 0) {
                    refreshScopesAndWatches(topFrameId);
                }
            });
        }
    });
}

void IdeShell::refreshScopesAndWatches(std::int64_t frameId) {
    dap_.requestScopes(frameId, [this](bool ok, const nlohmann::json& resp) {
        if (!ok) return;
        auto scopes = zd::debug::DapClient::parseScopesResponse(resp);
        {
            std::lock_guard<std::mutex> lock(dapEventsMutex_);
            debugScopes_ = scopes;
        }
        for (const auto& sc : scopes) {
            if (sc.variablesReference > 0 && !sc.expensive) {
                const auto ref = sc.variablesReference;
                dap_.requestVariables(ref, [this, ref](bool vok, const nlohmann::json& vresp) {
                    if (!vok) return;
                    auto vars = zd::debug::DapClient::parseVariablesResponse(vresp);
                    std::lock_guard<std::mutex> lock(dapEventsMutex_);
                    debugVariables_[ref] = std::move(vars);
                });
            }
        }
    });

    std::vector<std::string> exprs;
    {
        std::lock_guard<std::mutex> lock(dapEventsMutex_);
        exprs = watchExpressions_;
        watchResults_.resize(exprs.size());
    }
    for (std::size_t i = 0; i < exprs.size(); ++i) {
        const std::string expr = exprs[i];
        dap_.evaluateExpression(expr, frameId, "watch", [this, i, expr](bool ok, const nlohmann::json& resp) {
            auto entry = zd::debug::DapClient::parseEvaluateResponse(expr, ok, resp);
            std::lock_guard<std::mutex> lock(dapEventsMutex_);
            if (i < watchResults_.size()) {
                watchResults_[i] = std::move(entry);
            }
        });
    }
}

void IdeShell::triggerStartDebugging(bool useBreakpoints) {
    if (!toolchain_.lldbDap.found) {
        statusMessage_ = "lldb-dap not found — install LLVM";
        activeSidebar_ = SidebarView::Debug;
        sidebarOpen_ = true;
        return;
    }
    const auto exes = executableTargets();
    if (exes.empty()) {
        statusMessage_ = "No executable target — run Configure first";
        return;
    }
    const int idx = std::clamp(activeExecutableTargetIndex(), 0, static_cast<int>(exes.size()) - 1);
    const auto& target = exes[idx];
    if (!target.artifactPath) {
        statusMessage_ = "Target '" + target.name + "' has no artifact path — build first";
        return;
    }

    debugUseBreakpoints_ = useBreakpoints;
    {
        std::lock_guard<std::mutex> lock(dapEventsMutex_);
        debugPaused_ = false;
        debugThreads_.clear();
        debugFrames_.clear();
        debugScopes_.clear();
        debugVariables_.clear();
        debugConsoleLines_.clear();
        debugConsoleLines_.push_back(
            std::string("[Zero Deaths] Launching ") + target.name +
            (useBreakpoints ? " (with breakpoints)" : " (no breakpoints)"));
    }

    if (!dap_.launchAdapter(toolchain_.lldbDap.path.string(), {}, workspaceRoot_)) {
        statusMessage_ = dap_.lastError();
        return;
    }

    const auto programPath = *target.artifactPath;
    const auto cwd = workspaceRoot_;
    const bool stopOnEntry = debugStopOnEntry_;
    dap_.initialize("zerodeaths", [this, programPath, cwd, stopOnEntry](bool, const nlohmann::json&) {
        dap_.launchProgram(programPath, {}, cwd, stopOnEntry);
    });

    activeSidebar_ = SidebarView::Debug;
    sidebarOpen_ = true;
    openBottomTab(BottomTab::DebugConsole);
    statusMessage_ = "Debugging " + target.name + (useBreakpoints ? " [BP]" : " [No BP]");
}

void IdeShell::triggerStopDebugging() {
    if (dap_.isRunning()) {
        dap_.disconnect(true);
        dap_.stopAdapter();
    }
    std::lock_guard<std::mutex> lock(dapEventsMutex_);
    debugPaused_ = false;
    pausedFile_.clear();
    pausedLine_ = 0;
    pendingDebugJump_.active = false;
    debugThreads_.clear();
    debugFrames_.clear();
    debugScopes_.clear();
    debugVariables_.clear();
    statusMessage_ = "Debug stopped";
}

void IdeShell::launchNewShell() {
    auto profiles = zd::process::SessionManager::discoverShellProfiles();
    if (profiles.empty()) {
        statusMessage_ = "No shell profile found";
        return;
    }
    const int idx = std::clamp(selectedShellProfileIdx_, 0, static_cast<int>(profiles.size()) - 1);
    zd::process::SessionLaunchSpec spec;
    spec.label = profiles[idx].name;
    spec.kind = zd::process::SessionKind::Shell;
    spec.executable = profiles[idx].executable;
    spec.args = profiles[idx].args;
    spec.workingDirectory = workspaceRoot_;
    spec.usePseudoConsole = true;
    selectedSessionId_ = sessions_.start(spec);
    openBottomTab(BottomTab::Terminal);
}

void IdeShell::launchCommandInTerminal(const std::string& label,
                                       const std::string& executable,
                                       const std::vector<std::string>& args,
                                       bool autoTui) {
    zd::process::SessionLaunchSpec spec;
    spec.label = label;
    spec.kind = zd::process::SessionKind::Tool;
    spec.executable = executable;
    spec.args = args;
    spec.workingDirectory = workspaceRoot_.empty() ? std::filesystem::current_path() : workspaceRoot_;
    spec.usePseudoConsole = true;
    selectedSessionId_ = sessions_.start(spec);
    if (autoTui) terminalTuiMode_ = true;
    openBottomTab(BottomTab::Terminal);
}

void IdeShell::runSingleFile(const std::filesystem::path& filePath, bool withSanitizers) {
    if (filePath.empty()) return;
    const auto outDir = (workspaceRoot_.empty() ? filePath.parent_path() : workspaceRoot_) / ".zerodeaths" / "run";
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    const auto spec = zd::cpp::CppTools::buildSingleFileSpec(filePath, outDir, withSanitizers, true);
    if (!spec.error.empty()) {
        pushToast(spec.error, ToastKind::Error);
        return;
    }
    zd::process::SessionLaunchSpec lspec;
    lspec.label = "Compile " + filePath.filename().string() + (withSanitizers ? " [ASan]" : "");
    lspec.kind = zd::process::SessionKind::Build;
    lspec.executable = spec.compilerExe;
    lspec.args = spec.compileArgs;
    lspec.workingDirectory = workspaceRoot_.empty() ? filePath.parent_path() : workspaceRoot_;
    lspec.usePseudoConsole = false;
    pendingSingleBuildFile_ = filePath;
    pendingSingleBuildExe_ = spec.outputExe;
    pendingSingleDebug_ = false;
    lastSingleBuildSid_ = sessions_.start(lspec);
    selectedSessionId_ = lastSingleBuildSid_;
    openBottomTab(BottomTab::Terminal);
    statusMessage_ = "Compiling " + filePath.filename().string() + "...";
}

void IdeShell::debugSingleFile(const std::filesystem::path& filePath) {
    if (filePath.empty()) return;
    const auto outDir = (workspaceRoot_.empty() ? filePath.parent_path() : workspaceRoot_) / ".zerodeaths" / "run";
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    const auto spec = zd::cpp::CppTools::buildSingleFileSpec(filePath, outDir, false, true);
    if (!spec.error.empty()) {
        pushToast(spec.error, ToastKind::Error);
        return;
    }
    zd::process::SessionLaunchSpec lspec;
    lspec.label = "Compile [DBG] " + filePath.filename().string();
    lspec.kind = zd::process::SessionKind::Build;
    lspec.executable = spec.compilerExe;
    lspec.args = spec.compileArgs;
    lspec.workingDirectory = workspaceRoot_.empty() ? filePath.parent_path() : workspaceRoot_;
    lspec.usePseudoConsole = false;
    pendingSingleBuildFile_ = filePath;
    pendingSingleBuildExe_ = spec.outputExe;
    pendingSingleDebug_ = true;
    lastSingleBuildSid_ = sessions_.start(lspec);
    selectedSessionId_ = lastSingleBuildSid_;
    openBottomTab(BottomTab::Terminal);
    statusMessage_ = "Compiling for debug: " + filePath.filename().string() + "...";
}

void IdeShell::previewCppTransform(const std::filesystem::path& filePath, bool assembly) {
    const auto compiler = zd::lsp::findExecutable("clang++").value_or(
        zd::lsp::findExecutable("g++").value_or(std::filesystem::path{}));
    if (compiler.empty()) {
        pushToast("No C++ compiler found for preview (install clang++ or g++).", ToastKind::Error);
        return;
    }
    zd::process::SessionLaunchSpec lspec;
    lspec.label = (assembly ? "ASM " : "PP ") + filePath.filename().string();
    lspec.kind = zd::process::SessionKind::Tool;
    lspec.executable = compiler.string();
    lspec.args = assembly ? zd::cpp::CppTools::buildAssemblyArgs(filePath)
                          : zd::cpp::CppTools::buildPreprocessArgs(filePath);
    lspec.workingDirectory = workspaceRoot_.empty() ? filePath.parent_path() : workspaceRoot_;
    lspec.usePseudoConsole = false;
    lastPreviewTitle_ = std::string(assembly ? "Assembly (-S -O2): " : "Preprocessed (-E): ") +
                        filePath.filename().string();
    lastPreviewSid_ = sessions_.start(lspec);
    statusMessage_ = "Generating " + lastPreviewTitle_;
}

void IdeShell::switchHeaderSourceActive(const std::filesystem::path& fromFile) {
    std::filesystem::path target = fromFile;
    if (target.empty()) {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            target = api->path();
        }
    }
    if (target.empty()) {
        pushToast("No active C/C++ file to switch.", ToastKind::Info);
        return;
    }
    if (auto pair = zd::cpp::CppTools::switchHeaderSource(target, workspaceRoot_)) {
        openFileAtLocation(*pair, 1, 1);
    } else {
        pushToast("No matching header/source found for " + target.filename().string(), ToastKind::Warning);
    }
}

void IdeShell::openCommitDiff(const std::string& commitId) {
    activeCommitDiffId_ = commitId;
    activeDiffRelPath_.clear();
    const auto res = vcs_.readCommitDiff(commitId);
    activeCommitDiffText_ = res.ok ? res.stdoutText : (res.stderrText.empty() ? "Failed to read commit diff" : res.stderrText);
    openBottomTab(BottomTab::Diff);
}

void IdeShell::renderFileContextMenu(const std::filesystem::path& fullPath) {
    if (fullPath.empty()) return;
    const bool isCpp = zd::cpp::CppTools::isCppSource(fullPath);
    const bool isHdr = zd::cpp::CppTools::isCppHeader(fullPath);

    if (ImGui::MenuItem("Open")) {
        openFileAtLocation(fullPath, 1, 1);
    }
    if (isCpp || isHdr) {
        ImGui::Separator();
        if (isCpp && ImGui::MenuItem("Run File Individually")) {
            runSingleFile(fullPath, false);
        }
        if (isCpp && ImGui::MenuItem("Run File w/ ASan + UBSan")) {
            runSingleFile(fullPath, true);
        }
        if (isCpp && ImGui::MenuItem("Debug File Individually (lldb-dap)")) {
            debugSingleFile(fullPath);
        }
        if (ImGui::MenuItem("Switch Header / Source (Alt+O)")) {
            switchHeaderSourceActive(fullPath);
        }
        if (isCpp && ImGui::MenuItem("View Assembly (-S -O2)")) {
            previewCppTransform(fullPath, true);
        }
        if (isCpp && ImGui::MenuItem("View Preprocessed (-E)")) {
            previewCppTransform(fullPath, false);
        }
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Format (clang-format)")) {
        openFileAtLocation(fullPath, 1, 1);
        triggerFormatActiveFile();
    }
    if (ImGui::MenuItem("Lint (clang-tidy)")) {
        openFileAtLocation(fullPath, 1, 1);
        triggerTidyActiveFile();
    }
    if (ImGui::MenuItem("View Git Diff")) {
        std::error_code ec;
        const auto rel = workspaceRoot_.empty() ? fullPath.filename()
                                                : std::filesystem::relative(fullPath, workspaceRoot_, ec);
        openDiffForFile(rel.generic_string());
    }
    ImGui::Separator();
    if (auto irExe = zd::lsp::findExecutable("ir")) {
        if (ImGui::MenuItem("Open in ir edit (TUI)")) {
            launchCommandInTerminal("ir edit " + fullPath.filename().string(),
                                    irExe->string(), {"edit", fullPath.string()}, true);
        }
        if (ImGui::MenuItem("Inspect in ir hexview (TUI)")) {
            launchCommandInTerminal("ir hexview " + fullPath.filename().string(),
                                    irExe->string(), {"hexview", fullPath.string()}, true);
        }
        ImGui::Separator();
    }
    if (ImGui::MenuItem("Open Terminal Here")) {
        zd::process::SessionLaunchSpec spec;
        auto profiles = zd::process::SessionManager::discoverShellProfiles();
        if (!profiles.empty()) {
            spec.label = "Shell (" + fullPath.parent_path().filename().string() + ")";
            spec.kind = zd::process::SessionKind::Shell;
            spec.executable = profiles[0].executable;
            spec.args = profiles[0].args;
            spec.workingDirectory = fullPath.parent_path();
            spec.usePseudoConsole = true;
            selectedSessionId_ = sessions_.start(spec);
            openBottomTab(BottomTab::Terminal);
        }
    }
    if (ImGui::MenuItem("Copy Full Path")) {
        ImGui::SetClipboardText(fullPath.string().c_str());
        pushToast("Copied full path", ToastKind::Info);
    }
    if (ImGui::MenuItem("Copy Relative Path")) {
        std::error_code ec;
        const auto rel = workspaceRoot_.empty() ? fullPath.filename()
                                                : std::filesystem::relative(fullPath, workspaceRoot_, ec);
        ImGui::SetClipboardText(rel.generic_string().c_str());
        pushToast("Copied relative path", ToastKind::Info);
    }
#ifdef _WIN32
    if (ImGui::MenuItem("Reveal in File Explorer")) {
        std::string arg = "/select,\"" + fullPath.string() + "\"";
        ShellExecuteA(nullptr, "open", "explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
    }
#endif
    ImGui::Separator();
    if (ImGui::MenuItem("Delete File (WAL backup first)")) {
        const std::string cur = readFileText(fullPath);
        if (!cur.empty()) preservation_.atomicSave(fullPath, cur, "pre-delete-backup");
        std::error_code ec;
        if (std::filesystem::remove(fullPath, ec)) {
            refreshWorkspaceFileCache();
            if (workbench_.fileExplorer) workbench_.fileExplorer->fileTree.refreshFileTree();
            pushToast("Deleted " + fullPath.filename().string() + " (WAL backed up)", ToastKind::Warning);
        } else {
            pushToast("Delete failed: " + ec.message(), ToastKind::Error);
        }
    }
}

void IdeShell::openDiffForFile(const std::string& relativePath) {
    activeDiffRelPath_ = relativePath;
    openBottomTab(BottomTab::Diff);

    const auto fullPath = vcs_.root() / relativePath;
    const std::string afterText = readFileText(fullPath);
    const auto headRes = vcs_.readHeadFile(relativePath);
    const std::string beforeText = headRes.ok ? headRes.stdoutText : std::string{};

    activeHunks_ = zd::diff::DiffEngine::computeLineDiff(beforeText, afterText);
    activeConflicts_ = zd::diff::DiffEngine::parseConflicts(afterText);
    activeAstDiff_.clear();
    activeDifftasticText_.clear();

    auto writeTempBefore = [&]() {
        const auto tmp = preservation_.historyRoot() / "zd_diff_before.tmp";
        std::filesystem::create_directories(tmp.parent_path());
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << beforeText;
        return tmp;
    };

    if (diffMode_ == zd::diff::DiffMode::DiffmanticAst && toolchain_.diffmantic.found) {
        const auto tmp = writeTempBefore();
        std::string err;
        activeAstDiff_ = zd::diff::DiffEngine::runDiffmantic(toolchain_.diffmantic.path, tmp, fullPath, &err);
        if (!err.empty()) statusMessage_ = err;
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
    } else if (diffMode_ == zd::diff::DiffMode::Difftastic && toolchain_.difftastic.found) {
        const auto tmp = writeTempBefore();
        std::string err;
        activeDifftasticText_ = zd::diff::DiffEngine::runDifftastic(toolchain_.difftastic.path, tmp, fullPath, &err);
        if (!err.empty()) statusMessage_ = err;
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
    }

    // Mirror single-file diff into the full Editor Diff Canvas
    zd::diff::FileDiffDocument doc;
    doc.relativePath = relativePath;
    doc.statusBadge = beforeText.empty() && !afterText.empty() ? "A"
                    : (!beforeText.empty() && afterText.empty() ? "D" : "M");
    doc.hunks = activeHunks_;
    doc.stats = zd::diff::DiffEngine::computeStats(activeHunks_);
    doc.astDiff = activeAstDiff_;
    openMultiDiffOnCanvas(relativePath, {std::move(doc)}, false);
}

void IdeShell::updateLayout() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float maxSide = std::min(kMaxSidebarW, std::max(kMinSidebarW, vp->Size.x * 0.35f));
    sidebarW_ = std::clamp(sidebarW_, kMinSidebarW, maxSide);
    const float maxBot = std::min(kMaxBottomH, std::max(kMinBottomH, vp->Size.y * 0.42f));
    bottomH_ = std::clamp(bottomH_, kMinBottomH, maxBot);

    const float leftX = vp->Pos.x + kRailW + (sidebarOpen_ ? sidebarW_ : 0.0f);
    const float availW = std::max(100.0f, vp->Size.x - kRailW - (sidebarOpen_ ? sidebarW_ : 0.0f));
    const float availH = std::max(80.0f, vp->Size.y - kTitleBarH - kStatusBarH - (bottomOpen_ ? bottomH_ : 0.0f));

    centerRect_ = {leftX, vp->Pos.y + kTitleBarH, availW, availH};

#ifdef _WIN32
    windowsSetTitlebarHeight(kTitleBarH);
#endif
}

void IdeShell::render() {
    telemetryStrip_.recordFrameMsWithLease(ImGui::GetIO().DeltaTime * 1000.0f, opCoordinator_, &pulse_);
    frameProblems_ = collectAllProblems();
    handleShortcuts();
    renderTitleBar();
    renderActivityRail();
    if (sidebarOpen_) {
        renderSidebarDrawer();
    }
    if (bottomOpen_) {
        renderBottomDrawer();
    }
    renderSplitters();
    renderStatusBar();

    if (showDiffCanvas_) {
        renderEditorDiffCanvas();
    } else if (welcome_.visible) {
        WelcomeCallbacks cbs;
        cbs.onOpenBuild = [&]() { activeSidebar_ = SidebarView::Build; sidebarOpen_ = true; };
        cbs.onOpenVcsStudio = [&]() { activeSidebar_ = SidebarView::Vcs; sidebarOpen_ = true; refreshVcs(); };
        cbs.onOpenIntel = [&]() { activeSidebar_ = SidebarView::Intel; sidebarOpen_ = true; };
        cbs.onOpenAi = [&]() { activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; };
        cbs.onOpenExtras = [&]() { activeSidebar_ = SidebarView::Extras; sidebarOpen_ = true; };
        cbs.onOpenToolchain = [&]() { activeSidebar_ = SidebarView::Toolchain; sidebarOpen_ = true; };
        cbs.onDismiss = [&]() {};
        welcome_.renderInRect(centerRect_.x, centerRect_.y, centerRect_.w, centerRect_.h, cbs);
    }

    renderAboutModal();
    if (showCppPreviewModal_) {
        ImGui::SetNextWindowSize(ImVec2(760.0f, 520.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin(lastPreviewTitle_.empty() ? "C++ Preview" : lastPreviewTitle_.c_str(), &showCppPreviewModal_)) {
            if (ImGui::SmallButton("Copy")) ImGui::SetClipboardText(lastPreviewText_.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(%zu bytes)", lastPreviewText_.size());
            ImGui::Separator();
            ImGui::InputTextMultiline("##zd_cpp_preview_txt",
                                      const_cast<char*>(lastPreviewText_.c_str()),
                                      lastPreviewText_.size() + 1,
                                      ImVec2(-1, -1),
                                      ImGuiInputTextFlags_ReadOnly);
        }
        ImGui::End();
    }
    renderCommandPaletteModal();
    renderSnippetsModal();
    renderTasksModal();
    renderBookmarksModal();
    renderTodosModal();
    renderThemesModal();
    renderKeybindsModal();
    renderDocsBrowserModal();
    renderGhInstallPromptModal();
    renderPrStudioModal();
    renderIssuesModal();
    renderSymbolInspectorModal();
    renderBenchTrackerModal();
    renderRestClientModal();
    renderMinimapModal();
    renderGitHeatmapModal();
    renderDepMatrixModal();
    renderLogViewerModal();
    renderWorkspaceHudModal();
    renderApiKeyVaultModal();
    renderAiHistoryModal();
    renderLicenseManagerModal();
    renderUpdaterModal();
    renderLanguagesModal();
    renderIncludesModal();
    renderEnvProfilesModal();
    renderLicenseModal();
    renderHexViewerModal();
    renderScratchpadModal();
    renderBreadcrumbsModal();
    renderRegexLabModal();
    renderLayoutsModal();
    renderTimelineModal();
    renderPackageBridgeModal();
    renderTestAdaptersModal();
    renderCompilerExplorerModal();
    renderCrashDumpModal();
    renderDocGenModal();
    renderTelemetryModal();
    renderBloatModal();
    renderFormatStudioModal();
    renderCMakeGraphModal();
    renderClipboardRingModal();
    renderHealthAuditModal();
    renderBreakpointConditionModal();
    renderSettingsModal();
    renderToasts();
}

void IdeShell::renderTitleBar() {
#ifdef _WIN32
    windowsClearCaptionExcludes();
#endif
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x, kTitleBarH));
    ImGui::SetNextWindowViewport(vp->ID);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.039f, 0.047f, 0.063f, 1.00f));

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoDocking;

    if (ImGui::Begin("##zd_custom_titlebar", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        const float winW = ImGui::GetWindowWidth();
        const float h = kTitleBarH;

        // Top crimson ember hairline across window width + bottom steel rule
        drawGlowRule(dl, wp.x, wp.x + winW, wp.y, kCrimson);
        dl->AddLine(ImVec2(wp.x, wp.y + h - 1.0f), ImVec2(wp.x + winW, wp.y + h - 1.0f), kSteel, 1.0f);

        float x = 10.0f;
        // Skull logo icon with subtle ember halo
        if (logoTexture != 0) {
            const float iconSz = 24.0f;
            dl->AddCircleFilled(ImVec2(wp.x + x + iconSz * 0.5f, wp.y + h * 0.5f),
                                14.0f, IM_COL32(212, 51, 68, 30), 20);
            ImGui::SetCursorPos(ImVec2(x, (h - iconSz) * 0.5f));
            ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(logoTexture)),
                         ImVec2(iconSz, iconSz));
            x += iconSz + 8.0f;
        } else {
            icons::drawMiniSkull(dl, ImVec2(wp.x + x + 10.0f, wp.y + h * 0.5f), 20.0f, kBone, kCrimson);
            x += 26.0f;
        }

        // Engraved title wordmark + subtle version badge (spaced dynamically for any font scale)
        const char* title = "ZERO DEATHS";
        const ImVec2 ts = ImGui::CalcTextSize(title);
        ImGui::SetCursorPos(ImVec2(x, (h - ts.y) * 0.5f));
        ImGui::TextColored(palette::ivoryVec(), "%s", title);
        const char* ver = "v0.1";
        const ImVec2 vs = ImGui::CalcTextSize(ver);
        const float badgeW = std::max(vs.y + 4.0f, vs.x + 12.0f);
        x += ts.x + 12.0f;
        drawBadgePill(dl, ImVec2(wp.x + x + badgeW * 0.5f, wp.y + h * 0.5f), ver,
                      IM_COL32(212, 51, 68, 52), palette::kBone);
        x += badgeW + 8.0f;

        // Interactive License Tier Badge right in the title bar (Trial -> USER -> DEV -> ADMIN)
        const std::string licTag = (licenseMgr_.state().tier == zd::licensing::LicenseTier::Trial)
            ? ("TRIAL " + std::to_string(licenseMgr_.state().daysRemaining) + "d")
            : zd::licensing::LicenseManager::tierLabel(licenseMgr_.state().tier);
        const ImVec2 lts = ImGui::CalcTextSize(licTag.c_str());
        const float lbw = lts.x + 18.0f;
        ImGui::SetCursorPos(ImVec2(x, (h - 22.0f) * 0.5f));
        if (ImGui::InvisibleButton("##zd_tb_lic_badge", ImVec2(lbw, 22.0f))) {
            showLicenseModalMgr_ = true;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s\nClick to manage license", licenseMgr_.state().lastStatusMessage.c_str());
        }
        drawLicenseBadge(dl, ImVec2(wp.x + x + lbw * 0.5f, wp.y + h * 0.5f), true);
#ifdef _WIN32
        windowsExcludeCaptionRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), WindowsCaptionHit::Client);
#endif
        x += lbw + 10.0f;

        // Helper that excludes menu/button rects from HTCAPTION so clicks always reach ImGui
        auto markClient = [](ImVec2 a, ImVec2 b) {
#ifdef _WIN32
            windowsExcludeCaptionRect(a, b, WindowsCaptionHit::Client);
#else
            (void)a; (void)b;
#endif
        };

        auto menuBtn = [&](const char* label, const char* popupId) {
            const ImVec2 ls = ImGui::CalcTextSize(label);
            const float bw = ls.x + 16.0f;
            ImGui::SetCursorPos(ImVec2(x, 4.0f));
            if (ImGui::InvisibleButton(label, ImVec2(bw, h - 8.0f))) {
                ImGui::OpenPopup(popupId);
            }
            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            markClient(a, b);
            const bool hov = ImGui::IsItemHovered() || ImGui::IsPopupOpen(popupId);
            if (hov) {
                dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 20), 4.0f);
            }
            dl->AddText(ImVec2(a.x + 8.0f, a.y + (b.y - a.y - ls.y) * 0.5f),
                        hov ? kBone : kAsh, label);
            x += bw + 2.0f;
        };

        menuBtn("File", "##m_file");
        menuBtn("Build", "##m_build");
        menuBtn("VCS", "##m_vcs");
        menuBtn("View", "##m_view");
        menuBtn("Help", "##m_help");

        // Popups
        if (ImGui::BeginPopup("##m_file")) {
            if (ImGui::MenuItem("Open Folder...")) {
                if (workbench_.fileExplorer) workbench_.fileExplorer->openFolderDialog();
            }
            if (ImGui::MenuItem("Save Active File", "Ctrl+S")) {
                if (auto* api = workbench_.activeApi()) {
                    if (formatOnSave_) triggerFormatActiveFile();
                    else api->save();
                }
            }
            if (ImGui::MenuItem("Format Active File (clang-format)")) {
                triggerFormatActiveFile();
            }
            if (ImGui::MenuItem("Lint Active File (clang-tidy)")) {
                triggerTidyActiveFile();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Command Palette...")) {
                openCommandPalette(">");
            }
            if (ImGui::MenuItem("Rescan Workspace & Toolchain")) {
                refreshToolchain();
                if (!workspaceRoot_.empty()) setWorkspaceRoot(workspaceRoot_);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Exit")) {
#ifdef _WIN32
                windowsClose();
#endif
            }
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopup("##m_build")) {
            if (ImGui::MenuItem("Configure (CMake)")) triggerConfigure();
            if (ImGui::MenuItem("Build")) triggerBuild();
            if (ImGui::MenuItem("Build & Run Selected Target")) triggerBuildAndRun();
            if (ImGui::MenuItem("Run Without Debugging")) triggerRunSelectedTarget();
            ImGui::Separator();
            if (ImGui::MenuItem("Debug (With Breakpoints)")) triggerStartDebugging(true);
            if (ImGui::MenuItem("Debug (No Breakpoints)")) triggerStartDebugging(false);
            if (ImGui::MenuItem("Add Breakpoint at Caret")) addBreakpointAtCaret();
            if (ImGui::MenuItem("Stop Debugging")) triggerStopDebugging();
            ImGui::Separator();
            if (ImGui::MenuItem("Run CTest")) triggerTest();
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopup("##m_vcs")) {
            if (ImGui::MenuItem("Workspace Studio (jj + Git)")) selectSidebar(SidebarView::Vcs);
            if (ImGui::MenuItem("GitHub Actions Runs")) {
                activeSidebar_ = SidebarView::Vcs;
                sidebarOpen_ = true;
                vcsActiveTab_ = 5;
                if (!cachedGhExe_.empty() && !actionRunsLoaded_) startAsyncActionsRefresh();
            }
            if (ImGui::MenuItem("Refresh Status & Log")) refreshVcs();
            if (vcs_.repoKind() == zd::vcs::RepoKind::GitOnly && vcs_.isJjAvailable()) {
                if (ImGui::MenuItem("Init Colocated jj")) { vcs_.initColocatedJj(); refreshVcs(); }
            }
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopup("##m_view")) {
            ImGui::MenuItem("Left Sidebar", nullptr, &sidebarOpen_);
            ImGui::MenuItem("Bottom Panel", nullptr, &bottomOpen_);
            ImGui::MenuItem("Welcome Screen", nullptr, &welcome_.visible);
            ImGui::Separator();
            if (ImGui::MenuItem("Terminal / Sessions")) openBottomTab(BottomTab::Terminal);
            if (ImGui::MenuItem("Problems")) openBottomTab(BottomTab::Problems);
            if (ImGui::MenuItem("Diff & Merge")) openBottomTab(BottomTab::Diff);
            if (ImGui::MenuItem("Tests & Sanitizers")) openBottomTab(BottomTab::Tests);
            ImGui::Separator();
            if (ImGui::MenuItem("AI Chat (Left Pane)")) {
                activeSidebar_ = SidebarView::Ai;
                sidebarOpen_ = true;
            }
            if (ImGui::MenuItem("AI API Keys & Endpoints Vault...")) {
                showApiKeyVaultModal_ = true;
            }
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopup("##m_help")) {
            if (ImGui::MenuItem("Documentation (Searchable)", "F1")) showDocsBrowserModal_ = true;
            if (ImGui::MenuItem("Keyboard Shortcuts", "Ctrl+Shift+K")) showKeybindsModal_ = true;
            if (ImGui::MenuItem("Polyglot Language Pack (26)")) {
                languagePack_.probeInstalled(opCoordinator_, &pulse_);
                showLanguagesModal_ = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("License...")) showLicenseModalMgr_ = true;
            if (ImGui::MenuItem("Check for Updates...")) {
                showUpdaterModal_ = true;
                startAsyncUpdateCheck(true);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Toolchain Status")) { activeSidebar_ = SidebarView::Toolchain; sidebarOpen_ = true; }
            if (ImGui::MenuItem("About Zero Deaths")) showAbout_ = true;
            ImGui::EndPopup();
        }

        // Quick action toolbar icons + compact target picker pill (responsive clamp for 1280px & smaller)
        const float capBtnW = 44.0f;
        const float rightControlsStart = winW - (capBtnW * 3.0f) - 120.0f;
        const auto titleExes = executableTargets();
        const float pillW = titleExes.empty() ? 0.0f : std::clamp(winW - 860.0f, 108.0f, 156.0f);
        float tx = std::max(x + 16.0f, (winW - (180.0f + pillW)) * 0.5f);
        if (tx + 170.0f + pillW < rightControlsStart) {
            if (!titleExes.empty()) {
                const int curExe = std::clamp(activeExecutableTargetIndex(), 0, static_cast<int>(titleExes.size()) - 1);
                ImGui::SetCursorPos(ImVec2(tx, 6.0f));
                ImGui::SetNextItemWidth(pillW - 8.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 3.0f));
                if (ImGui::BeginCombo("##zd_tb_target", titleExes[curExe].name.c_str())) {
                    const auto all = cmake_.targets();
                    for (const auto& exe : titleExes) {
                        if (ImGui::Selectable(exe.name.c_str(), exe.id == titleExes[curExe].id)) {
                            for (int i = 0; i < static_cast<int>(all.size()); ++i) {
                                if (all[i].id == exe.id) {
                                    selectedTargetIndex_ = i;
                                    saveState();
                                    break;
                                }
                            }
                        }
                    }
                    ImGui::EndCombo();
                }
                const ImVec2 ca = ImGui::GetItemRectMin();
                const ImVec2 cb = ImGui::GetItemRectMax();
                markClient(ca, cb);
                ImGui::PopStyleVar();
                tx += pillW;
            }

            auto tbIcon = [&](const char* id, const char* tip, auto drawFn) {
                ImGui::SetCursorPos(ImVec2(tx, 5.0f));
                const bool clicked = ImGui::InvisibleButton(id, ImVec2(28.0f, h - 10.0f));
                const ImVec2 a = ImGui::GetItemRectMin();
                const ImVec2 b = ImGui::GetItemRectMax();
                markClient(a, b);
                const bool hov = ImGui::IsItemHovered();
                if (hov) {
                    dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 22), 4.0f);
                    ImGui::SetTooltip("%s", tip);
                }
                drawFn(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), hov);
                tx += 32.0f;
                return clicked;
            };

            if (tbIcon("##qb_cfg", "Configure (CMake)", [&](ImVec2 c, bool hov) {
                    icons::drawConfigure(dl, c, 15.0f, hov ? kBone : kAsh, 1.5f);
                })) triggerConfigure();
            if (tbIcon("##qb_bld", "Build", [&](ImVec2 c, bool hov) {
                    icons::drawBuild(dl, c, 15.0f, hov ? kBone : kAsh, 1.5f);
                })) triggerBuild();
            if (tbIcon("##qb_run", "Run Without Debugging (Selected Target)", [&](ImVec2 c, bool hov) {
                    icons::drawPlay(dl, c, 14.0f, hov ? kCrimsonHot : kCrimson);
                })) triggerRunSelectedTarget();
            if (tbIcon("##qb_tst", "Run Tests (CTest)", [&](ImVec2 c, bool hov) {
                    icons::drawTestFlask(dl, c, 15.0f, hov ? kOkGreen : kAsh, 1.5f);
                })) triggerTest();
            if (tbIcon("##qb_dbg", "Debug With Breakpoints (lldb-dap)", [&](ImVec2 c, bool hov) {
                    icons::drawDebug(dl, c, 15.0f, hov ? kCrimsonHot : (dap_.isRunning() ? kOkGreen : kBone), 1.5f);
                })) {
                if (dap_.isRunning()) { activeSidebar_ = SidebarView::Debug; sidebarOpen_ = true; openBottomTab(BottomTab::DebugConsole); }
                else triggerStartDebugging(true);
            }
        }

        // Right-side layout toggles (Sidebar, NEW Terminal >_, Settings)
        float rx = winW - capBtnW * 3.0f - 108.0f;
        auto utilIcon = [&](const char* id, const char* tip, auto drawFn) {
            ImGui::SetCursorPos(ImVec2(rx, 5.0f));
            const bool clicked = ImGui::InvisibleButton(id, ImVec2(32.0f, h - 10.0f));
            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            markClient(a, b);
            const bool hov = ImGui::IsItemHovered();
            if (hov) {
                dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 22), 4.0f);
                ImGui::SetTooltip("%s", tip);
            }
            drawFn(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), hov);
            rx += 34.0f;
            return clicked;
        };

        if (utilIcon("##tb_side", "Toggle Left Sidebar", [&](ImVec2 c, bool hov) {
                icons::drawSidebarToggle(dl, c, 16.0f, (hov || sidebarOpen_) ? kBone : kAsh, sidebarOpen_);
            })) toggleSidebar();

        if (utilIcon("##tb_term_new", "Toggle Terminal / Sessions", [&](ImVec2 c, bool hov) {
                icons::drawTerminalPrompt(dl, c, 16.0f, (hov || bottomOpen_) ? kBone : kAsh,
                                          bottomOpen_ ? kCrimsonHot : kCrimson, 1.6f);
            })) {
            if (bottomOpen_ && activeBottom_ == BottomTab::Terminal) {
                bottomOpen_ = false;
            } else {
                openBottomTab(BottomTab::Terminal);
            }
        }

        if (utilIcon("##tb_settings", "Zero Deaths Settings", [&](ImVec2 c, bool hov) {
                icons::drawSettingsGear(dl, c, 15.0f, hov ? kBone : kAsh, 1.5f);
            })) {
            showSettings_ = !showSettings_;
        }

        // Native Win32 frameless window buttons (Minimize, Maximize/Restore, Close)
        float cx = winW - capBtnW * 3.0f;
        auto capBtn = [&](const char* id, bool isClose, int hitCode, auto drawGlyph) {
            ImGui::SetCursorPos(ImVec2(cx, 0.0f));
            const bool hit = ImGui::InvisibleButton(id, ImVec2(capBtnW, h));
            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
#ifdef _WIN32
            const auto part = static_cast<WindowsCaptionHit>(hitCode);
            windowsExcludeCaptionRect(a, b, part);
            const bool hov = ImGui::IsItemHovered() || windowsCaptionHover() == part;
#else
            (void)hitCode;
            const bool hov = ImGui::IsItemHovered();
#endif
            if (hov) {
                dl->AddRectFilled(a, b, isClose ? kCrimson : IM_COL32(255, 255, 255, 28));
            }
            drawGlyph(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f),
                      (hov && isClose) ? IM_COL32(255, 255, 255, 255) : kBone);
            cx += capBtnW;
            return hit;
        };

#ifdef _WIN32
        if (capBtn("##zd_min", false, static_cast<int>(WindowsCaptionHit::Min), [&](ImVec2 c, ImU32 col) {
                dl->AddLine(ImVec2(c.x - 5.5f, c.y), ImVec2(c.x + 5.5f, c.y), col, 1.3f);
            })) windowsMinimize();

        if (capBtn("##zd_max", false, static_cast<int>(WindowsCaptionHit::Max), [&](ImVec2 c, ImU32 col) {
                if (windowsIsMaximized()) {
                    dl->AddRect(ImVec2(c.x - 3.5f, c.y - 5.5f), ImVec2(c.x + 5.5f, c.y + 3.5f), col, 0.0f, 0, 1.2f);
                    dl->AddRect(ImVec2(c.x - 5.5f, c.y - 3.5f), ImVec2(c.x + 3.5f, c.y + 5.5f), col, 0.0f, 0, 1.2f);
                } else {
                    dl->AddRect(ImVec2(c.x - 5.0f, c.y - 5.0f), ImVec2(c.x + 5.0f, c.y + 5.0f), col, 0.0f, 0, 1.2f);
                }
            })) windowsToggleMaximize();

        if (capBtn("##zd_close", true, static_cast<int>(WindowsCaptionHit::Close), [&](ImVec2 c, ImU32 col) {
                dl->AddLine(ImVec2(c.x - 5.0f, c.y - 5.0f), ImVec2(c.x + 5.0f, c.y + 5.0f), col, 1.3f);
                dl->AddLine(ImVec2(c.x + 5.0f, c.y - 5.0f), ImVec2(c.x - 5.0f, c.y + 5.0f), col, 1.3f);
            })) windowsClose();
#endif
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(4);
}

void IdeShell::renderActivityRail() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float railH = vp->Size.y - kTitleBarH - kStatusBarH;
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, vp->Pos.y + kTitleBarH));
    ImGui::SetNextWindowSize(ImVec2(kRailW, railH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.039f, 0.047f, 0.063f, 1.00f));

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoDocking;

    if (ImGui::Begin("##zd_activity_rail", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        dl->AddLine(ImVec2(wp.x + kRailW - 1.0f, wp.y), ImVec2(wp.x + kRailW - 1.0f, wp.y + railH), kSteel, 1.0f);

        auto railBtn = [&](const char* id, float y, bool active, const char* tip, auto drawFn,
                           const char* badge = nullptr, ImU32 badgeBg = palette::kCrimson, bool liveDot = false) {
            ImGui::SetCursorPos(ImVec2(0.0f, y));
            const bool hit = ImGui::InvisibleButton(id, ImVec2(kRailW, 44.0f));
            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            const bool hov = ImGui::IsItemHovered();
            if (active) {
                dl->AddRectFilled(ImVec2(a.x, a.y + 7.0f), ImVec2(a.x + 3.0f, b.y - 7.0f), palette::kCrimsonHot, 2.0f);
                dl->AddRectFilledMultiColor(ImVec2(a.x + 3.0f, a.y), b,
                                            IM_COL32(212, 51, 68, 42), IM_COL32(212, 51, 68, 4),
                                            IM_COL32(212, 51, 68, 4), IM_COL32(212, 51, 68, 42));
            } else if (hov) {
                dl->AddRectFilled(ImVec2(a.x + 4.0f, a.y + 3.0f), ImVec2(b.x - 4.0f, b.y - 3.0f),
                                  IM_COL32(255, 255, 255, 16), 5.0f);
            }
            if (hov) ImGui::SetTooltip("%s", tip);
            drawFn(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), (active || hov) ? palette::kIvory : palette::kAsh);
            if (badge && badge[0] != '\0') {
                drawBadgePill(dl, ImVec2(b.x - 11.0f, a.y + 11.0f), badge, badgeBg, palette::kIvory);
            } else if (liveDot) {
                drawStatusDot(dl, ImVec2(b.x - 10.0f, a.y + 11.0f), 3.0f, palette::kEmerald, true);
            }
            return hit;
        };

        const std::string vcsBadge = vcsStatus_.empty() ? std::string{} : std::to_string(std::min<std::size_t>(99, vcsStatus_.size()));
        const std::size_t railUnread = pulse_.unreadCount();
        const std::string pulseBadge = railUnread == 0 ? std::string{} : std::to_string(std::min<std::size_t>(99, railUnread));
        const bool anySessionRunning = sessions_.hasRunningSession();

        float y = 6.0f;
        if (railBtn("##r_exp", y, sidebarOpen_ && activeSidebar_ == SidebarView::Explorer, "Explorer",
                    [&](ImVec2 c, ImU32 col) { icons::drawExplorer(dl, c, 20.0f, col); }))
            selectSidebar(SidebarView::Explorer);
        y += 44.0f;

        if (railBtn("##r_bld", y, sidebarOpen_ && activeSidebar_ == SidebarView::Build, "Build & Targets (CMake + Ninja)",
                    [&](ImVec2 c, ImU32 col) { icons::drawBuild(dl, c, 20.0f, col); }))
            selectSidebar(SidebarView::Build);
        y += 44.0f;

        if (railBtn("##r_vcs", y, sidebarOpen_ && activeSidebar_ == SidebarView::Vcs, "Git Studio (jj + Git  Ctrl+Shift+G)",
                    [&](ImVec2 c, ImU32 col) { icons::drawVcsBranch(dl, c, 20.0f, col); },
                    vcsBadge.c_str(), palette::kGold)) {
            selectSidebar(SidebarView::Vcs);
            refreshVcs();
        }
        y += 44.0f;

        if (railBtn("##r_int", y, sidebarOpen_ && activeSidebar_ == SidebarView::Intel, "Search, C++ & Intel (Ctrl+Shift+F)",
                    [&](ImVec2 c, ImU32 col) { icons::drawSearchAst(dl, c, 20.0f, col); }))
            selectSidebar(SidebarView::Intel);
        y += 44.0f;

        if (railBtn("##r_dbg", y, sidebarOpen_ && activeSidebar_ == SidebarView::Debug, "Debug (lldb-dap  F5)",
                    [&](ImVec2 c, ImU32 col) { icons::drawDebug(dl, c, 20.0f, col); },
                    nullptr, palette::kEmerald, dap_.isRunning()))
            selectSidebar(SidebarView::Debug);
        y += 44.0f;

        if (railBtn("##r_ai", y, sidebarOpen_ && activeSidebar_ == SidebarView::Ai, "AI Agents (ACP / MCP)",
                    [&](ImVec2 c, ImU32 col) { icons::drawAiDiamond(dl, c, 20.0f, col); }))
            selectSidebar(SidebarView::Ai);
        y += 44.0f;

        if (railBtn("##r_doc", y, sidebarOpen_ && activeSidebar_ == SidebarView::Extras, "Docs, Commands & Extras",
                    [&](ImVec2 c, ImU32 col) { icons::drawDocs(dl, c, 20.0f, col); }))
            selectSidebar(SidebarView::Extras);
        y += 44.0f;

        if (railBtn("##r_tc", y, sidebarOpen_ && activeSidebar_ == SidebarView::Toolchain, "Toolchain Status",
                    [&](ImVec2 c, ImU32 col) { icons::drawWrench(dl, c, 19.0f, col); }))
            selectSidebar(SidebarView::Toolchain);
        y += 44.0f;

        if (railBtn("##r_ext", y, sidebarOpen_ && activeSidebar_ == SidebarView::Extensions, "Foundry & Resolve (Extensions / Conflicts)",
                    [&](ImVec2 c, ImU32 col) { icons::drawExtensions(dl, c, 19.0f, lastPlan_.valid ? col : palette::kCrimsonHot, 1.6f); },
                    lastPlan_.valid ? nullptr : "!", palette::kCrimson))
            selectSidebar(SidebarView::Extensions);

        // Pinned bottom icons: Terminal prompt (live dot when running) + Pulse + Welcome skull
        float by = railH - 140.0f;
        if (railBtn("##r_pulse", by, bottomOpen_ && activeBottom_ == BottomTab::Notifications, "Pulse Notifications Center",
                    [&](ImVec2 c, ImU32 col) { icons::drawPulseWave(dl, c, 20.0f, railUnread > 0 ? palette::kCrimsonHot : col, 1.6f); },
                    pulseBadge.c_str(), palette::kCrimson)) {
            if (bottomOpen_ && activeBottom_ == BottomTab::Notifications) bottomOpen_ = false;
            else openBottomTab(BottomTab::Notifications);
        }
        by += 44.0f;
        if (railBtn("##r_term", by, bottomOpen_ && activeBottom_ == BottomTab::Terminal, "Terminal / TUI Sessions (Ctrl+`)",
                    [&](ImVec2 c, ImU32 col) { icons::drawTerminalPrompt(dl, c, 20.0f, col, palette::kCrimsonHot); },
                    nullptr, palette::kEmerald, anySessionRunning)) {
            if (bottomOpen_ && activeBottom_ == BottomTab::Terminal) bottomOpen_ = false;
            else openBottomTab(BottomTab::Terminal);
        }
        by += 44.0f;
        if (railBtn("##r_wel", by, welcome_.visible, "Welcome Screen",
                    [&](ImVec2 c, ImU32 col) { icons::drawMiniSkull(dl, c, 21.0f, col, kCrimson); })) {
            welcome_.visible = !welcome_.visible;
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void IdeShell::renderSidebarDrawer() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float h = vp->Size.y - kTitleBarH - kStatusBarH;
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + kRailW, vp->Pos.y + kTitleBarH));
    ImGui::SetNextWindowSize(ImVec2(sidebarW_, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.078f, 0.094f, 0.129f, 1.00f));

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoDocking;

    if (ImGui::Begin("##zd_sidebar_drawer", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        dl->AddLine(ImVec2(wp.x + sidebarW_ - 1.0f, wp.y), ImVec2(wp.x + sidebarW_ - 1.0f, wp.y + h), kSteel, 1.0f);
        ImGui::PushTextWrapPos(0.0f);

        switch (activeSidebar_) {
        case SidebarView::Explorer: renderSidebarExplorer(); break;
        case SidebarView::Build: renderSidebarBuild(); break;
        case SidebarView::Vcs: renderSidebarVcs(); break;
        case SidebarView::Intel: renderSidebarIntel(); break;
        case SidebarView::Debug: renderSidebarDebug(); break;
        case SidebarView::Ai: renderSidebarAi(); break;
        case SidebarView::Extras: renderSidebarExtras(); break;
        case SidebarView::Toolchain: renderSidebarToolchain(); break;
        case SidebarView::Extensions: renderSidebarExtensions(); break;
        }
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void IdeShell::renderSidebarExplorer() {
    drawPanelHeader("EXPLORER", workspaceRoot_.empty() ? "" : workspaceRoot_.filename().string().c_str(), palette::kCrimson);
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##zd_exp_filter", "Filter files...", explorerFilterBuf_, sizeof(explorerFilterBuf_));

    auto createNewFile = [&]() {
        if (newFileBuf_[0] == '\0' || workspaceRoot_.empty()) return;
        const auto target = (workspaceRoot_ / newFileBuf_).lexically_normal();
        auto sr = preservation_.atomicSave(target, "", "new-file");
        if (sr.ok) {
            if (workbench_.fileExplorer) workbench_.fileExplorer->fileTree.refreshFileTree();
            refreshWorkspaceFileCache();
            openFileAtLocation(target, 1, 1);
            pushToast("Created " + std::string(newFileBuf_), ToastKind::Success);
            newFileBuf_[0] = '\0';
        } else {
            pushToast("Create failed: " + sr.error, ToastKind::Error);
        }
    };
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputTextWithHint("##zd_newfile", "New file path (Enter)...", newFileBuf_, sizeof(newFileBuf_),
                                 ImGuiInputTextFlags_EnterReturnsTrue)) {
        createNewFile();
    }

    if (ImGui::SmallButton("+ File")) createNewFile();
    wrapBeforeButton(useEnhancedExplorer_ ? "Ned" : "ZD");
    if (ImGui::SmallButton(useEnhancedExplorer_ ? "Ned" : "ZD")) {
        useEnhancedExplorer_ = !useEnhancedExplorer_;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle Zero Deaths tree vs Ned tree");
    wrapBeforeButton("Open");
    if (ImGui::SmallButton("Open")) {
        if (workbench_.fileExplorer) workbench_.fileExplorer->openFolderDialog();
    }

    if (!useEnhancedExplorer_) {
        if (workbench_.fileExplorer) workbench_.fileExplorer->renderFileExplorer(-1.0f);
        return;
    }

    wrapBeforeButton("Refresh##exp_ref");
    if (ImGui::SmallButton("Refresh##exp_ref")) {
        refreshWorkspaceFileCache();
        refreshVcs();
    }
    wrapBeforeButton("H/S");
    if (ImGui::SmallButton("H/S")) switchHeaderSourceActive();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Switch Header/Source (Alt+O)");
    wrapBeforeButton("Run File");
    if (ImGui::SmallButton("Run File")) {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            runSingleFile(api->path(), false);
        }
    }
    wrapBeforeButton("Snippets");
    if (ImGui::SmallButton("Snippets")) {
        showSnippetsModal_ = true;
    }
    ImGui::Separator();

    std::string filterLow = explorerFilterBuf_;
    std::transform(filterLow.begin(), filterLow.end(), filterLow.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (explorerTreeDirty_ || filterLow != explorerLastFilter_) {
        rebuildExplorerTree(filterLow);
    }

    const bool autoExpand = !filterLow.empty();
    std::string activePathKey;
    if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
        activePathKey = fastPathKey(api->path());
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    std::function<void(const ExplorerTreeNode&)> drawNode = [&](const ExplorerTreeNode& node) {
        for (const auto& [dname, dnode] : node.dirs) {
            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth;
            if (autoExpand) flags |= ImGuiTreeNodeFlags_DefaultOpen;
            const bool open = ImGui::TreeNodeEx(("    " + dname + "##dir_" + dnode.relPath).c_str(), flags);
            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            icons::drawFolder(dl, ImVec2(a.x + 26.0f, (a.y + b.y) * 0.5f), 11.0f,
                              open ? palette::kGold : palette::kAsh, open, 1.2f);
            if (ImGui::BeginPopupContextItem(("##dctx_" + dnode.relPath).c_str())) {
                if (ImGui::MenuItem("Open Terminal Here")) {
                    auto profiles = zd::process::SessionManager::discoverShellProfiles();
                    if (!profiles.empty()) {
                        zd::process::SessionLaunchSpec spec;
                        spec.label = "Shell (" + dname + ")";
                        spec.kind = zd::process::SessionKind::Shell;
                        spec.executable = profiles[0].executable;
                        spec.args = profiles[0].args;
                        spec.workingDirectory = dnode.fullPath;
                        spec.usePseudoConsole = true;
                        selectedSessionId_ = sessions_.start(spec);
                        openBottomTab(BottomTab::Terminal);
                    }
                }
#ifdef _WIN32
                if (ImGui::MenuItem("Reveal in File Explorer")) {
                    ShellExecuteA(nullptr, "open", "explorer.exe", dnode.fullPath.string().c_str(), nullptr, SW_SHOWNORMAL);
                }
#endif
                ImGui::EndPopup();
            }
            if (open) {
                drawNode(dnode);
                ImGui::TreePop();
            }
        }
        for (const auto& fn : node.files) {
            const bool isActive = !activePathKey.empty() && fn.fastKey == activePathKey;
            auto gitIt = vcsStatusBadgeMap_.find(fn.relPath);
            const bool dirty = (gitIt != vcsStatusBadgeMap_.end());

            if (isActive) ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.831f, 0.200f, 0.267f, 0.28f));
            ImGui::PushStyleColor(ImGuiCol_Text, dirty ? palette::goldVec()
                                                       : (isActive ? palette::ivoryVec() : palette::boneVec()));
            if (ImGui::Selectable(("     " + fn.name + "##ef_" + fn.relPath).c_str(), isActive)) {
                openFileAtLocation(fn.fullPath, 1, 1);
            }
            ImGui::PopStyleColor(isActive ? 2 : 1);

            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            // Micro file-type glyph chip
            drawBadgePill(dl, ImVec2(a.x + 11.0f, (a.y + b.y) * 0.5f), fn.tag,
                          (fn.tagColor & 0x00FFFFFFu) | 0x36000000u, fn.tagColor);
            if (dirty) {
                ImU32 gCol = palette::kGold;
                if (gitIt->second.find('?') != std::string::npos) gCol = palette::kCyan;
                else if (gitIt->second.find('A') != std::string::npos) gCol = palette::kEmerald;
                else if (gitIt->second.find('D') != std::string::npos || gitIt->second.find('C') != std::string::npos) gCol = palette::kCrimsonHot;
                dl->AddText(ImVec2(b.x - 16.0f, a.y + 1.0f), gCol, gitIt->second.c_str());
            }

            if (ImGui::BeginPopupContextItem(("##ef_ctx_" + fn.relPath).c_str())) {
                renderFileContextMenu(fn.fullPath);
                ImGui::EndPopup();
            }
        }
    };

    if (beginHiddenScroll("##zd_exp_tree", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar)) {
        if (workspaceFileCache_.empty()) {
            ImGui::TextDisabled("No workspace files. Click 'Open'.");
        } else {
            drawNode(explorerTreeRoot_);
        }
    }
    endHiddenScroll();
}

void IdeShell::renderSidebarBuild() {
    ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "BUILD & TARGETS");
    ImGui::Separator();

    const auto& presets = cmake_.presets();
    if (!presets.empty()) {
        selectedPresetIndex_ = std::clamp(selectedPresetIndex_, 0, static_cast<int>(presets.size()) - 1);
        if (ImGui::BeginCombo("Preset", presets[selectedPresetIndex_].displayName.c_str())) {
            for (int i = 0; i < static_cast<int>(presets.size()); ++i) {
                if (ImGui::Selectable(presets[i].displayName.c_str(), i == selectedPresetIndex_)) {
                    selectedPresetIndex_ = i;
                    cmake_.setActivePreset(presets[i].profile.configurePreset);
                }
            }
            ImGui::EndCombo();
        }
        if (presets[selectedPresetIndex_].profile.usesSanitizers) {
            ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.25f, 1.0f), "[Sanitizer Preset]");
        }
    } else {
        ImGui::TextDisabled("No CMakePresets.json found.");
    }

    if (ImGui::Button("Configure")) triggerConfigure();
    wrapBeforeButton("Build");
    if (ImGui::Button("Build")) triggerBuild();
    wrapBeforeButton("Test");
    if (ImGui::Button("Test")) triggerTest();
    wrapBeforeButton("Build & Run");
    if (ImGui::Button("Build & Run")) triggerBuildAndRun();
    wrapBeforeButton("Run");
    if (ImGui::Button("Run")) triggerRunSelectedTarget();
    wrapBeforeButton("Debug (BP)");
    if (ImGui::Button("Debug (BP)")) triggerStartDebugging(true);
    wrapBeforeButton("Debug (No BP)");
    if (ImGui::Button("Debug (No BP)")) triggerStartDebugging(false);

    ImGui::Separator();
    const auto targets = cmake_.targets();
    ImGui::TextDisabled("Targets (%zu)", targets.size());
    for (int i = 0; i < static_cast<int>(targets.size()); ++i) {
        const std::string label = targets[i].name + " [" + targets[i].type + "]";
        if (ImGui::Selectable(label.c_str(), selectedTargetIndex_ == i)) {
            selectedTargetIndex_ = i;
        }
    }
}

void IdeShell::renderSidebarVcs() {
    ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "GIT STUDIO");
    ImGui::SameLine(std::max(80.0f, ImGui::GetContentRegionAvail().x - 54.0f));
    if (ImGui::SmallButton("Refresh")) refreshVcs();
    ImGui::Separator();

    const bool hasJj = (vcs_.repoKind() == zd::vcs::RepoKind::ColocatedJjGit ||
                        vcs_.repoKind() == zd::vcs::RepoKind::JjOnly) && vcs_.isJjAvailable();
    ImGui::Text("Mode: %s", zd::vcs::repoKindLabel(vcs_.repoKind()));
    if (vcs_.repoKind() == zd::vcs::RepoKind::GitOnly && vcs_.isJjAvailable()) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Init jj")) {
            auto r = vcs_.initColocatedJj();
            statusMessage_ = r.ok ? "Initialized colocated jj + Git" : r.stderrText;
            refreshVcs();
        }
    }

    if (vcs_.isGitAvailable() && vcs_.repoKind() != zd::vcs::RepoKind::None && !cachedGitExe_.empty()) {
        if (ImGui::SmallButton("Fetch")) launchCommandInTerminal("git fetch", cachedGitExe_, {"fetch", "--all", "--prune"});
        wrapBeforeButton("Pull");
        if (ImGui::SmallButton("Pull")) launchCommandInTerminal("git pull", cachedGitExe_, {"pull", "--rebase"});
        wrapBeforeButton("Push");
        if (ImGui::SmallButton("Push")) launchCommandInTerminal("git push", cachedGitExe_, {"push"});
    }

    ImGui::Spacing();
    // Full-text wrapping navigation pills (never truncate labels on narrow sidebars)
    const std::string changesLbl = "Changes (" + std::to_string(vcsStatus_.size()) + ")";
    const std::string branchesLbl = "Branches (" + std::to_string(vcsBranches_.size()) + ")";
    const std::string spacesLbl = "Spaces (" + std::to_string(workspaces_.size()) + ")";
    const std::string actionsLbl = actionRuns_.empty()
        ? std::string("Actions")
        : ("Actions (" + std::to_string(actionRuns_.size()) + ")");
    const char* vcsTabs[6] = {
        changesLbl.c_str(), "Graph", branchesLbl.c_str(),
        spacesLbl.c_str(), "Undo", actionsLbl.c_str()
    };
    bool anyActionActive = false, anyActionFailed = false;
    for (const auto& ar : actionRuns_) {
        if (ar.isActive()) anyActionActive = true;
        if (ar.isFailed()) anyActionFailed = true;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 5.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 5.0f);
    for (int i = 0; i < 6; ++i) {
        if (i > 0) wrapBeforeButton(vcsTabs[i]);
        const bool active = (vcsActiveTab_ == i);
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.78f, 0.20f, 0.26f, 0.90f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.28f, 0.34f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.66f, 0.16f, 0.22f, 1.00f));
            ImGui::PushStyleColor(ImGuiCol_Text, palette::ivoryVec());
        } else if (i == 5 && anyActionActive) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.32f, 0.24f, 0.08f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.42f, 0.32f, 0.11f, 1.00f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.28f, 0.20f, 0.06f, 1.00f));
            ImGui::PushStyleColor(ImGuiCol_Text, palette::goldVec());
        } else if (i == 5 && anyActionFailed) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.30f, 0.10f, 0.13f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.40f, 0.14f, 0.17f, 1.00f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.26f, 0.08f, 0.10f, 1.00f));
            ImGui::PushStyleColor(ImGuiCol_Text, palette::crimsonVec());
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.11f, 0.13f, 0.18f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.21f, 0.28f, 1.00f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14f, 0.17f, 0.23f, 1.00f));
            ImGui::PushStyleColor(ImGuiCol_Text, palette::ashVec());
        }
        const std::string btnId = std::string(vcsTabs[i]) + "##vcs_tab_" + std::to_string(i);
        if (ImGui::Button(btnId.c_str())) {
            vcsActiveTab_ = i;
            if (i == 5 && !actionRunsLoaded_ && !cachedGhExe_.empty() && !pendingActionRuns_.has_value()) {
                startAsyncActionsRefresh();
            }
        }
        ImGui::PopStyleColor(4);
    }
    ImGui::PopStyleVar(2);
    ImGui::Separator();

    if (vcsActiveTab_ == 0) {
        ImGui::InputTextMultiline("##zd_commit_msg", commitMsgBuf_, sizeof(commitMsgBuf_), ImVec2(-1, 46));
        if (ImGui::Button(hasJj ? "Describe (jj)" : "Commit") && commitMsgBuf_[0] != '\0') {
            auto r = vcs_.commitOrDescribe(commitMsgBuf_);
            if (r.ok) {
                pushToast(hasJj ? "Change described" : "Committed changes", ToastKind::Success);
                commitMsgBuf_[0] = '\0';
            } else {
                pushToast(r.stderrText.empty() ? "VCS commit failed" : r.stderrText, ToastKind::Error);
            }
            refreshVcs();
        }
        if (hasJj) {
            wrapBeforeButton("New");
            if (ImGui::Button("New")) {
                auto r = vcs_.newChange(commitMsgBuf_);
                if (r.ok) { pushToast("New jj change", ToastKind::Info); commitMsgBuf_[0] = '\0'; }
                else pushToast(r.stderrText, ToastKind::Error);
                refreshVcs();
            }
            wrapBeforeButton("Squash");
            if (ImGui::Button("Squash")) {
                auto r = vcs_.jjSquash();
                pushToast(r.ok ? "jj squash OK" : r.stderrText, r.ok ? ToastKind::Success : ToastKind::Error);
                refreshVcs();
            }
        }
        if (vcs_.isGitAvailable() && !hasJj) {
            wrapBeforeButton("Stage All");
            if (ImGui::SmallButton("Stage All")) { vcs_.stageAll(); refreshVcs(); }
            wrapBeforeButton("Unstage All");
            if (ImGui::SmallButton("Unstage All")) { vcs_.unstageAll(); refreshVcs(); }
        }

        ImGui::Separator();
        if (vcsStatus_.empty()) {
            ImGui::TextDisabled("Clean working copy.");
        }
        for (const auto& st : vcsStatus_) {
            ImVec4 col = st.conflicted ? ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
                       : st.staged     ? ImVec4(0.37f, 0.85f, 0.51f, 1.0f)
                                       : ImVec4(0.918f, 0.894f, 0.843f, 1.0f);
            ImGui::TextColored(col, "[%s]%s %s", st.code.c_str(), st.staged ? "*" : "", st.path.c_str());
            if (vcs_.isGitAvailable()) {
                if (st.staged) {
                    if (ImGui::SmallButton(("Unstage##us_" + st.path).c_str())) { vcs_.unstageFile(st.path); refreshVcs(); }
                } else {
                    if (ImGui::SmallButton(("Stage##st_" + st.path).c_str())) { vcs_.stageFile(st.path); refreshVcs(); }
                }
                wrapBeforeButton("Diff");
            }
            if (ImGui::SmallButton(("Diff##" + st.path).c_str())) openDiffForFile(st.path);
            wrapBeforeButton("Edit");
            if (ImGui::SmallButton(("Edit##" + st.path).c_str())) openFileAtLocation(vcs_.root() / st.path, 1, 1);
            wrapBeforeButton("Revert");
            if (ImGui::SmallButton(("Revert##" + st.path).c_str())) {
                const auto full = vcs_.root() / st.path;
                const std::string cur = readFileText(full);
                if (!cur.empty()) preservation_.atomicSave(full, cur, "pre-revert-backup");
                auto rr = vcs_.discardFile(st.path);
                pushToast(rr.ok ? ("Reverted " + st.path) : rr.stderrText,
                          rr.ok ? ToastKind::Warning : ToastKind::Error);
                refreshVcs();
            }
        }
    } else if (vcsActiveTab_ == 1) {
        static const ImU32 kLaneCols[] = {
            IM_COL32(224, 72, 86, 255),
            IM_COL32(95, 215, 130, 255),
            IM_COL32(100, 175, 248, 255),
            IM_COL32(240, 195, 78, 255),
            IM_COL32(195, 145, 245, 255),
        };
        const auto& entries = vcsGraphLog_.empty() ? vcsLog_ : vcsGraphLog_;
        std::vector<std::string> lanes;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (beginHiddenScroll("##zd_vcs_graph", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar)) {
            for (std::size_t row = 0; row < entries.size(); ++row) {
                const auto& e = entries[row];
                int lane = -1;
                for (int li = 0; li < static_cast<int>(lanes.size()); ++li) {
                    if (lanes[li] == e.id) { lane = li; break; }
                }
                if (lane < 0) {
                    lane = static_cast<int>(lanes.size());
                    lanes.push_back(e.id);
                }
                const ImVec2 sp = ImGui::GetCursorScreenPos();
                const float rowH = 22.0f;
                const float laneW = 11.0f;
                const int maxLanes = std::min<int>(5, std::max<int>(1, static_cast<int>(lanes.size())));
                const float graphW = 8.0f + laneW * static_cast<float>(maxLanes);

                for (int li = 0; li < maxLanes; ++li) {
                    const float lx = sp.x + 6.0f + li * laneW;
                    dl->AddLine(ImVec2(lx, sp.y), ImVec2(lx, sp.y + rowH),
                                kLaneCols[li % 5], li == lane ? 2.0f : 1.0f);
                }
                const float cx = sp.x + 6.0f + std::min(lane, 4) * laneW;
                const float cy = sp.y + rowH * 0.5f;
                dl->AddCircleFilled(ImVec2(cx, cy), e.isWorkingCopy ? 4.5f : 3.5f, kLaneCols[lane % 5]);

                if (!e.parents.empty()) {
                    lanes[lane] = e.parents[0];
                    for (std::size_t pi = 1; pi < e.parents.size() && lanes.size() < 5; ++pi) {
                        lanes.push_back(e.parents[pi]);
                    }
                } else {
                    lanes.erase(lanes.begin() + lane);
                }

                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + graphW + 4.0f);
                std::string lbl = e.id + " " + e.summary;
                if (!e.refs.empty()) lbl = "[" + e.refs + "] " + lbl;
                if (ImGui::Selectable((lbl + "##gr_" + e.id).c_str(), activeCommitDiffId_ == e.id,
                                      0, ImVec2(0, rowH - 2.0f))) {
                    openCommitDiff(e.id);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s\nAuthor: %s\nDate: %s\nClick to inspect diff",
                                      e.summary.c_str(), e.author.c_str(), e.timestamp.c_str());
                }
            }
        }
        endHiddenScroll();
    } else if (vcsActiveTab_ == 2) {
        ImGui::SetNextItemWidth(-64.0f);
        ImGui::InputTextWithHint("##zd_new_br", "New branch...", newBranchBuf_, sizeof(newBranchBuf_));
        ImGui::SameLine();
        if (ImGui::SmallButton("Create") && newBranchBuf_[0] != '\0') {
            auto r = vcs_.createBranch(newBranchBuf_);
            pushToast(r.ok ? ("Switched to " + std::string(newBranchBuf_)) : r.stderrText,
                      r.ok ? ToastKind::Success : ToastKind::Error);
            newBranchBuf_[0] = '\0';
            refreshVcs();
        }
        ImGui::Separator();
        for (const auto& b : vcsBranches_) {
            if (b.isCurrent) {
                ImGui::TextColored(ImVec4(0.37f, 0.85f, 0.51f, 1.0f), "* %s", b.name.c_str());
            } else {
                if (ImGui::Selectable((b.name + "##br_" + b.name).c_str())) {
                    auto r = vcs_.checkoutBranch(b.name);
                    pushToast(r.ok ? ("Checked out " + b.name) : r.stderrText,
                              r.ok ? ToastKind::Success : ToastKind::Error);
                    refreshVcs();
                }
            }
        }
        ImGui::Separator();
        ImGui::TextDisabled("Stash");
        ImGui::InputTextWithHint("##zd_stash_msg", "Stash message...", stashMsgBuf_, sizeof(stashMsgBuf_));
        if (ImGui::SmallButton("Stash Push")) {
            auto r = vcs_.stashPush(stashMsgBuf_);
            pushToast(r.ok ? "Stashed working changes" : r.stderrText, r.ok ? ToastKind::Info : ToastKind::Error);
            stashMsgBuf_[0] = '\0';
            refreshVcs();
        }
        wrapBeforeButton("Stash Pop");
        if (ImGui::SmallButton("Stash Pop")) {
            auto r = vcs_.stashPop();
            pushToast(r.ok ? "Popped stash" : r.stderrText, r.ok ? ToastKind::Info : ToastKind::Error);
            refreshVcs();
        }
    } else if (vcsActiveTab_ == 3) {
        for (const auto& ws : workspaces_) {
            ImGui::BulletText("%s [%s]", ws.name.c_str(), zd::vcs::workspaceRoleLabel(ws.role));
            if (ImGui::SmallButton(("Open##" + ws.name).c_str())) setWorkspaceRoot(ws.path);
            if (!ws.isPrimary) {
                wrapBeforeButton("Forget");
                if (ImGui::SmallButton(("Forget##" + ws.name).c_str())) {
                    vcs_.removeWorkspace(ws);
                    refreshVcs();
                }
            }
        }
        ImGui::Separator();
        ImGui::InputText("Name", newWsName_, sizeof(newWsName_));
        const char* roles[] = {"Primary", "Feature", "Bugfix", "Agent"};
        ImGui::Combo("Role", &newWsRole_, roles, 4);
        if (ImGui::Button("Create Isolated") && newWsName_[0] != '\0') {
            auto r = vcs_.createWorkspace(newWsName_, vcs_.root().parent_path() / newWsName_,
                                          static_cast<zd::vcs::WorkspaceRole>(newWsRole_));
            statusMessage_ = r.ok ? "Created workspace" : r.stderrText;
            newWsName_[0] = '\0';
            refreshVcs();
        }
    } else if (vcsActiveTab_ == 4) {
        if (vcs_.isJjAvailable() && ImGui::SmallButton("Undo Last jj Op")) {
            vcs_.undoLastOperation();
            refreshVcs();
        }
        for (const auto& op : vcsOpLog_) {
            ImGui::TextDisabled("%s", op.opId.c_str());
            ImGui::SameLine();
            ImGui::TextWrapped("%s", op.description.c_str());
        }
    } else if (vcsActiveTab_ == 5) {
        auto statusColor = [](const std::string& st, const std::string& conc) -> ImU32 {
            if (conc == "success") return palette::kEmerald;
            if (conc == "failure" || conc == "timed_out" || conc == "action_required" ||
                conc == "startup_failure") return palette::kCrimsonHot;
            if (st == "in_progress" || st == "queued" || st == "waiting" ||
                st == "requested" || st == "pending") return palette::kGold;
            return palette::kAsh;
        };
        auto statusBadgeText = [](const std::string& st, const std::string& conc) -> const char* {
            if (!conc.empty()) return conc.c_str();
            if (!st.empty()) return st.c_str();
            return "unknown";
        };

        if (cachedGhExe_.empty()) {
            const auto* ghTool = toolchainInv_.findTool("gh");
            const bool canAutoInstall = (ghTool && !ghTool->installManager.empty());
            ImGui::TextColored(palette::goldVec(), "GitHub CLI (gh) not detected");
            ImGui::TextWrapped("Toolchain Inventory did not find GitHub CLI (gh). It is required to visualize workflow runs, view job steps, cancel runs, and rerun failed jobs.");
            ImGui::Spacing();
            if (pendingActionOp_.has_value()) {
                ImGui::TextColored(palette::cyanVec(), "Installing GitHub CLI silently...");
            } else if (canAutoInstall) {
                if (ImGui::Button("Install GitHub CLI...")) {
                    showGhInstallPrompt_ = true;
                }
            }
            wrapBeforeButton("Rescan Toolchain");
            if (ImGui::Button("Rescan Toolchain")) {
                toolchainInv_.scan();
                if (const auto* g = toolchainInv_.findTool("gh"); g && g->found) {
                    cachedGhExe_ = g->path.string();
                    startAsyncActionsRefresh();
                } else {
                    pushToast("GitHub CLI (gh) still not found", ToastKind::Warning);
                }
            }
            wrapBeforeButton("Download Page");
            if (ImGui::Button("Download Page")) {
                openUrlInBrowser("https://cli.github.com/");
            }
        } else {
            const bool busyRuns = pendingActionRuns_.has_value();
            const bool busyOp = pendingActionOp_.has_value();
            if (ImGui::SmallButton(busyRuns ? "Loading..." : "Refresh Runs") && !busyRuns) {
                startAsyncActionsRefresh();
            }
            static const char* kActFilters[] = {"All", "Active", "Failed"};
            for (int fi = 0; fi < 3; ++fi) {
                wrapBeforeButton(kActFilters[fi]);
                const bool active = (actionFilterIdx_ == fi);
                if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.45f, 0.72f, 0.90f));
                const std::string bid = std::string(kActFilters[fi]) + "##actf_" + std::to_string(fi);
                if (ImGui::SmallButton(bid.c_str())) actionFilterIdx_ = fi;
                if (active) ImGui::PopStyleColor();
            }

            if (!actionRunsError_.empty()) {
                ImGui::Spacing();
                ImGui::TextColored(palette::crimsonVec(), "Error: %s", actionRunsError_.c_str());
                if (ImGui::SmallButton("Retry##act_retry")) startAsyncActionsRefresh();
            }

            ImGui::Separator();
            if (busyOp) {
                ImGui::TextColored(palette::goldVec(), "Executing workflow action...");
            }

            zd::extensions::WorkflowRun* selectedRun = nullptr;
            const float listH = std::max(140.0f, ImGui::GetContentRegionAvail().y * 0.44f);
            if (beginHiddenScroll("##zd_actions_runs", ImVec2(0, listH), true)) {
                int shown = 0;
                ImDrawList* dl = ImGui::GetWindowDrawList();
                for (auto& run : actionRuns_) {
                    if (actionFilterIdx_ == 1 && !run.isActive()) continue;
                    if (actionFilterIdx_ == 2 && !run.isFailed()) continue;
                    ++shown;
                    const bool isSel = (run.databaseId == selectedActionRunId_);
                    if (isSel) selectedRun = &run;

                    const ImU32 dotCol = statusColor(run.status, run.conclusion);
                    const ImVec2 p0 = ImGui::GetCursorScreenPos();
                    const float rowH = ImGui::GetTextLineHeight() * 2.15f + 8.0f;
                    const float rowW = std::max(120.0f, ImGui::GetContentRegionAvail().x);
                    if (ImGui::InvisibleButton(("##ar_" + std::to_string(run.databaseId)).c_str(),
                                               ImVec2(rowW, rowH))) {
                        selectedActionRunId_ = run.databaseId;
                        selectedRun = &run;
                        if (!run.jobsLoaded && !pendingActionJobs_.has_value()) {
                            startAsyncActionsJobs(run.databaseId);
                        }
                    }
                    const bool hov = ImGui::IsItemHovered();
                    if (isSel || hov) {
                        dl->AddRectFilled(p0, ImVec2(p0.x + rowW, p0.y + rowH),
                                          isSel ? IM_COL32(55, 68, 92, 145) : IM_COL32(36, 44, 60, 110),
                                          4.0f);
                    }
                    if (isSel) {
                        dl->AddRect(p0, ImVec2(p0.x + rowW, p0.y + rowH), dotCol, 4.0f, 0, 1.0f);
                    }
                    drawStatusDot(dl, ImVec2(p0.x + 11.0f, p0.y + rowH * 0.5f), 4.5f,
                                  dotCol, run.isActive());

                    const std::string title = run.workflowName + " #" + std::to_string(run.databaseId);
                    dl->AddText(ImVec2(p0.x + 22.0f, p0.y + 4.0f), palette::kIvory, title.c_str());

                    const std::string meta = (run.headBranch.empty() ? "" : (run.headBranch + " | ")) +
                                             std::string(statusBadgeText(run.status, run.conclusion)) +
                                             (run.headSha.size() >= 7 ? (" | " + run.headSha.substr(0, 7)) : "");
                    dl->AddText(ImVec2(p0.x + 22.0f, p0.y + 4.0f + ImGui::GetTextLineHeight() + 2.0f),
                                palette::kAsh, meta.c_str());
                    if (hov && !run.displayTitle.empty()) {
                        ImGui::SetTooltip("%s\nEvent: %s\nStatus: %s",
                                          run.displayTitle.c_str(),
                                          run.event.c_str(),
                                          statusBadgeText(run.status, run.conclusion));
                    }
                    ImGui::Spacing();
                }
                if (shown == 0) {
                    ImGui::TextDisabled(busyRuns ? "Fetching workflow runs..." : "No workflow runs match this filter.");
                }
            }
            endHiddenScroll();

            if (selectedRun) {
                ImGui::Separator();
                ImGui::TextColored(palette::ivoryVec(), "%s", selectedRun->workflowName.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("#%lld", static_cast<long long>(selectedRun->databaseId));
                if (!selectedRun->displayTitle.empty()) {
                    ImGui::TextWrapped("%s", selectedRun->displayTitle.c_str());
                }

                // Visual workflow controls
                if (selectedRun->isActive()) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.16f, 0.22f, 0.92f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.84f, 0.24f, 0.30f, 1.0f));
                    if (ImGui::SmallButton("Stop / Cancel") && !busyOp) {
                        startAsyncActionsCancel(selectedRun->databaseId);
                    }
                    ImGui::PopStyleColor(2);
                    wrapBeforeButton("Rerun Failed");
                }
                if (selectedRun->isFailed()) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.44f, 0.10f, 0.92f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.78f, 0.56f, 0.14f, 1.0f));
                    if (ImGui::SmallButton("Rerun Failed") && !busyOp) {
                        startAsyncActionsRerun(selectedRun->databaseId, true);
                    }
                    ImGui::PopStyleColor(2);
                    wrapBeforeButton("Rerun All");
                }
                if (ImGui::SmallButton("Rerun All") && !busyOp) {
                    startAsyncActionsRerun(selectedRun->databaseId, false);
                }
                wrapBeforeButton("Jobs");
                if (ImGui::SmallButton(pendingActionJobs_.has_value() ? "Loading..." : "Jobs") &&
                    !pendingActionJobs_.has_value()) {
                    startAsyncActionsJobs(selectedRun->databaseId);
                }
                wrapBeforeButton("Logs");
                if (ImGui::SmallButton("Logs")) {
                    launchCommandInTerminal("gh run log #" + std::to_string(selectedRun->databaseId),
                                            cachedGhExe_,
                                            {"run", "view", std::to_string(selectedRun->databaseId), "--log"},
                                            false);
                }
                if (!selectedRun->url.empty()) {
                    wrapBeforeButton("Web");
                    if (ImGui::SmallButton("Web")) openUrlInBrowser(selectedRun->url);
                }

                ImGui::Spacing();
                if (beginHiddenScroll("##zd_actions_jobs", ImVec2(0, 0), false,
                                      ImGuiWindowFlags_HorizontalScrollbar)) {
                    if (!selectedRun->jobsLoaded) {
                        ImGui::TextDisabled(pendingActionJobs_.has_value()
                                                ? "Loading jobs and steps..."
                                                : "Select 'Jobs' to inspect steps.");
                    } else if (selectedRun->jobs.empty()) {
                        ImGui::TextDisabled("No jobs reported for this run.");
                    }
                    ImDrawList* jdl = ImGui::GetWindowDrawList();
                    for (const auto& job : selectedRun->jobs) {
                        const ImU32 jCol = statusColor(job.status, job.conclusion);
                        int doneSteps = 0, failedSteps = 0;
                        for (const auto& s : job.steps) {
                            if (s.status == "completed") ++doneSteps;
                            if (s.conclusion == "failure" || s.conclusion == "timed_out") ++failedSteps;
                        }
                        const int totalSteps = static_cast<int>(job.steps.size());
                        const float frac = totalSteps > 0
                            ? static_cast<float>(doneSteps) / static_cast<float>(totalSteps)
                            : (job.status == "completed" ? 1.0f : 0.0f);
                        const std::string jDur = zd::extensions::ActionsStudio::formatDuration(
                            job.startedAt, job.completedAt);

                        ImGui::PushID(static_cast<int>(job.databaseId & 0x7FFFFFFF));
                        const bool autoOpen = (job.conclusion == "failure" ||
                                               job.status == "in_progress" ||
                                               selectedRun->jobs.size() == 1);
                        const std::string jHdr = job.name +
                            (jDur.empty() ? "" : ("  (" + jDur + ")")) +
                            "  [" + statusBadgeText(job.status, job.conclusion) + "]";
                        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(jCol));
                        const bool open = ImGui::TreeNodeEx(
                            jHdr.c_str(),
                            autoOpen ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None);
                        ImGui::PopStyleColor();

                        // Compact step progress bar
                        const ImVec2 bp = ImGui::GetCursorScreenPos();
                        const float barW = std::max(80.0f, ImGui::GetContentRegionAvail().x - 8.0f);
                        jdl->AddRectFilled(bp, ImVec2(bp.x + barW, bp.y + 4.0f),
                                           IM_COL32(30, 36, 48, 255), 2.0f);
                        const ImU32 fillCol = (failedSteps > 0) ? palette::kCrimsonHot : jCol;
                        jdl->AddRectFilled(bp, ImVec2(bp.x + barW * frac, bp.y + 4.0f), fillCol, 2.0f);
                        ImGui::Dummy(ImVec2(barW, 6.0f));

                        if (open) {
                            if (ImGui::SmallButton("Job Logs")) {
                                launchCommandInTerminal(
                                    "gh job " + job.name, cachedGhExe_,
                                    {"run", "view", std::to_string(selectedRun->databaseId),
                                     "--job", std::to_string(job.databaseId), "--log"},
                                    false);
                            }
                            if (!job.url.empty()) {
                                wrapBeforeButton("Open Job");
                                if (ImGui::SmallButton("Open Job")) openUrlInBrowser(job.url);
                            }
                            for (const auto& step : job.steps) {
                                const ImU32 sCol = statusColor(step.status, step.conclusion);
                                const std::string sDur = zd::extensions::ActionsStudio::formatDuration(
                                    step.startedAt, step.completedAt);
                                const ImVec2 sp = ImGui::GetCursorScreenPos();
                                drawStatusDot(jdl, ImVec2(sp.x + 6.0f, sp.y + ImGui::GetTextLineHeight() * 0.5f),
                                              3.2f, sCol, step.status == "in_progress");
                                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 16.0f);
                                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(sCol),
                                                   "%d. %s", step.number, step.name.c_str());
                                if (!sDur.empty()) {
                                    ImGui::SameLine();
                                    ImGui::TextDisabled("(%s)", sDur.c_str());
                                }
                            }
                            ImGui::TreePop();
                        }
                        ImGui::PopID();
                        ImGui::Spacing();
                    }
                }
                endHiddenScroll();
            }
        }
    }
}

void IdeShell::renderSidebarIntel() {
    ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "SEARCH, C++ & INTEL");
    ImGui::Separator();

    if (ImGui::BeginTabBar("##zd_intel_tabs")) {
        if (ImGui::BeginTabItem("Search")) {
            auto makeOpts = [&]() {
                zd::search::SearchOptions o;
                o.query = searchQueryBuf_;
                o.caseSensitive = searchCaseSensitive_;
                o.wholeWord = searchWholeWord_;
                o.useRegex = searchUseRegex_;
                o.multiline = searchMultiline_;
                o.includeGlobs = searchIncludeBuf_;
                return o;
            };

            if (searchMultiline_) {
                ImGui::InputTextMultiline("##zd_sr_q", searchQueryBuf_, sizeof(searchQueryBuf_), ImVec2(-1, 52));
                ImGui::InputTextMultiline("##zd_sr_r", searchReplaceBuf_, sizeof(searchReplaceBuf_), ImVec2(-1, 52));
            } else {
                ImGui::InputTextWithHint("##zd_sr_q", "Search query...", searchQueryBuf_, sizeof(searchQueryBuf_));
                ImGui::InputTextWithHint("##zd_sr_r", "Replace with...", searchReplaceBuf_, sizeof(searchReplaceBuf_));
            }
            ImGui::InputTextWithHint("##zd_sr_glob", "Include: *.cpp;*.hpp", searchIncludeBuf_, sizeof(searchIncludeBuf_));
            ImGui::Checkbox("Aa", &searchCaseSensitive_);
            ImGui::SameLine();
            ImGui::Checkbox("Word", &searchWholeWord_);
            ImGui::SameLine();
            ImGui::Checkbox("Regex", &searchUseRegex_);
            ImGui::SameLine();
            ImGui::Checkbox("Multi", &searchMultiline_);

            if (ImGui::Button("Find All") && searchQueryBuf_[0] != '\0') {
                searchReport_ = zd::search::WorkspaceSearch::search(workspaceRoot_, makeOpts());
                if (!searchReport_.error.empty()) {
                    pushToast(searchReport_.error, ToastKind::Error);
                } else {
                    statusMessage_ = "Found " + std::to_string(searchReport_.totalMatches) + " match(es) in " +
                                     std::to_string(searchReport_.files.size()) + " file(s)";
                }
            }
            if (!searchReport_.files.empty()) {
                ImGui::SameLine();
                if (ImGui::Button("Replace All")) {
                    auto rep = zd::search::WorkspaceSearch::replaceAllAtomic(
                        searchReport_, makeOpts(), searchReplaceBuf_, preservation_);
                    pushToast(rep.ok
                                  ? ("Replaced " + std::to_string(rep.replacementsMade) + " match(es) across " +
                                     std::to_string(rep.filesModified) + " file(s) (WAL backed up)")
                                  : rep.error,
                              rep.ok ? ToastKind::Success : ToastKind::Error);
                    searchReport_ = zd::search::WorkspaceSearch::search(workspaceRoot_, makeOpts());
                }
            }
            if (!searchReport_.error.empty()) {
                ImGui::TextColored(ImVec4(0.95f, 0.32f, 0.35f, 1.0f), "%s", searchReport_.error.c_str());
            } else if (searchReport_.filesScanned > 0) {
                ImGui::TextDisabled("%zu match(es) / %zu file(s) (scanned %zu)",
                                    searchReport_.totalMatches, searchReport_.files.size(), searchReport_.filesScanned);
            }

            if (ImGui::BeginChild("##zd_sr_results", ImVec2(0, 175.0f), true)) {
                for (const auto& f : searchReport_.files) {
                    const std::string hdr = f.relativePath + " (" + std::to_string(f.matches.size()) + ")##srf_" + f.relativePath;
                    if (ImGui::TreeNodeEx(hdr.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                        if (ImGui::SmallButton(("Replace File##rf_" + f.relativePath).c_str())) {
                            auto rep = zd::search::WorkspaceSearch::replaceInFileAtomic(
                                f.file, makeOpts(), searchReplaceBuf_, preservation_);
                            pushToast(rep.ok ? ("Replaced " + std::to_string(rep.replacementsMade) + " in " + f.relativePath)
                                             : rep.error,
                                      rep.ok ? ToastKind::Success : ToastKind::Error);
                            searchReport_ = zd::search::WorkspaceSearch::search(workspaceRoot_, makeOpts());
                            ImGui::TreePop();
                            break;
                        }
                        for (std::size_t mi = 0; mi < f.matches.size(); ++mi) {
                            const auto& m = f.matches[mi];
                            const std::string lbl = std::to_string(m.line) + ": " + m.preview + "##srm_" +
                                                    f.relativePath + "_" + std::to_string(mi);
                            if (ImGui::Selectable(lbl.c_str())) {
                                openFileAtLocation(f.file, m.line, m.column);
                            }
                        }
                        ImGui::TreePop();
                    }
                }
            }
            ImGui::EndChild();

            if (ImGui::CollapsingHeader("Multiline Edit Pad")) {
                ImGui::InputTextMultiline("##zd_ml_pad", multilineScratchBuf_, sizeof(multilineScratchBuf_), ImVec2(-1, 84));
                auto setPad = [&](const std::string& next) {
                    std::snprintf(multilineScratchBuf_, sizeof(multilineScratchBuf_), "%s", next.c_str());
                };
                if (ImGui::SmallButton("Indent")) setPad(zd::search::WorkspaceSearch::transformIndent(multilineScratchBuf_));
                ImGui::SameLine();
                if (ImGui::SmallButton("Dedent")) setPad(zd::search::WorkspaceSearch::transformDedent(multilineScratchBuf_));
                ImGui::SameLine();
                if (ImGui::SmallButton("// Toggle")) setPad(zd::search::WorkspaceSearch::transformToggleLineComment(multilineScratchBuf_));
                ImGui::SameLine();
                if (ImGui::SmallButton("Sort Uniq")) setPad(zd::search::WorkspaceSearch::transformSortUniqueLines(multilineScratchBuf_));
                ImGui::InputTextWithHint("##zd_wp", "Prefix", wrapPrefixBuf_, sizeof(wrapPrefixBuf_));
                ImGui::InputTextWithHint("##zd_ws", "Suffix", wrapSuffixBuf_, sizeof(wrapSuffixBuf_));
                if (ImGui::SmallButton("Wrap Lines")) {
                    setPad(zd::search::WorkspaceSearch::transformWrapLines(multilineScratchBuf_, wrapPrefixBuf_, wrapSuffixBuf_));
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Copy Pad")) ImGui::SetClipboardText(multilineScratchBuf_);
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("C/C++")) {
            std::filesystem::path activeFile;
            if (auto* api = workbench_.activeApi(); api && api->hasPath()) activeFile = api->path();
            if (!activeFile.empty()) {
                ImGui::TextDisabled("%s", activeFile.filename().string().c_str());
                if (ImGui::SmallButton("H/S")) switchHeaderSourceActive(activeFile);
                ImGui::SameLine();
                if (ImGui::SmallButton("Run")) runSingleFile(activeFile, false);
                ImGui::SameLine();
                if (ImGui::SmallButton("ASan")) runSingleFile(activeFile, true);
                ImGui::SameLine();
                if (ImGui::SmallButton("Dbg")) debugSingleFile(activeFile);
                if (ImGui::SmallButton("View ASM (-S -O2)")) previewCppTransform(activeFile, true);
                ImGui::SameLine();
                if (ImGui::SmallButton("Preproc (-E)")) previewCppTransform(activeFile, false);
                wrapBeforeButton("Snippets##cpp_sn");
                if (ImGui::SmallButton("Snippets##cpp_sn")) showSnippetsModal_ = true;

                const std::string activeStr = activeFile.string();
                auto* activeApiPtr = workbench_.activeApi();
                const int activeVer = activeApiPtr ? activeApiPtr->version() : 0;
                if (activeStr != cppCachePath_ || activeVer != cppCacheVersion_) {
                    const std::string src = activeApiPtr ? activeApiPtr->text() : readFileText(activeFile);
                    cppOutlineCache_ = zd::cpp::CppTools::parseOutline(src);
                    cppIncludesCache_ = zd::cpp::CppTools::parseIncludes(src);
                    cppCachePath_ = activeStr;
                    cppCacheVersion_ = activeVer;
                }
                if (ImGui::CollapsingHeader("Symbol Outline", ImGuiTreeNodeFlags_DefaultOpen)) {
                    for (const auto& sym : cppOutlineCache_) {
                        if (ImGui::Selectable(("[" + sym.kind + "] " + sym.name + " :" + std::to_string(sym.line)).c_str())) {
                            openFileAtLocation(activeFile, sym.line, 1);
                        }
                    }
                }
                if (ImGui::CollapsingHeader("Includes")) {
                    for (const auto& inc : cppIncludesCache_) {
                        const std::string txt = (inc.isSystem ? "<" : "\"") + inc.header + (inc.isSystem ? ">" : "\"");
                        if (ImGui::Selectable((txt + " :" + std::to_string(inc.line)).c_str())) {
                            openFileAtLocation(activeFile, inc.line, 1);
                        }
                    }
                }
            } else {
                ImGui::TextDisabled("Open a C/C++ file for Outline, Includes & Single-File Run.");
            }

            ImGui::Separator();
            if (ImGui::CollapsingHeader("New C++ Class Pair")) {
                ImGui::InputTextWithHint("Class", "MyWidget", newClassNameBuf_, sizeof(newClassNameBuf_));
                ImGui::InputTextWithHint("Namespace", "zd::ui", newClassNsBuf_, sizeof(newClassNsBuf_));
                ImGui::InputTextWithHint("Dir", "src", newClassDirBuf_, sizeof(newClassDirBuf_));
                if (ImGui::Button("Create .hpp + .cpp") && newClassNameBuf_[0] != '\0' && !workspaceRoot_.empty()) {
                    std::filesystem::path hpp, cpp;
                    std::string err;
                    if (zd::cpp::CppTools::createClassPair(workspaceRoot_ / newClassDirBuf_, newClassNameBuf_,
                                                           newClassNsBuf_, preservation_, hpp, cpp, &err)) {
                        refreshWorkspaceFileCache();
                        openFileAtLocation(hpp, 1, 1);
                        pushToast("Created " + hpp.filename().string() + " + " + cpp.filename().string(),
                                  ToastKind::Success);
                        newClassNameBuf_[0] = '\0';
                    } else {
                        pushToast(err, ToastKind::Error);
                    }
                }
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("AST/SCIP")) {
            ImGui::TextDisabled("ast-grep Structural Search");
            ImGui::InputText("Pattern", patternBuf_, sizeof(patternBuf_));
            ImGui::InputText("Replace", replaceBuf_, sizeof(replaceBuf_));
            if (ImGui::Button("Search AST") && patternBuf_[0] != '\0') {
                std::string err;
                astMatches_ = astGrep_.search(workspaceRoot_, patternBuf_, "cpp", &err);
                statusMessage_ = err.empty() ? ("ast-grep: " + std::to_string(astMatches_.size()) + " match(es)") : err;
            }
            if (!astMatches_.empty() && replaceBuf_[0] != '\0') {
                ImGui::SameLine();
                if (ImGui::Button("Apply Rewrite")) {
                    int applied = 0;
                    for (const auto& m : astMatches_) {
                        auto res = zd::intel::AstGrepClient::applyReplacementAtomic(m, replaceBuf_, preservation_);
                        if (res.ok) ++applied;
                    }
                    statusMessage_ = "ast-grep rewrite applied: " + std::to_string(applied) + "/" +
                                     std::to_string(astMatches_.size());
                }
            }
            for (std::size_t i = 0; i < astMatches_.size(); ++i) {
                const auto& m = astMatches_[i];
                if (ImGui::Selectable((m.file + ":" + std::to_string(m.line) + "##ag" + std::to_string(i)).c_str())) {
                    openFileAtLocation(m.file, m.line, m.column);
                }
                if (ImGui::IsItemHovered() && !m.text.empty()) {
                    ImGui::SetTooltip("%s%s%s", m.text.c_str(), replaceBuf_[0] ? "\n-> " : "", replaceBuf_[0] ? replaceBuf_ : "");
                }
            }

            ImGui::Separator();
            ImGui::TextDisabled("SCIP Symbol Index (%zu)", scip_.symbolCount());
            ImGui::InputText("Symbol", scipQueryBuf_, sizeof(scipQueryBuf_));
            for (const auto& s : scip_.findSymbols(scipQueryBuf_)) {
                if (ImGui::Selectable((s.displayName + " [" + s.kind + "]##sc" + s.symbol).c_str())) {
                    openFileAtLocation(s.file, s.line, s.column);
                }
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void IdeShell::renderSidebarDebug() {
    ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "DEBUG (lldb-dap)");
    ImGui::Separator();

    // Executable target selector
    const auto exes = executableTargets();
    if (!exes.empty()) {
        const int curExe = std::clamp(activeExecutableTargetIndex(), 0, static_cast<int>(exes.size()) - 1);
        if (ImGui::BeginCombo("Target", exes[curExe].name.c_str())) {
            const auto all = cmake_.targets();
            for (const auto& exe : exes) {
                if (ImGui::Selectable(exe.name.c_str(), exe.id == exes[curExe].id)) {
                    for (int i = 0; i < static_cast<int>(all.size()); ++i) {
                        if (all[i].id == exe.id) { selectedTargetIndex_ = i; break; }
                    }
                }
            }
            ImGui::EndCombo();
        }
    } else {
        ImGui::TextDisabled("No executable targets — run Configure.");
    }

    ImGui::Checkbox("Stop on Entry", &debugStopOnEntry_);
    if (!toolchain_.lldbDap.found) {
        ImGui::TextColored(ImVec4(0.95f, 0.70f, 0.25f, 1.0f), "lldb-dap not found.");
    } else if (!dap_.isRunning()) {
        if (ImGui::Button("Debug (BP)")) triggerStartDebugging(true);
        ImGui::SameLine();
        if (ImGui::Button("Debug (No BP)")) triggerStartDebugging(false);
        ImGui::SameLine();
        if (ImGui::Button("Run")) triggerRunSelectedTarget();
    } else {
        std::int64_t tid = 0;
        {
            std::lock_guard<std::mutex> lock(dapEventsMutex_);
            tid = activeThreadId_;
        }
        if (ImGui::SmallButton("Cont")) dap_.continueExecution(tid);
        ImGui::SameLine();
        if (ImGui::SmallButton("Pause")) dap_.pause(tid);
        ImGui::SameLine();
        if (ImGui::SmallButton("Over")) dap_.stepOver(tid);
        ImGui::SameLine();
        if (ImGui::SmallButton("Into")) dap_.stepInto(tid);
        ImGui::SameLine();
        if (ImGui::SmallButton("Out")) dap_.stepOut(tid);
        if (ImGui::SmallButton("Stop")) triggerStopDebugging();
        ImGui::SameLine();
        if (ImGui::SmallButton("Restart")) {
            const bool bp = debugUseBreakpoints_;
            triggerStopDebugging();
            triggerStartDebugging(bp);
        }
    }

    // Breakpoints section
    ImGui::Separator();
    if (ImGui::CollapsingHeader("Breakpoints", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::SmallButton("+ At Caret")) addBreakpointAtCaret();
        ImGui::InputText("File", bpFileBuf_, sizeof(bpFileBuf_));
        ImGui::InputInt("Line", &bpLineInput_);
        if (bpLineInput_ < 1) bpLineInput_ = 1;
        ImGui::InputText("Cond", bpCondBuf_, sizeof(bpCondBuf_));
        if (ImGui::SmallButton("+ Add BP") && bpFileBuf_[0] != '\0') {
            breakpoints_.push_back({bpFileBuf_, bpLineInput_, true, false, bpCondBuf_});
            if (dap_.isRunning() && debugUseBreakpoints_) syncAllBreakpoints();
            saveState();
            bpCondBuf_[0] = '\0';
        }
        int removeIdx = -1;
        bool changed = false;
        for (std::size_t i = 0; i < breakpoints_.size(); ++i) {
            auto& bp = breakpoints_[i];
            if (ImGui::Checkbox(("##bpe" + std::to_string(i)).c_str(), &bp.enabled)) changed = true;
            ImGui::SameLine();
            const std::string lbl = std::filesystem::path(bp.file).filename().string() + ":" + std::to_string(bp.line);
            if (ImGui::Selectable((lbl + "##bpj" + std::to_string(i)).c_str(), false, 0, ImVec2(140.0f, 0.0f))) {
                openFileAtLocation(bp.file, bp.line, 1);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(("x##bpr" + std::to_string(i)).c_str())) removeIdx = static_cast<int>(i);
        }
        if (removeIdx >= 0) {
            breakpoints_.erase(breakpoints_.begin() + removeIdx);
            changed = true;
        }
        if (changed) {
            saveState();
            if (dap_.isRunning() && debugUseBreakpoints_) syncAllBreakpoints();
        }
    }

    // Threads & Call Stack
    std::vector<zd::debug::ThreadInfo> threads;
    std::vector<zd::debug::StackFrameInfo> frames;
    std::int64_t curTid = 0, curFid = 0;
    {
        std::lock_guard<std::mutex> lock(dapEventsMutex_);
        threads = debugThreads_;
        frames = debugFrames_;
        curTid = activeThreadId_;
        curFid = activeFrameId_;
    }

    if (ImGui::CollapsingHeader("Threads & Call Stack", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (!threads.empty()) {
            for (const auto& t : threads) {
                if (ImGui::Selectable(("Thread #" + std::to_string(t.id) + " " + t.name).c_str(), t.id == curTid)) {
                    {
                        std::lock_guard<std::mutex> lock(dapEventsMutex_);
                        activeThreadId_ = t.id;
                    }
                    refreshDebugStoppedState(t.id);
                }
            }
        }
        for (const auto& f : frames) {
            const std::string label = f.name + "  (" +
                                      std::filesystem::path(f.sourcePath).filename().string() +
                                      ":" + std::to_string(f.line) + ")";
            if (ImGui::Selectable((label + "##fr" + std::to_string(f.id)).c_str(), f.id == curFid)) {
                {
                    std::lock_guard<std::mutex> lock(dapEventsMutex_);
                    activeFrameId_ = f.id;
                    if (!f.sourcePath.empty() && f.line > 0) {
                        pausedFile_ = f.sourcePath;
                        pausedLine_ = f.line;
                    }
                }
                if (!f.sourcePath.empty() && f.line > 0) {
                    openFileAtLocation(f.sourcePath, f.line, f.column);
                }
                refreshScopesAndWatches(f.id);
            }
        }
        if (frames.empty()) ImGui::TextDisabled("Not paused.");
    }
}

std::filesystem::path IdeShell::findZdAiSidecar() const {
#ifdef _WIN32
    const char* name = "zd-ai.exe";
#else
    const char* name = "zd-ai";
#endif
    const std::vector<std::filesystem::path> candidates = {
        std::filesystem::current_path() / "build" / "win-x64-debug" / name,
        std::filesystem::current_path() / "build" / "win-x64-release" / name,
        workspaceRoot_ / "sidecar" / "zd-ai" / "target" / "release" / name,
        workspaceRoot_ / "sidecar" / "zd-ai" / "target" / "debug" / name,
        std::filesystem::current_path() / "sidecar" / "zd-ai" / "target" / "release" / name,
        std::filesystem::current_path() / "sidecar" / "zd-ai" / "target" / "debug" / name,
        std::filesystem::current_path() / name,
    };
    std::error_code ec;
    for (const auto& p : candidates) {
        if (!p.empty() && std::filesystem::is_regular_file(p, ec)) {
            return p;
        }
    }
    return {};
}

void IdeShell::startZdAiSidecar() {
    const auto exe = findZdAiSidecar();
    if (exe.empty()) {
        pushToast("zd-ai sidecar not found — run cargo build --manifest-path sidecar/zd-ai/Cargo.toml",
                  ToastKind::Warning);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(aiChatMutex_);
        acpSessionId_.clear();
        aiWaitingReply_ = false;
    }
    if (!acp_.launchAgentProcess(exe.string(), {}, workspaceRoot_)) {
        pushToast("Failed to launch zd-ai: " + acp_.lastAgentError(), ToastKind::Error);
        return;
    }
    acp_.sendNdjson({
        {"jsonrpc", "2.0"},
        {"id", 1},
        {"method", "initialize"},
        {"params", {{"protocolVersion", 1}, {"clientCapabilities", nlohmann::json::object()}}},
    });
    pushToast("Starting zd-ai ACP sidecar...", ToastKind::Info);
}

void IdeShell::stopZdAiSidecar() {
    acp_.stopAgentProcess();
    std::lock_guard<std::mutex> lock(aiChatMutex_);
    acpSessionId_.clear();
    aiWaitingReply_ = false;
    pushToast("Stopped zd-ai sidecar", ToastKind::Info);
}

void IdeShell::renderSidebarAi() {
    if (!cliAgentsProbed_) probeAllCliAgents();

    // Top agent switcher pills (Left Pane)
    static const char* kTabNames[4] = {"AI Chat", "Antigravity", "Qoder", "Copilot"};
    static const char* kTabIds[4] = {
        zd::extensions::AiChatSuite::kExtensionId,
        zd::extensions::AiChatSuite::kAntigravityId,
        zd::extensions::AiChatSuite::kQoderId,
        zd::extensions::AiChatSuite::kCopilotId
    };
    const std::string activeAgentId = kTabIds[std::clamp(activeAiTab_, 0, 3)];
    const bool isSubCli = (activeAiTab_ >= 1);

    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(9.0f, 4.0f));
    for (int i = 0; i < 4; ++i) {
        if (i > 0) wrapBeforeButton(kTabNames[i]);
        const bool sel = (activeAiTab_ == i);
        if (sel) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.21f, 0.28f, 0.92f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.86f, 0.28f, 0.35f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, palette::ivoryVec());
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.11f, 0.13f, 0.18f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.22f, 0.30f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, palette::ashVec());
        }
        if (ImGui::SmallButton((std::string(kTabNames[i]) + "##aitab_" + std::to_string(i)).c_str())) {
            activeAiTab_ = i;
            if (i >= 1) probeAllCliAgents();
        }
        ImGui::PopStyleColor(3);
    }
    ImGui::PopStyleVar(2);
    ImGui::Separator();

    // Dynamic CLI onboarding gate for subscription-based agents (Antigravity / Qoder / Copilot).
    // Once ToS is acknowledged AND the CLI exe is validated runnable, ALL setup UI disappears.
    if (isSubCli) {
        const auto* spec = zd::extensions::AiChatSuite::findSpec(activeAgentId);
        const auto stIt = cliAgentStatus_.find(activeAgentId);
        const zd::extensions::CliAgentStatus st = (stIt != cliAgentStatus_.end())
            ? stIt->second : zd::extensions::CliAgentStatus{};
        const bool tosOk = cliTosAcked_[activeAgentId] ||
                           zd::ai::SecretVault::getBoolPref("tos_ack_" + activeAgentId, false);
        cliTosAcked_[activeAgentId] = tosOk;

        if (spec && (!st.validated || !tosOk)) {
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.14f, 0.08f, 0.09f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.86f, 0.56f, 0.18f, 0.85f));
            if (ImGui::BeginChild("##zd_cli_tos", ImVec2(-1, 96.0f), true)) {
                ImGui::TextColored(palette::goldVec(), "TERMS OF SERVICE NOTICE");
                ImGui::TextWrapped("%s", spec->tosNotice.c_str());
                bool chk = tosOk;
                if (ImGui::Checkbox("I understand & proceed at my own risk", &chk)) {
                    cliTosAcked_[activeAgentId] = chk;
                    zd::ai::SecretVault::setBoolPref("tos_ack_" + activeAgentId, chk);
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor(2);
            ImGui::PopStyleVar();
            ImGui::Spacing();

            if (!st.validated) {
                ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.08f, 0.10f, 0.14f, 0.98f));
                if (ImGui::BeginChild("##zd_cli_setup", ImVec2(-1, 0.0f), true)) {
                    ImGui::TextColored(palette::crimsonVec(), "%s CLI Not Ready", spec->displayName.c_str());
                    ImGui::TextWrapped("%s", st.error.empty() ? spec->installHint.c_str() : st.error.c_str());
                    ImGui::Spacing();
                    if (ImGui::Button("Browse Manual .exe...")) {
#ifdef _WIN32
                        char fileBuf[MAX_PATH] = {};
                        OPENFILENAMEA ofn{};
                        ofn.lStructSize = sizeof(ofn);
                        ofn.lpstrFilter = "Executables (*.exe;*.cmd;*.bat)\0*.exe;*.cmd;*.bat\0All Files (*.*)\0*.*\0";
                        ofn.lpstrFile = fileBuf;
                        ofn.nMaxFile = MAX_PATH;
                        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
                        if (GetOpenFileNameA(&ofn)) {
                            const auto res = zd::extensions::AiChatSuite::validateManualExe(*spec, fileBuf);
                            if (res.validated) {
                                cliManualPaths_[activeAgentId] = fileBuf;
                                cliAgentStatus_[activeAgentId] = res;
                                pushToast("Validated " + spec->displayName + ": " + res.version, ToastKind::Success);
                            } else {
                                pushToast("Invalid exe: " + res.error, ToastKind::Error);
                            }
                        }
#endif
                    }
                    wrapBeforeButton("Install Silently");
                    if (ImGui::Button("Install Silently")) {
                        std::string msg;
                        const bool ok = aiChatSuite_.installCliAgentSilent(activeAgentId, opCoordinator_, &pulse_, msg);
                        pushToast(msg, ok ? ToastKind::Success : ToastKind::Warning);
                        probeAllCliAgents();
                    }
                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::TextColored(palette::cyanVec(), "Manual Account Sign-In Guide");
                    ImGui::TextWrapped("%s", spec->loginGuide.c_str());
                    if (ImGui::Button("Open Sign-In Terminal")) {
                        launchCommandInTerminal(spec->displayName + " Sign-In",
                                                st.exePath.empty() ? spec->exeName : st.exePath.string(),
                                                {"auth", "login"}, false);
                    }
                    wrapBeforeButton("Refresh Status");
                    if (ImGui::Button("Refresh Status")) probeAllCliAgents();
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::PopStyleVar();
            } else {
                ImGui::TextColored(palette::emeraldVec(), "● %s validated (%s)",
                                   spec->displayName.c_str(), st.version.c_str());
                ImGui::TextDisabled("Acknowledge the notice above to enter the chat interface.");
            }
            return;
        }
    }

    // Header action bar: + New Chat, History (N), API Vault, Operation Mode pill
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
    if (ImGui::SmallButton("+ New")) startNewAiChat();
    wrapBeforeButton("History");
    const std::string histBtn = "History (" + std::to_string(archivedChats_.size()) + ")";
    if (ImGui::SmallButton(histBtn.c_str())) {
        archivedChats_ = chatHistoryStore_.listChats(currentWsHistoryKey_);
        showAiHistoryModal_ = true;
    }
    if (!isSubCli) {
        wrapBeforeButton("Keys");
        if (ImGui::SmallButton("Keys")) showApiKeyVaultModal_ = true;
    }
    wrapBeforeButton("Auto-Save");
    ImGui::Checkbox("Auto-Save##ai_as", &aiAutoSave_);
    // Operation mode toggle (YOLO / Turbo / Auto)
    const char* unrLabel = zd::extensions::AiChatSuite::unrestrictedModeLabel(activeAgentId);
    bool& unrFlag = aiUnrestrictedMode_[std::clamp(activeAiTab_, 0, 3)];
    wrapBeforeButton(unrLabel);
    if (unrFlag) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.84f, 0.24f, 0.20f, 0.92f));
        ImGui::PushStyleColor(ImGuiCol_Text, palette::ivoryVec());
    }
    if (ImGui::SmallButton(unrFlag ? (std::string(unrLabel) + ": ON").c_str()
                                   : (std::string("Mode: Default->") + unrLabel).c_str())) {
        unrFlag = !unrFlag;
        pushToast(unrFlag
                      ? (std::string(unrLabel) + " mode enabled (commands/writes/web allowed without prompts)")
                      : "Default mode enabled (writes allowed, ask for commands)",
                  unrFlag ? ToastKind::Warning : ToastKind::Info);
    }
    if (unrFlag) ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();

    // Runtime controls: ACP process OR Provider + Dynamic [live] Model Picker
    const bool running = acp_.isAgentRunning();
    std::string sessId;
    bool waiting = false;
    {
        std::lock_guard<std::mutex> lock(aiChatMutex_);
        sessId = acpSessionId_;
        waiting = aiWaitingReply_;
    }

    if (isSubCli) {
        const auto* spec = zd::extensions::AiChatSuite::findSpec(activeAgentId);
        const auto& st = cliAgentStatus_[activeAgentId];
        ImGui::TextColored(palette::emeraldVec(), "● %s %s",
                           spec ? spec->displayName.c_str() : "CLI", st.version.c_str());
        ImGui::SameLine();
        if (running) {
            if (ImGui::SmallButton("Stop ACP")) stopZdAiSidecar();
        } else if (ImGui::SmallButton("Start ACP") && spec) {
            std::vector<std::string> acpArgs;
            if (!spec->acpArgs.empty()) acpArgs.push_back(spec->acpArgs);
            if (acp_.launchAgentProcess(st.exePath.string(), acpArgs, workspaceRoot_)) {
                acp_.sendNdjson(zd::ai::AcpSessionManager::buildInitializeRequest(1));
                pushToast("Started " + spec->displayName + " ACP client", ToastKind::Success);
            } else {
                pushToast("ACP start failed: " + acp_.lastAgentError(), ToastKind::Error);
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Sign In")) {
            launchCommandInTerminal(spec->displayName + " Sign-In",
                                    st.exePath.string(), {"auth", "login"}, false);
        }
    } else {
        // Provider + Model Picker (shows pre-populated AND [live] dynamically queried models!)
        const auto& provs = aiRouter_.providers();
        const zd::ai::ProviderConfig* curProv = nullptr;
        for (const auto& p : provs) {
            if (p.id == aiSelectedProviderId_) { curProv = &p; break; }
        }
        if (!curProv && !provs.empty()) { curProv = &provs.front(); aiSelectedProviderId_ = curProv->id; }

        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.48f);
        if (ImGui::BeginCombo("##ai_prov", curProv ? curProv->displayName.c_str() : "Provider")) {
            for (const auto& p : provs) {
                const bool sel = (p.id == aiSelectedProviderId_);
                if (ImGui::Selectable(p.displayName.c_str(), sel)) {
                    aiSelectedProviderId_ = p.id;
                    aiSelectedModel_ = p.defaultModel;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (curProv && aiSelectedModel_.empty()) aiSelectedModel_ = curProv->defaultModel;
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::BeginCombo("##ai_model", aiSelectedModel_.c_str())) {
            if (curProv) {
                const std::string defLbl = curProv->defaultModel + "  [default]";
                if (ImGui::Selectable(defLbl.c_str(), aiSelectedModel_ == curProv->defaultModel)) {
                    aiSelectedModel_ = curProv->defaultModel;
                }
                if (auto it = aiLiveModels_.find(curProv->id); it != aiLiveModels_.end() && !it->second.empty()) {
                    ImGui::Separator();
                    for (const auto& lm : it->second) {
                        const std::string liveLbl = lm + "  [live]";
                        if (ImGui::Selectable(liveLbl.c_str(), aiSelectedModel_ == lm)) {
                            aiSelectedModel_ = lm;
                        }
                    }
                }
            }
            ImGui::EndCombo();
        }
        if (running) {
            ImGui::TextColored(palette::emeraldVec(), "● zd-ai sidecar online");
            ImGui::SameLine();
            if (ImGui::SmallButton("Stop")) stopZdAiSidecar();
        }
    }

    // Live ACP permission approval cards (auto-approved in YOLO/Turbo/Auto mode!)
    std::vector<AcpPermissionCard> permCards;
    {
        std::lock_guard<std::mutex> lock(aiChatMutex_);
        permCards = pendingAcpPermissions_;
    }
    int resolvedPermIdx = -1;
    for (std::size_t pi = 0; pi < permCards.size(); ++pi) {
        const auto& card = permCards[pi];
        if (unrFlag) {
            acp_.sendNdjson({
                {"jsonrpc", "2.0"}, {"id", card.rpcId},
                {"result", {{"outcome", {{"outcome", "selected"}, {"optionId", card.allowOptionId}}}}},
            });
            resolvedPermIdx = static_cast<int>(pi);
            continue;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.86f, 0.24f, 0.30f, 1.0f));
        ImGui::BeginChild(("##zd_perm_" + std::to_string(pi)).c_str(), ImVec2(0, 62.0f), true);
        ImGui::TextColored(palette::crimsonVec(), "APPROVAL REQUIRED");
        ImGui::TextWrapped("%s", card.title.c_str());
        if (ImGui::SmallButton(("Allow Once##pa" + std::to_string(pi)).c_str())) {
            acp_.sendNdjson({
                {"jsonrpc", "2.0"}, {"id", card.rpcId},
                {"result", {{"outcome", {{"outcome", "selected"}, {"optionId", card.allowOptionId}}}}},
            });
            resolvedPermIdx = static_cast<int>(pi);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(("Deny##pd" + std::to_string(pi)).c_str())) {
            acp_.sendNdjson({
                {"jsonrpc", "2.0"}, {"id", card.rpcId},
                {"result", {{"outcome", {{"outcome", "selected"}, {"optionId", card.denyOptionId}}}}},
            });
            resolvedPermIdx = static_cast<int>(pi);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
    if (resolvedPermIdx >= 0) {
        std::lock_guard<std::mutex> lock(aiChatMutex_);
        if (static_cast<std::size_t>(resolvedPermIdx) < pendingAcpPermissions_.size()) {
            pendingAcpPermissions_.erase(pendingAcpPermissions_.begin() + resolvedPermIdx);
        }
    }

    // Bubbly rounded-corner chat transcript
    const float inputReserveH = 122.0f;
    const float chatH = std::max(140.0f, ImGui::GetContentRegionAvail().y - inputReserveH);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.048f, 0.056f, 0.078f, 1.0f));
    if (beginHiddenScroll("##zd_ai_bubbles", ImVec2(0, chatH), true)) {
        if (activeChatDoc_.messages.empty()) {
            ImGui::TextDisabled("Start a conversation below. Use @ to attach file/problem/diff context.");
        }
        for (std::size_t mi = 0; mi < activeChatDoc_.messages.size(); ++mi) {
            auto& msg = activeChatDoc_.messages[mi];
            ImGui::PushID(static_cast<int>(mi));
            const float availW = std::max(120.0f, ImGui::GetContentRegionAvail().x);

            if (msg.isUser) {
                // Right-aligned user bubble (warm crimson-obsidian pill)
                const float indent = availW * 0.14f;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.24f, 0.10f, 0.13f, 0.96f));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.76f, 0.22f, 0.29f, 0.55f));
                ImGui::BeginChild("##ub", ImVec2(availW - indent - 4.0f, 0.0f),
                                  ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
                ImGui::TextColored(palette::goldVec(), "You");
                ImGui::TextWrapped("%s", msg.text.c_str());
                ImGui::EndChild();
                ImGui::PopStyleColor(2);
            } else {
                // Left-aligned assistant bubble (obsidian slate rounded card)
                const float bw = availW * 0.94f;
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.09f, 0.11f, 0.16f, 0.98f));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.24f, 0.30f, 0.42f, 0.65f));
                ImGui::BeginChild("##ab", ImVec2(bw, 0.0f),
                                  ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
                // 1. Pinned minimizable Reasoning / Thinking bubble at top of query run
                if (!msg.reasoning.empty()) {
                    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.16f, 0.14f, 0.24f, 0.95f));
                    if (ImGui::CollapsingHeader(msg.reasoningExpanded ? "Reasoning (click to minimize)"
                                                                      : "Reasoning (minimized)",
                                                msg.reasoningExpanded ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                        msg.reasoningExpanded = true;
                        ImGui::TextColored(palette::purpleVec(), "%s", msg.reasoning.c_str());
                    } else {
                        msg.reasoningExpanded = false;
                    }
                    ImGui::PopStyleColor();
                }

                ImGui::TextColored(palette::cyanVec(), "%s%s",
                                   kTabNames[std::clamp(activeAiTab_, 0, 3)],
                                   msg.modelName.empty() ? "" : ("  (" + msg.modelName + ")").c_str());

                // 2. Minimized-by-default tool / command / write bubbles
                int writeCount = 0, cmdCount = 0;
                for (std::size_t ti = 0; ti < msg.tools.size(); ++ti) {
                    auto& tb = msg.tools[ti];
                    if (tb.kind == "write") ++writeCount;
                    if (tb.kind == "command") ++cmdCount;
                    ImGui::PushID(static_cast<int>(ti));
                    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.11f, 0.13f, 0.19f, 0.95f));
                    const std::string th = "[" + tb.kind + "] " + tb.title;
                    if (ImGui::CollapsingHeader(th.c_str(), tb.expanded ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                        tb.expanded = true;
                        if (!tb.detail.empty()) ImGui::TextWrapped("%s", tb.detail.c_str());
                        if (tb.kind == "write" && !tb.targetPath.empty()) {
                            if (ImGui::SmallButton("Open Diff")) {
                                openFileDiffOnCanvas(tb.targetPath, tb.beforeText, tb.afterText);
                            }
                        }
                    } else {
                        tb.expanded = false;
                    }
                    ImGui::PopStyleColor();
                    ImGui::PopID();
                }

                // 3. Main assistant answer text
                ImGui::TextWrapped("%s", msg.text.c_str());

                // 4. End-of-query-run Summary (writes + commands only, minimized by default) + final Review button
                if (writeCount > 0 || cmdCount > 0) {
                    if (writeCount > 0) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.50f, 0.34f, 0.92f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.64f, 0.42f, 1.0f));
                        if (ImGui::SmallButton("Review")) {
                            openAiReviewAllOnCanvas(msg);
                        }
                        ImGui::PopStyleColor(2);
                        ImGui::SameLine();
                    }
                    const std::string sumHdr = "Run Summary (" + std::to_string(writeCount) + " write(s), " +
                                               std::to_string(cmdCount) + " command(s))";
                    if (ImGui::CollapsingHeader(sumHdr.c_str(),
                                                msg.summaryExpanded ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                        msg.summaryExpanded = true;
                        for (const auto& tb : msg.tools) {
                            if (tb.kind == "write" || tb.kind == "command") {
                                ImGui::BulletText("[%s] %s", tb.kind.c_str(), tb.title.c_str());
                                if (tb.kind == "write" && !tb.targetPath.empty()) {
                                    ImGui::SameLine();
                                    if (ImGui::SmallButton(("Diff##sd_" + tb.title).c_str())) {
                                        openFileDiffOnCanvas(tb.targetPath, tb.beforeText, tb.afterText);
                                    }
                                }
                            }
                        }
                    } else {
                        msg.summaryExpanded = false;
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor(2);
            }
            ImGui::Spacing();
            ImGui::PopID();
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20.0f) ImGui::SetScrollHereY(1.0f);
    }
    endHiddenScroll();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    // Context pills (@ for context)
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
    if (ImGui::SmallButton("@ Context")) ImGui::OpenPopup("##ai_ctx_popup");
    if (ImGui::BeginPopup("##ai_ctx_popup")) {
        if (ImGui::MenuItem("Active File")) {
            if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
                std::string content = readFileText(api->path());
                if (content.size() > 6000) content.resize(6000);
                aiContextAttachment_ = "\n\n[Active file: " + api->path() + "]\n```\n" + content + "\n```";
                aiContextLabel_ = std::filesystem::path(api->path()).filename().string();
            }
        }
        if (ImGui::MenuItem("Problems / Diagnostics")) {
            const auto probs = collectAllProblems();
            std::string ctx = "\n\n[Diagnostics (" + std::to_string(probs.size()) + ")]\n";
            for (std::size_t i = 0; i < std::min<std::size_t>(probs.size(), 25); ++i) {
                const auto& d = probs[i];
                ctx += "- [" + d.origin + "][" + d.severity + "] " + d.file + ":" +
                       std::to_string(d.line) + " " + d.message + "\n";
            }
            aiContextAttachment_ = std::move(ctx);
            aiContextLabel_ = std::to_string(probs.size()) + " problem(s)";
        }
        if (ImGui::MenuItem("Active Git Diff") && !activeDiffRelPath_.empty()) {
            std::string ctx = "\n\n[Diff: " + activeDiffRelPath_ + "]\n";
            for (const auto& h : activeHunks_) {
                for (const auto& l : h.lines) {
                    ctx += (l.kind == zd::diff::DiffLineKind::Added ? '+' : l.kind == zd::diff::DiffLineKind::Removed ? '-' : ' ');
                    ctx += l.text + "\n";
                }
            }
            if (ctx.size() > 6000) ctx.resize(6000);
            aiContextAttachment_ = std::move(ctx);
            aiContextLabel_ = "diff:" + activeDiffRelPath_;
        }
        ImGui::EndPopup();
    }
    if (!aiContextLabel_.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(palette::cyanVec(), "@%s", aiContextLabel_.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("x##clr_ctx")) {
            aiContextAttachment_.clear();
            aiContextLabel_.clear();
        }
    }
    ImGui::PopStyleVar();

    // Bubbly rounded typing area + Send button
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.09f, 0.11f, 0.15f, 1.0f));
    ImGui::InputTextMultiline("##ai_prompt", promptBuf_, sizeof(promptBuf_), ImVec2(-1, 58.0f));
    if (promptBuf_[0] == '@' && promptBuf_[1] == '\0') ImGui::OpenPopup("##ai_ctx_popup");
    ImGui::PopStyleColor();

    if (waiting || pendingHttp_.has_value()) {
        ImGui::TextDisabled("Thinking...");
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.21f, 0.28f, 0.95f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.28f, 0.35f, 1.0f));
        const bool sendClicked = ImGui::Button("Send Message", ImVec2(-1, 28.0f));
        ImGui::PopStyleColor(2);
        if (sendClicked && promptBuf_[0] != '\0') {
            const std::string userText = promptBuf_;
            const std::string ctxHist = zd::ai::ChatHistoryStore::buildPromptContext(activeChatDoc_);
            const std::string fullPrompt =
                (ctxHist.empty() ? "" : ("[Recent Context]\n" + ctxHist + "\n")) +
                userText + aiContextAttachment_;
            promptBuf_[0] = '\0';
            aiContextAttachment_.clear();
            aiContextLabel_.clear();

            zd::ai::ChatBubbleMessage umsg;
            umsg.isUser = true;
            umsg.agentId = activeAgentId;
            umsg.text = userText;
            activeChatDoc_.agentId = activeAgentId;
            activeChatDoc_.messages.push_back(std::move(umsg));
            saveActiveAiChat();

            if (running && !sessId.empty()) {
                const int reqId = nextAcpReqId_++;
                {
                    std::lock_guard<std::mutex> lock(aiChatMutex_);
                    aiChatHistory_.push_back({true, userText});
                    aiWaitingReply_ = true;
                    aiStreamingBubbleOpen_ = false;
                }
                acp_.sendNdjson({
                    {"jsonrpc", "2.0"}, {"id", reqId}, {"method", "session/prompt"},
                    {"params", {
                        {"sessionId", sessId},
                        {"prompt", nlohmann::json::array({{{"type", "text"}, {"text", fullPrompt}}})},
                    }},
                });
            } else {
                const zd::ai::ProviderConfig* targetProv = nullptr;
                for (const auto& p : aiRouter_.providers()) {
                    if (p.id == aiSelectedProviderId_) { targetProv = &p; break; }
                }
                if (targetProv) {
                    const zd::ai::ProviderConfig pCopy = *targetProv;
                    const std::string mdl = aiSelectedModel_.empty() ? pCopy.defaultModel : aiSelectedModel_;
                    const std::string key = zd::ai::SecretVault::loadApiKey(pCopy.id);
                    const std::string ep = zd::ai::SecretVault::loadEndpointOverride(pCopy.id);
                    pendingHttpKind_ = pCopy.kind;
                    pendingHttp_ = std::async(std::launch::async, [pCopy, mdl, fullPrompt, key, ep]() {
                        return zd::ai::AiHttpClient::sendPromptWithKey(pCopy, mdl, fullPrompt, key, ep, 45);
                    });
                    statusMessage_ = "Dispatched to " + pCopy.displayName + " (" + mdl + ")";
                }
            }
        }
    }
    ImGui::PopStyleVar();
}

void IdeShell::renderSidebarExtras() {
    ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "DOCS & EXTRAS");
    ImGui::Separator();
    ImGui::TextDisabled("Build Systems Detected:");
    for (const auto& b : detectedBuildSystems_) ImGui::BulletText("%s", b.c_str());
    ImGui::Separator();
    ImGui::TextDisabled("Dash Docsets (%zu)", docsetIndex_.size());
    ImGui::InputText("Doc Query", docQueryBuf_, sizeof(docQueryBuf_));
    for (const auto& h : zd::extras::ExtrasToolkit::searchDocsets(docsetIndex_, docQueryBuf_)) {
        ImGui::BulletText("%s (%s)", h.name.c_str(), h.docset.c_str());
    }
    ImGui::Separator();
    ImGui::InputText("Dump (.dmp)", dumpPathBuf_, sizeof(dumpPathBuf_));
    if (ImGui::SmallButton("WinDbg Args") && dumpPathBuf_[0] != '\0') {
        statusMessage_ = "windbgx -z " + std::string(dumpPathBuf_);
    }
    ImGui::Separator();
    if (ImGui::Button("Open Command Palette")) openCommandPalette(">");
}

void IdeShell::renderSidebarToolchain() {
    ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "TOOLCHAIN STATUS");
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 54.0f);
    if (ImGui::SmallButton("Refresh")) refreshToolchain();
    ImGui::Separator();
    for (const auto& t : toolchain_.all()) {
        if (t.found) {
            ImGui::TextColored(ImVec4(0.37f, 0.85f, 0.51f, 1.0f), "[OK]");
        } else {
            ImGui::TextColored(ImVec4(0.88f, 0.35f, 0.35f, 1.0f), "[--]");
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(t.displayName.c_str());
        if (ImGui::IsItemHovered() && t.found) {
            ImGui::SetTooltip("%s", t.path.generic_string().c_str());
        }
    }
}

void IdeShell::renderBottomDrawer() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float leftX = vp->Pos.x + kRailW + (sidebarOpen_ ? sidebarW_ : 0.0f);
    const float w = vp->Size.x - kRailW - (sidebarOpen_ ? sidebarW_ : 0.0f);
    const float y = vp->Pos.y + vp->Size.y - kStatusBarH - bottomH_;

    ImGui::SetNextWindowPos(ImVec2(leftX, y));
    ImGui::SetNextWindowSize(ImVec2(w, bottomH_));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.059f, 0.071f, 0.098f, 1.00f));

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoDocking;

    if (ImGui::Begin("##zd_bottom_drawer", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        dl->AddLine(wp, ImVec2(wp.x + w, wp.y), palette::kSteel, 1.0f);

        const float tabH = std::max(24.0f, ImGui::GetTextLineHeight() + 8.0f);
        bool firstTab = true;
        auto tabBtn = [&](const char* label, BottomTab tab, ImU32 dotCol = 0, bool pulseDot = false) {
            const bool active = (activeBottom_ == tab);
            const ImVec2 ls = ImGui::CalcTextSize(label);
            const float padX = dotCol ? 16.0f : 10.0f;
            const float bw = ls.x + padX + 8.0f;
            if (!firstTab) wrapSameLine(bw, 3.0f);
            firstTab = false;
            const bool clicked = ImGui::InvisibleButton(label, ImVec2(bw, tabH));
            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            const bool hov = ImGui::IsItemHovered();
            if (active) {
                dl->AddRectFilled(a, b, IM_COL32(212, 51, 68, 22), 4.0f);
                dl->AddRectFilled(ImVec2(a.x + 4.0f, b.y - 2.0f), ImVec2(b.x - 4.0f, b.y), palette::kCrimsonHot, 1.0f);
            } else if (hov) {
                dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 14), 4.0f);
            }
            float tx = a.x + 8.0f;
            if (dotCol) {
                drawStatusDot(dl, ImVec2(tx + 3.0f, (a.y + b.y) * 0.5f), 2.6f, dotCol, pulseDot);
                tx += 10.0f;
            }
            dl->AddText(ImVec2(tx, a.y + (b.y - a.y - ls.y) * 0.5f),
                        active ? palette::kIvory : (hov ? palette::kBone : palette::kAsh), label);
            if (clicked) activeBottom_ = tab;
        };

        const bool anyRunning = sessions_.hasRunningSession();
        const auto diagCount = frameProblems_.size();
        const std::string probLabel = "Problems (" + std::to_string(diagCount) + ")";
        const std::size_t unread = pulse_.unreadCount();
        const std::string pulseLabel = unread > 0 ? ("Pulse (" + std::to_string(unread) + ")") : "Pulse";
        tabBtn("Terminal / TUI", BottomTab::Terminal, anyRunning ? palette::kEmerald : 0, anyRunning);
        tabBtn(probLabel.c_str(), BottomTab::Problems, diagCount > 0 ? palette::kCrimsonHot : 0, false);
        tabBtn("Debug & Watch", BottomTab::DebugConsole, dap_.isRunning() ? palette::kGold : 0, dap_.isRunning());
        tabBtn("Diff & Merge", BottomTab::Diff);
        tabBtn("Tests & Sanitizers", BottomTab::Tests);
        tabBtn(pulseLabel.c_str(), BottomTab::Notifications, unread > 0 ? palette::kCrimsonHot : 0, unread > 0);

        wrapBeforeButton("X##zd_close_bot", 6.0f);
        if (ImGui::SmallButton("X##zd_close_bot")) bottomOpen_ = false;
        drawGlowRule(dl, wp.x, wp.x + w, ImGui::GetCursorScreenPos().y - 1.0f, IM_COL32(72, 86, 112, 180));
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::PushTextWrapPos(0.0f);

        switch (activeBottom_) {
        case BottomTab::Terminal: renderBottomTerminal(); break;
        case BottomTab::Problems: renderBottomProblems(); break;
        case BottomTab::DebugConsole: renderBottomDebugConsole(); break;
        case BottomTab::Diff: renderBottomDiff(); break;
        case BottomTab::Tests: renderBottomTests(); break;
        case BottomTab::Notifications: renderBottomNotifications(); break;
        }
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}

void IdeShell::renderBottomTerminal() {
    const auto profiles = zd::process::SessionManager::discoverShellProfiles();
    if (!profiles.empty()) {
        selectedShellProfileIdx_ = std::clamp(selectedShellProfileIdx_, 0, static_cast<int>(profiles.size()) - 1);
        ImGui::SetNextItemWidth(std::min(130.0f, ImGui::GetContentRegionAvail().x));
        if (ImGui::BeginCombo("##zd_shell_prof", profiles[selectedShellProfileIdx_].name.c_str())) {
            for (int i = 0; i < static_cast<int>(profiles.size()); ++i) {
                if (ImGui::Selectable(profiles[i].name.c_str(), i == selectedShellProfileIdx_)) {
                    selectedShellProfileIdx_ = i;
                }
            }
            ImGui::EndCombo();
        }
        wrapBeforeButton("+ Shell");
    }
    if (ImGui::SmallButton("+ Shell")) launchNewShell();
    wrapBeforeButton("TUI Mode");
    if (terminalTuiMode_) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.784f, 0.196f, 0.255f, 0.85f));
    if (ImGui::SmallButton("TUI Mode")) terminalTuiMode_ = !terminalTuiMode_;
    if (terminalTuiMode_) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Interactive VT/xterm screen & full key capture (auto-enables on alt-screen apps like ir)");
    }

    if (!cachedIrExe_.empty()) {
        auto irBtn = [&](const char* lbl, const char* cmd) {
            wrapBeforeButton(lbl);
            if (ImGui::SmallButton(lbl)) launchCommandInTerminal(lbl, cachedIrExe_, {cmd}, true);
        };
        irBtn("ir pmon", "pmon");
        irBtn("ir nettop", "nettop");
        irBtn("ir fm", "fm");
        irBtn("ir gitv", "gitv");
        irBtn("ir sysinfo", "sysinfo");
    }

    const auto list = sessions_.listSessionSummaries();
    for (const auto& s : list) {
        const std::string lbl = "#" + std::to_string(s.id) + " " + s.label;
        wrapBeforeButton(lbl.c_str());
        const bool sel = (s.id == selectedSessionId_);
        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.29f, 0.38f, 1.0f));
        if (ImGui::SmallButton(lbl.c_str())) selectedSessionId_ = s.id;
        if (sel) ImGui::PopStyleColor();
    }

    terminalTuiFocused_ = false;
    if (selectedSessionId_ == 0) {
        ImGui::TextDisabled("Click '+ Shell', launch an 'ir' TUI tool, or run Configure / Build / Test.");
        return;
    }

    auto snap = sessions_.snapshot(selectedSessionId_);
    auto scr = sessions_.screenSnapshot(selectedSessionId_);
    const bool useTui = terminalTuiMode_ || scr.altScreen;

    ImGui::TextDisabled("[%s | exit=%d | %s%s]",
                        sessionStateLabel(snap.state), snap.exitCode,
                        useTui ? "TUI" : "Log",
                        scr.altScreen ? "/ALT" : "");
    if (snap.state == zd::process::SessionState::Running) {
        wrapBeforeButton("Kill");
        if (ImGui::SmallButton("Kill")) sessions_.terminate(snap.id);
        if (useTui) {
            auto keyBtn = [&](const char* lbl, zd::process::TermKeyEvent ev) {
                wrapBeforeButton(lbl);
                if (ImGui::SmallButton(lbl)) {
                    ev.appCursorKeys = scr.appCursorKeys;
                    sessions_.writeInput(snap.id, zd::process::TerminalScreen::encodeKeyEvent(ev));
                }
            };
            keyBtn("Ctrl+C", {zd::process::TermKey::Char, 'c', true});
            keyBtn("Ctrl+S", {zd::process::TermKey::Char, 's', true});
            keyBtn("Ctrl+Q", {zd::process::TermKey::Char, 'q', true});
            keyBtn("Ctrl+Z", {zd::process::TermKey::Char, 'z', true});
            keyBtn("Ctrl+Y", {zd::process::TermKey::Char, 'y', true});
            keyBtn("Ctrl+F", {zd::process::TermKey::Char, 'f', true});
            keyBtn("Ctrl+G", {zd::process::TermKey::Char, 'g', true});
            keyBtn("Esc", {zd::process::TermKey::Escape, 0});
            keyBtn("Tab", {zd::process::TermKey::Tab, 0});
            keyBtn("q", {zd::process::TermKey::Char, 'q'});
        }
    }

    if (useTui) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float cellW = std::max(6.5f, ImGui::CalcTextSize("M").x);
        const float cellH = std::max(13.0f, ImGui::GetTextLineHeight());
        const int targetCols = std::clamp(static_cast<int>(avail.x / cellW), 24, 240);
        const int targetRows = std::clamp(static_cast<int>(std::max(60.0f, avail.y - 4.0f) / cellH), 6, 80);
        if (snap.state == zd::process::SessionState::Running &&
            (targetCols != scr.cols || targetRows != scr.rows)) {
            sessions_.resize(snap.id, targetCols, targetRows);
            scr = sessions_.screenSnapshot(snap.id);
        }

        if (ImGui::BeginChild("##zd_tui_grid", ImVec2(0, 0), true,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 boxSize(avail.x - 16.0f, std::max(60.0f, avail.y - 12.0f));
            ImGui::InvisibleButton("##zd_tui_focus", boxSize);
            const bool focused = ImGui::IsItemActive() || ImGui::IsItemFocused() ||
                                 (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows));
            if (ImGui::IsItemClicked()) {
                ImGui::SetKeyboardFocusHere(-1);
            }
            terminalTuiFocused_ = focused;

            // Subtle border indicating live keyboard capture
            dl->AddRectFilled(origin, ImVec2(origin.x + boxSize.x, origin.y + boxSize.y), IM_COL32(12, 14, 20, 255));
            if (focused) {
                dl->AddRect(origin, ImVec2(origin.x + boxSize.x, origin.y + boxSize.y), kCrimson, 2.0f, 0, 1.5f);
            }

            // Render cell grid with bounds safety, truecolor/256-color fg/bg & inverse video
            for (int r = 0; r < scr.rows; ++r) {
                const float y = origin.y + static_cast<float>(r) * cellH;
                for (int c = 0; c < scr.cols; ++c) {
                    const std::size_t cellIdx = static_cast<std::size_t>(r * scr.cols + c);
                    if (cellIdx >= scr.cells.size()) break;
                    const auto& cell = scr.cells[cellIdx];
                    const float x = origin.x + static_cast<float>(c) * cellW;
                    ImU32 fg = cell.inverse ? cell.bg : cell.fg;
                    ImU32 bg = cell.inverse ? cell.fg : cell.bg;
                    if (bg != IM_COL32(12, 14, 20, 255)) {
                        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cellW, y + cellH), bg);
                    }
                    if (!cell.utf8.empty() && cell.utf8 != " ") {
                        dl->AddText(ImVec2(x, y), fg, cell.utf8.c_str());
                    }
                    if (cell.underline) {
                        dl->AddLine(ImVec2(x, y + cellH - 1.0f), ImVec2(x + cellW, y + cellH - 1.0f), fg);
                    }
                }
            }
            if (scr.cursorVisible && scr.cursorRow >= 0 && scr.cursorRow < scr.rows &&
                scr.cursorCol >= 0 && scr.cursorCol < scr.cols) {
                const float cx = origin.x + static_cast<float>(scr.cursorCol) * cellW;
                const float cy = origin.y + static_cast<float>(scr.cursorRow) * cellH;
                dl->AddRectFilled(ImVec2(cx, cy), ImVec2(cx + cellW, cy + cellH),
                                  focused ? IM_COL32(234, 228, 215, 130) : IM_COL32(142, 138, 128, 80));
            }

            // Capture ALL interactive keypresses for TUI apps (ir edit, nettop, pmon, fm, gitv, etc.)
            if (focused && snap.state == zd::process::SessionState::Running) {
                ImGuiIO& io = ImGui::GetIO();
                const bool ctrl = io.KeyCtrl;
                const bool shift = io.KeyShift;
                const bool alt = io.KeyAlt;

                auto send = [&](zd::process::TermKey k, std::uint32_t cp = 0) {
                    zd::process::TermKeyEvent ev;
                    ev.key = k;
                    ev.codepoint = cp;
                    ev.ctrl = ctrl;
                    ev.shift = shift;
                    ev.alt = alt;
                    ev.appCursorKeys = scr.appCursorKeys;
                    const std::string bytes = zd::process::TerminalScreen::encodeKeyEvent(ev);
                    if (!bytes.empty()) sessions_.writeInput(snap.id, bytes);
                };

                // Clipboard paste on Ctrl+V
                if (ctrl && !alt && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
                    if (const char* clip = ImGui::GetClipboardText()) {
                        sessions_.writeInput(snap.id, clip);
                    }
                } else {
                    static const struct { ImGuiKey imgui; zd::process::TermKey term; } kMap[] = {
                        {ImGuiKey_Enter, zd::process::TermKey::Enter},
                        {ImGuiKey_KeypadEnter, zd::process::TermKey::Enter},
                        {ImGuiKey_Escape, zd::process::TermKey::Escape},
                        {ImGuiKey_Tab, zd::process::TermKey::Tab},
                        {ImGuiKey_Backspace, zd::process::TermKey::Backspace},
                        {ImGuiKey_Delete, zd::process::TermKey::Delete},
                        {ImGuiKey_Insert, zd::process::TermKey::Insert},
                        {ImGuiKey_UpArrow, zd::process::TermKey::Up},
                        {ImGuiKey_DownArrow, zd::process::TermKey::Down},
                        {ImGuiKey_LeftArrow, zd::process::TermKey::Left},
                        {ImGuiKey_RightArrow, zd::process::TermKey::Right},
                        {ImGuiKey_Home, zd::process::TermKey::Home},
                        {ImGuiKey_End, zd::process::TermKey::End},
                        {ImGuiKey_PageUp, zd::process::TermKey::PageUp},
                        {ImGuiKey_PageDown, zd::process::TermKey::PageDown},
                        {ImGuiKey_F1, zd::process::TermKey::F1},
                        {ImGuiKey_F2, zd::process::TermKey::F2},
                        {ImGuiKey_F3, zd::process::TermKey::F3},
                        {ImGuiKey_F4, zd::process::TermKey::F4},
                        {ImGuiKey_F5, zd::process::TermKey::F5},
                        {ImGuiKey_F6, zd::process::TermKey::F6},
                        {ImGuiKey_F7, zd::process::TermKey::F7},
                        {ImGuiKey_F8, zd::process::TermKey::F8},
                        {ImGuiKey_F9, zd::process::TermKey::F9},
                        {ImGuiKey_F10, zd::process::TermKey::F10},
                        {ImGuiKey_F11, zd::process::TermKey::F11},
                        {ImGuiKey_F12, zd::process::TermKey::F12},
                    };
                    for (const auto& km : kMap) {
                        if (ImGui::IsKeyPressed(km.imgui, true)) {
                            send(km.term);
                        }
                    }

                    // Ctrl+A..Z control codes (Ctrl+C, Ctrl+S, Ctrl+Q, Ctrl+Z, Ctrl+Y, Ctrl+X, Ctrl+F, Ctrl+G...)
                    if (ctrl) {
                        for (int k = 0; k < 26; ++k) {
                            const ImGuiKey ik = static_cast<ImGuiKey>(ImGuiKey_A + k);
                            if (ImGui::IsKeyPressed(ik, true)) {
                                send(zd::process::TermKey::Char, static_cast<std::uint32_t>('a' + k));
                            }
                        }
                    } else {
                        for (int i = 0; i < io.InputQueueCharacters.Size; ++i) {
                            const std::uint32_t cp = io.InputQueueCharacters[i];
                            if (cp >= 0x20) {
                                send(zd::process::TermKey::Char, cp);
                            }
                        }
                    }
                    io.InputQueueCharacters.resize(0);
                }
            }
        }
        ImGui::EndChild();
        return;
    }

    if (beginHiddenScroll("##zd_term_log", ImVec2(0, -std::max(32.0f, ImGui::GetFrameHeightWithSpacing() + 4.0f)), true)) {
        for (const auto& line : snap.lines) {
            const auto segs = zd::process::AnsiParser::parseLine(line);
            if (segs.empty()) {
                ImGui::TextUnformatted("");
                continue;
            }
            for (std::size_t si = 0; si < segs.size(); ++si) {
                const auto& seg = segs[si];
                if (si > 0) ImGui::SameLine(0.0f, 0.0f);
                if (seg.hasColor) ImGui::PushStyleColor(ImGuiCol_Text, static_cast<ImU32>(seg.rgba));
                ImGui::TextUnformatted(seg.text.c_str());
                if (seg.hasColor) ImGui::PopStyleColor();
            }
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
    }
    endHiddenScroll();
    if (snap.state == zd::process::SessionState::Running) {
        ImGui::SetNextItemWidth(-120.0f);
        if (ImGui::InputText("##zd_term_in", sessionInputBuf_, sizeof(sessionInputBuf_),
                             ImGuiInputTextFlags_EnterReturnsTrue)) {
            sessions_.writeInput(snap.id, std::string(sessionInputBuf_) + "\r\n");
            sessionInputBuf_[0] = '\0';
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Send")) {
            sessions_.writeInput(snap.id, std::string(sessionInputBuf_) + "\r\n");
            sessionInputBuf_[0] = '\0';
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Ctrl+C")) {
            sessions_.writeInput(snap.id, "\x03");
        }
    }
}

std::vector<IdeShell::UnifiedProblem> IdeShell::collectAllProblems() const {
    std::vector<UnifiedProblem> out;
    for (const auto& d : cmake_.diagnostics()) {
        out.push_back({"build", d.severity, d.file, d.line, d.column, d.code, d.message});
    }
    for (const auto& d : tidyDiagnostics_) {
        const std::string sev = (d.severity == "note") ? "info" : d.severity;
        out.push_back({"tidy", sev, d.file, d.line, d.column, d.check, d.message});
    }
#if NED_ENABLE_LSP
    if (workbench_.lspClient) {
        auto* api = const_cast<Workbench&>(workbench_).activeApi();
        if (api && api->hasPath()) {
            const std::string docPath = api->path();
            for (const auto& item : workbench_.lspClient->diagnostics().forDocument(docPath)) {
                const char* sev = "info";
                if (item.severity == 1) sev = "error";
                else if (item.severity == 2) sev = "warning";
                else if (item.severity == 4) sev = "hint";
                out.push_back({"clangd", sev, docPath, item.startLine + 1,
                               item.startCharacter + 1, item.source, item.message});
            }
        }
    }
#endif
    return out;
}

void IdeShell::renderBottomProblems() {
    const auto& diags = frameProblems_;
    int nErr = 0, nWarn = 0, nInfo = 0;
    for (const auto& d : diags) {
        if (d.severity == "error") ++nErr;
        else if (d.severity == "warning") ++nWarn;
        else ++nInfo;
    }

    auto sevPill = [&](const char* lbl, int val, ImVec4 activeCol, bool isFirst = false) {
        if (!isFirst) wrapBeforeButton(lbl);
        const bool active = (problemSeverityFilter_ == val);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, activeCol);
        if (ImGui::SmallButton(lbl)) problemSeverityFilter_ = val;
        if (active) ImGui::PopStyleColor();
    };
    sevPill(("All (" + std::to_string(diags.size()) + ")").c_str(), -1, palette::crimsonVec(0.85f), true);
    sevPill(("Errors (" + std::to_string(nErr) + ")").c_str(), 0, palette::crimsonVec(0.9f));
    sevPill(("Warnings (" + std::to_string(nWarn) + ")").c_str(), 1, palette::goldVec(0.75f));
    sevPill(("Info (" + std::to_string(nInfo) + ")").c_str(), 2, palette::blueVec(0.70f));

    if (!diags.empty()) {
        wrapBeforeButton("Copy All");
        if (ImGui::SmallButton("Copy All")) {
            std::ostringstream oss;
            for (const auto& d : diags) {
                oss << "[" << d.origin << "][" << d.severity << "] " << d.file << ":" << d.line << " " << d.message << "\n";
            }
            ImGui::SetClipboardText(oss.str().c_str());
            pushToast("Copied diagnostics to clipboard", ToastKind::Info);
        }
    }

    if (diags.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(palette::emeraldVec(), "● Zero build, clangd, or clang-tidy problems.");
        return;
    }
    if (beginHiddenScroll("##zd_probs", ImVec2(0, 0), true)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (std::size_t i = 0; i < diags.size(); ++i) {
            const auto& d = diags[i];
            if (problemSeverityFilter_ == 0 && d.severity != "error") continue;
            if (problemSeverityFilter_ == 1 && d.severity != "warning") continue;
            if (problemSeverityFilter_ == 2 && (d.severity == "error" || d.severity == "warning")) continue;

            ImU32 stripe = palette::kIceBlue;
            ImVec4 col = palette::blueVec();
            if (d.severity == "error") { stripe = palette::kCrimsonHot; col = palette::crimsonVec(); }
            else if (d.severity == "warning") { stripe = palette::kGold; col = palette::goldVec(); }
            else if (d.severity == "hint") { stripe = palette::kAsh; col = palette::ashVec(); }

            ImGui::PushStyleColor(ImGuiCol_Text, col);
            const std::string label = "  [" + d.origin + "] " +
                                      std::filesystem::path(d.file).filename().string() + ":" +
                                      std::to_string(d.line) +
                                      (d.code.empty() ? "" : (" " + d.code)) +
                                      "  " + d.message + "##p" + std::to_string(i);
            if (ImGui::Selectable(label.c_str())) {
                openFileAtLocation(d.file, d.line, d.column);
            }
            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            dl->AddRectFilled(ImVec2(a.x, a.y + 1.0f), ImVec2(a.x + 3.0f, b.y - 1.0f), stripe, 1.0f);
            ImGui::PopStyleColor();
        }
    }
    endHiddenScroll();
}

void IdeShell::renderBottomDiff() {
    if (!activeCommitDiffId_.empty() && activeDiffRelPath_.empty()) {
        ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.30f, 1.0f), "Commit: %s", activeCommitDiffId_.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy Diff")) ImGui::SetClipboardText(activeCommitDiffText_.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) { activeCommitDiffId_.clear(); activeCommitDiffText_.clear(); }
        if (ImGui::BeginChild("##zd_commit_diff_scroll", ImVec2(0, 0), true)) {
            std::istringstream iss(activeCommitDiffText_);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line[0] == '+' && (line.size() < 2 || line[1] != '+')) {
                    ImGui::TextColored(ImVec4(0.37f, 0.85f, 0.51f, 1.0f), "%s", line.c_str());
                } else if (!line.empty() && line[0] == '-' && (line.size() < 2 || line[1] != '-')) {
                    ImGui::TextColored(ImVec4(0.95f, 0.32f, 0.35f, 1.0f), "%s", line.c_str());
                } else if (line.rfind("@@", 0) == 0 || line.rfind("diff --git", 0) == 0) {
                    ImGui::TextColored(ImVec4(0.48f, 0.76f, 1.0f, 1.0f), "%s", line.c_str());
                } else {
                    ImGui::TextUnformatted(line.c_str());
                }
            }
        }
        ImGui::EndChild();
        return;
    }

    ImGui::Text("File: %s", activeDiffRelPath_.empty() ? "(select a file in Git Studio)" : activeDiffRelPath_.c_str());
    ImGui::SameLine();
    int mode = static_cast<int>(diffMode_);
    bool modeChanged = ImGui::RadioButton("Line", &mode, 0);
    ImGui::SameLine();
    modeChanged |= ImGui::RadioButton("diffmantic", &mode, 1);
    ImGui::SameLine();
    modeChanged |= ImGui::RadioButton("difftastic", &mode, 2);
    if (modeChanged) {
        diffMode_ = static_cast<zd::diff::DiffMode>(mode);
        if (!activeDiffRelPath_.empty()) openDiffForFile(activeDiffRelPath_);
    }
    if (!activeDiffRelPath_.empty()) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Open in Canvas")) openDiffForFile(activeDiffRelPath_);
    }
    if (ImGui::BeginChild("##zd_diff_scroll", ImVec2(0, 0), true)) {
        if (!activeConflicts_.empty() && !activeDiffRelPath_.empty()) {
            ImGui::TextColored(ImVec4(0.95f, 0.32f, 0.35f, 1.0f),
                               "MERGE CONFLICTS (%zu) — resolve atomically (WAL backed up)",
                               activeConflicts_.size());
            const auto fullPath = vcs_.root() / activeDiffRelPath_;
            for (std::size_t ci = 0; ci < activeConflicts_.size(); ++ci) {
                const auto& c = activeConflicts_[ci];
                ImGui::PushID(static_cast<int>(ci));
                ImGui::TextDisabled("Conflict #%zu (lines %d-%d: %s vs %s)",
                                    ci + 1, c.startLine + 1, c.endLine,
                                    c.oursLabel.c_str(), c.theirsLabel.c_str());
                auto resolveBtn = [&](const char* label, zd::diff::ConflictResolution res) {
                    if (ImGui::SmallButton(label)) {
                        auto sr = zd::diff::DiffEngine::resolveConflictAtomic(fullPath, ci, res, preservation_);
                        if (sr.ok) {
                            pushToast(std::string("Resolved conflict #") + std::to_string(ci + 1), ToastKind::Success);
                            openDiffForFile(activeDiffRelPath_);
                            if (workbench_.fileExplorer) {
                                workbench_.fileExplorer->loadFileContent(fullPath.string());
                            }
                            refreshVcs();
                        } else {
                            pushToast("Resolve failed: " + sr.error, ToastKind::Error);
                        }
                    }
                };
                resolveBtn("Accept Ours", zd::diff::ConflictResolution::Ours);
                ImGui::SameLine();
                resolveBtn("Accept Theirs", zd::diff::ConflictResolution::Theirs);
                if (c.hasBase) {
                    ImGui::SameLine();
                    resolveBtn("Accept Base", zd::diff::ConflictResolution::Base);
                }
                ImGui::SameLine();
                resolveBtn("Accept Both", zd::diff::ConflictResolution::Both);
                ImGui::PopID();
            }
            ImGui::Separator();
        }
        if (diffMode_ == zd::diff::DiffMode::LineDiff) {
            for (const auto& h : activeHunks_) {
                ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.0f, 1.0f), "@@ -%d,%d +%d,%d @@",
                                   h.oldStart, h.oldCount, h.newStart, h.newCount);
                for (const auto& l : h.lines) {
                    if (l.kind == zd::diff::DiffLineKind::Added)
                        ImGui::TextColored(ImVec4(0.37f, 0.85f, 0.51f, 1.0f), "+ %s", l.text.c_str());
                    else if (l.kind == zd::diff::DiffLineKind::Removed)
                        ImGui::TextColored(ImVec4(0.95f, 0.35f, 0.35f, 1.0f), "- %s", l.text.c_str());
                    else
                        ImGui::TextUnformatted(("  " + l.text).c_str());
                }
            }
        } else if (diffMode_ == zd::diff::DiffMode::DiffmanticAst) {
            const auto sum = zd::diff::DiffEngine::summarizeAstDiff(activeAstDiff_);
            ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f),
                               "AST Summary: +%zu  -%zu  ~%zu  moved:%zu  renamed:%zu  other:%zu",
                               sum.added, sum.removed, sum.modified, sum.moved, sum.renamed, sum.other);
            ImGui::Separator();
            for (const auto& e : activeAstDiff_) {
                if (!e.detail.empty()) {
                    ImGui::BulletText("[%s] %s (%s)  %s", zd::diff::astChangeKindLabel(e.kind),
                                      e.symbol.c_str(), e.nodeType.c_str(), e.detail.c_str());
                } else {
                    ImGui::BulletText("[%s] %s (%d -> %d)", zd::diff::astChangeKindLabel(e.kind),
                                      e.symbol.c_str(), e.oldLine, e.newLine);
                }
            }
        } else {
            ImGui::TextUnformatted(activeDifftasticText_.c_str());
        }
    }
    ImGui::EndChild();
}

void IdeShell::renderBottomTests() {
    if (toolchain_.tracyCapture.found) {
        if (ImGui::SmallButton("Capture Tracy (10s)")) {
            const auto outTrace = workspaceRoot_ / ".zerodeaths" / "capture.tracy";
            std::filesystem::create_directories(outTrace.parent_path());
            zd::process::SessionLaunchSpec spec;
            spec.label = "Tracy";
            spec.kind = zd::process::SessionKind::Tool;
            spec.executable = toolchain_.tracyCapture.path.string();
            spec.args = zd::quality::QualityTools::buildTracyCaptureArgs(outTrace, 8086, 10);
            spec.workingDirectory = workspaceRoot_;
            selectedSessionId_ = sessions_.start(spec);
            openBottomTab(BottomTab::Terminal);
        }
        ImGui::SameLine();
    }
    if (ImGui::SmallButton("Run CTest")) triggerTest();
    if (!ctestResults_.empty()) {
        int passCount = 0;
        for (const auto& r : ctestResults_) {
            if (r.passed) ++passCount;
        }
        const float frac = static_cast<float>(passCount) / static_cast<float>(std::max<std::size_t>(1, ctestResults_.size()));
        const bool allPass = (passCount == static_cast<int>(ctestResults_.size()));
        ImGui::SameLine();
        ImGui::Checkbox("Failed Only", &testsFailedOnly_);
        ImGui::SameLine();
        if (!allPass && toolchain_.ctest.found && ImGui::SmallButton("Re-run Failed")) {
            zd::process::SessionLaunchSpec spec;
            spec.label = "CTest (Failed)";
            spec.kind = zd::process::SessionKind::Test;
            spec.executable = toolchain_.ctest.path.string();
            spec.args = {"--test-dir", cmake_.activeBuildDir().string(), "--rerun-failed", "--output-on-failure"};
            spec.workingDirectory = workspaceRoot_;
            lastTestSid_ = sessions_.start(spec);
            selectedSessionId_ = lastTestSid_;
            openBottomTab(BottomTab::Terminal);
        }
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, allPass ? palette::emeraldVec() : palette::crimsonVec());
        ImGui::ProgressBar(frac, ImVec2(140.0f, 14.0f),
                           (std::to_string(passCount) + "/" + std::to_string(ctestResults_.size())).c_str());
        ImGui::PopStyleColor();
        if (ImGui::BeginChild("##zd_ctest_tree", ImVec2(0, 92.0f), true)) {
            for (const auto& r : ctestResults_) {
                if (testsFailedOnly_ && r.passed) continue;
                ImGui::TextColored(r.passed ? palette::emeraldVec() : palette::crimsonVec(),
                                   "%s", r.passed ? "[PASS]" : "[FAIL]");
                ImGui::SameLine();
                ImGui::Text("%s  (%.2fs)", r.name.c_str(), r.timeSeconds);
                ImGui::SameLine();
                if (ImGui::SmallButton(("Run##ct_" + r.name).c_str()) && toolchain_.ctest.found) {
                    zd::process::SessionLaunchSpec spec;
                    spec.label = "CTest:" + r.name;
                    spec.kind = zd::process::SessionKind::Test;
                    spec.executable = toolchain_.ctest.path.string();
                    spec.args = {"--test-dir", cmake_.activeBuildDir().string(), "--output-on-failure", "-R", "^" + r.name + "$"};
                    spec.workingDirectory = workspaceRoot_;
                    lastTestSid_ = sessions_.start(spec);
                    selectedSessionId_ = lastTestSid_;
                    openBottomTab(BottomTab::Terminal);
                }
                if (!r.passed && !r.failureMessage.empty()) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("%s", r.failureMessage.c_str());
                }
            }
        }
        ImGui::EndChild();
    }
    ImGui::InputTextMultiline("##zd_san", sanitizerInputBuf_, sizeof(sanitizerInputBuf_), ImVec2(-1, 56));
    if (ImGui::SmallButton("Parse Sanitizer Log")) {
        sanitizerReports_ = zd::quality::QualityTools::parseSanitizerReports(sanitizerInputBuf_);
    }
    for (const auto& rep : sanitizerReports_) {
        for (std::size_t i = 0; i < rep.frames.size(); ++i) {
            const auto& f = rep.frames[i];
            if (ImGui::Selectable(("[" + rep.sanitizer + "] #" + std::to_string(f.index) + " " +
                                   f.function + " " + f.file + ":" + std::to_string(f.line) +
                                   "##sf" + std::to_string(i)).c_str())) {
                openFileAtLocation(f.file, f.line, f.column);
            }
        }
    }
}

void IdeShell::renderBottomDebugConsole() {
    std::vector<zd::debug::ScopeInfo> scopes;
    std::unordered_map<std::int64_t, std::vector<zd::debug::VariableInfo>> vars;
    std::vector<zd::debug::WatchEntry> watches;
    std::vector<std::string> consoleLines;
    std::int64_t frameId = 0;
    std::int64_t tid = 0;
    bool paused = false;
    std::string pFile;
    int pLine = 0;
    {
        std::lock_guard<std::mutex> lock(dapEventsMutex_);
        scopes = debugScopes_;
        vars = debugVariables_;
        watches = watchResults_;
        consoleLines = debugConsoleLines_;
        frameId = activeFrameId_;
        tid = activeThreadId_;
        paused = debugPaused_;
        pFile = pausedFile_;
        pLine = pausedLine_;
    }

    if (paused && pLine > 0) {
        ImGui::TextColored(ImVec4(0.97f, 0.80f, 0.34f, 1.0f), "PAUSED  %s:%d",
                           std::filesystem::path(pFile).filename().string().c_str(), pLine);
        ImGui::SameLine(0.0f, 12.0f);
        if (ImGui::SmallButton("Cont (F5)")) dap_.continueExecution(tid);
        ImGui::SameLine();
        if (ImGui::SmallButton("Over (F10)")) dap_.stepOver(tid);
        ImGui::SameLine();
        if (ImGui::SmallButton("Into (F11)")) dap_.stepInto(tid);
        ImGui::SameLine();
        if (ImGui::SmallButton("Out (Shift+F11)")) dap_.stepOut(tid);
        ImGui::SameLine();
        if (ImGui::SmallButton("Stop")) triggerStopDebugging();
        ImGui::Separator();
    }

    if (ImGui::BeginTable("##zd_dbg_split", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        // Column 1: Locals / Scopes & Variables
        ImGui::TableNextColumn();
        ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "VARIABLES / LOCALS");
        ImGui::Separator();
        for (const auto& sc : scopes) {
            if (ImGui::TreeNodeEx(sc.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                auto it = vars.find(sc.variablesReference);
                if (it != vars.end()) {
                    for (const auto& v : it->second) {
                        if (v.variablesReference > 0) {
                            if (ImGui::TreeNode((v.name + " = " + v.value + "##v" + std::to_string(v.variablesReference)).c_str())) {
                                if (!vars.count(v.variablesReference) && dap_.isRunning()) {
                                    const auto ref = v.variablesReference;
                                    dap_.requestVariables(ref, [this, ref](bool ok, const nlohmann::json& resp) {
                                        if (!ok) return;
                                        auto children = zd::debug::DapClient::parseVariablesResponse(resp);
                                        std::lock_guard<std::mutex> lock(dapEventsMutex_);
                                        debugVariables_[ref] = std::move(children);
                                    });
                                } else {
                                    for (const auto& ch : vars[v.variablesReference]) {
                                        ImGui::BulletText("%s: %s (%s)", ch.name.c_str(), ch.value.c_str(), ch.type.c_str());
                                    }
                                }
                                ImGui::TreePop();
                            }
                        } else {
                            ImGui::BulletText("%s = %s  [%s]", v.name.c_str(), v.value.c_str(), v.type.c_str());
                            ImGui::SameLine();
                            if (ImGui::SmallButton(("+W##lw_" + sc.name + "_" + v.name).c_str())) {
                                {
                                    std::lock_guard<std::mutex> lock(dapEventsMutex_);
                                    watchExpressions_.push_back(v.name);
                                    watchResults_.push_back({v.name, v.value, v.type, false});
                                }
                                saveState();
                                pushToast("Added watch: " + v.name, ToastKind::Info);
                            }
                        }
                    }
                } else if (sc.variablesReference > 0 && dap_.isRunning()) {
                    ImGui::TextDisabled("(expand to load)");
                }
                ImGui::TreePop();
            }
        }
        if (scopes.empty()) ImGui::TextDisabled("Pause at a breakpoint or step to inspect locals.");

        // Column 2: Watch Expressions
        ImGui::TableNextColumn();
        ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "WATCH EXPRESSIONS");
        ImGui::Separator();
        ImGui::SetNextItemWidth(-48.0f);
        if (ImGui::InputText("##zd_watch_in", watchInputBuf_, sizeof(watchInputBuf_),
                             ImGuiInputTextFlags_EnterReturnsTrue) && watchInputBuf_[0] != '\0') {
            {
                std::lock_guard<std::mutex> lock(dapEventsMutex_);
                watchExpressions_.push_back(watchInputBuf_);
                watchResults_.push_back({watchInputBuf_, "<pending>", "", false});
            }
            watchInputBuf_[0] = '\0';
            saveState();
            if (dap_.isRunning() && frameId > 0) refreshScopesAndWatches(frameId);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("+ Add") && watchInputBuf_[0] != '\0') {
            {
                std::lock_guard<std::mutex> lock(dapEventsMutex_);
                watchExpressions_.push_back(watchInputBuf_);
                watchResults_.push_back({watchInputBuf_, "<pending>", "", false});
            }
            watchInputBuf_[0] = '\0';
            saveState();
            if (dap_.isRunning() && frameId > 0) refreshScopesAndWatches(frameId);
        }
        int rmWatch = -1;
        for (std::size_t i = 0; i < watches.size(); ++i) {
            const auto& w = watches[i];
            ImVec4 col = w.error ? ImVec4(0.95f, 0.35f, 0.35f, 1.0f) : ImVec4(0.918f, 0.894f, 0.843f, 1.0f);
            ImGui::TextColored(col, "%s = %s", w.expression.c_str(), w.value.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(("x##wr" + std::to_string(i)).c_str())) rmWatch = static_cast<int>(i);
        }
        if (rmWatch >= 0) {
            {
                std::lock_guard<std::mutex> lock(dapEventsMutex_);
                if (static_cast<std::size_t>(rmWatch) < watchExpressions_.size())
                    watchExpressions_.erase(watchExpressions_.begin() + rmWatch);
                if (static_cast<std::size_t>(rmWatch) < watchResults_.size())
                    watchResults_.erase(watchResults_.begin() + rmWatch);
            }
            saveState();
        }

        // Column 3: Debug Console REPL
        ImGui::TableNextColumn();
        ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "DEBUG CONSOLE");
        ImGui::Separator();
        if (ImGui::BeginChild("##zd_dbg_con", ImVec2(0, -28.0f), false)) {
            for (const auto& l : consoleLines) ImGui::TextUnformatted(l.c_str());
        }
        ImGui::EndChild();
        ImGui::SetNextItemWidth(-48.0f);
        if (ImGui::InputText("##zd_repl", debugReplBuf_, sizeof(debugReplBuf_),
                             ImGuiInputTextFlags_EnterReturnsTrue) && debugReplBuf_[0] != '\0') {
            const std::string expr = debugReplBuf_;
            debugReplBuf_[0] = '\0';
            if (dap_.isRunning()) {
                dap_.evaluateExpression(expr, frameId, "repl", [this, expr](bool ok, const nlohmann::json& resp) {
                    auto res = zd::debug::DapClient::parseEvaluateResponse(expr, ok, resp);
                    std::lock_guard<std::mutex> lock(dapEventsMutex_);
                    debugConsoleLines_.push_back("> " + expr + "  =>  " + res.value);
                });
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Eval") && debugReplBuf_[0] != '\0' && dap_.isRunning()) {
            const std::string expr = debugReplBuf_;
            debugReplBuf_[0] = '\0';
            dap_.evaluateExpression(expr, frameId, "repl", [this, expr](bool ok, const nlohmann::json& resp) {
                auto res = zd::debug::DapClient::parseEvaluateResponse(expr, ok, resp);
                std::lock_guard<std::mutex> lock(dapEventsMutex_);
                debugConsoleLines_.push_back("> " + expr + "  =>  " + res.value);
            });
        }
        ImGui::EndTable();
    }
}

void IdeShell::renderStatusBar() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, vp->Pos.y + vp->Size.y - kStatusBarH));
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x, kStatusBarH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 4.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.035f, 0.043f, 0.063f, 1.00f));

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoDocking;

    if (ImGui::Begin("##zd_status_bar", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        drawGlowRule(dl, wp.x, wp.x + vp->Size.x, wp.y, palette::kCrimson);

        icons::drawMiniSkull(dl, ImVec2(wp.x + 15.0f, wp.y + kStatusBarH * 0.5f), 14.0f, palette::kBone, palette::kCrimsonHot);
        ImGui::SetCursorPosX(30.0f);
        std::string curBranch = zd::vcs::repoKindLabel(vcs_.repoKind());
        for (const auto& b : vcsBranches_) {
            if (b.isCurrent) { curBranch = b.name; break; }
        }
        ImGui::TextColored(palette::goldVec(), "%s", curBranch.c_str());

        ImGui::SameLine(0.0f, 12.0f);
        const auto& diags = frameProblems_;
        int errs = 0, warns = 0;
        for (const auto& d : diags) {
            if (d.severity == "error") ++errs;
            else if (d.severity == "warning") ++warns;
        }
        if (errs > 0) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.831f, 0.200f, 0.267f, 0.72f));
        if (ImGui::SmallButton(("E:" + std::to_string(errs) + "  W:" + std::to_string(warns)).c_str())) {
            openBottomTab(BottomTab::Problems);
        }
        if (errs > 0) ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, 6.0f);
        const std::size_t pulseUnread = pulse_.unreadCount();
        if (pulseUnread > 0) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.831f, 0.200f, 0.267f, 0.85f));
        if (ImGui::SmallButton(("Pulse:" + std::to_string(pulseUnread)).c_str())) {
            openBottomTab(BottomTab::Notifications);
        }
        if (pulseUnread > 0) ImGui::PopStyleColor();

        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::SmallButton("Fmt")) triggerFormatActiveFile();
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton("Tidy")) triggerTidyActiveFile();
        }

        ImGui::SameLine(0.0f, 14.0f);
        auto pill = [&](const char* name, bool ok) {
            const ImVec2 sp = ImGui::GetCursorScreenPos();
            drawStatusDot(dl, ImVec2(sp.x + 4.0f, sp.y + ImGui::GetTextLineHeight() * 0.5f), 2.6f, ok ? palette::kEmerald : palette::kDim, false);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 10.0f);
            ImGui::TextColored(ok ? palette::boneVec() : palette::ashVec(0.7f), "%s", name);
            ImGui::SameLine(0.0f, 10.0f);
        };
        pill("clangd", toolchain_.clangd.found);
        pill("lldb-dap", toolchain_.lldbDap.found);
        pill("jj", toolchain_.jj.found);

        std::string right = "C++20  •  UTF-8  •  Zero Deaths v0.1.0";
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            right = std::filesystem::path(api->path()).filename().string() + "  •  " + right;
        }
        const float rw = ImGui::CalcTextSize(right.c_str()).x;
        const float curX = ImGui::GetCursorPosX();
        if (!statusMessage_.empty() && vp->Size.x - rw - curX > 180.0f) {
            ImGui::TextDisabled("|  %s", statusMessage_.c_str());
        }
        if (ImGui::GetCursorPosX() + 16.0f + rw < vp->Size.x) {
            ImGui::SameLine(vp->Size.x - rw - 14.0f);
            ImGui::TextDisabled("%s", right.c_str());
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}

void IdeShell::renderAboutModal() {
    if (!showAbout_) return;
    drawModalBackdrop(0.50f);
    if (!ImGui::Begin("About Zero Deaths", &showAbout_, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimson);
    if (logoTexture != 0) {
        ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(logoTexture)), ImVec2(76.0f, 76.0f));
        ImGui::SameLine(0.0f, 14.0f);
    }
    ImGui::BeginGroup();
    ImGui::TextColored(palette::ivoryVec(), "ZERO DEATHS C/C++ IDE");
    ImGui::TextColored(palette::goldVec(), "Version 0.1.0  |  Author: Abhishek Mitra (indoctrinatedrecluse)");
    ImGui::Spacing();
    if (ImGui::SmallButton("GitHub Profile")) openUrlInBrowser("https://github.com/indoctrinatedrecluse/");
    ImGui::SameLine();
    if (ImGui::SmallButton("Portfolio Website")) openUrlInBrowser("https://portfolio-flutter-78bcf.web.app/");
    ImGui::SameLine();
    if (ImGui::SmallButton("Manage License")) showLicenseModalMgr_ = true;
    ImGui::Spacing();
    if (ImGui::CollapsingHeader("License & Third-Party Notices")) {
        ImGui::BeginChild("##about_lic_scroll", ImVec2(480.0f, 180.0f), true);
        const std::string licText = readFileText(workspaceRoot_.empty() ? "LICENSE" : (workspaceRoot_ / "LICENSE"));
        ImGui::TextWrapped("%s", licText.empty()
                                     ? "Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.\nContact: abmitra1999@gmail.com"
                                     : licText.c_str());
        ImGui::EndChild();
    }
    ImGui::EndGroup();
    ImGui::End();
}

void IdeShell::openCommandPalette(const char* initialPrefix) {
    if (workbench_.fileExplorer && workbench_.fileExplorer->fileFinder.showFFWindow) {
        workbench_.fileExplorer->fileFinder.showFFWindow = false;
        workbench_.fileExplorer->setEditorsBlockInput(false);
    }
    showCmdPalette_ = true;
    paletteNeedsFocus_ = true;
    paletteSelectedIdx_ = 0;
    if (initialPrefix && initialPrefix[0] != '\0') {
        std::snprintf(cmdFilterBuf_, sizeof(cmdFilterBuf_), "%s", initialPrefix);
        if (initialPrefix[0] == '>') paletteScopeIdx_ = 2;
        else if (initialPrefix[0] == '@') paletteScopeIdx_ = 4;
        else paletteScopeIdx_ = 0;
    } else {
        cmdFilterBuf_[0] = '\0';
        paletteScopeIdx_ = 0;
    }
    paletteLastQuery_ = cmdFilterBuf_;
}

void IdeShell::handleShortcuts() {
    const ImGuiIO& io = ImGui::GetIO();
    const bool ctrl = io.KeyCtrl;
    const bool shift = io.KeyShift;
    const bool alt = io.KeyAlt;

    // Suppress Ned's standalone Find File modal in favor of our unified palette
    if (workbench_.fileExplorer && workbench_.fileExplorer->fileFinder.showFFWindow) {
        workbench_.fileExplorer->fileFinder.showFFWindow = false;
        workbench_.fileExplorer->setEditorsBlockInput(false);
        openCommandPalette("");
        return;
    }

    // Ctrl+`: Toggle Bottom Drawer / Terminal (always allowed so user can exit TUI drawer)
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_GraveAccent, false)) {
        if (bottomOpen_ && activeBottom_ == BottomTab::Terminal) {
            bottomOpen_ = false;
        } else {
            openBottomTab(BottomTab::Terminal);
        }
        return;
    }
    // Yield all IDE shortcuts while interactive TUI terminal has keyboard focus
    if (terminalTuiFocused_) {
        return;
    }
    // Ctrl+S: Format on Save (when enabled in Zero Deaths Settings)
    if (ctrl && !shift && !alt && formatOnSave_ && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        triggerFormatActiveFile();
        return;
    }
    // Ctrl+Shift+P: Unified Palette (Commands mode) / Ctrl+P: Unified Palette (Quick Open All/Files)
    if (ctrl && !alt && ImGui::IsKeyPressed(ImGuiKey_P, false)) {
        if (showCmdPalette_ && !shift && paletteScopeIdx_ == 0) {
            showCmdPalette_ = false;
        } else if (showCmdPalette_ && shift && paletteScopeIdx_ == 2) {
            showCmdPalette_ = false;
        } else {
            openCommandPalette(shift ? ">" : "");
        }
        return;
    }
    // Ctrl+Shift+F: Workspace Search & Replace
    if (ctrl && shift && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        activeSidebar_ = SidebarView::Intel;
        sidebarOpen_ = true;
        return;
    }
    // Ctrl+Shift+G: Git Studio
    if (ctrl && shift && ImGui::IsKeyPressed(ImGuiKey_G, false)) {
        activeSidebar_ = SidebarView::Vcs;
        sidebarOpen_ = true;
        refreshVcs();
        return;
    }
    // Alt+O: Switch Header / Source (.cpp <-> .hpp)
    if (alt && !ctrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) {
        switchHeaderSourceActive();
        return;
    }
    // Ctrl+Shift+R: Run active single C/C++ file
    if (ctrl && shift && ImGui::IsKeyPressed(ImGuiKey_R, false)) {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            runSingleFile(api->path(), false);
        }
        return;
    }
    // Esc: Close top open modal (when no popup menu is active)
    if (!ctrl && !shift && !alt && ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        if (closeTopModal()) return;
    }
    // F1: Searchable Documentation Browser
    if (!ctrl && !alt && !shift && ImGui::IsKeyPressed(ImGuiKey_F1, false)) {
        showDocsBrowserModal_ = !showDocsBrowserModal_;
        return;
    }
    // Ctrl+Shift+K: Keyboard Shortcuts Modal
    if (ctrl && shift && !alt && ImGui::IsKeyPressed(ImGuiKey_K, false)) {
        showKeybindsModal_ = !showKeybindsModal_;
        return;
    }
    // Ctrl+Shift+B: Build
    if (ctrl && shift && ImGui::IsKeyPressed(ImGuiKey_B, false)) {
        triggerBuild();
        return;
    }
    // Function keys (safe even while editor has focus)
    if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
        if (shift) {
            triggerStopDebugging();
        } else if (ctrl) {
            triggerRunSelectedTarget();
        } else if (dap_.isRunning()) {
            bool paused = false;
            std::int64_t tid = 0;
            {
                std::lock_guard<std::mutex> lock(dapEventsMutex_);
                paused = debugPaused_;
                tid = activeThreadId_;
            }
            if (paused) dap_.continueExecution(tid);
        } else {
            triggerStartDebugging(true);
        }
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F9, false)) {
        toggleBreakpointAtCaret();
        return;
    }
    if (dap_.isRunning()) {
        std::int64_t tid = 0;
        {
            std::lock_guard<std::mutex> lock(dapEventsMutex_);
            tid = activeThreadId_;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F10, false)) {
            dap_.stepOver(tid);
        } else if (ImGui::IsKeyPressed(ImGuiKey_F11, false)) {
            if (shift) dap_.stepOut(tid);
            else dap_.stepInto(tid);
        }
    }
}

void IdeShell::renderSplitters() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImGuiIO& io = ImGui::GetIO();
    constexpr float kHit = 10.0f;
    const bool popupOpen = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    const bool modalBlock = showAbout_ || showCmdPalette_ || showSettings_ || showBpCondModal_ ||
                            showSnippetsModal_ || showTasksModal_ || showBookmarksModal_ ||
                            showTodosModal_ || showThemesModal_ || showKeybindsModal_ ||
                            showIncludesModal_ || showEnvModal_ || showLicenseModal_ ||
                            showHexModal_ || showScratchpadModal_ || showBreadcrumbsModal_ ||
                            showRegexLabModal_ || showLayoutsModal_ || showTimelineModal_ ||
                            showPkgModal_ || showTestAdaptersModal_ || showExplorerModal_ ||
                            showCrashDumpModal_ || showDocGenModal_ || showTelemetryModal_ ||
                            showBloatModal_ || showFormatStudioModal_ || showCMakeGraphModal_ ||
                            showClipboardRingModal_ || showHealthAuditModal_ || showCppPreviewModal_ ||
                            showDocsBrowserModal_ || showGhInstallPrompt_ ||
                            showPrStudioModal_ || showIssuesModal_ || showSymbolInspectorModal_ ||
                            showBenchTrackerModal_ || showRestClientModal_ || showMinimapModal_ ||
                            showGitHeatmapModal_ || showDepMatrixModal_ || showLogViewerModal_ ||
                            showWorkspaceHudModal_ || showApiKeyVaultModal_ || showAiHistoryModal_ ||
                            showLicenseModalMgr_ || showUpdaterModal_ || showLanguagesModal_;
    const ImVec2 mouse = io.MousePos;

    ImDrawList* fg = ImGui::GetForegroundDrawList(vp);

    // 1. Vertical splitter between Left Sidebar and center editor cavity
    if (sidebarOpen_) {
        const float lineX = vp->Pos.x + kRailW + sidebarW_;
        const float sy = vp->Pos.y + kTitleBarH;
        const float sh = vp->Size.y - kTitleBarH - kStatusBarH;
        const bool inBand = !popupOpen && !modalBlock &&
                            mouse.x >= (lineX - kHit * 0.5f) && mouse.x <= (lineX + kHit * 0.5f) &&
                            mouse.y >= sy && mouse.y <= (sy + sh);

        if (inBand && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            sidebarW_ = kDefaultSidebarW;
            draggingSidebarSplitter_ = false;
            saveState();
        } else if (inBand && !draggingBottomSplitter_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            draggingSidebarSplitter_ = true;
        }
        if (draggingSidebarSplitter_) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                const float maxSide = std::min(kMaxSidebarW, std::max(kMinSidebarW, vp->Size.x * 0.35f));
                sidebarW_ = std::clamp(mouse.x - (vp->Pos.x + kRailW), kMinSidebarW, maxSide);
            } else {
                draggingSidebarSplitter_ = false;
                saveState();
            }
        }

        const bool hot = inBand || draggingSidebarSplitter_;
        if (hot) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            fg->AddLine(ImVec2(lineX, sy), ImVec2(lineX, sy + sh),
                        draggingSidebarSplitter_ ? kCrimsonHot : kCrimson,
                        draggingSidebarSplitter_ ? 2.5f : 2.0f);
        }
        // Subtle always-visible center grip handle pill
        const float midY = sy + sh * 0.5f;
        fg->AddRectFilled(ImVec2(lineX - 2.0f, midY - 18.0f),
                          ImVec2(lineX + 2.0f, midY + 18.0f),
                          hot ? kCrimsonHot : IM_COL32(120, 134, 160, 165), 2.0f);
    } else {
        draggingSidebarSplitter_ = false;
    }

    // 2. Horizontal splitter between center editor cavity and Bottom Drawer
    if (bottomOpen_) {
        const float bx = vp->Pos.x + kRailW + (sidebarOpen_ ? sidebarW_ : 0.0f);
        const float bw = vp->Size.x - kRailW - (sidebarOpen_ ? sidebarW_ : 0.0f);
        const float lineY = vp->Pos.y + vp->Size.y - kStatusBarH - bottomH_;
        const bool inBand = !popupOpen && !modalBlock &&
                            mouse.x >= bx && mouse.x <= (bx + bw) &&
                            mouse.y >= (lineY - kHit * 0.5f) && mouse.y <= (lineY + kHit * 0.5f);

        if (inBand && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            bottomH_ = kDefaultBottomH;
            draggingBottomSplitter_ = false;
            saveState();
        } else if (inBand && !draggingSidebarSplitter_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            draggingBottomSplitter_ = true;
        }
        if (draggingBottomSplitter_) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                const float maxBot = std::min(kMaxBottomH, std::max(kMinBottomH, vp->Size.y * 0.42f));
                bottomH_ = std::clamp((vp->Pos.y + vp->Size.y - kStatusBarH) - mouse.y, kMinBottomH, maxBot);
            } else {
                draggingBottomSplitter_ = false;
                saveState();
            }
        }

        const bool hot = inBand || draggingBottomSplitter_;
        if (hot) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            fg->AddLine(ImVec2(bx, lineY), ImVec2(bx + bw, lineY),
                        draggingBottomSplitter_ ? kCrimsonHot : kCrimson,
                        draggingBottomSplitter_ ? 2.5f : 2.0f);
        }
        // Subtle always-visible center grip handle pill
        const float midX = bx + bw * 0.5f;
        fg->AddRectFilled(ImVec2(midX - 18.0f, lineY - 2.0f),
                          ImVec2(midX + 18.0f, lineY + 2.0f),
                          hot ? kCrimsonHot : IM_COL32(120, 134, 160, 165), 2.0f);
    } else {
        draggingBottomSplitter_ = false;
    }
}

void IdeShell::renderBreakpointConditionModal() {
    if (!showBpCondModal_) return;
    ImGui::SetNextWindowSize(ImVec2(400.0f, 175.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Edit Breakpoint", &showBpCondModal_, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::End();
        return;
    }
    ImGui::TextDisabled("%s:%d",
                        std::filesystem::path(editBpFile_).filename().string().c_str(),
                        editBpLine_);
    ImGui::Checkbox("Enabled", &editBpEnabled_);
    ImGui::InputText("Condition", editBpCondBuf_, sizeof(editBpCondBuf_));
    if (ImGui::Button("Save")) {
        const std::string key = normalizePathKey(editBpFile_);
        for (auto& bp : breakpoints_) {
            if (bp.line == editBpLine_ && normalizePathKey(bp.file) == key) {
                bp.enabled = editBpEnabled_;
                bp.condition = editBpCondBuf_;
                break;
            }
        }
        if (dap_.isRunning() && debugUseBreakpoints_) syncAllBreakpoints();
        saveState();
        showBpCondModal_ = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) showBpCondModal_ = false;
    ImGui::End();
}

void IdeShell::pushToast(const std::string& text, ToastKind kind) {
    if (text.empty()) return;
    zd::events::EventSeverity sev = zd::events::EventSeverity::Info;
    if (kind == ToastKind::Success) sev = zd::events::EventSeverity::Success;
    else if (kind == ToastKind::Warning) sev = zd::events::EventSeverity::Warning;
    else if (kind == ToastKind::Error) sev = zd::events::EventSeverity::Error;
    {
        zd::events::PulseEvent ev;
        ev.source = "ide.shell";
        ev.category = (kind == ToastKind::Error) ? zd::events::EventCategory::Problem
                                                 : zd::events::EventCategory::Activity;
        ev.severity = sev;
        ev.title = text;
        ev.message = text;
        ev.workspace = workspaceRoot_.filename().string();
        ev.dedupKey = text;
        pulse_.publish(std::move(ev));
    }

    if (!showToasts_) return;
    ToastItem t;
    t.text = text;
    t.kind = kind;
    t.createdAt = ImGui::GetTime();
    t.duration = (kind == ToastKind::Error) ? 6.0 : 4.0;
    toasts_.push_back(std::move(t));
    if (toasts_.size() > 5) {
        toasts_.erase(toasts_.begin());
    }
}

void IdeShell::renderToasts() {
    if (!showToasts_ || toasts_.empty()) return;
    const double now = ImGui::GetTime();
    toasts_.erase(
        std::remove_if(toasts_.begin(), toasts_.end(),
                       [now](const ToastItem& t) { return (now - t.createdAt) >= t.duration; }),
        toasts_.end());
    if (toasts_.empty()) return;

    ImGuiViewport* vp = ImGui::GetMainViewport();
    float yOff = vp->Pos.y + vp->Size.y - kStatusBarH - 12.0f;
    for (int i = static_cast<int>(toasts_.size()) - 1; i >= 0; --i) {
        const auto& t = toasts_[static_cast<std::size_t>(i)];
        const double age = now - t.createdAt;
        const float alpha = (age > t.duration - 0.8)
                                ? static_cast<float>((t.duration - age) / 0.8)
                                : 1.0f;
        ImVec4 accent(0.918f, 0.894f, 0.843f, alpha);
        if (t.kind == ToastKind::Success) accent = ImVec4(0.37f, 0.85f, 0.51f, alpha);
        else if (t.kind == ToastKind::Warning) accent = ImVec4(0.95f, 0.78f, 0.30f, alpha);
        else if (t.kind == ToastKind::Error) accent = ImVec4(0.95f, 0.32f, 0.35f, alpha);

        const float tw = std::clamp(ImGui::CalcTextSize(t.text.c_str()).x + 42.0f, 200.0f, 460.0f);
        const float th = 34.0f;
        yOff -= th;
        const float slide = (age < 0.22) ? (1.0f - static_cast<float>(age / 0.22)) * 28.0f : 0.0f;
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - tw - 14.0f + slide, yOff));
        ImGui::SetNextWindowSize(ImVec2(tw, th));
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 5.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 8.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.067f, 0.078f, 0.110f, 0.97f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.24f, 0.28f, 0.36f, 0.85f * alpha));
        const std::string winId = "##zd_toast_" + std::to_string(i);
        bool clickedToast = false;
        if (ImGui::Begin(winId.c_str(), nullptr,
                         ImGuiWindowFlags_NoDecoration |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                         ImGuiWindowFlags_NoFocusOnAppearing)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 wp = ImGui::GetWindowPos();
            dl->AddRectFilled(wp, ImVec2(wp.x + 3.5f, wp.y + th), ImGui::ColorConvertFloat4ToU32(accent), 2.0f);
            ImGui::TextColored(accent, "●");
            ImGui::SameLine();
            ImGui::TextUnformatted(t.text.c_str());
            if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                clickedToast = true;
            }
            if (ImGui::IsWindowHovered()) {
                ImGui::SetTooltip("Click to dismiss & open Pulse Notifications");
            }
        }
        ImGui::End();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        if (clickedToast) {
            toasts_.erase(toasts_.begin() + i);
            openBottomTab(BottomTab::Notifications);
        }
        yOff -= 6.0f;
    }
}

void IdeShell::renderSettingsModal() {
    if (!showSettings_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(510.0f, 400.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Zero Deaths Settings", &showSettings_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimson);
    bool changed = false;
    drawPanelHeader("GENERAL", nullptr, palette::kCrimson);
    changed |= ImGui::Checkbox("Show Toast Notifications", &showToasts_);
    changed |= ImGui::Checkbox("Format on Save (Ctrl+S -> clang-format)", &formatOnSave_);

    ImGui::Spacing();
    drawPanelHeader("DEBUGGING", "lldb-dap", palette::kGold);
    changed |= ImGui::Checkbox("Stop on Entry", &debugStopOnEntry_);
    ImGui::TextDisabled("Default Windows CodeView/PDB; python3.dll auto-discovered.");

    ImGui::Spacing();
    drawPanelHeader("AI PROVIDERS", "zd-ai / ModelRouter", palette::kAmethyst);
    if (ImGui::InputText("ZD_AI_MODEL override", aiModelOverrideBuf_, sizeof(aiModelOverrideBuf_))) {
        changed = true;
#ifdef _WIN32
        _putenv_s("ZD_AI_MODEL", aiModelOverrideBuf_);
#else
        setenv("ZD_AI_MODEL", aiModelOverrideBuf_, 1);
#endif
    }
    changed |= ImGui::Checkbox("Prefer Local AI (Ollama / llama.cpp)", &preferLocal_);
    for (const auto& p : aiRouter_.providers()) {
        ImGui::BulletText("%s (%s) — %s", p.displayName.c_str(),
                          p.isLocal ? "local" : "cloud",
                          p.defaultModel.c_str());
        if (!p.apiKeyEnvVar.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("[%s]", p.apiKeyEnvVar.c_str());
        }
    }

    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::Button("Open Ned Editor Settings")) {
        if (auto* api = workbench_.activeApi()) {
            workbench_.settings.toggleSettingsWindow(*api);
        }
    }
    if (changed) {
        saveState();
    }
    ImGui::End();
}

std::filesystem::path IdeShell::findZdResolveSidecar() const {
#ifdef _WIN32
    const char* name = "zd-resolve.exe";
#else
    const char* name = "zd-resolve";
#endif
    const std::vector<std::filesystem::path> candidates = {
        std::filesystem::current_path() / "build" / "win-x64-debug" / name,
        std::filesystem::current_path() / "build" / "win-x64-release" / name,
        workspaceRoot_ / "sidecar" / "zd-resolve" / "target" / "release" / name,
        workspaceRoot_ / "sidecar" / "zd-resolve" / "target" / "debug" / name,
        std::filesystem::current_path() / "sidecar" / "zd-resolve" / "target" / "release" / name,
        std::filesystem::current_path() / "sidecar" / "zd-resolve" / "target" / "debug" / name,
        std::filesystem::current_path() / name,
    };
    std::error_code ec;
    for (const auto& p : candidates) {
        if (!p.empty() && std::filesystem::is_regular_file(p, ec)) return p;
    }
    return {};
}

void IdeShell::runConflictAnalysis() {
    auto lease = opCoordinator_.tryAcquire("resolve.graph", "ui-analyze", zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) {
        pushToast("Conflict analysis busy — resource leased", ToastKind::Warning);
        return;
    }
    toolchainInv_.scan();
    lastPlan_ = extManager_.analyzeConflicts(toolchainInv_, findZdResolveSidecar());
    opCoordinator_.release(lease);
    {
        if (lastPlan_.valid) {
            pulse_.resolveByCodePrefix("RESOLVE_CONFLICT");
        }
        zd::events::PulseEvent ev;
        ev.source = "resolve";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = lastPlan_.valid ? zd::events::EventSeverity::Success : zd::events::EventSeverity::Error;
        ev.code = lastPlan_.valid ? "RESOLVE_OK" : "RESOLVE_CONFLICT";
        ev.title = lastPlan_.rawSummary;
        ev.message = lastPlan_.rawSummary;
        ev.workspace = workspaceRoot_.filename().string();
        ev.correlationId = lastPlan_.planId;
        ev.actions = {"inspect_extensions"};
        ev.dedupKey = "resolve.plan";
        const std::string rootId = pulse_.publish(std::move(ev));
        if (!lastPlan_.valid) {
            for (const auto& c : lastPlan_.conflicts) {
                zd::events::PulseEvent ch;
                ch.source = "resolve";
                ch.category = zd::events::EventCategory::Extension;
                ch.severity = (c.severity == "error") ? zd::events::EventSeverity::Error
                                                      : zd::events::EventSeverity::Warning;
                ch.code = c.kind;
                ch.title = c.summary;
                ch.message = c.summary;
                ch.parentEventId = rootId;
                ch.correlationId = lastPlan_.planId;
                ch.workspace = workspaceRoot_.filename().string();
                ch.actions = {"inspect_extensions"};
                pulse_.publish(std::move(ch));
            }
        }
    }
    pushToast(lastPlan_.rawSummary, lastPlan_.valid ? ToastKind::Success : ToastKind::Error);
}

void IdeShell::renderSidebarExtensions() {
    ImGui::TextColored(ImVec4(0.918f, 0.894f, 0.843f, 1.0f), "FOUNDRY & RESOLVE");
    ImGui::Separator();

    if (ImGui::Button("Analyze Conflicts")) runConflictAnalysis();
    ImGui::SameLine();
    if (ImGui::Button("Rescan SDKs")) {
        toolchainInv_.scan();
        pushToast("Toolchain inventory updated", ToastKind::Info);
    }

    ImGui::TextColored(lastPlan_.valid ? ImVec4(0.37f, 0.85f, 0.51f, 1.0f)
                                       : ImVec4(0.95f, 0.32f, 0.35f, 1.0f),
                       "%s", lastPlan_.rawSummary.c_str());

    if (ImGui::CollapsingHeader("Extensions", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##zd_ext_filter", "Filter extensions...", extFilterBuf_, sizeof(extFilterBuf_));
        static const char* kKinds[] = {"All", "UI", "Tool", "Anlz", "Core"};
        for (int ki = 0; ki < 5; ++ki) {
            if (ki > 0) wrapBeforeButton(kKinds[ki]);
            const bool active = (extKindFilter_ == ki);
            if (active) ImGui::PushStyleColor(ImGuiCol_Button, palette::crimsonVec(0.85f));
            if (ImGui::SmallButton(kKinds[ki])) extKindFilter_ = ki;
            if (active) ImGui::PopStyleColor();
        }
        std::string efLow = extFilterBuf_;
        std::transform(efLow.begin(), efLow.end(), efLow.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (beginHiddenScroll("##zd_ext_scroll", ImVec2(0, 270.0f), true)) {
        for (const auto& m : extManager_.manifests()) {
            if (extKindFilter_ == 1 && m.kind != zd::extensions::ExtensionKind::IdeFeature) continue;
            if (extKindFilter_ == 2 &&
                m.kind != zd::extensions::ExtensionKind::ToolIntegration &&
                m.kind != zd::extensions::ExtensionKind::BuildProvider) continue;
            if (extKindFilter_ == 3 && m.kind != zd::extensions::ExtensionKind::Analyzer) continue;
            if (extKindFilter_ == 4 &&
                m.kind != zd::extensions::ExtensionKind::CompilerToolchain &&
                m.kind != zd::extensions::ExtensionKind::Sdk &&
                m.kind != zd::extensions::ExtensionKind::LanguageService &&
                m.kind != zd::extensions::ExtensionKind::Debugger &&
                m.kind != zd::extensions::ExtensionKind::AiProvider) continue;
            if (!efLow.empty()) {
                std::string hay = m.displayName + " " + m.id;
                std::transform(hay.begin(), hay.end(), hay.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (hay.find(efLow) == std::string::npos) continue;
            }
            bool en = (m.state == zd::extensions::LifecycleState::Enabled);
            if (ImGui::Checkbox((m.displayName + "##ex_" + m.id).c_str(), &en)) {
                extManager_.setEnabled(m.id, en);
                runConflictAnalysis();
            }
            ImGui::SameLine();
            ImGui::TextDisabled("[%s]", zd::extensions::extensionKindLabel(m.kind));
            const bool gatedLocked = zd::licensing::LicenseManager::isExtensionGated(m.id) &&
                                     !licenseMgr_.canUseExtension(m.id);
            if (gatedLocked) {
                wrapBeforeButton("PRO");
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.30f, 0.08f, 0.90f));
                if (ImGui::SmallButton(("PRO##lg_" + m.id).c_str())) {
                    showLicenseModalMgr_ = true;
                    pushToast("Paid license required for " + m.displayName, ToastKind::Warning);
                }
                ImGui::PopStyleColor();
            } else if (m.id == zd::extensions::LanguagePack::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_lp");
                if (ImGui::SmallButton("Open##ext_open_lp")) {
                    languagePack_.probeInstalled(opCoordinator_, &pulse_);
                    showLanguagesModal_ = true;
                }
            } else if (m.id == zd::extensions::SnippetManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_sn");
                if (ImGui::SmallButton("Open##ext_open_sn")) showSnippetsModal_ = true;
            } else if (m.id == zd::extensions::TaskRunner::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_tk");
                if (ImGui::SmallButton("Open##ext_open_tk")) showTasksModal_ = true;
            } else if (m.id == zd::extensions::BookmarkManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_bm");
                if (ImGui::SmallButton("Open##ext_open_bm")) showBookmarksModal_ = true;
            } else if (m.id == zd::extensions::TodoScanner::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_td");
                if (ImGui::SmallButton("Open##ext_open_td")) {
                    showTodosModal_ = true;
                    if (todoItems_.empty() && !pendingTodoScan_.has_value()) startAsyncTodoScan();
                }
            } else if (m.id == zd::extensions::ThemeStudio::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_th");
                if (ImGui::SmallButton("Open##ext_open_th")) showThemesModal_ = true;
            } else if (m.id == zd::extensions::KeybindManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_kb");
                if (ImGui::SmallButton("Open##ext_open_kb")) showKeybindsModal_ = true;
            } else if (m.id == zd::extensions::IncludeManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_in");
                if (ImGui::SmallButton("Open##ext_open_in")) {
                    showIncludesModal_ = true;
                    if (includeReport_.headersScanned == 0 && !pendingIncludeScan_.has_value()) startAsyncIncludeScan();
                }
            } else if (m.id == zd::extensions::EnvProfileManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ev");
                if (ImGui::SmallButton("Open##ext_open_ev")) showEnvModal_ = true;
            } else if (m.id == zd::extensions::LicenseChecker::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_lc");
                if (ImGui::SmallButton("Open##ext_open_lc")) {
                    showLicenseModal_ = true;
                    if (licenseReport_.filesScanned == 0 && !pendingLicenseScan_.has_value()) startAsyncLicenseScan();
                }
            } else if (m.id == zd::extensions::HexViewer::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_hx");
                if (ImGui::SmallButton("Open##ext_open_hx")) showHexModal_ = true;
            } else if (m.id == zd::extensions::ScratchpadManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_sp");
                if (ImGui::SmallButton("Open##ext_open_sp")) showScratchpadModal_ = true;
            } else if (m.id == zd::extensions::BreadcrumbsExtension::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_bc");
                if (ImGui::SmallButton("Open##ext_open_bc")) showBreadcrumbsModal_ = true;
            } else if (m.id == zd::extensions::RegexLab::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_rx");
                if (ImGui::SmallButton("Open##ext_open_rx")) showRegexLabModal_ = true;
            } else if (m.id == zd::extensions::LayoutPresetManager::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ly");
                if (ImGui::SmallButton("Open##ext_open_ly")) showLayoutsModal_ = true;
            } else if (m.id == zd::extensions::FileTimeline::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_tl");
                if (ImGui::SmallButton("Open##ext_open_tl")) {
                    showTimelineModal_ = true;
                    startAsyncTimelineLoad();
                }
            } else if (m.id == zd::extensions::PackageBridge::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_pk");
                if (ImGui::SmallButton("Open##ext_open_pk")) {
                    pkgReport_ = packageBridge_.discover(workspaceRoot_, opCoordinator_, &pulse_);
                    showPkgModal_ = true;
                }
            } else if (m.id == zd::extensions::TestFrameworkAdapter::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ta");
                if (ImGui::SmallButton("Open##ext_open_ta")) {
                    showTestAdaptersModal_ = true;
                    if (discoveredTests_.empty() && !pendingTestDiscovery_.has_value()) startAsyncTestDiscovery();
                }
            } else if (m.id == zd::extensions::CompilerExplorerBridge::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ce");
                if (ImGui::SmallButton("Open##ext_open_ce")) showExplorerModal_ = true;
            } else if (m.id == zd::extensions::CrashDumpAnalyzer::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_cd");
                if (ImGui::SmallButton("Open##ext_open_cd")) showCrashDumpModal_ = true;
            } else if (m.id == zd::extensions::DocGenerator::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_dg");
                if (ImGui::SmallButton("Open##ext_open_dg")) showDocGenModal_ = true;
            } else if (m.id == zd::extensions::TelemetryStrip::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_tm");
                if (ImGui::SmallButton("Open##ext_open_tm")) showTelemetryModal_ = true;
            } else if (m.id == zd::extensions::BinarySizeAnalyzer::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_bl");
                if (ImGui::SmallButton("Open##ext_open_bl")) showBloatModal_ = true;
            } else if (m.id == zd::extensions::FormatStudio::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_fs");
                if (ImGui::SmallButton("Open##ext_open_fs")) showFormatStudioModal_ = true;
            } else if (m.id == zd::extensions::CMakeGraphInspector::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_cg");
                if (ImGui::SmallButton("Open##ext_open_cg")) {
                    cmakeGraphReport_ = cmakeGraph_.inspectFile(workspaceRoot_ / "CMakeLists.txt", opCoordinator_, &pulse_);
                    showCMakeGraphModal_ = true;
                }
            } else if (m.id == zd::extensions::ClipboardRing::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_cr");
                if (ImGui::SmallButton("Open##ext_open_cr")) showClipboardRingModal_ = true;
            } else if (m.id == zd::extensions::ProjectHealthAudit::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ha");
                if (ImGui::SmallButton("Open##ext_open_ha")) showHealthAuditModal_ = true;
            } else if (m.id == zd::extensions::DocsBrowser::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_db");
                if (ImGui::SmallButton("Open##ext_open_db")) showDocsBrowserModal_ = true;
            } else if (m.id == zd::extensions::ActionsStudio::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_ac");
                if (ImGui::SmallButton("Open##ext_open_ac")) {
                    activeSidebar_ = SidebarView::Vcs;
                    sidebarOpen_ = true;
                    vcsActiveTab_ = 5;
                    if (!cachedGhExe_.empty() && !actionRunsLoaded_) startAsyncActionsRefresh();
                }
            } else if (m.id == zd::extensions::PrStudio::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_pr");
                if (ImGui::SmallButton("Open##ext_open_pr")) showPrStudioModal_ = true;
            } else if (m.id == zd::extensions::IssuesTracker::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_is");
                if (ImGui::SmallButton("Open##ext_open_is")) showIssuesModal_ = true;
            } else if (m.id == zd::extensions::SymbolInspector::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_sy");
                if (ImGui::SmallButton("Open##ext_open_sy")) showSymbolInspectorModal_ = true;
            } else if (m.id == zd::extensions::BenchTracker::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_bt");
                if (ImGui::SmallButton("Open##ext_open_bt")) showBenchTrackerModal_ = true;
            } else if (m.id == zd::extensions::RestClient::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_rs");
                if (ImGui::SmallButton("Open##ext_open_rs")) showRestClientModal_ = true;
            } else if (m.id == zd::extensions::CodeMinimap::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_mm");
                if (ImGui::SmallButton("Open##ext_open_mm")) showMinimapModal_ = true;
            } else if (m.id == zd::extensions::GitHeatmap::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_hm");
                if (ImGui::SmallButton("Open##ext_open_hm")) showGitHeatmapModal_ = true;
            } else if (m.id == zd::extensions::DepMatrixAnalyzer::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_dm");
                if (ImGui::SmallButton("Open##ext_open_dm")) showDepMatrixModal_ = true;
            } else if (m.id == zd::extensions::LogViewer::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_lv");
                if (ImGui::SmallButton("Open##ext_open_lv")) showLogViewerModal_ = true;
            } else if (m.id == zd::extensions::WorkspaceHud::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_wh");
                if (ImGui::SmallButton("Open##ext_open_wh")) showWorkspaceHudModal_ = true;
            } else if (m.id == zd::extensions::AiChatSuite::kExtensionId && en) {
                wrapBeforeButton("Open##ext_open_aic");
                if (ImGui::SmallButton("Open##ext_open_aic")) { activeAiTab_ = 0; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; }
            } else if (m.id == zd::extensions::AiChatSuite::kAntigravityId && en) {
                wrapBeforeButton("Open##ext_open_agy");
                if (ImGui::SmallButton("Open##ext_open_agy")) { activeAiTab_ = 1; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); }
            } else if (m.id == zd::extensions::AiChatSuite::kQoderId && en) {
                wrapBeforeButton("Open##ext_open_qod");
                if (ImGui::SmallButton("Open##ext_open_qod")) { activeAiTab_ = 2; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); }
            } else if (m.id == zd::extensions::AiChatSuite::kCopilotId && en) {
                wrapBeforeButton("Open##ext_open_cop");
                if (ImGui::SmallButton("Open##ext_open_cop")) { activeAiTab_ = 3; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); }
            }
        }
        }
        endHiddenScroll();
        ImGui::Separator();
        ImGui::TextDisabled("WASM (Extism): %s  |  %zu found",
                            zd::extensions::WasmExtensionHost::isExtismEnabled() ? "on" : "off",
                            discoveredWasmPlugins_.size());
        for (const auto& wp : discoveredWasmPlugins_) {
            ImGui::BulletText("%s (%s, %zu B)", wp.id.c_str(),
                              wp.validWasmHeader ? "valid wasm" : "bad hdr",
                              wp.sizeBytes);
        }
        ImGui::TextDisabled("Lua 5.4: %s  |  %zu found",
                            zd::ext::LuaPluginHost::isLuaEnabled() ? "on" : "off",
                            discoveredLuaPlugins_.size());
        for (const auto& lp : discoveredLuaPlugins_) {
            ImGui::BulletText("%s.lua", lp.id.c_str());
        }
    }

    if (ImGui::CollapsingHeader("Toolchain Inventory", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& t : toolchainInv_.toolchains()) {
            ImGui::BulletText("%s %s (%s)", t.compilerFamily.c_str(), t.version.c_str(),
                              t.complete ? "ready" : "incomplete");
            if (!t.sdkName.empty()) {
                ImGui::TextDisabled("    SDK: %s %s  |  %s", t.sdkName.c_str(),
                                    t.sdkVersion.c_str(), t.linker.c_str());
            }
        }
        for (const auto& pm : toolchainInv_.packageManagers()) {
            ImGui::TextDisabled("  %s: %s", pm.name.c_str(), pm.found ? "found" : "not found");
        }
    }

    if (!lastPlan_.conflicts.empty() && ImGui::CollapsingHeader("Conflicts & Fixes", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& c : lastPlan_.conflicts) {
            ImVec4 col = (c.severity == "error") ? ImVec4(0.95f, 0.32f, 0.35f, 1.0f)
                                                 : ImVec4(0.95f, 0.78f, 0.30f, 1.0f);
            ImGui::TextColored(col, "[%s] %s", c.kind.c_str(), c.summary.c_str());
            for (const auto& a : c.suggestedActions) {
                ImGui::TextDisabled("  -> %s", a.c_str());
            }
        }
    }

    // Visual Conflict Graph (blueprint grid, corner filigree, curved Bezier edges, compact filter for 30+ nodes)
    if (!lastPlan_.nodes.empty() && ImGui::CollapsingHeader("Conflict Graph", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Checkbox("Active Deps/Conflicts Only", &graphCompactMode_);
        std::vector<const zd::extensions::GraphNode*> drawNodes;
        std::unordered_map<std::string, bool> connected;
        for (const auto& e : lastPlan_.edges) {
            connected[e.from] = true;
            connected[e.to] = true;
        }
        for (const auto& nd : lastPlan_.nodes) {
            if (!graphCompactMode_ || nd.hasConflict || connected[nd.id] || nd.kind == "compiler" || nd.kind == "sdk") {
                drawNodes.push_back(&nd);
            }
        }
        if (drawNodes.empty()) {
            for (const auto& nd : lastPlan_.nodes) drawNodes.push_back(&nd);
        }

        const ImVec2 canvasSize(std::max(180.0f, ImGui::GetContentRegionAvail().x), 240.0f);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 canvasEnd(origin.x + canvasSize.x, origin.y + canvasSize.y);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(origin, canvasEnd, palette::kAbyss, 6.0f);
        for (float gx = 18.0f; gx < canvasSize.x; gx += 18.0f) {
            dl->AddLine(ImVec2(origin.x + gx, origin.y), ImVec2(origin.x + gx, canvasEnd.y), IM_COL32(255, 255, 255, 8));
        }
        for (float gy = 18.0f; gy < canvasSize.y; gy += 18.0f) {
            dl->AddLine(ImVec2(origin.x, origin.y + gy), ImVec2(canvasEnd.x, origin.y + gy), IM_COL32(255, 255, 255, 8));
        }
        dl->AddRect(origin, canvasEnd, palette::kSteel, 6.0f);
        drawCornerFiligree(dl, ImVec2(origin.x + 2.0f, origin.y + 2.0f),
                           ImVec2(canvasEnd.x - 2.0f, canvasEnd.y - 2.0f),
                           lastPlan_.valid ? IM_COL32(86, 214, 138, 120) : IM_COL32(240, 74, 92, 160), 10.0f, 1.2f);

        std::unordered_map<std::string, ImVec2> pos;
        const std::size_t n = drawNodes.size();
        const float cx = origin.x + canvasSize.x * 0.5f;
        const float cy = origin.y + canvasSize.y * 0.5f;
        const float rx = canvasSize.x * 0.36f;
        const float ry = canvasSize.y * 0.36f;
        for (std::size_t i = 0; i < n; ++i) {
            const float ang = -1.570796f + (6.2831853f * static_cast<float>(i)) / static_cast<float>(std::max<std::size_t>(1, n));
            pos[drawNodes[i]->id] = ImVec2(cx + std::cos(ang) * rx, cy + std::sin(ang) * ry);
        }
        for (const auto& e : lastPlan_.edges) {
            auto itA = pos.find(e.from);
            auto itB = pos.find(e.to);
            if (itA == pos.end() || itB == pos.end()) continue;
            const ImVec2 a = itA->second;
            const ImVec2 b = itB->second;
            const ImVec2 mid((a.x + b.x) * 0.5f + (cx - (a.x + b.x) * 0.5f) * 0.25f,
                             (a.y + b.y) * 0.5f + (cy - (a.y + b.y) * 0.5f) * 0.25f);
            const ImU32 ec = e.conflict ? palette::kCrimsonHot : IM_COL32(110, 128, 154, 175);
            if (e.conflict) {
                dl->AddBezierQuadratic(a, mid, b, IM_COL32(240, 74, 92, 55), 5.5f);
            }
            dl->AddBezierQuadratic(a, mid, b, ec, e.conflict ? 2.1f : 1.15f);
        }
        const bool crowded = (n > 18);
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        for (const auto* ndp : drawNodes) {
            const auto& nd = *ndp;
            const ImVec2 p = pos[nd.id];
            ImU32 rim = palette::kIceBlue;
            if (nd.kind == "compiler") rim = palette::kGold;
            else if (nd.kind == "sdk") rim = palette::kCyan;
            else if (nd.kind == "target") rim = palette::kAmethyst;
            if (nd.hasConflict) rim = palette::kCrimsonHot;

            if (nd.hasConflict) {
                drawStatusDot(dl, p, 7.5f, palette::kCrimsonHot, true);
            }
            dl->AddCircleFilled(p, crowded ? 5.5f : 7.0f, nd.hasConflict ? palette::kCrimsonDeep : palette::kRaised, 16);
            dl->AddCircle(p, crowded ? 5.5f : 7.0f, rim, 16, nd.hasConflict ? 2.0f : 1.4f);

            const float dx = mouse.x - p.x;
            const float dy = mouse.y - p.y;
            const bool hov = ((dx * dx + dy * dy) <= 121.0f) && ImGui::IsWindowHovered();
            if (!crowded || nd.hasConflict || hov) {
                std::string shortLbl = nd.id;
                const auto dot = shortLbl.rfind('.');
                if (dot != std::string::npos) shortLbl = shortLbl.substr(dot + 1);
                if (shortLbl.size() > 10) shortLbl.resize(10);
                const ImVec2 ts = ImGui::CalcTextSize(shortLbl.c_str());
                dl->AddText(ImVec2(p.x - ts.x * 0.5f, p.y + (crowded ? 7.0f : 9.0f)),
                            (nd.hasConflict || hov) ? palette::kIvory : palette::kBone, shortLbl.c_str());
            }
            if (hov) {
                int edgeCount = 0;
                for (const auto& e : lastPlan_.edges) {
                    if (e.from == nd.id || e.to == nd.id) ++edgeCount;
                }
                ImGui::SetTooltip("%s\nKind: %s\nStatus: %s\nEdges: %d",
                                  nd.id.c_str(), nd.kind.c_str(),
                                  nd.hasConflict ? "CONFLICT" : "ok", edgeCount);
            }
        }
        ImGui::Dummy(canvasSize);
        ImGui::TextDisabled("Showing %zu/%zu nodes  •  Hover node for details", n, lastPlan_.nodes.size());
    }
}

bool IdeShell::closeTopModal() {
    if (showCmdPalette_) { showCmdPalette_ = false; return true; }
    if (showGhInstallPrompt_) { showGhInstallPrompt_ = false; return true; }
    if (showBpCondModal_) { showBpCondModal_ = false; return true; }
    if (showSettings_) { showSettings_ = false; return true; }
    if (showAbout_) { showAbout_ = false; return true; }
    if (showCppPreviewModal_) { showCppPreviewModal_ = false; return true; }
    if (showDocsBrowserModal_) { showDocsBrowserModal_ = false; return true; }
    if (showKeybindsModal_) { showKeybindsModal_ = false; return true; }
    if (showPrStudioModal_) { showPrStudioModal_ = false; return true; }
    if (showIssuesModal_) { showIssuesModal_ = false; return true; }
    if (showSymbolInspectorModal_) { showSymbolInspectorModal_ = false; return true; }
    if (showBenchTrackerModal_) { showBenchTrackerModal_ = false; return true; }
    if (showRestClientModal_) { showRestClientModal_ = false; return true; }
    if (showMinimapModal_) { showMinimapModal_ = false; return true; }
    if (showGitHeatmapModal_) { showGitHeatmapModal_ = false; return true; }
    if (showDepMatrixModal_) { showDepMatrixModal_ = false; return true; }
    if (showLogViewerModal_) { showLogViewerModal_ = false; return true; }
    if (showWorkspaceHudModal_) { showWorkspaceHudModal_ = false; return true; }
    if (showDiffCanvas_) { showDiffCanvas_ = false; return true; }
    if (showApiKeyVaultModal_) { showApiKeyVaultModal_ = false; return true; }
    if (showAiHistoryModal_) { showAiHistoryModal_ = false; return true; }
    if (showLicenseModalMgr_) { showLicenseModalMgr_ = false; return true; }
    if (showUpdaterModal_) { showUpdaterModal_ = false; return true; }
    if (showLanguagesModal_) { showLanguagesModal_ = false; return true; }
    if (showSnippetsModal_) { showSnippetsModal_ = false; return true; }
    if (showTasksModal_) { showTasksModal_ = false; return true; }
    if (showBookmarksModal_) { showBookmarksModal_ = false; return true; }
    if (showTodosModal_) { showTodosModal_ = false; return true; }
    if (showThemesModal_) { showThemesModal_ = false; return true; }
    if (showIncludesModal_) { showIncludesModal_ = false; return true; }
    if (showEnvModal_) { showEnvModal_ = false; return true; }
    if (showLicenseModal_) { showLicenseModal_ = false; return true; }
    if (showHexModal_) { showHexModal_ = false; return true; }
    if (showScratchpadModal_) { showScratchpadModal_ = false; return true; }
    if (showBreadcrumbsModal_) { showBreadcrumbsModal_ = false; return true; }
    if (showRegexLabModal_) { showRegexLabModal_ = false; return true; }
    if (showLayoutsModal_) { showLayoutsModal_ = false; return true; }
    if (showTimelineModal_) { showTimelineModal_ = false; return true; }
    if (showPkgModal_) { showPkgModal_ = false; return true; }
    if (showTestAdaptersModal_) { showTestAdaptersModal_ = false; return true; }
    if (showExplorerModal_) { showExplorerModal_ = false; return true; }
    if (showCrashDumpModal_) { showCrashDumpModal_ = false; return true; }
    if (showDocGenModal_) { showDocGenModal_ = false; return true; }
    if (showTelemetryModal_) { showTelemetryModal_ = false; return true; }
    if (showBloatModal_) { showBloatModal_ = false; return true; }
    if (showFormatStudioModal_) { showFormatStudioModal_ = false; return true; }
    if (showCMakeGraphModal_) { showCMakeGraphModal_ = false; return true; }
    if (showClipboardRingModal_) { showClipboardRingModal_ = false; return true; }
    if (showHealthAuditModal_) { showHealthAuditModal_ = false; return true; }
    return false;
}

std::string IdeShell::pulseRedirectLabel(const zd::events::PulseEvent& ev) const {
    if (!ev.resourceFile.empty()) {
        return "Open " + std::filesystem::path(ev.resourceFile).filename().string() +
               ":" + std::to_string(std::max(1, ev.resourceLine));
    }
    const std::string& src = ev.source;
    if (src == "ext.actions") return "Open Git Studio -> Actions";
    if (src == "ext.prs") return "Open Pull Requests Studio";
    if (src == "ext.issues") return "Open Issues Tracker";
    if (src == "ext.symbols") return "Open Binary Symbol Inspector";
    if (src == "ext.bench_tracker") return "Open Benchmark Tracker";
    if (src == "ext.rest") return "Open REST API Client";
    if (src == "ext.minimap") return "Open Code Minimap";
    if (src == "ext.git_heatmap") return "Open Git Churn Heatmap";
    if (src == "ext.dep_matrix") return "Open Dependency Matrix";
    if (src == "ext.log_viewer") return "Open Log Viewer";
    if (src == "ext.workspace_hud") return "Open Workspace HUD";
    if (src == "ext.docs_browser") return "Open Documentation Browser";
    if (src == "ext.snippets") return "Open Snippets Manager";
    if (src == "ext.tasks") return "Open Tasks Runner";
    if (src == "ext.bookmarks") return "Open Bookmarks";
    if (src == "ext.todos") return "Open TODO Scanner";
    if (src == "ext.themes") return "Open Theme Studio";
    if (src == "ext.keybinds") return "Open Keyboard Shortcuts";
    if (src == "ext.includes") return "Open Include Manager";
    if (src == "ext.env") return "Open Env Profiles";
    if (src == "ext.license") return "Open License / SPDX Checker";
    if (src == "ext.hexview") return "Open Hex Inspector";
    if (src == "ext.scratchpad") return "Open Scratchpad";
    if (src == "ext.breadcrumbs") return "Open Breadcrumbs";
    if (src == "ext.regexlab") return "Open Regex Lab";
    if (src == "ext.layouts") return "Open Layout Presets";
    if (src == "ext.timeline") return "Open File Timeline";
    if (src == "ext.pkg") return "Open Package Bridge";
    if (src == "ext.test_adapters") return "Open Test Adapters";
    if (src == "ext.explorer") return "Open Compiler Explorer";
    if (src == "ext.crashdump") return "Open Crash Dump Analyzer";
    if (src == "ext.docs") return "Open Doxygen Generator";
    if (src == "ext.telemetry") return "Open Telemetry Strip";
    if (src == "ext.bloat") return "Open Binary Size Analyzer";
    if (src == "ext.format_studio") return "Open Format Studio";
    if (src == "ext.cmake_graph") return "Open CMake Graph";
    if (src == "ext.clipboard_ring") return "Open Clipboard Ring";
    if (src == "ext.health_audit") return "Open Project Health Audit";
    if (src.rfind("build.", 0) == 0 || src == "compiler" || src.rfind("lsp.", 0) == 0) return "Open Problems Tab";
    if (src == "ide.workspace") return "Open Explorer";
    if (src == "resolve" || src.rfind("ext.", 0) == 0) return "Open Foundry / Resolve";
    if (ev.category == zd::events::EventCategory::Toolchain) return "Open Toolchain Inventory";
    if (ev.category == zd::events::EventCategory::Ai) return "Open AI Studio";
    if (ev.category == zd::events::EventCategory::Job) return "Open Terminal / Jobs";
    return "Open Foundry / Resolve";
}

void IdeShell::redirectPulseEvent(const zd::events::PulseEvent& ev) {
    pulse_.acknowledge(ev.id);
    if (!ev.resourceFile.empty()) {
        openFileAtLocation(ev.resourceFile, std::max(1, ev.resourceLine), 1);
        return;
    }
    const std::string& src = ev.source;
    if (src == "ext.actions") {
        activeSidebar_ = SidebarView::Vcs; sidebarOpen_ = true; vcsActiveTab_ = 5;
        if (!cachedGhExe_.empty() && !actionRunsLoaded_) startAsyncActionsRefresh();
        return;
    }
    if (src == "ext.prs") { showPrStudioModal_ = true; return; }
    if (src == "ext.issues") { showIssuesModal_ = true; return; }
    if (src == "ext.symbols") { showSymbolInspectorModal_ = true; return; }
    if (src == "ext.bench_tracker") { showBenchTrackerModal_ = true; return; }
    if (src == "ext.rest") { showRestClientModal_ = true; return; }
    if (src == "ext.minimap") { showMinimapModal_ = true; return; }
    if (src == "ext.git_heatmap") { showGitHeatmapModal_ = true; return; }
    if (src == "ext.dep_matrix") { showDepMatrixModal_ = true; return; }
    if (src == "ext.log_viewer") { showLogViewerModal_ = true; return; }
    if (src == "ext.workspace_hud") { showWorkspaceHudModal_ = true; return; }
    if (src == "ext.docs_browser") { showDocsBrowserModal_ = true; return; }
    if (src == "ext.snippets") { showSnippetsModal_ = true; return; }
    if (src == "ext.tasks") { showTasksModal_ = true; return; }
    if (src == "ext.bookmarks") { showBookmarksModal_ = true; return; }
    if (src == "ext.todos") { showTodosModal_ = true; return; }
    if (src == "ext.themes") { showThemesModal_ = true; return; }
    if (src == "ext.keybinds") { showKeybindsModal_ = true; return; }
    if (src == "ext.includes") { showIncludesModal_ = true; return; }
    if (src == "ext.env") { showEnvModal_ = true; return; }
    if (src == "ext.license") { showLicenseModal_ = true; return; }
    if (src == "ext.hexview") { showHexModal_ = true; return; }
    if (src == "ext.scratchpad") { showScratchpadModal_ = true; return; }
    if (src == "ext.breadcrumbs") { showBreadcrumbsModal_ = true; return; }
    if (src == "ext.regexlab") { showRegexLabModal_ = true; return; }
    if (src == "ext.layouts") { showLayoutsModal_ = true; return; }
    if (src == "ext.timeline") { showTimelineModal_ = true; startAsyncTimelineLoad(); return; }
    if (src == "ext.pkg") { showPkgModal_ = true; return; }
    if (src == "ext.test_adapters") { showTestAdaptersModal_ = true; return; }
    if (src == "ext.explorer") { showExplorerModal_ = true; return; }
    if (src == "ext.crashdump") { showCrashDumpModal_ = true; return; }
    if (src == "ext.docs") { showDocGenModal_ = true; return; }
    if (src == "ext.telemetry") { showTelemetryModal_ = true; return; }
    if (src == "ext.bloat") { showBloatModal_ = true; return; }
    if (src == "ext.format_studio") { showFormatStudioModal_ = true; return; }
    if (src == "ext.cmake_graph") { showCMakeGraphModal_ = true; return; }
    if (src == "ext.clipboard_ring") { showClipboardRingModal_ = true; return; }
    if (src == "ext.health_audit") { showHealthAuditModal_ = true; return; }
    if (src.rfind("build.", 0) == 0 || src == "compiler" || src.rfind("lsp.", 0) == 0) {
        openBottomTab(BottomTab::Problems);
        return;
    }
    if (src == "ide.workspace") {
        activeSidebar_ = SidebarView::Explorer; sidebarOpen_ = true;
        return;
    }
    if (ev.category == zd::events::EventCategory::Toolchain) {
        activeSidebar_ = SidebarView::Toolchain; sidebarOpen_ = true;
        return;
    }
    if (ev.category == zd::events::EventCategory::Ai) {
        activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true;
        return;
    }
    if (ev.category == zd::events::EventCategory::Job) {
        openBottomTab(BottomTab::Terminal);
        return;
    }
    activeSidebar_ = SidebarView::Extensions; sidebarOpen_ = true;
}

void IdeShell::renderBottomNotifications() {
    auto savePulse = [this]() {
        if (!workspaceRoot_.empty()) {
            pulse_.saveJournal(workspaceRoot_ / ".zerodeaths" / "events.jsonl");
        }
    };
    auto filterBtn = [&](const char* label, int val) {
        const bool active = (pulseCategoryFilter_ == val);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.784f, 0.196f, 0.255f, 0.85f));
        if (ImGui::SmallButton(label)) pulseCategoryFilter_ = val;
        if (active) ImGui::PopStyleColor();
    };
    filterBtn("All", -1);
    wrapBeforeButton("Problems"); filterBtn("Problems", static_cast<int>(zd::events::EventCategory::Problem));
    wrapBeforeButton("Extensions"); filterBtn("Extensions", static_cast<int>(zd::events::EventCategory::Extension));
    wrapBeforeButton("Toolchains"); filterBtn("Toolchains", static_cast<int>(zd::events::EventCategory::Toolchain));
    wrapBeforeButton("AI"); filterBtn("AI", static_cast<int>(zd::events::EventCategory::Ai));
    wrapBeforeButton("Jobs"); filterBtn("Jobs", static_cast<int>(zd::events::EventCategory::Job));

    wrapBeforeButton("Resolved");
    ImGui::Checkbox("Resolved##pulse_sr", &pulseShowResolved_);
    wrapBeforeButton("Ack All");
    if (ImGui::SmallButton("Ack All")) { pulse_.acknowledgeAll(); savePulse(); }
    wrapBeforeButton("Clear Acked");
    if (ImGui::SmallButton("Clear Acked")) { pulse_.clearAcknowledged(); savePulse(); }
    wrapBeforeButton("Clear All");
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.14f, 0.18f, 0.85f));
    if (ImGui::SmallButton("Clear All")) { pulse_.clear(); savePulse(); }
    ImGui::PopStyleColor();

    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##zd_pulse_flt", "Filter notifications by title, source, file, or code...",
                             pulseFilterBuf_, sizeof(pulseFilterBuf_));

    std::string qLow = pulseFilterBuf_;
    std::transform(qLow.begin(), qLow.end(), qLow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    const auto list = pulse_.events(pulseShowResolved_);
    std::unordered_map<std::string, bool> presentIds;
    for (const auto& e : list) presentIds[e.id] = true;

    std::string pendingDismissId;
    const zd::events::PulseEvent* pendingRedirectEv = nullptr;

    auto matchesFilter = [&](const zd::events::PulseEvent& ev) -> bool {
        if (pulseCategoryFilter_ >= 0 && static_cast<int>(ev.category) != pulseCategoryFilter_) return false;
        if (!qLow.empty()) {
            std::string hay = ev.title + " " + ev.message + " " + ev.source + " " + ev.code + " " + ev.resourceFile;
            std::transform(hay.begin(), hay.end(), hay.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (hay.find(qLow) == std::string::npos) return false;
        }
        return true;
    };

    if (beginHiddenScroll("##zd_pulse_list", ImVec2(0, 0), true)) {
        if (list.empty()) {
            ImGui::TextDisabled("No notifications recorded.");
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        auto drawEventRow = [&](const zd::events::PulseEvent& ev, bool indented) {
            if (indented) ImGui::Indent(16.0f);
            ImU32 accentU32 = palette::kIceBlue;
            if (ev.severity == zd::events::EventSeverity::Success) accentU32 = palette::kEmerald;
            else if (ev.severity == zd::events::EventSeverity::Warning) accentU32 = palette::kGold;
            else if (ev.severity >= zd::events::EventSeverity::Error) accentU32 = palette::kCrimsonHot;

            const ImVec2 rowStart = ImGui::GetCursorScreenPos();
            const float availW = std::max(140.0f, ImGui::GetContentRegionAvail().x);
            const float rightBtnsW = ev.acknowledged ? 82.0f : 122.0f;
            const float clickW = std::max(80.0f, availW - rightBtnsW);
            const float rowH = ImGui::GetTextLineHeight() + 8.0f;

            // Left accent stripe
            dl->AddRectFilled(rowStart, ImVec2(rowStart.x + 3.0f, rowStart.y + rowH),
                              ev.acknowledged ? (accentU32 & 0x66FFFFFFu) : accentU32, 1.5f);

            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 7.0f);
            std::string rowText = std::string("[") + zd::events::severityLabel(ev.severity) + "]" +
                                  (ev.acknowledged ? " " : "* ") + ev.title +
                                  "  (" + ev.source +
                                  (ev.occurrenceCount > 1 ? (", x" + std::to_string(ev.occurrenceCount)) : "") + ")";
            if (ImGui::Selectable((rowText + "##psel_" + ev.id).c_str(), false, 0, ImVec2(clickW - 8.0f, rowH))) {
                pendingRedirectEv = &ev;
            }
            if (ImGui::IsItemHovered()) {
                const std::string dest = pulseRedirectLabel(ev);
                ImGui::SetTooltip("%s\nSource: %s | Code: %s%s\nClick to %s",
                                  ev.message.empty() ? ev.title.c_str() : ev.message.c_str(),
                                  ev.source.c_str(), ev.code.c_str(),
                                  ev.resourceFile.empty() ? "" : ("\nFile: " + ev.resourceFile + ":" + std::to_string(ev.resourceLine)).c_str(),
                                  dest.c_str());
            }

            // Right-side action buttons (always visible, never clipped off screen)
            ImGui::SameLine(0.0f, 4.0f);
            if (!ev.acknowledged) {
                if (ImGui::SmallButton(("Ack##pa_" + ev.id).c_str())) {
                    pulse_.acknowledge(ev.id);
                    savePulse();
                }
                ImGui::SameLine(0.0f, 3.0f);
            }
            if (ImGui::SmallButton(("Go##pg_" + ev.id).c_str())) {
                pendingRedirectEv = &ev;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", pulseRedirectLabel(ev).c_str());
            }
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton(("X##pd_" + ev.id).c_str())) {
                pendingDismissId = ev.id;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Dismiss notification");
            }
            if (indented) ImGui::Unindent(16.0f);
        };

        int rendered = 0;
        for (int i = static_cast<int>(list.size()) - 1; i >= 0; --i) {
            const auto& ev = list[static_cast<std::size_t>(i)];
            // Only skip children whose parent is currently present in the visible list
            if (!ev.parentEventId.empty() && presentIds.count(ev.parentEventId) > 0) continue;
            if (!matchesFilter(ev)) continue;

            ++rendered;
            const auto children = pulse_.consequencesOf(ev.id);
            if (!children.empty()) {
                const std::string hdr = ev.title + " (" + std::to_string(children.size()) +
                                        " linked)##inc_" + ev.id;
                if (ImGui::TreeNodeEx(hdr.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                    drawEventRow(ev, false);
                    for (const auto& ch : children) {
                        drawEventRow(ch, true);
                    }
                    ImGui::TreePop();
                }
            } else {
                drawEventRow(ev, false);
            }
        }
        if (rendered == 0 && !list.empty()) {
            ImGui::TextDisabled("No notifications match the current filter.");
        }
    }
    endHiddenScroll();

    // Perform redirect / dismiss after iteration so references remain valid
    if (pendingRedirectEv) {
        const zd::events::PulseEvent copy = *pendingRedirectEv;
        redirectPulseEvent(copy);
        savePulse();
    }
    if (!pendingDismissId.empty()) {
        pulse_.dismiss(pendingDismissId);
        savePulse();
    }
}

void IdeShell::renderCommandPaletteModal() {
    if (!showCmdPalette_) return;
    if (workbench_.fileExplorer && workbench_.fileExplorer->fileFinder.showFFWindow) {
        workbench_.fileExplorer->fileFinder.showFFWindow = false;
        workbench_.fileExplorer->setEditorsBlockInput(false);
    }

    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float defaultW = std::min(720.0f, vp->Size.x - 48.0f);
    const float defaultH = std::min(500.0f, vp->Size.y - 120.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + 76.0f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(defaultW, defaultH), ImGuiCond_Appearing);
    const ImGuiWindowFlags pFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    if (!ImGui::Begin("Unified Palette  —  Files, Commands, Symbols & Extensions", &showCmdPalette_, pFlags)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimson);
    if (paletteNeedsFocus_) {
        ImGui::SetKeyboardFocusHere();
        paletteNeedsFocus_ = false;
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##zd_cmd_filter",
                             "Type to search anything  ( > commands   @ symbols   : line )",
                             cmdFilterBuf_, sizeof(cmdFilterBuf_));
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        showCmdPalette_ = false;
        ImGui::End();
        return;
    }

    // Dynamic scope filter pills
    static const char* kScopes[] = {"All", "Files", "Cmds >", "Ext", "Symbols @", "Git", "TUI"};
    for (int si = 0; si < 7; ++si) {
        if (si > 0) wrapBeforeButton(kScopes[si], 4.0f);
        const bool active = (paletteScopeIdx_ == si);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, palette::crimsonVec(0.88f));
        if (ImGui::SmallButton(kScopes[si])) {
            paletteScopeIdx_ = si;
            paletteSelectedIdx_ = 0;
            paletteNeedsFocus_ = true;
            // Keep prefix aligned with Commands / Symbols pill clicks
            if (si == 2 && cmdFilterBuf_[0] != '>') {
                std::string cur = cmdFilterBuf_;
                if (!cur.empty() && (cur[0] == '@' || cur[0] == ':')) cur.erase(0, 1);
                std::snprintf(cmdFilterBuf_, sizeof(cmdFilterBuf_), ">%s", cur.c_str());
            } else if (si == 4 && cmdFilterBuf_[0] != '@') {
                std::string cur = cmdFilterBuf_;
                if (!cur.empty() && (cur[0] == '>' || cur[0] == ':')) cur.erase(0, 1);
                std::snprintf(cmdFilterBuf_, sizeof(cmdFilterBuf_), "@%s", cur.c_str());
            } else if (si != 2 && si != 4 && (cmdFilterBuf_[0] == '>' || cmdFilterBuf_[0] == '@')) {
                std::string cur = cmdFilterBuf_ + 1;
                std::snprintf(cmdFilterBuf_, sizeof(cmdFilterBuf_), "%s", cur.c_str());
            }
        }
        if (active) ImGui::PopStyleColor();
    }
    ImGui::Separator();

    // Determine effective mode from prefix or active scope pill
    std::string rawQ = cmdFilterBuf_;
    if (rawQ != paletteLastQuery_) {
        paletteLastQuery_ = rawQ;
        paletteSelectedIdx_ = 0;
    }

    int effectiveScope = paletteScopeIdx_;
    bool goToLineMode = false;
    int targetLineNum = 0;
    std::string needle = rawQ;
    if (!needle.empty() && needle[0] == '>') {
        effectiveScope = 2;
        needle.erase(0, 1);
    } else if (!needle.empty() && needle[0] == '@') {
        effectiveScope = 4;
        needle.erase(0, 1);
    } else if (!needle.empty() && needle[0] == ':') {
        goToLineMode = true;
        needle.erase(0, 1);
        targetLineNum = std::max(1, static_cast<int>(std::strtol(needle.c_str(), nullptr, 10)));
    }
    while (!needle.empty() && std::isspace(static_cast<unsigned char>(needle.front()))) needle.erase(needle.begin());
    std::string qLow = needle;
    std::transform(qLow.begin(), qLow.end(), qLow.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    // Fuzzy subsequence scorer (prefix > word start > substring > ordered subsequence)
    auto scoreFuzzy = [&](const std::string& cat, const std::string& lbl) -> int {
        if (qLow.empty()) return 1;
        std::string lLow = lbl;
        std::transform(lLow.begin(), lLow.end(), lLow.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lLow.rfind(qLow, 0) == 0) return 1000 - static_cast<int>(lLow.size());
        const auto pos = lLow.find(qLow);
        if (pos != std::string::npos) {
            const bool wordBoundary = (pos == 0) || !std::isalnum(static_cast<unsigned char>(lLow[pos - 1]));
            return (wordBoundary ? 700 : 500) - static_cast<int>(pos);
        }
        std::string hay = cat + " " + lbl;
        std::transform(hay.begin(), hay.end(), hay.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (hay.find(qLow) != std::string::npos) return 350;

        // Ordered fuzzy subsequence on label
        std::size_t qi = 0;
        int score = 100;
        int prevMatch = -2;
        for (std::size_t hi = 0; hi < lLow.size() && qi < qLow.size(); ++hi) {
            if (lLow[hi] == qLow[qi]) {
                if (static_cast<int>(hi) == prevMatch + 1) score += 12;
                else if (hi == 0 || !std::isalnum(static_cast<unsigned char>(lLow[hi - 1]))) score += 8;
                prevMatch = static_cast<int>(hi);
                ++qi;
            }
        }
        return (qi == qLow.size()) ? score : 0;
    };

    struct PaletteItem {
        std::string category;
        std::string label;
        std::string shortcut;
        int score = 0;
        std::function<void()> run;
    };

    std::vector<PaletteItem> items;
    std::unordered_map<std::string, bool> seenLabels;
    auto isExtCat = [](const std::string& cat) {
        return cat == "Snippets" || cat == "Tasks" || cat == "Bookmarks" || cat == "TODOs" ||
               cat == "Themes" || cat == "Keybinds" || cat == "Includes" || cat == "Env" ||
               cat == "License" || cat == "Hex" || cat == "Scratchpad" || cat == "Breadcrumbs" ||
               cat == "Regex" || cat == "Layouts" || cat == "Timeline" || cat == "Packages" ||
               cat == "Tests" || cat == "Explorer" || cat == "CrashDump" || cat == "Docs" ||
               cat == "Telemetry" || cat == "Bloat" || cat == "Format" || cat == "CMake" ||
               cat == "Clipboard" || cat == "Health";
    };

    auto allowCat = [&](const std::string& cat) -> bool {
        if (goToLineMode) return cat == "Line";
        if (effectiveScope == 0) return true;
        if (effectiveScope == 1) return cat == "File";
        if (effectiveScope == 2) return cat != "File" && cat != "Symbol";
        if (effectiveScope == 3) return isExtCat(cat);
        if (effectiveScope == 4) return cat == "Symbol";
        if (effectiveScope == 5) return cat == "Git" || cat == "Timeline";
        if (effectiveScope == 6) return cat == "TUI" || cat == "Terminal";
        return true;
    };

    auto add = [&](std::string cat, std::string lbl, std::string sc, std::function<void()> fn) {
        if (!allowCat(cat)) return;
        const int scVal = scoreFuzzy(cat, lbl);
        if (scVal <= 0) return;
        const std::string key = cat + "|" + lbl;
        if (seenLabels.count(key)) return;
        seenLabels[key] = true;
        items.push_back({std::move(cat), std::move(lbl), std::move(sc), scVal, std::move(fn)});
    };

    // Go-to-line mode (`:123`)
    if (goToLineMode) {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            const std::string fp = api->path();
            items.push_back({"Line", "Go to line " + std::to_string(targetLineNum) + " in " +
                                         std::filesystem::path(fp).filename().string(),
                             "Enter", 2000, [this, fp, targetLineNum]() { openFileAtLocation(fp, targetLineNum, 1); }});
        } else {
            items.push_back({"Line", "No active file open to jump to line", "", 1, []() {}});
        }
    }

    // Active-file C/C++ Symbols (`@` or All)
    if (!goToLineMode && (effectiveScope == 0 || effectiveScope == 4)) {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            const std::string fp = api->path();
            if (fp != cppCachePath_ || api->version() != cppCacheVersion_) {
                const std::string src = api->text();
                cppOutlineCache_ = zd::cpp::CppTools::parseOutline(src);
                cppIncludesCache_ = zd::cpp::CppTools::parseIncludes(src);
                cppCachePath_ = fp;
                cppCacheVersion_ = api->version();
            }
            for (const auto& sym : cppOutlineCache_) {
                add("Symbol", sym.name + "  [" + sym.kind + "] :" + std::to_string(sym.line),
                    "", [this, fp, ln = sym.line]() { openFileAtLocation(fp, ln, 1); });
            }
        }
    }

    if (!goToLineMode && effectiveScope != 1 && effectiveScope != 4) {
    // Build & Debug
    add("Build", "Configure (CMake)", "", [&]() { triggerConfigure(); });
    add("Build", "Build Project", keybindManager_.chordFor("zd.build.run"), [&]() { triggerBuild(); });
    add("Build", "Build & Run Target", "", [&]() { triggerBuildAndRun(); });
    add("Build", "Run Selected Target", keybindManager_.chordFor("zd.run.no_debug"), [&]() { triggerRunSelectedTarget(); });
    add("Build", "Run CTest", "", [&]() { triggerTest(); });
    add("Debug", "Start Debugging (With Breakpoints)", keybindManager_.chordFor("zd.debug.start"), [&]() { triggerStartDebugging(true); });
    add("Debug", "Start Debugging (No Breakpoints)", "", [&]() { triggerStartDebugging(false); });
    add("Debug", "Stop Debugging", keybindManager_.chordFor("zd.debug.stop"), [&]() { triggerStopDebugging(); });
    add("Debug", "Toggle Breakpoint at Caret", keybindManager_.chordFor("zd.debug.toggle_bp"), [&]() { toggleBreakpointAtCaret(); });

    // C/C++
    add("C++", "Switch Header / Source", keybindManager_.chordFor("zd.cpp.switch_hs"), [&]() { switchHeaderSourceActive(); });
    add("C++", "Run Active Single File", keybindManager_.chordFor("zd.cpp.run_single"), [&]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) runSingleFile(api->path(), false);
    });
    add("C++", "Run Active Single File (ASan + UBSan)", "", [&]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) runSingleFile(api->path(), true);
    });
    add("C++", "Debug Active Single File (lldb-dap)", "", [&]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) debugSingleFile(api->path());
    });
    add("C++", "View Assembly (-S -O2)", "", [&]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) previewCppTransform(api->path(), true);
    });
    add("C++", "View Preprocessed (-E)", "", [&]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) previewCppTransform(api->path(), false);
    });
    add("C++", "Format Active File (clang-format)", "", [&]() { triggerFormatActiveFile(); });
    add("C++", "Lint Active File (clang-tidy)", "", [&]() { triggerTidyActiveFile(); });

    // Git Studio
    add("Git", "Open Git Studio", keybindManager_.chordFor("zd.vcs.studio"), [&]() { selectSidebar(SidebarView::Vcs); refreshVcs(); });
    add("Git", "Refresh Status, Graph & Branches", "", [&]() { refreshVcs(); });
    add("Git", "Stage All", "", [&]() { vcs_.stageAll(); refreshVcs(); });
    add("Git", "Unstage All", "", [&]() { vcs_.unstageAll(); refreshVcs(); });
    add("Git", "Undo Last jj Operation", "", [&]() { vcs_.undoLastOperation(); refreshVcs(); });
    if (!cachedGitExe_.empty()) {
        add("Git", "Fetch All", "", [this]() { launchCommandInTerminal("git fetch", cachedGitExe_, {"fetch", "--all", "--prune"}); });
        add("Git", "Pull --rebase", "", [this]() { launchCommandInTerminal("git pull", cachedGitExe_, {"pull", "--rebase"}); });
        add("Git", "Push", "", [this]() { launchCommandInTerminal("git push", cachedGitExe_, {"push"}); });
    }

    // Views & Core
    add("View", "Explorer", "", [&]() { selectSidebar(SidebarView::Explorer); });
    add("View", "Search & Replace", keybindManager_.chordFor("zd.search"), [&]() { activeSidebar_ = SidebarView::Intel; sidebarOpen_ = true; });
    add("View", "Terminal / Sessions", keybindManager_.chordFor("zd.terminal.toggle"), [&]() { openBottomTab(BottomTab::Terminal); });
    add("View", "Problems", "", [&]() { openBottomTab(BottomTab::Problems); });
    add("View", "Diff & Merge", "", [&]() { openBottomTab(BottomTab::Diff); });
    add("View", "Tests & Sanitizers", "", [&]() { openBottomTab(BottomTab::Tests); });
    add("View", "Pulse Notifications", "", [&]() { openBottomTab(BottomTab::Notifications); });
    add("View", "Foundry & Resolve (Extensions / Conflicts)", "", [&]() { selectSidebar(SidebarView::Extensions); });
    add("View", "Welcome Screen", "", [&]() { welcome_.visible = true; });
    add("View", "Settings", "", [&]() { showSettings_ = true; });
    add("View", "Analyze Extension Conflicts", "", [&]() { runConflictAnalysis(); });
    add("View", "Rescan Workspace & Toolchain", "", [&]() {
        refreshToolchain();
        if (!workspaceRoot_.empty()) setWorkspaceRoot(workspaceRoot_);
    });

    // All Registered Extensions (Batches 1–5 + Snippets)
    add("Snippets", "Open Snippet Manager", keybindManager_.chordFor("zd.ext.snippets"), [&]() { showSnippetsModal_ = true; });
    for (const auto& sn : snippetManager_.all()) {
        add("Snippets", "Insert: " + sn.title + " [" + sn.prefix + "]", "",
            [this, sn]() { insertSnippetIntoEditor(sn); });
    }
    add("Tasks", "Open Tasks Runner", keybindManager_.chordFor("zd.ext.tasks"), [&]() { showTasksModal_ = true; });
    for (const auto& tk : taskRunner_.all()) {
        add("Tasks", "Run: " + tk.label, "", [this, tk]() { runTaskEntry(tk); });
    }
    add("Bookmarks", "Open Bookmarks", keybindManager_.chordFor("zd.ext.bookmarks"), [&]() { showBookmarksModal_ = true; });
    add("Bookmarks", "Toggle Bookmark at Caret", "", [this]() {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            int row = 0, col = 0;
            api->getCaret(row, col);
            bool added = false;
            std::string err;
            if (bookmarkManager_.toggle(api->path(), row + 1, "", opCoordinator_, pulse_, &added, &err)) {
                bookmarkManager_.saveToFile(workspaceRoot_ / ".zerodeaths" / "bookmarks.json", preservation_, opCoordinator_, pulse_, &err);
                pushToast(added ? "Bookmark added" : "Bookmark removed", ToastKind::Info);
            }
        }
    });
    for (const auto& bm : bookmarkManager_.all()) {
        add("Bookmarks", "Jump: " + bm.label, "", [this, bm]() { openFileAtLocation(bm.file, bm.line, 1); });
    }
    add("TODOs", "Open TODO / FIXME Explorer", "", [&]() {
        showTodosModal_ = true;
        if (todoItems_.empty() && !pendingTodoScan_.has_value()) startAsyncTodoScan();
    });
    add("TODOs", "Rescan Workspace TODOs", "", [&]() { startAsyncTodoScan(); });
    add("Themes", "Open Theme & Accent Studio", "", [&]() { showThemesModal_ = true; });
    for (const auto& th : themeStudio_.presets()) {
        add("Themes", "Apply: " + th.name, "", [this, th]() {
            std::string err;
            if (themeStudio_.applyPreset(th.id, opCoordinator_, pulse_, &err)) {
                applyThemeToImGui(themeStudio_.active());
                themeStudio_.saveToFile(workspaceRoot_ / ".zerodeaths" / "theme.json", preservation_, opCoordinator_, pulse_, &err);
                pushToast("Applied theme: " + th.name, ToastKind::Success);
            }
        });
    }
    add("Keybinds", "Open Keybind & Shortcut Remapper", "Ctrl+Shift+K", [&]() { showKeybindsModal_ = true; });
    add("Docs", "Open Searchable Documentation Browser", "F1", [&]() { showDocsBrowserModal_ = true; });
    add("VCS", "Open GitHub Actions Workflow Runs", "", [&]() {
        activeSidebar_ = SidebarView::Vcs;
        sidebarOpen_ = true;
        vcsActiveTab_ = 5;
        if (!cachedGhExe_.empty() && !actionRunsLoaded_) startAsyncActionsRefresh();
    });
    add("VCS", "Refresh GitHub Actions Workflow Runs", "", [&]() {
        activeSidebar_ = SidebarView::Vcs;
        sidebarOpen_ = true;
        vcsActiveTab_ = 5;
        if (cachedGhExe_.empty()) showGhInstallPrompt_ = true;
        else startAsyncActionsRefresh();
    });
    add("VCS", "Open Pull Requests & Review Studio", "", [&]() { showPrStudioModal_ = true; });
    add("VCS", "Open GitHub Issues & Triage Tracker", "", [&]() { showIssuesModal_ = true; });
    add("Debug", "Open Binary PE/ELF & Symbol Inspector", "", [&]() { showSymbolInspectorModal_ = true; });
    add("Perf", "Open Build Time & Benchmark Regression Tracker", "", [&]() { showBenchTrackerModal_ = true; });
    add("Net", "Open HTTP / REST API Client Lab", "", [&]() { showRestClientModal_ = true; });
    add("View", "Open Live Code & Diagnostics Minimap", "", [&]() { showMinimapModal_ = true; });
    add("VCS", "Open Repo Churn & Contributor Heatmap", "", [&]() { showGitHeatmapModal_ = true; });
    add("C++", "Open Header / Module Dependency Matrix", "", [&]() { showDepMatrixModal_ = true; });
    add("Tools", "Open Structured Log & JSONL Stream Viewer", "", [&]() { showLogViewerModal_ = true; });
    add("View", "Open Workspace Disk, LOC & Process HUD", "", [&]() { showWorkspaceHudModal_ = true; });
    add("AI", "Open AI Chat (Left Pane)", "", [&]() { activeAiTab_ = 0; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; });
    add("AI", "Open Antigravity ACP Client (Left Pane)", "", [&]() { activeAiTab_ = 1; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); });
    add("AI", "Open Qoder CLI Agent (Left Pane)", "", [&]() { activeAiTab_ = 2; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); });
    add("AI", "Open GitHub Copilot CLI Agent (Left Pane)", "", [&]() { activeAiTab_ = 3; activeSidebar_ = SidebarView::Ai; sidebarOpen_ = true; probeAllCliAgents(); });
    add("AI", "Open Encrypted API Keys & Endpoints Vault", "", [&]() { showApiKeyVaultModal_ = true; });
    add("AI", "Open Workspace AI Chat History", "", [&]() { archivedChats_ = chatHistoryStore_.listChats(currentWsHistoryKey_); showAiHistoryModal_ = true; });
    add("AI", "Start New AI Chat (Archive Current)", "", [&]() { startNewAiChat(); });
    add("Languages", "Open Polyglot Language Pack (26 Languages)", "", [&]() {
        languagePack_.probeInstalled(opCoordinator_, &pulse_);
        showLanguagesModal_ = true;
    });
    add("Help", "Manage License (Trial / USER / DEV / ADMIN)", "", [&]() { showLicenseModalMgr_ = true; });
    add("Help", "Check for Updates", "", [&]() { showUpdaterModal_ = true; startAsyncUpdateCheck(true); });
    add("Includes", "Open Header / Include Guard Manager", "", [&]() {
        showIncludesModal_ = true;
        if (includeReport_.headersScanned == 0 && !pendingIncludeScan_.has_value()) startAsyncIncludeScan();
    });
    add("Env", "Open Environment & Profile Switcher", "", [&]() { showEnvModal_ = true; });
    add("License", "Open License & SPDX Header Checker", "", [&]() {
        showLicenseModal_ = true;
        if (licenseReport_.filesScanned == 0 && !pendingLicenseScan_.has_value()) startAsyncLicenseScan();
    });
    add("Hex", "Open Hex & Binary Inspector", "", [&]() { showHexModal_ = true; });
    add("Scratchpad", "Open Scratchpad & Quick Notes", "", [&]() { showScratchpadModal_ = true; });
    add("Breadcrumbs", "Open Breadcrumbs & Symbol Bar", "", [&]() { showBreadcrumbsModal_ = true; });
    add("Regex", "Open Regex & Format Tester Lab", "", [&]() { showRegexLabModal_ = true; });
    add("Layouts", "Open Session & Layout Presets", "", [&]() { showLayoutsModal_ = true; });
    for (const auto& lp : layoutPresets_.all()) {
        add("Layouts", "Apply Layout: " + lp.name, "", [this, lp]() { applyLayoutPreset(lp); });
    }
    add("Timeline", "Open Git Blame & File Timeline", "", [&]() {
        showTimelineModal_ = true;
        startAsyncTimelineLoad();
    });
    add("Packages", "Open Package Bridge (vcpkg + Conan)", "", [&]() {
        pkgReport_ = packageBridge_.discover(workspaceRoot_, opCoordinator_, &pulse_);
        showPkgModal_ = true;
    });
    add("Tests", "Open Test Framework Adapter (GTest/Catch2/doctest)", "", [&]() {
        showTestAdaptersModal_ = true;
        if (discoveredTests_.empty() && !pendingTestDiscovery_.has_value()) startAsyncTestDiscovery();
    });
    add("Explorer", "Open Macro & Compiler Explorer (ASM / PP / LLVM IR)", "", [&]() { showExplorerModal_ = true; });
    add("CrashDump", "Open Crash Dump & Core Analyzer (WinDbg / LLDB)", "", [&]() { showCrashDumpModal_ = true; });
    add("Docs", "Open Doxygen / Docstring Generator", "", [&]() { showDocGenModal_ = true; });
    add("Telemetry", "Open Live Memory & Perf Telemetry", "", [&]() { showTelemetryModal_ = true; });
    add("Bloat", "Open Binary Size & Symbol Map Analyzer", "", [&]() { showBloatModal_ = true; });
    add("Format", "Open Clang-Format Style Designer", "", [&]() { showFormatStudioModal_ = true; });
    add("CMake", "Open CMake Target & Link Inspector", "", [&]() {
        cmakeGraphReport_ = cmakeGraph_.inspectFile(workspaceRoot_ / "CMakeLists.txt", opCoordinator_, &pulse_);
        showCMakeGraphModal_ = true;
    });
    add("Clipboard", "Open Clipboard Ring & Paste History", "", [&]() { showClipboardRingModal_ = true; });
    add("Health", "Open Project Health & Audit Dashboard", "", [&]() { showHealthAuditModal_ = true; });

    // Terminal & ir TUI Apps
    add("Terminal", "New Shell Session", "", [&]() { launchNewShell(); });
    add("Terminal", "Toggle TUI Mode", "", [&]() { terminalTuiMode_ = !terminalTuiMode_; openBottomTab(BottomTab::Terminal); });
    if (!cachedIrExe_.empty()) {
        for (const char* tool : {"pmon", "nettop", "fm", "gitv", "gitinfo", "sysinfo", "envv", "dua", "dbview", "request"}) {
            std::string t = tool;
            add("TUI", "ir " + t, "", [this, t]() { launchCommandInTerminal("ir " + t, cachedIrExe_, {t}, true); });
        }
        add("TUI", "ir edit (active file)", "", [this]() {
            if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
                launchCommandInTerminal("ir edit", cachedIrExe_, {"edit", api->path()}, true);
            }
        });
    }

    // Plugin commands (use stripped query so > prefix works)
    for (const auto& c : plugins_.searchCommands(needle)) {
        add(c.category, c.title, "", [this, id = c.id]() { plugins_.executeCommand(id); });
    }
    }

    // Workspace files (unified quick-open across all files, precomputed relPath)
    if (!goToLineMode && (effectiveScope == 0 || effectiveScope == 1)) {
        int fileHits = 0;
        const int maxFiles = (effectiveScope == 1) ? 80 : 40;
        for (const auto& cf : workspaceFileCache_) {
            if (effectiveScope == 0 && qLow.empty() && fileHits >= 12) break;
            if (fileHits >= maxFiles) break;
            const int scVal = scoreFuzzy("file", cf.relPath);
            if (scVal > 0) {
                // Slight boost when user specifically asked for Files or typed a path/extension
                const int boost = (effectiveScope == 1 || qLow.find('.') != std::string::npos || qLow.find('/') != std::string::npos) ? 200 : 0;
                items.push_back({"File", cf.relPath, "", scVal + boost, [this, fp = cf.fullPath]() { openFileAtLocation(fp, 1, 1); }});
                ++fileHits;
            }
        }
    }

    // Sort dynamically by relevance score when filtering
    if (!qLow.empty()) {
        std::stable_sort(items.begin(), items.end(), [](const PaletteItem& a, const PaletteItem& b) {
            return a.score > b.score;
        });
    }

    bool scrollToSelected = false;
    if (!items.empty()) {
        paletteSelectedIdx_ = std::clamp(paletteSelectedIdx_, 0, static_cast<int>(items.size()) - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) {
            paletteSelectedIdx_ = (paletteSelectedIdx_ + 1) % static_cast<int>(items.size());
            scrollToSelected = true;
        } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) {
            paletteSelectedIdx_ = (paletteSelectedIdx_ - 1 + static_cast<int>(items.size())) % static_cast<int>(items.size());
            scrollToSelected = true;
        } else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
            items[paletteSelectedIdx_].run();
            showCmdPalette_ = false;
            ImGui::End();
            return;
        }
    }

    // Dynamically compute widest badge so pills NEVER overlap labels at any font scale
    float maxBadgeW = 54.0f;
    for (const auto& it : items) {
        maxBadgeW = std::max(maxBadgeW, ImGui::CalcTextSize(it.category.c_str()).x + 16.0f);
    }
    const float labelStartX = maxBadgeW + 14.0f;
    const float listH = std::max(120.0f, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() - 6.0f);

    if (beginHiddenScroll("##zd_cp_list", ImVec2(0, listH), false)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float rowW = ImGui::GetContentRegionAvail().x;
        const float rowH = std::max(26.0f, ImGui::GetTextLineHeight() + 9.0f);
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const auto& it = items[i];
            const bool sel = (i == paletteSelectedIdx_);
            if (sel) ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.831f, 0.200f, 0.267f, 0.34f));
            if (ImGui::Selectable(("##cp_" + std::to_string(i)).c_str(), sel, 0, ImVec2(rowW, rowH))) {
                it.run();
                showCmdPalette_ = false;
            }
            if (sel) {
                ImGui::PopStyleColor();
                if (scrollToSelected) ImGui::SetScrollHereY(0.5f);
            }

            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            if (sel) {
                dl->AddRectFilled(a, ImVec2(a.x + 3.0f, b.y), palette::kCrimsonHot, 1.0f);
            }
            ImU32 catCol = palette::kAsh;
            if (it.category == "Build") catCol = palette::kCrimsonHot;
            else if (it.category == "Debug") catCol = palette::kEmerald;
            else if (it.category == "C++") catCol = palette::kIceBlue;
            else if (it.category == "Git") catCol = palette::kGold;
            else if (it.category == "TUI" || it.category == "Terminal") catCol = palette::kCyan;
            else if (it.category == "Snippets") catCol = palette::kEmerald;
            else if (it.category == "Tasks") catCol = palette::kGold;
            else if (it.category == "Bookmarks") catCol = palette::kCyan;
            else if (it.category == "TODOs") catCol = palette::kCrimsonHot;
            else if (it.category == "Themes") catCol = palette::kAmethyst;
            else if (it.category == "Keybinds") catCol = palette::kIceBlue;
            else if (it.category == "Includes" || it.category == "License") catCol = palette::kGold;
            else if (it.category == "Env" || it.category == "Hex" || it.category == "Scratchpad") catCol = palette::kCyan;
            else if (it.category == "Breadcrumbs" || it.category == "Layouts" || it.category == "Packages") catCol = palette::kEmerald;
            else if (it.category == "Regex" || it.category == "Timeline") catCol = palette::kAmethyst;
            else if (it.category == "Tests" || it.category == "Docs") catCol = palette::kIceBlue;
            else if (it.category == "Explorer" || it.category == "CrashDump" || it.category == "Telemetry") catCol = palette::kCrimsonHot;
            else if (it.category == "Bloat" || it.category == "CMake") catCol = palette::kGold;
            else if (it.category == "Format" || it.category == "Clipboard") catCol = palette::kCyan;
            else if (it.category == "Health") catCol = palette::kEmerald;
            else if (it.category == "File" || it.category == "Symbol" || it.category == "Line") catCol = palette::kAmethyst;

            const float midY = (a.y + b.y) * 0.5f;
            drawBadgePill(dl, ImVec2(a.x + maxBadgeW * 0.5f + 4.0f, midY), it.category.c_str(),
                          (catCol & 0x00FFFFFFu) | 0x36000000u, catCol);

            float rightReserve = 12.0f;
            if (!it.shortcut.empty()) {
                rightReserve = ImGui::CalcTextSize(it.shortcut.c_str()).x + 26.0f;
            }
            dl->PushClipRect(ImVec2(a.x + labelStartX, a.y), ImVec2(b.x - rightReserve, b.y), true);
            dl->AddText(ImVec2(a.x + labelStartX, midY - ImGui::GetTextLineHeight() * 0.5f),
                        sel ? palette::kIvory : palette::kBone, it.label.c_str());
            dl->PopClipRect();

            if (!it.shortcut.empty()) {
                const ImVec2 ks = ImGui::CalcTextSize(it.shortcut.c_str());
                const ImVec2 kb(b.x - 8.0f, midY + ks.y * 0.5f + 1.5f);
                const ImVec2 ka(kb.x - ks.x - 10.0f, midY - ks.y * 0.5f - 1.5f);
                dl->AddRectFilled(ka, kb, IM_COL32(28, 34, 48, 255), 3.0f);
                dl->AddRect(ka, kb, IM_COL32(72, 86, 112, 200), 3.0f);
                dl->AddText(ImVec2(ka.x + 5.0f, ka.y + 1.5f), palette::kBone, it.shortcut.c_str());
            }
        }
        if (items.empty()) ImGui::TextDisabled("No matching files, commands, or symbols.");
    }
    endHiddenScroll();
    ImGui::Separator();
    ImGui::TextDisabled("%zu result(s)   •   Ctrl+P All/Files   •   Ctrl+Shift+P Commands   •   @ Symbol   •   : Line",
                        items.size());
    ImGui::End();
}

void IdeShell::insertSnippetIntoEditor(const zd::extensions::SnippetEntry& s) {
    ImGui::SetClipboardText(s.body.c_str());
    auto* api = workbench_.activeApi();
    if (!api) {
        pushToast("Copied snippet '" + s.title + "' (no active editor)", ToastKind::Info);
        return;
    }
    int row = 0, col = 0;
    api->getCaret(row, col);
    std::string doc = api->text();
    // Compute byte offset for (row, col)
    std::size_t off = 0;
    int curRow = 0;
    while (off < doc.size() && curRow < row) {
        if (doc[off] == '\n') ++curRow;
        ++off;
    }
    int curCol = 0;
    while (off < doc.size() && doc[off] != '\n' && curCol < col) {
        ++off;
        ++curCol;
    }
    doc.insert(off, s.body);
    api->setContent(doc);
    api->forceColorUpdate();
    api->requestFocus();
    pushToast("Inserted snippet: " + s.title, ToastKind::Success);
    zd::events::PulseEvent ev;
    ev.source = "ext.snippets";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = zd::events::EventSeverity::Info;
    ev.code = "SNIPPET_INSERTED";
    ev.title = "Inserted snippet: " + s.title;
    ev.message = s.prefix + " (" + s.language + ")";
    ev.workspace = workspaceRoot_.filename().string();
    pulse_.publish(std::move(ev));
}

void IdeShell::renderSnippetsModal() {
    if (!showSnippetsModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(760.0f, 520.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Snippet Manager (zd.editor.snippets)", &showSnippetsModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kEmerald);

    static const char* kLangs[] = {"all", "cpp", "c", "cmake", "rust", "general"};
    ImGui::SetNextItemWidth(110.0f);
    ImGui::Combo("##sn_lang", &snippetLangIdx_, kLangs, 6);
    wrapSameLine(200.0f);
    ImGui::SetNextItemWidth(std::max(140.0f, ImGui::GetContentRegionAvail().x));
    ImGui::InputTextWithHint("##sn_filter", "Filter by title, prefix, or description...",
                             snippetFilterBuf_, sizeof(snippetFilterBuf_));
    ImGui::Separator();

    const auto items = snippetManager_.filter(snippetFilterBuf_, kLangs[std::clamp(snippetLangIdx_, 0, 5)]);
    if (selectedSnippetId_.empty() && !items.empty()) {
        selectedSnippetId_ = items.front().id;
    }

    const zd::extensions::SnippetEntry* selected = nullptr;
    for (const auto& s : items) {
        if (s.id == selectedSnippetId_) { selected = &s; break; }
    }

    if (ImGui::BeginTable("##zd_sn_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV,
                          ImVec2(0, 260.0f))) {
        ImGui::TableSetupColumn("List", ImGuiTableColumnFlags_WidthFixed, 250.0f);
        ImGui::TableSetupColumn("Preview", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextColumn();
        if (beginHiddenScroll("##zd_sn_list", ImVec2(0, 0), false)) {
            for (const auto& s : items) {
                const std::string lbl = "[" + s.language + "] " + s.title + " (" + s.prefix + ")##sn_" + s.id;
                if (ImGui::Selectable(lbl.c_str(), s.id == selectedSnippetId_)) {
                    selectedSnippetId_ = s.id;
                    selected = &s;
                }
            }
            if (items.empty()) ImGui::TextDisabled("No matching snippets.");
        }
        endHiddenScroll();

        ImGui::TableNextColumn();
        if (selected) {
            ImGui::TextColored(palette::ivoryVec(), "%s", selected->title.c_str());
            ImGui::TextDisabled("Prefix: %s  |  Lang: %s  |  %s",
                                selected->prefix.c_str(), selected->language.c_str(),
                                selected->builtin ? "built-in" : "user");
            if (!selected->description.empty()) ImGui::TextWrapped("%s", selected->description.c_str());
            if (ImGui::SmallButton("Insert into Editor")) {
                insertSnippetIntoEditor(*selected);
                showSnippetsModal_ = false;
            }
            wrapBeforeButton("Copy##sn_cp");
            if (ImGui::SmallButton("Copy##sn_cp")) {
                ImGui::SetClipboardText(selected->body.c_str());
                pushToast("Copied snippet to clipboard", ToastKind::Info);
            }
            if (!selected->builtin) {
                wrapBeforeButton("Delete##sn_del");
                if (ImGui::SmallButton("Delete##sn_del")) {
                    std::string err;
                    if (snippetManager_.removeSnippet(selected->id, opCoordinator_, pulse_, &err)) {
                        snippetManager_.saveToFile(workspaceRoot_ / ".zerodeaths" / "snippets.json",
                                                   preservation_, opCoordinator_, pulse_, &err);
                        selectedSnippetId_.clear();
                    } else {
                        pushToast(err, ToastKind::Error);
                    }
                }
            }
            ImGui::Separator();
            ImGui::InputTextMultiline("##sn_prev", const_cast<char*>(selected->body.c_str()),
                                      selected->body.size() + 1, ImVec2(-1, -1),
                                      ImGuiInputTextFlags_ReadOnly);
        } else {
            ImGui::TextDisabled("Select a snippet to preview.");
        }
        ImGui::EndTable();
    }

    ImGui::Separator();
    if (ImGui::CollapsingHeader("Create User Snippet (saved via WAL + Resolve Lease)")) {
        ImGui::InputTextWithHint("Title##snt", "e.g. Fast IO", snippetTitleBuf_, sizeof(snippetTitleBuf_));
        ImGui::InputTextWithHint("Prefix##snp", "e.g. fio", snippetPrefixBuf_, sizeof(snippetPrefixBuf_));
        ImGui::InputTextWithHint("Description##snd", "Short description", snippetDescBuf_, sizeof(snippetDescBuf_));
        ImGui::InputTextMultiline("Body##snb", snippetBodyBuf_, sizeof(snippetBodyBuf_), ImVec2(-1, 88.0f));
        if (ImGui::Button("Save Snippet")) {
            zd::extensions::SnippetEntry entry;
            entry.title = snippetTitleBuf_;
            entry.prefix = snippetPrefixBuf_;
            entry.description = snippetDescBuf_;
            entry.body = snippetBodyBuf_;
            entry.language = (snippetLangIdx_ > 0 && snippetLangIdx_ < 6) ? kLangs[snippetLangIdx_] : "cpp";
            std::string err;
            if (snippetManager_.upsertUserSnippet(entry, opCoordinator_, pulse_, &err)) {
                if (!workspaceRoot_.empty()) {
                    snippetManager_.saveToFile(workspaceRoot_ / ".zerodeaths" / "snippets.json",
                                               preservation_, opCoordinator_, pulse_, &err);
                }
                snippetTitleBuf_[0] = '\0';
                snippetPrefixBuf_[0] = '\0';
                snippetDescBuf_[0] = '\0';
                snippetBodyBuf_[0] = '\0';
                pushToast("Saved user snippet", ToastKind::Success);
            } else {
                pushToast(err, ToastKind::Error);
            }
        }
    }
    ImGui::End();
}

void IdeShell::applyThemeToImGui(const zd::extensions::ThemePreset& t) {
    ImGuiStyle& st = ImGui::GetStyle();
    st.FrameRounding = t.frameRounding;
    ImVec4* c = st.Colors;
    const ImVec4 acc(t.accent[0], t.accent[1], t.accent[2], t.accent[3]);
    const ImVec4 accH(t.accentHover[0], t.accentHover[1], t.accentHover[2], t.accentHover[3]);
    const ImVec4 panel(t.bgPanel[0], t.bgPanel[1], t.bgPanel[2], t.bgPanel[3]);
    const ImVec4 child(t.bgChild[0], t.bgChild[1], t.bgChild[2], t.bgChild[3]);
    const ImVec4 txt(t.text[0], t.text[1], t.text[2], t.text[3]);
    c[ImGuiCol_WindowBg] = panel;
    c[ImGuiCol_ChildBg] = child;
    c[ImGuiCol_Text] = txt;
    c[ImGuiCol_CheckMark] = accH;
    c[ImGuiCol_SliderGrab] = acc;
    c[ImGuiCol_SliderGrabActive] = accH;
    c[ImGuiCol_SeparatorHovered] = accH;
    c[ImGuiCol_SeparatorActive] = acc;
    c[ImGuiCol_TabSelectedOverline] = acc;
    c[ImGuiCol_ScrollbarGrabActive] = acc;
    c[ImGuiCol_NavCursor] = accH;
    c[ImGuiCol_TextSelectedBg] = ImVec4(acc.x, acc.y, acc.z, 0.30f);
    c[ImGuiCol_HeaderActive] = ImVec4(acc.x, acc.y, acc.z, 0.42f);
}

void IdeShell::runTaskEntry(const zd::extensions::TaskEntry& task) {
    const std::string resKey = "process.task." + task.id;
    auto lease = opCoordinator_.tryAcquire(resKey, zd::extensions::TaskRunner::kExtensionId,
                                           zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        pushToast("Task '" + task.label + "' is already launching", ToastKind::Warning);
        return;
    }
    zd::process::SessionLaunchSpec spec;
    spec.label = task.label;
    spec.kind = (task.kind == "build") ? zd::process::SessionKind::Build
              : (task.kind == "test")  ? zd::process::SessionKind::Test
              : (task.kind == "shell") ? zd::process::SessionKind::Shell
                                       : zd::process::SessionKind::Tool;
    spec.executable = task.command;
    spec.args = task.args;
    spec.workingDirectory = task.workingDir.empty() ? workspaceRoot_ : std::filesystem::path(task.workingDir);
    spec.usePseudoConsole = task.autoTui;
    selectedSessionId_ = sessions_.start(spec);
    opCoordinator_.release(lease);

    zd::events::PulseEvent ev;
    ev.source = "ext.tasks";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = zd::events::EventSeverity::Info;
    ev.code = "TASK_STARTED";
    ev.title = "Started task: " + task.label;
    ev.message = task.command;
    ev.actions = {"inspect_extensions"};
    pulse_.publish(std::move(ev));

    openBottomTab(BottomTab::Terminal);
    pushToast("Running task: " + task.label, ToastKind::Info);
}

void IdeShell::startAsyncTodoScan() {
    if (pendingTodoScan_.has_value()) return;
    std::vector<std::filesystem::path> files;
    files.reserve(workspaceFileCache_.size());
    for (const auto& cf : workspaceFileCache_) files.push_back(cf.fullPath);
    const std::filesystem::path root = workspaceRoot_;
    pendingTodoScan_ = std::async(std::launch::async, [this, root, files = std::move(files)]() {
        return todoScanner_.scanFiles(root, files, opCoordinator_, &pulse_);
    });
    pushToast("Scanning workspace for TODO / FIXME markers...", ToastKind::Info);
}

void IdeShell::renderTasksModal() {
    if (!showTasksModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(720.0f, 500.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Tasks Runner (zd.tasks.runner)", &showTasksModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kGold);
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##tk_filter", "Filter tasks...", taskFilterBuf_, sizeof(taskFilterBuf_));
    ImGui::Separator();

    const auto items = taskRunner_.filter(taskFilterBuf_);
    if (beginHiddenScroll("##zd_tk_list", ImVec2(0, 250.0f), true)) {
        for (const auto& t : items) {
            ImGui::TextColored(palette::goldVec(), "[%s]", t.kind.c_str());
            wrapSameLine(120.0f);
            ImGui::TextColored(palette::ivoryVec(), "%s", t.label.c_str());
            ImGui::TextDisabled("    %s", t.command.c_str());
            if (ImGui::SmallButton(("Run##tkr_" + t.id).c_str())) {
                runTaskEntry(t);
                showTasksModal_ = false;
            }
            if (!t.builtin) {
                wrapBeforeButton(("Delete##tkd_" + t.id).c_str());
                if (ImGui::SmallButton(("Delete##tkd_" + t.id).c_str())) {
                    std::string err;
                    if (taskRunner_.removeTask(t.id, opCoordinator_, pulse_, &err)) {
                        taskRunner_.saveToFile(workspaceRoot_ / ".zerodeaths" / "tasks.json",
                                               preservation_, opCoordinator_, pulse_, &err);
                    }
                }
            }
            ImGui::Separator();
        }
        if (items.empty()) ImGui::TextDisabled("No matching tasks.");
    }
    endHiddenScroll();

    if (ImGui::CollapsingHeader("Create Custom Task (saved via WAL + Resolve Lease)")) {
        ImGui::InputTextWithHint("Label##tkl", "e.g. Run Python Script", taskLabelBuf_, sizeof(taskLabelBuf_));
        ImGui::InputTextWithHint("Command##tkc", "e.g. python", taskCmdBuf_, sizeof(taskCmdBuf_));
        ImGui::InputTextWithHint("Args (space-separated)##tka", "e.g. -u script.py", taskArgsBuf_, sizeof(taskArgsBuf_));
        ImGui::InputTextWithHint("Kind##tkk", "build / test / shell / tool", taskKindBuf_, sizeof(taskKindBuf_));
        ImGui::Checkbox("Auto TUI Mode", &taskAutoTui_);
        if (ImGui::Button("Save Task")) {
            zd::extensions::TaskEntry entry;
            entry.label = taskLabelBuf_;
            entry.command = taskCmdBuf_;
            entry.kind = taskKindBuf_[0] ? taskKindBuf_ : "shell";
            entry.autoTui = taskAutoTui_;
            std::istringstream iss(taskArgsBuf_);
            std::string tok;
            while (iss >> tok) entry.args.push_back(std::move(tok));
            std::string err;
            if (taskRunner_.upsertTask(entry, opCoordinator_, pulse_, &err)) {
                taskRunner_.saveToFile(workspaceRoot_ / ".zerodeaths" / "tasks.json",
                                       preservation_, opCoordinator_, pulse_, &err);
                taskLabelBuf_[0] = '\0';
                taskCmdBuf_[0] = '\0';
                taskArgsBuf_[0] = '\0';
                pushToast("Saved custom task", ToastKind::Success);
            } else {
                pushToast(err, ToastKind::Error);
            }
        }
    }
    ImGui::End();
}

void IdeShell::renderBookmarksModal() {
    if (!showBookmarksModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(660.0f, 440.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Bookmarks & Breakpoint Presets (zd.editor.bookmarks)", &showBookmarksModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCyan);

    ImGui::InputTextWithHint("##bm_lbl", "Optional label for active caret...", bmLabelBuf_, sizeof(bmLabelBuf_));
    wrapBeforeButton("Toggle at Caret");
    if (ImGui::SmallButton("Toggle at Caret")) {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) {
            int row = 0, col = 0;
            api->getCaret(row, col);
            bool added = false;
            std::string err;
            if (bookmarkManager_.toggle(api->path(), row + 1, bmLabelBuf_, opCoordinator_, pulse_, &added, &err)) {
                bookmarkManager_.saveToFile(workspaceRoot_ / ".zerodeaths" / "bookmarks.json",
                                            preservation_, opCoordinator_, pulse_, &err);
                bmLabelBuf_[0] = '\0';
                pushToast(added ? "Bookmark pinned" : "Bookmark removed", ToastKind::Info);
            }
        } else {
            pushToast("Open a file first to pin a bookmark", ToastKind::Warning);
        }
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##bm_filter", "Filter bookmarks...", bmFilterBuf_, sizeof(bmFilterBuf_));
    ImGui::Separator();

    const auto items = bookmarkManager_.filter(bmFilterBuf_);
    if (beginHiddenScroll("##zd_bm_list", ImVec2(0, 0), true)) {
        for (const auto& bm : items) {
            if (ImGui::Selectable((bm.label + "  [" + std::filesystem::path(bm.file).filename().string() +
                                   ":" + std::to_string(bm.line) + "]##bm_" + bm.id).c_str())) {
                openFileAtLocation(bm.file, bm.line, 1);
                showBookmarksModal_ = false;
            }
            if (ImGui::SmallButton(("To Breakpoint##bmbp_" + bm.id).c_str())) {
                if (hasBreakpointAtLine(bm.file, bm.line) == 0) {
                    toggleBreakpointAtLine(bm.file, bm.line);
                }
                pushToast("Promoted bookmark to breakpoint", ToastKind::Success);
            }
            wrapBeforeButton(("Remove##bmr_" + bm.id).c_str());
            if (ImGui::SmallButton(("Remove##bmr_" + bm.id).c_str())) {
                std::string err;
                if (bookmarkManager_.remove(bm.id, opCoordinator_, pulse_, &err)) {
                    bookmarkManager_.saveToFile(workspaceRoot_ / ".zerodeaths" / "bookmarks.json",
                                                preservation_, opCoordinator_, pulse_, &err);
                }
            }
            ImGui::Separator();
        }
        if (items.empty()) ImGui::TextDisabled("No bookmarks yet. Open a file and click 'Toggle at Caret'.");
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderTodosModal() {
    if (!showTodosModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(780.0f, 500.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("TODO / FIXME / HACK Explorer (zd.ui.todos)", &showTodosModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimsonHot);

    const auto sum = zd::extensions::TodoScanner::summarize(todoItems_);
    if (ImGui::SmallButton(pendingTodoScan_.has_value() ? "Scanning..." : "Scan Workspace") &&
        !pendingTodoScan_.has_value()) {
        startAsyncTodoScan();
    }
    wrapSameLine(200.0f);
    ImGui::TextDisabled("Total:%d  TODO:%d  FIXME:%d  BUG:%d  HACK:%d  NOTE:%d",
                        sum.total, sum.todoCount, sum.fixmeCount, sum.bugCount, sum.hackCount, sum.noteCount);

    static const char* kTags[] = {"ALL", "TODO", "FIXME", "BUG", "HACK", "NOTE", "XXX"};
    for (int i = 0; i < 7; ++i) {
        if (i > 0) wrapBeforeButton(kTags[i]);
        const bool sel = (todoTagFilterIdx_ == i);
        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, palette::crimsonVec(0.85f));
        if (ImGui::SmallButton(kTags[i])) todoTagFilterIdx_ = i;
        if (sel) ImGui::PopStyleColor();
    }
    ImGui::Separator();

    const std::string wantTag = kTags[std::clamp(todoTagFilterIdx_, 0, 6)];
    if (beginHiddenScroll("##zd_td_list", ImVec2(0, 0), true)) {
        for (std::size_t i = 0; i < todoItems_.size(); ++i) {
            const auto& it = todoItems_[i];
            if (wantTag != "ALL" && it.tag != wantTag) continue;
            ImVec4 col = palette::blueVec();
            if (it.tag == "FIXME" || it.tag == "BUG") col = palette::crimsonVec();
            else if (it.tag == "HACK" || it.tag == "XXX") col = palette::goldVec();
            else if (it.tag == "NOTE") col = palette::emeraldVec();

            ImGui::PushStyleColor(ImGuiCol_Text, col);
            const std::string lbl = "[" + it.tag + "] " + it.relPath + ":" +
                                    std::to_string(it.line) + "  " + it.text + "##td_" + std::to_string(i);
            if (ImGui::Selectable(lbl.c_str())) {
                openFileAtLocation(it.file, it.line, 1);
                showTodosModal_ = false;
            }
            ImGui::PopStyleColor();
        }
        if (todoItems_.empty()) ImGui::TextDisabled("Click 'Scan Workspace' to find TODO/FIXME/BUG/HACK comments.");
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderThemesModal() {
    if (!showThemesModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(640.0f, 470.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Theme & Accent Studio (zd.ui.themes)", &showThemesModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kAmethyst);

    ImGui::TextDisabled("Presets (click to preview live & persist via WAL):");
    for (const auto& p : themeStudio_.presets()) {
        const bool isActive = (themeStudio_.active().id == p.id);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(p.accent[0], p.accent[1], p.accent[2], isActive ? 0.95f : 0.45f));
        if (ImGui::Button((p.name + "##th_" + p.id).c_str())) {
            std::string err;
            if (themeStudio_.applyPreset(p.id, opCoordinator_, pulse_, &err)) {
                applyThemeToImGui(themeStudio_.active());
                customThemeDraft_ = themeStudio_.active();
                customThemeDraftInit_ = true;
                themeStudio_.saveToFile(workspaceRoot_ / ".zerodeaths" / "theme.json",
                                        preservation_, opCoordinator_, pulse_, &err);
                pushToast("Applied theme: " + p.name, ToastKind::Success);
            }
        }
        ImGui::PopStyleColor();
    }

    ImGui::Separator();
    if (!customThemeDraftInit_) {
        customThemeDraft_ = themeStudio_.active();
        customThemeDraftInit_ = true;
    }
    ImGui::TextColored(palette::ivoryVec(), "Customize Active Palette");
    ImGui::ColorEdit4("Accent", customThemeDraft_.accent.data());
    ImGui::ColorEdit4("Accent Hover", customThemeDraft_.accentHover.data());
    ImGui::ColorEdit4("Panel BG", customThemeDraft_.bgPanel.data());
    ImGui::ColorEdit4("Child BG", customThemeDraft_.bgChild.data());
    ImGui::ColorEdit4("Text", customThemeDraft_.text.data());
    ImGui::SliderFloat("Frame Rounding", &customThemeDraft_.frameRounding, 0.0f, 10.0f);
    if (ImGui::Button("Apply Custom Theme")) {
        customThemeDraft_.id = "custom";
        customThemeDraft_.name = "Custom Theme";
        std::string err;
        if (themeStudio_.setCustom(customThemeDraft_, opCoordinator_, pulse_, &err)) {
            applyThemeToImGui(themeStudio_.active());
            themeStudio_.saveToFile(workspaceRoot_ / ".zerodeaths" / "theme.json",
                                    preservation_, opCoordinator_, pulse_, &err);
            pushToast("Saved custom theme", ToastKind::Success);
        }
    }
    wrapBeforeButton("Reset Default");
    if (ImGui::Button("Reset Default")) {
        std::string err;
        if (themeStudio_.applyPreset("skull_obsidian", opCoordinator_, pulse_, &err)) {
            applyThemeToImGui(themeStudio_.active());
            customThemeDraft_ = themeStudio_.active();
            themeStudio_.saveToFile(workspaceRoot_ / ".zerodeaths" / "theme.json",
                                    preservation_, opCoordinator_, pulse_, &err);
        }
    }
    ImGui::End();
}

void IdeShell::renderKeybindsModal() {
    if (!showKeybindsModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(820.0f, vp->Size.x - 64.0f), std::min(560.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f),
                            ImGuiCond_Appearing);
    if (!ImGui::Begin("Keyboard Shortcuts & Remapper (zd.ui.keybinds)", &showKeybindsModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kIceBlue);

    const auto conflicts = keybindManager_.detectConflicts();
    std::vector<std::string> conflictCmdIds;
    for (const auto& c : conflicts) {
        for (const auto& cid : c.commandIds) conflictCmdIds.push_back(cid);
    }
    auto isConflicted = [&](const std::string& cid) {
        return std::find(conflictCmdIds.begin(), conflictCmdIds.end(), cid) != conflictCmdIds.end();
    };

    if (!conflicts.empty()) {
        ImGui::TextColored(palette::crimsonVec(), "CONFLICTS DETECTED (%zu): duplicate shortcut chords",
                           conflicts.size());
    } else {
        ImGui::TextColored(palette::emeraldVec(), "No duplicate conflicts (%zu bindings)",
                           keybindManager_.all().size());
    }
    wrapBeforeButton("Copy Markdown");
    if (ImGui::SmallButton("Copy Markdown")) {
        ImGui::SetClipboardText(keybindManager_.exportMarkdown().c_str());
        pushToast("Copied keyboard shortcuts Markdown", ToastKind::Success);
    }
    wrapBeforeButton("Reset Defaults");
    if (ImGui::SmallButton("Reset Defaults")) {
        keybindManager_.resetDefaults(opCoordinator_, pulse_);
        std::string err;
        keybindManager_.saveToFile(workspaceRoot_ / ".zerodeaths" / "keybinds.json",
                                   preservation_, opCoordinator_, pulse_, &err);
        editingKeybindId_.clear();
        pushToast("Reset keybinds to defaults", ToastKind::Info);
    }

    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##zd_kb_filter", "Search shortcuts by action, command id, category, or chord...",
                             keybindFilterBuf_, sizeof(keybindFilterBuf_));

    static const char* kKbCats[] = {"All", "General", "View", "Build", "Debug", "C++", "VCS", "Extensions"};
    for (int i = 0; i < 8; ++i) {
        if (i > 0) wrapBeforeButton(kKbCats[i]);
        const bool active = (keybindCatIdx_ == i);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.45f, 0.72f, 0.90f));
        const std::string bid = std::string(kKbCats[i]) + "##kbcat_" + std::to_string(i);
        if (ImGui::SmallButton(bid.c_str())) keybindCatIdx_ = i;
        if (active) ImGui::PopStyleColor();
    }
    ImGui::Separator();

    std::string qLow = keybindFilterBuf_;
    std::transform(qLow.begin(), qLow.end(), qLow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const std::string wantCat = (keybindCatIdx_ > 0 && keybindCatIdx_ < 8) ? kKbCats[keybindCatIdx_] : "";

    if (beginHiddenScroll("##zd_kb_list", ImVec2(0, 0), true)) {
        if (ImGui::BeginTable("##zd_kb_tbl", 4,
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                  ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupColumn("Category", ImGuiTableColumnFlags_WidthFixed, 92.0f);
            ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("Shortcut", ImGuiTableColumnFlags_WidthFixed, 175.0f);
            ImGui::TableSetupColumn("Edit", ImGuiTableColumnFlags_WidthFixed, 118.0f);
            ImGui::TableHeadersRow();

            for (const auto& b : keybindManager_.all()) {
                if (!wantCat.empty() && b.category != wantCat) continue;
                if (!qLow.empty()) {
                    std::string hay = b.label + " " + b.commandId + " " + b.category + " " + b.chord;
                    std::transform(hay.begin(), hay.end(), hay.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (hay.find(qLow) == std::string::npos) continue;
                }

                ImGui::TableNextRow();
                const bool bad = isConflicted(b.commandId);
                if (bad) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(140, 32, 42, 95));
                }

                ImGui::TableSetColumnIndex(0);
                ImGui::TextDisabled("%s", b.category.c_str());

                ImGui::TableSetColumnIndex(1);
                if (bad) ImGui::TextColored(palette::crimsonVec(), "%s", b.label.c_str());
                else ImGui::TextUnformatted(b.label.c_str());
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Command ID: %s", b.commandId.c_str());
                }

                ImGui::TableSetColumnIndex(2);
                if (editingKeybindId_ == b.commandId) {
                    ImGui::SetNextItemWidth(160.0f);
                    ImGui::InputText(("##kbe_" + b.commandId).c_str(), keybindEditBuf_, sizeof(keybindEditBuf_));
                } else {
                    renderKeycapChip(b.chord.empty() ? "(unbound)" : b.chord.c_str(), true);
                }

                ImGui::TableSetColumnIndex(3);
                if (editingKeybindId_ == b.commandId) {
                    if (ImGui::SmallButton(("Save##kbs_" + b.commandId).c_str())) {
                        std::string err;
                        if (keybindManager_.setChord(b.commandId, keybindEditBuf_, opCoordinator_, pulse_, &err)) {
                            keybindManager_.saveToFile(workspaceRoot_ / ".zerodeaths" / "keybinds.json",
                                                       preservation_, opCoordinator_, pulse_, &err);
                        }
                        editingKeybindId_.clear();
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton(("X##kbx_" + b.commandId).c_str())) {
                        editingKeybindId_.clear();
                    }
                } else {
                    if (ImGui::SmallButton(("Edit##kbt_" + b.commandId).c_str())) {
                        editingKeybindId_ = b.commandId;
                        std::snprintf(keybindEditBuf_, sizeof(keybindEditBuf_), "%s", b.chord.c_str());
                    }
                    if (!b.chord.empty()) {
                        ImGui::SameLine();
                        if (ImGui::SmallButton(("Clr##kbc_" + b.commandId).c_str())) {
                            std::string err;
                            if (keybindManager_.setChord(b.commandId, "", opCoordinator_, pulse_, &err)) {
                                keybindManager_.saveToFile(workspaceRoot_ / ".zerodeaths" / "keybinds.json",
                                                           preservation_, opCoordinator_, pulse_, &err);
                            }
                        }
                    }
                }
            }
            ImGui::EndTable();
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderDocsBrowserModal() {
    if (!showDocsBrowserModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(860.0f, vp->Size.x - 64.0f), std::min(580.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f),
                            ImGuiCond_Appearing);
    if (!ImGui::Begin("Documentation Browser (zd.docs.browser)  [F1]", &showDocsBrowserModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCyan);

    ImGui::SetNextItemWidth(-190.0f);
    ImGui::InputTextWithHint("##zd_docs_filter", "Search C++20 STL, Concurrency, CMake, VCS, IDE, TUI, or workspace docs...",
                             docsFilterBuf_, sizeof(docsFilterBuf_));
    ImGui::SameLine();
    if (ImGui::SmallButton("Reindex Workspace Docs")) {
        docsBrowser_.indexWorkspaceDocs(workspaceRoot_, opCoordinator_, &pulse_);
        pushToast("Reindexed workspace docs", ToastKind::Info);
    }

    static const char* kDocCats[] = {"All", "STL", "Concurrency", "CMake", "VCS", "IDE", "TUI", "Docs"};
    for (int i = 0; i < 8; ++i) {
        if (i > 0) wrapBeforeButton(kDocCats[i]);
        const bool active = (docsCatIdx_ == i);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.62f, 0.90f));
        const std::string bid = std::string(kDocCats[i]) + "##doccat_" + std::to_string(i);
        if (ImGui::SmallButton(bid.c_str())) docsCatIdx_ = i;
        if (active) ImGui::PopStyleColor();
    }
    ImGui::Separator();

    const std::string wantCat = (docsCatIdx_ > 0 && docsCatIdx_ < 8) ? kDocCats[docsCatIdx_] : "";
    const auto matches = docsBrowser_.search(docsFilterBuf_, wantCat);

    const zd::extensions::DocEntry* selected = nullptr;
    for (const auto& e : matches) {
        if (e.id == selectedDocId_) { selected = &e; break; }
    }
    if (!selected && !matches.empty()) {
        selected = &matches[0];
        selectedDocId_ = selected->id;
    }

    if (ImGui::BeginTable("##zd_docs_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Topics", ImGuiTableColumnFlags_WidthFixed, 270.0f);
        ImGui::TableSetupColumn("Reference", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        if (beginHiddenScroll("##zd_docs_topics", ImVec2(0, 0), false)) {
            if (matches.empty()) {
                ImGui::TextDisabled("No matching docs.");
            }
            for (const auto& e : matches) {
                const bool sel = (selected && selected->id == e.id);
                const std::string label = "[" + e.category + "] " + e.title + "##doc_" + e.id;
                if (ImGui::Selectable(label.c_str(), sel)) {
                    selectedDocId_ = e.id;
                    selected = &e;
                }
            }
        }
        endHiddenScroll();

        ImGui::TableSetColumnIndex(1);
        if (beginHiddenScroll("##zd_docs_body", ImVec2(0, 0), false)) {
            if (!selected) {
                ImGui::TextDisabled("Select a topic from the left list.");
            } else {
                ImGui::TextColored(palette::ivoryVec(), "%s", selected->title.c_str());
                ImGui::TextColored(palette::cyanVec(), "Category: %s", selected->category.c_str());
                if (!selected->summary.empty()) {
                    ImGui::Spacing();
                    ImGui::TextWrapped("%s", selected->summary.c_str());
                }
                ImGui::Separator();
                ImGui::TextWrapped("%s", selected->body.c_str());
                if (!selected->example.empty()) {
                    ImGui::Spacing();
                    ImGui::TextColored(palette::ashVec(), "Example");
                    if (ImGui::SmallButton("Copy Example")) {
                        ImGui::SetClipboardText(selected->example.c_str());
                        pushToast("Copied example snippet", ToastKind::Success);
                    }
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055f, 0.065f, 0.090f, 1.0f));
                    if (ImGui::BeginChild("##zd_doc_ex", ImVec2(-1, 130.0f), true)) {
                        ImGui::TextUnformatted(selected->example.c_str());
                    }
                    ImGui::EndChild();
                    ImGui::PopStyleColor();
                }
                if (!selected->sourceFile.empty()) {
                    ImGui::Spacing();
                    if (ImGui::Button("Open File in Editor")) {
                        openFileAtLocation(selected->sourceFile, 1, 1);
                        showDocsBrowserModal_ = false;
                    }
                    ImGui::SameLine();
                    ImGui::TextDisabled("%s", selected->sourceFile.c_str());
                }
            }
        }
        endHiddenScroll();

        ImGui::EndTable();
    }
    ImGui::End();
}

void IdeShell::openUrlInBrowser(const std::string& url) {
    if (url.empty()) return;
#ifdef _WIN32
    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    (void)url;
#endif
}

void IdeShell::startAsyncActionsRefresh() {
    if (pendingActionRuns_.has_value() || cachedGhExe_.empty() || workspaceRoot_.empty()) return;
    const auto root = workspaceRoot_;
    const std::string gh = cachedGhExe_;
    pendingActionRuns_ = std::async(std::launch::async, [this, root, gh]() {
        return actionsStudio_.fetchRuns(root, gh, opCoordinator_, &pulse_, 25);
    });
}

void IdeShell::startAsyncActionsJobs(std::int64_t runId) {
    if (pendingActionJobs_.has_value() || cachedGhExe_.empty() || workspaceRoot_.empty() || runId <= 0) return;
    const auto root = workspaceRoot_;
    const std::string gh = cachedGhExe_;
    pendingActionJobs_ = std::async(std::launch::async, [this, root, gh, runId]() {
        return actionsStudio_.fetchRunJobs(root, gh, runId, opCoordinator_, &pulse_);
    });
}

void IdeShell::startAsyncActionsCancel(std::int64_t runId) {
    if (pendingActionOp_.has_value() || cachedGhExe_.empty() || workspaceRoot_.empty() || runId <= 0) return;
    const auto root = workspaceRoot_;
    const std::string gh = cachedGhExe_;
    pendingActionOp_ = std::async(std::launch::async, [this, root, gh, runId]() {
        return actionsStudio_.cancelRun(root, gh, runId, opCoordinator_, &pulse_);
    });
}

void IdeShell::startAsyncActionsRerun(std::int64_t runId, bool failedOnly) {
    if (pendingActionOp_.has_value() || cachedGhExe_.empty() || workspaceRoot_.empty() || runId <= 0) return;
    const auto root = workspaceRoot_;
    const std::string gh = cachedGhExe_;
    pendingActionOp_ = std::async(std::launch::async, [this, root, gh, runId, failedOnly]() {
        return actionsStudio_.rerunRun(root, gh, runId, failedOnly, opCoordinator_, &pulse_);
    });
}

void IdeShell::startAsyncGhInstall() {
    if (pendingActionOp_.has_value()) return;
    const zd::toolchains::ToolchainInventory invCopy = toolchainInv_;
    pendingActionOp_ = std::async(std::launch::async, [this, invCopy]() {
        return actionsStudio_.installGhSilent(invCopy, opCoordinator_, &pulse_);
    });
    pushToast("Installing GitHub CLI (gh) silently in background...", ToastKind::Info);
}

void IdeShell::renderGhInstallPromptModal() {
    if (!showGhInstallPrompt_) return;
    drawModalBackdrop(0.55f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(480.0f, vp->Size.x - 48.0f), 215.0f);
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f),
                            ImGuiCond_Appearing);
    if (!ImGui::Begin("Install GitHub CLI (gh)", &showGhInstallPrompt_,
                      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }
    const auto* ghTool = toolchainInv_.findTool("gh");
    const std::string mgr = (ghTool && !ghTool->installManager.empty()) ? ghTool->installManager : "system package manager";
    ImGui::TextColored(palette::ivoryVec(), "GitHub CLI is required for Actions visualization.");
    ImGui::Spacing();
    ImGui::TextWrapped("Zero Deaths' compiler/SDK detection engine found '%s'. Install GitHub CLI (GitHub.cli) silently in the background now?",
                       mgr.c_str());
    if (ghTool && !ghTool->installArgs.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("%s %s", mgr.c_str(), ghTool->installArgs.c_str());
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.52f, 0.30f, 0.95f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.64f, 0.38f, 1.0f));
    if (ImGui::Button("Install Silently")) {
        showGhInstallPrompt_ = false;
        startAsyncGhInstall();
    }
    ImGui::PopStyleColor(2);
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        showGhInstallPrompt_ = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Open cli.github.com")) {
        openUrlInBrowser("https://cli.github.com/");
    }
    ImGui::End();
}

void IdeShell::renderPrStudioModal() {
    if (!showPrStudioModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(900.0f, vp->Size.x - 64.0f), std::min(600.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Pull Requests & Review Studio (zd.vcs.prs)", &showPrStudioModal_)) {
        ImGui::End();
        return;
    }
    if (cachedGhExe_.empty()) {
        ImGui::TextColored(palette::goldVec(), "GitHub CLI (gh) not detected.");
        if (ImGui::Button("Install GitHub CLI...")) showGhInstallPrompt_ = true;
        ImGui::End();
        return;
    }
    static const char* kStates[] = {"open", "closed", "merged", "all"};
    const bool busy = pendingPrList_.has_value();
    if (ImGui::SmallButton(busy ? "Loading..." : "Refresh PRs") && !busy) {
        const auto root = workspaceRoot_;
        const std::string gh = cachedGhExe_;
        const std::string st = kStates[std::clamp(prStateIdx_, 0, 3)];
        pendingPrList_ = std::async(std::launch::async, [this, root, gh, st]() {
            return prStudio_.listPrs(root, gh, st, opCoordinator_, &pulse_, 25);
        });
    }
    for (int i = 0; i < 4; ++i) {
        ImGui::SameLine();
        const bool act = (prStateIdx_ == i);
        if (act) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.45f, 0.72f, 0.90f));
        if (ImGui::SmallButton((std::string(kStates[i]) + "##prs_" + std::to_string(i)).c_str())) {
            prStateIdx_ = i;
            if (!pendingPrList_.has_value()) {
                const auto root = workspaceRoot_;
                const std::string gh = cachedGhExe_;
                const std::string st = kStates[i];
                pendingPrList_ = std::async(std::launch::async, [this, root, gh, st]() {
                    return prStudio_.listPrs(root, gh, st, opCoordinator_, &pulse_, 25);
                });
            }
        }
        if (act) ImGui::PopStyleColor();
    }
    if (!prError_.empty()) ImGui::TextColored(palette::crimsonVec(), "%s", prError_.c_str());
    ImGui::Separator();

    const zd::extensions::PullRequestItem* sel = nullptr;
    if (ImGui::BeginTable("##zd_pr_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Pull Requests", ImGuiTableColumnFlags_WidthFixed, 310.0f);
        ImGui::TableSetupColumn("Details", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (beginHiddenScroll("##zd_pr_list", ImVec2(0, 0), false)) {
            if (prItems_.empty()) ImGui::TextDisabled(busy ? "Loading..." : "No PRs loaded. Click 'Refresh PRs'.");
            for (const auto& p : prItems_) {
                if (p.number == selectedPrNum_) sel = &p;
                const std::string lbl = "#" + std::to_string(p.number) + " " + p.title + "##pr_" + std::to_string(p.number);
                if (ImGui::Selectable(lbl.c_str(), p.number == selectedPrNum_)) {
                    selectedPrNum_ = p.number;
                    sel = &p;
                    prDiffPreview_.clear();
                }
                ImGui::TextDisabled("  %s | %s -> %s | +%d/-%d", p.author.c_str(),
                                    p.headRefName.c_str(), p.baseRefName.c_str(), p.additions, p.deletions);
            }
        }
        endHiddenScroll();
        ImGui::TableSetColumnIndex(1);
        if (beginHiddenScroll("##zd_pr_det", ImVec2(0, 0), false)) {
            if (!sel) {
                ImGui::TextDisabled("Select a pull request.");
            } else {
                ImGui::TextColored(palette::ivoryVec(), "#%d %s", sel->number, sel->title.c_str());
                ImGui::TextDisabled("State: %s | Checks: %d ok / %d fail / %d pending | %d file(s)",
                                    sel->state.c_str(), sel->checksPassed, sel->checksFailed,
                                    sel->checksPending, sel->changedFiles);
                const bool opBusy = pendingPrOp_.has_value();
                if (ImGui::SmallButton("Checkout") && !opBusy) {
                    const auto root = workspaceRoot_;
                    const std::string gh = cachedGhExe_;
                    const int num = sel->number;
                    pendingPrOp_ = std::async(std::launch::async, [this, root, gh, num]() {
                        return prStudio_.checkoutPr(root, gh, num, opCoordinator_, &pulse_);
                    });
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Load Diff") && !opBusy) {
                    const auto root = workspaceRoot_;
                    const std::string gh = cachedGhExe_;
                    const int num = sel->number;
                    pendingPrOp_ = std::async(std::launch::async, [this, root, gh, num]() {
                        return prStudio_.fetchPrDiff(root, gh, num, opCoordinator_);
                    });
                }
                ImGui::SameLine();
                if (sel->state == "OPEN" && ImGui::SmallButton("Squash Merge") && !opBusy) {
                    const auto root = workspaceRoot_;
                    const std::string gh = cachedGhExe_;
                    const int num = sel->number;
                    pendingPrOp_ = std::async(std::launch::async, [this, root, gh, num]() {
                        return prStudio_.mergePr(root, gh, num, "squash", opCoordinator_, &pulse_);
                    });
                }
                ImGui::SameLine();
                if (!sel->url.empty() && ImGui::SmallButton("Web")) openUrlInBrowser(sel->url);
                ImGui::Separator();
                if (!sel->body.empty()) ImGui::TextWrapped("%s", sel->body.c_str());
                ImGui::Spacing();
                ImGui::SetNextItemWidth(-90.0f);
                ImGui::InputTextWithHint("##pr_cmt", "Add review comment...", prCommentBuf_, sizeof(prCommentBuf_));
                ImGui::SameLine();
                if (ImGui::SmallButton("Comment") && !opBusy && prCommentBuf_[0] != '\0') {
                    const auto root = workspaceRoot_;
                    const std::string gh = cachedGhExe_;
                    const int num = sel->number;
                    const std::string txt = prCommentBuf_;
                    prCommentBuf_[0] = '\0';
                    pendingPrOp_ = std::async(std::launch::async, [this, root, gh, num, txt]() {
                        return prStudio_.commentPr(root, gh, num, txt, opCoordinator_, &pulse_);
                    });
                }
                if (!prDiffPreview_.empty()) {
                    ImGui::Separator();
                    ImGui::TextColored(palette::cyanVec(), "Diff Preview");
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Open in Diff Canvas")) {
                        auto docs = zd::diff::DiffEngine::parseUnifiedDiffText(prDiffPreview_);
                        if (!docs.empty()) {
                            openMultiDiffOnCanvas("PR #" + std::to_string(sel->number) + " Review",
                                                  std::move(docs), true);
                            showPrStudioModal_ = false;
                        }
                    }
                    ImGui::TextUnformatted(prDiffPreview_.c_str());
                }
            }
        }
        endHiddenScroll();
        ImGui::EndTable();
    }
    ImGui::End();
}

void IdeShell::renderIssuesModal() {
    if (!showIssuesModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(900.0f, vp->Size.x - 64.0f), std::min(600.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("GitHub Issues & Triage Tracker (zd.vcs.issues)", &showIssuesModal_)) {
        ImGui::End();
        return;
    }
    if (cachedGhExe_.empty()) {
        ImGui::TextColored(palette::goldVec(), "GitHub CLI (gh) not detected.");
        if (ImGui::Button("Install GitHub CLI...")) showGhInstallPrompt_ = true;
        ImGui::End();
        return;
    }
    static const char* kSt[] = {"open", "closed", "all"};
    const bool busy = pendingIssueList_.has_value();
    if (ImGui::SmallButton(busy ? "Loading..." : "Refresh Issues") && !busy) {
        const auto root = workspaceRoot_;
        const std::string gh = cachedGhExe_;
        const std::string st = kSt[std::clamp(issueStateIdx_, 0, 2)];
        const std::string lbl = issueLabelFilterBuf_;
        pendingIssueList_ = std::async(std::launch::async, [this, root, gh, st, lbl]() {
            return issuesTracker_.listIssues(root, gh, st, lbl, opCoordinator_, &pulse_, 30);
        });
    }
    for (int i = 0; i < 3; ++i) {
        ImGui::SameLine();
        if (ImGui::SmallButton((std::string(kSt[i]) + "##iss_" + std::to_string(i)).c_str())) issueStateIdx_ = i;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140.0f);
    ImGui::InputTextWithHint("##iss_lbl", "Label filter...", issueLabelFilterBuf_, sizeof(issueLabelFilterBuf_));
    if (!issueError_.empty()) ImGui::TextColored(palette::crimsonVec(), "%s", issueError_.c_str());

    if (ImGui::CollapsingHeader("Create New Issue")) {
        ImGui::InputTextWithHint("##in_title", "Title", issueNewTitleBuf_, sizeof(issueNewTitleBuf_));
        ImGui::InputTextWithHint("##in_lbl", "Label (optional)", issueNewLabelBuf_, sizeof(issueNewLabelBuf_));
        ImGui::InputTextMultiline("##in_body", issueNewBodyBuf_, sizeof(issueNewBodyBuf_), ImVec2(-1, 64));
        if (ImGui::Button("Submit Issue") && !pendingIssueOp_.has_value() && issueNewTitleBuf_[0] != '\0') {
            const auto root = workspaceRoot_;
            const std::string gh = cachedGhExe_;
            const std::string t = issueNewTitleBuf_, b = issueNewBodyBuf_, l = issueNewLabelBuf_;
            issueNewTitleBuf_[0] = issueNewBodyBuf_[0] = issueNewLabelBuf_[0] = '\0';
            pendingIssueOp_ = std::async(std::launch::async, [this, root, gh, t, b, l]() {
                return issuesTracker_.createIssue(root, gh, t, b, l, opCoordinator_, &pulse_);
            });
        }
    }
    ImGui::Separator();

    const zd::extensions::GitHubIssue* sel = nullptr;
    if (ImGui::BeginTable("##zd_iss_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Issues", ImGuiTableColumnFlags_WidthFixed, 300.0f);
        ImGui::TableSetupColumn("Detail", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (beginHiddenScroll("##zd_iss_list", ImVec2(0, 0), false)) {
            if (issueItems_.empty()) ImGui::TextDisabled(busy ? "Loading..." : "Click 'Refresh Issues'.");
            for (const auto& it : issueItems_) {
                if (it.number == selectedIssueNum_) sel = &it;
                const std::string lbl = "#" + std::to_string(it.number) + " " + it.title + "##is_" + std::to_string(it.number);
                if (ImGui::Selectable(lbl.c_str(), it.number == selectedIssueNum_)) {
                    selectedIssueNum_ = it.number;
                    sel = &it;
                }
            }
        }
        endHiddenScroll();
        ImGui::TableSetColumnIndex(1);
        if (beginHiddenScroll("##zd_iss_det", ImVec2(0, 0), false)) {
            if (!sel) ImGui::TextDisabled("Select an issue.");
            else {
                ImGui::TextColored(palette::ivoryVec(), "#%d %s", sel->number, sel->title.c_str());
                ImGui::TextDisabled("%s | %s | %d comments", sel->state.c_str(), sel->author.c_str(), sel->commentCount);
                const bool opBusy = pendingIssueOp_.has_value();
                const bool isOpen = (sel->state == "OPEN");
                if (ImGui::SmallButton(isOpen ? "Close Issue" : "Reopen Issue") && !opBusy) {
                    const auto root = workspaceRoot_;
                    const std::string gh = cachedGhExe_;
                    const int num = sel->number;
                    pendingIssueOp_ = std::async(std::launch::async, [this, root, gh, num, isOpen]() {
                        return issuesTracker_.setIssueState(root, gh, num, !isOpen, opCoordinator_, &pulse_);
                    });
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Copy Branch Name")) {
                    const std::string br = zd::extensions::IssuesTracker::suggestBranchName(sel->number, sel->title);
                    ImGui::SetClipboardText(br.c_str());
                    pushToast("Copied branch: " + br, ToastKind::Success);
                }
                ImGui::SameLine();
                if (!sel->url.empty() && ImGui::SmallButton("Web")) openUrlInBrowser(sel->url);
                ImGui::Separator();
                if (!sel->body.empty()) ImGui::TextWrapped("%s", sel->body.c_str());
                ImGui::Spacing();
                ImGui::SetNextItemWidth(-90.0f);
                ImGui::InputTextWithHint("##is_cmt", "Add comment...", issueCommentBuf_, sizeof(issueCommentBuf_));
                ImGui::SameLine();
                if (ImGui::SmallButton("Post") && !opBusy && issueCommentBuf_[0] != '\0') {
                    const auto root = workspaceRoot_;
                    const std::string gh = cachedGhExe_;
                    const int num = sel->number;
                    const std::string txt = issueCommentBuf_;
                    issueCommentBuf_[0] = '\0';
                    pendingIssueOp_ = std::async(std::launch::async, [this, root, gh, num, txt]() {
                        return issuesTracker_.commentIssue(root, gh, num, txt, opCoordinator_, &pulse_);
                    });
                }
            }
        }
        endHiddenScroll();
        ImGui::EndTable();
    }
    ImGui::End();
}

void IdeShell::renderSymbolInspectorModal() {
    if (!showSymbolInspectorModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(840.0f, vp->Size.x - 64.0f), std::min(560.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Binary PE/ELF & Symbol Inspector (zd.debug.symbols)", &showSymbolInspectorModal_)) {
        ImGui::End();
        return;
    }
    ImGui::SetNextItemWidth(-180.0f);
    ImGui::InputTextWithHint("##sym_path", "Path to .exe / .dll / .lib / ELF binary...", symPathBuf_, sizeof(symPathBuf_));
    ImGui::SameLine();
    if (ImGui::SmallButton("Inspect")) {
        auto nmExe = zd::lsp::findExecutable("llvm-nm", {"C:\\Program Files\\LLVM\\bin"});
        symReport_ = symbolInspector_.inspectFile(symPathBuf_, nmExe ? nmExe->string() : std::string{}, opCoordinator_, &pulse_);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Self Exe")) {
        const auto self = workspaceRoot_ / "build" / "win-x64-release" / "ZeroDeaths.exe";
        std::snprintf(symPathBuf_, sizeof(symPathBuf_), "%s", self.string().c_str());
        auto nmExe = zd::lsp::findExecutable("llvm-nm", {"C:\\Program Files\\LLVM\\bin"});
        symReport_ = symbolInspector_.inspectFile(self, nmExe ? nmExe->string() : std::string{}, opCoordinator_, &pulse_);
    }
    ImGui::Separator();
    if (!symReport_.error.empty()) ImGui::TextColored(palette::crimsonVec(), "%s", symReport_.error.c_str());
    if (symReport_.ok) {
        ImGui::TextColored(palette::emeraldVec(), "%s  |  %s  |  %s  |  %s  |  Entry RVA: 0x%llX",
                           symReport_.format.c_str(), symReport_.architecture.c_str(),
                           symReport_.subsystem.c_str(),
                           zd::extensions::WorkspaceHud::formatBytes(symReport_.fileSize).c_str(),
                           static_cast<unsigned long long>(symReport_.entryPointRva));
        if (ImGui::BeginTabBar("##sym_tabs")) {
            if (ImGui::BeginTabItem(("Sections (" + std::to_string(symReport_.sections.size()) + ")").c_str())) {
                if (ImGui::BeginTable("##sec_tbl", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
                    ImGui::TableSetupColumn("Name"); ImGui::TableSetupColumn("VA"); ImGui::TableSetupColumn("Raw Size"); ImGui::TableSetupColumn("Flags");
                    ImGui::TableHeadersRow();
                    for (const auto& s : symReport_.sections) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(s.name.c_str());
                        ImGui::TableSetColumnIndex(1); ImGui::Text("0x%llX", static_cast<unsigned long long>(s.virtualAddress));
                        ImGui::TableSetColumnIndex(2); ImGui::Text("%s", zd::extensions::WorkspaceHud::formatBytes(s.rawSize).c_str());
                        ImGui::TableSetColumnIndex(3); ImGui::TextDisabled("%s", s.characteristics.c_str());
                    }
                    ImGui::EndTable();
                }
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(("Imports (" + std::to_string(symReport_.importedDlls.size()) + ")").c_str())) {
                for (const auto& d : symReport_.importedDlls) ImGui::BulletText("%s", d.c_str());
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(("Symbols (" + std::to_string(symReport_.symbols.size()) + ")").c_str())) {
                if (beginHiddenScroll("##sym_list", ImVec2(0, 0), false)) {
                    for (const auto& sy : symReport_.symbols) {
                        ImGui::Text("[%s] 0x%llX  %s", sy.kind.c_str(),
                                    static_cast<unsigned long long>(sy.address), sy.name.c_str());
                    }
                }
                endHiddenScroll();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}

void IdeShell::renderBenchTrackerModal() {
    if (!showBenchTrackerModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(820.0f, vp->Size.x - 64.0f), std::min(560.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Build Time & Benchmark Regression Tracker (zd.cpp.perf_diff)", &showBenchTrackerModal_)) {
        ImGui::End();
        return;
    }
    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputTextWithHint("##bt_name", "Metric / target name...", benchNameBuf_, sizeof(benchNameBuf_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110.0f);
    ImGui::InputDouble("ms##bt_ms", &benchValueMs_, 0.0, 0.0, "%.2f");
    ImGui::SameLine();
    if (ImGui::SmallButton("Record Sample") && benchNameBuf_[0] != '\0') {
        benchTracker_.recordSample(benchNameBuf_, "build", benchValueMs_, &pulse_);
        std::string err;
        benchTracker_.saveToFile(workspaceRoot_ / ".zerodeaths" / "bench_history.json", preservation_, opCoordinator_, pulse_, &err);
    }
    ImGui::SetNextItemWidth(-150.0f);
    ImGui::InputTextWithHint("##bt_json", "Google Benchmark JSON file path...", benchJsonPathBuf_, sizeof(benchJsonPathBuf_));
    ImGui::SameLine();
    if (ImGui::SmallButton("Import JSON")) {
        const std::string text = readFileText(benchJsonPathBuf_);
        const auto cnt = benchTracker_.importGoogleBenchmarkJson(text, &pulse_);
        std::string err;
        benchTracker_.saveToFile(workspaceRoot_ / ".zerodeaths" / "bench_history.json", preservation_, opCoordinator_, pulse_, &err);
        pushToast("Imported " + std::to_string(cnt) + " benchmark sample(s)", cnt > 0 ? ToastKind::Success : ToastKind::Warning);
    }
    ImGui::Separator();
    const auto deltas = benchTracker_.computeDeltas(10.0);
    if (deltas.empty()) {
        ImGui::TextDisabled("No samples yet. Record a build duration or import a Google Benchmark JSON file.");
    } else if (ImGui::BeginTable("##bt_tbl", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("Metric"); ImGui::TableSetupColumn("Baseline"); ImGui::TableSetupColumn("Latest");
        ImGui::TableSetupColumn("Delta"); ImGui::TableSetupColumn("Trend");
        ImGui::TableHeadersRow();
        for (const auto& d : deltas) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(d.name.c_str());
            ImGui::TableSetColumnIndex(1); ImGui::Text("%.2f ms", d.baselineMs);
            ImGui::TableSetColumnIndex(2); ImGui::Text("%.2f ms", d.latestMs);
            ImGui::TableSetColumnIndex(3);
            ImGui::TextColored(d.regressed ? palette::crimsonVec() : (d.deltaPct < -2.0 ? palette::emeraldVec() : palette::ashVec()),
                               "%+.1f%%", d.deltaPct);
            ImGui::TableSetColumnIndex(4);
            std::vector<float> vals;
            for (double v : d.history) vals.push_back(static_cast<float>(v));
            ImGui::PlotLines(("##pl_" + d.name).c_str(), vals.data(), static_cast<int>(vals.size()), 0, nullptr, 0.0f, FLT_MAX, ImVec2(140.0f, 22.0f));
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

void IdeShell::renderRestClientModal() {
    if (!showRestClientModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(900.0f, vp->Size.x - 64.0f), std::min(600.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("HTTP / REST API Client Lab (zd.net.rest)", &showRestClientModal_)) {
        ImGui::End();
        return;
    }
    static const char* kMethods[] = {"GET", "POST", "PUT", "PATCH", "DELETE"};
    ImGui::SetNextItemWidth(92.0f);
    ImGui::Combo("##rm", &restMethodIdx_, kMethods, 5);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-145.0f);
    ImGui::InputTextWithHint("##rurl", "https://api.github.com/repos/...", restUrlBuf_, sizeof(restUrlBuf_));
    ImGui::SameLine();
    const bool busy = pendingRestResp_.has_value();
    if (ImGui::Button(busy ? "Sending..." : "Send") && !busy && restUrlBuf_[0] != '\0') {
        zd::extensions::RestRequestItem req{"", restNameBuf_, kMethods[restMethodIdx_], restUrlBuf_, restHeadersBuf_, restBodyBuf_};
        pendingRestResp_ = std::async(std::launch::async, [this, req]() {
            return restClient_.execute(req, &pulse_, 20);
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Save") && restUrlBuf_[0] != '\0') {
        std::string err;
        zd::extensions::RestRequestItem req{"", restNameBuf_, kMethods[restMethodIdx_], restUrlBuf_, restHeadersBuf_, restBodyBuf_};
        if (restClient_.upsertRequest(req, opCoordinator_, pulse_, &err)) {
            restClient_.saveToFile(workspaceRoot_ / ".zerodeaths" / "rest_collection.json", preservation_, opCoordinator_, pulse_, &err);
        }
    }

    if (ImGui::BeginTable("##rest_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Saved", ImGuiTableColumnFlags_WidthFixed, 210.0f);
        ImGui::TableSetupColumn("Request / Response", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (beginHiddenScroll("##rest_col", ImVec2(0, 0), false)) {
            if (restClient_.collection().empty()) ImGui::TextDisabled("No saved requests.");
            for (const auto& item : restClient_.collection()) {
                if (ImGui::Selectable((item.method + " " + item.name + "##rc_" + item.id).c_str())) {
                    std::snprintf(restNameBuf_, sizeof(restNameBuf_), "%s", item.name.c_str());
                    std::snprintf(restUrlBuf_, sizeof(restUrlBuf_), "%s", item.url.c_str());
                    std::snprintf(restHeadersBuf_, sizeof(restHeadersBuf_), "%s", item.headersText.c_str());
                    std::snprintf(restBodyBuf_, sizeof(restBodyBuf_), "%s", item.body.c_str());
                    for (int i = 0; i < 5; ++i) if (item.method == kMethods[i]) restMethodIdx_ = i;
                }
            }
        }
        endHiddenScroll();
        ImGui::TableSetColumnIndex(1);
        ImGui::InputTextWithHint("##rname", "Request label (optional)", restNameBuf_, sizeof(restNameBuf_));
        ImGui::InputTextMultiline("##rhdr", restHeadersBuf_, sizeof(restHeadersBuf_), ImVec2(-1, 56));
        ImGui::InputTextMultiline("##rbody", restBodyBuf_, sizeof(restBodyBuf_), ImVec2(-1, 78));
        ImGui::Separator();
        if (restLastResp_.statusCode > 0 || !restLastResp_.error.empty()) {
            ImGui::TextColored(restLastResp_.ok ? palette::emeraldVec() : palette::crimsonVec(),
                               "Status: %ld  |  %.1f ms  %s", restLastResp_.statusCode,
                               restLastResp_.elapsedMs, restLastResp_.error.c_str());
            if (beginHiddenScroll("##rest_resp", ImVec2(0, 0), true)) {
                const std::string& body = restLastResp_.prettyBody.empty() ? restLastResp_.body : restLastResp_.prettyBody;
                ImGui::TextUnformatted(body.c_str());
            }
            endHiddenScroll();
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

void IdeShell::renderMinimapModal() {
    if (!showMinimapModal_) return;
    drawModalBackdrop(0.42f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(560.0f, vp->Size.x - 64.0f), std::min(620.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - winSz.x - 32.0f,
                                   vp->Pos.y + 44.0f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Live Code & Diagnostics Minimap (zd.ui.minimap)", &showMinimapModal_)) {
        ImGui::End();
        return;
    }
    std::string activePath;
    if (auto* api = workbench_.activeApi(); api && api->hasPath()) activePath = api->path();
    if (!activePath.empty() && activePath != minimapLastPath_) {
        minimapSnap_ = codeMinimap_.analyzeFileWithLease(activePath, opCoordinator_, &pulse_);
        minimapLastPath_ = activePath;
    }
    if (ImGui::SmallButton("Refresh Active File") && !activePath.empty()) {
        minimapSnap_ = codeMinimap_.analyzeFileWithLease(activePath, opCoordinator_, &pulse_);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%d lines (%d code, %d comment, %d TODO)",
                        minimapSnap_.totalLines, minimapSnap_.codeLines,
                        minimapSnap_.commentLines, minimapSnap_.todoLines);
    ImGui::Separator();

    const std::string activeKey = fastPathKey(activePath);
    if (beginHiddenScroll("##zd_minimap_canvas", ImVec2(0, 0), true)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float w = std::max(180.0f, ImGui::GetContentRegionAvail().x);
        const float lineH = 2.6f;
        const float totalH = std::max(120.0f, static_cast<float>(minimapSnap_.lines.size()) * lineH);
        ImGui::InvisibleButton("##mm_hit", ImVec2(w, totalH));
        if (ImGui::IsItemClicked() && !activePath.empty()) {
            const float relY = ImGui::GetIO().MousePos.y - origin.y;
            const int targetLine = std::clamp(static_cast<int>(relY / lineH) + 1, 1, std::max(1, minimapSnap_.totalLines));
            openFileAtLocation(activePath, targetLine, 1);
        }
        for (std::size_t i = 0; i < minimapSnap_.lines.size(); ++i) {
            const auto& ml = minimapSnap_.lines[i];
            const float y = origin.y + static_cast<float>(i) * lineH;
            if (ml.kind != zd::extensions::MinimapLineKind::Empty) {
                ImU32 col = IM_COL32(130, 148, 178, 190);
                if (ml.kind == zd::extensions::MinimapLineKind::Comment) col = IM_COL32(88, 128, 102, 180);
                else if (ml.kind == zd::extensions::MinimapLineKind::Preprocessor) col = IM_COL32(175, 130, 225, 210);
                else if (ml.kind == zd::extensions::MinimapLineKind::FunctionOrType) col = IM_COL32(105, 185, 250, 240);
                else if (ml.kind == zd::extensions::MinimapLineKind::TodoMarker) col = palette::kGold;
                const float x0 = origin.x + std::min(w * 0.4f, static_cast<float>(ml.indent) * 2.5f);
                const float x1 = std::min(origin.x + w - 16.0f, x0 + std::max(4.0f, static_cast<float>(ml.length) * 1.9f));
                dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + std::max(1.4f, lineH - 0.6f)), col);
            }
            if (hasBreakpointAtLine(activePath, ml.lineNumber) != 0) {
                dl->AddCircleFilled(ImVec2(origin.x + w - 8.0f, y + 1.2f), 2.8f, palette::kCrimsonHot);
            }
        }
        for (const auto& pr : frameProblems_) {
            if (!activeKey.empty() && fastPathKey(pr.file) == activeKey && pr.line > 0) {
                const float y = origin.y + static_cast<float>(pr.line - 1) * lineH;
                dl->AddRectFilled(ImVec2(origin.x + w - 14.0f, y), ImVec2(origin.x + w - 1.0f, y + 3.0f),
                                  pr.severity == "error" ? palette::kCrimsonHot : palette::kGold);
            }
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderGitHeatmapModal() {
    if (!showGitHeatmapModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(880.0f, vp->Size.x - 64.0f), std::min(580.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Repo Churn & Contributor Heatmap (zd.ui.git_heatmap)", &showGitHeatmapModal_)) {
        ImGui::End();
        return;
    }
    const bool busy = pendingHeatmap_.has_value();
    if (ImGui::SmallButton(busy ? "Analyzing..." : "Analyze Repo History") && !busy && !cachedGitExe_.empty()) {
        const auto root = workspaceRoot_;
        const std::string git = cachedGitExe_;
        pendingHeatmap_ = std::async(std::launch::async, [this, root, git]() {
            return gitHeatmap_.analyzeRepo(root, git, opCoordinator_, &pulse_, 250);
        });
    }
    if (!heatmapReport_.error.empty()) ImGui::TextColored(palette::crimsonVec(), "%s", heatmapReport_.error.c_str());
    if (heatmapReport_.ok) {
        ImGui::SameLine();
        ImGui::TextDisabled("Total commits analyzed: %d  |  Max/day: %d",
                            heatmapReport_.totalCommits, heatmapReport_.maxDailyCommits);
        ImGui::Spacing();
        ImGui::TextColored(palette::ivoryVec(), "12-Week Commit Activity Heatmap");
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 cp = ImGui::GetCursorScreenPos();
        const float cell = 14.0f, gap = 3.0f;
        for (int wk = 0; wk < 12; ++wk) {
            for (int day = 0; day < 7; ++day) {
                const int idx = wk * 7 + day;
                const int cnt = heatmapReport_.dailyCommits[idx];
                const float intensity = (heatmapReport_.maxDailyCommits > 0)
                    ? static_cast<float>(cnt) / static_cast<float>(heatmapReport_.maxDailyCommits) : 0.0f;
                const ImU32 col = (cnt == 0) ? IM_COL32(28, 34, 46, 255)
                                : (intensity < 0.35f) ? IM_COL32(95, 28, 38, 255)
                                : (intensity < 0.70f) ? IM_COL32(170, 42, 56, 255)
                                                      : IM_COL32(240, 78, 96, 255);
                const ImVec2 a(cp.x + wk * (cell + gap), cp.y + day * (cell + gap));
                dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), col, 2.0f);
                if (ImGui::IsMouseHoveringRect(a, ImVec2(a.x + cell, a.y + cell))) {
                    ImGui::SetTooltip("%d day(s) ago: %d commit(s)", 83 - idx, cnt);
                }
            }
        }
        ImGui::Dummy(ImVec2(12 * (cell + gap), 7 * (cell + gap) + 6.0f));
        ImGui::Separator();

        if (ImGui::BeginTable("##hm_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Churn Hotspots", ImGuiTableColumnFlags_WidthStretch, 1.3f);
            ImGui::TableSetupColumn("Contributors", ImGuiTableColumnFlags_WidthStretch, 0.7f);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            for (const auto& f : heatmapReport_.hotspots) {
                ImGui::Text("%3d commits  +%d/-%d  %s", f.commits, f.added, f.deleted, f.path.c_str());
            }
            ImGui::TableSetColumnIndex(1);
            for (const auto& c : heatmapReport_.contributors) {
                ImGui::Text("%s: %d commits (+%d/-%d)", c.author.c_str(), c.commits, c.added, c.deleted);
            }
            ImGui::EndTable();
        }
    }
    ImGui::End();
}

void IdeShell::renderDepMatrixModal() {
    if (!showDepMatrixModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(880.0f, vp->Size.x - 64.0f), std::min(600.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Header / Module Dependency Matrix (zd.ui.dep_matrix)", &showDepMatrixModal_)) {
        ImGui::End();
        return;
    }
    const bool busy = pendingDepMatrix_.has_value();
    if (ImGui::SmallButton(busy ? "Scanning..." : "Scan Workspace Includes") && !busy) {
        std::vector<std::filesystem::path> files;
        for (const auto& cf : workspaceFileCache_) files.push_back(cf.fullPath);
        const auto root = workspaceRoot_;
        pendingDepMatrix_ = std::async(std::launch::async, [this, root, files = std::move(files)]() {
            return depMatrix_.scanWorkspace(root, files, opCoordinator_, &pulse_, 26);
        });
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%zu modules | %d edges | %zu cyclic pair(s)",
                        depMatrixReport_.modules.size(), depMatrixReport_.totalEdges, depMatrixReport_.cyclicPairs.size());
    ImGui::Separator();

    const std::size_t n = depMatrixReport_.modules.size();
    if (n > 0) {
        if (beginHiddenScroll("##dm_scroll", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 op = ImGui::GetCursorScreenPos();
            const float cell = 18.0f;
            const float lblW = 148.0f;
            for (std::size_t r = 0; r < n; ++r) {
                dl->AddText(ImVec2(op.x, op.y + r * cell + 2.0f), palette::kAsh, depMatrixReport_.modules[r].c_str());
                for (std::size_t c = 0; c < n; ++c) {
                    const ImVec2 a(op.x + lblW + c * cell, op.y + r * cell);
                    const bool edge = depMatrixReport_.adjacency[r][c] > 0;
                    const bool cyc = edge && depMatrixReport_.adjacency[c][r] > 0;
                    const ImU32 col = (r == c) ? IM_COL32(45, 52, 68, 255)
                                    : cyc ? palette::kCrimsonHot
                                    : edge ? palette::kIceBlue
                                           : IM_COL32(22, 27, 36, 255);
                    dl->AddRectFilled(a, ImVec2(a.x + cell - 2.0f, a.y + cell - 2.0f), col, 2.0f);
                    if (ImGui::IsMouseHoveringRect(a, ImVec2(a.x + cell, a.y + cell))) {
                        if (edge) {
                            ImGui::SetTooltip("%s  ->  %s%s",
                                              depMatrixReport_.modulePaths[r].c_str(),
                                              depMatrixReport_.modulePaths[c].c_str(),
                                              cyc ? "\n(CYCLIC)" : "");
                        } else if (r != c) {
                            ImGui::SetTooltip("%s / %s (no direct include)",
                                              depMatrixReport_.modules[r].c_str(),
                                              depMatrixReport_.modules[c].c_str());
                        }
                    }
                }
            }
            ImGui::Dummy(ImVec2(lblW + n * cell, n * cell + 12.0f));
        }
        endHiddenScroll();
    }
    ImGui::End();
}

void IdeShell::renderLogViewerModal() {
    if (!showLogViewerModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(900.0f, vp->Size.x - 64.0f), std::min(580.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Structured Log & JSONL Stream Viewer (zd.ui.log_viewer)", &showLogViewerModal_)) {
        ImGui::End();
        return;
    }
    ImGui::SetNextItemWidth(-210.0f);
    ImGui::InputTextWithHint("##lv_path", "Path to .log / .jsonl file...", logPathBuf_, sizeof(logPathBuf_));
    ImGui::SameLine();
    if (ImGui::SmallButton("Load File") && logPathBuf_[0] != '\0') {
        logResult_ = logViewer_.loadFile(logPathBuf_, opCoordinator_, &pulse_);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Pulse Journal")) {
        const auto jp = workspaceRoot_ / ".zerodeaths" / "events.jsonl";
        std::snprintf(logPathBuf_, sizeof(logPathBuf_), "%s", jp.string().c_str());
        logResult_ = logViewer_.loadFile(jp, opCoordinator_, &pulse_);
    }
    ImGui::SetNextItemWidth(220.0f);
    ImGui::InputTextWithHint("##lv_flt", "Filter text...", logFilterBuf_, sizeof(logFilterBuf_));
    ImGui::SameLine();
    static const char* kLv[] = {"All", "Info+", "Warn+", "Error+"};
    ImGui::SetNextItemWidth(90.0f);
    ImGui::Combo("Level##lv_lvl", &logMinLevel_, kLv, 4);
    ImGui::SameLine();
    ImGui::TextDisabled("Info:%d  Warn:%d  Error:%d", logResult_.infoCount, logResult_.warnCount, logResult_.errorCount);
    if (!logResult_.error.empty()) ImGui::TextColored(palette::crimsonVec(), "%s", logResult_.error.c_str());
    ImGui::Separator();

    std::string fltLow = logFilterBuf_;
    std::transform(fltLow.begin(), fltLow.end(), fltLow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (ImGui::BeginTable("##lv_tbl", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 44.0f);
        ImGui::TableSetupColumn("Level", ImGuiTableColumnFlags_WidthFixed, 62.0f);
        ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthFixed, 130.0f);
        ImGui::TableSetupColumn("Message", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableHeadersRow();
        for (const auto& r : logResult_.rows) {
            if (logMinLevel_ == 1 && static_cast<int>(r.level) < static_cast<int>(zd::extensions::LogLevel::Info)) continue;
            if (logMinLevel_ == 2 && static_cast<int>(r.level) < static_cast<int>(zd::extensions::LogLevel::Warn)) continue;
            if (logMinLevel_ == 3 && static_cast<int>(r.level) < static_cast<int>(zd::extensions::LogLevel::Error)) continue;
            if (!fltLow.empty()) {
                std::string hay = r.raw;
                std::transform(hay.begin(), hay.end(), hay.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (hay.find(fltLow) == std::string::npos) continue;
            }
            const ImVec4 col = (r.level == zd::extensions::LogLevel::Error || r.level == zd::extensions::LogLevel::Fatal) ? palette::crimsonVec()
                             : (r.level == zd::extensions::LogLevel::Warn) ? palette::goldVec()
                             : (r.level == zd::extensions::LogLevel::Info) ? palette::cyanVec()
                                                                           : palette::ashVec();
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0); ImGui::TextDisabled("%d", r.lineNumber);
            ImGui::TableSetColumnIndex(1); ImGui::TextColored(col, "%s", zd::extensions::LogViewer::levelLabel(r.level));
            ImGui::TableSetColumnIndex(2); ImGui::TextDisabled("%s", r.source.c_str());
            ImGui::TableSetColumnIndex(3); ImGui::TextUnformatted(r.message.c_str());
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

void IdeShell::renderWorkspaceHudModal() {
    if (!showWorkspaceHudModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(860.0f, vp->Size.x - 64.0f), std::min(580.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Workspace Disk, LOC & Process HUD (zd.ui.perf_hud)", &showWorkspaceHudModal_)) {
        ImGui::End();
        return;
    }
    const bool busy = pendingHudScan_.has_value();
    if (ImGui::SmallButton(busy ? "Scanning..." : "Scan Workspace") && !busy) {
        const auto root = workspaceRoot_;
        pendingHudScan_ = std::async(std::launch::async, [this, root]() {
            return workspaceHud_.scanWorkspace(root, opCoordinator_, &pulse_);
        });
    }
    const auto liveMem = zd::extensions::WorkspaceHud::sampleSystemMemory();
    ImGui::SameLine();
    ImGui::TextDisabled("RAM: %u%% used | Process WS: %s | Avail: %s",
                        liveMem.memoryLoadPct,
                        zd::extensions::WorkspaceHud::formatBytes(liveMem.processWorkingSetBytes).c_str(),
                        zd::extensions::WorkspaceHud::formatBytes(liveMem.availPhysBytes).c_str());
    ImGui::ProgressBar(static_cast<float>(liveMem.memoryLoadPct) / 100.0f, ImVec2(-1, 14.0f), "Host Memory Load");
    ImGui::Separator();
    if (hudReport_.ok) {
        ImGui::TextColored(palette::ivoryVec(), "Files: %llu  |  Disk: %s  |  Total LOC: %llu",
                           static_cast<unsigned long long>(hudReport_.totalFiles),
                           zd::extensions::WorkspaceHud::formatBytes(hudReport_.totalBytes).c_str(),
                           static_cast<unsigned long long>(hudReport_.totalLoc));
        if (ImGui::BeginTable("##hud_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("LOC by Language");
            ImGui::TableSetupColumn("Top Dirs & Largest Files");
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            for (const auto& l : hudReport_.languages) {
                ImGui::Text("%s: %llu LOC (%d files, %s)", l.language.c_str(),
                            static_cast<unsigned long long>(l.lines), l.files,
                            zd::extensions::WorkspaceHud::formatBytes(l.bytes).c_str());
            }
            ImGui::TableSetColumnIndex(1);
            ImGui::TextColored(palette::cyanVec(), "Top Directories");
            for (const auto& d : hudReport_.topDirs) {
                ImGui::Text("  %s  (%s)", d.relPath.c_str(), zd::extensions::WorkspaceHud::formatBytes(d.bytes).c_str());
            }
            ImGui::Spacing();
            ImGui::TextColored(palette::goldVec(), "Largest Files");
            for (const auto& f : hudReport_.largestFiles) {
                ImGui::Text("  %s  (%s)", f.relPath.c_str(), zd::extensions::WorkspaceHud::formatBytes(f.bytes).c_str());
            }
            ImGui::EndTable();
        }
    }
    ImGui::End();
}

void IdeShell::startAsyncIncludeScan() {
    if (pendingIncludeScan_.has_value()) return;
    std::vector<std::filesystem::path> files;
    files.reserve(workspaceFileCache_.size());
    for (const auto& cf : workspaceFileCache_) files.push_back(cf.fullPath);
    const auto root = workspaceRoot_;
    pendingIncludeScan_ = std::async(std::launch::async, [this, root, files = std::move(files)]() {
        return includeManager_.analyzeHeaders(root, files, opCoordinator_, &pulse_);
    });
    pushToast("Scanning headers for include guards & cycles...", ToastKind::Info);
}

void IdeShell::startAsyncLicenseScan() {
    if (pendingLicenseScan_.has_value()) return;
    std::vector<std::filesystem::path> files;
    files.reserve(workspaceFileCache_.size());
    for (const auto& cf : workspaceFileCache_) files.push_back(cf.fullPath);
    const auto root = workspaceRoot_;
    pendingLicenseScan_ = std::async(std::launch::async, [this, root, files = std::move(files)]() {
        return licenseChecker_.scanFiles(root, files, opCoordinator_, &pulse_);
    });
    pushToast("Scanning source files for SPDX headers...", ToastKind::Info);
}

void IdeShell::openHexFile(const std::filesystem::path& filePath, std::uint64_t offset) {
    std::snprintf(hexPathBuf_, sizeof(hexPathBuf_), "%s", filePath.string().c_str());
    hexPage_ = hexViewer_.readPage(filePath, offset, 2048, opCoordinator_, &pulse_);
    showHexModal_ = true;
}

void IdeShell::renderIncludesModal() {
    if (!showIncludesModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(720.0f, 460.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Header / Include Guard Manager (zd.cpp.includes)", &showIncludesModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kGold);
    if (ImGui::SmallButton(pendingIncludeScan_.has_value() ? "Scanning..." : "Scan Headers") &&
        !pendingIncludeScan_.has_value()) {
        startAsyncIncludeScan();
    }
    wrapSameLine(200.0f);
    ImGui::TextDisabled("Scanned: %d  |  Missing guards: %d  |  Cycles: %d",
                        includeReport_.headersScanned, includeReport_.missingGuards, includeReport_.cyclesFound);
    ImGui::Separator();

    if (beginHiddenScroll("##zd_inc_list", ImVec2(0, 0), true)) {
        for (std::size_t i = 0; i < includeReport_.findings.size(); ++i) {
            const auto& f = includeReport_.findings[i];
            const bool isCycle = (f.kind == "cycle");
            ImGui::TextColored(isCycle ? palette::crimsonVec() : palette::goldVec(),
                               "[%s] %s", isCycle ? "CYCLE" : "GUARD", f.relPath.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("%s", f.detail.c_str());
            if (ImGui::SmallButton(("Open##inc_o_" + std::to_string(i)).c_str())) {
                openFileAtLocation(f.file, 1, 1);
            }
            if (!isCycle) {
                wrapBeforeButton(("Add #pragma once##inc_f_" + std::to_string(i)).c_str());
                if (ImGui::SmallButton(("Add #pragma once##inc_f_" + std::to_string(i)).c_str())) {
                    std::string err;
                    if (includeManager_.insertPragmaOnceAtomic(f.file, preservation_, opCoordinator_, pulse_, &err)) {
                        pushToast("Added #pragma once to " + f.relPath, ToastKind::Success);
                        startAsyncIncludeScan();
                    } else {
                        pushToast(err, ToastKind::Error);
                    }
                }
            }
            ImGui::Separator();
        }
        if (includeReport_.findings.empty()) {
            ImGui::TextColored(palette::emeraldVec(), "● No missing include guards or circular includes.");
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderEnvProfilesModal() {
    if (!showEnvModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(660.0f, 460.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Environment & Profile Switcher (zd.env.profiles)", &showEnvModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCyan);
    if (const auto* active = envProfiles_.activeProfile()) {
        ImGui::TextColored(palette::emeraldVec(), "Active: %s", active->name.c_str());
    }
    ImGui::Separator();

    if (beginHiddenScroll("##zd_env_list", ImVec2(0, 230.0f), true)) {
        for (const auto& p : envProfiles_.profiles()) {
            const bool isAct = (p.id == envProfiles_.activeId());
            if (isAct) ImGui::PushStyleColor(ImGuiCol_Text, palette::emeraldVec());
            ImGui::Text("%s%s", isAct ? "* " : "  ", p.name.c_str());
            if (isAct) ImGui::PopStyleColor();
            for (const auto& [k, v] : p.vars) {
                ImGui::TextDisabled("    %s = %s", k.c_str(), v.c_str());
            }
            if (!isAct && ImGui::SmallButton(("Activate##env_a_" + p.id).c_str())) {
                std::string err;
                if (envProfiles_.activateProfile(p.id, opCoordinator_, pulse_, true, &err)) {
                    envProfiles_.saveToFile(workspaceRoot_ / ".zerodeaths" / "env_profiles.json",
                                            preservation_, opCoordinator_, pulse_, &err);
                    pushToast("Activated env profile: " + p.name, ToastKind::Success);
                }
            }
            if (!p.builtin) {
                wrapBeforeButton(("Remove##env_r_" + p.id).c_str());
                if (ImGui::SmallButton(("Remove##env_r_" + p.id).c_str())) {
                    std::string err;
                    if (envProfiles_.removeProfile(p.id, opCoordinator_, pulse_, &err)) {
                        envProfiles_.saveToFile(workspaceRoot_ / ".zerodeaths" / "env_profiles.json",
                                                preservation_, opCoordinator_, pulse_, &err);
                    }
                }
            }
            ImGui::Separator();
        }
    }
    endHiddenScroll();

    if (ImGui::CollapsingHeader("Create Custom Environment Profile")) {
        ImGui::InputTextWithHint("Name##evn", "e.g. Vulkan Dev", envNameBuf_, sizeof(envNameBuf_));
        ImGui::InputTextWithHint("Var Key##evk", "e.g. VULKAN_SDK", envVarKeyBuf_, sizeof(envVarKeyBuf_));
        ImGui::InputTextWithHint("Var Value##evv", "e.g. C:/VulkanSDK", envVarValBuf_, sizeof(envVarValBuf_));
        if (ImGui::Button("Save Profile") && envNameBuf_[0] != '\0') {
            zd::extensions::EnvProfile p;
            p.name = envNameBuf_;
            if (envVarKeyBuf_[0] != '\0') p.vars[envVarKeyBuf_] = envVarValBuf_;
            std::string err;
            if (envProfiles_.upsertProfile(p, opCoordinator_, pulse_, &err)) {
                envProfiles_.saveToFile(workspaceRoot_ / ".zerodeaths" / "env_profiles.json",
                                        preservation_, opCoordinator_, pulse_, &err);
                envNameBuf_[0] = '\0';
                envVarKeyBuf_[0] = '\0';
                envVarValBuf_[0] = '\0';
                pushToast("Saved environment profile", ToastKind::Success);
            }
        }
    }
    ImGui::End();
}

void IdeShell::renderLicenseModal() {
    if (!showLicenseModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(720.0f, 460.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("License & SPDX Header Checker (zd.quality.license)", &showLicenseModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kGold);
    if (ImGui::SmallButton(pendingLicenseScan_.has_value() ? "Scanning..." : "Scan SPDX Headers") &&
        !pendingLicenseScan_.has_value()) {
        startAsyncLicenseScan();
    }
    wrapSameLine(200.0f);
    ImGui::TextDisabled("Compliant: %d/%d  |  Missing: %d  |  Non-permissive: %d",
                        licenseReport_.compliant, licenseReport_.filesScanned,
                        licenseReport_.missing, licenseReport_.nonPermissive);
    ImGui::Separator();

    if (beginHiddenScroll("##zd_lic_list", ImVec2(0, 0), true)) {
        for (std::size_t i = 0; i < licenseReport_.findings.size(); ++i) {
            const auto& f = licenseReport_.findings[i];
            const bool bad = (f.status == "non_permissive");
            ImGui::TextColored(bad ? palette::crimsonVec() : palette::goldVec(),
                               "[%s] %s %s", bad ? "REVIEW" : "MISSING", f.relPath.c_str(), f.detectedSpdx.c_str());
            if (ImGui::SmallButton(("Open##lic_o_" + std::to_string(i)).c_str())) {
                openFileAtLocation(f.file, 1, 1);
            }
            if (!bad) {
                wrapBeforeButton(("Add Apache-2.0##lic_f_" + std::to_string(i)).c_str());
                if (ImGui::SmallButton(("Add Apache-2.0##lic_f_" + std::to_string(i)).c_str())) {
                    std::string err;
                    if (licenseChecker_.prependApacheHeaderAtomic(f.file, preservation_, opCoordinator_, pulse_, &err)) {
                        pushToast("Added Apache-2.0 header to " + f.relPath, ToastKind::Success);
                        startAsyncLicenseScan();
                    }
                }
            }
            ImGui::Separator();
        }
        if (licenseReport_.findings.empty()) {
            ImGui::TextColored(palette::emeraldVec(), "● All scanned source files carry permissive SPDX headers.");
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderHexViewerModal() {
    if (!showHexModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(780.0f, 520.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Hex & Binary Inspector (zd.ui.hexview)", &showHexModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCyan);
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##hx_path", "File path to inspect...", hexPathBuf_, sizeof(hexPathBuf_));
    if (ImGui::SmallButton("Load##hx_load") && hexPathBuf_[0] != '\0') {
        openHexFile(hexPathBuf_, 0);
    }
    wrapBeforeButton("Active File##hx_act");
    if (ImGui::SmallButton("Active File##hx_act")) {
        if (auto* api = workbench_.activeApi(); api && api->hasPath()) openHexFile(api->path(), 0);
    }
    if (hexPage_.fileSize > 2048) {
        wrapBeforeButton("Prev 2KB##hx_prev");
        if (ImGui::SmallButton("Prev 2KB##hx_prev")) {
            const std::uint64_t next = (hexPage_.offset >= 2048) ? (hexPage_.offset - 2048) : 0;
            openHexFile(hexPage_.file, next);
        }
        wrapBeforeButton("Next 2KB##hx_next");
        if (ImGui::SmallButton("Next 2KB##hx_next")) {
            const std::uint64_t next = (hexPage_.offset + 2048 < hexPage_.fileSize) ? (hexPage_.offset + 2048) : hexPage_.offset;
            openHexFile(hexPage_.file, next);
        }
    }
    if (!hexPage_.error.empty()) {
        ImGui::TextColored(palette::crimsonVec(), "%s", hexPage_.error.c_str());
    } else if (!hexPage_.file.empty()) {
        ImGui::TextDisabled("Size: %llu B  |  Offset: 0x%llX  |  Showing: %zu B  |  Strings: %zu",
                            static_cast<unsigned long long>(hexPage_.fileSize),
                            static_cast<unsigned long long>(hexPage_.offset),
                            hexPage_.bytes.size(), hexPage_.asciiStrings.size());
    }
    ImGui::Separator();
    ImGui::InputTextMultiline("##hx_dump", const_cast<char*>(hexPage_.formatted.c_str()),
                              hexPage_.formatted.size() + 1, ImVec2(-1, 290.0f),
                              ImGuiInputTextFlags_ReadOnly);
    if (ImGui::CollapsingHeader("Extracted ASCII Strings")) {
        for (const auto& s : hexPage_.asciiStrings) ImGui::TextUnformatted(s.c_str());
    }
    ImGui::End();
}

void IdeShell::renderScratchpadModal() {
    if (!showScratchpadModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(720.0f, 480.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Scratchpad & Quick Notes (zd.ui.scratchpad)", &showScratchpadModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCyan);

    const auto& notes = scratchpad_.all();
    if (activeNoteId_.empty() && !notes.empty()) {
        activeNoteId_ = notes.front().id;
        std::snprintf(noteTitleBuf_, sizeof(noteTitleBuf_), "%s", notes.front().title.c_str());
        std::snprintf(noteBodyBuf_, sizeof(noteBodyBuf_), "%s", notes.front().body.c_str());
    }

    if (ImGui::BeginTable("##zd_sp_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV,
                          ImVec2(0, -1))) {
        ImGui::TableSetupColumn("Notes", ImGuiTableColumnFlags_WidthFixed, 180.0f);
        ImGui::TableSetupColumn("Editor", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextColumn();
        if (ImGui::SmallButton("+ New Note")) {
            activeNoteId_.clear();
            noteTitleBuf_[0] = '\0';
            noteBodyBuf_[0] = '\0';
        }
        ImGui::Separator();
        for (const auto& n : notes) {
            if (ImGui::Selectable((n.title + "##spn_" + n.id).c_str(), n.id == activeNoteId_)) {
                activeNoteId_ = n.id;
                std::snprintf(noteTitleBuf_, sizeof(noteTitleBuf_), "%s", n.title.c_str());
                std::snprintf(noteBodyBuf_, sizeof(noteBodyBuf_), "%s", n.body.c_str());
            }
        }
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##sp_title", "Note title...", noteTitleBuf_, sizeof(noteTitleBuf_));
        ImGui::InputTextMultiline("##sp_body", noteBodyBuf_, sizeof(noteBodyBuf_),
                                  ImVec2(-1, -ImGui::GetFrameHeightWithSpacing() - 6.0f));
        if (ImGui::SmallButton("Save (WAL)")) {
            zd::extensions::ScratchNote note{activeNoteId_, noteTitleBuf_, noteBodyBuf_};
            std::string err;
            if (scratchpad_.upsertNote(note, opCoordinator_, pulse_, &err)) {
                scratchpad_.saveToFile(workspaceRoot_ / ".zerodeaths" / "scratchpad.json",
                                       preservation_, opCoordinator_, pulse_, &err);
                if (activeNoteId_.empty() && !scratchpad_.all().empty()) {
                    activeNoteId_ = scratchpad_.all().back().id;
                }
                pushToast("Saved scratchpad note", ToastKind::Success);
            } else {
                pushToast(err, ToastKind::Error);
            }
        }
        wrapBeforeButton("Copy##sp_cp");
        if (ImGui::SmallButton("Copy##sp_cp")) ImGui::SetClipboardText(noteBodyBuf_);
        if (!activeNoteId_.empty()) {
            wrapBeforeButton("Delete##sp_dl");
            if (ImGui::SmallButton("Delete##sp_dl")) {
                std::string err;
                if (scratchpad_.removeNote(activeNoteId_, opCoordinator_, pulse_, &err)) {
                    scratchpad_.saveToFile(workspaceRoot_ / ".zerodeaths" / "scratchpad.json",
                                           preservation_, opCoordinator_, pulse_, &err);
                    activeNoteId_.clear();
                    noteTitleBuf_[0] = '\0';
                    noteBodyBuf_[0] = '\0';
                }
            }
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

void IdeShell::applyLayoutPreset(const zd::extensions::LayoutPreset& p) {
    sidebarOpen_ = p.sidebarOpen;
    bottomOpen_ = p.bottomOpen;
    sidebarW_ = std::clamp(p.sidebarWidth, kMinSidebarW, kMaxSidebarW);
    bottomH_ = std::clamp(p.bottomHeight, kMinBottomH, kMaxBottomH);
    activeSidebar_ = static_cast<SidebarView>(std::clamp(p.activeSidebar, 0, static_cast<int>(SidebarView::Extensions)));
    activeBottom_ = static_cast<BottomTab>(std::clamp(p.activeBottom, 0, static_cast<int>(BottomTab::Notifications)));
    saveState();
    pushToast("Applied layout: " + p.name, ToastKind::Success);
    zd::events::PulseEvent ev;
    ev.source = "ext.layouts";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = zd::events::EventSeverity::Info;
    ev.code = "LAYOUT_APPLIED";
    ev.title = "Applied layout: " + p.name;
    pulse_.publish(std::move(ev));
}

void IdeShell::startAsyncTimelineLoad() {
    if (pendingTimeline_.has_value()) return;
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath() || cachedGitExe_.empty()) {
        timelineEntries_.clear();
        timelineFile_.clear();
        return;
    }
    const std::filesystem::path fpath = api->path();
    timelineFile_ = fpath.string();
    const auto root = workspaceRoot_;
    const std::string gitExe = cachedGitExe_;
    pendingTimeline_ = std::async(std::launch::async, [this, root, fpath, gitExe]() {
        return fileTimeline_.loadHistory(root, fpath, gitExe, opCoordinator_, &pulse_);
    });
}

void IdeShell::renderBreadcrumbsModal() {
    if (!showBreadcrumbsModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(640.0f, 300.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Breadcrumbs & Symbol Bar (zd.ui.breadcrumbs)", &showBreadcrumbsModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kEmerald);

    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) {
        ImGui::TextDisabled("Open a C/C++ file to inspect its breadcrumb path & active symbol.");
        ImGui::End();
        return;
    }
    int row = 0, col = 0;
    api->getCaret(row, col);
    const std::string fp = api->path();
    if (fp != cppCachePath_ || api->version() != cppCacheVersion_) {
        const std::string src = api->text();
        cppOutlineCache_ = zd::cpp::CppTools::parseOutline(src);
        cppIncludesCache_ = zd::cpp::CppTools::parseIncludes(src);
        cppCachePath_ = fp;
        cppCacheVersion_ = api->version();
    }
    const auto trail = zd::extensions::BreadcrumbsExtension::buildTrail(
        workspaceRoot_, fp, cppOutlineCache_, row + 1);
    for (std::size_t i = 0; i < trail.pathSegments.size(); ++i) {
        if (i > 0) {
            ImGui::SameLine();
            ImGui::TextDisabled(">");
            ImGui::SameLine();
        }
        ImGui::TextColored(palette::ivoryVec(), "%s", trail.pathSegments[i].c_str());
    }
    if (!trail.activeSymbol.empty()) {
        ImGui::Separator();
        ImGui::TextColored(palette::goldVec(), "Enclosing [%s]: %s (line %d)",
                           trail.activeSymbolKind.c_str(), trail.activeSymbol.c_str(), trail.symbolLine);
    }
    ImGui::Separator();
    ImGui::TextDisabled("Symbols (%zu)", cppOutlineCache_.size());
    if (beginHiddenScroll("##zd_bc_syms", ImVec2(0, 0), true)) {
        for (const auto& s : cppOutlineCache_) {
            if (ImGui::Selectable(("[" + s.kind + "] " + s.name + " :" + std::to_string(s.line)).c_str())) {
                openFileAtLocation(fp, s.line, 1);
                showBreadcrumbsModal_ = false;
            }
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderRegexLabModal() {
    if (!showRegexLabModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(720.0f, 500.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Regex & Format Tester Lab (zd.ui.regexlab)", &showRegexLabModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kAmethyst);

    bool changed = false;
    changed |= ImGui::InputTextWithHint("Pattern##rxp", "e.g. (\\w+)\\s*=\\s*(\\d+)", regexPatternBuf_, sizeof(regexPatternBuf_));
    changed |= ImGui::InputTextWithHint("Replace##rxr", "e.g. $1: $2", regexReplaceBuf_, sizeof(regexReplaceBuf_));
    changed |= ImGui::Checkbox("Case Sensitive##rxc", &regexCaseSensitive_);
    changed |= ImGui::InputTextMultiline("Sample Input##rxi", regexInputBuf_, sizeof(regexInputBuf_), ImVec2(-1, 110.0f));
    if (changed) {
        regexResult_ = zd::extensions::RegexLab::evaluate(
            regexPatternBuf_, regexInputBuf_, regexReplaceBuf_, regexCaseSensitive_,
            &opCoordinator_, &pulse_);
    }

    if (!regexResult_.valid) {
        ImGui::TextColored(palette::crimsonVec(), "Regex error: %s", regexResult_.error.c_str());
    } else {
        ImGui::TextColored(palette::emeraldVec(), "Matches: %zu", regexResult_.matches.size());
    }
    if (beginHiddenScroll("##zd_rx_out", ImVec2(0, 120.0f), true)) {
        for (std::size_t i = 0; i < regexResult_.matches.size(); ++i) {
            const auto& m = regexResult_.matches[i];
            ImGui::Text("#%zu @%zu: %s", i + 1, m.offset, m.fullMatch.c_str());
            for (std::size_t gi = 0; gi < m.groups.size(); ++gi) {
                ImGui::SameLine();
                ImGui::TextDisabled("[$%zu=%s]", gi + 1, m.groups[gi].c_str());
            }
        }
    }
    endHiddenScroll();
    ImGui::TextDisabled("Replace Preview:");
    ImGui::InputTextMultiline("##rx_prev", const_cast<char*>(regexResult_.replaced.c_str()),
                              regexResult_.replaced.size() + 1, ImVec2(-1, 88.0f),
                              ImGuiInputTextFlags_ReadOnly);
    ImGui::End();
}

void IdeShell::renderLayoutsModal() {
    if (!showLayoutsModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(560.0f, 420.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Session & Layout Presets (zd.ui.layouts)", &showLayoutsModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kEmerald);

    if (beginHiddenScroll("##zd_ly_list", ImVec2(0, 240.0f), true)) {
        for (const auto& p : layoutPresets_.all()) {
            ImGui::TextColored(palette::ivoryVec(), "%s", p.name.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(side=%s %.0f, bot=%s %.0f)",
                                p.sidebarOpen ? "on" : "off", p.sidebarWidth,
                                p.bottomOpen ? "on" : "off", p.bottomHeight);
            if (ImGui::SmallButton(("Apply##lya_" + p.id).c_str())) {
                applyLayoutPreset(p);
                showLayoutsModal_ = false;
            }
            if (!p.builtin) {
                wrapBeforeButton(("Delete##lyd_" + p.id).c_str());
                if (ImGui::SmallButton(("Delete##lyd_" + p.id).c_str())) {
                    std::string err;
                    if (layoutPresets_.removePreset(p.id, opCoordinator_, pulse_, &err)) {
                        layoutPresets_.saveToFile(workspaceRoot_ / ".zerodeaths" / "layouts.json",
                                                  preservation_, opCoordinator_, pulse_, &err);
                    }
                }
            }
            ImGui::Separator();
        }
    }
    endHiddenScroll();

    ImGui::InputTextWithHint("##ly_name", "Save current layout as...", layoutNameBuf_, sizeof(layoutNameBuf_));
    wrapBeforeButton("Save Current");
    if (ImGui::Button("Save Current") && layoutNameBuf_[0] != '\0') {
        zd::extensions::LayoutPreset lp;
        lp.name = layoutNameBuf_;
        lp.sidebarOpen = sidebarOpen_;
        lp.bottomOpen = bottomOpen_;
        lp.sidebarWidth = sidebarW_;
        lp.bottomHeight = bottomH_;
        lp.activeSidebar = static_cast<int>(activeSidebar_);
        lp.activeBottom = static_cast<int>(activeBottom_);
        std::string err;
        if (layoutPresets_.upsertPreset(lp, opCoordinator_, pulse_, &err)) {
            layoutPresets_.saveToFile(workspaceRoot_ / ".zerodeaths" / "layouts.json",
                                      preservation_, opCoordinator_, pulse_, &err);
            layoutNameBuf_[0] = '\0';
            pushToast("Saved layout preset", ToastKind::Success);
        }
    }
    ImGui::End();
}

void IdeShell::renderTimelineModal() {
    if (!showTimelineModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(720.0f, 440.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Git Blame & File Timeline (zd.ui.timeline)", &showTimelineModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kAmethyst);
    if (ImGui::SmallButton(pendingTimeline_.has_value() ? "Loading..." : "Refresh Active File") &&
        !pendingTimeline_.has_value()) {
        startAsyncTimelineLoad();
    }
    wrapSameLine(180.0f);
    ImGui::TextDisabled("%s", timelineFile_.empty() ? "(no active file)" : std::filesystem::path(timelineFile_).filename().string().c_str());
    ImGui::Separator();

    if (beginHiddenScroll("##zd_tl_list", ImVec2(0, 0), true)) {
        for (const auto& e : timelineEntries_) {
            const std::string lbl = e.commitId + "  [" + e.date + "]  " + e.author + "  —  " + e.summary + "##tl_" + e.commitId;
            if (ImGui::Selectable(lbl.c_str())) {
                openCommitDiff(e.commitId);
                showTimelineModal_ = false;
            }
        }
        if (timelineEntries_.empty() && !pendingTimeline_.has_value()) {
            ImGui::TextDisabled("No commit history found for the active file (or file is untracked).");
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderPackageBridgeModal() {
    if (!showPkgModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(640.0f, 420.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Package Bridge (zd.pkg.deps — vcpkg + Conan)", &showPkgModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kEmerald);
    if (ImGui::SmallButton("Rescan Manifests")) {
        pkgReport_ = packageBridge_.discover(workspaceRoot_, opCoordinator_, &pulse_);
    }
    wrapSameLine(180.0f);
    ImGui::TextDisabled("%s", pkgReport_.summary.c_str());
    ImGui::Separator();

    ImGui::TextColored(palette::ivoryVec(), "Detected Manifests");
    for (const auto& mf : pkgReport_.manifestFiles) ImGui::BulletText("%s", mf.c_str());
    if (pkgReport_.manifestFiles.empty()) ImGui::TextDisabled("No vcpkg.json, conanfile.txt, or conanfile.py at workspace root.");
    ImGui::Separator();
    ImGui::TextColored(palette::ivoryVec(), "Declared Dependencies (%zu)", pkgReport_.dependencies.size());
    if (beginHiddenScroll("##zd_pkg_list", ImVec2(0, 0), true)) {
        for (const auto& d : pkgReport_.dependencies) {
            ImGui::BulletText("[%s] %s %s (%s)", d.manager.c_str(), d.name.c_str(),
                              d.version.c_str(), d.sourceFile.c_str());
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::startAsyncTestDiscovery() {
    if (pendingTestDiscovery_.has_value()) return;
    std::vector<std::filesystem::path> files;
    files.reserve(workspaceFileCache_.size());
    for (const auto& cf : workspaceFileCache_) files.push_back(cf.fullPath);
    const auto root = workspaceRoot_;
    pendingTestDiscovery_ = std::async(std::launch::async, [this, root, files = std::move(files)]() {
        return testAdapters_.discoverWorkspace(root, files, opCoordinator_, &pulse_);
    });
}

void IdeShell::runCompilerExplorer(zd::extensions::CompilerViewMode mode) {
    auto* api = workbench_.activeApi();
    if (!api || !api->hasPath()) {
        pushToast("Open a C/C++ file first", ToastKind::Warning);
        return;
    }
    const auto compiler = zd::lsp::findExecutable("clang++").value_or(
        zd::lsp::findExecutable("g++").value_or(std::filesystem::path{}));
    if (compiler.empty()) {
        pushToast("No clang++/g++ compiler found", ToastKind::Error);
        return;
    }
    auto lease = opCoordinator_.tryAcquire(zd::extensions::CompilerExplorerBridge::kResourceKey,
                                           zd::extensions::CompilerExplorerBridge::kExtensionId,
                                           zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        pushToast("Compiler Explorer is busy", ToastKind::Warning);
        return;
    }
    static const char* kOpts[] = {"-O0", "-O2", "-O3"};
    const char* opt = kOpts[std::clamp(explorerOptIdx_, 0, 2)];
    const std::filesystem::path src(api->path());
    zd::process::SessionLaunchSpec spec;
    spec.label = std::string(zd::extensions::CompilerExplorerBridge::modeLabel(mode)) + " " + src.filename().string();
    spec.kind = zd::process::SessionKind::Tool;
    spec.executable = compiler.string();
    spec.args = zd::extensions::CompilerExplorerBridge::buildArgs(src, mode, opt);
    spec.workingDirectory = workspaceRoot_.empty() ? src.parent_path() : workspaceRoot_;
    lastPreviewTitle_ = spec.label + " [" + opt + "]";
    lastPreviewSid_ = sessions_.start(spec);
    opCoordinator_.release(lease);
    pushToast("Compiling " + lastPreviewTitle_ + "...", ToastKind::Info);
}

void IdeShell::renderTestAdaptersModal() {
    if (!showTestAdaptersModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(720.0f, 440.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Test Framework Adapter (zd.test.adapters)", &showTestAdaptersModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kIceBlue);
    if (ImGui::SmallButton(pendingTestDiscovery_.has_value() ? "Discovering..." : "Rescan Tests") &&
        !pendingTestDiscovery_.has_value()) {
        startAsyncTestDiscovery();
    }
    wrapSameLine(180.0f);
    ImGui::TextDisabled("Discovered: %zu test case(s)", discoveredTests_.size());
    ImGui::Separator();
    if (beginHiddenScroll("##zd_ta_list", ImVec2(0, 0), true)) {
        for (std::size_t i = 0; i < discoveredTests_.size(); ++i) {
            const auto& tc = discoveredTests_[i];
            const std::string lbl = "[" + tc.framework + "] " +
                                    (tc.suite.empty() ? "" : (tc.suite + ".")) + tc.name +
                                    "  (" + tc.relPath + ":" + std::to_string(tc.line) + ")##ta_" + std::to_string(i);
            if (ImGui::Selectable(lbl.c_str())) {
                openFileAtLocation(tc.file, tc.line, 1);
                showTestAdaptersModal_ = false;
            }
        }
        if (discoveredTests_.empty() && !pendingTestDiscovery_.has_value()) {
            ImGui::TextDisabled("No TEST / TEST_CASE / SCENARIO definitions found.");
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderCompilerExplorerModal() {
    if (!showExplorerModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(540.0f, 260.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Macro & Compiler Explorer (zd.cpp.explorer)", &showExplorerModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimsonHot);
    static const char* kOpts[] = {"-O0", "-O2", "-O3"};
    ImGui::Combo("Optimization", &explorerOptIdx_, kOpts, 3);
    ImGui::Spacing();
    if (ImGui::Button("Assembly (-S)")) { runCompilerExplorer(zd::extensions::CompilerViewMode::Assembly); showExplorerModal_ = false; }
    wrapBeforeButton("Preprocessed (-E)");
    if (ImGui::Button("Preprocessed (-E)")) { runCompilerExplorer(zd::extensions::CompilerViewMode::Preprocessed); showExplorerModal_ = false; }
    wrapBeforeButton("LLVM IR (-emit-llvm)");
    if (ImGui::Button("LLVM IR (-emit-llvm)")) { runCompilerExplorer(zd::extensions::CompilerViewMode::LlvmIr); showExplorerModal_ = false; }
    ImGui::Spacing();
    ImGui::TextDisabled("Output opens in the C++ Preview window with one-click Copy.");
    ImGui::End();
}

void IdeShell::renderCrashDumpModal() {
    if (!showCrashDumpModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(680.0f, 440.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Crash Dump & Core Analyzer (zd.debug.crashdump)", &showCrashDumpModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimsonHot);
    ImGui::InputTextWithHint("Dump/Core Path", "path/to/app.dmp or core", crashDumpPathBuf_, sizeof(crashDumpPathBuf_));
    if (ImGui::SmallButton("Inspect Header") && crashDumpPathBuf_[0] != '\0') {
        crashDumpAnalyzer_.inspectFileHeader(crashDumpPathBuf_, crashFormat_, crashSizeBytes_, opCoordinator_, &pulse_);
    }
    wrapBeforeButton("Copy WinDbg Cmd");
    if (ImGui::SmallButton("Copy WinDbg Cmd") && crashDumpPathBuf_[0] != '\0') {
        std::string cmd = "windbgx";
        for (const auto& a : zd::extensions::CrashDumpAnalyzer::buildWinDbgArgs(crashDumpPathBuf_)) cmd += " \"" + a + "\"";
        ImGui::SetClipboardText(cmd.c_str());
        pushToast("Copied WinDbg command", ToastKind::Info);
    }
    wrapBeforeButton("Copy LLDB Cmd");
    if (ImGui::SmallButton("Copy LLDB Cmd") && crashDumpPathBuf_[0] != '\0') {
        std::string cmd = "lldb";
        for (const auto& a : zd::extensions::CrashDumpAnalyzer::buildLldbCoreArgs(crashDumpPathBuf_)) cmd += " \"" + a + "\"";
        ImGui::SetClipboardText(cmd.c_str());
        pushToast("Copied LLDB core command", ToastKind::Info);
    }
    if (!crashFormat_.empty()) {
        ImGui::TextDisabled("Format: %s  |  Size: %llu B", crashFormat_.c_str(),
                            static_cast<unsigned long long>(crashSizeBytes_));
    }
    ImGui::Separator();
    ImGui::InputTextMultiline("##cd_log", crashLogBuf_, sizeof(crashLogBuf_), ImVec2(-1, 130.0f));
    if (ImGui::SmallButton("Extract Faulting Frames")) {
        crashFrames_ = zd::extensions::CrashDumpAnalyzer::parseFrames(crashLogBuf_);
    }
    if (beginHiddenScroll("##zd_cd_frames", ImVec2(0, 0), true)) {
        for (std::size_t i = 0; i < crashFrames_.size(); ++i) {
            const auto& f = crashFrames_[i];
            if (ImGui::Selectable((f.file + ":" + std::to_string(f.line) + "  " + f.raw + "##cdf_" + std::to_string(i)).c_str())) {
                openFileAtLocation(f.file, f.line, 1);
                showCrashDumpModal_ = false;
            }
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderDocGenModal() {
    if (!showDocGenModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(640.0f, 360.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Doxygen / Docstring Generator (zd.docs.doxygen)", &showDocGenModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kIceBlue);
    ImGui::InputTextWithHint("Signature", "int compute(const Foo& a, int count = 0);", docSigBuf_, sizeof(docSigBuf_));
    if (ImGui::SmallButton("Generate")) {
        docGenerated_ = docGenerator_.generateWithLease(docSigBuf_, opCoordinator_, &pulse_);
    }
    wrapBeforeButton("Grab Active Line");
    if (ImGui::SmallButton("Grab Active Line")) {
        if (auto* api = workbench_.activeApi()) {
            int row = 0, col = 0;
            api->getCaret(row, col);
            std::snprintf(docSigBuf_, sizeof(docSigBuf_), "%s", api->line(row).c_str());
            docGenerated_ = docGenerator_.generateWithLease(docSigBuf_, opCoordinator_, &pulse_);
        }
    }
    wrapBeforeButton("Copy##dg_cp");
    if (ImGui::SmallButton("Copy##dg_cp") && !docGenerated_.empty()) {
        ImGui::SetClipboardText(docGenerated_.c_str());
        pushToast("Copied Doxygen block", ToastKind::Info);
    }
    ImGui::Separator();
    ImGui::InputTextMultiline("##dg_out", const_cast<char*>(docGenerated_.c_str()),
                              docGenerated_.size() + 1, ImVec2(-1, -1),
                              ImGuiInputTextFlags_ReadOnly);
    ImGui::End();
}

void IdeShell::renderTelemetryModal() {
    if (!showTelemetryModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(560.0f, 300.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Live Memory & Perf Telemetry (zd.ui.telemetry)", &showTelemetryModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimsonHot);
    const auto st = telemetryStrip_.stats();
    const double memMb = static_cast<double>(st.workingSetBytes) / (1024.0 * 1024.0);
    ImGui::TextColored(palette::ivoryVec(), "FPS: %.1f  |  Frame: %.2f ms (avg %.2f / max %.2f)",
                       st.fps, st.lastFrameMs, st.avgFrameMs, st.maxFrameMs);
    ImGui::TextColored(palette::goldVec(), "Process Working Set: %.1f MB", memMb);
    ImGui::Separator();
    const auto& hist = telemetryStrip_.history();
    if (!hist.empty()) {
        ImGui::PlotLines("Frame Time (ms)", hist.data(), static_cast<int>(hist.size()),
                         0, nullptr, 0.0f, std::max(33.3f, st.maxFrameMs), ImVec2(-1, 140.0f));
    }
    ImGui::End();
}

void IdeShell::renderBloatModal() {
    if (!showBloatModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(720.0f, 460.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Binary Size & Symbol Map Analyzer (zd.cpp.bloat)", &showBloatModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kGold);
    ImGui::TextDisabled("Paste output from `llvm-nm --size-sort -C <binary>` or `nm --size-sort`:");
    ImGui::InputTextMultiline("##bl_in", bloatInputBuf_, sizeof(bloatInputBuf_), ImVec2(-1, 110.0f));
    if (ImGui::SmallButton("Analyze Symbols")) {
        auto lease = opCoordinator_.tryAcquire(zd::extensions::BinarySizeAnalyzer::kResourceKey,
                                               zd::extensions::BinarySizeAnalyzer::kExtensionId,
                                               zd::resolver::LeaseMode::SharedRead);
        if (lease.valid()) {
            bloatReport_ = binarySizeAnalyzer_.analyzeWithLease(bloatInputBuf_, 50, opCoordinator_, &pulse_);
            opCoordinator_.release(lease);
        }
    }
    wrapSameLine(180.0f);
    ImGui::TextDisabled("Total: %.1f KB  |  Top: %zu symbol(s)",
                        static_cast<double>(bloatReport_.totalBytes) / 1024.0, bloatReport_.topSymbols.size());
    ImGui::Separator();
    if (beginHiddenScroll("##zd_bl_list", ImVec2(0, 0), true)) {
        for (const auto& s : bloatReport_.topSymbols) {
            const double kb = static_cast<double>(s.sizeBytes) / 1024.0;
            ImGui::TextColored(kb > 64.0 ? palette::crimsonVec() : palette::ivoryVec(),
                               "%8.2f KB  [%s]  %s", kb, s.type.c_str(), s.symbol.c_str());
        }
        if (bloatReport_.topSymbols.empty()) ImGui::TextDisabled("No parsed symbols yet.");
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderFormatStudioModal() {
    if (!showFormatStudioModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(640.0f, 480.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Clang-Format Style Designer (zd.code.format_studio)", &showFormatStudioModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCyan);

    static const char* kStyles[] = {"LLVM", "Google", "Chromium", "Mozilla", "WebKit", "Microsoft"};
    int sIdx = 0;
    for (int i = 0; i < 6; ++i) {
        if (formatConfig_.basedOnStyle == kStyles[i]) { sIdx = i; break; }
    }
    if (ImGui::Combo("BasedOnStyle", &sIdx, kStyles, 6)) formatConfig_.basedOnStyle = kStyles[sIdx];
    ImGui::SliderInt("IndentWidth", &formatConfig_.indentWidth, 2, 8);
    ImGui::SliderInt("ColumnLimit", &formatConfig_.columnLimit, 0, 180);
    static const char* kPtr[] = {"Left", "Right", "Middle"};
    int pIdx = 0;
    for (int i = 0; i < 3; ++i) {
        if (formatConfig_.pointerAlignment == kPtr[i]) { pIdx = i; break; }
    }
    if (ImGui::Combo("PointerAlignment", &pIdx, kPtr, 3)) formatConfig_.pointerAlignment = kPtr[pIdx];
    ImGui::Checkbox("UseTab", &formatConfig_.useTab);
    ImGui::SameLine();
    ImGui::Checkbox("SortIncludes", &formatConfig_.sortIncludes);

    const std::string preview = zd::extensions::FormatStudio::toYaml(formatConfig_);
    ImGui::InputTextMultiline("##fs_yaml", const_cast<char*>(preview.c_str()),
                              preview.size() + 1, ImVec2(-1, 180.0f),
                              ImGuiInputTextFlags_ReadOnly);
    if (ImGui::Button("Write .clang-format (WAL)")) {
        std::string err;
        if (formatStudio_.saveClangFormat(workspaceRoot_, formatConfig_, preservation_, opCoordinator_, pulse_, &err)) {
            pushToast("Saved .clang-format to workspace root", ToastKind::Success);
        } else {
            pushToast(err, ToastKind::Error);
        }
    }
    wrapBeforeButton("Copy YAML");
    if (ImGui::Button("Copy YAML")) ImGui::SetClipboardText(preview.c_str());
    ImGui::End();
}

void IdeShell::renderCMakeGraphModal() {
    if (!showCMakeGraphModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(700.0f, 440.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("CMake Target & Link Inspector (zd.build.graph)", &showCMakeGraphModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kGold);
    if (ImGui::SmallButton("Rescan CMakeLists.txt")) {
        cmakeGraphReport_ = cmakeGraph_.inspectFile(workspaceRoot_ / "CMakeLists.txt", opCoordinator_, &pulse_);
    }
    wrapSameLine(200.0f);
    ImGui::TextDisabled("%zu target(s)  |  %zu subdir(s)",
                        cmakeGraphReport_.targets.size(), cmakeGraphReport_.subdirectories.size());
    ImGui::Separator();
    if (beginHiddenScroll("##zd_cg_list", ImVec2(0, 0), true)) {
        for (const auto& t : cmakeGraphReport_.targets) {
            ImGui::TextColored(t.kind == "executable" ? palette::crimsonVec() : palette::blueVec(),
                               "[%s] %s", t.kind.c_str(), t.name.c_str());
            for (const auto& lib : t.linkedLibs) {
                ImGui::TextDisabled("    -> %s", lib.c_str());
            }
        }
        if (!cmakeGraphReport_.subdirectories.empty()) {
            ImGui::Separator();
            ImGui::TextColored(palette::ivoryVec(), "Subdirectories:");
            for (const auto& sd : cmakeGraphReport_.subdirectories) ImGui::BulletText("%s", sd.c_str());
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderClipboardRingModal() {
    if (!showClipboardRingModal_) return;
    const double now = ImGui::GetTime();
    if (now - lastClipPollTime_ >= 0.75) {
        lastClipPollTime_ = now;
        if (const char* cur = ImGui::GetClipboardText()) {
            clipboardRing_.push(cur, &opCoordinator_, &pulse_);
        }
    }
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(660.0f, 440.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Clipboard Ring & Paste History (zd.ui.clipboard_ring)", &showClipboardRingModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCyan);
    if (ImGui::SmallButton("Capture Now")) {
        if (const char* cur = ImGui::GetClipboardText()) {
            clipboardRing_.push(cur, &opCoordinator_, &pulse_);
        }
    }
    wrapBeforeButton("Clear Unpinned");
    if (ImGui::SmallButton("Clear Unpinned")) clipboardRing_.clearUnpinned();
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##cr_filter", "Filter clipboard history...", clipFilterBuf_, sizeof(clipFilterBuf_));
    ImGui::Separator();

    const auto& all = clipboardRing_.items();
    const auto idxs = clipboardRing_.filterIndices(clipFilterBuf_);
    if (beginHiddenScroll("##zd_cr_list", ImVec2(0, 0), true)) {
        for (std::size_t idx : idxs) {
            const auto& item = all[idx];
            ImGui::TextColored(item.pinned ? palette::goldVec() : palette::boneVec(),
                               "%s%s", item.pinned ? "[PIN] " : "", item.preview.c_str());
            if (ImGui::SmallButton(("Copy##crc_" + std::to_string(idx)).c_str())) {
                ImGui::SetClipboardText(item.text.c_str());
                pushToast("Restored clipboard entry", ToastKind::Info);
            }
            wrapBeforeButton(("Pin##crp_" + std::to_string(idx)).c_str());
            if (ImGui::SmallButton((std::string(item.pinned ? "Unpin" : "Pin") + "##crp_" + std::to_string(idx)).c_str())) {
                clipboardRing_.togglePin(idx);
            }
            ImGui::Separator();
        }
        if (idxs.empty()) ImGui::TextDisabled("Clipboard ring empty.");
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderHealthAuditModal() {
    if (!showHealthAuditModal_) return;
    drawModalBackdrop(0.45f);
    ImGui::SetNextWindowSize(ImVec2(620.0f, 400.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Project Health & Audit Dashboard (zd.ui.health_audit)", &showHealthAuditModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kEmerald);

    auto runAudit = [&]() {
        zd::extensions::HealthInputs in;
        in.registeredExtensions = static_cast<int>(extManager_.manifests().size());
        in.resolveValid = lastPlan_.valid;
        in.resolveConflicts = static_cast<int>(lastPlan_.conflicts.size());
        in.pulseUnreadErrors = static_cast<int>(pulse_.unreadCount());
        for (const auto& d : frameProblems_) {
            if (d.severity == "error") ++in.buildErrors;
            else if (d.severity == "warning") ++in.buildWarnings;
        }
        for (const auto& t : toolchain_.all()) {
            ++in.toolsTotal;
            if (t.found) ++in.toolsFound;
        }
        const auto td = zd::extensions::TodoScanner::summarize(todoItems_);
        in.todoFixmeBugs = td.fixmeCount + td.bugCount;
        in.missingIncludeGuards = includeReport_.missingGuards;
        in.missingSpdxHeaders = licenseReport_.missing;
        healthReport_ = healthAudit_.evaluateWithLease(in, opCoordinator_, &pulse_);
    };

    if (healthReport_.checks.empty()) runAudit();
    if (ImGui::SmallButton("Re-run Audit")) runAudit();
    wrapSameLine(200.0f);
    ImGui::TextColored(healthReport_.score >= 80 ? palette::emeraldVec()
                                                 : (healthReport_.score >= 60 ? palette::goldVec() : palette::crimsonVec()),
                       "Grade %c  (%d / 100)", healthReport_.grade, healthReport_.score);
    ImGui::Separator();

    if (beginHiddenScroll("##zd_ha_list", ImVec2(0, 0), true)) {
        for (const auto& ch : healthReport_.checks) {
            ImVec4 col = palette::emeraldVec();
            const char* badge = "[OK]";
            if (ch.status == "warn") { col = palette::goldVec(); badge = "[WARN]"; }
            else if (ch.status == "fail") { col = palette::crimsonVec(); badge = "[FAIL]"; }
            ImGui::TextColored(col, "%s %s", badge, ch.label.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("%s", ch.detail.c_str());
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::loadWorkspaceAiHistory() {
    currentWsHistoryKey_ = zd::ai::ChatHistoryStore::workspaceSlug(workspaceRoot_);
    archivedChats_ = chatHistoryStore_.listChats(currentWsHistoryKey_);
    zd::ai::ChatSessionDoc latest;
    if (chatHistoryStore_.loadLatestChat(currentWsHistoryKey_, latest)) {
        activeChatDoc_ = std::move(latest);
    } else {
        activeChatDoc_ = zd::ai::ChatSessionDoc{};
        activeChatDoc_.chatId = zd::ai::ChatHistoryStore::generateChatId();
        activeChatDoc_.workspaceKey = currentWsHistoryKey_;
        activeChatDoc_.agentId = zd::extensions::AiChatSuite::kExtensionId;
    }
}

void IdeShell::saveActiveAiChat() {
    if (currentWsHistoryKey_.empty()) {
        currentWsHistoryKey_ = zd::ai::ChatHistoryStore::workspaceSlug(workspaceRoot_);
    }
    activeChatDoc_.workspaceKey = currentWsHistoryKey_;
    chatHistoryStore_.saveChat(activeChatDoc_);
    archivedChats_ = chatHistoryStore_.listChats(currentWsHistoryKey_);
}

void IdeShell::startNewAiChat() {
    if (!activeChatDoc_.messages.empty()) {
        saveActiveAiChat();
    }
    activeChatDoc_ = zd::ai::ChatSessionDoc{};
    activeChatDoc_.chatId = zd::ai::ChatHistoryStore::generateChatId();
    activeChatDoc_.workspaceKey = currentWsHistoryKey_;
    activeChatDoc_.agentId = zd::extensions::AiChatSuite::kExtensionId;
    archivedChats_ = chatHistoryStore_.listChats(currentWsHistoryKey_);
    pushToast("Started new AI chat (previous archived)", ToastKind::Info);
}

void IdeShell::probeAllCliAgents() {
    cliAgentsProbed_ = true;
    for (const auto& spec : zd::extensions::AiChatSuite::subscriptionSpecs()) {
        cliAgentStatus_[spec.id] = aiChatSuite_.probeCliAgent(
            spec.id, cliManualPaths_[spec.id], opCoordinator_, &pulse_);
    }
}

void IdeShell::openFileDiffOnCanvas(const std::string& pathOrRel,
                                      const std::string& beforeOpt,
                                      const std::string& afterOpt) {
    if (pathOrRel.empty()) return;
    std::filesystem::path fullPath = pathOrRel;
    std::string rel = pathOrRel;
    if (fullPath.is_relative() && !workspaceRoot_.empty()) {
        fullPath = (workspaceRoot_ / fullPath).lexically_normal();
    } else if (!workspaceRoot_.empty()) {
        std::error_code ec;
        const auto rp = std::filesystem::relative(fullPath, workspaceRoot_, ec);
        if (!ec) rel = rp.generic_string();
    }
    std::string beforeText = beforeOpt;
    std::string afterText = afterOpt;
    if (afterText.empty()) afterText = readFileText(fullPath);
    if (beforeText.empty() && vcs_.isGitAvailable()) {
        const auto headRes = vcs_.readHeadFile(rel);
        if (headRes.ok) beforeText = headRes.stdoutText;
    }

    zd::diff::FileDiffDocument doc;
    doc.relativePath = rel;
    doc.statusBadge = beforeText.empty() && !afterText.empty() ? "A"
                    : (!beforeText.empty() && afterText.empty() ? "D" : "M");
    doc.hunks = zd::diff::DiffEngine::computeLineDiff(beforeText, afterText, 3);
    doc.stats = zd::diff::DiffEngine::computeStats(doc.hunks);
    openMultiDiffOnCanvas(rel, {std::move(doc)}, false);
}

void IdeShell::openMultiDiffOnCanvas(const std::string& title,
                                     std::vector<zd::diff::FileDiffDocument> docs,
                                     bool showAll) {
    diffCanvasTitle_ = title;
    diffCanvasDocs_ = std::move(docs);
    diffCanvasSelectedIdx_ = 0;
    diffCanvasShowAll_ = showAll && (diffCanvasDocs_.size() > 1);
    diffCanvasScrollHunk_ = -1;
    diffCanvasNeedsScroll_ = false;
    showDiffCanvas_ = true;
    welcome_.visible = false;
}

void IdeShell::openAiReviewAllOnCanvas(const zd::ai::ChatBubbleMessage& msg) {
    std::vector<zd::diff::FileDiffDocument> docs;
    std::unordered_map<std::string, std::size_t> seen;
    for (const auto& tb : msg.tools) {
        if (tb.kind != "write" || tb.targetPath.empty()) continue;
        std::filesystem::path fullPath = tb.targetPath;
        std::string rel = tb.targetPath;
        if (fullPath.is_relative() && !workspaceRoot_.empty()) {
            fullPath = (workspaceRoot_ / fullPath).lexically_normal();
        } else if (!workspaceRoot_.empty()) {
            std::error_code ec;
            const auto rp = std::filesystem::relative(fullPath, workspaceRoot_, ec);
            if (!ec) rel = rp.generic_string();
        }
        std::string beforeText = tb.beforeText;
        std::string afterText = tb.afterText.empty() ? readFileText(fullPath) : tb.afterText;
        if (beforeText.empty() && vcs_.isGitAvailable()) {
            const auto headRes = vcs_.readHeadFile(rel);
            if (headRes.ok) beforeText = headRes.stdoutText;
        }
        zd::diff::FileDiffDocument doc;
        doc.relativePath = rel;
        doc.statusBadge = beforeText.empty() && !afterText.empty() ? "A"
                        : (!beforeText.empty() && afterText.empty() ? "D" : "M");
        doc.hunks = zd::diff::DiffEngine::computeLineDiff(beforeText, afterText, 3);
        doc.stats = zd::diff::DiffEngine::computeStats(doc.hunks);

        if (auto it = seen.find(rel); it != seen.end()) {
            docs[it->second] = std::move(doc);
        } else {
            seen[rel] = docs.size();
            docs.push_back(std::move(doc));
        }
    }
    if (docs.empty()) {
        pushToast("No modified/created files in this run to review.", ToastKind::Info);
        return;
    }
    openMultiDiffOnCanvas("AI Run Total Review (" + std::to_string(docs.size()) + " file(s))",
                          std::move(docs), true);
}

void IdeShell::renderEditorDiffCanvas() {
    ImGui::SetNextWindowPos(ImVec2(centerRect_.x, centerRect_.y));
    ImGui::SetNextWindowSize(ImVec2(centerRect_.w, centerRect_.h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.043f, 0.051f, 0.071f, 1.0f));

    if (!ImGui::Begin("##zd_editor_diff_canvas", nullptr,
                      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                          ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        return;
    }

    // Aggregate stats across all loaded documents
    std::size_t totalAdded = 0, totalRemoved = 0, totalHunks = 0;
    for (const auto& d : diffCanvasDocs_) {
        totalAdded += d.stats.added;
        totalRemoved += d.stats.removed;
        totalHunks += d.stats.hunks;
    }

    // Header toolbar
    ImGui::TextColored(palette::ivoryVec(), "DIFF REVIEW  ");
    ImGui::SameLine();
    ImGui::TextColored(palette::cyanVec(), "%s", diffCanvasTitle_.c_str());
    ImGui::SameLine(0.0f, 14.0f);
    ImGui::TextColored(palette::emeraldVec(), "+%zu", totalAdded);
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextColored(palette::crimsonVec(), "-%zu", totalRemoved);
    ImGui::SameLine(0.0f, 14.0f);

    if (ImGui::SmallButton(diffCanvasSplitMode_ ? "[Split]" : "Split")) diffCanvasSplitMode_ = true;
    ImGui::SameLine();
    if (ImGui::SmallButton(!diffCanvasSplitMode_ ? "[Inline]" : "Inline")) diffCanvasSplitMode_ = false;

    if (diffCanvasDocs_.size() > 1) {
        ImGui::SameLine(0.0f, 10.0f);
        if (ImGui::SmallButton(diffCanvasShowAll_ ? "[All Files]" : "All Files")) {
            diffCanvasShowAll_ = true;
        }
    }
    if (totalHunks > 0) {
        ImGui::SameLine(0.0f, 10.0f);
        if (ImGui::SmallButton("Prev Hunk")) {
            diffCanvasScrollHunk_ = std::max(0, diffCanvasScrollHunk_ - 1);
            diffCanvasNeedsScroll_ = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Next Hunk")) {
            diffCanvasScrollHunk_ = (diffCanvasScrollHunk_ + 1) % static_cast<int>(totalHunks);
            diffCanvasNeedsScroll_ = true;
        }
    }
    if (!diffCanvasDocs_.empty()) {
        const int idx = std::clamp(diffCanvasSelectedIdx_, 0, static_cast<int>(diffCanvasDocs_.size()) - 1);
        ImGui::SameLine(0.0f, 10.0f);
        if (ImGui::SmallButton("Open File")) {
            const auto p = diffCanvasDocs_[idx].relativePath;
            showDiffCanvas_ = false;
            openFileAtLocation(p, 1, 1);
        }
    }
    ImGui::SameLine(ImGui::GetWindowWidth() - 78.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.60f, 0.16f, 0.22f, 0.90f));
    if (ImGui::SmallButton("Close (Esc)")) showDiffCanvas_ = false;
    ImGui::PopStyleColor();

    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetCursorScreenPos().y + 2.0f, palette::kCrimson);
    ImGui::Dummy(ImVec2(0, 6.0f));

    // Helper: draw one text line with intra-line word highlight spans
    auto drawHighlightedText = [](ImDrawList* dl, ImVec2 pos, const std::string& text,
                                  const std::vector<zd::diff::InlineSpan>& spans,
                                  ImU32 highlightBg, ImU32 fg) {
        const float lineH = ImGui::GetTextLineHeight();
        for (const auto& sp : spans) {
            if (sp.start >= text.size() || sp.length == 0) continue;
            const std::size_t end = std::min(text.size(), sp.start + sp.length);
            const float x0 = pos.x + ImGui::CalcTextSize(text.c_str(), text.c_str() + sp.start).x;
            const float x1 = pos.x + ImGui::CalcTextSize(text.c_str(), text.c_str() + end).x;
            dl->AddRectFilled(ImVec2(x0 - 1.0f, pos.y), ImVec2(x1 + 1.0f, pos.y + lineH + 2.0f),
                              highlightBg, 2.0f);
        }
        dl->AddText(pos, fg, text.c_str());
    };

    const bool showFileRail = (diffCanvasDocs_.size() > 1);
    const float railW = showFileRail ? 230.0f : 0.0f;
    if (showFileRail) {
        ImGui::BeginChild("##zd_dc_files", ImVec2(railW, 0), true);
        ImGui::TextDisabled("FILES (%zu)", diffCanvasDocs_.size());
        ImGui::Separator();
        for (std::size_t fi = 0; fi < diffCanvasDocs_.size(); ++fi) {
            const auto& d = diffCanvasDocs_[fi];
            const bool sel = (!diffCanvasShowAll_ && diffCanvasSelectedIdx_ == static_cast<int>(fi));
            const ImVec4 bc = (d.statusBadge == "A") ? palette::emeraldVec()
                            : (d.statusBadge == "D") ? palette::crimsonVec()
                                                     : palette::goldVec();
            ImGui::TextColored(bc, "[%s]", d.statusBadge.c_str());
            ImGui::SameLine();
            const std::string lbl = std::filesystem::path(d.relativePath).filename().string() +
                                    "##dcf_" + std::to_string(fi);
            if (ImGui::Selectable(lbl.c_str(), sel)) {
                diffCanvasSelectedIdx_ = static_cast<int>(fi);
                diffCanvasShowAll_ = false;
            }
            ImGui::TextDisabled("    +%zu / -%zu  %s", d.stats.added, d.stats.removed, d.relativePath.c_str());
        }
        ImGui::EndChild();
        ImGui::SameLine();
    }

    // Main scrollable diff surface (supports Total Multi-File Review OR single file)
    if (beginHiddenScroll("##zd_dc_scroll", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        int hunkCursor = 0;
        const float lineH = ImGui::GetTextLineHeight() + 4.0f;
        const float gutterW = 46.0f;

        auto renderOneDoc = [&](const zd::diff::FileDiffDocument& doc) {
            // File header bar
            const ImVec2 hp = ImGui::GetCursorScreenPos();
            const float fullW = std::max(400.0f, ImGui::GetContentRegionAvail().x);
            dl->AddRectFilled(hp, ImVec2(hp.x + fullW, hp.y + 26.0f), IM_COL32(22, 27, 38, 255), 4.0f);
            dl->AddLine(ImVec2(hp.x, hp.y + 26.0f), ImVec2(hp.x + fullW, hp.y + 26.0f), palette::kSteel);
            ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + 10.0f, ImGui::GetCursorPosY() + 4.0f));
            ImGui::TextColored(palette::ivoryVec(), "[%s] %s", doc.statusBadge.c_str(), doc.relativePath.c_str());
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(palette::emeraldVec(), "+%zu", doc.stats.added);
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::TextColored(palette::crimsonVec(), "-%zu", doc.stats.removed);
            ImGui::SameLine(0.0f, 14.0f);
            if (ImGui::SmallButton(("Open##dco_" + doc.relativePath).c_str())) {
                showDiffCanvas_ = false;
                openFileAtLocation(doc.relativePath, 1, 1);
            }
            ImGui::Dummy(ImVec2(0, 6.0f));

            if (doc.hunks.empty()) {
                ImGui::TextDisabled("  (No textual differences detected.)");
                ImGui::Spacing();
                return;
            }

            if (diffCanvasSplitMode_) {
                // SIDE-BY-SIDE SPLIT VIEW with intra-line token highlighting
                const auto rows = zd::diff::DiffEngine::computeSplitRows(doc.hunks);
                const float colW = std::max(280.0f, (ImGui::GetContentRegionAvail().x - 10.0f) * 0.5f);
                for (const auto& r : rows) {
                    if (r.isHunkHeader) {
                        if (diffCanvasNeedsScroll_ && hunkCursor == diffCanvasScrollHunk_) {
                            ImGui::SetScrollHereY(0.15f);
                            diffCanvasNeedsScroll_ = false;
                        }
                        ++hunkCursor;
                        const ImVec2 sp = ImGui::GetCursorScreenPos();
                        dl->AddRectFilled(sp, ImVec2(sp.x + colW * 2.0f + 6.0f, sp.y + lineH),
                                          IM_COL32(28, 36, 52, 240));
                        dl->AddText(ImVec2(sp.x + 8.0f, sp.y + 2.0f), palette::kIceBlue, r.hunkLabel.c_str());
                        ImGui::Dummy(ImVec2(colW * 2.0f + 6.0f, lineH));
                        continue;
                    }
                    const ImVec2 sp = ImGui::GetCursorScreenPos();
                    const float rightX = sp.x + colW + 4.0f;

                    // Left pane (old)
                    const ImU32 lBg = !r.hasLeft ? IM_COL32(14, 17, 24, 180)
                                    : (r.leftKind == zd::diff::DiffLineKind::Removed)
                                          ? IM_COL32(88, 26, 32, 165)
                                          : IM_COL32(12, 15, 22, 255);
                    dl->AddRectFilled(sp, ImVec2(sp.x + colW, sp.y + lineH), lBg);
                    if (r.hasLeft) {
                        char ln[16]{};
                        std::snprintf(ln, sizeof(ln), "%4d", r.leftLine);
                        dl->AddText(ImVec2(sp.x + 4.0f, sp.y + 2.0f), palette::kDim, ln);
                        drawHighlightedText(dl, ImVec2(sp.x + gutterW, sp.y + 2.0f),
                                            r.leftText, r.leftHighlights,
                                            IM_COL32(185, 48, 60, 175),
                                            r.leftKind == zd::diff::DiffLineKind::Removed
                                                ? palette::kIvory : palette::kBone);
                    }

                    // Divider
                    dl->AddLine(ImVec2(sp.x + colW + 2.0f, sp.y), ImVec2(sp.x + colW + 2.0f, sp.y + lineH),
                                palette::kSteel);

                    // Right pane (new)
                    const ImU32 rBg = !r.hasRight ? IM_COL32(14, 17, 24, 180)
                                    : (r.rightKind == zd::diff::DiffLineKind::Added)
                                          ? IM_COL32(22, 74, 44, 165)
                                          : IM_COL32(12, 15, 22, 255);
                    dl->AddRectFilled(ImVec2(rightX, sp.y), ImVec2(rightX + colW, sp.y + lineH), rBg);
                    if (r.hasRight) {
                        char rn[16]{};
                        std::snprintf(rn, sizeof(rn), "%4d", r.rightLine);
                        dl->AddText(ImVec2(rightX + 4.0f, sp.y + 2.0f), palette::kDim, rn);
                        drawHighlightedText(dl, ImVec2(rightX + gutterW, sp.y + 2.0f),
                                            r.rightText, r.rightHighlights,
                                            IM_COL32(46, 158, 86, 175),
                                            r.rightKind == zd::diff::DiffLineKind::Added
                                                ? palette::kIvory : palette::kBone);
                    }

                    ImGui::Dummy(ImVec2(colW * 2.0f + 6.0f, lineH));
                }
            } else {
                // INLINE UNIFIED VIEW
                const float rowW = std::max(500.0f, ImGui::GetContentRegionAvail().x);
                for (const auto& h : doc.hunks) {
                    if (diffCanvasNeedsScroll_ && hunkCursor == diffCanvasScrollHunk_) {
                        ImGui::SetScrollHereY(0.15f);
                        diffCanvasNeedsScroll_ = false;
                    }
                    ++hunkCursor;
                    const ImVec2 hp2 = ImGui::GetCursorScreenPos();
                    const std::string hLbl = "@@ -" + std::to_string(h.oldStart) + "," + std::to_string(h.oldCount) +
                                             " +" + std::to_string(h.newStart) + "," + std::to_string(h.newCount) + " @@";
                    dl->AddRectFilled(hp2, ImVec2(hp2.x + rowW, hp2.y + lineH), IM_COL32(28, 36, 52, 240));
                    dl->AddText(ImVec2(hp2.x + 8.0f, hp2.y + 2.0f), palette::kIceBlue, hLbl.c_str());
                    ImGui::Dummy(ImVec2(rowW, lineH));

                    for (const auto& l : h.lines) {
                        const ImVec2 sp = ImGui::GetCursorScreenPos();
                        const ImU32 bg = (l.kind == zd::diff::DiffLineKind::Added) ? IM_COL32(22, 74, 44, 165)
                                       : (l.kind == zd::diff::DiffLineKind::Removed) ? IM_COL32(88, 26, 32, 165)
                                                                                     : IM_COL32(12, 15, 22, 255);
                        dl->AddRectFilled(sp, ImVec2(sp.x + rowW, sp.y + lineH), bg);
                        char gbuf[24]{};
                        std::snprintf(gbuf, sizeof(gbuf), "%4s %4s %c",
                                      l.oldLine > 0 ? std::to_string(l.oldLine).c_str() : "",
                                      l.newLine > 0 ? std::to_string(l.newLine).c_str() : "",
                                      l.kind == zd::diff::DiffLineKind::Added ? '+' :
                                      l.kind == zd::diff::DiffLineKind::Removed ? '-' : ' ');
                        dl->AddText(ImVec2(sp.x + 4.0f, sp.y + 2.0f), palette::kDim, gbuf);
                        dl->AddText(ImVec2(sp.x + 92.0f, sp.y + 2.0f),
                                    l.kind == zd::diff::DiffLineKind::Context ? palette::kBone : palette::kIvory,
                                    l.text.c_str());
                        ImGui::Dummy(ImVec2(rowW, lineH));
                    }
                }
            }
            ImGui::Spacing();
        };

        if (diffCanvasShowAll_) {
            for (const auto& doc : diffCanvasDocs_) renderOneDoc(doc);
        } else if (!diffCanvasDocs_.empty()) {
            const int idx = std::clamp(diffCanvasSelectedIdx_, 0, static_cast<int>(diffCanvasDocs_.size()) - 1);
            renderOneDoc(diffCanvasDocs_[idx]);
        }
    }
    endHiddenScroll();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void IdeShell::renderApiKeyVaultModal() {
    if (!showApiKeyVaultModal_) return;
    if (!aiVaultInitialized_) {
        for (const auto& p : aiRouter_.providers()) {
            std::array<char, 256> kbuf{};
            const std::string savedKey = zd::ai::SecretVault::loadApiKey(p.id);
            std::snprintf(kbuf.data(), kbuf.size(), "%s", savedKey.c_str());
            aiKeyDrafts_[p.id] = kbuf;

            std::array<char, 256> ebuf{};
            const std::string savedEp = zd::ai::SecretVault::loadEndpointOverride(p.id);
            std::snprintf(ebuf.data(), ebuf.size(), "%s", savedEp.empty() ? p.endpointUrl.c_str() : savedEp.c_str());
            aiEndpointDrafts_[p.id] = ebuf;
        }
        aiVaultInitialized_ = true;
    }

    drawModalBackdrop(0.55f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(880.0f, vp->Size.x - 64.0f), std::min(620.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("AI API Keys & Endpoints Vault (Encrypted DPAPI / Registry)", &showApiKeyVaultModal_)) {
        ImGui::End();
        return;
    }
    ImGui::TextColored(palette::emeraldVec(), "● Keys are encrypted via Windows DPAPI in HKCU\\Software\\ZeroDeaths\\Secrets (survive reinstalls/updates).");
    ImGui::Separator();

    if (beginHiddenScroll("##zd_vault_list", ImVec2(0, 0), false)) {
        for (const auto& p : aiRouter_.providers()) {
            ImGui::PushID(p.id.c_str());
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.08f, 0.10f, 0.14f, 0.98f));
            if (ImGui::BeginChild("##pv", ImVec2(-1, 108.0f), true)) {
                ImGui::TextColored(palette::ivoryVec(), "%s", p.displayName.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("(%s | default: %s)", zd::ai::providerKindLabel(p.kind), p.defaultModel.c_str());
                if (auto stIt = aiVaultStatus_.find(p.id); stIt != aiVaultStatus_.end()) {
                    ImGui::SameLine();
                    ImGui::TextColored(stIt->second.rfind("OK", 0) == 0 ? palette::emeraldVec() : palette::crimsonVec(),
                                       "  %s", stIt->second.c_str());
                }

                // API Key row with auto-switching Reveal / Hide button
                auto& kbuf = aiKeyDrafts_[p.id];
                bool& revealed = aiKeyRevealed_[p.id];
                ImGui::SetNextItemWidth(-165.0f);
                ImGui::InputTextWithHint("##key", p.isLocal ? "(optional for local)" : "Paste API key...",
                                         kbuf.data(), kbuf.size(),
                                         revealed ? 0 : ImGuiInputTextFlags_Password);
                ImGui::SameLine();
                if (ImGui::SmallButton(revealed ? "Hide" : "Reveal")) revealed = !revealed;
                ImGui::SameLine();
                if (ImGui::SmallButton("Save Key")) {
                    std::string err;
                    if (zd::ai::SecretVault::storeApiKey(p.id, kbuf.data(), &err)) {
                        pushToast("Encrypted & saved key for " + p.displayName, ToastKind::Success);
                    } else {
                        pushToast(err.empty() ? "Failed to save key" : err, ToastKind::Error);
                    }
                }

                // Endpoint override row + Test Connection & Query Live Models
                auto& ebuf = aiEndpointDrafts_[p.id];
                ImGui::SetNextItemWidth(-210.0f);
                ImGui::InputTextWithHint("##ep", p.endpointUrl.c_str(), ebuf.data(), ebuf.size());
                ImGui::SameLine();
                if (ImGui::SmallButton("Save URL")) {
                    const std::string epStr = ebuf.data();
                    if (epStr == p.endpointUrl) zd::ai::SecretVault::clearEndpointOverride(p.id);
                    else zd::ai::SecretVault::storeEndpointOverride(p.id, epStr);
                    pushToast("Saved endpoint for " + p.displayName, ToastKind::Info);
                }
                ImGui::SameLine();
                const bool busyProbe = pendingModelProbe_.has_value();
                if (ImGui::SmallButton(busyProbe ? "Testing..." : "Test Connection") && !busyProbe) {
                    const zd::ai::ProviderConfig pCopy = p;
                    const std::string apiKey = kbuf.data();
                    const std::string epStr = ebuf.data();
                    pendingModelProbeProvider_ = p.id;
                    pendingModelProbe_ = std::async(std::launch::async, [pCopy, apiKey, epStr]() {
                        return zd::ai::AiHttpClient::testConnectionAndListModels(pCopy, apiKey, epStr, 12);
                    });
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            ImGui::Spacing();
            ImGui::PopID();
        }
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::renderAiHistoryModal() {
    if (!showAiHistoryModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(680.0f, vp->Size.x - 64.0f), std::min(500.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Workspace AI Chat History", &showAiHistoryModal_)) {
        ImGui::End();
        return;
    }
    ImGui::TextDisabled("Workspace: %s  (%zu archived chat(s))",
                        currentWsHistoryKey_.c_str(), archivedChats_.size());
    ImGui::SameLine();
    if (ImGui::SmallButton("+ New Chat")) {
        startNewAiChat();
        showAiHistoryModal_ = false;
    }
    ImGui::Separator();

    std::string pendingDeleteId;
    if (beginHiddenScroll("##zd_ai_hist_list", ImVec2(0, 0), true)) {
        if (archivedChats_.empty()) {
            ImGui::TextDisabled("No archived chats for this workspace yet.");
        }
        for (const auto& meta : archivedChats_) {
            ImGui::PushID(meta.chatId.c_str());
            const bool active = (meta.chatId == activeChatDoc_.chatId);
            ImGui::TextColored(active ? palette::emeraldVec() : palette::ivoryVec(),
                               "%s%s", active ? "* " : "", meta.title.c_str());
            ImGui::TextDisabled("  %zu msgs | %s | %s",
                                meta.messageCount, meta.agentId.c_str(), meta.updatedAt.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Open")) {
                zd::ai::ChatSessionDoc loaded;
                if (chatHistoryStore_.loadChat(currentWsHistoryKey_, meta.chatId, loaded)) {
                    activeChatDoc_ = std::move(loaded);
                    showAiHistoryModal_ = false;
                    pushToast("Opened chat: " + activeChatDoc_.title, ToastKind::Info);
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete")) {
                pendingDeleteId = meta.chatId;
            }
            ImGui::Separator();
            ImGui::PopID();
        }
    }
    endHiddenScroll();

    if (!pendingDeleteId.empty()) {
        chatHistoryStore_.deleteChat(currentWsHistoryKey_, pendingDeleteId);
        archivedChats_ = chatHistoryStore_.listChats(currentWsHistoryKey_);
        if (activeChatDoc_.chatId == pendingDeleteId) startNewAiChat();
    }
    ImGui::End();
}

void IdeShell::drawLicenseBadge(ImDrawList* dl, ImVec2 center, bool compact) const {
    const auto& st = licenseMgr_.state();
    std::string label = (st.tier == zd::licensing::LicenseTier::Trial)
        ? ("TRIAL " + std::to_string(st.daysRemaining) + "d")
        : zd::licensing::LicenseManager::tierLabel(st.tier);
    const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
    const float w = ts.x + (compact ? 14.0f : 22.0f);
    const float h = ts.y + (compact ? 6.0f : 10.0f);
    const ImVec2 a(center.x - w * 0.5f, center.y - h * 0.5f);
    const ImVec2 b(center.x + w * 0.5f, center.y + h * 0.5f);

    if (st.tier == zd::licensing::LicenseTier::Admin) {
        // Highest flair: obsidian + radiant crimson/gold breathing halo + double border
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 2.8f);
        const ImU32 halo = IM_COL32(236, 190, 78, static_cast<int>(45 + 45 * pulse));
        dl->AddRectFilled(ImVec2(a.x - 2.0f, a.y - 2.0f), ImVec2(b.x + 2.0f, b.y + 2.0f), halo, 7.0f);
        dl->AddRectFilled(a, b, IM_COL32(72, 16, 24, 245), 5.0f);
        dl->AddRect(a, b, palette::kGold, 5.0f, 0, 1.6f);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), palette::kGold, label.c_str());
    } else if (st.tier == zd::licensing::LicenseTier::Dev) {
        // Forged amethyst/cyan double-rimmed badge
        dl->AddRectFilled(a, b, IM_COL32(34, 28, 56, 240), 5.0f);
        dl->AddRect(a, b, palette::kAmethyst, 5.0f, 0, 1.3f);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), palette::kCyan, label.c_str());
    } else if (st.tier == zd::licensing::LicenseTier::User) {
        // Crisp ice-blue paid badge
        dl->AddRectFilled(a, b, IM_COL32(20, 42, 66, 235), 5.0f);
        dl->AddRect(a, b, palette::kIceBlue, 5.0f, 0, 1.1f);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), palette::kIvory, label.c_str());
    } else if (st.tier == zd::licensing::LicenseTier::Expired) {
        dl->AddRectFilled(a, b, IM_COL32(90, 20, 26, 235), 5.0f);
        dl->AddRect(a, b, palette::kCrimsonHot, 5.0f, 0, 1.2f);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), palette::kIvory, label.c_str());
    } else {
        // Trial: subtle steel/ash pill
        dl->AddRectFilled(a, b, IM_COL32(34, 38, 48, 220), 5.0f);
        dl->AddRect(a, b, palette::kSteelBright, 5.0f, 0, 1.0f);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), palette::kBone, label.c_str());
    }
}

void IdeShell::renderLicenseManagerModal() {
    if (!showLicenseModalMgr_) return;
    if (!licInitialized_) {
        std::snprintf(licKeyBuf_, sizeof(licKeyBuf_), "%s", licenseMgr_.state().licenseKey.c_str());
        std::snprintf(licUserBuf_, sizeof(licUserBuf_), "%s", licenseMgr_.state().username.c_str());
        licInitialized_ = true;
    }

    drawModalBackdrop(0.55f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(760.0f, vp->Size.x - 64.0f), std::min(620.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Zero Deaths License Manager", &showLicenseModalMgr_)) {
        ImGui::End();
        return;
    }

    const auto& st = licenseMgr_.state();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 bp = ImGui::GetCursorScreenPos();
    drawLicenseBadge(dl, ImVec2(bp.x + 52.0f, bp.y + 14.0f), false);
    ImGui::Dummy(ImVec2(115.0f, 28.0f));
    ImGui::SameLine();
    ImGui::TextColored(st.valid ? palette::emeraldVec() : palette::crimsonVec(),
                       "%s", st.lastStatusMessage.c_str());

    ImGui::TextDisabled("HWID: %s", st.hwid.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Copy HWID")) {
        ImGui::SetClipboardText(st.hwid.c_str());
        pushToast("Copied HWID to clipboard", ToastKind::Info);
    }
    if (!st.username.empty()) ImGui::Text("Assigned User: %s", st.username.c_str());
    if (!st.expiresAtIso.empty()) ImGui::Text("Expires: %s", st.expiresAtIso.c_str());
    ImGui::Separator();

    // Key input with Reveal/Hide toggle
    ImGui::SetNextItemWidth(-90.0f);
    ImGui::InputTextWithHint("##lic_key", "ADM-xxxx-xxxx-xxxx | DEV-xxxx-xxxx-xxxx | USER-xxxx-xxxx-xxxx",
                             licKeyBuf_, sizeof(licKeyBuf_),
                             licKeyRevealed_ ? 0 : ImGuiInputTextFlags_Password);
    ImGui::SameLine();
    if (ImGui::SmallButton(licKeyRevealed_ ? "Hide" : "Reveal")) licKeyRevealed_ = !licKeyRevealed_;

    const auto draftTier = zd::licensing::LicenseManager::tierFromPrefix(licKeyBuf_);
    ImGui::InputTextWithHint("##lic_user", "Assigned Username", licUserBuf_, sizeof(licUserBuf_));
    if (draftTier != zd::licensing::LicenseTier::Admin) {
        ImGui::InputTextWithHint("##lic_pass", "Password (required for USER & DEV licenses)",
                                 licPassBuf_, sizeof(licPassBuf_), ImGuiInputTextFlags_Password);
    } else {
        ImGui::TextDisabled("ADM- licenses skip password verification (username + HWID recorded).");
    }

    const bool busy = pendingLicOp_.has_value();
    if (ImGui::Button(busy ? "Working..." : "Activate License") && !busy) {
        const std::string k = licKeyBuf_, u = licUserBuf_, pw = licPassBuf_;
        pendingLicOp_ = std::async(std::launch::async, [this, k, u, pw]() {
            return licenseMgr_.activate(k, u, pw, "0.1.0");
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Revalidate") && !busy) {
        pendingLicOp_ = std::async(std::launch::async, [this]() {
            return licenseMgr_.revalidate();
        });
    }
    if (st.isPaid()) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.58f, 0.16f, 0.20f, 0.90f));
        if (ImGui::Button("Remove License") && !busy) {
            const std::string pw = licPassBuf_;
            pendingLicOp_ = std::async(std::launch::async, [this, pw]() {
                return licenseMgr_.removeLicense(pw);
            });
        }
        ImGui::PopStyleColor();
    }
    if (!licFeedbackMsg_.empty()) {
        ImGui::TextColored(licFeedbackOk_ ? palette::emeraldVec() : palette::crimsonVec(),
                           "%s", licFeedbackMsg_.c_str());
    }

    ImGui::Separator();
    ImGui::TextColored(palette::ivoryVec(), "License Agreement & Third-Party Acknowledgements");
    if (beginHiddenScroll("##zd_full_license_txt", ImVec2(0, 0), true)) {
        const std::string licTxt = readFileText(workspaceRoot_.empty() ? "LICENSE" : (workspaceRoot_ / "LICENSE"));
        ImGui::TextWrapped("%s", licTxt.empty()
                                     ? "Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.\nContact: abmitra1999@gmail.com"
                                     : licTxt.c_str());
    }
    endHiddenScroll();
    ImGui::End();
}

void IdeShell::startAsyncUpdateCheck(bool manual) {
    if (pendingUpdateCheck_.has_value()) return;
    pendingUpdateCheck_ = std::async(std::launch::async, [this]() {
        return autoUpdater_.checkForUpdates("0.1.0");
    });
    if (manual) pushToast("Checking for Zero Deaths updates...", ToastKind::Info);
}

void IdeShell::renderUpdaterModal() {
    if (!showUpdaterModal_) return;
    drawModalBackdrop(0.52f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(680.0f, vp->Size.x - 64.0f), std::min(500.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Zero Deaths Updater", &showUpdaterModal_)) {
        ImGui::End();
        return;
    }
    drawGlowRule(ImGui::GetWindowDrawList(), ImGui::GetWindowPos().x,
                 ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                 ImGui::GetWindowPos().y + 1.0f, palette::kCrimson);

    if (pendingUpdateCheck_.has_value()) {
        ImGui::TextColored(palette::cyanVec(), "Checking GitHub Releases...");
    } else if (!updateInfo_.error.empty()) {
        ImGui::TextColored(palette::goldVec(), "%s", updateInfo_.error.c_str());
    } else if (updateInfo_.updateAvailable) {
        ImGui::TextColored(palette::emeraldVec(), "Update Available:  v%s  ->  v%s",
                           updateInfo_.currentVersion.c_str(), updateInfo_.latestVersion.c_str());
    } else if (updateInfo_.checked) {
        ImGui::TextColored(palette::emeraldVec(), "You are up to date (v%s).",
                           updateInfo_.currentVersion.c_str());
    }

    if (ImGui::SmallButton("Check Again") && !pendingUpdateCheck_.has_value()) {
        startAsyncUpdateCheck(true);
    }
    ImGui::Separator();

    // Markdown release notes renderer
    if (!updateInfo_.releaseNotesMarkdown.empty()) {
        ImGui::TextColored(palette::ivoryVec(), "Release Notes");
        if (beginHiddenScroll("##zd_upd_notes", ImVec2(0, 220.0f), true)) {
            std::istringstream iss(updateInfo_.releaseNotesMarkdown);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.rfind("# ", 0) == 0) {
                    ImGui::TextColored(palette::goldVec(), "%s", line.substr(2).c_str());
                } else if (line.rfind("## ", 0) == 0) {
                    ImGui::TextColored(palette::cyanVec(), "%s", line.substr(3).c_str());
                } else if (line.rfind("### ", 0) == 0) {
                    ImGui::TextColored(palette::ivoryVec(), "%s", line.substr(4).c_str());
                } else if (line.rfind("- ", 0) == 0 || line.rfind("* ", 0) == 0) {
                    ImGui::BulletText("%s", line.substr(2).c_str());
                } else {
                    ImGui::TextWrapped("%s", line.c_str());
                }
            }
        }
        endHiddenScroll();
    }

    // Dynamic download progress bar + install handoff
    if (updateDownload_.active.load() || updateDownload_.finished.load()) {
        const auto dlNow = updateDownload_.downloadedBytes.load();
        const auto dlTot = updateDownload_.totalBytes.load();
        const float frac = (dlTot > 0) ? static_cast<float>(dlNow) / static_cast<float>(dlTot) : 0.0f;
        char pbuf[96]{};
        std::snprintf(pbuf, sizeof(pbuf), "%s / %s (%.0f%%)",
                      zd::extensions::WorkspaceHud::formatBytes(dlNow).c_str(),
                      zd::extensions::WorkspaceHud::formatBytes(dlTot).c_str(),
                      frac * 100.0f);
        ImGui::ProgressBar(frac, ImVec2(-1, 20.0f), pbuf);
        if (updateDownload_.finished.load() && updateDownload_.ok.load()) {
            if (ImGui::Button("Install & Restart")) {
                zd::updater::AutoUpdater::launchInstallerAndCleanup(updateDownload_.savedPath);
#ifdef _WIN32
                windowsClose();
#endif
            }
        }
    } else if (updateInfo_.updateAvailable && !updateInfo_.downloadUrl.empty()) {
        if (ImGui::Button("Download & Update")) {
            const auto dest = std::filesystem::temp_directory_path() / "ZeroDeathsUpdater" /
                              (updateInfo_.assetName.empty() ? "ZeroDeaths-Setup-win-x64.exe" : updateInfo_.assetName);
            const std::string url = updateInfo_.downloadUrl;
            pendingUpdateDownload_ = std::async(std::launch::async, [this, url, dest]() {
                return autoUpdater_.downloadUpdate(url, dest, updateDownload_);
            });
        }
    } else if (updateInfo_.updateAvailable && !updateInfo_.htmlUrl.empty()) {
        if (ImGui::Button("Open Release Page")) openUrlInBrowser(updateInfo_.htmlUrl);
    }
    ImGui::End();
}

void IdeShell::renderLanguagesModal() {
    if (!showLanguagesModal_) return;
    drawModalBackdrop(0.50f);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 winSz(std::min(820.0f, vp->Size.x - 64.0f), std::min(560.0f, vp->Size.y - 80.0f));
    ImGui::SetNextWindowSize(winSz, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - winSz.x) * 0.5f,
                                   vp->Pos.y + (vp->Size.y - winSz.y) * 0.5f), ImGuiCond_Appearing);
    if (!ImGui::Begin("Polyglot Language Pack (26 Languages — Free in Trial)", &showLanguagesModal_)) {
        ImGui::End();
        return;
    }
    if (ImGui::SmallButton("Rescan Compilers / Runtimes")) {
        languagePack_.probeInstalled(opCoordinator_, &pulse_);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("All language support, syntax highlighting & starter snippets are unlocked in Trial mode.");
    ImGui::Separator();

    if (ImGui::BeginTable("##zd_lang_tbl", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("Language", ImGuiTableColumnFlags_WidthFixed, 140.0f);
        ImGui::TableSetupColumn("Compiler / Runtime", ImGuiTableColumnFlags_WidthFixed, 140.0f);
        ImGui::TableSetupColumn("LSP", ImGuiTableColumnFlags_WidthFixed, 150.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 78.0f);
        ImGui::TableSetupColumn("Snippet", ImGuiTableColumnFlags_WidthFixed, 86.0f);
        ImGui::TableHeadersRow();
        for (const auto& l : languagePack_.languages()) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(l.displayName.c_str());
            ImGui::TableSetColumnIndex(1); ImGui::TextDisabled("%s", l.compilerOrRuntime.c_str());
            ImGui::TableSetColumnIndex(2); ImGui::TextDisabled("%s", l.lspServer.c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::TextColored(l.installed ? palette::emeraldVec() : palette::ashVec(),
                               l.installed ? "Installed" : "Missing");
            ImGui::TableSetColumnIndex(4);
            if (ImGui::SmallButton(("Copy##ls_" + l.id).c_str())) {
                ImGui::SetClipboardText(l.starterSnippet.c_str());
                pushToast("Copied " + l.displayName + " starter snippet", ToastKind::Success);
            }
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

} // namespace zd::ui
