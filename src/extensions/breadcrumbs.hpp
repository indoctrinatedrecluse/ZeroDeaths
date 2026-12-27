// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "cpp/cpp_tools.hpp"
#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct BreadcrumbTrail {
    std::vector<std::string> pathSegments;
    std::string activeSymbol;
    std::string activeSymbolKind;
    int symbolLine = 0;
};

/// Breadcrumbs & Sticky Symbol Bar (`zd.ui.breadcrumbs`).
class BreadcrumbsExtension {
  public:
    static constexpr const char* kExtensionId = "zd.ui.breadcrumbs";
    static constexpr const char* kResourceKey = "ui.breadcrumbs";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static BreadcrumbTrail buildTrail(const std::filesystem::path& workspaceRoot,
                                      const std::filesystem::path& activeFile,
                                      const std::vector<zd::cpp::OutlineSymbol>& outline,
                                      int caretLine1);

    BreadcrumbTrail buildTrailWithLease(const std::filesystem::path& workspaceRoot,
                                        const std::filesystem::path& activeFile,
                                        const std::vector<zd::cpp::OutlineSymbol>& outline,
                                        int caretLine1,
                                        zd::resolver::OperationCoordinator& coordinator) const;
};

} // namespace zd::extensions
