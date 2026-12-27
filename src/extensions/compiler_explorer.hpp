// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

enum class CompilerViewMode {
    Assembly,
    Preprocessed,
    LlvmIr
};

/// Macro & Compiler Explorer Bridge (`zd.cpp.explorer`).
class CompilerExplorerBridge {
  public:
    static constexpr const char* kExtensionId = "zd.cpp.explorer";
    static constexpr const char* kResourceKey = "cpp.scratch_compile";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<std::string> buildArgs(const std::filesystem::path& sourceFile,
                                              CompilerViewMode mode,
                                              const std::string& optLevel = "-O2");
    static const char* modeLabel(CompilerViewMode mode);
};

} // namespace zd::extensions
