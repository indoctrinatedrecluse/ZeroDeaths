// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <string>
#include <vector>

namespace zd::extensions {

struct HealthInputs {
    int registeredExtensions = 0;
    bool resolveValid = true;
    int resolveConflicts = 0;
    int pulseUnreadErrors = 0;
    int buildErrors = 0;
    int buildWarnings = 0;
    int toolsFound = 0;
    int toolsTotal = 0;
    int todoFixmeBugs = 0;
    int missingIncludeGuards = 0;
    int missingSpdxHeaders = 0;
};

struct HealthCheckItem {
    std::string label;
    std::string status; // "ok", "warn", "fail"
    std::string detail;
};

struct HealthAuditReport {
    int score = 100;
    char grade = 'A';
    std::vector<HealthCheckItem> checks;
};

/// Project Health & Audit Dashboard (`zd.ui.health_audit`).
class ProjectHealthAudit {
  public:
    static constexpr const char* kExtensionId = "zd.ui.health_audit";
    static constexpr const char* kResourceKey = "ui.health_audit";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static HealthAuditReport evaluate(const HealthInputs& in,
                                      zd::events::EventHub* pulse = nullptr);

    HealthAuditReport evaluateWithLease(const HealthInputs& in,
                                        zd::resolver::OperationCoordinator& coordinator,
                                        zd::events::EventHub* pulse = nullptr) const;
};

} // namespace zd::extensions
