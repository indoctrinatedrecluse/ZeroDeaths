// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "core/version.hpp"
#include "ext/lua_plugin_host.hpp"

#include <algorithm>

#ifdef ZD_ENABLE_LUA
extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}
#endif

namespace zd::ext {

namespace {

#ifdef ZD_ENABLE_LUA
struct LuaHostContext {
    PluginRegistry* registry = nullptr;
    std::vector<std::string>* logs = nullptr;
};

int luaZdLog(lua_State* L) {
    auto* ctx = static_cast<LuaHostContext*>(lua_touserdata(L, lua_upvalueindex(1)));
    const char* msg = luaL_checkstring(L, 1);
    if (ctx && ctx->logs && msg) {
        ctx->logs->push_back(msg);
    }
    return 0;
}

int luaZdVersion(lua_State* L) {
    lua_pushstring(L, ZD_APP_VERSION);
    return 1;
}

int luaZdRegisterCommand(lua_State* L) {
    auto* ctx = static_cast<LuaHostContext*>(lua_touserdata(L, lua_upvalueindex(1)));
    if (!ctx || !ctx->registry) return 0;
    const char* id = luaL_checkstring(L, 1);
    const char* title = luaL_checkstring(L, 2);
    const char* category = luaL_optstring(L, 3, "Plugin");
    luaL_checktype(L, 4, LUA_TFUNCTION);

    lua_pushvalue(L, 4);
    const int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
    ctx->registry->registerCommand({
        id,
        title,
        category,
        [L, fnRef]() -> bool {
            lua_rawgeti(L, LUA_REGISTRYINDEX, fnRef);
            if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
                lua_pop(L, 1);
                return false;
            }
            const bool ok = lua_isnil(L, -1) ? true : (lua_toboolean(L, -1) != 0);
            lua_pop(L, 1);
            return ok;
        },
    });
    return 0;
}

int luaZdOnHook(lua_State* L) {
    auto* ctx = static_cast<LuaHostContext*>(lua_touserdata(L, lua_upvalueindex(1)));
    if (!ctx || !ctx->registry) return 0;
    const char* hookName = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);

    lua_pushvalue(L, 2);
    const int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
    ctx->registry->subscribeHook(hookName, [L, fnRef](const HookEvent& ev) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, fnRef);
        lua_pushstring(L, ev.payload.c_str());
        if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
            lua_pop(L, 1);
        }
    });
    return 0;
}
#endif

} // namespace

LuaPluginHost::LuaPluginHost() = default;

LuaPluginHost::~LuaPluginHost() {
    reset();
}

void LuaPluginHost::reset() {
#ifdef ZD_ENABLE_LUA
    if (luaState_) {
        lua_close(static_cast<lua_State*>(luaState_));
        luaState_ = nullptr;
    }
    if (hostCtx_) {
        delete static_cast<LuaHostContext*>(hostCtx_);
        hostCtx_ = nullptr;
    }
#endif
    scripts_.clear();
    logs_.clear();
}

bool LuaPluginHost::isLuaEnabled() {
#ifdef ZD_ENABLE_LUA
    return true;
#else
    return false;
#endif
}

std::vector<LuaScriptManifest> LuaPluginHost::discoverScripts(const std::filesystem::path& pluginsDir) {
    std::vector<LuaScriptManifest> out;
    std::error_code ec;
    if (pluginsDir.empty() || !std::filesystem::exists(pluginsDir, ec)) {
        return out;
    }
    for (const auto& entry : std::filesystem::directory_iterator(pluginsDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (entry.path().extension() == ".lua") {
            out.push_back({entry.path().stem().string(), entry.path(), false});
        }
    }
    std::sort(out.begin(), out.end(),
              [](const LuaScriptManifest& a, const LuaScriptManifest& b) {
                  return a.id < b.id;
              });
    return out;
}

bool LuaPluginHost::loadScript(const std::filesystem::path& scriptPath,
                               PluginRegistry& registry,
                               std::string* errorOut) {
#ifdef ZD_ENABLE_LUA
    if (!luaState_) {
        lua_State* L = luaL_newstate();
        if (!L) {
            if (errorOut) *errorOut = "luaL_newstate failed";
            return false;
        }
        luaL_openlibs(L);
        luaState_ = L;
        auto* ctx = new LuaHostContext();
        ctx->registry = &registry;
        ctx->logs = &logs_;
        hostCtx_ = ctx;
    }
    auto* L = static_cast<lua_State*>(luaState_);
    auto* ctx = static_cast<LuaHostContext*>(hostCtx_);
    ctx->registry = &registry;
    ctx->logs = &logs_;

    lua_newtable(L);
    lua_pushlightuserdata(L, ctx);
    lua_pushcclosure(L, luaZdLog, 1);
    lua_setfield(L, -2, "log");

    lua_pushcfunction(L, luaZdVersion);
    lua_setfield(L, -2, "version");

    lua_pushlightuserdata(L, ctx);
    lua_pushcclosure(L, luaZdRegisterCommand, 1);
    lua_setfield(L, -2, "register_command");

    lua_pushlightuserdata(L, ctx);
    lua_pushcclosure(L, luaZdOnHook, 1);
    lua_setfield(L, -2, "on");

    lua_setglobal(L, "zd");

    if (luaL_dofile(L, scriptPath.string().c_str()) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        if (errorOut) *errorOut = err ? std::string(err) : "Lua script execution error";
        lua_pop(L, 1);
        scripts_.push_back({scriptPath.stem().string(), scriptPath, false});
        return false;
    }
    scripts_.push_back({scriptPath.stem().string(), scriptPath, true});
    return true;
#else
    (void)registry;
    scripts_.push_back({scriptPath.stem().string(), scriptPath, false});
    if (errorOut) {
        *errorOut = "Lua plugin host is disabled in this build (reconfigure with -DZD_ENABLE_LUA=ON)";
    }
    return false;
#endif
}

} // namespace zd::ext
