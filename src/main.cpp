// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/acp_session.hpp"
#include "ai/mcp_router.hpp"
#include "ai/model_router.hpp"
#include "build/cmake_project_provider.hpp"
#include "core/crash_reporter.hpp"
#include "core/ide_state.hpp"
#include "debug/dap_client.hpp"
#include "ext/plugin_registry.hpp"
#include "intel/ast_grep_client.hpp"
#include "intel/scip_index.hpp"
#include "logging/logger.hpp"
#include "preservation/preservation_service.hpp"
#include "process/session_manager.hpp"
#include "ui/ide_shell.hpp"
#include "ui/theme.hpp"
#include "ui/welcome_screen.hpp"
#include "vcs/workspace_manager.hpp"

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "stb_image.h"
#include "workbench.h"
#ifdef _WIN32
#include "util/windows_window.h"
#endif

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <vector>

namespace {

unsigned int gTitlebarLogoTexture = 0;
zd::ui::ShellRect gCenterEditorRect{48.0f, 38.0f, 1100.0f, 620.0f};
zd::ui::IdeShell* gActiveShell = nullptr;

std::filesystem::path findIconFile(const std::filesystem::path& exeDir, const char* filename) {
    const std::vector<std::filesystem::path> candidates = {
        exeDir / "resources" / "icons" / filename,
        std::filesystem::path("resources") / "icons" / filename,
        exeDir / ".." / ".." / "resources" / "icons" / filename,
    };
    std::error_code ec;
    for (const auto& p : candidates) {
        if (std::filesystem::exists(p, ec)) {
            return p;
        }
    }
    return {};
}

void applyGlfwWindowIcons(GLFWwindow* window, const std::filesystem::path& exeDir) {
    std::vector<GLFWimage> images;
    std::vector<unsigned char*> allocations;
    for (const char* name : {"zerodeaths-32.png", "zerodeaths-16.png", "zerodeaths.png"}) {
        const auto p = findIconFile(exeDir, name);
        if (p.empty()) {
            continue;
        }
        int w = 0, h = 0, ch = 0;
        unsigned char* pixels = stbi_load(p.string().c_str(), &w, &h, &ch, 4);
        if (pixels) {
            images.push_back({w, h, pixels});
            allocations.push_back(pixels);
        }
    }
    if (!images.empty()) {
        glfwSetWindowIcon(window, static_cast<int>(images.size()), images.data());
    }
    for (unsigned char* ptr : allocations) {
        stbi_image_free(ptr);
    }
}

} // namespace

// Referenced by build-time branded workbench.cpp
unsigned int zdGetTitlebarLogoTexture() {
    return gTitlebarLogoTexture;
}

void zdGetCenterEditorRect(float* x, float* y, float* w, float* h) {
    if (x) *x = gCenterEditorRect.x;
    if (y) *y = gCenterEditorRect.y;
    if (w) *w = gCenterEditorRect.w;
    if (h) *h = gCenterEditorRect.h;
}

// Referenced by build-time enhanced gutter_view.cpp
int zdIsBreakpointAtLine(const std::string& path, int line1) {
    return gActiveShell ? gActiveShell->hasBreakpointAtLine(path, line1) : 0;
}

void zdToggleBreakpointAtLine(const std::string& path, int line1) {
    if (gActiveShell) {
        gActiveShell->toggleBreakpointAtLine(path, line1);
    }
}

void zdEditBreakpointCondition(const std::string& path, int line1) {
    if (gActiveShell) {
        gActiveShell->openBreakpointConditionEditor(path, line1);
    }
}

int zdIsExecutionLine(const std::string& path, int line1) {
    return (gActiveShell && gActiveShell->isExecutionLine(path, line1)) ? 1 : 0;
}

int zdConfirmCloseTab(const std::string& path, const std::string& bufferText) {
    return gActiveShell ? gActiveShell->confirmCloseTab(path, bufferText) : 0;
}

std::string zdTakePendingCloseTabPath(int* outAction) {
    return gActiveShell ? gActiveShell->takePendingCloseTabPath(outAction) : std::string{};
}

void zdSyncOpenTabSnapshot(const std::vector<std::pair<std::string, std::string>>& tabs) {
    if (gActiveShell) gActiveShell->syncOpenTabSnapshot(tabs);
}

bool zdConsumeSaveAllRequest() {
    return gActiveShell ? gActiveShell->consumeSaveAllRequest() : false;
}

int main(int argc, char** argv) {
    zd::logging::initBootstrapLogger("ZeroDeaths");
    zd::core::CrashReporter::install();
    const std::filesystem::path exeDir =
        (argc > 0 && argv[0]) ? std::filesystem::path(argv[0]).parent_path()
                              : std::filesystem::current_path();

    if (!glfwInit()) {
        zd::logging::logBootstrap(zd::logging::Level::Critical, "GLFW_INIT_FAILED",
                                  "Failed to initialize GLFW");
        return 1;
    }

#ifdef PLATFORM_MACOS
    const char* glslVersion = "#version 150";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#else
    const char* glslVersion = "#version 330 core";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#endif

#ifdef _WIN32
    // Frameless borderless window so Zero Deaths' custom title bar & Min/Max/Close
    // buttons replace the OS native title bar cleanly (with DWM shadow + Win11 snap).
    glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
#endif
    glfwWindowHint(GLFW_MAXIMIZED, GLFW_TRUE);

    GLFWwindow* window = glfwCreateWindow(1440, 900, "Zero Deaths", nullptr, nullptr);
    if (!window) {
        zd::logging::logBootstrap(zd::logging::Level::Critical, "WINDOW_CREATE_FAILED",
                                  "Failed to create application window");
        glfwTerminate();
        return 1;
    }

#ifdef _WIN32
    configureWindowsWindow(window);
#endif
    glfwMaximizeWindow(window);
    applyGlfwWindowIcons(window, exeDir);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) {
        zd::logging::logBootstrap(zd::logging::Level::Critical, "GLEW_INIT_FAILED",
                                  "Failed to initialize GLEW");
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = nullptr;
    zd::ui::applyZeroDeathsTheme();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glslVersion);

    Workbench workbench;
    if (!workbench.initialize(WorkbenchHostMode::Fullscreen)) {
        zd::logging::logBootstrap(zd::logging::Level::Critical, "WORKBENCH_INIT_FAILED",
                                  "Failed to initialize editor workbench");
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    // Zero Deaths shell owns chrome, sidebar, welcome screen, and bottom terminal drawer
    workbench.showWelcome = false;
    workbench.settings.sidebarVisible = false;
    workbench.settings.terminalVisible = false;
    if (workbench.fileExplorer) {
        workbench.fileExplorer->showWelcomeScreen = false;
    }

    zd::ui::applyZeroDeathsTheme();
    {
        zd::core::GlobalSessionState gs;
        if (zd::core::GlobalSessionState::load(gs)) {
            io.FontGlobalScale = std::clamp(gs.uiScale, 1.0f, 1.85f);
        } else {
            io.FontGlobalScale = 1.42f;
        }
    }

    zd::ui::WelcomeScreen welcome;
    if (const auto logoPath = findIconFile(exeDir, "zerodeaths.png"); !logoPath.empty()) {
        welcome.loadLogo(logoPath);
        gTitlebarLogoTexture = welcome.logoTexture();
    }

    zd::process::SessionManager sessions;
    zd::build::CMakeProjectProvider cmakeProvider(&sessions);
    zd::preservation::PreservationService preservation;
    zd::debug::DapClient dap;
    zd::vcs::WorkspaceManager vcs;
    zd::intel::AstGrepClient astGrep;
    zd::intel::ScipIndex scip;
    zd::ai::ModelRouter aiRouter;
    zd::ai::McpRouter mcp;
    mcp.registerBuiltinIdeTools(scip, cmakeProvider, vcs);
    zd::ai::AcpSessionManager acp;
    zd::ext::PluginRegistry plugins;

    zd::ui::IdeShell shell(workbench, welcome, sessions, cmakeProvider, preservation,
                           dap, vcs, astGrep, scip, aiRouter, mcp, acp, plugins);
    shell.logoTexture = welcome.logoTexture();
    gActiveShell = &shell;

    // Wire Command Palette commands directly into the consolidated shell
    plugins.registerCommand({"zd.build.configure", "CMake: Configure Project", "Build", [&]() { shell.triggerConfigure(); return true; }});
    plugins.registerCommand({"zd.build.build", "CMake: Build", "Build", [&]() { shell.triggerBuild(); return true; }});
    plugins.registerCommand({"zd.build.run_and_build", "CMake: Build & Run", "Build", [&]() { shell.triggerBuildAndRun(); return true; }});
    plugins.registerCommand({"zd.build.test", "CTest: Run Tests", "Build", [&]() { shell.triggerTest(); return true; }});
    plugins.registerCommand({"zd.build.run", "Run Without Debugging", "Build", [&]() { shell.triggerRunSelectedTarget(); return true; }});
    plugins.registerCommand({"zd.debug.with_bp", "Debug: Start (With Breakpoints)", "Debug", [&]() { shell.triggerStartDebugging(true); return true; }});
    plugins.registerCommand({"zd.debug.no_bp", "Debug: Start (No Breakpoints)", "Debug", [&]() { shell.triggerStartDebugging(false); return true; }});
    plugins.registerCommand({"zd.debug.stop", "Debug: Stop", "Debug", [&]() { shell.triggerStopDebugging(); return true; }});
    plugins.registerCommand({"zd.debug.add_bp", "Debug: Toggle Breakpoint at Caret", "Debug", [&]() { shell.toggleBreakpointAtCaret(); return true; }});
    plugins.registerCommand({"zd.code.format", "Code: Format Active File (clang-format)", "Code", [&]() { shell.triggerFormatActiveFile(); return true; }});
    plugins.registerCommand({"zd.code.tidy", "Code: Lint Active File (clang-tidy)", "Code", [&]() { shell.triggerTidyActiveFile(); return true; }});
    plugins.registerCommand({"zd.view.settings", "Preferences: Zero Deaths Settings", "View", [&]() { shell.toggleSettings(); return true; }});
    plugins.registerCommand({"zd.view.debug_console", "View: Debug Console & Watch", "Debug", [&]() { shell.openBottomTab(zd::ui::BottomTab::DebugConsole); return true; }});
    plugins.registerCommand({"zd.term.new", "Terminal: New Shell Session", "Terminal", [&]() { shell.launchNewShell(); return true; }});
    plugins.registerCommand({"zd.view.explorer", "View: Explorer", "View", [&]() { shell.selectSidebar(zd::ui::SidebarView::Explorer); return true; }});
    plugins.registerCommand({"zd.view.build", "View: Build & Targets", "View", [&]() { shell.selectSidebar(zd::ui::SidebarView::Build); return true; }});
    plugins.registerCommand({"zd.view.vcs", "View: Workspace Studio (jj + Git)", "VCS", [&]() { shell.selectSidebar(zd::ui::SidebarView::Vcs); shell.refreshVcs(); return true; }});
    plugins.registerCommand({"zd.view.intel", "View: Search & Intel (ast-grep / SCIP)", "Intel", [&]() { shell.selectSidebar(zd::ui::SidebarView::Intel); return true; }});
    plugins.registerCommand({"zd.view.debug", "View: Debug (lldb-dap)", "Debug", [&]() { shell.selectSidebar(zd::ui::SidebarView::Debug); return true; }});
    plugins.registerCommand({"zd.view.ai", "View: AI Agents (ACP / MCP)", "AI", [&]() { shell.selectSidebar(zd::ui::SidebarView::Ai); return true; }});
    plugins.registerCommand({"zd.view.extras", "View: Docs & Extras", "Extras", [&]() { shell.selectSidebar(zd::ui::SidebarView::Extras); return true; }});
    plugins.registerCommand({"zd.view.toolchain", "View: Toolchain Status", "View", [&]() { shell.selectSidebar(zd::ui::SidebarView::Toolchain); return true; }});
    plugins.registerCommand({"zd.view.extensions", "View: Foundry & Resolve (Extensions / Conflicts)", "Extensions", [&]() { shell.selectSidebar(zd::ui::SidebarView::Extensions); return true; }});
    plugins.registerCommand({"zd.view.pulse", "View: Pulse Notifications Center", "View", [&]() { shell.openBottomTab(zd::ui::BottomTab::Notifications); return true; }});
    plugins.registerCommand({"zd.view.problems", "View: Problems", "View", [&]() { shell.openBottomTab(zd::ui::BottomTab::Problems); return true; }});
    plugins.registerCommand({"zd.view.diff", "View: Diff & Merge", "VCS", [&]() { shell.openBottomTab(zd::ui::BottomTab::Diff); return true; }});
    plugins.registerCommand({"zd.view.welcome", "View: Welcome Screen", "View", [&]() { welcome.visible = true; return true; }});
    plugins.registerCommand({"zd.rescan", "Workspace: Rescan Project & Toolchain", "Workspace", [&]() {
        shell.refreshToolchain();
        if (!workbench.projectRoot.empty()) shell.setWorkspaceRoot(workbench.projectRoot);
        return true;
    }});
    plugins.registerCommand({"zd.workspace.trust", "Workspace: Trust This Workspace", "Workspace", [&]() {
        shell.trustCurrentWorkspace(true);
        return true;
    }});
    plugins.registerCommand({"zd.workspace.untrust", "Workspace: Revoke Workspace Trust", "Workspace", [&]() {
        shell.trustCurrentWorkspace(false);
        return true;
    }});

    std::string activeRoot = workbench.projectRoot;
    if (activeRoot.empty()) {
        zd::core::GlobalSessionState gs;
        std::error_code ec;
        if (zd::core::GlobalSessionState::load(gs) && !gs.lastWorkspace.empty() &&
            std::filesystem::is_directory(gs.lastWorkspace, ec)) {
            activeRoot = gs.lastWorkspace;
        } else {
            activeRoot = std::filesystem::current_path().string();
        }
    }
    shell.setWorkspaceRoot(activeRoot);
    std::cout << "[Zero Deaths] Ready (workspace: " << activeRoot << ")" << std::endl;
    zd::logging::logBootstrap(zd::logging::Level::Info, "IDE_READY",
                              "Ready (workspace: " + activeRoot + ")");

    glfwSetWindowCloseCallback(window, [](GLFWwindow* w) {
        if (gActiveShell && gActiveShell->requestExitWithSafetyPrompt()) {
            // Unsaved changes exist — cancel close so the Save/Discard/Cancel modal is shown.
            glfwSetWindowShouldClose(w, GLFW_FALSE);
        }
    });

    while (!glfwWindowShouldClose(window)) {
        if (shell.shouldForceExit()) {
            glfwSetWindowShouldClose(window, GLFW_TRUE);
            break;
        }
        glfwPollEvents();
        workbench.tick();
        shell.pollBackgroundState();

        // Keep Ned's duplicate chrome & legacy Find File modal suppressed inside the consolidated shell
        workbench.showWelcome = false;
        workbench.settings.sidebarVisible = false;
        workbench.settings.terminalVisible = false;
        if (workbench.fileExplorer) {
            workbench.fileExplorer->showWelcomeScreen = false;
            if (workbench.fileExplorer->fileFinder.showFFWindow) {
                workbench.fileExplorer->fileFinder.showFFWindow = false;
                workbench.fileExplorer->setEditorsBlockInput(false);
                shell.openCommandPalette("");
            }
        }

        if (!workbench.projectRoot.empty() && workbench.projectRoot != activeRoot) {
            activeRoot = workbench.projectRoot;
            shell.setWorkspaceRoot(activeRoot);
            welcome.visible = false;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // Compute exact center editor rect before Ned draws ##ned_root (left half when live preview is open)
        shell.updateLayout();
        gCenterEditorRect = shell.editorRect();

        workbench.render();
        shell.render();

        ImGui::Render();
        int displayW = 0;
        int displayH = 0;
        glfwGetFramebufferSize(window, &displayW, &displayH);
        glViewport(0, 0, displayW, displayH);
        glClearColor(0.039f, 0.047f, 0.063f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    shell.saveState();
    gActiveShell = nullptr;
    acp.stopAgentProcess();
    dap.stopAdapter();
    workbench.cleanup();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    zd::logging::shutdownBootstrapLogger();
    return 0;
}
