// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/build_optimizer.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/fault_timeline.hpp"
#include "extensions/mem_regs_inspector.hpp"
#include "extensions/pipeline_runner.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace zd::extensions;

namespace {

std::filesystem::path makeTempDir(const char* name) {
    const auto p = std::filesystem::temp_directory_path() / name;
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p, ec);
    return p;
}

void writeText(const std::filesystem::path& p, const std::string& s) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << s;
}

void testMemRegsInspector() {
    ExtensionManager extMgr;
    zd::events::EventHub pulse;
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres;
    const auto tmp = makeTempDir("zd_test_mem_regs");
    pres.setHistoryRoot(tmp / "wal");

    MemRegsInspector inspector;
    inspector.registerWithIde(extMgr, &pulse);
    assert(pulse.sessionLogEntryCount() >= 1);

    bool foundManifest = false;
    for (const auto& m : extMgr.manifests()) {
        if (m.id == MemRegsInspector::kExtensionId && m.state == LifecycleState::Enabled) {
            foundManifest = true;
            break;
        }
    }
    assert(foundManifest);

    // Hex dump parsing + base address
    std::uint64_t base = 0;
    const auto bytes = MemRegsInspector::parseHexDumpBytes(
        "0x00001000: 0x01 0x02 0x03 0x04 0x00 0x00 0x80 0x3f  |....|\n", &base);
    assert(base == 0x1000);
    assert(bytes.size() == 8);
    assert(bytes[0] == 0x01 && bytes[7] == 0x3f);

    // Diff bytes
    auto bytes2 = bytes;
    bytes2[2] = 0xFF;
    const auto diff = MemRegsInspector::diffBytes(bytes, bytes2);
    assert(diff.size() == 8);
    assert(!diff[0] && !diff[1] && diff[2] && !diff[3]);

    // Scalar decode
    const auto sc = MemRegsInspector::decodeAt(bytes, 0);
    assert(sc.u8 == 0x01);
    assert(sc.u16 == 0x0201);
    assert(sc.u32 == 0x04030201);
    const auto scFloat = MemRegsInspector::decodeAt(bytes, 4);
    assert(std::fabs(scFloat.f32 - 1.0f) < 1e-6f);

    // Register parsing & delta diff
    const auto r1 = MemRegsInspector::parseRegisters(
        "General Purpose Registers:\n"
        "  rax = 0x0000000000000010\n"
        "  rbx = 0x0000000000000020\n");
    assert(r1.size() == 2);
    assert(!r1[0].changed && !r1[1].changed);

    const auto r2 = MemRegsInspector::parseRegisters(
        "  rax = 0x0000000000000010\n"
        "  rbx = 0x0000000000000099\n", r1);
    assert(r2.size() == 2);
    assert(!r2[0].changed && r2[1].changed);

    // Pins WAL persistence + exclusive lease guard
    inspector.addPin({"PacketBuf", "&pkt", 128});
    const auto pinsPath = tmp / "mem_pins.json";
    auto busyLease = coord.tryAcquire("ext:mem_regs:pins", "other", zd::resolver::LeaseMode::ExclusiveWrite);
    assert(busyLease.valid());
    std::string err;
    assert(!inspector.savePins(pinsPath, pres, coord, &pulse, &err));
    coord.release(busyLease);
    assert(inspector.savePins(pinsPath, pres, coord, &pulse, &err));
    assert(coord.activeLeaseCount() == 0);

    MemRegsInspector reloaded;
    assert(reloaded.loadPins(pinsPath));
    assert(reloaded.pins().size() == 1);
    assert(reloaded.pins()[0].label == "PacketBuf");
    assert(reloaded.pins()[0].byteCount == 128);

    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::cout << "[PASS] testMemRegsInspector\n";
}

void testFaultTimeline() {
    ExtensionManager extMgr;
    zd::events::EventHub pulse;
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres;
    const auto tmp = makeTempDir("zd_test_fault_timeline");
    pres.setHistoryRoot(tmp / "wal");

    FaultTimeline ft;
    ft.registerWithIde(extMgr, &pulse);

    const std::string log =
        "==1234==ERROR: AddressSanitizer: heap-use-after-free on address 0x602000000010\n"
        "    #0 0x401234 in Foo::bar() src/foo.cpp:42\n"
        "runtime error: signed integer overflow: 2147483647 + 1 cannot be represented in type 'int'\n"
        "    #0 0x405678 in math_add() src/math.cpp:17\n";

    const auto parsed = FaultTimeline::parseAndClassify(log);
    assert(parsed.size() == 2);
    assert(parsed[0].kind == "use-after-free");
    assert(parsed[0].severity == "critical");
    assert(parsed[0].file == "src/foo.cpp");
    assert(parsed[0].line == 42);
    assert(parsed[1].kind == "ub");
    assert(parsed[1].file == "src/math.cpp");
    assert(parsed[1].line == 17);

    // Dedup on ingest
    ft.ingest(parsed[0], &pulse);
    ft.ingest(parsed[0], &pulse);
    assert(ft.records().size() == 1);
    assert(ft.records()[0].occurrences == 2);

    // Mission prompt contains key info
    const std::string prompt = FaultTimeline::buildFixMissionPrompt(ft.records()[0]);
    assert(prompt.find("use-after-free") != std::string::npos);
    assert(prompt.find("src/foo.cpp:42") != std::string::npos);

    // Persistence round-trip
    const auto out = tmp / "fault_timeline.json";
    std::string err;
    assert(ft.saveToFile(out, pres, coord, &pulse, &err));
    assert(coord.activeLeaseCount() == 0);
    FaultTimeline loaded;
    assert(loaded.loadFromFile(out));
    assert(loaded.records().size() == 1);
    assert(loaded.records()[0].occurrences == 2);

    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::cout << "[PASS] testFaultTimeline\n";
}

void testBuildOptimizer() {
    ExtensionManager extMgr;
    zd::events::EventHub pulse;
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres;
    const auto tmp = makeTempDir("zd_test_build_opt");
    pres.setHistoryRoot(tmp / "wal");

    BuildOptimizer opt;
    opt.registerWithIde(extMgr, &pulse);

    const auto h1 = tmp / "include" / "api.hpp";
    const auto c1 = tmp / "src" / "a.cpp";
    const auto c2 = tmp / "src" / "b.cpp";
    const auto c3 = tmp / "src" / "c.cpp";
    writeText(h1, "#include <regex>\n#include <string>\n");
    writeText(c1, "#include <string>\n#include <regex>\n");
    writeText(c2, "#include <string>\n#include <regex>\n");
    writeText(c3, "#include <string>\n#include <vector>\n");

    const auto report = opt.analyzeWorkspace(tmp, {h1, c1, c2, c3}, coord, &pulse, 3);
    assert(coord.activeLeaseCount() == 0);
    assert(report.filesScanned == 4);
    assert(!report.publicWarnings.empty());
    assert(report.publicWarnings[0].heavyInclude == "regex");
    assert(report.unityGroups.size() == 1);
    assert(report.unityGroups[0].sourceFiles.size() == 3);
    assert(report.generatedPchCmake.find("target_precompile_headers") != std::string::npos);

    const auto cmakeOut = tmp / "cmake" / "zd_pch.cmake";
    std::string err;
    assert(opt.writePchCmake(cmakeOut, report.generatedPchCmake, pres, coord, &pulse, &err));
    assert(std::filesystem::exists(cmakeOut));

    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::cout << "[PASS] testBuildOptimizer\n";
}

void testPipelineRunner() {
    ExtensionManager extMgr;
    zd::events::EventHub pulse;
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres;
    const auto tmp = makeTempDir("zd_test_pipelines");
    pres.setHistoryRoot(tmp / "wal");

    PipelineRunner runner;
    runner.registerWithIde(extMgr, &pulse);
    assert(runner.pipelines().size() >= 3);

    AutomationPipeline p;
    p.id = "test-stop-on-error";
    p.name = "Stop On Error Test";
    p.stopOnError = true;
    p.steps = {
        {"Step 1", "fake", {"a"}},
        {"Step 2", "fake", {"b"}},
        {"Step 3", "fake", {"c"}},
    };
    runner.upsertPipeline(p);

    int calls = 0;
    std::atomic<bool> cancel{false};
    const bool ok = runner.runPipeline(
        "test-stop-on-error", tmp, coord, &cancel, &pulse,
        [&](const PipelineStep& step, const std::filesystem::path&, std::string& out) {
            ++calls;
            out = "ran " + step.label;
            return (calls == 2) ? 42 : 0;
        });
    assert(!ok);
    assert(calls == 2); // stopped before step 3
    assert(coord.activeLeaseCount() == 0);

    // Persistence round-trip
    const auto storePath = tmp / "pipelines.json";
    std::string err;
    assert(runner.saveToFile(storePath, pres, coord, &pulse, &err));
    PipelineRunner reloaded;
    assert(reloaded.loadFromFile(storePath));
    bool foundCustom = false;
    for (const auto& rp : reloaded.pipelines()) {
        if (rp.id == "test-stop-on-error" && rp.steps.size() == 3) foundCustom = true;
    }
    assert(foundCustom);

    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::cout << "[PASS] testPipelineRunner\n";
}

void testAllFourResolveCleanly() {
    ExtensionManager extMgr;
    extMgr.registerBuiltinManifests();
    zd::toolchains::ToolchainInventory inv;
    const auto plan = extMgr.analyzeConflicts(inv, {});
    assert(plan.valid);
    assert(plan.conflicts.empty());
    assert(plan.cycles.empty());
    std::cout << "[PASS] testAllFourResolveCleanly\n";
}

} // namespace

int main() {
    testMemRegsInspector();
    testFaultTimeline();
    testBuildOptimizer();
    testPipelineRunner();
    testAllFourResolveCleanly();
    std::cout << "All power_tools_tests passed.\n";
    return 0;
}
