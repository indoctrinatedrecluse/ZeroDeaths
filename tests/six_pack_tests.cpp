// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/diff_history.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/profiler_flame.hpp"
#include "extensions/shader_preview.hpp"
#include "extensions/socket_monitor.hpp"
#include "extensions/sqlite_browser.hpp"
#include "extensions/struct_layout.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace zd::extensions;

namespace {

std::filesystem::path makeTmp(const char* name) {
    const auto p = std::filesystem::temp_directory_path() / name;
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p, ec);
    return p;
}

void testSqliteBrowser() {
    ExtensionManager extMgr;
    zd::events::EventHub pulse;
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres;
    const auto tmp = makeTmp("zd_test_sqlite");
    pres.setHistoryRoot(tmp / "wal");

    SqliteBrowser sb;
    sb.registerWithIde(extMgr, &pulse);

    // Craft a valid 100-byte SQLite3 header (4096B page size, 3 pages, UTF-8=1, userVer=7)
    const auto dbPath = tmp / "sample.db";
    std::array<std::uint8_t, 100> hdr{};
    std::memcpy(hdr.data(), "SQLite format 3\0", 16);
    hdr[16] = 0x10; hdr[17] = 0x00; // 4096 BE
    hdr[28] = 0; hdr[29] = 0; hdr[30] = 0; hdr[31] = 3;
    hdr[56] = 0; hdr[57] = 0; hdr[58] = 0; hdr[59] = 1;
    hdr[60] = 0; hdr[61] = 0; hdr[62] = 0; hdr[63] = 7;
    {
        std::ofstream out(dbPath, std::ios::binary);
        out.write(reinterpret_cast<const char*>(hdr.data()), hdr.size());
    }

    const auto parsed = SqliteBrowser::inspectHeader(dbPath);
    assert(parsed.validSqlite);
    assert(parsed.pageSize == 4096);
    assert(parsed.pageCount == 3);
    assert(parsed.textEncoding == 1);
    assert(parsed.userVersion == 7);

    SqliteQueryResult qr;
    qr.ok = true;
    qr.columns = {"id", "note"};
    qr.rows = {{"1", "hello, \"world\""}, {"2", "plain"}};
    const auto csv = SqliteBrowser::toCsv(qr);
    assert(csv.find("\"hello, \"\"world\"\"\"") != std::string::npos);

    std::string err;
    assert(sb.exportCsv(tmp / "out.csv", qr, pres, coord, &pulse, &err));
    assert(coord.activeLeaseCount() == 0);

    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::cout << "[PASS] testSqliteBrowser\n";
}

void testSocketMonitor() {
    ExtensionManager extMgr;
    zd::events::EventHub pulse;
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres;
    const auto tmp = makeTmp("zd_test_sockets");
    pres.setHistoryRoot(tmp / "wal");

    SocketMonitor sm;
    sm.registerWithIde(extMgr, &pulse);

    const std::string raw =
        "Proto  Local Address          Foreign Address        State           PID\n"
        "  TCP    0.0.0.0:5173           0.0.0.0:0              LISTENING       4242\n"
        "  TCP    127.0.0.1:443          10.0.0.1:51234         ESTABLISHED     1001\n"
        "  UDP    0.0.0.0:5353           *:*                                    2002\n";
    const auto entries = SocketMonitor::parseNetstatOutput(raw);
    assert(entries.size() == 3);
    assert(entries[0].localPort == 5173 && entries[0].isDevPort && entries[0].pid == 4242);
    assert(entries[1].state == "ESTABLISHED" && !entries[1].isDevPort);
    assert(entries[2].protocol == "UDP" && entries[2].pid == 2002);

    std::string err;
    assert(sm.exportSnapshotJson(tmp / "sockets.json", entries, pres, coord, &pulse, &err));
    assert(coord.activeLeaseCount() == 0);

    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::cout << "[PASS] testSocketMonitor\n";
}

void testDiffHistory() {
    ExtensionManager extMgr;
    zd::events::EventHub pulse;
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres;
    const auto tmp = makeTmp("zd_test_diff_hist");
    pres.setHistoryRoot(tmp / "wal");

    DiffHistory dh;
    dh.registerWithIde(extMgr, &pulse);

    const std::string log =
        "abcdef123456|abcdef1|Alice|2026-12-26|feat: add shader lab\n"
        "123456abcdef|123456a|Bob|2026-12-25|fix: typo|extra\n";
    const auto entries = DiffHistory::parseGitLogOutput(log);
    assert(entries.size() == 2);
    assert(entries[0].shortHash == "abcdef1" && entries[0].subject == "feat: add shader lab");
    assert(entries[1].subject == "fix: typo|extra");

    std::string err;
    assert(dh.exportPatch(tmp / "p.patch", "--- a\n+++ b\n", pres, coord, &pulse, &err));
    assert(coord.activeLeaseCount() == 0);

    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::cout << "[PASS] testDiffHistory\n";
}

void testShaderPreview() {
    ExtensionManager extMgr;
    zd::events::EventHub pulse;
    ShaderPreview sp;
    sp.registerWithIde(extMgr, &pulse);

    const std::string glsl =
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 FragColor;\n"
        "uniform vec4 uColor;\n"
        "uniform float uTime;\n"
        "void main() {\n"
        "    FragColor = uColor * uTime;\n"; // intentional missing brace
    const auto a = ShaderPreview::analyzeSource(glsl, ".frag");
    assert(a.language == "GLSL");
    assert(a.uniforms.size() == 2);
    assert(a.entryPoints.size() == 1 && a.entryPoints[0] == "main");
    assert(!a.diagnostics.empty()); // unbalanced brace

    const std::string hlsl =
        "cbuffer Globals { float4 Tint; float Roughness; };\n"
        "float4 PSMain() : SV_Target { return Tint; }\n";
    const auto h = ShaderPreview::analyzeSource(hlsl, ".hlsl");
    assert(h.language == "HLSL");
    assert(h.entryPoints.size() == 1 && h.entryPoints[0] == "PSMain");
    assert(h.diagnostics.empty());
    std::cout << "[PASS] testShaderPreview\n";
}

void testStructLayout() {
    ExtensionManager extMgr;
    zd::events::EventHub pulse;
    StructLayoutAnalyzer sa;
    sa.registerWithIde(extMgr, &pulse);

    const std::string code =
        "struct Bad {\n"
        "    char a;\n"
        "    double b;\n"
        "    char c;\n"
        "};\n";
    const auto reps = StructLayoutAnalyzer::analyzeCode(code, 0, 8);
    assert(reps.size() == 1);
    assert(reps[0].totalSize == 24);
    assert(reps[0].totalPadding == 14);
    assert(reps[0].optimalSize == 16); // double (8) + char (1) + char (1) + tail (6) = 16
    assert(reps[0].reorderedSnippet.find("saves 8B") != std::string::npos);

    const auto packed = StructLayoutAnalyzer::analyzeCode(code, 1, 8);
    assert(packed[0].totalSize == 10);
    assert(packed[0].totalPadding == 0);
    std::cout << "[PASS] testStructLayout\n";
}

void testProfilerFlame() {
    ExtensionManager extMgr;
    zd::events::EventHub pulse;
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres;
    const auto tmp = makeTmp("zd_test_flame");
    pres.setHistoryRoot(tmp / "wal");

    ProfilerFlameViewer fv;
    fv.registerWithIde(extMgr, &pulse);

    const std::string jsonTrace =
        R"({"traceEvents":[)"
        R"({"name":"Frame","ph":"X","ts":0,"dur":1000,"tid":1},)"
        R"({"name":"Physics","ph":"X","ts":100,"dur":400,"tid":1},)"
        R"({"name":"Render","ph":"X","ts":500,"dur":450,"tid":1}]})";
    const auto rep = ProfilerFlameViewer::parseTraceText(jsonTrace);
    assert(rep.spans.size() == 3);
    assert(rep.maxDepth == 1);
    assert(std::fabs(rep.spans[0].selfUs - 150.0) < 1e-4);
    assert(rep.hotspots.size() == 3);

    const std::string csvTrace = "Outer,0,500,0\nInner,100,200,1\n";
    const auto rep2 = ProfilerFlameViewer::parseTraceText(csvTrace);
    assert(rep2.spans.size() == 2);
    assert(std::fabs(rep2.spans[0].selfUs - 300.0) < 1e-4);

    std::string err;
    assert(fv.exportHotspotsCsv(tmp / "hot.csv", rep, pres, coord, &pulse, &err));
    assert(coord.activeLeaseCount() == 0);

    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::cout << "[PASS] testProfilerFlame\n";
}

void testAllBuiltinsResolveCleanly() {
    ExtensionManager extMgr;
    extMgr.registerBuiltinManifests();
    zd::toolchains::ToolchainInventory inv;
    const auto plan = extMgr.analyzeConflicts(inv, {});
    assert(plan.valid);
    assert(plan.conflicts.empty());
    assert(plan.cycles.empty());
    std::cout << "[PASS] testAllBuiltinsResolveCleanly\n";
}

} // namespace

int main() {
    testSqliteBrowser();
    testSocketMonitor();
    testDiffHistory();
    testShaderPreview();
    testStructLayout();
    testProfilerFlame();
    testAllBuiltinsResolveCleanly();
    std::cout << "All six_pack_tests passed.\n";
    return 0;
}
