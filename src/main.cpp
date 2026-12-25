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
#include "vcs/workspace_manager.hpp"

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "workbench.h"

#include <filesystem>
#include <iostream>

int main() {
    if (!glfwInit()) {
        std::cerr << "ZeroDeaths: failed to initialize GLFW\n";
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

    GLFWwindow* window = glfwCreateWindow(1440, 900, "ZeroDeaths", nullptr, nullptr);
    if (!window) {
        std::cerr << "ZeroDeaths: failed to create window\n";
        glfwTerminate();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) {
        std::cerr << "ZeroDeaths: failed to initialize GLEW\n";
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
    ImGui::StyleColorsDark();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glslVersion);

    Workbench workbench;
    if (!workbench.initialize(WorkbenchHostMode::Fullscreen)) {
        std::cerr << "ZeroDeaths: failed to initialize Ned workbench\n";
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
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
    plugins.registerCommand({"zd.rescan", "Rescan Workspace & Toolchain", "Workspace", [&]() {
        return true;
    }});
    zd::ui::IdePanels panels(workbench, sessions, cmakeProvider, preservation, dap, vcs,
                             astGrep, scip, aiRouter, mcp, acp, plugins);

    std::string activeRoot = workbench.projectRoot;
    if (activeRoot.empty()) {
        activeRoot = std::filesystem::current_path().string();
    }
    panels.setWorkspaceRoot(activeRoot);
    std::cout << "[ZeroDeaths] Ready (workspace: " << activeRoot << ")" << std::endl;

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        workbench.tick();

        if (!workbench.projectRoot.empty() && workbench.projectRoot != activeRoot) {
            activeRoot = workbench.projectRoot;
            panels.setWorkspaceRoot(activeRoot);
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        workbench.render();
        panels.render();

        ImGui::Render();
        int displayW = 0;
        int displayH = 0;
        glfwGetFramebufferSize(window, &displayW, &displayH);
        glViewport(0, 0, displayW, displayH);
        glClearColor(0.08f, 0.08f, 0.10f, 1.0f);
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
