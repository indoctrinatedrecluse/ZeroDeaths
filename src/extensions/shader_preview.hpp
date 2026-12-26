// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct ShaderUniform {
    std::string type;  // "float", "vec2", "vec3", "vec4", "int", "sampler2D", "float4", etc.
    std::string name;
    float value[4] = {0.5f, 0.25f, 0.35f, 1.0f};
};

struct ShaderDiagnostic {
    int line = 0;
    std::string severity; // "error", "warning"
    std::string message;
};

struct ShaderAnalysis {
    std::string language; // "GLSL", "HLSL"
    std::vector<ShaderUniform> uniforms;
    std::vector<std::string> inputs;
    std::vector<std::string> outputs;
    std::vector<std::string> entryPoints;
    std::vector<ShaderDiagnostic> diagnostics;
    bool externalValidatorRan = false;
    std::string validatorName;
};

/// Shader Lab — GLSL/HLSL Validator & Uniform Inspector (`zd.ui.shader_preview`).
class ShaderPreview {
  public:
    static constexpr const char* kExtensionId = "zd.ui.shader_preview";

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Parses GLSL or HLSL source, extracts uniforms/IO/entry points, and runs syntax checks.
    static ShaderAnalysis analyzeSource(const std::string& source,
                                        const std::string& fileExtHint = ".frag");

    /// Runs `glslangValidator` / `dxc` if present on PATH; always returns built-in analysis too.
    ShaderAnalysis validateWithTooling(const std::string& source,
                                       const std::filesystem::path& sourcePath,
                                       zd::resolver::OperationCoordinator& coordinator,
                                       zd::events::EventHub* pulse = nullptr) const;

    /// Saves uniform preset values atomically via WAL.
    bool savePreset(const std::filesystem::path& outPath,
                    const std::vector<ShaderUniform>& uniforms,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub* pulse = nullptr,
                    std::string* errorOut = nullptr) const;
};

} // namespace zd::extensions
