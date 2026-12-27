// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <cstdint>
#include <vector>

namespace zd::extensions {

struct TelemetryStats {
    float lastFrameMs = 0.0f;
    float avgFrameMs = 0.0f;
    float maxFrameMs = 0.0f;
    float fps = 0.0f;
    std::uint64_t workingSetBytes = 0;
};

/// Live Memory & Perf Telemetry Strip (`zd.ui.telemetry`).
class TelemetryStrip {
  public:
    static constexpr const char* kExtensionId = "zd.ui.telemetry";
    static constexpr const char* kResourceKey = "telemetry.stream";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    void recordFrameMs(float frameMs, zd::events::EventHub* pulse = nullptr);
    void recordFrameMsWithLease(float frameMs,
                                zd::resolver::OperationCoordinator& coordinator,
                                zd::events::EventHub* pulse = nullptr);
    const std::vector<float>& history() const { return frameHistory_; }
    TelemetryStats stats() const;
    static std::uint64_t queryWorkingSetBytes();

  private:
    std::vector<float> frameHistory_;
    std::size_t maxSamples_ = 120;
    double lastSpikeReportTime_ = -10.0;
};

} // namespace zd::extensions
