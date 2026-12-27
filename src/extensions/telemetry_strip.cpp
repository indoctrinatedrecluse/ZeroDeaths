// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/telemetry_strip.hpp"

#include <algorithm>
#include <numeric>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace zd::extensions {

void TelemetryStrip::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Live Memory & Perf Telemetry";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"telemetry.read", "diagnostics.publish"};
    m.provides = {"ui.telemetry"};
    m.ownsTargets = {"telemetry_strip"};
    m.priority = 45;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.telemetry";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "TELEMETRY_READY";
        ev.title = "Live Telemetry Strip loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

void TelemetryStrip::recordFrameMs(float frameMs, zd::events::EventHub* pulse) {
    if (frameMs < 0.0f) frameMs = 0.0f;
    frameHistory_.push_back(frameMs);
    if (frameHistory_.size() > maxSamples_) {
        frameHistory_.erase(frameHistory_.begin());
    }
    if (pulse && frameMs > 120.0f && (lastSpikeReportTime_ < 0.0 || frameHistory_.size() == maxSamples_)) {
        zd::events::PulseEvent ev;
        ev.source = "ext.telemetry";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Warning;
        ev.code = "FRAME_SPIKE";
        ev.title = "Frame spike detected (" + std::to_string(static_cast<int>(frameMs)) + " ms)";
        ev.dedupKey = "ext.telemetry.spike";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
        lastSpikeReportTime_ = static_cast<double>(frameMs);
    }
}

std::uint64_t TelemetryStrip::queryWorkingSetBytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return static_cast<std::uint64_t>(pmc.WorkingSetSize);
    }
#endif
    return 0;
}

TelemetryStats TelemetryStrip::stats() const {
    TelemetryStats s;
    if (!frameHistory_.empty()) {
        s.lastFrameMs = frameHistory_.back();
        const float sum = std::accumulate(frameHistory_.begin(), frameHistory_.end(), 0.0f);
        s.avgFrameMs = sum / static_cast<float>(frameHistory_.size());
        s.maxFrameMs = *std::max_element(frameHistory_.begin(), frameHistory_.end());
        s.fps = (s.avgFrameMs > 0.01f) ? (1000.0f / s.avgFrameMs) : 0.0f;
    }
    s.workingSetBytes = queryWorkingSetBytes();
    return s;
}

void TelemetryStrip::recordFrameMsWithLease(float frameMs,
                                            zd::resolver::OperationCoordinator& coordinator,
                                            zd::events::EventHub* pulse) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) return;
    recordFrameMs(frameMs, pulse);
    coordinator.release(lease);
}

} // namespace zd::extensions
