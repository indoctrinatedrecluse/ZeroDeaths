// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/compiler_explorer.hpp"
#include "extensions/crashdump_analyzer.hpp"
#include "extensions/doc_generator.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/telemetry_strip.hpp"
#include "extensions/test_adapters.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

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

bool hasEnabledManifest(const zd::extensions::ExtensionManager& foundry, const char* id) {
    for (const auto& m : foundry.manifests()) {
        if (m.id == id && m.state == zd::extensions::LifecycleState::Enabled) return true;
    }
    return false;
}

} // namespace

int main() {
    using namespace zd::extensions;

    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_batch4_ext_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    zd::events::EventHub pulse;
    zd::toolchains::ToolchainInventory inv;
    ExtensionManager foundry;
    foundry.registerBuiltinManifests();
    zd::resolver::OperationCoordinator coord;

    // 1. Test Framework Adapter
    TestFrameworkAdapter ta;
    ta.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, TestFrameworkAdapter::kExtensionId), "test adapters manifest registered");
    const std::string tSrc = "TEST(Math, Adds) {}\nTEST_F(DbFix, Connects) {}\nTEST_CASE(\"Parses\") {}\n";
    auto tests = TestFrameworkAdapter::scanText(tSrc, "t.cpp", "t.cpp");
    check(tests.size() == 3 && tests[0].framework == "gtest" && tests[2].framework == "catch2",
          "discovers GTest and Catch2 test cases");

    // 2. Compiler Explorer Bridge
    CompilerExplorerBridge ce;
    ce.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, CompilerExplorerBridge::kExtensionId), "explorer manifest registered");
    auto asmArgs = CompilerExplorerBridge::buildArgs("a.cpp", CompilerViewMode::Assembly, "-O3");
    auto irArgs = CompilerExplorerBridge::buildArgs("a.cpp", CompilerViewMode::LlvmIr, "-O2");
    check(!asmArgs.empty() && !irArgs.empty(), "builds ASM and LLVM IR args");

    // 3. Crash Dump Analyzer
    CrashDumpAnalyzer cd;
    cd.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, CrashDumpAnalyzer::kExtensionId), "crashdump manifest registered");
    const auto dmp = tmpDir / "app.dmp";
    {
        std::ofstream out(dmp, std::ios::binary);
        out << "MDMP\x00\x00\x00\x00";
    }
    std::string fmt;
    std::uint64_t sz = 0;
    check(cd.inspectFileHeader(dmp, fmt, sz, coord, &pulse) && fmt.find("Minidump") != std::string::npos,
          "identifies Windows Minidump header");
    auto frames = CrashDumpAnalyzer::parseFrames("#0 boom at src/main.cpp:42\n");
    check(frames.size() == 1 && frames[0].line == 42, "extracts faulting frame file:line");
    check(!CrashDumpAnalyzer::buildWinDbgArgs(dmp).empty() && !CrashDumpAnalyzer::buildLldbCoreArgs(dmp).empty(),
          "builds WinDbg and LLDB core args");

    // 4. Doxygen Generator
    DocGenerator dg;
    dg.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, DocGenerator::kExtensionId), "docs manifest registered");
    auto doc = DocGenerator::generateDocstring("int compute(const Foo& a, int count = 0);");
    check(doc.find("@param a") != std::string::npos && doc.find("@param count") != std::string::npos &&
              doc.find("@return") != std::string::npos,
          "generates Doxygen @param and @return tags");
    auto warns = DocGenerator::parseWarnings("include/a.hpp:17: warning: Member foo is not documented.\n");
    check(warns.size() == 1 && warns[0].line == 17, "parses Doxygen warnings");

    // 5. Telemetry Strip
    TelemetryStrip ts;
    ts.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, TelemetryStrip::kExtensionId), "telemetry manifest registered");
    ts.recordFrameMs(16.0f, &pulse);
    ts.recordFrameMs(20.0f, &pulse);
    auto st = ts.stats();
    check(st.avgFrameMs > 17.0f && st.fps > 40.0f, "computes rolling frame time and FPS stats");

    // Full Resolve graph check
    auto plan = foundry.analyzeConflicts(inv);
    check(plan.valid, "Resolve produces conflict-free plan with all Batch 4 extensions");
    check(pulse.sessionLogEntryCount() >= 6, "Pulse session log received events from Batch 4 extensions");

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "[batch4_extensions_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
