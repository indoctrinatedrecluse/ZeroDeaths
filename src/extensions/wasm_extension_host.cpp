// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/wasm_extension_host.hpp"

#include <algorithm>
#include <array>
#include <fstream>

#ifdef ZD_ENABLE_EXTISM
#include <extism.hpp>
#endif

namespace zd::extensions {

#ifdef ZD_ENABLE_EXTISM
struct WasmExtensionHost::Impl {
    std::unordered_map<std::string, std::unique_ptr<extism::Plugin>> handles;
};
#endif

WasmExtensionHost::WasmExtensionHost()
#ifdef ZD_ENABLE_EXTISM
    : impl_(std::make_unique<Impl>())
#endif
{
}

WasmExtensionHost::~WasmExtensionHost() = default;

bool WasmExtensionHost::isExtismEnabled() {
#ifdef ZD_ENABLE_EXTISM
    return true;
#else
    return false;
#endif
}

bool WasmExtensionHost::hasValidWasmHeader(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::array<unsigned char, 8> hdr{};
    in.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
    if (in.gcount() != static_cast<std::streamsize>(hdr.size())) return false;
    // Standard WebAssembly binary preamble: "\0asm" followed by version 1 (LE)
    return hdr[0] == 0x00 && hdr[1] == 0x61 && hdr[2] == 0x73 && hdr[3] == 0x6D &&
           hdr[4] == 0x01 && hdr[5] == 0x00 && hdr[6] == 0x00 && hdr[7] == 0x00;
}

std::vector<WasmPluginInfo> WasmExtensionHost::discoverPlugins(const std::filesystem::path& pluginsDir) {
    std::vector<WasmPluginInfo> out;
    std::error_code ec;
    if (pluginsDir.empty() || !std::filesystem::exists(pluginsDir, ec)) {
        return out;
    }
    for (const auto& entry : std::filesystem::directory_iterator(pluginsDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (entry.path().extension() != ".wasm") continue;
        WasmPluginInfo info;
        info.id = entry.path().stem().string();
        info.path = entry.path();
        info.sizeBytes = static_cast<std::size_t>(entry.file_size(ec));
        info.validWasmHeader = hasValidWasmHeader(entry.path());
        info.loaded = false;
        out.push_back(std::move(info));
    }
    std::sort(out.begin(), out.end(),
              [](const WasmPluginInfo& a, const WasmPluginInfo& b) {
                  return a.id < b.id;
              });
    return out;
}

bool WasmExtensionHost::loadPlugin(const std::filesystem::path& wasmPath,
                                   const std::vector<std::string>& allowedHosts,
                                   bool enableWasi,
                                   std::string* errorOut) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(wasmPath, ec)) {
        if (errorOut) *errorOut = "WASM plugin file not found: " + wasmPath.string();
        return false;
    }
    if (!hasValidWasmHeader(wasmPath)) {
        if (errorOut) *errorOut = "Invalid WebAssembly binary header: " + wasmPath.string();
        return false;
    }

#ifdef ZD_ENABLE_EXTISM
    try {
        extism::Manifest manifest = extism::Manifest::wasmPath(wasmPath.string());
        for (const auto& host : allowedHosts) {
            manifest.allowHost(host);
        }
        auto plugin = std::make_unique<extism::Plugin>(manifest, enableWasi);
        WasmPluginInfo info;
        info.id = wasmPath.stem().string();
        info.path = wasmPath;
        info.sizeBytes = static_cast<std::size_t>(std::filesystem::file_size(wasmPath, ec));
        info.validWasmHeader = true;
        info.loaded = true;
        info.allowedHosts = allowedHosts;
        impl_->handles[info.id] = std::move(plugin);
        bool replaced = false;
        for (auto& existing : plugins_) {
            if (existing.id == info.id) {
                existing = info;
                replaced = true;
                break;
            }
        }
        if (!replaced) plugins_.push_back(std::move(info));
        return true;
    } catch (const std::exception& ex) {
        if (errorOut) *errorOut = std::string("Extism load failed: ") + ex.what();
        return false;
    }
#else
    (void)allowedHosts;
    (void)enableWasi;
    if (errorOut) {
        *errorOut = "Extism WASM runtime disabled in this build (configure with -DZD_ENABLE_EXTISM=ON).";
    }
    return false;
#endif
}

bool WasmExtensionHost::call(const std::string& pluginId,
                             const std::string& functionName,
                             const std::string& input,
                             std::string& outputOut,
                             std::string* errorOut) {
#ifdef ZD_ENABLE_EXTISM
    auto it = impl_->handles.find(pluginId);
    if (it == impl_->handles.end()) {
        if (errorOut) *errorOut = "WASM plugin not loaded: " + pluginId;
        return false;
    }
    try {
        auto out = it->second->call(functionName, input);
        outputOut = std::string(out.string());
        return true;
    } catch (const std::exception& ex) {
        if (errorOut) *errorOut = std::string("Extism call failed: ") + ex.what();
        return false;
    }
#else
    (void)pluginId;
    (void)functionName;
    (void)input;
    (void)outputOut;
    if (errorOut) {
        *errorOut = "Extism WASM runtime disabled in this build (configure with -DZD_ENABLE_EXTISM=ON).";
    }
    return false;
#endif
}

} // namespace zd::extensions
