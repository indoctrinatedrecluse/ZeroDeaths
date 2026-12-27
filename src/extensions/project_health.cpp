// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/project_health.hpp"

#include <algorithm>

namespace zd::extensions {

void ProjectHealthAudit::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Project Health & Audit Dashboard";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"diagnostics.read", "telemetry.read"};
    m.provides = {"ui.health_audit"};
    m.ownsTargets = {"health_audit_panel"};
    m.priority = 40;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.health_audit";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "HEALTH_AUDIT_READY";
        ev.title = "Project Health Dashboard loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

HealthAuditReport ProjectHealthAudit::evaluate(const HealthInputs& in,
                                               zd::events::EventHub* pulse) {
    HealthAuditReport rep;
    int score = 100;

    if (!in.resolveValid || in.resolveConflicts > 0) {
        score -= 25;
        rep.checks.push_back({"Foundry & Resolve", "fail",
                              std::to_string(in.resolveConflicts) + " conflict(s) detected"});
    } else {
        rep.checks.push_back({"Foundry & Resolve", "ok",
                              std::to_string(in.registeredExtensions) + " extension(s) clean"});
    }

    if (in.buildErrors > 0) {
        score -= std::min(30, in.buildErrors * 10);
        rep.checks.push_back({"Build Diagnostics", "fail",
                              std::to_string(in.buildErrors) + " error(s), " +
                                  std::to_string(in.buildWarnings) + " warning(s)"});
    } else if (in.buildWarnings > 0) {
        score -= std::min(10, in.buildWarnings * 2);
        rep.checks.push_back({"Build Diagnostics", "warn",
                              std::to_string(in.buildWarnings) + " warning(s)"});
    } else {
        rep.checks.push_back({"Build Diagnostics", "ok", "Zero build/clangd errors"});
    }

    if (in.pulseUnreadErrors > 0) {
        score -= std::min(15, in.pulseUnreadErrors * 5);
        rep.checks.push_back({"Pulse Incidents", "warn",
                              std::to_string(in.pulseUnreadErrors) + " unread notification(s)"});
    } else {
        rep.checks.push_back({"Pulse Incidents", "ok", "All clear"});
    }

    if (in.toolsTotal > 0 && in.toolsFound < in.toolsTotal) {
        const int miss = in.toolsTotal - in.toolsFound;
        score -= std::min(10, miss);
        rep.checks.push_back({"Toolchain Coverage", "warn",
                              std::to_string(in.toolsFound) + "/" + std::to_string(in.toolsTotal) + " CLI tools installed"});
    } else {
        rep.checks.push_back({"Toolchain Coverage", "ok", "All detected tools ready"});
    }

    if (in.todoFixmeBugs > 0) {
        score -= std::min(10, in.todoFixmeBugs * 2);
        rep.checks.push_back({"FIXME / BUG Markers", "warn",
                              std::to_string(in.todoFixmeBugs) + " marker(s) from last TODO scan"});
    } else {
        rep.checks.push_back({"FIXME / BUG Markers", "ok", "No FIXME/BUG markers flagged"});
    }

    if (in.missingIncludeGuards > 0) {
        score -= std::min(10, in.missingIncludeGuards * 2);
        rep.checks.push_back({"Header Include Guards", "warn",
                              std::to_string(in.missingIncludeGuards) + " missing guard(s)"});
    } else {
        rep.checks.push_back({"Header Include Guards", "ok", "Clean"});
    }

    if (in.missingSpdxHeaders > 0) {
        score -= std::min(10, in.missingSpdxHeaders);
        rep.checks.push_back({"SPDX Compliance", "warn",
                              std::to_string(in.missingSpdxHeaders) + " missing header(s)"});
    } else {
        rep.checks.push_back({"SPDX Compliance", "ok", "Clean"});
    }

    rep.score = std::clamp(score, 0, 100);
    if (rep.score >= 90) rep.grade = 'A';
    else if (rep.score >= 80) rep.grade = 'B';
    else if (rep.score >= 70) rep.grade = 'C';
    else if (rep.score >= 60) rep.grade = 'D';
    else rep.grade = 'F';

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.health_audit";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = (rep.score >= 80) ? zd::events::EventSeverity::Success
                    : (rep.score >= 60) ? zd::events::EventSeverity::Warning
                                        : zd::events::EventSeverity::Error;
        ev.code = "HEALTH_AUDIT_RUN";
        ev.title = std::string("Project health: Grade ") + rep.grade + " (" + std::to_string(rep.score) + "/100)";
        ev.dedupKey = "ext.health_audit.run";
        pulse->publish(std::move(ev));
    }
    return rep;
}

HealthAuditReport ProjectHealthAudit::evaluateWithLease(const HealthInputs& in,
                                                         zd::resolver::OperationCoordinator& coordinator,
                                                         zd::events::EventHub* pulse) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};
    auto rep = evaluate(in, pulse);
    coordinator.release(lease);
    return rep;
}

} // namespace zd::extensions
