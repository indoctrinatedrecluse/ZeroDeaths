// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "core/version.hpp"
#include "ext/lua_plugin_host.hpp"

#include <algorithm>

#ifdef ZD_ENABLE_LUA
#include <memory>
#include <mutex>
#include <utility>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}
#endif

namespace zd::ext {

namespace {

#ifdef ZD_ENABLE_LUA
struct LuaVm {
    lua_State* L = nullptr;
    std::mutex mutex;
};

struct LuaHostContext {
    struct CommandRegistration {
        std::string id;
        int fnRef = LUA_NOREF;
    };
    struct HookRegistration {
        std::string name;
        HookHandle handle = 0;
        int fnRef = LUA_NOREF;
    };
    PluginRegistry* registry = nullptr;
    std::vector<std::string>* logs = nullptr;
    std::shared_ptr<LuaVm> vm;
    std::vector<CommandRegistration> commands;
    std::vector<HookRegistration> hooks;
};

// Restricted library set: no os/io/package/debug libraries and no dynamic code
// loaders (load/loadfile/dofile/require), so workspace plugins cannot spawn
// processes, touch the filesystem, or load native code on their own.
void openSandboxedLibs(lua_State* L) {
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_pop(L, 1);
    for (const char* name : {"load", "loadstring", "loadfile", "dofile", "require",
                             "collectgarbage", "print"}) {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }
}

int luaZdLog(lua_State* L) {
    auto* ctx = static_cast<LuaHostContext*>(lua_touserdata(L, lua_upvalueindex(1)));
    if (ctx && ctx->logs && lua_gettop(L) >= 1) {
        size_t len = 0;
        const char* msg = luaL_tolstring(L, 1, &len);
        if (msg) ctx->logs->push_back(std::string(msg, len));
        lua_pop(L, 1);
    }
    return 0;
}

int luaZdVersion(lua_State* L) {
    lua_pushstring(L, ZD_APP_VERSION);
    return 1;
}

int luaZdRegisterCommand(lua_State* L) {
    auto* ctx = static_cast<LuaHostContext*>(lua_touserdata(L, lua_upvalueindex(1)));
    if (!ctx || !ctx->registry || !ctx->vm) return 0;
    const char* id = luaL_checkstring(L, 1);
    const char* title = luaL_checkstring(L, 2);
    const char* category = luaL_optstring(L, 3, "Plugin");
    luaL_checktype(L, 4, LUA_TFUNCTION);
    if (!id || !id[0]) return 0;

    // Never let a plugin silently replace an existing (core or other plugin) command.
    if (ctx->registry->hasCommand(id)) {
        lua_pushboolean(L, 0);
        return 1;
    }

    lua_pushvalue(L, 4);
    const int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
    std::shared_ptr<LuaVm> vm = ctx->vm;
    LuaHostContext* ctxRaw = ctx;
    const std::string cmdId = id;
    ctx->commands.push_back({cmdId, fnRef});
    ctx->registry->registerCommand({
        id,
        title ? title : "",
        category ? category : "Plugin",
        [vm, fnRef, ctxRaw, cmdId]() -> bool {
            std::lock_guard<std::mutex> lock(vm->mutex);
            if (!vm->L) return false;
            lua_State* Ls = vm->L;
            lua_rawgeti(Ls, LUA_REGISTRYINDEX, fnRef);
            if (lua_pcall(Ls, 0, 1, 0) != LUA_OK) {
                const char* err = lua_tostring(Ls, -1);
                if (ctxRaw && ctxRaw->logs) {
                    ctxRaw->logs->push_back("[command " + cmdId + "] " +
                                            (err ? err : "execution error"));
                }
                lua_pop(Ls, 1);
                return false;
            }
            const bool ok = lua_isnil(Ls, -1) ? true : (lua_toboolean(Ls, -1) != 0);
            lua_pop(Ls, 1);
            return ok;
        },
    });
    lua_pushboolean(L, 1);
    return 1;
}

int luaZdOnHook(lua_State* L) {
    auto* ctx = static_cast<LuaHostContext*>(lua_touserdata(L, lua_upvalueindex(1)));
    if (!ctx || !ctx->registry || !ctx->vm) return 0;
    const char* hookName = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (!hookName || !hookName[0]) return 0;

    lua_pushvalue(L, 2);
    const int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
    std::shared_ptr<LuaVm> vm = ctx->vm;
    LuaHostContext* ctxRaw = ctx;
    const std::string hookNameStr = hookName;
    const HookHandle handle = ctx->registry->subscribeHook(
        hookName, [vm, fnRef, ctxRaw, hookNameStr](const HookEvent& ev) {
            std::lock_guard<std::mutex> lock(vm->mutex);
            if (!vm->L) return;
            lua_State* Ls = vm->L;
            lua_rawgeti(Ls, LUA_REGISTRYINDEX, fnRef);
            lua_pushstring(Ls, ev.payload.c_str());
            if (lua_pcall(Ls, 1, 0, 0) != LUA_OK) {
                const char* err = lua_tostring(Ls, -1);
                if (ctxRaw && ctxRaw->logs) {
                    ctxRaw->logs->push_back("[hook " + hookNameStr + "] " +
                                            (err ? err : "execution error"));
                }
                lua_pop(Ls, 1);
            }
        });
    if (handle != 0) {
        ctx->hooks.push_back({hookNameStr, handle, fnRef});
    } else {
        luaL_unref(L, LUA_REGISTRYINDEX, fnRef);
    }
    return 0;
}
#endif

} // namespace

#ifdef ZD_ENABLE_LUA
struct LuaPluginHost::Impl {
    std::shared_ptr<LuaVm> vm;
    std::unique_ptr<LuaHostContext> ctx;
};
#else
struct LuaPluginHost::Impl {};
#endif

LuaPluginHost::LuaPluginHost() = default;

LuaPluginHost::~LuaPluginHost() {
    reset();
}

void LuaPluginHost::reset() {
#ifdef ZD_ENABLE_LUA
    if (impl_) {
        if (impl_->ctx && impl_->ctx->registry) {
            for (const auto& h : impl_->ctx->hooks) {
                impl_->ctx->registry->unsubscribeHook(h.name, h.handle);
            }
            for (const auto& c : impl_->ctx->commands) {
                impl_->ctx->registry->unregisterCommand(c.id);
            }
        }
        if (impl_->vm) {
            std::lock_guard<std::mutex> lock(impl_->vm->mutex);
            if (impl_->vm->L) {
                lua_close(impl_->vm->L);
                impl_->vm->L = nullptr;
            }
        }
        impl_.reset();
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
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    if (!impl_->vm || !impl_->vm->L) {
        lua_State* L = luaL_newstate();
        if (!L) {
            if (errorOut) *errorOut = "luaL_newstate failed";
            return false;
        }
        openSandboxedLibs(L);
        auto vm = std::make_shared<LuaVm>();
        vm->L = L;
        auto ctx = std::make_unique<LuaHostContext>();
        ctx->vm = vm;
        impl_->vm = std::move(vm);
        impl_->ctx = std::move(ctx);
    }
    auto* L = impl_->vm->L;
    auto* ctx = impl_->ctx.get();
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

    const std::string scriptId = scriptPath.stem().string();
    for (auto it = scripts_.begin(); it != scripts_.end(); ++it) {
        if (it->id != scriptId) continue;
        if (it->loaded) {
            if (it->path == scriptPath) return true;
            if (errorOut) *errorOut = "Duplicate Lua plugin id '" + scriptId + "'";
            return false;
        }
        if (it->path == scriptPath) {
            scripts_.erase(it);
            break;
        }
        if (errorOut) *errorOut = "Duplicate Lua plugin id '" + scriptId + "'";
        return false;
    }

    const std::size_t cmdStart = ctx->commands.size();
    const std::size_t hookStart = ctx->hooks.size();

    if (luaL_dofile(L, scriptPath.string().c_str()) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        if (errorOut) *errorOut = err ? std::string(err) : "Lua script execution error";
        lua_pop(L, 1);

        // Roll back commands/hooks registered before the failing statement.
        while (ctx->commands.size() > cmdStart) {
            const auto reg = ctx->commands.back();
            ctx->commands.pop_back();
            if (ctx->registry) ctx->registry->unregisterCommand(reg.id);
            luaL_unref(L, LUA_REGISTRYINDEX, reg.fnRef);
        }
        while (ctx->hooks.size() > hookStart) {
            const auto reg = ctx->hooks.back();
            ctx->hooks.pop_back();
            if (ctx->registry) ctx->registry->unsubscribeHook(reg.name, reg.handle);
            luaL_unref(L, LUA_REGISTRYINDEX, reg.fnRef);
        }
        scripts_.push_back({scriptId, scriptPath, false});
        return false;
    }
    scripts_.push_back({scriptId, scriptPath, true});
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
