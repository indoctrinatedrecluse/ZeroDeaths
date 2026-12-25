// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ai/acp_session.hpp"
#include "ai/mcp_router.hpp"
#include "ai/model_router.hpp"
#include "build/cmake_project_provider.hpp"
#include "debug/dap_client.hpp"
#include "ext/plugin_registry.hpp"
#include "intel/ast_grep_client.hpp"
#include "intel/scip_index.hpp"
#include "preservation/preservation_service.hpp"
#include "process/session_manager.hpp"
#include "ui/ide_panels.hpp"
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

#include <filesystem>
#include <iostream>
#include <vector>

namespace {

unsigned int gTitlebarLogoTexture = 0;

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

// Referenced by the build-time branded custom Windows title bar in workbench.cpp
unsigned int zdGetTitlebarLogoTexture() {
    return gTitlebarLogoTexture;
}

int main(int argc, char** argv) {
    const std::filesystem::path exeDir =
        (argc > 0 && argv[0]) ? std::filesystem::path(argv[0]).parent_path()
                              : std::filesystem::current_path();

    if (!glfwInit()) {
        std::cerr << "Zero Deaths: failed to initialize GLFW\n";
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

    GLFWwindow* window = glfwCreateWindow(1440, 900, "Zero Deaths", nullptr, nullptr);
    if (!window) {
        std::cerr << "Zero Deaths: failed to create window\n";
        glfwTerminate();
        return 1;
    }

    applyGlfwWindowIcons(window, exeDir);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) {
        std::cerr << "Zero Deaths: failed to initialize GLEW\n";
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
        std::cerr << "Zero Deaths: failed to initialize editor workbench\n";
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    // Replace upstream Ned welcome screen with our branded Zero Deaths welcome screen
    workbench.showWelcome = false;
    if (workbench.fileExplorer) {
        workbench.fileExplorer->showWelcomeScreen = false;
    }

    zd::ui::applyZeroDeathsTheme();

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
    zd::ui::IdePanels panels(workbench, sessions, cmakeProvider, preservation, dap, vcs,
                             astGrep, scip, aiRouter, mcp, acp, plugins);
    panels.showWelcomePtr = &welcome.visible;
    panels.logoTexture = welcome.logoTexture();

    // Wire Command Palette actions to live IDE panels & workflows
    plugins.registerCommand({"zd.build.panel", "Open Build & Targets", "Build", [&]() {
        welcome.visible = false; panels.showBuild = true; return true;
    }});
    plugins.registerCommand({"zd.sessions.panel", "Open Sessions / Output", "Terminal", [&]() {
        welcome.visible = false; panels.showSessions = true; return true;
    }});
    plugins.registerCommand({"zd.vcs.studio", "Open Workspace Studio (jj + Git)", "VCS", [&]() {
        welcome.visible = false; panels.openVcsStudio(); return true;
    }});
    plugins.registerCommand({"zd.vcs.diff", "Open Diff & Merge Viewer", "VCS", [&]() {
        welcome.visible = false; panels.openDiffViewer(); return true;
    }});
    plugins.registerCommand({"zd.intel.panel", "Open Intelligence, Profiling & Tests", "Intel", [&]() {
        welcome.visible = false; panels.openQualityPanel(); return true;
    }});
    plugins.registerCommand({"zd.ai.panel", "Open AI Agents (ACP / MCP)", "AI", [&]() {
        welcome.visible = false; panels.openAiPanel(); return true;
    }});
    plugins.registerCommand({"zd.extras.panel", "Open Extensions, Docs & Extras", "Extras", [&]() {
        welcome.visible = false; panels.openExtrasPanel(); return true;
    }});
    plugins.registerCommand({"zd.diagnostics.panel", "Open Diagnostics & History", "Build", [&]() {
        welcome.visible = false; panels.showDiagnostics = true; return true;
    }});
    plugins.registerCommand({"zd.debug.panel", "Open Debug (lldb-dap)", "Debug", [&]() {
        welcome.visible = false; panels.showDebug = true; return true;
    }});
    plugins.registerCommand({"zd.toolchain.panel", "Open Toolchain Status", "View", [&]() {
        welcome.visible = false; panels.showToolchain = true; return true;
    }});
    plugins.registerCommand({"zd.rescan", "Rescan Workspace & Toolchain", "Workspace", [&]() {
        panels.refreshToolchain();
        if (!workbench.projectRoot.empty()) {
            panels.setWorkspaceRoot(workbench.projectRoot);
        }
        return true;
    }});
    plugins.registerCommand({"zd.welcome", "Show Welcome Screen", "View", [&]() {
        welcome.visible = true; return true;
    }});

    std::string activeRoot = workbench.projectRoot;
    if (activeRoot.empty()) {
        activeRoot = std::filesystem::current_path().string();
    }
    panels.setWorkspaceRoot(activeRoot);
    std::cout << "[Zero Deaths] Ready (workspace: " << activeRoot << ")" << std::endl;

    zd::ui::WelcomeCallbacks welcomeCbs;
    welcomeCbs.onOpenBuild = [&]() { panels.showBuild = true; panels.showSessions = true; };
    welcomeCbs.onOpenVcsStudio = [&]() { panels.openVcsStudio(); };
    welcomeCbs.onOpenIntel = [&]() { panels.openQualityPanel(); };
    welcomeCbs.onOpenAi = [&]() { panels.openAiPanel(); };
    welcomeCbs.onOpenExtras = [&]() { panels.openExtrasPanel(); };
    welcomeCbs.onOpenToolchain = [&]() { panels.showToolchain = true; };
    welcomeCbs.onDismiss = [&]() { panels.showBuild = false; };

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        workbench.tick();
        panels.pollBackgroundState();

        // Keep Ned's internal welcome screen suppressed in favor of Zero Deaths'
        workbench.showWelcome = false;
        if (workbench.fileExplorer) {
            workbench.fileExplorer->showWelcomeScreen = false;
        }

        if (!workbench.projectRoot.empty() && workbench.projectRoot != activeRoot) {
            activeRoot = workbench.projectRoot;
            panels.setWorkspaceRoot(activeRoot);
            welcome.visible = false;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        workbench.render();
        panels.render();
        welcome.render(welcomeCbs);

        ImGui::Render();
        int displayW = 0;
        int displayH = 0;
        glfwGetFramebufferSize(window, &displayW, &displayH);
        glViewport(0, 0, displayW, displayH);
        glClearColor(0.055f, 0.067f, 0.090f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    dap.stopAdapter();
    workbench.cleanup();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
