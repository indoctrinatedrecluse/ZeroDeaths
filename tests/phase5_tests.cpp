// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "build/extra_providers.hpp"
#include "ext/plugin_registry.hpp"
#include "extras/extras_toolkit.hpp"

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

void testPluginRegistry() {
    zd::ext::PluginRegistry reg;
    bool ran = false;
    reg.registerCommand({"test.hello", "Say Hello", "Demo", [&]() {
        ran = true;
        return true;
    }});
    check(reg.commandCount() == 1, "command registered");
    check(reg.searchCommands("hello").size() == 1, "command search finds match");
    check(reg.executeCommand("test.hello") && ran, "command handler executed");

    int hookHits = 0;
    reg.subscribeHook("onSave", [&](const zd::ext::HookEvent& ev) {
        if (ev.payload == "main.cpp") ++hookHits;
    });
    check(reg.emitHook({"onSave", "main.cpp"}) == 1 && hookHits == 1, "lifecycle hook dispatched");
}

void testExtraProjectProviders() {
    const auto base = fs::temp_directory_path() / "zerodeaths_p5_builds";
    std::error_code ec;
    fs::remove_all(base, ec);

    const auto mesonDir = base / "meson";
    const auto bazelDir = base / "bazel";
    const auto buckDir = base / "buck2";
    writeFile(mesonDir / "meson.build", "project('demo', 'cpp')\n");
    writeFile(bazelDir / "MODULE.bazel", "module(name = 'demo')\n");
    writeFile(buckDir / ".buckconfig", "[project]\n");

    check(zd::build::detectProjectBuildSystems(mesonDir).front() == "Meson", "detects Meson");
    check(zd::build::detectProjectBuildSystems(bazelDir).front() == "Bazel", "detects Bazel");
    check(zd::build::detectProjectBuildSystems(buckDir).front() == "Buck2", "detects Buck2");

    fs::remove_all(base, ec);
}

void testExtrasToolkit() {
    const auto base = fs::temp_directory_path() / "zerodeaths_p5_docs";
    std::error_code ec;
    fs::remove_all(base, ec);

    const auto docsDir = base / "cpp.docset" / "Contents" / "Resources" / "Documents";
    writeFile(docsDir / "jthread.html", "<html>std::jthread</html>");
    auto idx = zd::extras::ExtrasToolkit::scanDashDocsets(base);
    check(idx.size() == 1 && idx[0].docset == "cpp", "Dash docset scanned cleanly");
    check(zd::extras::ExtrasToolkit::searchDocsets(idx, "jthread").size() == 1,
          "Dash docset search finds jthread");

    check(zd::extras::ExtrasToolkit::buildDoxygenArgs("Doxyfile").size() == 1, "Doxygen args built");
    check(zd::extras::ExtrasToolkit::buildSphinxArgs("docs", "out").size() == 4, "Sphinx args built");
    check(zd::extras::ExtrasToolkit::buildWinDbgDumpArgs("crash.dmp", "srv*").size() == 4,
          "WinDbg dump args built");
    check(zd::extras::ExtrasToolkit::buildLibFuzzerArgs("corpus", 1000).size() == 2,
          "libFuzzer args built");
    check(zd::extras::ExtrasToolkit::buildAflFuzzArgs("in", "out", "fuzz.bin").size() == 7,
          "AFL++ args built");

    const std::string sgJson = R"({"results":[
      {"check_id":"cpp.unsafe-strcpy","path":"src/a.cpp","start":{"line":12},
       "extra":{"severity":"WARNING","message":"Prefer bounded copy"}}
    ]})";
    auto findings = zd::extras::ExtrasToolkit::parseSemgrepJson(sgJson);
    check(findings.size() == 1 && findings[0].line == 12 && findings[0].severity == "WARNING",
          "Semgrep JSON finding parsed");

    fs::remove_all(base, ec);
}

} // namespace

int main() {
    std::cout << "-> testPluginRegistry" << std::endl; testPluginRegistry();
    std::cout << "-> testExtraProjectProviders" << std::endl; testExtraProjectProviders();
    std::cout << "-> testExtrasToolkit" << std::endl; testExtrasToolkit();

    if (gFailures > 0) {
        std::cerr << "\nPhase 5 tests failed: " << gFailures << std::endl;
        return 1;
    }
    std::cout << "\nAll Phase 5 tests passed." << std::endl;
    return 0;
}
