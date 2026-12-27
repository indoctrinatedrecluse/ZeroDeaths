// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "build/cmake_project_provider.hpp"
#include "debug/dap_client.hpp"
#include "lsp/clangd_bridge.hpp"
#include "preservation/preservation_service.hpp"
#include "process/session_manager.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace {

int gFailures = 0;

void check(bool cond, const std::string& label) {
    if (!cond) {
        std::cerr << "[FAIL] " << label << std::endl;
        ++gFailures;
    } else {
        std::cout << "[PASS] " << label << std::endl;
    }
}

void writeFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << text;
}

fs::path makeTempDir(const std::string& name) {
    auto dir = fs::temp_directory_path() / ("zerodeaths_test_" + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

void testPresetsParsing() {
    const auto dir = makeTempDir("presets");
    writeFile(dir / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(Demo)\n");
    writeFile(dir / "CMakePresets.json", R"({
      "version": 6,
      "configurePresets": [
        {
          "name": "base",
          "hidden": true,
          "generator": "Ninja",
          "binaryDir": "${sourceDir}/build/${presetName}"
        },
        {
          "name": "dev-asan",
          "displayName": "Dev ASan",
          "inherits": "base",
          "cacheVariables": {
            "CMAKE_BUILD_TYPE": "Debug",
            "CMAKE_CXX_FLAGS": "-fsanitize=address"
          }
        }
      ]
    })");

    auto presets = zd::build::CMakeProjectProvider::parsePresets(dir);
    check(presets.size() == 1, "parsePresets filters hidden base preset");
    if (presets.size() == 1) {
        check(presets[0].profile.name == "dev-asan", "preset name parsed");
        check(presets[0].generator == "Ninja", "generator inherited from base");
        check(presets[0].profile.usesSanitizers, "sanitizer preset detected");
        check(presets[0].binaryDir.generic_string().find("build/dev-asan") != std::string::npos,
              "binaryDir macro expanded");
    }
    fs::remove_all(dir);
}

void testFileApiQueryAndReply() {
    const auto dir = makeTempDir("fileapi");
    const auto buildDir = dir / "build";
    std::string err;
    check(zd::build::CMakeProjectProvider::writeFileApiQuery(buildDir, err),
          "writeFileApiQuery succeeds");
    check(fs::exists(buildDir / ".cmake/api/v1/query/client-zerodeaths/codemodel-v2"),
          "codemodel-v2 query file created");

    const auto replyDir = buildDir / ".cmake/api/v1/reply";
    writeFile(replyDir / "target-app.json", R"({
      "id": "app::@6890427a",
      "name": "app",
      "type": "EXECUTABLE",
      "artifacts": [{"path": "bin/app.exe"}],
      "sources": [{"path": "src/app.cpp"}]
    })");
    writeFile(replyDir / "codemodel-v2-abc.json", R"({
      "configurations": [{
        "name": "Debug",
        "targets": [{"id": "app::@6890427a", "name": "app", "jsonFile": "target-app.json"}]
      }]
    })");
    writeFile(replyDir / "index-2026-12-25.json", R"({
      "reply": {
        "client-zerodeaths": {
          "codemodel-v2": {"jsonFile": "codemodel-v2-abc.json"}
        }
      }
    })");

    zd::build::CMakeProjectProvider provider;
    check(provider.loadFileApiReply(buildDir, err), "loadFileApiReply succeeds");
    auto targets = provider.targets();
    check(targets.size() == 1, "one target loaded from codemodel");
    if (targets.size() == 1) {
        check(targets[0].name == "app" && targets[0].type == "EXECUTABLE", "target metadata parsed");
        check(targets[0].artifactPath.has_value(), "artifact path parsed");
        auto srcs = provider.sources(targets[0].id);
        check(srcs.size() == 1, "target sources parsed");
    }
    fs::remove_all(dir);
}

void testDiagnosticParsing() {
    auto msvc = zd::build::CMakeProjectProvider::parseDiagnosticLine(
        R"(D:\proj\main.cpp(42,13): error C2065: 'foo': undeclared identifier)");
    check(msvc.has_value() && msvc->line == 42 && msvc->column == 13 &&
          msvc->severity == "error" && msvc->code == "C2065",
          "MSVC diagnostic parsed");

    auto clang = zd::build::CMakeProjectProvider::parseDiagnosticLine(
        "/proj/main.cpp:17:5: warning: unused variable 'x' [-Wunused-variable]");
    check(clang.has_value() && clang->line == 17 && clang->column == 5 &&
          clang->severity == "warning",
          "Clang/GCC diagnostic parsed");

    auto lnk = zd::build::CMakeProjectProvider::parseDiagnosticLine(
        "main.obj : error LNK2019: unresolved external symbol foo");
    check(lnk.has_value() && lnk->severity == "error" && lnk->code == "LNK2019",
          "MSVC linker diagnostic parsed");

    auto none = zd::build::CMakeProjectProvider::parseDiagnosticLine("[10/20] Building CXX object foo.obj");
    check(!none.has_value(), "non-diagnostic ninja line ignored");
}

void testPreservationService() {
    const auto dir = makeTempDir("preservation");
    const auto target = dir / "sample.cpp";
    zd::preservation::PreservationService pres(dir / ".history");

    auto r1 = pres.atomicSave(target, "int v = 1;\n", "save");
    check(r1.ok && !r1.backupSnapshot.has_value(), "first atomicSave succeeds without prior backup");

    auto r2 = pres.atomicSave(target, "int v = 2;\n", "save");
    check(r2.ok && r2.backupSnapshot.has_value(), "second atomicSave records pre-edit backup");

    auto snaps = pres.listSnapshots(target);
    check(snaps.size() == 3, "WAL contains save + pre-save + save snapshots");

    auto restored = pres.restoreSnapshot(*r2.backupSnapshot, target);
    check(restored.ok, "restoreSnapshot succeeds");
    std::string content;
    {
        std::ifstream in(target, std::ios::binary);
        content.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    check(content == "int v = 1;\n", "restored file matches original v1 content");

    const auto pruned = pres.prune(2);
    check(pruned >= 1 && pres.listSnapshots(target).size() == 2, "prune retains maxPerFile snapshots");

    std::error_code ec;
    fs::remove_all(dir, ec);
}

void testDapFraming() {
    nlohmann::json m1 = {{"seq", 1}, {"type", "request"}, {"command", "initialize"}};
    nlohmann::json m2 = {{"seq", 2}, {"type", "event"}, {"event", "stopped"}};
    std::string stream = zd::debug::DapClient::encodeFrame(m1) + zd::debug::DapClient::encodeFrame(m2);

    // Feed partial chunk first
    std::string buf = stream.substr(0, 12);
    auto none = zd::debug::DapClient::decodeFrames(buf);
    check(none.empty(), "DAP decoder waits on partial header/body");

    buf += stream.substr(12);
    std::string err;
    auto msgs = zd::debug::DapClient::decodeFrames(buf, &err);
    check(msgs.size() == 2 && buf.empty(), "DAP decoder extracts both complete frames");
    if (msgs.size() == 2) {
        check(msgs[0]["command"] == "initialize", "first DAP frame matches");
        check(msgs[1]["event"] == "stopped", "second DAP frame matches");
    }
}

void testSessionManager() {
    zd::process::SessionManager mgr;
    zd::process::SessionLaunchSpec spec;
    spec.label = "echo-test";
    spec.kind = zd::process::SessionKind::Tool;
#ifdef _WIN32
    spec.executable = "cmd.exe";
    spec.args = {"/c", "echo ZERODEATHS_OK"};
#else
    spec.executable = "/bin/echo";
    spec.args = {"ZERODEATHS_OK"};
#endif

    const auto sid = mgr.start(spec);
    check(sid != 0, "SessionManager starts real process");
    check(mgr.waitForExit(sid, std::chrono::seconds(5)), "process exits within timeout");
    auto snap = mgr.snapshot(sid);
    check(snap.state == zd::process::SessionState::Exited && snap.exitCode == 0,
          "session exited with code 0");
    bool foundOutput = false;
    for (const auto& l : snap.lines) {
        if (l.find("ZERODEATHS_OK") != std::string::npos) {
            foundOutput = true;
            break;
        }
    }
    check(foundOutput, "session captured stdout line");
}

void testToolchainAndClangdBridge() {
    auto report = zd::lsp::discoverToolchain();
    check(report.cmake.found, "discoverToolchain finds cmake");
    check(report.ninja.found, "discoverToolchain finds ninja");
    check(report.git.found, "discoverToolchain finds git");

    const auto dir = makeTempDir("clangd");
    std::string msg;
    check(zd::lsp::ensureClangdConfig(dir, dir / "build", msg), "ensureClangdConfig writes .clangd");
    check(fs::exists(dir / ".clangd"), ".clangd file exists");
    fs::remove_all(dir);
}

} // namespace

int main() {
    std::cout << "-> testPresetsParsing" << std::endl; testPresetsParsing();
    std::cout << "-> testFileApiQueryAndReply" << std::endl; testFileApiQueryAndReply();
    std::cout << "-> testDiagnosticParsing" << std::endl; testDiagnosticParsing();
    std::cout << "-> testPreservationService" << std::endl; testPreservationService();
    std::cout << "-> testDapFraming" << std::endl; testDapFraming();
    std::cout << "-> testSessionManager" << std::endl; testSessionManager();
    std::cout << "-> testToolchainAndClangdBridge" << std::endl; testToolchainAndClangdBridge();

    if (gFailures > 0) {
        std::cerr << "\nPhase 1 tests failed: " << gFailures << "\n";
        return 1;
    }
    std::cout << "\nAll Phase 1 tests passed.\n";
    return 0;
}
