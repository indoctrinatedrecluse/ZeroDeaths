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

struct TraceSpan {
    std::string name;
    std::string category;
    double startUs = 0.0;
    double durationUs = 0.0;
    double selfUs = 0.0;
    int depth = 0;
    int tid = 0;
};

struct HotspotRow {
    std::string name;
    int callCount = 0;
    double totalUs = 0.0;
    double selfUs = 0.0;
    double maxUs = 0.0;
};

struct FlameReport {
    std::vector<TraceSpan> spans;
    std::vector<HotspotRow> hotspots;
    double minStartUs = 0.0;
    double maxEndUs = 0.0;
    int maxDepth = 0;
};

/// Trace & Flamegraph Viewer (`zd.ui.profiler_flame`).
class ProfilerFlameViewer {
  public:
    static constexpr const char* kExtensionId = "zd.ui.profiler_flame";

    void registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse = nullptr);

    /// Parses Chrome Trace Event JSON (`traceEvents`), Clang `-ftime-trace`, or CSV spans.
    static FlameReport parseTraceText(const std::string& text);

    /// Loads and parses a trace file under SharedRead lease.
    FlameReport loadTraceFile(const std::filesystem::path& path,
                              zd::resolver::OperationCoordinator& coordinator,
                              zd::events::EventHub* pulse = nullptr) const;

    /// Exports top hotspot summary CSV atomically via WAL.
    bool exportHotspotsCsv(const std::filesystem::path& outPath,
                           const FlameReport& report,
                           zd::preservation::PreservationService& preservation,
                           zd::resolver::OperationCoordinator& coordinator,
                           zd::events::EventHub* pulse = nullptr,
                           std::string* errorOut = nullptr) const;
};

} // namespace zd::extensions
