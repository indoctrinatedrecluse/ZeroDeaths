// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "ext/plugin_registry.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::ext {

struct LuaScriptManifest {
    std::string id;
    std::filesystem::path path;
    bool loaded = false;
};

/// Optional Lua 5.4 plugin host seam (inspired by luce-editor's plugin composition).
/// Enabled via CMake `-DZD_ENABLE_LUA=ON`; when OFF, script discovery remains active
/// and loading returns a clear diagnostic without pulling Lua into the default build.
class LuaPluginHost {
  public:
    LuaPluginHost();
    ~LuaPluginHost();

    LuaPluginHost(const LuaPluginHost&) = delete;
    LuaPluginHost& operator=(const LuaPluginHost&) = delete;

    static bool isLuaEnabled();

    /// Scans `pluginsDir` for `*.lua` scripts sorted alphabetically.
    static std::vector<LuaScriptManifest> discoverScripts(const std::filesystem::path& pluginsDir);

    /// Loads and executes a single Lua plugin script, registering commands and hooks
    /// against `registry`. Safe no-op returning `false` when `ZD_ENABLE_LUA` is OFF.
    bool loadScript(const std::filesystem::path& scriptPath,
                    PluginRegistry& registry,
                    std::string* errorOut = nullptr);

    const std::vector<LuaScriptManifest>& scripts() const { return scripts_; }
    const std::vector<std::string>& logs() const { return logs_; }

    /// Shuts down the Lua VM and clears loaded scripts/logs (for clean reload).
    void reset();

  private:
    std::vector<LuaScriptManifest> scripts_;
    std::vector<std::string> logs_;
#ifdef ZD_ENABLE_LUA
    void* luaState_ = nullptr;
    void* hostCtx_ = nullptr;
#endif
};

} // namespace zd::ext
