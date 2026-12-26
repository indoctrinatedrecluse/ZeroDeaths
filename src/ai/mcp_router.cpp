// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ai/mcp_router.hpp"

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
    const json id = request.contains("id") ? request["id"] : json(nullptr);
    if (!request.is_object() || request.value("jsonrpc", std::string{}) != "2.0") {
        return makeError(id, -32600, "Invalid JSON-RPC 2.0 request");
    }

    const std::string method = request.value("method", std::string{});
    const json params = request.value("params", json::object());

    if (method == "initialize") {
        return {
            {"jsonrpc", "2.0"},
            {"id", id},
            {"result", {
                {"protocolVersion", "2024-11-05"},
                {"serverInfo", {{"name", "ZeroDeaths-MCP"}, {"version", "0.2.0"}}},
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
        const std::string toolName = params.value("name", std::string{});
        const json toolArgs = params.value("arguments", json::object());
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
