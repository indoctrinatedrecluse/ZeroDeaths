-- Copyright 2026 ZeroDeaths Contributors
-- SPDX-License-Identifier: Apache-2.0
-- Sample Lua 5.4 plugin loaded when Zero Deaths is built with -DZD_ENABLE_LUA=ON.

zd.log("hello_zd.lua initialized")

zd.register_command("plugin.hello_zd", "Plugin: Hello Zero Deaths", "Plugin", function()
    zd.log("Hello from Lua 5.4 inside Zero Deaths!")
    return true
end)

zd.on("onProjectOpen", function(root)
    zd.log("Opened workspace: " .. tostring(root))
end)
