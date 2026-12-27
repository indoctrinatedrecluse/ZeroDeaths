// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <string>
#include <vector>

namespace zd::extensions {

struct DoxygenWarning {
    std::string file;
    int line = 1;
    std::string message;
};

/// Doxygen / Docstring Generator (`zd.docs.doxygen`).
class DocGenerator {
  public:
    static constexpr const char* kExtensionId = "zd.docs.doxygen";
    static constexpr const char* kResourceKey = "docs.output";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    /// Generates a Doxygen comment block from a C/C++ function signature line.
    static std::string generateDocstring(const std::string& signatureLine);
    static std::vector<DoxygenWarning> parseWarnings(const std::string& rawOutput);

    std::string generateWithLease(const std::string& signatureLine,
                                  zd::resolver::OperationCoordinator& coordinator,
                                  zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
