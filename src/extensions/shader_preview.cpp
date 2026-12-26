// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/shader_preview.hpp"

#include "extensions/cli_exec.hpp"
#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

void emitShaderEvent(zd::events::EventHub* pulse,
                     zd::events::EventSeverity sev,
                     const std::string& code,
                     const std::string& title,
                     const std::string& msg,
                     const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.shader_preview";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.dedupKey = dedupKey;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace

void ShaderPreview::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Shader Lab (GLSL/HLSL Preview & Validator)";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"ui.canvas", "workspace.read", "shader.validate", "workspace.write"};
    m.provides = {"ui.shader_lab", "shader.validator"};
    m.ownsTargets = {"shader_preview_panel"};
    m.priority = 58;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));

    emitShaderEvent(pulse, zd::events::EventSeverity::Info, "SHADER_LAB_READY",
                    "Shader Lab loaded",
                    "Parses GLSL/HLSL uniforms, validates syntax/tooling, and previews live shader ramps.",
                    "ext.shader_preview.ready");
}

ShaderAnalysis ShaderPreview::analyzeSource(const std::string& source,
                                            const std::string& fileExtHint) {
    ShaderAnalysis a;
    const std::string ext = toLowerCopy(fileExtHint);
    const bool isHlsl = (ext == ".hlsl" || ext == ".fx" ||
                         source.find("cbuffer ") != std::string::npos ||
                         source.find("SV_Target") != std::string::npos ||
                         source.find("SV_Position") != std::string::npos);
    a.language = isHlsl ? "HLSL" : "GLSL";

    static const std::regex kUniformRe(
        R"re(\buniform\s+([A-Za-z_][A-Za-z0-9_]*)\s+([A-Za-z_][A-Za-z0-9_]*))re");
    static const std::regex kGlslInRe(
        R"re(\bin\s+([A-Za-z_][A-Za-z0-9_]*\s+[A-Za-z_][A-Za-z0-9_]*)\s*;)re");
    static const std::regex kGlslOutRe(
        R"re(\bout\s+([A-Za-z_][A-Za-z0-9_]*\s+[A-Za-z_][A-Za-z0-9_]*)\s*;)re");
    static const std::regex kHlslFieldRe(
        R"re(^\s*(float[234]?|int[234]?|uint[234]?|bool|Texture2D|SamplerState)\s+([A-Za-z_][A-Za-z0-9_]*)\s*;)re");
    static const std::regex kEntryRe(
        R"re(\b(?:void|float4)\s+(main|VSMain|PSMain|CSMain|vs_main|ps_main)\s*\()re");

    std::istringstream iss(source);
    std::string line;
    int lineNo = 0;
    int braceDepth = 0;
    bool inCbuffer = false;
    while (std::getline(iss, line)) {
        ++lineNo;
        for (char c : line) {
            if (c == '{') ++braceDepth;
            else if (c == '}') --braceDepth;
        }
        if (braceDepth < 0) {
            a.diagnostics.push_back({lineNo, "error", "Unexpected closing brace '}'"});
            braceDepth = 0;
        }
        if (line.find("cbuffer ") != std::string::npos) inCbuffer = true;
        if (inCbuffer && line.find('}') != std::string::npos) inCbuffer = false;

        std::smatch m;
        if (std::regex_search(line, m, kUniformRe)) {
            a.uniforms.push_back({m[1].str(), m[2].str()});
        } else if (inCbuffer && std::regex_search(line, m, kHlslFieldRe)) {
            a.uniforms.push_back({m[1].str(), m[2].str()});
        }
        if (std::regex_search(line, m, kGlslInRe)) a.inputs.push_back(m[1].str());
        if (std::regex_search(line, m, kGlslOutRe)) a.outputs.push_back(m[1].str());
        if (std::regex_search(line, m, kEntryRe)) a.entryPoints.push_back(m[1].str());
    }
    if (braceDepth != 0) {
        a.diagnostics.push_back({lineNo, "error", "Unbalanced braces: " + std::to_string(braceDepth) + " unclosed '{'"});
    }
    if (a.entryPoints.empty()) {
        a.diagnostics.push_back({1, "warning", "No shader entry point detected (main / VSMain / PSMain / CSMain)."});
    }
    return a;
}

ShaderAnalysis ShaderPreview::validateWithTooling(const std::string& source,
                                                  const std::filesystem::path& sourcePath,
                                                  zd::resolver::OperationCoordinator& coordinator,
                                                  zd::events::EventHub* pulse) const {
    auto analysis = analyzeSource(source, sourcePath.extension().string());
    const auto lease = coordinator.tryAcquire("ext:shader_preview:validate", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return analysis;

    if (!sourcePath.empty() && std::filesystem::is_regular_file(sourcePath)) {
        const std::string tool = (analysis.language == "HLSL") ? "dxc" : "glslangValidator";
        const auto args = (analysis.language == "HLSL")
            ? std::vector<std::string>{"-T", "ps_6_0", sourcePath.string()}
            : std::vector<std::string>{sourcePath.string()};
        const auto r = detail::runCliQuiet(sourcePath.parent_path(), tool, args, 8000);
        if (r.started) {
            analysis.externalValidatorRan = true;
            analysis.validatorName = tool;
            if (r.exitCode != 0) {
                std::istringstream iss(r.stdoutText + "\n" + r.stderrText);
                std::string line;
                while (std::getline(iss, line)) {
                    const std::string t = detail::trimCli(line);
                    if (!t.empty()) {
                        analysis.diagnostics.push_back({0, "error", t});
                    }
                }
            }
        }
    }
    coordinator.release(lease);

    emitShaderEvent(pulse,
                    analysis.diagnostics.empty() ? zd::events::EventSeverity::Success
                                                 : zd::events::EventSeverity::Warning,
                    "SHADER_VALIDATED",
                    "Shader analysis complete (" + analysis.language + ")",
                    std::to_string(analysis.uniforms.size()) + " uniform(s), " +
                        std::to_string(analysis.diagnostics.size()) + " diagnostic(s).");
    return analysis;
}

bool ShaderPreview::savePreset(const std::filesystem::path& outPath,
                               const std::vector<ShaderUniform>& uniforms,
                               zd::preservation::PreservationService& preservation,
                               zd::resolver::OperationCoordinator& coordinator,
                               zd::events::EventHub* pulse,
                               std::string* errorOut) const {
    const auto lease = coordinator.tryAcquire("ext:shader_preview:preset", kExtensionId,
                                              zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Shader preset lease busy.";
        return false;
    }
    json arr = json::array();
    for (const auto& u : uniforms) {
        arr.push_back({
            {"type", u.type},
            {"name", u.name},
            {"value", {u.value[0], u.value[1], u.value[2], u.value[3]}},
        });
    }
    const auto res = preservation.atomicSave(outPath, arr.dump(2), "shader_preset");
    coordinator.release(lease);
    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        return false;
    }
    emitShaderEvent(pulse, zd::events::EventSeverity::Success, "SHADER_PRESET_SAVED",
                    "Saved shader uniform preset", outPath.generic_string() + " saved via WAL.");
    return true;
}

} // namespace zd::extensions
