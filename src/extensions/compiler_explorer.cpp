// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/compiler_explorer.hpp"

namespace zd::extensions {

void CompilerExplorerBridge::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Macro & Compiler Explorer Bridge";
    m.version = "1.0.0";
    m.kind = ExtensionKind::ToolIntegration;
    m.capabilities = {"process.launch:compiler", "diagnostics.publish"};
    m.provides = {"cpp.explorer"};
    m.ownsTargets = {"cpp_disasm_provider"};
    m.priority = 53;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.explorer";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "EXPLORER_READY";
        ev.title = "Compiler Explorer Bridge loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

const char* CompilerExplorerBridge::modeLabel(CompilerViewMode mode) {
    switch (mode) {
    case CompilerViewMode::Assembly: return "Assembly (-S)";
    case CompilerViewMode::Preprocessed: return "Preprocessed (-E)";
    case CompilerViewMode::LlvmIr: return "LLVM IR (-emit-llvm -S)";
    }
    return "Assembly";
}

std::vector<std::string> CompilerExplorerBridge::buildArgs(const std::filesystem::path& sourceFile,
                                                           CompilerViewMode mode,
                                                           const std::string& optLevel) {
    std::vector<std::string> args = {"-std=c++20"};
    if (mode == CompilerViewMode::Preprocessed) {
        args.push_back("-E");
        args.push_back("-P");
    } else if (mode == CompilerViewMode::LlvmIr) {
        args.push_back(optLevel.empty() ? "-O2" : optLevel);
        args.push_back("-S");
        args.push_back("-emit-llvm");
    } else {
        args.push_back(optLevel.empty() ? "-O2" : optLevel);
        args.push_back("-S");
    }
    args.push_back("-o");
    args.push_back("-");
    args.push_back(sourceFile.string());
    return args;
}

} // namespace zd::extensions
