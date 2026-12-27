// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "ext/plugin_registry.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace zd::ext {

struct LuaScriptManifest {
    std::string id;
    std::filesystem::path path;
    bool loaded = false;
};

/// Optional Lua plugin host seam (inspired by luce-editor's plugin composition).
/// Enabled via CMake `-DZD_ENABLE_LUA=ON`; when OFF, script discovery remains active
/// and loading returns a clear diagnostic without pulling Lua into the default build.
/// Scripts run in a restricted sandbox (no os/io/package/debug libraries, no
/// load/dofile/require) and their commands/hooks are unregistered on reset().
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

    /// Unregisters all callbacks, shuts down the Lua VM, and clears loaded scripts/logs.
    void reset();

  private:
    struct Impl;
    std::vector<LuaScriptManifest> scripts_;
    std::vector<std::string> logs_;
    std::unique_ptr<Impl> impl_;
};

} // namespace zd::ext
