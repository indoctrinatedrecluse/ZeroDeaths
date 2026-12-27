// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/mcp_router.hpp"
#include "core/version.hpp"

#include <algorithm>

namespace zd::ai {

namespace {

using json = nlohmann::json;

json makeError(const json& id, int code, const std::string& message) {
    return {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"error", {{"code", code}, {"message", message}}},
    };
}

} // namespace

void McpRouter::registerTool(McpToolSpec spec, McpToolHandler handler) {
    const std::string key = spec.name;
    tools_[key] = {std::move(spec), std::move(handler)};
}

void McpRouter::registerBuiltinIdeTools(const zd::intel::ScipIndex& scip,
                                        const zd::build::CMakeProjectProvider& cmake,
                                        const zd::vcs::WorkspaceManager& vcs) {
    registerTool(
        {"zerodeaths.scip.symbol",
         "Return SCIP definitions, references, dependencies, and callers for a symbol.",
         {{"type", "object"}, {"properties", {{"symbol", {{"type", "string"}}}}}, {"required", {"symbol"}}}},
        [&scip](const json& args) {
            return scip.toSummaryJson(args.value("symbol", std::string{}));
        });

    registerTool(
        {"zerodeaths.scip.search",
         "Search indexed SCIP symbols by substring.",
         {{"type", "object"}, {"properties", {{"query", {{"type", "string"}}}}}}},
        [&scip](const json& args) {
            json arr = json::array();
            for (const auto& s : scip.findSymbols(args.value("query", std::string{}))) {
                arr.push_back({{"symbol", s.symbol}, {"name", s.displayName}, {"file", s.file}, {"line", s.line}});
            }
            return json{{"symbols", std::move(arr)}};
        });

    registerTool(
        {"zerodeaths.cmake.targets",
         "List CMake File API build targets and artifact paths.",
         {{"type", "object"}, {"properties", json::object()}}},
        [&cmake](const json&) {
            json arr = json::array();
            for (const auto& t : cmake.targets()) {
                arr.push_back({
                    {"id", t.id},
                    {"name", t.name},
                    {"type", t.type},
                    {"artifact", t.artifactPath ? t.artifactPath->generic_string() : std::string{}},
                });
            }
            return json{{"targets", std::move(arr)}};
        });

    registerTool(
        {"zerodeaths.cmake.diagnostics",
         "Return parsed compiler/linker diagnostics from the last build.",
         {{"type", "object"}, {"properties", json::object()}}},
        [&cmake](const json&) {
            json arr = json::array();
            for (const auto& d : cmake.diagnostics()) {
                arr.push_back({
                    {"file", d.file},
                    {"line", d.line},
                    {"column", d.column},
                    {"severity", d.severity},
                    {"code", d.code},
                    {"message", d.message},
                });
            }
            return json{{"diagnostics", std::move(arr)}};
        });

    registerTool(
        {"zerodeaths.vcs.status",
         "Return working-copy status and conflicts from jj/Git.",
         {{"type", "object"}, {"properties", json::object()}}},
        [&vcs](const json&) {
            json arr = json::array();
            for (const auto& st : vcs.readStatus()) {
                arr.push_back({{"code", st.code}, {"path", st.path}, {"conflicted", st.conflicted}});
            }
            return json{{"repoKind", zd::vcs::repoKindLabel(vcs.repoKind())}, {"status", std::move(arr)}};
        });
}

void McpRouter::registerIntelligenceTools(
    std::function<std::vector<McpDiagnosticItem>()> getDiagnostics,
    std::function<std::vector<McpTestResultItem>()> getTestResults,
    std::function<nlohmann::json()> getWorkspaceSummary) {
    if (getDiagnostics) {
        registerTool(
            {"zerodeaths.ide.diagnostics",
             "Return merged live IDE diagnostics across build, clangd, and clang-tidy.",
             {{"type", "object"}, {"properties", {{"severity", {{"type", "string"}}}, {"limit", {{"type", "integer"}}}}}}},
            [getDiagnostics = std::move(getDiagnostics)](const json& args) {
                const std::string sevFilter = args.value("severity", std::string{});
                const int limit = std::clamp(args.value("limit", 100), 1, 500);
                json arr = json::array();
                int count = 0;
                for (const auto& d : getDiagnostics()) {
                    if (!sevFilter.empty() && d.severity != sevFilter) continue;
                    if (count >= limit) break;
                    arr.push_back({
                        {"origin", d.origin},
                        {"severity", d.severity},
                        {"file", d.file},
                        {"line", d.line},
                        {"column", d.column},
                        {"message", d.message},
                    });
                    ++count;
                }
                return json{{"count", count}, {"diagnostics", std::move(arr)}};
            });
    }

    if (getTestResults) {
        registerTool(
            {"zerodeaths.ide.test_results",
             "Return latest CTest pass/fail results and failure messages.",
             {{"type", "object"}, {"properties", {{"failedOnly", {{"type", "boolean"}}}}}}},
            [getTestResults = std::move(getTestResults)](const json& args) {
                const bool failedOnly = args.value("failedOnly", false);
                json arr = json::array();
                int passed = 0, failed = 0;
                for (const auto& t : getTestResults()) {
                    if (t.passed) ++passed;
                    else ++failed;
                    if (failedOnly && t.passed) continue;
                    arr.push_back({
                        {"name", t.name},
                        {"passed", t.passed},
                        {"timeSeconds", t.timeSeconds},
                        {"failureMessage", t.failureMessage},
                    });
                }
                return json{{"passed", passed}, {"failed", failed}, {"tests", std::move(arr)}};
            });
    }

    if (getWorkspaceSummary) {
        registerTool(
            {"zerodeaths.ide.workspace_summary",
             "Return active workspace root, toolchain, preset, and open file summary.",
             {{"type", "object"}, {"properties", json::object()}}},
            [getWorkspaceSummary = std::move(getWorkspaceSummary)](const json&) {
                return getWorkspaceSummary();
            });
    }
}

std::vector<McpToolSpec> McpRouter::listTools() const {
    std::vector<McpToolSpec> out;
    out.reserve(tools_.size());
    for (const auto& [_, e] : tools_) {
        out.push_back(e.spec);
    }
    std::sort(out.begin(), out.end(), [](const McpToolSpec& a, const McpToolSpec& b) {
        return a.name < b.name;
    });
    return out;
}

json McpRouter::handleJsonRpc(const json& request) const {
    const json id = (request.is_object() && request.contains("id")) ? request["id"] : json(nullptr);
    const bool validEnvelope = request.is_object() &&
                               request.contains("jsonrpc") && request["jsonrpc"].is_string() &&
                               request["jsonrpc"].get<std::string>() == "2.0" &&
                               request.contains("method") && request["method"].is_string();
    if (!validEnvelope) {
        return makeError(id, -32600, "Invalid JSON-RPC 2.0 request");
    }

    const std::string method = request["method"].get<std::string>();
    const json params = (request.contains("params") && request["params"].is_object())
                            ? request["params"] : json::object();

    if (method == "initialize") {
        return {
            {"jsonrpc", "2.0"},
            {"id", id},
            {"result", {
                {"protocolVersion", "2024-11-05"},
                {"serverInfo", {{"name", "ZeroDeaths-MCP"}, {"version", ZD_APP_VERSION}}},
                {"capabilities", {{"tools", json::object()}}},
            }},
        };
    }

    if (method == "tools/list") {
        json arr = json::array();
        for (const auto& s : listTools()) {
            arr.push_back({
                {"name", s.name},
                {"description", s.description},
                {"inputSchema", s.inputSchema},
            });
        }
        return {{"jsonrpc", "2.0"}, {"id", id}, {"result", {{"tools", std::move(arr)}}}};
    }

    if (method == "tools/call") {
        if (!params.contains("name") || !params["name"].is_string()) {
            return makeError(id, -32602, "tools/call requires string 'name'");
        }
        const std::string toolName = params["name"].get<std::string>();
        const json toolArgs = (params.contains("arguments") && params["arguments"].is_object())
                                  ? params["arguments"] : json::object();
        auto it = tools_.find(toolName);
        if (it == tools_.end()) {
            return makeError(id, -32601, "Unknown MCP tool: " + toolName);
        }
        try {
            json payload = it->second.handler(toolArgs);
            return {
                {"jsonrpc", "2.0"},
                {"id", id},
                {"result", {
                    {"content", json::array({{{"type", "text"}, {"text", payload.dump()}}})},
                    {"isError", false},
                }},
            };
        } catch (const std::exception& ex) {
            return makeError(id, -32603, std::string("Tool execution failed: ") + ex.what());
        }
    }

    return makeError(id, -32601, "Method not found: " + method);
}

} // namespace zd::ai
