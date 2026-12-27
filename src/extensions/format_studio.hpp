// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>

namespace zd::extensions {

struct ClangFormatConfig {
    std::string basedOnStyle = "LLVM"; // LLVM, Google, Chromium, Mozilla, WebKit, Microsoft
    std::string standard = "c++20";
    int indentWidth = 4;
    int columnLimit = 120;
    std::string pointerAlignment = "Left"; // Left, Right, Middle
    std::string breakBeforeBraces = "Attach"; // Attach, Allman, Stroustrup
    bool useTab = false;
    bool sortIncludes = true;
};

/// Clang-Format Style Designer (`zd.code.format_studio`).
class FormatStudio {
  public:
    static constexpr const char* kExtensionId = "zd.code.format_studio";
    static constexpr const char* kResourceKey = "code.format.config";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::string toYaml(const ClangFormatConfig& cfg);
    static bool fromYaml(const std::string& yaml, ClangFormatConfig& out);

    bool saveClangFormat(const std::filesystem::path& workspaceRoot,
                           const ClangFormatConfig& cfg,
                           zd::preservation::PreservationService& preservation,
                           zd::resolver::OperationCoordinator& coordinator,
                           zd::events::EventHub& pulse,
                           std::string* errorOut = nullptr) const;
};

} // namespace zd::extensions
