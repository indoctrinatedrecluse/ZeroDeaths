// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "extensions/language_pack.hpp"
#include "licensing/license_manager.hpp"
#include "resolver/operation_coordinator.hpp"
#include "updater/auto_updater.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

int gFailures = 0;

#define EXPECT_TRUE(cond, msg)                                                                     \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << msg << " (" << #cond << ")\n";                              \
            ++gFailures;                                                                           \
        }                                                                                          \
    } while (0)

#define EXPECT_EQ(a, b, msg)                                                                       \
    do {                                                                                           \
        if ((a) != (b)) {                                                                          \
            std::cerr << "[FAIL] " << msg << " (got '" << (a) << "', expected '" << (b) << "')\n"; \
            ++gFailures;                                                                           \
        }                                                                                          \
    } while (0)

void testLicenseManager() {
    using zd::licensing::LicenseManager;
    using zd::licensing::LicenseTier;

    const std::string hwid = LicenseManager::computeHwid();
    EXPECT_TRUE(!hwid.empty(), "HWID must not be empty");
    EXPECT_TRUE(hwid.rfind("HWID-", 0) == 0, "HWID must start with HWID-");

    EXPECT_TRUE(LicenseManager::tierFromPrefix("ADM-AAAA-BBBB-CCCC") == LicenseTier::Admin, "ADM prefix");
    EXPECT_TRUE(LicenseManager::tierFromPrefix("DEV-AAAA-BBBB-CCCC") == LicenseTier::Dev, "DEV prefix");
    EXPECT_TRUE(LicenseManager::tierFromPrefix("USER-AAAA-BBBB-CCCC") == LicenseTier::User, "USER prefix");
    EXPECT_TRUE(LicenseManager::tierFromPrefix("TRIAL") == LicenseTier::Trial, "TRIAL prefix");
    EXPECT_TRUE(LicenseManager::tierFromPrefix("UNKNOWN") == LicenseTier::Trial, "Fallback to Trial");

    EXPECT_EQ(std::string(LicenseManager::tierLabel(LicenseTier::Trial)), std::string("TRIAL"), "Trial label");
    EXPECT_EQ(std::string(LicenseManager::tierLabel(LicenseTier::User)), std::string("USER"), "User label");
    EXPECT_EQ(std::string(LicenseManager::tierLabel(LicenseTier::Dev)), std::string("DEV"), "Dev label");
    EXPECT_EQ(std::string(LicenseManager::tierLabel(LicenseTier::Admin)), std::string("ADMIN"), "Admin label");

    // Non-gated free extensions
    EXPECT_TRUE(!LicenseManager::isExtensionGated("zd.languages.pack"), "Languages pack must be free");
    EXPECT_TRUE(!LicenseManager::isExtensionGated("zd.editor.snippets"), "Snippets must be free");
    EXPECT_TRUE(!LicenseManager::isExtensionGated("zd.docs.browser"), "Docs browser must be free");
    EXPECT_TRUE(!LicenseManager::isExtensionGated("zd.ui.keybinds"), "Keybinds must be free");
    EXPECT_TRUE(!LicenseManager::isExtensionGated("zd.ai.chat"), "AI chat core must not be gated");

    // Gated paid extensions/studios
    EXPECT_TRUE(LicenseManager::isExtensionGated("zd.ui.themes"), "Theme studio must be gated");
    EXPECT_TRUE(LicenseManager::isExtensionGated("zd.vcs.actions"), "Actions studio must be gated");
    EXPECT_TRUE(LicenseManager::isExtensionGated("zd.net.rest"), "REST client must be gated");

    // Validation rules before network call
    LicenseManager mgr;
    const auto userNoPwd = mgr.activate("USER-1111-2222-3333", "alice", "");
    EXPECT_TRUE(!userNoPwd.ok, "USER license must require password");
    const auto devNoPwd = mgr.activate("DEV-1111-2222-3333", "bob", "");
    EXPECT_TRUE(!devNoPwd.ok, "DEV license must require password");
    const auto admNoUser = mgr.activate("ADM-1111-2222-3333", "", "");
    EXPECT_TRUE(!admNoUser.ok, "ADM license must require username");
    const auto badKey = mgr.activate("", "alice", "secret");
    EXPECT_TRUE(!badKey.ok, "Empty license key must fail");
}

void testLanguagePack() {
    zd::extensions::ExtensionManager foundry;
    zd::events::EventHub pulse;
    zd::resolver::OperationCoordinator coord;
    zd::extensions::LanguagePack pack;

    pack.registerWithIde(foundry, &pulse);
    EXPECT_TRUE(pack.languages().size() >= 26, "LanguagePack must seed at least 26 languages");
    EXPECT_TRUE(pack.detectForFile("main.zig") != nullptr, "Detect .zig");
    EXPECT_EQ(pack.detectForFile("main.zig")->id, std::string("zig"), "Zig id");
    EXPECT_TRUE(pack.detectForFile("lib.rs") != nullptr, "Detect .rs");
    EXPECT_EQ(pack.detectForFile("lib.rs")->id, std::string("rust"), "Rust id");
    EXPECT_TRUE(pack.detectForFile("shader.frag") != nullptr, "Detect .frag");

    pack.probeInstalled(coord, &pulse);
    EXPECT_TRUE(!foundry.manifests().empty(), "LanguagePack manifest registered in Foundry");

    const auto report = foundry.analyzeConflicts({});
    EXPECT_TRUE(report.cycles.empty(), "No dependency cycles with LanguagePack");
    EXPECT_TRUE(report.conflicts.empty(), "No conflicts with LanguagePack");
}

void testAutoUpdater() {
    using zd::updater::AutoUpdater;

    EXPECT_TRUE(AutoUpdater::isNewerVersion("0.1.0", "0.1.1"), "0.1.1 > 0.1.0");
    EXPECT_TRUE(AutoUpdater::isNewerVersion("v0.1.0", "v0.2.0"), "v0.2.0 > v0.1.0");
    EXPECT_TRUE(AutoUpdater::isNewerVersion("0.9.9", "1.0.0"), "1.0.0 > 0.9.9");
    EXPECT_TRUE(!AutoUpdater::isNewerVersion("0.1.0", "0.1.0"), "same version not newer");
    EXPECT_TRUE(!AutoUpdater::isNewerVersion("0.2.0", "0.1.9"), "older version not newer");

    const std::string fakeJson = R"json({
        "tag_name": "v0.2.0",
        "name": "Zero Deaths v0.2.0",
        "body": "## Highlights\n- Faster builds\n- Better diffs",
        "html_url": "https://github.com/indoctrinatedrecluse/ZeroDeaths/releases/tag/v0.2.0",
        "assets": [
            {
                "name": "ZeroDeaths-0.2.0-win-x64-portable.zip",
                "browser_download_url": "https://example.invalid/portable.zip",
                "size": 12345
            },
            {
                "name": "ZeroDeaths-Setup-win-x64.exe",
                "browser_download_url": "https://example.invalid/ZeroDeaths-Setup-win-x64.exe",
                "size": 67890
            }
        ]
    })json";

    const auto info = AutoUpdater::parseReleaseJson(fakeJson, "0.1.0");
    EXPECT_TRUE(info.checked, "Parsed release must mark checked=true");
    EXPECT_TRUE(info.updateAvailable, "v0.2.0 must be newer than 0.1.0");
    EXPECT_EQ(info.latestVersion, std::string("0.2.0"), "Normalized latestVersion");
    EXPECT_EQ(info.assetName, std::string("ZeroDeaths-Setup-win-x64.exe"), "Prefer Setup exe over zip");
    EXPECT_TRUE(info.releaseNotesMarkdown.find("## Highlights") != std::string::npos,
                "Markdown release notes preserved");
}

} // namespace

int main() {
    testLicenseManager();
    testLanguagePack();
    testAutoUpdater();

    if (gFailures != 0) {
        std::cerr << "FAILED with " << gFailures << " error(s).\n";
        return EXIT_FAILURE;
    }
    std::cout << "licensing_updater_tests: ALL PASSED\n";
    return EXIT_SUCCESS;
}
