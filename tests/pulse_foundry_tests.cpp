// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/snippet_manager.hpp"
#include "extensions/wasm_extension_host.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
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
    check(hub.activeIncidentId() == rootId, "activeIncidentId returns unresolved root error");
    check(hub.resolveByCodePrefix("SDK_") == 1, "resolveByCodePrefix resolves matching root incident");
    check(hub.activeIncidentId().empty(), "activeIncidentId clears once root incident is resolved");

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

void testWasmExtensionHost() {
    using namespace zd::extensions;
    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_wasm_host_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    const auto goodPath = tmpDir / "sample.wasm";
    {
        std::ofstream out(goodPath, std::ios::binary);
        const char wasmHdr[] = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};
        out.write(wasmHdr, sizeof(wasmHdr));
    }
    const auto badPath = tmpDir / "corrupt.wasm";
    {
        std::ofstream out(badPath, std::ios::binary);
        out << "not-wasm";
    }

    auto discovered = WasmExtensionHost::discoverPlugins(tmpDir);
    check(discovered.size() == 2, "WasmExtensionHost discovers .wasm plugins");
    check(WasmExtensionHost::hasValidWasmHeader(goodPath), "validates WebAssembly v1 magic header");
    check(!WasmExtensionHost::hasValidWasmHeader(badPath), "rejects invalid WebAssembly header");

    WasmExtensionHost host;
    std::string err;
    const bool loadedBad = host.loadPlugin(badPath, {}, true, &err);
    check(!loadedBad && !err.empty(), "loadPlugin rejects corrupt header");
    if (!WasmExtensionHost::isExtismEnabled()) {
        err.clear();
        const bool loadedOff = host.loadPlugin(goodPath, {}, true, &err);
        check(!loadedOff && err.find("ZD_ENABLE_EXTISM") != std::string::npos,
              "disabled Extism build reports clear diagnostic");
    }

    std::filesystem::remove_all(tmpDir, ec);
}

void testSnippetManagerExtension() {
    using namespace zd::extensions;
    zd::events::EventHub pulse;
    zd::toolchains::ToolchainInventory inv;
    ExtensionManager foundry;
    foundry.registerBuiltinManifests();
    zd::resolver::OperationCoordinator coord;

    SnippetManager mgr;
    mgr.registerWithIde(foundry, &pulse);
    check(mgr.all().size() >= 25, "SnippetManager seeds built-in snippets");
    check(!mgr.filter("jthread", "cpp").empty(), "filter finds cpp jthread snippet");
    check(!mgr.filter("", "cmake").empty(), "filter finds cmake snippets");
    check(pulse.totalCount() >= 1, "registerWithIde publishes Pulse event");

    bool foundManifest = false;
    for (const auto& m : foundry.manifests()) {
        if (m.id == SnippetManager::kExtensionId && m.state == LifecycleState::Enabled) {
            foundManifest = true;
            break;
        }
    }
    check(foundManifest, "zd.editor.snippets manifest registered and enabled in Foundry");

    auto plan = foundry.analyzeConflicts(inv);
    check(plan.valid, "Resolve produces conflict-free plan with zd.editor.snippets");

    // Lease exclusion test
    auto busy = coord.tryAcquire(SnippetManager::kResourceKey, "other-op", zd::resolver::LeaseMode::ExclusiveWrite);
    check(busy.valid(), "acquire competing snippet store lease");
    SnippetEntry user;
    user.title = "Custom Fast Log";
    user.prefix = "flog";
    user.language = "cpp";
    user.description = "User log macro";
    user.body = "std::cerr << msg << '\\n';\n";
    std::string err;
    check(!mgr.upsertUserSnippet(user, coord, pulse, &err), "upsert blocked when snippet store is leased");
    check(coord.release(busy), "release competing snippet store lease");
    check(mgr.upsertUserSnippet(user, coord, pulse, &err), "upsert succeeds after lease release");

    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_snippets_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);
    zd::preservation::PreservationService pres(tmpDir / "history");
    const auto storePath = tmpDir / "snippets.json";
    check(mgr.saveToFile(storePath, pres, coord, pulse, &err), "saveToFile writes snippets.json atomically");

    SnippetManager loaded;
    loaded.seedBuiltins();
    check(loaded.loadFromFile(storePath, &pulse), "loadFromFile reads saved user snippets");
    check(!loaded.filter("flog", "cpp").empty(), "loaded SnippetManager contains saved user snippet");

    std::filesystem::remove_all(tmpDir, ec);
}

void testAllRepoManifestsContract() {
    using namespace zd::extensions;
    std::filesystem::path extDir;
    for (const auto& candidate : {
             std::filesystem::path("extensions"),
             std::filesystem::path("../extensions"),
             std::filesystem::path("../../extensions"),
         }) {
        std::error_code ec;
        if (std::filesystem::is_directory(candidate, ec)) {
            extDir = candidate;
            break;
        }
    }
    if (extDir.empty()) return; // skipped outside repo checkout

    zd::toolchains::ToolchainInventory inv;
    ExtensionManager foundry;
    foundry.registerBuiltinManifests();
    const std::size_t scanned = foundry.scanExtensionsDir(extDir);
    check(scanned >= 38, "all 38+ extension manifests discovered on disk");

    auto plan = foundry.analyzeConflicts(inv);
    check(plan.valid, "Resolve produces conflict-free plan across all repo manifests");
    check(plan.conflicts.empty(), "zero conflicts across all repo manifests");
    check(plan.cycles.empty(), "zero dependency cycles across all repo manifests");
}

void testPulseDismissAndClear() {
    using namespace zd::events;
    EventHub hub;
    PulseEvent root;
    root.source = "build.cmake";
    root.category = EventCategory::Problem;
    root.severity = EventSeverity::Error;
    root.code = "ROOT_ERR";
    root.title = "Root error";
    const std::string rootId = hub.publish(root);

    PulseEvent child;
    child.source = "compiler";
    child.category = EventCategory::Problem;
    child.severity = EventSeverity::Error;
    child.code = "CHILD_ERR";
    child.title = "Child error";
    child.parentEventId = rootId;
    const std::string childId = hub.publish(child);

    PulseEvent info;
    info.source = "ext.snippets";
    info.category = EventCategory::Extension;
    info.severity = EventSeverity::Info;
    info.code = "INFO_OK";
    info.title = "Info msg";
    const std::string infoId = hub.publish(info);

    check(hub.totalCount() == 3, "three events published");
    check(hub.dismiss(rootId), "dismiss removes root event");
    check(hub.totalCount() == 2, "two events remain after dismiss");
    bool childPromoted = false;
    for (const auto& e : hub.events()) {
        if (e.id == childId && e.parentEventId.empty()) childPromoted = true;
    }
    check(childPromoted, "orphaned child promoted when parent is dismissed");

    check(hub.acknowledge(infoId), "ack info event");
    check(hub.clearAcknowledged() == 1, "clearAcknowledged removes only acked event");
    check(hub.totalCount() == 1, "one unacked event remains");
    hub.clear();
    check(hub.totalCount() == 0, "clear removes all events");
}

} // namespace

int main() {
    testPulseEventHub();
    testPulseDismissAndClear();
    testToolchainVersionConstraints();
    testFoundryAndResolver();
    testOperationCoordinatorLeases();
    testWasmExtensionHost();
    testSnippetManagerExtension();
    testAllRepoManifestsContract();

    std::cout << "[pulse_foundry_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
