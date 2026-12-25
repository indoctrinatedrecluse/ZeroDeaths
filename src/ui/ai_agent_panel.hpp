// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "ai/acp_session.hpp"
#include "ai/mcp_router.hpp"
#include "ai/model_router.hpp"
#include "vcs/workspace_manager.hpp"

#include <string>

namespace zd::ui {

/// Phase 4 AI Agents panel:
/// - Multi-provider ModelRouter (OpenAI-compat, Anthropic, Gemini, Ollama, llama.cpp server)
/// - ACP isolated agent sessions & human approval gates
/// - MCP tool inspector & JSON-RPC test invoker
class AiAgentPanel {
  public:
    AiAgentPanel(zd::ai::ModelRouter& router,
                 zd::ai::McpRouter& mcp,
                 zd::ai::AcpSessionManager& acp,
                 zd::vcs::WorkspaceManager& vcs);

    void render();

    bool showPanel = false;

  private:
    void renderProvidersTab();
    void renderAgentsTab();
    void renderMcpTab();

    zd::ai::ModelRouter& router_;
    zd::ai::McpRouter& mcp_;
    zd::ai::AcpSessionManager& acp_;
    zd::vcs::WorkspaceManager& vcs_;

    bool preferLocal_ = false;
    char newAgentName_[128] = "agent-worker";
    char mcpToolName_[128] = "zerodeaths.cmake.targets";
    char mcpArgsBuf_[512] = "{}";
    std::string lastMcpOutput_;
    std::string statusMsg_;
};

} // namespace zd::ui
