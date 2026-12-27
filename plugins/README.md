# Zero Deaths External Plugins

This folder holds optional external plugins discovered automatically by Zero Deaths at startup:

- **`hello_zd.wasm`** — Minimal valid WebAssembly v1 binary module (custom section `zd.meta`). Discovered and header-validated by `WasmExtensionHost` even with `-DZD_ENABLE_EXTISM=OFF`; full sandboxed execution activates when built with `-DZD_ENABLE_EXTISM=ON`.
- **`hello_zd.lua`** — Sample Lua 5.4 plugin exercising `zd.log`, `zd.register_command`, and `zd.on("onProjectOpen" / "onBuildComplete")`. Discovered automatically when built with `-DZD_ENABLE_LUA=OFF`; executed when built with `-DZD_ENABLE_LUA=ON`.

Both plugins are proprietary (All Rights Reserved, see LICENSE) and follow the Foundry / Resolve / Pulse contract.
