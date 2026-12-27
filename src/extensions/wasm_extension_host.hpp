// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace zd::extensions {

struct WasmPluginInfo {
    std::string id;
    std::filesystem::path path;
    std::size_t sizeBytes = 0;
    bool validWasmHeader = false;
    bool loaded = false;
    std::vector<std::string> allowedHosts;
};

/// Optional Extism (BSD-3-Clause, extism/cpp-sdk) WASM extension host seam.
/// Enabled via CMake `-DZD_ENABLE_EXTISM=ON`; when OFF, `.wasm` discovery and
/// binary header validation remain active while loading reports a clear diagnostic.
class WasmExtensionHost {
  public:
    WasmExtensionHost();
    ~WasmExtensionHost();

    WasmExtensionHost(const WasmExtensionHost&) = delete;
    WasmExtensionHost& operator=(const WasmExtensionHost&) = delete;

    static bool isExtismEnabled();

    /// Checks whether `filePath` starts with the WebAssembly binary magic/version header.
    static bool hasValidWasmHeader(const std::filesystem::path& filePath);

    /// Scans `pluginsDir` for `*.wasm` packages sorted alphabetically.
    static std::vector<WasmPluginInfo> discoverPlugins(const std::filesystem::path& pluginsDir);

    /// Loads a `.wasm` plugin into Extism with explicit host allowlist and WASI toggle.
    bool loadPlugin(const std::filesystem::path& wasmPath,
                    const std::vector<std::string>& allowedHosts = {},
                    bool enableWasi = true,
                    std::string* errorOut = nullptr);

    /// Calls an exported Extism plugin function with raw UTF-8/JSON payload.
    bool call(const std::string& pluginId,
              const std::string& functionName,
              const std::string& input,
              std::string& outputOut,
              std::string* errorOut = nullptr);

    const std::vector<WasmPluginInfo>& plugins() const { return plugins_; }

  private:
    std::vector<WasmPluginInfo> plugins_;
#ifdef ZD_ENABLE_EXTISM
    struct Impl;
    std::unique_ptr<Impl> impl_;
#endif
};

} // namespace zd::extensions
