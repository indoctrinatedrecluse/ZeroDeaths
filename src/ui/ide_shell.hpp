// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "ai/acp_session.hpp"
#include "ai/chat_history.hpp"
#include "ai/ghost_completer.hpp"
#include "ai/http_client.hpp"
#include "ai/mcp_router.hpp"
#include "ai/model_router.hpp"
#include "ai/secret_vault.hpp"
#include "build/cmake_project_provider.hpp"
#include "cpp/cpp_tools.hpp"
#include "debug/dap_client.hpp"
#include "diff/diff_engine.hpp"
#include "docs/doc_preview.hpp"
#include "events/event_hub.hpp"
#include "ext/lua_plugin_host.hpp"
#include "ext/plugin_registry.hpp"
#include "extensions/abi_guard.hpp"
#include "extensions/actions_studio.hpp"
#include "extensions/ai_chat_suite.hpp"
#include "extensions/architecture_map.hpp"
#include "extensions/bench_tracker.hpp"
#include "extensions/binary_size_analyzer.hpp"
#include "extensions/bookmark_manager.hpp"
#include "extensions/breadcrumbs.hpp"
#include "extensions/build_matrix.hpp"
#include "extensions/build_optimizer.hpp"
#include "extensions/clipboard_ring.hpp"
#include "extensions/cmake_graph.hpp"
#include "extensions/code_minimap.hpp"
#include "extensions/compiler_explorer.hpp"
#include "extensions/coverage.hpp"
#include "extensions/crashdump_analyzer.hpp"
#include "extensions/dep_matrix.hpp"
#include "extensions/diff_history.hpp"
#include "extensions/doc_generator.hpp"
#include "extensions/docs_browser.hpp"
#include "extensions/env_profiles.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/fault_timeline.hpp"
#include "extensions/file_timeline.hpp"
#include "extensions/format_studio.hpp"
#include "extensions/fuzz_lab.hpp"
#include "extensions/git_heatmap.hpp"
#include "extensions/hex_viewer.hpp"
#include "extensions/include_manager.hpp"
#include "extensions/issues_tracker.hpp"
#include "extensions/keybind_manager.hpp"
#include "extensions/language_pack.hpp"
#include "extensions/layout_presets.hpp"
#include "extensions/license_checker.hpp"
#include "extensions/log_viewer.hpp"
#include "extensions/mem_regs_inspector.hpp"
#include "extensions/merge_resolver.hpp"
#include "extensions/mission_runner.hpp"
#include "extensions/package_bridge.hpp"
#include "extensions/pipeline_runner.hpp"
#include "extensions/preprocessor.hpp"
#include "extensions/pr_studio.hpp"
#include "extensions/profiler_flame.hpp"
#include "extensions/project_health.hpp"
#include "extensions/regex_lab.hpp"
#include "extensions/rest_client.hpp"
#include "extensions/scratchpad.hpp"
#include "extensions/shader_preview.hpp"
#include "extensions/snippet_manager.hpp"
#include "extensions/socket_monitor.hpp"
#include "extensions/sqlite_browser.hpp"
#include "extensions/static_analysis.hpp"
#include "extensions/struct_layout.hpp"
#include "extensions/symbol_inspector.hpp"
#include "extensions/task_runner.hpp"
#include "extensions/telemetry_strip.hpp"
#include "extensions/test_adapters.hpp"
#include "extensions/theme_studio.hpp"
#include "extensions/todo_scanner.hpp"
#include "extensions/triage.hpp"
#include "extensions/wasm_extension_host.hpp"
#include "extensions/workspace_hud.hpp"
#include "extras/extras_toolkit.hpp"
#include "intel/ast_grep_client.hpp"
#include "intel/scip_index.hpp"
#include "licensing/license_manager.hpp"
#include "lsp/clangd_bridge.hpp"
#include "preservation/preservation_service.hpp"
#include "process/session_manager.hpp"
#include "quality/quality_tools.hpp"
#include "resolver/operation_coordinator.hpp"
#include "search/workspace_search.hpp"
#include "toolchains/inventory.hpp"
#include "ui/welcome_screen.hpp"
#include "updater/auto_updater.hpp"
#include "vcs/workspace_manager.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class Workbench;
struct ImDrawList;
struct ImVec2;

namespace zd::ui {

enum class SidebarView {
    Explorer,
    Build,
    Vcs,
    Intel,
    Debug,
    Ai,
    Extras,
    Toolchain,
    Extensions
};

enum class BottomTab {
    Terminal,
    Problems,
    Diff,
    Tests,
    DebugConsole,
    Notifications
};

struct ShellRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

/// Consolidated Skull-and-Bones IDE Shell wrapping Ned's multi-tab editor core:
/// - Frameless custom Windows title bar with working Min / Max / Close & Win11 snap
/// - Left Activity Rail (vector glyphs + crimson indicator + bottom Terminal prompt icon)
/// - Collapsible & resizable Left Sidebar Drawer (Explorer, Build, VCS, Intel, Debug, AI, Extras, Toolchain)
/// - Center cavity for Ned's editor tabs OR the embedded Zero Deaths Welcome Screen
/// - Collapsible & resizable Bottom Drawer (Terminal/Sessions, Problems, Diff & Merge, Tests & Sanitizers)
/// - Bottom Status Bar with mini skull, VCS mode, preset, error/warning counts, tool dots
class IdeShell {
  public:
    IdeShell(Workbench& workbench,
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
             zd::ext::PluginRegistry& plugins);
    ~IdeShell();

    void setWorkspaceRoot(const std::filesystem::path& root);

    /// Workspace-local executable content (Lua/WASM plugins, pipelines, env profiles,
    /// extension manifests) only loads after explicit per-workspace opt-in.
    bool isWorkspaceTrusted() const { return workspaceTrusted_; }
    void trustCurrentWorkspace(bool trusted);

    void saveState() const;
    void loadState();
    void refreshToolchain();
    void pollBackgroundState();
    void openFileAtLocation(const std::filesystem::path& file, int line1, int col1);

    /// Computes and caches the exact center editor rect before `workbench.render()`.
    void updateLayout();
    ShellRect centerRect() const { return centerRect_; }
    /// Returns the left-half rect when side-by-side Live Preview is open, otherwise centerRect_.
    ShellRect editorRect() const;

    // Unsaved-changes safety hooks (AI auto-saved edits matching disk never trigger warnings)
    static bool isBufferModifiedVsDisk(const std::filesystem::path& path, const std::string& bufferText);
    int confirmCloseTab(const std::string& path, const std::string& bufferText);
    std::string takePendingCloseTabPath(int* outAction);
    void syncOpenTabSnapshot(const std::vector<std::pair<std::string, std::string>>& tabs);
    bool consumeSaveAllRequest();
    bool requestExitWithSafetyPrompt();
    bool shouldForceExit() const { return forceExitApproved_; }

    /// Renders all shell chrome (title bar, activity rail, sidebar, bottom drawer, status bar, welcome, modals).
    void render();

    void selectSidebar(SidebarView view);
    void openBottomTab(BottomTab tab);
    void toggleSidebar() { sidebarOpen_ = !sidebarOpen_; }
    void toggleBottomDrawer() { bottomOpen_ = !bottomOpen_; }
    void toggleSettings() { showSettings_ = !showSettings_; }
    void openCommandPalette(const char* initialPrefix = "");
    void triggerBuild();
    void triggerBuildAndRun();
    void triggerConfigure();
    void triggerTest();
    void triggerRunSelectedTarget();
    void triggerStartDebugging(bool useBreakpoints);
    void triggerStopDebugging();
    void addBreakpointAtCaret();
    void toggleBreakpointAtCaret();
    int hasBreakpointAtLine(const std::string& path, int line1) const;
    void toggleBreakpointAtLine(const std::string& path, int line1);
    void openBreakpointConditionEditor(const std::string& path, int line1);
    bool isExecutionLine(const std::string& path, int line1) const;
    void triggerFormatActiveFile();
    void triggerTidyActiveFile();
    void syncAllBreakpoints();
    void launchNewShell();
    void launchCommandInTerminal(const std::string& label,
                                 const std::string& executable,
                                 const std::vector<std::string>& args,
                                 bool autoTui = false);
    void runSingleFile(const std::filesystem::path& filePath, bool withSanitizers = false);
    void debugSingleFile(const std::filesystem::path& filePath);
    void previewCppTransform(const std::filesystem::path& filePath, bool assembly);
    void switchHeaderSourceActive(const std::filesystem::path& fromFile = {});
    void refreshVcs();
    void openDiffForFile(const std::string& relativePath);
    void openCommitDiff(const std::string& commitId);
    void renderFileContextMenu(const std::filesystem::path& fullPath);

    unsigned int logoTexture = 0;

  private:
    struct UnifiedProblem {
        std::string origin;   // "build" or "clangd"
        std::string severity; // "error", "warning", "info", "hint"
        std::string file;
        int line = 1;
        int column = 1;
        std::string code;
        std::string message;
    };

    void handleShortcuts();
    void renderSplitters();
    std::vector<UnifiedProblem> collectAllProblems() const;
    void renderTitleBar();
    void renderActivityRail();
    void renderSidebarDrawer();
    void renderBottomDrawer();
    void renderStatusBar();
    void renderAboutModal();
    void renderCommandPaletteModal();
    void renderSnippetsModal();
    void renderTasksModal();
    void renderBookmarksModal();
    void renderTodosModal();
    void renderThemesModal();
    void renderKeybindsModal();
    void renderIncludesModal();
    void renderEnvProfilesModal();
    void renderLicenseModal();
    void renderHexViewerModal();
    void renderScratchpadModal();
    void renderBreadcrumbsModal();
    void renderRegexLabModal();
    void renderLayoutsModal();
    void renderTimelineModal();
    void renderPackageBridgeModal();
    void renderTestAdaptersModal();
    void renderCompilerExplorerModal();
    void renderCrashDumpModal();
    void renderDocGenModal();
    void renderTelemetryModal();
    void renderBloatModal();
    void renderFormatStudioModal();
    void renderCMakeGraphModal();
    void renderClipboardRingModal();
    void renderHealthAuditModal();
    void renderDocsBrowserModal();
    void startAsyncTestDiscovery();
    void runCompilerExplorer(zd::extensions::CompilerViewMode mode);
    void applyLayoutPreset(const zd::extensions::LayoutPreset& p);
    void startAsyncTimelineLoad();
    void startAsyncIncludeScan();
    void startAsyncLicenseScan();
    void openHexFile(const std::filesystem::path& filePath, std::uint64_t offset = 0);
    void applyThemeToImGui(const zd::extensions::ThemePreset& t);
    void startAsyncTodoScan();
    void runTaskEntry(const zd::extensions::TaskEntry& task);
    void insertSnippetIntoEditor(const zd::extensions::SnippetEntry& s);
    void renderBreakpointConditionModal();
    void renderSettingsModal();
    void renderToasts();
    void renderWorkspaceTrustModal();
    bool isExeProvidedScript(const std::filesystem::path& scriptPath) const;

    enum class ToastKind { Info, Success, Warning, Error };
    void pushToast(const std::string& text, ToastKind kind = ToastKind::Info);

    // Sidebar view renderers
    void renderSidebarExplorer();
    void renderSidebarBuild();
    void renderSidebarVcs();
    void startAsyncActionsRefresh();
    void startAsyncActionsJobs(std::int64_t runId);
    void startAsyncActionsCancel(std::int64_t runId);
    void startAsyncActionsRerun(std::int64_t runId, bool failedOnly);
    void startAsyncGhInstall();
    void renderGhInstallPromptModal();
    void renderPrStudioModal();
    void renderIssuesModal();
    void renderSymbolInspectorModal();
    void renderBenchTrackerModal();
    void renderRestClientModal();
    void renderMinimapModal();
    void renderGitHeatmapModal();
    void renderDepMatrixModal();
    void renderLogViewerModal();
    void renderWorkspaceHudModal();
    void renderEditorDiffCanvas();
    void renderLivePreviewPane();
    void renderUnsavedChangesModal();
    void renderFileOpModal();
    void exportDiagnosticsBundle();
    void launchAiInIsolatedWorkspace();
    void triggerLspGotoDef();
    void triggerLspGotoRef();
    void triggerLspHover();
    void triggerLspRestart();
    void openRenameSymbolAtCaret();
    void renderRenameSymbolModal();
    void triggerGhostCompletion();
    void tickGhostCompletion();
    void renderGhostTextOverlay();
    void openNewMissionWithGoal(const std::string& title,
                                const std::string& goalPrompt,
                                const std::string& seedRelFile = {});
    void launchMissionFromUi();
    void tickMissions();
    void renderMissionsModal();
    void renderMemRegsModal();
    void renderFaultTimelineModal();
    void renderBuildOptModal();
    void tickPipelines();
    void renderPipelinesModal();
    void renderSqliteBrowserModal();
    void renderSocketMonitorModal();
    void renderDiffHistoryModal();
    void renderShaderPreviewModal();
    void renderStructLayoutModal();
    void renderProfilerFlameModal();
    void renderStaticAnalysisModal();
    void renderCoverageModal();
    void renderAbiGuardModal();
    void renderPreprocessorModal();
    void renderFuzzLabModal();
    void renderMergeResolverModal();
    void renderBuildMatrixModal();
    void renderTriageModal();
    void openArchMapCanvas(zd::extensions::MapLens lens = zd::extensions::MapLens::Architecture);
    void rebuildArchMapGraph();
    void fitArchMapView();
    void renderArchMapCanvas();
    void openLiveDocPreview(const std::filesystem::path& filePath);
    void closeLiveDocPreview();
    void runSupportedScriptFile(const std::filesystem::path& filePath);
    void openFileDiffOnCanvas(const std::string& pathOrRel,
                              const std::string& beforeOpt = {},
                              const std::string& afterOpt = {});
    void openMultiDiffOnCanvas(const std::string& title,
                               std::vector<zd::diff::FileDiffDocument> docs,
                               bool showAll = true);
    void openAiReviewAllOnCanvas(const zd::ai::ChatBubbleMessage& msg);
    void renderApiKeyVaultModal();
    void renderAiHistoryModal();
    void renderLicenseManagerModal();
    void renderUpdaterModal();
    void renderLanguagesModal();
    void drawLicenseBadge(ImDrawList* dl, ImVec2 center, bool compact = false) const;
    void startAsyncUpdateCheck(bool manual);
    void loadWorkspaceAiHistory();
    void saveActiveAiChat();
    void startNewAiChat();
    void probeAllCliAgents();
    void openUrlInBrowser(const std::string& url);
    void renderSidebarIntel();
    void renderSidebarDebug();
    void renderSidebarAi();
    void renderSidebarExtras();
    void renderSidebarToolchain();
    void renderSidebarExtensions();

    // Bottom drawer tab renderers
    void renderBottomTerminal();
    void renderBottomProblems();
    void renderBottomDiff();
    void renderBottomTests();
    void renderBottomDebugConsole();
    void renderBottomNotifications();
    void redirectPulseEvent(const zd::events::PulseEvent& ev);
    std::string pulseRedirectLabel(const zd::events::PulseEvent& ev) const;
    bool closeTopModal();
    void runConflictAnalysis();
    void publishExtensionSummary();
    void publishExtensionScanDiagnostics();
    void publishToolchainDiagnostics();
    void publishResolveDiagnostics();
    void reloadLuaPlugins(bool userInitiated);
    std::filesystem::path findZdResolveSidecar() const;
    void refreshDebugStoppedState(std::int64_t threadId);
    void refreshScopesAndWatches(std::int64_t frameId);
    std::vector<zd::core::BuildTarget> executableTargets() const;
    int activeExecutableTargetIndex() const;

    Workbench& workbench_;
    WelcomeScreen& welcome_;
    zd::process::SessionManager& sessions_;
    zd::build::CMakeProjectProvider& cmake_;
    zd::preservation::PreservationService& preservation_;
    zd::debug::DapClient& dap_;
    zd::vcs::WorkspaceManager& vcs_;
    zd::intel::AstGrepClient& astGrep_;
    zd::intel::ScipIndex& scip_;
    zd::ai::ModelRouter& aiRouter_;
    zd::ai::McpRouter& mcp_;
    zd::ai::AcpSessionManager& acp_;
    zd::ext::PluginRegistry& plugins_;

    // Layout state (pane resizes strictly capped to ±30% of original defaults)
    static constexpr float kTitleBarH = 50.0f;
    static constexpr float kRailW = 58.0f;
    static constexpr float kStatusBarH = 36.0f;
    static constexpr float kDefaultSidebarW = 345.0f;
    static constexpr float kMinSidebarW = kDefaultSidebarW * 0.70f;
    static constexpr float kMaxSidebarW = kDefaultSidebarW * 1.30f;
    static constexpr float kDefaultBottomH = 240.0f;
    static constexpr float kMinBottomH = kDefaultBottomH * 0.70f;
    static constexpr float kMaxBottomH = kDefaultBottomH * 1.30f;
    bool sidebarOpen_ = true;
    bool bottomOpen_ = false;
    bool draggingSidebarSplitter_ = false;
    bool draggingBottomSplitter_ = false;
    float sidebarW_ = kDefaultSidebarW;
    float bottomH_ = kDefaultBottomH;
    SidebarView activeSidebar_ = SidebarView::Explorer;
    BottomTab activeBottom_ = BottomTab::Terminal;
    ShellRect centerRect_{};

    // Modals
    bool showAbout_ = false;
    bool showCmdPalette_ = false;
    bool showSettings_ = false;
    bool formatOnSave_ = false;
    bool showToasts_ = true;

    struct ToastItem {
        std::string text;
        ToastKind kind = ToastKind::Info;
        double createdAt = 0.0;
        double duration = 4.0;
    };
    std::vector<ToastItem> toasts_;

    // Shared workspace / toolchain state
    std::filesystem::path workspaceRoot_;
    bool workspaceTrusted_ = false;
    bool showWorkspaceTrustModal_ = false;
    std::string workspaceTrustDeclinedKey_;
    std::vector<std::string> workspaceTrustItems_;
    zd::lsp::ToolchainReport toolchain_;
    std::string statusMessage_;
    int selectedPresetIndex_ = 0;
    int selectedTargetIndex_ = 0;
    std::uint64_t selectedSessionId_ = 0;
    std::uint64_t lastHandledConfigureSid_ = 0;
    std::uint64_t lastHandledBuildSid_ = 0;
    std::uint64_t lastTidySid_ = 0;
    std::uint64_t lastHandledTidySid_ = 0;
    std::uint64_t lastFormatSid_ = 0;
    std::uint64_t lastHandledFormatSid_ = 0;
    std::uint64_t lastTestSid_ = 0;
    std::uint64_t lastHandledTestSid_ = 0;
    std::string pendingFormatFile_;
    std::string pendingFormatOriginal_;
    int pendingFormatRow_ = 0;
    int pendingFormatCol_ = 0;
    char newFileBuf_[128]{};
    char aiModelOverrideBuf_[128]{};
    int pulseCategoryFilter_ = -1; // -1 = All
    char pulseFilterBuf_[128]{};
    bool pulseShowResolved_ = true;
    zd::events::EventHub pulse_;
    zd::toolchains::ToolchainInventory toolchainInv_;
    zd::extensions::ExtensionManager extManager_;
    zd::extensions::SnippetManager snippetManager_;
    zd::extensions::TaskRunner taskRunner_;
    zd::extensions::BookmarkManager bookmarkManager_;
    zd::extensions::TodoScanner todoScanner_;
    zd::extensions::ThemeStudio themeStudio_;
    zd::extensions::KeybindManager keybindManager_;
    zd::extensions::IncludeManager includeManager_;
    zd::extensions::EnvProfileManager envProfiles_;
    zd::extensions::LicenseChecker licenseChecker_;
    zd::extensions::HexViewer hexViewer_;
    zd::extensions::ScratchpadManager scratchpad_;
    zd::extensions::BreadcrumbsExtension breadcrumbsExt_;
    zd::extensions::RegexLab regexLab_;
    zd::extensions::LayoutPresetManager layoutPresets_;
    zd::extensions::FileTimeline fileTimeline_;
    zd::extensions::PackageBridge packageBridge_;
    zd::extensions::TestFrameworkAdapter testAdapters_;
    zd::extensions::CompilerExplorerBridge compilerExplorer_;
    zd::extensions::CrashDumpAnalyzer crashDumpAnalyzer_;
    zd::extensions::DocGenerator docGenerator_;
    zd::extensions::ActionsStudio actionsStudio_;
    zd::extensions::AiChatSuite aiChatSuite_;
    zd::extensions::LanguagePack languagePack_;
    zd::licensing::LicenseManager licenseMgr_;
    zd::updater::AutoUpdater autoUpdater_;
    bool showLicenseModalMgr_ = false;
    bool showUpdaterModal_ = false;
    bool showLanguagesModal_ = false;
    char licKeyBuf_[128]{};
    char licUserBuf_[128]{};
    char licPassBuf_[128]{};
    bool licKeyRevealed_ = false;
    bool licInitialized_ = false;
    std::string licFeedbackMsg_;
    bool licFeedbackOk_ = false;
    std::optional<std::future<zd::licensing::LicenseOpResult>> pendingLicOp_;
    zd::updater::UpdateInfo updateInfo_;
    std::optional<std::future<zd::updater::UpdateInfo>> pendingUpdateCheck_;
    zd::updater::DownloadProgress updateDownload_;
    std::optional<std::future<bool>> pendingUpdateDownload_;
    bool startupUpdateChecked_ = false;
    bool aiAutoSave_ = true;
    zd::extensions::PrStudio prStudio_;
    zd::extensions::IssuesTracker issuesTracker_;
    zd::extensions::SymbolInspector symbolInspector_;
    zd::extensions::BenchTracker benchTracker_;
    zd::extensions::RestClient restClient_;
    zd::extensions::CodeMinimap codeMinimap_;
    zd::extensions::GitHeatmap gitHeatmap_;
    zd::extensions::DepMatrixAnalyzer depMatrix_;
    zd::extensions::LogViewer logViewer_;
    zd::extensions::WorkspaceHud workspaceHud_;
    zd::extensions::DocsBrowser docsBrowser_;
    zd::extensions::TelemetryStrip telemetryStrip_;
    zd::extensions::BinarySizeAnalyzer binarySizeAnalyzer_;
    zd::extensions::FormatStudio formatStudio_;
    zd::extensions::CMakeGraphInspector cmakeGraph_;
    zd::extensions::ClipboardRing clipboardRing_;
    zd::extensions::ProjectHealthAudit healthAudit_;
    zd::extensions::WasmExtensionHost wasmHost_;
    char extFilterBuf_[128]{};
    int extKindFilter_ = 0; // 0=All, 1=Feature/UI, 2=Tool/Build, 3=Analyzer, 4=Core/SDK
    bool graphCompactMode_ = true;
    zd::ext::LuaPluginHost luaHost_;
    std::vector<zd::ext::LuaScriptManifest> discoveredLuaPlugins_;
    bool extensionsSummaryPublished_ = false;
    bool showSnippetsModal_ = false;
    bool showTasksModal_ = false;
    bool showBookmarksModal_ = false;
    bool showTodosModal_ = false;
    bool showThemesModal_ = false;
    bool showKeybindsModal_ = false;
    bool showIncludesModal_ = false;
    bool showEnvModal_ = false;
    bool showLicenseModal_ = false;
    bool showHexModal_ = false;
    bool showScratchpadModal_ = false;
    bool showBreadcrumbsModal_ = false;
    bool showRegexLabModal_ = false;
    bool showLayoutsModal_ = false;
    bool showTimelineModal_ = false;
    bool showPkgModal_ = false;
    bool showTestAdaptersModal_ = false;
    bool showExplorerModal_ = false;
    bool showCrashDumpModal_ = false;
    bool showDocGenModal_ = false;
    bool showTelemetryModal_ = false;
    bool showBloatModal_ = false;
    bool showFormatStudioModal_ = false;
    bool showCMakeGraphModal_ = false;
    bool showClipboardRingModal_ = false;
    bool showHealthAuditModal_ = false;
    bool showDocsBrowserModal_ = false;
    char docsFilterBuf_[128]{};
    int docsCatIdx_ = 0;
    std::string selectedDocId_;
    char keybindFilterBuf_[128]{};
    int keybindCatIdx_ = 0;
    int vcsActiveTab_ = 0; // 0=Changes, 1=Graph, 2=Branches, 3=Spaces, 4=Undo, 5=Actions
    bool showGhInstallPrompt_ = false;
    bool showPrStudioModal_ = false;
    bool showIssuesModal_ = false;
    bool showSymbolInspectorModal_ = false;
    bool showBenchTrackerModal_ = false;
    bool showRestClientModal_ = false;
    bool showMinimapModal_ = false;
    bool showGitHeatmapModal_ = false;
    bool showDepMatrixModal_ = false;
    bool showLogViewerModal_ = false;
    bool showWorkspaceHudModal_ = false;
    bool showApiKeyVaultModal_ = false;
    bool showAiHistoryModal_ = false;

    // AI Chat Suite state (left pane: 0=AI Chat, 1=Antigravity, 2=Qoder, 3=Copilot)
    int activeAiTab_ = 0;
    bool aiUnrestrictedMode_[4]{false, false, false, false}; // YOLO / Turbo / Auto
    std::string aiSelectedProviderId_ = "gemini";
    std::string aiSelectedModel_;
    std::unordered_map<std::string, std::vector<std::string>> aiLiveModels_; // [live] discovered models per provider
    std::unordered_map<std::string, std::string> aiVaultStatus_;
    std::unordered_map<std::string, std::array<char, 256>> aiKeyDrafts_;
    std::unordered_map<std::string, std::array<char, 256>> aiEndpointDrafts_;
    std::unordered_map<std::string, bool> aiKeyRevealed_;
    bool aiVaultInitialized_ = false;
    std::optional<std::future<zd::ai::AiHttpClient::ModelsDiscoveryResult>> pendingModelProbe_;
    std::string pendingModelProbeProvider_;

    // Subscription CLI agent status & manual path overrides
    std::unordered_map<std::string, zd::extensions::CliAgentStatus> cliAgentStatus_;
    std::unordered_map<std::string, std::string> cliManualPaths_;
    std::unordered_map<std::string, bool> cliTosAcked_;
    bool cliAgentsProbed_ = false;

    // Workspace-scoped persistent chat history
    zd::ai::ChatHistoryStore chatHistoryStore_;
    std::string currentWsHistoryKey_;
    zd::ai::ChatSessionDoc activeChatDoc_;
    std::vector<zd::ai::ChatArchiveMeta> archivedChats_;
    bool aiContextPopupOpen_ = false;

    // Industry-grade Editor Canvas Diff Viewer (Split / Inline + multi-file Review)
    bool showDiffCanvas_ = false;
    bool diffCanvasSplitMode_ = true;
    bool diffCanvasShowAll_ = true;
    std::string diffCanvasTitle_;
    std::vector<zd::diff::FileDiffDocument> diffCanvasDocs_;
    int diffCanvasSelectedIdx_ = 0;
    int diffCanvasScrollHunk_ = -1;
    bool diffCanvasNeedsScroll_ = false;
    std::unordered_set<std::string> acceptedHunkKeys_;

    // Side-by-side Live Preview state (Markdown & Redmine Textile only)
    bool showLivePreview_ = false;
    zd::docs::DocPreviewKind livePreviewKind_ = zd::docs::DocPreviewKind::None;
    std::filesystem::path livePreviewFile_;
    bool livePreviewSyncScroll_ = true;
    int livePreviewCachedVersion_ = -1;
    std::int64_t livePreviewCachedMtime_ = 0;
    int livePreviewTotalLines_ = 1;
    std::vector<zd::docs::PreviewBlock> livePreviewBlocks_;

    // Open-tab snapshot & unsaved-changes safety modal state
    std::vector<std::pair<std::string, std::string>> openTabSnapshot_;
    bool showUnsavedModal_ = false;
    bool unsavedModalForExit_ = false;
    std::vector<std::string> unsavedFilesList_;
    std::string pendingCloseTabPath_;
    std::string approvedCloseTabPath_;
    int approvedCloseTabAction_ = -1; // 0=save, 1=discard
    bool saveAllRequested_ = false;
    bool forceExitApproved_ = false;
    bool exitAfterSaveAll_ = false;
    int exitAfterSaveAllFrames_ = 0;

    // Explorer file-operation modal state (0=none, 1=rename, 2=duplicate, 3=delete)
    int fileOpKind_ = 0;
    bool showFileOpModal_ = false;
    std::filesystem::path fileOpTarget_;
    char fileOpNameBuf_[260]{};

    // Rename symbol (F2) & AI inline ghost-text completion state
    bool showRenameModal_ = false;
    std::string renameOldSymbol_;
    char renameNewBuf_[128]{};
    zd::ai::RenamePreview renamePreview_;
    std::optional<std::future<zd::ai::HttpResponse>> pendingGhost_;
    std::string ghostPath_;
    int ghostRow_ = -1;
    int ghostCol_ = -1;
    std::string ghostLinePrefix_;
    std::string ghostText_;

    // Autonomous Agent Worktree Mission Runner (zd.ai.missions)
    zd::extensions::MissionRunner missionRunner_;
    bool showMissionsModal_ = false;
    char missionTitleBuf_[128]{};
    char missionPromptBuf_[1024]{};
    char missionSeedFilesBuf_[256]{};
    int missionMaxRounds_ = 5;
    std::vector<std::future<bool>> activeMissionFutures_;

    // Interactive Architecture & Runtime Map (zd.ui.arch_map)
    zd::extensions::ArchitectureMap archMap_;
    bool showArchMapCanvas_ = false;
    zd::extensions::MapLens archMapLens_ = zd::extensions::MapLens::Architecture;
    zd::extensions::MapGraph archMapGraph_;
    char archMapFilterBuf_[128]{};
    std::string archMapSelectedNodeId_;
    int archMapDragNodeIdx_ = -1;
    int archMapCtxNodeIdx_ = -1;
    float archMapZoom_ = 1.0f;
    float archMapPanX_ = 0.0f;
    float archMapPanY_ = 0.0f;

    // Interactive Memory & Register Inspector (zd.debug.mem_regs)
    zd::extensions::MemRegsInspector memRegsInspector_;
    bool showMemRegsModal_ = false;
    char memExprBuf_[128]{};
    int memByteCount_ = 64;
    char memDumpInputBuf_[4096]{};
    char regsInputBuf_[4096]{};
    std::uint64_t memBaseAddr_ = 0;
    std::vector<std::uint8_t> memPrevBytes_;
    std::vector<std::uint8_t> memCurrBytes_;
    std::vector<bool> memDiffMask_;
    int memSelectedOffset_ = 0;
    std::vector<zd::extensions::RegisterSnapshot> memRegsSnapshots_;
    std::mutex memRegsMutex_;
    std::string memRegsPendingMem_;
    std::string memRegsPendingRegs_;

    // Fault Timeline & Self-Heal Fixer (zd.quality.fault_timeline)
    zd::extensions::FaultTimeline faultTimeline_;
    bool showFaultTimelineModal_ = false;
    char faultLogInputBuf_[8192]{};

    // C++ Header Optimizer & PCH/Unity Studio (zd.cpp.build_opt)
    zd::extensions::BuildOptimizer buildOptimizer_;
    bool showBuildOptModal_ = false;
    int buildOptPchThreshold_ = 3;
    zd::extensions::BuildOptReport buildOptReport_;

    // Multi-Step Automation Pipelines (zd.tasks.pipelines)
    zd::extensions::PipelineRunner pipelineRunner_;
    bool showPipelinesModal_ = false;
    int selectedPipelineIdx_ = 0;
    std::atomic<bool> pipelineCancelFlag_{false};
    std::optional<std::future<bool>> activePipelineFuture_;
    char pipelineNewStepLabel_[96]{};
    char pipelineNewStepExe_[128]{};
    char pipelineNewStepArgs_[256]{};

    // SQLite & Local Database Browser (zd.db.sqlite_browser)
    zd::extensions::SqliteBrowser sqliteBrowser_;
    bool showSqliteModal_ = false;
    char sqliteDbPathBuf_[320]{};
    char sqliteQueryBuf_[1024] = "SELECT type, name, sql FROM sqlite_master LIMIT 50;";
    zd::extensions::SqliteFileHeader sqliteHeader_;
    zd::extensions::SqliteQueryResult sqliteResult_;

    // Local Network, Port & Socket Monitor (zd.net.socket_monitor)
    zd::extensions::SocketMonitor socketMonitor_;
    bool showSocketModal_ = false;
    bool socketListenOnly_ = false;
    bool socketDevOnly_ = false;
    char socketFilterBuf_[128]{};
    std::vector<zd::extensions::SocketEntry> socketEntries_;

    // Git/JJ File History & Commit Diff (zd.vcs.diff_history)
    zd::extensions::DiffHistory diffHistory_;
    bool showDiffHistoryModal_ = false;
    char diffHistFileBuf_[320]{};
    std::vector<zd::extensions::CommitHistoryEntry> diffHistEntries_;
    int diffHistSelA_ = -1;
    int diffHistSelB_ = -1;
    std::string diffHistPatch_;

    // Shader Lab (zd.ui.shader_preview)
    zd::extensions::ShaderPreview shaderPreview_;
    bool showShaderModal_ = false;
    char shaderSourceBuf_[8192] =
        "#version 330 core\nuniform vec4 uColor;\nuniform float uIntensity;\nout vec4 FragColor;\nvoid main() {\n    FragColor = uColor * uIntensity;\n}\n";
    zd::extensions::ShaderAnalysis shaderAnalysis_;

    // Struct Padding & Memory Layout Visualizer (zd.ui.struct_layout)
    zd::extensions::StructLayoutAnalyzer structLayoutAnalyzer_;
    bool showStructLayoutModal_ = false;
    int structPackValue_ = 0;
    char structCodeBuf_[4096] =
        "struct Packet {\n    char tag;\n    double timestamp;\n    int id;\n    bool active;\n    void* payload;\n};\n";
    std::vector<zd::extensions::StructLayoutReport> structReports_;

    // Trace & Flamegraph Viewer (zd.ui.profiler_flame)
    zd::extensions::ProfilerFlameViewer flameViewer_;
    bool showFlameModal_ = false;
    char flamePathBuf_[320]{};
    zd::extensions::FlameReport flameReport_;

    // -----------------------------------------------------------------------
    // Batch 7: static analysis, coverage, ABI guard, preprocessor, fuzz lab,
    // merge resolver, build matrix, and diagnostic triage.
    // -----------------------------------------------------------------------
    zd::extensions::StaticAnalysisStudio staticAnalysis_;
    bool showStaticAnalysisModal_ = false;
    int staticAnalysisToolIdx_ = 0; // 0=clang-tidy, 1=cppcheck
    char staticAnalysisFileBuf_[320]{};
    char staticAnalysisBuildDirBuf_[320]{};
    char staticAnalysisChecksBuf_[256] = "bugprone-*,modernize-*";
    char staticAnalysisFixesPathBuf_[320]{};
    zd::extensions::StaticAnalysisReport staticAnalysisReport_;
    std::vector<zd::extensions::StaticTextReplacement> staticAnalysisFixReplacements_;
    zd::extensions::StaticFixPreview staticAnalysisFixPreview_;
    std::string staticAnalysisStatus_;

    zd::extensions::CoverageStudio coverageStudio_;
    bool showCoverageModal_ = false;
    char coverageReportPathBuf_[320]{};
    char coverageRunExeBuf_[320]{};
    char coverageRunArgsBuf_[512]{};
    char coverageDiffPathBuf_[320]{};
    char coverageExportPathBuf_[320]{};
    int coverageThreshold_ = 0;
    zd::extensions::CoverageReport coverageReport_;
    zd::extensions::DiffCoverageResult coverageDiffResult_;
    std::string coverageStatus_;

    zd::extensions::AbiGuard abiGuard_;
    bool showAbiGuardModal_ = false;
    char abiHeaderPathBuf_[320]{};
    char abiSymbolDumpPathBuf_[320]{};
    char abiBaselinePathBuf_[320]{};
    zd::extensions::AbiSnapshot abiCurrent_;
    zd::extensions::AbiSnapshot abiBaseline_;
    zd::extensions::AbiComparison abiComparison_;
    std::string abiStatus_;

    zd::extensions::PreprocessorExplorer preprocessor_;
    bool showPreprocessorModal_ = false;
    int preprocessorTab_ = 0;
    char preprocessorFileBuf_[320]{};
    char preprocessorCompilerBuf_[160] = "clang++";
    char preprocessorDefinesBuf_[512]{};
    char preprocessorExtraArgsBuf_[256]{};
    zd::extensions::PreprocessorAnalysis preprocessorAnalysis_;
    std::string preprocessorExpanded_;
    std::vector<std::string> preprocessorTrace_;
    zd::extensions::PreprocessorRunResult preprocessorRun_;
    std::string preprocessorStatus_;

    zd::extensions::FuzzLab fuzzLab_;
    bool showFuzzModal_ = false;
    int fuzzEngineIdx_ = 0; // 0=libfuzzer, 1=afl, 2=standalone
    int fuzzMaxTime_ = 30;
    char fuzzTargetExeBuf_[320]{};
    char fuzzTargetBinaryBuf_[320]{};
    char fuzzCorpusDirBuf_[320]{};
    char fuzzArtifactDirBuf_[320]{};
    char fuzzExtraArgsBuf_[256]{};
    char fuzzImportSourceBuf_[320]{};
    char fuzzScaffoldNameBuf_[128]{};
    char fuzzScaffoldSigBuf_[256]{};
    zd::extensions::FuzzRunResult fuzzRunResult_;
    std::vector<zd::extensions::FuzzTarget> fuzzTargets_;
    zd::extensions::CorpusStats fuzzCorpusStats_;
    std::vector<zd::extensions::FuzzCrash> fuzzCrashes_;
    std::string fuzzStatus_;

    zd::extensions::MergeResolver mergeResolver_;
    bool showMergeModal_ = false;
    char mergeFileBuf_[320]{};
    std::string mergeOriginal_;
    std::vector<zd::extensions::MergeConflictHunkInfo> mergeConflicts_;
    std::vector<zd::extensions::MergeChoice> mergeChoices_;
    std::string mergePreview_;
    zd::extensions::MergeVcsInfo mergeVcs_;
    bool mergeConfirmMark_ = false;
    std::string mergeStatus_;

    struct Batch7BuildPresetUi {
        bool enabled = true;
        char name[96] = {};
        char compiler[96] = {};
        int buildTypeIdx = 0; // 0=Debug, 1=Release, 2=RelWithDebInfo, 3=MinSizeRel
        int sanitizerIdx = 0; // 0=none, 1=asan, 2=ubsan, 3=tsan, 4=asan+ubsan
    };
    zd::extensions::BuildMatrixDashboard buildMatrix_;
    bool showBuildMatrixModal_ = false;
    std::vector<Batch7BuildPresetUi> buildMatrixPresets_;
    bool buildMatrixPresetsInitialized_ = false;
    char buildMatrixBuildRootBuf_[320]{};
    char buildMatrixExportPathBuf_[320]{};
    int buildMatrixSelectedCell_ = -1;
    int buildMatrixJobs_ = 2;
    bool buildMatrixDryRun_ = false;
    zd::extensions::BuildMatrixReport buildMatrixReport_;
    std::string buildMatrixStatus_;

    zd::extensions::DiagnosticTriage diagnosticTriage_;
    bool showTriageModal_ = false;
    char triageOutDirBuf_[320]{};
    int triageTailLines_ = 200;
    bool triageIncludeTools_ = true;
    bool triageIncludeSessionTail_ = true;
    bool triageIncludePulse_ = true;
    bool triageIncludeCrashes_ = true;
    zd::extensions::TriageBundleResult triageResult_;
    std::vector<zd::extensions::TriageToolVersion> triageTools_;
    std::string triageStatus_;

    // PR Studio state
    int prStateIdx_ = 0; // 0=open, 1=closed, 2=merged, 3=all
    int selectedPrNum_ = 0;
    std::vector<zd::extensions::PullRequestItem> prItems_;
    std::string prError_;
    std::string prDiffPreview_;
    char prCommentBuf_[512]{};
    std::optional<std::future<zd::extensions::PrListResult>> pendingPrList_;
    std::optional<std::future<zd::extensions::PrOpResult>> pendingPrOp_;

    // Issues Tracker state
    int issueStateIdx_ = 0; // 0=open, 1=closed, 2=all
    int selectedIssueNum_ = 0;
    std::vector<zd::extensions::GitHubIssue> issueItems_;
    std::string issueError_;
    char issueLabelFilterBuf_[64]{};
    char issueNewTitleBuf_[200]{};
    char issueNewBodyBuf_[1024]{};
    char issueNewLabelBuf_[64]{};
    char issueCommentBuf_[512]{};
    std::optional<std::future<zd::extensions::IssuesListResult>> pendingIssueList_;
    std::optional<std::future<zd::extensions::IssueOpResult>> pendingIssueOp_;

    // Symbol Inspector state
    char symPathBuf_[300]{};
    zd::extensions::BinaryInspectionReport symReport_;

    // Bench Tracker state
    char benchNameBuf_[128]{};
    double benchValueMs_ = 0.0;
    char benchJsonPathBuf_[300]{};

    // REST Client state
    int restMethodIdx_ = 0;
    char restNameBuf_[128]{};
    char restUrlBuf_[512]{};
    char restHeadersBuf_[1024]{};
    char restBodyBuf_[4096]{};
    zd::extensions::RestResponse restLastResp_;
    std::optional<std::future<zd::extensions::RestResponse>> pendingRestResp_;

    // Minimap state
    zd::extensions::MinimapSnapshot minimapSnap_;
    std::string minimapLastPath_;
    int minimapLastVersion_ = -1;

    // Git Heatmap state
    zd::extensions::GitHeatmapReport heatmapReport_;
    std::optional<std::future<zd::extensions::GitHeatmapReport>> pendingHeatmap_;

    // Dependency Matrix state
    zd::extensions::DepMatrixReport depMatrixReport_;
    std::optional<std::future<zd::extensions::DepMatrixReport>> pendingDepMatrix_;

    // Log Viewer state
    char logPathBuf_[300]{};
    char logFilterBuf_[128]{};
    int logMinLevel_ = 0; // 0=All, 1=Info+, 2=Warn+, 3=Error+
    zd::extensions::LogLoadResult logResult_;

    // Workspace HUD state
    zd::extensions::WorkspaceHudReport hudReport_;
    std::optional<std::future<zd::extensions::WorkspaceHudReport>> pendingHudScan_;
    std::string cachedGhExe_;
    std::vector<zd::extensions::WorkflowRun> actionRuns_;
    std::string actionRunsError_;
    bool actionRunsLoaded_ = false;
    std::int64_t selectedActionRunId_ = 0;
    int actionFilterIdx_ = 0; // 0=All, 1=Active, 2=Failed
    std::optional<std::future<zd::extensions::ActionsFetchResult>> pendingActionRuns_;
    std::optional<std::future<zd::extensions::ActionsJobsResult>> pendingActionJobs_;
    std::optional<std::future<zd::extensions::ActionsOpResult>> pendingActionOp_;
    char bloatInputBuf_[4096]{};
    zd::extensions::BloatReport bloatReport_;
    zd::extensions::ClangFormatConfig formatConfig_;
    zd::extensions::CMakeGraphReport cmakeGraphReport_;
    char clipFilterBuf_[128]{};
    double lastClipPollTime_ = 0.0;
    zd::extensions::HealthAuditReport healthReport_;
    std::vector<zd::extensions::DiscoveredTestCase> discoveredTests_;
    std::optional<std::future<std::vector<zd::extensions::DiscoveredTestCase>>> pendingTestDiscovery_;
    int explorerOptIdx_ = 1; // 0=-O0, 1=-O2, 2=-O3
    char crashDumpPathBuf_[260]{};
    char crashLogBuf_[2048]{};
    std::string crashFormat_;
    std::uint64_t crashSizeBytes_ = 0;
    std::vector<zd::extensions::CrashFrame> crashFrames_;
    char docSigBuf_[256]{};
    std::string docGenerated_;
    char regexPatternBuf_[256]{};
    char regexReplaceBuf_[256]{};
    char regexInputBuf_[2048]{};
    bool regexCaseSensitive_ = true;
    zd::extensions::RegexLabResult regexResult_;
    char layoutNameBuf_[128]{};
    std::vector<zd::extensions::FileTimelineEntry> timelineEntries_;
    std::string timelineFile_;
    std::optional<std::future<std::vector<zd::extensions::FileTimelineEntry>>> pendingTimeline_;
    zd::extensions::PackageManifestReport pkgReport_;
    zd::extensions::IncludeReport includeReport_;
    std::optional<std::future<zd::extensions::IncludeReport>> pendingIncludeScan_;
    char envNameBuf_[128]{};
    char envVarKeyBuf_[128]{};
    char envVarValBuf_[256]{};
    zd::extensions::LicenseReport licenseReport_;
    std::optional<std::future<zd::extensions::LicenseReport>> pendingLicenseScan_;
    char hexPathBuf_[260]{};
    zd::extensions::HexPage hexPage_;
    std::string activeNoteId_;
    bool scratchpadNewNote_ = false;
    char noteTitleBuf_[128]{};
    char noteBodyBuf_[4096]{};
    char taskFilterBuf_[128]{};
    char taskLabelBuf_[128]{};
    char taskCmdBuf_[128]{};
    char taskArgsBuf_[256]{};
    char taskKindBuf_[32] = "shell";
    bool taskAutoTui_ = false;
    char bmFilterBuf_[128]{};
    char bmLabelBuf_[128]{};
    int todoTagFilterIdx_ = 0;
    std::vector<zd::extensions::TodoItem> todoItems_;
    std::optional<std::future<std::vector<zd::extensions::TodoItem>>> pendingTodoScan_;
    char keybindEditBuf_[64]{};
    std::string editingKeybindId_;
    zd::extensions::ThemePreset customThemeDraft_;
    bool customThemeDraftInit_ = false;
    char snippetFilterBuf_[128]{};
    int snippetLangIdx_ = 0;
    std::string selectedSnippetId_;
    char snippetTitleBuf_[128]{};
    char snippetPrefixBuf_[64]{};
    char snippetDescBuf_[256]{};
    char snippetBodyBuf_[4096]{};
    std::vector<zd::extensions::WasmPluginInfo> discoveredWasmPlugins_;
    zd::extensions::ResolutionPlan lastPlan_;
    zd::resolver::OperationCoordinator opCoordinator_;
    std::vector<zd::lsp::TidyDiagnostic> tidyDiagnostics_;
    std::vector<zd::quality::TestCaseResult> ctestResults_;
    char commitMsgBuf_[512]{};
    bool showBpCondModal_ = false;
    std::string editBpFile_;
    int editBpLine_ = 1;
    bool editBpEnabled_ = true;
    char editBpCondBuf_[256]{};
    bool pendingRunAfterBuild_ = false;
    bool debugUseBreakpoints_ = true;
    bool debugStopOnEntry_ = false;
    bool debugPaused_ = false;
    std::int64_t activeThreadId_ = 0;
    std::int64_t activeFrameId_ = 0;
    std::string activeLaunchArgs_;
    char sessionInputBuf_[512]{};

    // Debug state (breakpoints, call stack, locals/variables, watch expressions, console)
    char bpFileBuf_[260]{};
    int bpLineInput_ = 1;
    char bpCondBuf_[128]{};
    char watchInputBuf_[256]{};
    char debugReplBuf_[512]{};
    std::vector<zd::debug::Breakpoint> breakpoints_;
    std::vector<std::string> watchExpressions_;
    mutable std::mutex dapEventsMutex_;
    std::vector<std::string> dapEvents_;
    std::vector<std::string> debugConsoleLines_;
    std::vector<zd::debug::ThreadInfo> debugThreads_;
    std::vector<zd::debug::StackFrameInfo> debugFrames_;
    std::vector<zd::debug::ScopeInfo> debugScopes_;
    std::unordered_map<std::int64_t, std::vector<zd::debug::VariableInfo>> debugVariables_;
    std::vector<zd::debug::WatchEntry> watchResults_;
    struct PendingJump {
        bool active = false;
        std::string file;
        int line = 1;
        int column = 1;
    };
    PendingJump pendingDebugJump_;
    std::string pausedFile_;
    int pausedLine_ = 0;

    // VCS / Diff state
    struct VcsSnapshot {
        std::vector<zd::vcs::WorkspaceInfo> workspaces;
        std::vector<zd::vcs::StatusEntry> status;
        std::vector<zd::vcs::LogEntry> log;
        std::vector<zd::vcs::LogEntry> graphLog;
        std::vector<zd::vcs::BranchInfo> branches;
        std::vector<zd::vcs::OpLogEntry> opLog;
    };
    std::optional<std::future<VcsSnapshot>> pendingVcsRefresh_;
    bool vcsRefreshRequested_ = false;
    std::unordered_map<std::string, std::string> vcsStatusBadgeMap_;
    std::vector<zd::vcs::WorkspaceInfo> workspaces_;
    std::vector<zd::vcs::StatusEntry> vcsStatus_;
    std::vector<zd::vcs::LogEntry> vcsLog_;
    std::vector<zd::vcs::LogEntry> vcsGraphLog_;
    std::vector<zd::vcs::BranchInfo> vcsBranches_;
    std::vector<zd::vcs::OpLogEntry> vcsOpLog_;
    std::string activeCommitDiffId_;
    std::string activeCommitDiffText_;
    char newBranchBuf_[128]{};
    char stashMsgBuf_[128]{};
    char newWsName_[128]{};
    int newWsRole_ = 1;
    zd::diff::DiffMode diffMode_ = zd::diff::DiffMode::LineDiff;
    std::string activeDiffRelPath_;
    std::vector<zd::diff::DiffHunk> activeHunks_;
    std::vector<zd::diff::ConflictBlock> activeConflicts_;
    std::vector<zd::diff::AstDiffEntry> activeAstDiff_;
    std::string activeDifftasticText_;

    // Terminal TUI state
    int selectedShellProfileIdx_ = 0;
    bool terminalTuiMode_ = false;
    bool terminalTuiFocused_ = false;

    // Workspace Search & Replace + Multiline transform state
    char searchQueryBuf_[512]{};
    char searchReplaceBuf_[512]{};
    char searchIncludeBuf_[128] = "*.cpp;*.hpp;*.h;*.c;*.cc;*.rs;*.md;*.txt;*.cmake";
    bool searchCaseSensitive_ = false;
    bool searchWholeWord_ = false;
    bool searchUseRegex_ = false;
    bool searchMultiline_ = false;
    zd::search::SearchReport searchReport_;
    char multilineScratchBuf_[4096]{};
    char wrapPrefixBuf_[64]{};
    char wrapSuffixBuf_[64]{};

    // C/C++ productivity state
    char newClassNameBuf_[128]{};
    char newClassNsBuf_[128]{};
    char newClassDirBuf_[128] = "src";
    std::filesystem::path pendingSingleBuildFile_;
    std::filesystem::path pendingSingleBuildExe_;
    bool pendingSingleDebug_ = false;
    std::uint64_t lastSingleBuildSid_ = 0;
    std::uint64_t lastHandledSingleBuildSid_ = 0;
    std::uint64_t lastPreviewSid_ = 0;
    std::uint64_t lastHandledPreviewSid_ = 0;
    std::string lastPreviewTitle_;
    std::string lastPreviewText_;
    bool showCppPreviewModal_ = false;

    // Explorer context menu / cached tree (eliminates per-frame filesystem I/O)
    struct CachedWorkspaceFile {
        std::filesystem::path fullPath;
        std::string fileName;
        std::string relPath;
        std::string relPathLower;
        std::string fastKey;
        const char* tag = "·";
        unsigned int tagColor = 0;
    };
    struct ExplorerTreeNode {
        std::string name;
        std::filesystem::path fullPath;
        std::string relPath;
        std::string fastKey;
        const char* tag = "·";
        unsigned int tagColor = 0;
        bool isDir = true;
        std::map<std::string, ExplorerTreeNode> dirs;
        std::vector<ExplorerTreeNode> files;
    };
    bool useEnhancedExplorer_ = true;
    char explorerFilterBuf_[128]{};
    std::filesystem::path contextMenuTargetFile_;
    std::vector<CachedWorkspaceFile> workspaceFileCache_;
    ExplorerTreeNode explorerTreeRoot_;
    bool explorerTreeDirty_ = true;
    std::string explorerLastFilter_;
    std::vector<UnifiedProblem> frameProblems_;
    std::string cachedIrExe_;
    std::string cachedGitExe_;
    std::string cppCachePath_;
    int cppCacheVersion_ = -1;
    std::vector<zd::cpp::OutlineSymbol> cppOutlineCache_;
    std::vector<zd::cpp::IncludeEntry> cppIncludesCache_;
    bool paletteNeedsFocus_ = false;
    int paletteSelectedIdx_ = 0;
    int paletteScopeIdx_ = 0; // 0=All, 1=Files, 2=Commands, 3=Extensions, 4=Symbols, 5=Git, 6=TUI
    std::string paletteLastQuery_;
    int problemSeverityFilter_ = -1; // -1=All, 0=Error, 1=Warning, 2=Info
    bool testsFailedOnly_ = false;
    std::string pendingDapStatus_;
    std::string acpWorkspaceCwd_;
    void refreshWorkspaceFileCache();
    void rebuildExplorerTree(const std::string& filterLower);

    // Intel / Quality state
    char patternBuf_[256]{};
    char replaceBuf_[256]{};
    char scipQueryBuf_[128]{};
    char sanitizerInputBuf_[2048]{};
    std::vector<zd::intel::AstMatch> astMatches_;
    std::vector<zd::quality::SanitizerReport> sanitizerReports_;

    // AI / ACP / MCP state
    bool preferLocal_ = false;
    char newAgentName_[128] = "agent-worker";
    char promptBuf_[2048]{};
    char mcpToolName_[128] = "zerodeaths.cmake.targets";
    char mcpArgsBuf_[512] = "{}";
    std::optional<std::future<zd::ai::HttpResponse>> pendingHttp_;
    zd::ai::ProviderKind pendingHttpKind_ = zd::ai::ProviderKind::OpenAiCompatible;
    std::string pendingHttpChatId_;
    std::string pendingHttpWsKey_;
    int prDiffPendingNum_ = 0;
    std::string lastHttpOutput_;
    std::string lastMcpOutput_;

    struct ChatEntry {
        bool isUser = false;
        std::string text;
    };
    mutable std::mutex aiChatMutex_;
    struct AcpPermissionCard {
        nlohmann::json rpcId;
        std::string title;
        std::string allowOptionId = "allow_once";
        std::string denyOptionId = "deny";
    };
    struct AcpUiEvent {
        enum class Kind { Info, Error, ToolCall, StreamChunk, TurnDone };
        Kind kind = Kind::Info;
        std::string title;
        std::string text;
        std::string targetPath;
    };
    std::vector<AcpPermissionCard> pendingAcpPermissions_;
    std::vector<AcpUiEvent> pendingAcpEvents_;
    std::vector<ChatEntry> aiChatHistory_;
    std::string acpSessionId_;
    int nextAcpReqId_ = 3;
    bool aiWaitingReply_ = false;
    bool aiStreamingBubbleOpen_ = false;
    std::string aiContextAttachment_;
    std::string aiContextLabel_;
    std::filesystem::path findZdAiSidecar() const;
    void startZdAiSidecar();
    void stopZdAiSidecar();

    // Extras / Command palette state
    std::vector<std::string> detectedBuildSystems_;
    std::vector<zd::extras::DocsetEntry> docsetIndex_;
    char cmdFilterBuf_[128]{};
    char docQueryBuf_[128]{};
    char dumpPathBuf_[260]{};
    char semgrepJsonBuf_[1024]{};
    std::vector<zd::extras::SemgrepFinding> semgrepFindings_;
};

} // namespace zd::ui
