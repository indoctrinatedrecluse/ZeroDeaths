// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/mcp_router.hpp"
#include "build/cmake_project_provider.hpp"
#include "ext/plugin_registry.hpp"
#include "intel/scip_index.hpp"
#include "lsp/clangd_bridge.hpp"
#include "vcs/workspace_manager.hpp"

#include <atomic>
#include <iostream>
#include <string>
#include <thread>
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

void testConcurrentDiagnosticsAndMcp() {
    zd::build::CMakeProjectProvider cmake;
    zd::intel::ScipIndex scip;
    zd::vcs::WorkspaceManager vcs;
    zd::ai::McpRouter mcp;
    mcp.registerBuiltinIdeTools(scip, cmake, vcs);

    constexpr int kWriters = 4;
    constexpr int kPerWriter = 100;
    std::atomic<bool> done{false};

    std::vector<std::thread> threads;
    for (int w = 0; w < kWriters; ++w) {
        threads.emplace_back([&, w]() {
            for (int i = 0; i < kPerWriter; ++i) {
                zd::build::CompilerDiagnostic d;
                d.file = "src/t" + std::to_string(w) + ".cpp";
                d.line = i + 1;
                d.severity = "warning";
                d.message = "concurrent diag";
                cmake.appendDiagnostic(std::move(d));
            }
        });
    }

    std::size_t reads = 0;
    std::atomic<bool> readerStarted{false};
    std::thread reader([&]() {
        readerStarted = true;
        do {
            auto snap = cmake.diagnostics();
            (void)snap.size();
            ++reads;
        } while (!done.load());
    });
    while (!readerStarted.load()) {
        std::this_thread::yield();
    }

    for (auto& t : threads) {
        t.join();
    }
    done = true;
    reader.join();

    check(cmake.diagnostics().size() == static_cast<std::size_t>(kWriters * kPerWriter),
          "all 400 concurrent diagnostics preserved without races");
    check(reads > 0, "concurrent reader sampled diagnostics safely");

    auto mcpResp = mcp.handleJsonRpc({
        {"jsonrpc", "2.0"},
        {"id", 10},
        {"method", "tools/call"},
        {"params", {{"name", "zerodeaths.cmake.diagnostics"}, {"arguments", nlohmann::json::object()}}},
    });
    const std::string payload = mcpResp["result"]["content"][0]["text"].get<std::string>();
    auto parsed = nlohmann::json::parse(payload);
    check(parsed["diagnostics"].size() == static_cast<std::size_t>(kWriters * kPerWriter),
          "MCP cmake.diagnostics reflects live thread-safe diagnostics");
}

void testExpandedToolchainReport() {
    auto report = zd::lsp::discoverToolchain();
    check(report.all().size() == 14, "ToolchainReport tracks all 14 tools");
    check(report.cmake.found && report.ninja.found && report.git.found,
          "core build and git tools discovered");
    const bool llvmInstallPresent =
        zd::lsp::findExecutable("clangd").has_value() &&
        zd::lsp::findExecutable("clang-format").has_value() &&
        zd::lsp::findExecutable("clang-tidy").has_value() &&
        zd::lsp::findExecutable("lldb-dap").has_value();
    if (!llvmInstallPresent) {
        std::cout << "[SKIP] LLVM toolchain not fully installed in this environment" << std::endl;
        return;
    }
    check(report.clangd.found && report.clangFormat.found &&
          report.clangTidy.found && report.lldbDap.found,
          "LLVM 23 tools discovered (clangd, clang-format, clang-tidy, lldb-dap)");
}

void testCommandHookIntegration() {
    zd::ext::PluginRegistry reg;
    std::string lastEvent;
    reg.subscribeHook("onBuildComplete", [&](const zd::ext::HookEvent& ev) {
        lastEvent = ev.payload;
    });
    reg.registerCommand({"zd.build.panel", "Open Build & Targets", "Build", []() { return true; }});
    reg.registerCommand({"zd.vcs.studio", "Open Workspace Studio", "VCS", []() { return true; }});
    check(reg.searchCommands("build").size() == 1, "command palette filters by title");
    check(reg.emitHook({"onBuildComplete", "build:0"}) == 1 && lastEvent == "build:0",
          "onBuildComplete hook delivers status payload");
}

} // namespace

int main() {
    std::cout << "-> testConcurrentDiagnosticsAndMcp" << std::endl; testConcurrentDiagnosticsAndMcp();
    std::cout << "-> testExpandedToolchainReport" << std::endl; testExpandedToolchainReport();
    std::cout << "-> testCommandHookIntegration" << std::endl; testCommandHookIntegration();

    if (gFailures > 0) {
        std::cerr << "\nHardening tests failed: " << gFailures << std::endl;
        return 1;
    }
    std::cout << "\nAll hardening tests passed." << std::endl;
    return 0;
}
