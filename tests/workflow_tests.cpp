// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "diff/diff_engine.hpp"
#include "ext/lua_plugin_host.hpp"
#include "ext/plugin_registry.hpp"
#include "lsp/clangd_bridge.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

int gChecks = 0;
int gFailures = 0;

void check(bool cond, const char* msg) {
    ++gChecks;
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++gFailures;
    }
}

void testClangToolHelpers() {
    auto fmtArgs = zd::lsp::buildClangFormatArgs("src/main.cpp", true);
    check(fmtArgs.size() == 4 && fmtArgs[0] == "-i" && fmtArgs.back() == "src/main.cpp",
          "buildClangFormatArgs builds in-place args");

    auto tidyArgs = zd::lsp::buildClangTidyArgs("src/main.cpp", "build/win-x64-debug");
    check(tidyArgs.size() == 3 && tidyArgs[0] == "-p" && tidyArgs[2] == "src/main.cpp",
          "buildClangTidyArgs includes -p compile_commands dir");

    const std::string sample =
        "D:/proj/src/foo.cpp:12:5: warning: unused variable 'x' [clang-diagnostic-unused-variable]\n"
        "D:/proj/src/foo.cpp:20:1: error: expected ';' after expression [clang-diagnostic-error]\n"
        "random non-diagnostic line\n";
    auto diags = zd::lsp::parseClangTidyOutput(sample);
    check(diags.size() == 2, "parseClangTidyOutput parses 2 diagnostics");
    check(diags[0].line == 12 && diags[0].column == 5 &&
              diags[0].severity == "warning" &&
              diags[0].check == "clang-diagnostic-unused-variable",
          "first tidy diagnostic parsed accurately");
    check(diags[1].severity == "error" && diags[1].line == 20,
          "second tidy diagnostic parsed accurately");
}

void testLuaPluginHostSeam() {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "zd_lua_host_test";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);

    {
        std::ofstream a(tmp / "alpha.lua");
        a << "zd.log('hello')";
        std::ofstream b(tmp / "beta.lua");
        b << "zd.log('world')";
        std::ofstream c(tmp / "ignore.txt");
        c << "not lua";
    }

    auto found = zd::ext::LuaPluginHost::discoverScripts(tmp);
    check(found.size() == 2 && found[0].id == "alpha" && found[1].id == "beta",
          "LuaPluginHost discovers and sorts *.lua scripts only");

    zd::ext::PluginRegistry reg;
    zd::ext::LuaPluginHost host;
    std::string err;
    const bool ok = host.loadScript(found[0].path, reg, &err);
    if (zd::ext::LuaPluginHost::isLuaEnabled()) {
        check(ok, "Lua script executes when ZD_ENABLE_LUA=ON");
    } else {
        check(!ok && err.find("ZD_ENABLE_LUA=ON") != std::string::npos,
              "Lua host degrades gracefully with diagnostic when disabled");
    }

    fs::remove_all(tmp, ec);
}

void testAstDiffSummary() {
    using zd::diff::AstChangeKind;
    using zd::diff::AstDiffEntry;
    std::vector<AstDiffEntry> entries = {
        {AstChangeKind::Added, "a", "fn", 0, 1, ""},
        {AstChangeKind::Added, "b", "fn", 0, 2, ""},
        {AstChangeKind::Removed, "c", "fn", 3, 0, ""},
        {AstChangeKind::Modified, "d", "expr", 4, 4, "1 -> 2"},
        {AstChangeKind::Moved, "e", "fn", 5, 12, ""},
        {AstChangeKind::Renamed, "f", "id", 6, 6, ""},
    };
    const auto s = zd::diff::DiffEngine::summarizeAstDiff(entries);
    check(s.added == 2 && s.removed == 1 && s.modified == 1 &&
              s.moved == 1 && s.renamed == 1 && s.other == 0,
          "summarizeAstDiff tallies every change kind accurately");
}

} // namespace

int main() {
    testClangToolHelpers();
    testLuaPluginHostSeam();
    testAstDiffSummary();

    std::cout << "[workflow_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
