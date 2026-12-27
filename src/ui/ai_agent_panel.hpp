// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "ai/acp_session.hpp"
#include "ai/http_client.hpp"
#include "ai/mcp_router.hpp"
#include "ai/model_router.hpp"
#include "vcs/workspace_manager.hpp"

#include <future>
#include <optional>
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
    char promptBuf_[1024]{};
    char mcpToolName_[128] = "zerodeaths.cmake.targets";
    char mcpArgsBuf_[512] = "{}";
    std::optional<std::future<zd::ai::HttpResponse>> pendingHttp_;
    std::string lastHttpOutput_;
    std::string lastMcpOutput_;
    std::string statusMsg_;
};

} // namespace zd::ui
