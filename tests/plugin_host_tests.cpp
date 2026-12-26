// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "core/version.hpp"
#include "ext/lua_plugin_host.hpp"
#include "ext/plugin_registry.hpp"
#include "extensions/wasm_extension_host.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool cond, const char* msg) {
    if (cond) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "FAIL: " << msg << "\n";
    }
}

} // namespace

int main() {
    // 1. PluginRegistry command & hook lifecycle
    zd::ext::PluginRegistry reg;
    bool cmdRan = false;
    reg.registerCommand({"zd.test.cmd", "Test Cmd", "Test", [&]() { cmdRan = true; return true; }});
    check(reg.commandCount() == 1, "PluginRegistry stores registered command");
    check(reg.executeCommand("zd.test.cmd") && cmdRan, "PluginRegistry executes registered command");
    check(!reg.executeCommand("zd.test.missing"), "PluginRegistry returns false for missing command");

    int hookHits = 0;
    reg.subscribeHook("on_test", [&](const zd::ext::HookEvent& ev) {
        if (ev.payload == "ping") ++hookHits;
    });
    const auto delivered = reg.emitHook({"on_test", "ping"});
    check(delivered == 1 && hookHits == 1, "PluginRegistry delivers hook events");

    // 2. Lua 5.4 plugin host seam & discovery
    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_plugin_host_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);
    {
        std::ofstream luaOut(tmpDir / "alpha.lua");
        luaOut << "zd.log('hello:' .. zd.version())\n"
                  "zd.register_command('lua.alpha_cmd', 'Alpha Cmd', 'Plugin', function()\n"
                  "    zd.log('cmd_executed')\n"
                  "    return true\n"
                  "end)\n"
                  "zd.on('onAlphaHook', function(p)\n"
                  "    zd.log('hook:' .. tostring(p))\n"
                  "end)\n";
    }
    {
        std::ofstream badLua(tmpDir / "broken.lua");
        badLua << "function syntax_error(\n";
    }
    const auto luaScripts = zd::ext::LuaPluginHost::discoverScripts(tmpDir);
    check(luaScripts.size() == 2 && luaScripts[0].id == "alpha", "LuaPluginHost discovers .lua scripts");
    zd::ext::LuaPluginHost luaHost;
    std::string luaErr;
    const bool luaLoaded = luaHost.loadScript(tmpDir / "alpha.lua", reg, &luaErr);
    if (!zd::ext::LuaPluginHost::isLuaEnabled()) {
        check(!luaLoaded && !luaErr.empty(), "Disabled Lua host reports clear opt-in message");
    } else {
        check(luaLoaded, "Enabled Lua host loads alpha.lua cleanly");
        check(!luaHost.logs().empty() && luaHost.logs()[0] == std::string("hello:") + ZD_APP_VERSION,
              "Lua script calls zd.log() and zd.version()");
        check(reg.executeCommand("lua.alpha_cmd"), "Lua-registered command executes cleanly");
        reg.emitHook({"onAlphaHook", "42"});
        bool sawCmd = false, sawHook = false;
        for (const auto& l : luaHost.logs()) {
            if (l == "cmd_executed") sawCmd = true;
            if (l == "hook:42") sawHook = true;
        }
        check(sawCmd && sawHook, "Lua command & hook callbacks both logged output");

        // Syntax error reporting
        std::string synErr;
        check(!luaHost.loadScript(tmpDir / "broken.lua", reg, &synErr) && !synErr.empty(),
              "Lua host reports syntax error cleanly without crashing");

        // Reset & multi-host isolation check
        luaHost.reset();
        check(luaHost.scripts().empty() && luaHost.logs().empty(), "LuaPluginHost::reset() clears state");
    }

    // 3. Extism WASM plugin host header validation & discovery
    const auto goodWasm = tmpDir / "good.wasm";
    const auto badWasm = tmpDir / "bad.wasm";
    {
        std::ofstream out(goodWasm, std::ios::binary);
        const char hdr[8] = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};
        out.write(hdr, sizeof(hdr));
    }
    {
        std::ofstream out(badWasm, std::ios::binary);
        out << "NOT_WASM";
    }
    check(zd::extensions::WasmExtensionHost::hasValidWasmHeader(goodWasm), "Accepts valid WASM v1 header");
    check(!zd::extensions::WasmExtensionHost::hasValidWasmHeader(badWasm), "Rejects corrupt WASM header");

    const auto wasmList = zd::extensions::WasmExtensionHost::discoverPlugins(tmpDir);
    check(wasmList.size() == 2, "WasmExtensionHost discovers both .wasm files");
    zd::extensions::WasmExtensionHost wasmHost;
    std::string wasmErr;
    check(!wasmHost.loadPlugin(badWasm, {}, false, &wasmErr), "Refuses to load invalid WASM header");
    if (!zd::extensions::WasmExtensionHost::isExtismEnabled()) {
        check(!wasmHost.loadPlugin(goodWasm, {}, false, &wasmErr) && !wasmErr.empty(),
              "Disabled Extism host reports clear opt-in message");
    }

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "plugin_host_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
