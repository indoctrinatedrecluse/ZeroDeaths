// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "debug/dap_client.hpp"

#include <iostream>
#include <string>
#include <vector>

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

void testEnabledBreakpointFiltering() {
    std::vector<zd::debug::Breakpoint> bps = {
        {"src/main.cpp", 10, true, false, ""},
        {"src/main.cpp", 20, false, false, ""},
        {"src/main.cpp", 30, true, false, "i == 5"},
    };
    auto args = zd::debug::DapClient::buildSetBreakpointsArgs("src/main.cpp", bps);
    check(args["source"]["path"] == "src/main.cpp", "setBreakpoints source path matches");
    check(args["breakpoints"].size() == 2, "disabled breakpoint filtered out");
    if (args["breakpoints"].size() == 2) {
        check(args["breakpoints"][0]["line"] == 10, "first enabled bp line matches");
        check(args["breakpoints"][1]["condition"] == "i == 5", "conditional bp preserved");
    }
}

void testDapResponseParsers() {
    auto threads = zd::debug::DapClient::parseThreadsResponse({
        {"body", {{"threads", nlohmann::json::array({
            {{"id", 1}, {"name", "main"}},
            {{"id", 2}, {"name", "worker-1"}},
        })}}},
    });
    check(threads.size() == 2 && threads[0].id == 1 && threads[1].name == "worker-1",
          "parseThreadsResponse parses threads");

    auto frames = zd::debug::DapClient::parseStackTraceResponse({
        {"body", {{"stackFrames", nlohmann::json::array({
            {{"id", 100}, {"name", "Engine::tick"}, {"line", 42}, {"column", 5},
             {"source", {{"path", "D:/proj/engine.cpp"}}}},
        })}}},
    });
    check(frames.size() == 1 && frames[0].id == 100 && frames[0].line == 42 &&
          frames[0].sourcePath == "D:/proj/engine.cpp",
          "parseStackTraceResponse parses source frame");

    auto scopes = zd::debug::DapClient::parseScopesResponse({
        {"body", {{"scopes", nlohmann::json::array({
            {{"name", "Locals"}, {"variablesReference", 7}, {"expensive", false}},
            {{"name", "Globals"}, {"variablesReference", 8}, {"expensive", true}},
        })}}},
    });
    check(scopes.size() == 2 && scopes[0].variablesReference == 7 && scopes[1].expensive,
          "parseScopesResponse parses Locals and Globals");

    auto vars = zd::debug::DapClient::parseVariablesResponse({
        {"body", {{"variables", nlohmann::json::array({
            {{"name", "count"}, {"value", "42"}, {"type", "int"}, {"variablesReference", 0}},
            {{"name", "node"}, {"value", "0x1040"}, {"type", "Node*"}, {"variablesReference", 12}},
        })}}},
    });
    check(vars.size() == 2 && vars[0].name == "count" && vars[1].variablesReference == 12,
          "parseVariablesResponse parses scalars and expandable pointers");

    auto okWatch = zd::debug::DapClient::parseEvaluateResponse(
        "items.size()", true, {{"body", {{"result", "7"}, {"type", "size_t"}}}});
    check(!okWatch.error && okWatch.value == "7" && okWatch.type == "size_t",
          "parseEvaluateResponse parses watch value");

    auto errWatch = zd::debug::DapClient::parseEvaluateResponse(
        "missingVar", false, {{"message", "no member named missingVar"}});
    check(errWatch.error && errWatch.value.find("missingVar") != std::string::npos,
          "parseEvaluateResponse reports evaluation error");

    check(zd::debug::DapClient::parseThreadsResponse(nlohmann::json::object()).empty(),
          "malformed DAP response returns empty vector safely");
}

} // namespace

int main() {
    std::cout << "-> testEnabledBreakpointFiltering" << std::endl; testEnabledBreakpointFiltering();
    std::cout << "-> testDapResponseParsers" << std::endl; testDapResponseParsers();

    if (gFailures > 0) {
        std::cerr << "\nDebug tests failed: " << gFailures << std::endl;
        return 1;
    }
    std::cout << "\nAll debug tests passed." << std::endl;
    return 0;
}
