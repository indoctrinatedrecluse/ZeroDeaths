// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/log_viewer.hpp"
#include "extensions/snippet_manager.hpp"
#include "extensions/wasm_extension_host.hpp"
#include "logging/logger.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <thread>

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
    check(pulse.sessionLogEntryCount() >= 1, "registerWithIde writes to Pulse session log");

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
    hub.publish(info);

    check(hub.totalCount() == 2, "only issue events enter notification centre");
    check(hub.sessionLogEntryCount() == 3, "info event routed to session log");
    bool infoStored = false;
    for (const auto& e : hub.events()) {
        if (e.code == "INFO_OK") infoStored = true;
    }
    check(!infoStored, "Info event absent from notification centre");
    check(hub.dismiss(rootId), "dismiss removes root event");
    check(hub.totalCount() == 1, "one event remains after dismiss");
    bool childPromoted = false;
    for (const auto& e : hub.events()) {
        if (e.id == childId && e.parentEventId.empty()) childPromoted = true;
    }
    check(childPromoted, "orphaned child promoted when parent is dismissed");

    check(hub.acknowledge(childId), "ack issue event");
    check(hub.clearAcknowledged() == 1, "clearAcknowledged removes only acked event");
    check(hub.totalCount() == 0, "no unacked events remain");
    hub.clear();
    check(hub.totalCount() == 0, "clear leaves notification centre empty");
}

void testSessionLogRoutingAndHygiene() {
    using namespace zd::events;
    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_session_log_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);
    const auto logPath = tmpDir / "session.log";

    EventHub hub;
    check(hub.openSessionLog(logPath) && hub.sessionLogOpen(), "session log opens and truncates");
    PulseEvent info;
    info.source = "ext.snippets";
    info.category = EventCategory::Extension;
    info.severity = EventSeverity::Info;
    info.code = "INFO_A";
    info.title = "Info message";
    hub.publish(info);

    PulseEvent ok;
    ok.source = "ext.snippets";
    ok.category = EventCategory::Extension;
    ok.severity = EventSeverity::Success;
    ok.code = "SUCCESS_B";
    ok.title = "Success message";
    hub.publish(ok);

    PulseEvent warn;
    warn.source = "ext.foundry";
    warn.category = EventCategory::Extension;
    warn.severity = EventSeverity::Warning;
    warn.code = "WARN_C";
    warn.title = "Warning message";
    warn.message = "Open the affected manifest";
    warn.dedupKey = "warn.c";
    warn.resourceFile = "extensions/demo/manifest.json";
    warn.resourceLine = 12;
    warn.actions = {"open_source", "inspect_extensions"};
    hub.publish(warn);

    PulseEvent forced;
    forced.source = "ext.foundry";
    forced.category = EventCategory::Extension;
    forced.severity = EventSeverity::Info;
    forced.code = "EXTENSIONS_LOADED";
    forced.title = "3 extensions loaded";
    forced.dedupKey = "extensions.loaded.session";
    forced.forceNotify = true;
    hub.publish(forced);

    check(hub.totalCount() == 2, "notification centre stores issues and forced summaries");
    check(hub.sessionLogEntryCount() == 4, "session log records every event");
    bool warnPresent = false, infoPresent = false, forcedPresent = false;
    for (const auto& e : hub.events()) {
        if (e.code == "WARN_C") warnPresent = true;
        if (e.code == "INFO_A" || e.code == "SUCCESS_B") infoPresent = true;
        if (e.code == "EXTENSIONS_LOADED" && e.title == "3 extensions loaded") forcedPresent = true;
    }
    check(warnPresent && forcedPresent && !infoPresent,
          "only warning and forced summary stored in notification centre");

    const auto journal = tmpDir / "events.jsonl";
    check(hub.saveJournal(journal), "saveJournal writes issue journal");
    EventHub loaded;
    check(loaded.loadJournal(journal) && loaded.totalCount() == 1 &&
              loaded.events()[0].code == "WARN_C",
          "journal persists issues only");

    EventHub sessionHub;
    sessionHub.openSessionLog(tmpDir / "session2.log");
    sessionHub.publish(forced);
    sessionHub.publish(warn);
    check(sessionHub.loadJournal(journal) && sessionHub.totalCount() == 2,
          "loadJournal preserves session-local forced summary");
    bool forcedRestored = false;
    for (const auto& e : sessionHub.events()) {
        if (e.code == "EXTENSIONS_LOADED" && e.forceNotify) forcedRestored = true;
    }
    check(forcedRestored, "forced summary survives journal reload");

    hub.flushSessionLog();
    int lineCount = 0;
    bool sawInfoLine = false;
    bool sawRedirectMetadata = false;
    {
        std::ifstream in(logPath);
        std::string line;
        while (std::getline(in, line)) {
            ++lineCount;
            if (line.find("\"INFO_A\"") != std::string::npos) sawInfoLine = true;
            if (line.find("\"WARN_C\"") != std::string::npos &&
                line.find("\"resourceFile\":\"extensions/demo/manifest.json\"") != std::string::npos &&
                line.find("\"resourceLine\":12") != std::string::npos &&
                line.find("\"actions\":[\"open_source\",\"inspect_extensions\"]") != std::string::npos) {
                sawRedirectMetadata = true;
            }
        }
    }
    check(lineCount == 4 && sawInfoLine, "session log contains JSONL for all events");
    check(sawRedirectMetadata, "session log preserves redirect metadata for notifications");
    hub.closeSessionLog();
    check(!hub.sessionLogOpen(), "session log closes cleanly");

    zd::logging::SessionLog directLog;
    const auto directPath = tmpDir / "direct.log";
    check(!zd::logging::SessionLog::defaultPath().empty(), "SessionLog default path resolved");
    check(directLog.open(directPath) && directLog.isOpen() && directLog.filePath() == directPath,
          "SessionLog opens the requested per-session file");
    zd::logging::Record note;
    note.timestamp = "2026-01-01T00:00:00Z";
    note.level = zd::logging::Level::Success;
    note.source = "ide.logging";
    note.category = "system";
    note.code = "NOTE_OK";
    note.title = "Note logged";
    note.actions = {"open_log"};
    directLog.write(note);
    zd::logging::Record issue;
    issue.timestamp = "2026-01-01T00:00:01Z";
    issue.level = zd::logging::Level::Error;
    issue.source = "ide.logging";
    issue.code = "ERR_OK";
    issue.title = "Error logged";
    issue.resourceFile = "src/main.cpp";
    issue.resourceLine = 7;
    issue.actions = {"open_source"};
    directLog.write(issue);
    directLog.flush();
    int directLines = 0;
    bool sawSuccessNote = false;
    bool sawErrorRedirect = false;
    {
        std::ifstream in(directPath);
        std::string line;
        while (std::getline(in, line)) {
            ++directLines;
            if (line.find("\"severity\":\"success\"") != std::string::npos &&
                line.find("\"code\":\"NOTE_OK\"") != std::string::npos) {
                sawSuccessNote = true;
            }
            if (line.find("\"severity\":\"error\"") != std::string::npos &&
                line.find("\"resourceFile\":\"src/main.cpp\"") != std::string::npos &&
                line.find("\"resourceLine\":7") != std::string::npos) {
                sawErrorRedirect = true;
            }
        }
    }
    check(directLog.entryCount() == 2 && directLines == 2 && sawSuccessNote && sawErrorRedirect,
          "SessionLog writes spdlog JSONL for success notes and issue redirects");
    directLog.close();
    check(!directLog.isOpen(), "SessionLog closes cleanly");

    EventHub reopened;
    check(reopened.openSessionLog(logPath), "reopen session log");
    reopened.publish(info);
    reopened.flushSessionLog();
    int reopenedLines = 0;
    {
        std::ifstream in(logPath);
        std::string line;
        while (std::getline(in, line)) ++reopenedLines;
    }
    check(reopened.sessionLogEntryCount() == 1 && reopenedLines == 1,
          "reopen truncates previous session log");
    reopened.closeSessionLog();

    const auto blockedPath = tmpDir / "session-log-is-a-directory";
    std::filesystem::create_directories(blockedPath, ec);
    EventHub blockedLogHub;
    check(!blockedLogHub.openSessionLog(blockedPath) && !blockedLogHub.sessionLogOpen(),
          "session log open failure is reported");
    bool sawOpenFailure = false;
    for (const auto& e : blockedLogHub.events()) {
        if (e.code == "SESSION_LOG_OPEN_FAILED" && e.severity == EventSeverity::Warning &&
            e.source == "ide.logging" && !e.actions.empty()) {
            sawOpenFailure = true;
        }
    }
    check(sawOpenFailure, "session log open failure raises clickable notification warning");

    const auto legacy = tmpDir / "legacy.jsonl";
    {
        PulseEvent legacyInfo = info;
        legacyInfo.id = "ev-1";
        PulseEvent legacyWarn = warn;
        legacyWarn.id = "ev-2";
        std::ofstream out(legacy);
        out << PulseEvent::toJson(legacyInfo) << "\n"
            << PulseEvent::toJson(legacyWarn) << "\n"
            << "{malformed json\n"
            << R"({"id":"ev-3","category":99,"severity":2})" << "\n";
    }
    EventHub legacyHub;
    check(legacyHub.loadJournal(legacy) && legacyHub.totalCount() == 1 &&
              legacyHub.events()[0].id == "ev-2",
          "legacy journal filters info and skips malformed entries");

    PulseEvent parsed;
    check(!PulseEvent::fromJson("{broken", parsed), "fromJson rejects malformed JSON");
    check(!PulseEvent::fromJson(R"({"id":"ev-1","category":99,"severity":2})", parsed),
          "fromJson rejects invalid category");
    check(!PulseEvent::fromJson(R"({"id":"ev-1","category":1,"severity":99})", parsed),
          "fromJson rejects invalid severity");
    check(PulseEvent::fromJson(
              R"({"id":"ev-9","category":1,"severity":2,"title":"ok","actions":["x"],"resourceFile":"src/a.cpp","resourceLine":21})",
              parsed) &&
              parsed.title == "ok" && parsed.actions.size() == 1 &&
              parsed.resourceFile == "src/a.cpp" && parsed.resourceLine == 21,
          "fromJson parses valid issue payload and redirect metadata");

    std::filesystem::remove_all(tmpDir, ec);
}

void testExtensionScanDiagnostics() {
    using namespace zd::extensions;
    const auto tmp = std::filesystem::temp_directory_path() / "zd_ext_scan_diag";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::filesystem::create_directories(tmp, ec);
    auto writeManifest = [&](const char* dir, const std::string& content) {
        std::filesystem::create_directories(tmp / dir, ec);
        std::ofstream out(tmp / dir / "manifest.json", std::ios::binary);
        out << content;
    };
    writeManifest("a_valid", R"({"id":"ext.diag.valid","displayName":"Valid","kind":"feature"})");
    writeManifest("b_invalidjson", "{ not json");
    writeManifest("c_badkind", R"({"id":"ext.diag.badkind","displayName":"Bad","kind":"mystery"})");
    std::filesystem::create_directories(tmp / "d_missing", ec);
    writeManifest("e_dup1", R"({"id":"ext.diag.dup","displayName":"Dup One","kind":"tool"})");
    writeManifest("f_dup2", R"({"id":"ext.diag.dup","displayName":"Dup Two","kind":"tool"})");
    writeManifest("g_huge", std::string(300 * 1024, ' '));

    ExtensionManager mgr;
    const std::size_t scanned = mgr.scanExtensionsDir(tmp);
    check(scanned == 2, "valid manifests scanned and duplicate skipped");
    std::set<std::string> codes;
    for (const auto& issue : mgr.lastScanIssues()) codes.insert(issue.code);
    check(codes.count("EXTENSION_MANIFEST_INVALID") > 0, "invalid JSON/kind reported");
    check(codes.count("EXTENSION_MANIFEST_MISSING") > 0, "missing manifest reported");
    check(codes.count("EXTENSION_DUPLICATE_ID") > 0, "duplicate extension id reported");
    check(codes.count("EXTENSION_MANIFEST_TOO_LARGE") > 0, "oversized manifest reported");
    mgr.clearScanIssues();
    check(mgr.lastScanIssues().empty(), "clearScanIssues resets diagnostics");

    ExtensionManifest m;
    std::string err;
    check(!ExtensionManager::parseManifestJson(R"({"id":"bad id","kind":"tool"})", m, &err) &&
              !err.empty(),
          "strict parser rejects invalid extension id");
    check(!ExtensionManager::parseManifestJson(R"({"id":"ext.p","kind":"unknown"})", m, &err),
          "strict parser rejects unknown kind");
    check(!ExtensionManager::parseManifestJson(R"({"id":"ext.p","kind":"tool","priority":"high"})",
                                               m, &err),
          "strict parser rejects non-integer priority");
    check(!ExtensionManager::parseManifestJson(
              R"({"id":"ext.p","kind":"tool","requiresExtensions":[42]})", m, &err),
          "strict parser rejects malformed requirement entries");
    check(ExtensionManager::parseManifestJson(
              R"({"id":"ext.p","displayName":"P","kind":"tool","priority":42,"requiresExtensions":[{"id":"ext.q","constraint":">= 2.0","deferred":true}],"requiresCompilers":["clang"]})",
              m, &err) &&
              m.id == "ext.p" && m.priority == 42 && m.requiresExtensions.size() == 1 &&
              m.requiresExtensions[0].deferred && m.requiresCompilers.size() == 1,
          "strict parser accepts valid manifest");

    std::filesystem::remove_all(tmp, ec);
}

void testFallbackAnalyzerDiagnostics() {
    using namespace zd::extensions;
    zd::toolchains::ToolchainInventory inv;
    auto parse = [](const std::string& text) {
        ExtensionManifest m;
        ExtensionManager::parseManifestJson(text, m);
        return m;
    };
    auto hasKind = [](const ResolutionPlan& p, const std::string& kind, const std::string& sev) {
        for (const auto& c : p.conflicts) {
            if (c.kind == kind && (sev.empty() || c.severity == sev)) return true;
        }
        return false;
    };

    {
        ExtensionManager m;
        m.upsertManifest(parse(R"({"id":"ext.miss.a","kind":"tool","requiresExtensions":["ext.missing.dep"]})"));
        const auto plan = m.analyzeConflicts(inv);
        check(!plan.valid && hasKind(plan, "missing_dep", "error"),
              "fallback reports missing hard dependency");
    }
    {
        ExtensionManager m;
        m.upsertManifest(parse(R"({"id":"ext.dep","version":"1.0.0","kind":"tool"})"));
        m.upsertManifest(parse(R"({"id":"ext.user","kind":"tool","requiresExtensions":[{"id":"ext.dep","constraint":">= 2.0.0"}]})"));
        const auto plan = m.analyzeConflicts(inv);
        check(!plan.valid && hasKind(plan, "version_mismatch", "error"),
              "fallback reports dependency version mismatch");
    }
    {
        ExtensionManager m;
        m.upsertManifest(parse(R"({"id":"ext.a","kind":"tool","conflictsWith":["ext.b"]})"));
        m.upsertManifest(parse(R"({"id":"ext.b","kind":"tool"})"));
        const auto plan = m.analyzeConflicts(inv);
        check(!plan.valid && hasKind(plan, "mutual_exclusion", "error"),
              "fallback reports mutual exclusion");
    }
    {
        ExtensionManager m;
        m.upsertManifest(parse(R"({"id":"ext.a","kind":"tool","requiresExtensions":["ext.b"]})"));
        m.upsertManifest(parse(R"({"id":"ext.b","kind":"tool","requiresExtensions":["ext.a"]})"));
        const auto plan = m.analyzeConflicts(inv);
        check(!plan.valid && hasKind(plan, "cycle", "error") && !plan.cycles.empty(),
              "fallback reports hard dependency cycle");
    }
    {
        ExtensionManager m;
        m.upsertManifest(parse(R"({"id":"ext.base","kind":"tool","priority":40})"));
        m.upsertManifest(parse(R"({"id":"ext.app","kind":"tool","priority":90,"requiresExtensions":[{"id":"ext.base","constraint":">= 1.0.0"}],"requiresCompilers":[{"id":"clang","constraint":">= 99"}],"requiresSdks":[{"id":"Windows SDK","constraint":">= 99"}]})"));
        const auto plan = m.analyzeConflicts(inv);
        check(plan.valid && hasKind(plan, "version_mismatch", "warning") &&
                  hasKind(plan, "sdk_mismatch", "warning"),
              "fallback reports missing compiler/SDK as warnings without invalidating plan");
        auto indexOf = [&](const std::string& id) -> int {
            for (std::size_t i = 0; i < plan.activationOrder.size(); ++i) {
                if (plan.activationOrder[i] == id) return static_cast<int>(i);
            }
            return -1;
        };
        check(indexOf("ext.base") >= 0 && indexOf("ext.app") >= 0 &&
                  indexOf("ext.base") < indexOf("ext.app"),
              "fallback activation order places dependencies before dependents");
    }
    {
        ResolutionPlan plan;
        check(!ResolutionPlan::fromJson("{bad", plan), "ResolutionPlan rejects malformed JSON");
        check(!ResolutionPlan::fromJson(R"({"valid":"yes"})", plan),
              "ResolutionPlan rejects wrong typed fields");
        check(!ResolutionPlan::fromJson(R"({"conflicts":"nope"})", plan),
              "ResolutionPlan rejects wrong typed arrays");
        check(ResolutionPlan::fromJson(
                  R"({"plan_id":"p1","valid":true,"summary":"ok","activation_order":["a"],"conflicts":[]})",
                  plan) &&
                  plan.planId == "p1" && plan.valid && plan.activationOrder.size() == 1,
              "ResolutionPlan parses valid sidecar payload");
    }
}

void testCoordinatorHardening() {
    using namespace zd::resolver;
    OperationCoordinator coord;
    check(!coord.tryAcquire("", "owner", LeaseMode::SharedRead).valid(),
          "coordinator rejects empty resource");
    check(!coord.tryAcquire("res", "", LeaseMode::SharedRead).valid(),
          "coordinator rejects empty owner");
    check(!coord.tryAcquire("res", "owner", LeaseMode::SharedRead, std::chrono::milliseconds(0)).valid(),
          "coordinator rejects non-positive TTL");
    check(!coord.cancelOwner(""), "coordinator rejects empty cancel owner");
    auto lease = coord.tryAcquire("res", "owner", LeaseMode::SharedRead, std::chrono::milliseconds(20));
    check(lease.valid() && coord.activeLeaseCount() == 1, "coordinator grants valid lease");
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    check(coord.activeLeaseCount() == 0 && coord.activeLeases().empty(),
          "expired leases pruned on inspection");
    check(!coord.release(lease), "release after expiry reports no active lease");
}

void testToolchainDiagnostics() {
    using zd::toolchains::ToolchainInventory;
    ToolchainInventory inv;
    const auto diags = inv.diagnostics();
    check(diags.size() == 1 && diags[0].code == "NO_COMPILER_DETECTED" &&
              diags[0].severity == "warning" && !diags[0].actions.empty(),
          "empty inventory reports actionable no-compiler diagnostic");
    check(!ToolchainInventory::satisfiesVersionConstraint("19.50", "!= 19.40"),
          "unsupported != constraint fails closed");
    check(!ToolchainInventory::satisfiesVersionConstraint("19.50", "~ 19.40"),
          "unsupported ~ constraint fails closed");
    check(!ToolchainInventory::satisfiesVersionConstraint("19.50", "^ 19.40"),
          "unsupported ^ constraint fails closed");
}

void testLogViewerHardening() {
    using namespace zd::extensions;
    const auto row = LogViewer::parseLine(
        R"({"severity":"success","message":"","title":"Built ok","timestamp":"2026-01-01T00:00:00Z","source":"build"})",
        1);
    check(row.isJson && row.level == LogLevel::Info && row.message == "Built ok" &&
              row.timestamp == "2026-01-01T00:00:00Z" && row.source == "build",
          "log viewer parses success JSON and falls back to title");

    const auto parsed = LogViewer::parseText(
        "{bad json\n{\"level\":\"warn\",\"msg\":\"careful\"}\n", "mem", 10);
    check(parsed.ok && parsed.rows.size() == 2 && parsed.warnCount == 1 &&
              parsed.rows[1].message == "careful",
          "log viewer parses mixed text/JSONL and counts warnings");

    const auto tmp = std::filesystem::temp_directory_path() / "zd_log_viewer_tail.log";
    std::error_code ec;
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << "{\"severity\":\"info\",\"message\":\"first\"}\n";
        out.seekp(17 * 1024 * 1024, std::ios::beg);
        out << "\n{\"severity\":\"error\",\"message\":\"tail\"}\n";
    }
    zd::resolver::OperationCoordinator coord;
    zd::events::EventHub pulse;
    LogViewer viewer;
    const auto res = viewer.loadFile(tmp, coord, &pulse);
    check(res.ok && !res.rows.empty() && res.rows.back().message == "tail" &&
              res.errorCount == 1,
          "large logs read newest tail and capture final error");
    bool sawFirst = false;
    for (const auto& r : res.rows) {
        if (r.message == "first") sawFirst = true;
    }
    check(!sawFirst, "large log tail read discards older content");
    check(pulse.totalCount() == 0 && pulse.sessionLogEntryCount() == 1,
          "log viewer load info goes to session log only");
    std::filesystem::remove(tmp, ec);
}

} // namespace

int main() {
    testPulseEventHub();
    testPulseDismissAndClear();
    testSessionLogRoutingAndHygiene();
    testToolchainVersionConstraints();
    testToolchainDiagnostics();
    testFoundryAndResolver();
    testExtensionScanDiagnostics();
    testFallbackAnalyzerDiagnostics();
    testOperationCoordinatorLeases();
    testCoordinatorHardening();
    testLogViewerHardening();
    testWasmExtensionHost();
    testSnippetManagerExtension();
    testAllRepoManifestsContract();

    std::cout << "[pulse_foundry_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
