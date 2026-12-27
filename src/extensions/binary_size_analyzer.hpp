// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace zd::extensions {

struct SymbolSizeEntry {
    std::string symbol;
    std::string type; // nm symbol type or section
    std::uint64_t sizeBytes = 0;
};

struct BloatReport {
    std::uint64_t totalBytes = 0;
    std::vector<SymbolSizeEntry> topSymbols;
};

/// Binary Size & Symbol Map Analyzer (`zd.cpp.bloat`).
class BinarySizeAnalyzer {
  public:
    static constexpr const char* kExtensionId = "zd.cpp.bloat";
    static constexpr const char* kResourceKey = "cpp.bloat";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    /// Parses output from `nm --size-sort -C` (hex address/size lines).
    static BloatReport parseNmSizeSort(const std::string& raw,
                                       std::size_t topN = 50,
                                       zd::events::EventHub* pulse = nullptr);

    /// Lease-guarded wrapper coordinating concurrent symbol-map analyses.
    BloatReport analyzeWithLease(const std::string& raw,
                                 std::size_t topN,
                                 zd::resolver::OperationCoordinator& coordinator,
                                 zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
