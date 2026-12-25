// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>

namespace {

int gChecks = 0;
int gFailures = 0;

void check(bool cond, const char* msg) {
    ++gChecks;
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++gFailures;
    }
}

void testPulseEventHub() {
    using namespace zd::events;
    EventHub hub;

    PulseEvent root;
    root.source = "toolchain.sdk";
    root.category = EventCategory::Toolchain;
    root.severity = EventSeverity::Warning;
    root.code = "SDK_MISSING";
    root.title = "Windows SDK missing";
    root.dedupKey = "sdk.missing";
    const std::string rootId = hub.publish(root);

    // Duplicate escalates severity and clears ack
    check(hub.acknowledge(rootId), "acknowledge root event");
    root.severity = EventSeverity::Error;
    const std::string dupId = hub.publish(root);
    check(dupId == rootId, "dedup returns same event ID");
    auto all = hub.events();
    check(all.size() == 1 && all[0].occurrenceCount == 2 && !all[0].acknowledged,
          "dedup increments count and escalates severity");

    PulseEvent child;
    child.source = "build.cmake";
    child.category = EventCategory::Problem;
    child.severity = EventSeverity::Error;
    child.title = "Configure failed due to missing SDK";
    child.parentEventId = rootId;
    hub.publish(child);
    check(hub.consequencesOf(rootId).size() == 1, "causal grouping links consequence to root");

    const auto tmp = std::filesystem::temp_directory_path() / "zd_pulse_test.jsonl";
    check(hub.saveJournal(tmp), "saveJournal writes JSONL atomically");
    EventHub loaded;
    check(loaded.loadJournal(tmp) && loaded.totalCount() == 2, "loadJournal restores events");
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
}

void testToolchainVersionConstraints() {
    using zd::toolchains::ToolchainInventory;
    check(ToolchainInventory::satisfiesVersionConstraint("19.52.37025", ">= 19.40"),
          "MSVC 19.52 satisfies >= 19.40");
    check(!ToolchainInventory::satisfiesVersionConstraint("19.30", ">= 19.40"),
          "MSVC 19.30 fails >= 19.40");
    check(ToolchainInventory::satisfiesVersionConstraint("23.1.7", ">= 18"),
          "Clang 23.1.7 satisfies >= 18");
    check(ToolchainInventory::satisfiesVersionConstraint("10.0.26100.0", "== 10.0.26100"),
          "Windows SDK matches exact version");
}

void testFoundryAndResolver() {
    zd::toolchains::ToolchainInventory inv;
    zd::extensions::ExtensionManager mgr;
    mgr.registerBuiltinManifests();
    check(mgr.manifests().size() >= 5, "builtin extension manifests registered");

    const std::string extA = R"JSON({
        "id": "ext.shader.a",
        "displayName": "Shader A",
        "kind": "tool",
        "priority": 50,
        "ownsTargets": ["shader_compiler"],
        "ownsFiles": ["bin/tool.exe"]
    })JSON";
    const std::string extB = R"JSON({
        "id": "ext.shader.b",
        "displayName": "Shader B",
        "kind": "tool",
        "priority": 70,
        "ownsTargets": ["shader_compiler"],
        "ownsFiles": ["bin/tool.exe"]
    })JSON";
    zd::extensions::ExtensionManifest ma, mb;
    check(zd::extensions::ExtensionManager::parseManifestJson(extA, ma), "parse manifest A");
    check(zd::extensions::ExtensionManager::parseManifestJson(extB, mb), "parse manifest B");
    mgr.upsertManifest(ma);
    mgr.upsertManifest(mb);

    auto plan = mgr.analyzeConflicts(inv);
    check(!plan.valid && plan.conflicts.size() >= 2,
          "fallback resolver detects target overlap and file collision");
}

void testOperationCoordinatorLeases() {
    using namespace zd::resolver;
    OperationCoordinator coord;

    auto r1 = coord.tryAcquire("sdk.win", "scan-1", LeaseMode::SharedRead);
    auto r2 = coord.tryAcquire("sdk.win", "scan-2", LeaseMode::SharedRead);
    check(r1.valid() && r2.valid(), "multiple shared readers coexist");

    auto wBlocked = coord.tryAcquire("sdk.win", "install-1", LeaseMode::ExclusiveWrite);
    check(!wBlocked.valid(), "exclusive writer blocked by active readers");

    check(coord.release(r1) && coord.release(r2), "readers released");
    auto wOk = coord.tryAcquire("sdk.win", "install-1", LeaseMode::ExclusiveWrite);
    check(wOk.valid(), "exclusive writer succeeds after readers release");

    auto rBlocked = coord.tryAcquire("sdk.win", "scan-3", LeaseMode::SharedRead);
    check(!rBlocked.valid(), "reader blocked by exclusive writer");

    check(coord.cancelOwner("install-1"), "cancelOwner invalidates active lease");
    check(coord.activeLeaseCount() == 0, "no active leases remain after cancel");
}

} // namespace

int main() {
    testPulseEventHub();
    testToolchainVersionConstraints();
    testFoundryAndResolver();
    testOperationCoordinatorLeases();

    std::cout << "[pulse_foundry_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
