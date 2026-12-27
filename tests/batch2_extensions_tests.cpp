// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/env_profiles.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/hex_viewer.hpp"
#include "extensions/include_manager.hpp"
#include "extensions/license_checker.hpp"
#include "extensions/scratchpad.hpp"
#include "preservation/preservation_service.hpp"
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

void writeFile(const std::filesystem::path& p, const std::string& content) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << content;
}

} // namespace

int main() {
    using namespace zd::extensions;

    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_batch2_ext_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    zd::events::EventHub pulse;
    zd::toolchains::ToolchainInventory inv;
    ExtensionManager foundry;
    foundry.registerBuiltinManifests();
    zd::resolver::OperationCoordinator coord;
    zd::preservation::PreservationService pres(tmpDir / "history");
    std::string err;

    // 1. Include Manager (missing guard + cycle + atomic fix)
    IncludeManager incs;
    incs.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, IncludeManager::kExtensionId), "includes manifest registered");
    const auto ha = tmpDir / "a.hpp";
    const auto hb = tmpDir / "b.hpp";
    writeFile(ha, "#include \"b.hpp\"\nint a();\n");
    writeFile(hb, "#pragma once\n#include \"a.hpp\"\nint b();\n");
    auto incRep = incs.analyzeHeaders(tmpDir, {ha, hb}, coord, &pulse);
    check(incRep.headersScanned == 2 && incRep.missingGuards == 1 && incRep.cyclesFound >= 1,
          "IncludeManager detects missing guard and circular include");
    check(incs.insertPragmaOnceAtomic(ha, pres, coord, pulse, &err), "insertPragmaOnceAtomic succeeds");
    auto incRep2 = incs.analyzeHeaders(tmpDir, {ha, hb}, coord, &pulse);
    check(incRep2.missingGuards == 0, "missing guard resolved after #pragma once insertion");

    // 2. Env Profile Manager
    EnvProfileManager envs;
    envs.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, EnvProfileManager::kExtensionId), "env manifest registered");
    EnvProfile customEnv{"", "Vulkan Dev", {{"VULKAN_SDK", "C:/VulkanSDK"}}, {}, false};
    check(envs.upsertProfile(customEnv, coord, pulse, &err), "upsert env profile");
    check(envs.activateProfile("clang_ninja", coord, pulse, false, &err), "activate builtin env profile");
    check(envs.saveToFile(tmpDir / "env.json", pres, coord, pulse, &err), "env profiles saved");
    EnvProfileManager envsLoaded;
    envsLoaded.seedBuiltins();
    check(envsLoaded.loadFromFile(tmpDir / "env.json", &pulse) && envsLoaded.activeId() == "clang_ninja",
          "env profiles round-trip");

    // 3. License Checker
    LicenseChecker lic;
    lic.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, LicenseChecker::kExtensionId), "license manifest registered");
    const auto fOk = tmpDir / "ok.cpp";
    const auto fMiss = tmpDir / "miss.cpp";
    writeFile(fOk, "// SPDX-License-Identifier: Apache-2.0\nint ok();\n");
    writeFile(fMiss, "int miss();\n");
    auto licRep = lic.scanFiles(tmpDir, {fOk, fMiss}, coord, &pulse);
    check(licRep.compliant == 1 && licRep.missing == 1, "LicenseChecker finds missing SPDX header");
    check(lic.prependProprietaryHeaderAtomic(fMiss, pres, coord, pulse, &err), "prependProprietaryHeaderAtomic succeeds");
    auto licRep2 = lic.scanFiles(tmpDir, {fOk, fMiss}, coord, &pulse);
    check(licRep2.compliant == 2 && licRep2.missing == 0, "license header compliant after proprietary fix");
    check(LicenseChecker::isPermissiveSpdx("Apache-2.0") && LicenseChecker::isPermissiveSpdx("MIT") &&
              LicenseChecker::isPermissiveSpdx("(Apache-2.0 OR MIT) AND BSD-3-Clause") &&
              LicenseChecker::isPermissiveSpdx("Apache-2.0 WITH LLVM-exception"),
          "SPDX parser accepts exact permissive identifiers and expressions");
    check(!LicenseChecker::isPermissiveSpdx("Apache-2.0x") &&
              !LicenseChecker::isPermissiveSpdx("GPL-3.0-only") &&
              !LicenseChecker::isPermissiveSpdx("Apache-2.0 WITH Unknown-exception") &&
              !LicenseChecker::isPermissiveSpdx("Apache-2.0 WITH") &&
              !LicenseChecker::isPermissiveSpdx(""),
          "SPDX parser rejects partial/substring matches and dangling WITH");

    // 4. Hex Viewer
    HexViewer hex;
    hex.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, HexViewer::kExtensionId), "hexview manifest registered");
    const auto binFile = tmpDir / "sample.bin";
    {
        std::ofstream out(binFile, std::ios::binary);
        const char data[] = "\x00\x01\x02ZERO_DEATHS\x00\x7F\xFF";
        out.write(data, sizeof(data) - 1);
    }
    auto page = hex.readPage(binFile, 0, 64, coord, &pulse);
    check(page.error.empty() && !page.formatted.empty() && !page.asciiStrings.empty(),
          "HexViewer formats binary bytes and extracts ASCII strings");

    // 5. Scratchpad
    ScratchpadManager sp;
    sp.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, ScratchpadManager::kExtensionId), "scratchpad manifest registered");
    check(sp.upsertNote({"", "Debug Plan", "Check frame timer"}, coord, pulse, &err), "upsert scratchpad note");
    check(sp.saveToFile(tmpDir / "scratch.json", pres, coord, pulse, &err), "scratchpad saved");
    ScratchpadManager spLoaded;
    check(spLoaded.loadFromFile(tmpDir / "scratch.json", &pulse) && spLoaded.all().size() >= 2,
          "scratchpad round-trip");

    // Full Resolve graph check
    auto plan = foundry.analyzeConflicts(inv);
    check(plan.valid, "Resolve produces conflict-free plan with all Batch 2 extensions");
    check(pulse.sessionLogEntryCount() >= 10, "Pulse session log received lifecycle & action events from Batch 2 extensions");

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "[batch2_extensions_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
