-- Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
-- Proprietary — see LICENSE file.
--
-- Sample Lua 5.4 plugin for Zero Deaths IDE.
-- Discovered automatically under `plugins/`; executed when built with -DZD_ENABLE_LUA=ON.

zd.log("[hello_zd.lua] Loaded sample Zero Deaths Lua plugin")

zd.register_command("lua.hello_zd", "Sample Lua: Log Greeting", "Plugin", function()
    zd.log("[hello_zd.lua] Hello from Lua 5.4!")
    return true
end)

zd.on("onProjectOpen", function(root)
    zd.log("[hello_zd.lua] Project opened: " .. tostring(root))
end)

zd.on("onBuildComplete", function(status)
    zd.log("[hello_zd.lua] Build finished: " .. tostring(status))
end)
