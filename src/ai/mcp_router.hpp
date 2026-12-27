// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "build/cmake_project_provider.hpp"
#include "intel/scip_index.hpp"
#include "json.hpp"
#include "vcs/workspace_manager.hpp"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace zd::ai {

struct McpToolSpec {
    std::string name;
    std::string description;
    nlohmann::json inputSchema;
};

using McpToolHandler = std::function<nlohmann::json(const nlohmann::json& args)>;

struct McpDiagnosticItem {
    std::string origin;   // "build", "clangd", "tidy"
    std::string severity; // "error", "warning", "info"
    std::string file;
    int line = 0;
    int column = 0;
    std::string message;
};

struct McpTestResultItem {
    std::string name;
    bool passed = false;
    double timeSeconds = 0.0;
    std::string failureMessage;
};

/// Model Context Protocol (MCP) JSON-RPC 2.0 tool registry & dispatcher.
/// Exposes structured IDE context (SCIP, CMake targets/diagnostics, jj/Git status)
/// without making MCP responsible for agent lifecycle or approvals (that belongs to ACP).
class McpRouter {
  public:
    void registerTool(McpToolSpec spec, McpToolHandler handler);

    /// Registers built-in read-only IDE tools backed by live Phase 1–3 services.
    void registerBuiltinIdeTools(const zd::intel::ScipIndex& scip,
                                 const zd::build::CMakeProjectProvider& cmake,
                                 const zd::vcs::WorkspaceManager& vcs);

    /// Registers live IDE intelligence bridges (merged diagnostics, CTest results, workspace summary).
    void registerIntelligenceTools(
        std::function<std::vector<McpDiagnosticItem>()> getDiagnostics,
        std::function<std::vector<McpTestResultItem>()> getTestResults,
        std::function<nlohmann::json()> getWorkspaceSummary);

    std::vector<McpToolSpec> listTools() const;

    /// Handles a single JSON-RPC 2.0 request (`initialize`, `tools/list`, `tools/call`).
    nlohmann::json handleJsonRpc(const nlohmann::json& request) const;

  private:
    struct Entry {
        McpToolSpec spec;
        McpToolHandler handler;
    };
    std::unordered_map<std::string, Entry> tools_;
};

} // namespace zd::ai
