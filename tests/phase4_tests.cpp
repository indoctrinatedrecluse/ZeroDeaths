// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/acp_session.hpp"
#include "ai/http_client.hpp"
#include "ai/mcp_router.hpp"
#include "ai/model_router.hpp"
#include "build/cmake_project_provider.hpp"
#include "intel/scip_index.hpp"
#include "vcs/workspace_manager.hpp"

#include <iostream>
#include <string>

namespace {

int gFailures = 0;

void check(bool cond, const std::string& label) {
    if (!cond) {
        std::cerr << "[FAIL] " << label << std::endl;
        ++gFailures;
    } else {
        std::cout << "[PASS] " << label << std::endl;
    }
}

void testModelRouter() {
    zd::ai::ModelRouter router;
    auto inlineRoute = router.selectForTask(zd::ai::TaskKind::InlineCompletion, false);
    check(inlineRoute && inlineRoute->isLocal && inlineRoute->providerId == "ollama",
          "inline completion routes to local Ollama by default");

    auto archCloud = router.selectForTask(zd::ai::TaskKind::ArchitectureAnalysis, false);
    check(archCloud && !archCloud->isLocal, "architecture analysis routes to cloud model");

    auto archLocal = router.selectForTask(zd::ai::TaskKind::ArchitectureAnalysis, true);
    check(archLocal && archLocal->isLocal, "preferLocal forces local inference provider");

    const std::string saved = router.toJson();
    zd::ai::ModelRouter reloaded;
    std::string err;
    check(reloaded.loadJson(saved, &err), "ModelRouter JSON round-trips cleanly");
    check(reloaded.providers().size() == router.providers().size(), "provider count preserved");
}

void testMcpRouter() {
    zd::intel::ScipIndex scip;
    scip.addSymbol({"cxx . Rope#insert().", "Rope::insert", "method", "src/rope.cpp", 14, 1, {}});
    zd::build::CMakeProjectProvider cmake;
    zd::vcs::WorkspaceManager vcs;

    zd::ai::McpRouter mcp;
    mcp.registerBuiltinIdeTools(scip, cmake, vcs);

    auto initResp = mcp.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}});
    check(initResp["result"]["serverInfo"]["name"] == "ZeroDeaths-MCP", "MCP initialize responds");

    auto listResp = mcp.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}});
    check(listResp["result"]["tools"].size() == 5, "MCP exposes 5 built-in IDE tools");

    auto callResp = mcp.handleJsonRpc({
        {"jsonrpc", "2.0"},
        {"id", 3},
        {"method", "tools/call"},
        {"params", {
            {"name", "zerodeaths.scip.search"},
            {"arguments", {{"query", "Rope"}}},
        }},
    });
    check(callResp["result"]["isError"] == false &&
          callResp["result"]["content"][0]["text"].get<std::string>().find("Rope::insert") != std::string::npos,
          "MCP scip.search tool returns live SCIP result");

    auto badResp = mcp.handleJsonRpc({
        {"jsonrpc", "2.0"},
        {"id", 4},
        {"method", "tools/call"},
        {"params", {{"name", "nonexistent.tool"}}},
    });
    check(badResp.contains("error"), "unknown MCP tool returns JSON-RPC error");
}

void testAcpSessionsAndApprovals() {
    zd::ai::AcpSessionManager acp;
    auto sess = acp.createSession("code-assistant", "D:/repo-agent-1");
    check(sess.sessionId == "acp-1" && sess.isolatedWorkspace == "D:/repo-agent-1",
          "ACP session bound to isolated workspace");

    auto req = acp.requestApproval(sess.sessionId, "shell_exec", "Run ninja build", "cmake --build build");
    check(req.state == zd::ai::ApprovalState::Pending, "approval starts Pending");
    check(acp.resolveApproval(req.id, true), "approval transitions to Approved");
    check(!acp.resolveApproval(req.id, false), "already-resolved approval cannot be toggled twice");

    std::string stream =
        zd::ai::AcpSessionManager::encodeNdjsonMessage(zd::ai::AcpSessionManager::buildInitializeRequest(1)) +
        zd::ai::AcpSessionManager::encodeNdjsonMessage(
            zd::ai::AcpSessionManager::buildPromptRequest(2, sess.sessionId, "Fix warning"));
    auto msgs = zd::ai::AcpSessionManager::decodeNdjsonStream(stream);
    check(msgs.size() == 2 && msgs[0]["method"] == "initialize" && msgs[1]["method"] == "session/prompt",
          "ACP NDJSON framing encodes/decodes both requests");
}

void testHttpRequestBuilder() {
    zd::ai::ProviderConfig oa{"ollama", "Ollama", zd::ai::ProviderKind::Ollama,
                              "http://127.0.0.1:11434/v1", "", "qwen2.5-coder:7b", true, true};
    std::string url, body;
    std::vector<std::string> headers;
    check(zd::ai::AiHttpClient::buildCompletionRequest(oa, "", "hi", url, headers, body),
          "builds OpenAI/Ollama HTTP request");
    check(url == "http://127.0.0.1:11434/v1/chat/completions", "OpenAI/Ollama URL matches");

    zd::ai::ProviderConfig gm{"gemini", "Gemini", zd::ai::ProviderKind::Gemini,
                              "https://generativelanguage.googleapis.com", "GEMINI_API_KEY", "gemini-2.5-pro", false, true};
    check(zd::ai::AiHttpClient::buildCompletionRequest(gm, "", "hi", url, headers, body),
          "builds Gemini HTTP request");
    check(url.find(":generateContent") != std::string::npos, "Gemini URL matches");

    zd::ai::ProviderConfig an{"anthropic", "Anthropic", zd::ai::ProviderKind::AnthropicCompatible,
                              "https://api.anthropic.com", "ANTHROPIC_API_KEY", "claude-sonnet", false, true};
    check(zd::ai::AiHttpClient::buildCompletionRequest(an, "", "hi", url, headers, body),
          "builds Anthropic HTTP request");
    check(url == "https://api.anthropic.com/v1/messages", "Anthropic URL matches");
}

} // namespace

int main() {
    std::cout << "-> testModelRouter" << std::endl; testModelRouter();
    std::cout << "-> testMcpRouter" << std::endl; testMcpRouter();
    std::cout << "-> testAcpSessionsAndApprovals" << std::endl; testAcpSessionsAndApprovals();
    std::cout << "-> testHttpRequestBuilder" << std::endl; testHttpRequestBuilder();

    if (gFailures > 0) {
        std::cerr << "\nPhase 4 tests failed: " << gFailures << std::endl;
        return 1;
    }
    std::cout << "\nAll Phase 4 tests passed." << std::endl;
    return 0;
}
