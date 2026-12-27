// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/acp_session.hpp"
#include "ai/mcp_router.hpp"
#include "core/crash_reporter.hpp"
#include "core/ide_state.hpp"
#include "updater/auto_updater.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool cond, const char* msg) {
    if (cond) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "FAIL: " << msg << "\n";
    }
}

} // namespace

int main() {
    // 1. CrashReporter redaction & diagnostics bundle export
    const std::string rawSecret =
        R"({"api_key":"sk-1234567890abcdef1234567890","licenseKey":"ADM-1234-5678-ABCD","password":"myPassword!","note":"keep me"})";
    const std::string red = zd::core::CrashReporter::redactSensitiveText(rawSecret);
    check(red.find("sk-1234567890") == std::string::npos, "API key should be redacted");
    check(red.find("ADM-1234-5678-ABCD") == std::string::npos, "License key should be redacted");
    check(red.find("myPassword!") == std::string::npos, "Password should be redacted");
    check(red.find("keep me") != std::string::npos, "Non-sensitive text preserved");

    const std::string kvRaw = "token=ghp_ABCDEFGHIJKLMNOPQRSTUVWXYZ1234 user=dev";
    const std::string kvRed = zd::core::CrashReporter::redactSensitiveText(kvRaw);
    check(kvRed.find("ghp_ABCD") == std::string::npos, "KV GitHub token redacted");
    check(kvRed.find("user=dev") != std::string::npos, "Non-sensitive KV preserved");

    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_hardening_tier_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    const auto bundle = zd::core::CrashReporter::exportDiagnosticsBundle(
        tmpDir / "bundle", tmpDir, {"[ai] api_key=sk-abcdefghijklmnopqrstuvwx"}, "0.2.0");
    check(bundle.ok, "Diagnostics bundle export succeeds");
    check(!bundle.filesWritten.empty(), "Diagnostics bundle writes files");
    {
        std::ifstream in(tmpDir / "bundle" / "recent_logs.txt");
        std::string txt((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        check(txt.find("sk-abcdef") == std::string::npos, "Exported logs redact secrets");
    }

    // 2. AutoUpdater SHA256SUMS parsing & file digest
    const std::string sums =
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa  ZeroDeaths-0.3.0-win-x64.zip\n"
        "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb  ZeroDeaths-Setup-win-x64.exe\n"
        "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc  install.ps1\n";
    check(zd::updater::AutoUpdater::lookupSha256InSums(sums, "ZeroDeaths-Setup-win-x64.exe") ==
              "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
          "SHA256SUMS lookup matches Setup exe");
    check(zd::updater::AutoUpdater::lookupSha256InSums(sums, "missing.exe").empty(),
          "SHA256SUMS lookup returns empty for unknown asset");

    const std::string relJson = R"({
      "tag_name": "v0.3.0",
      "name": "Zero Deaths v0.3.0",
      "body": "## What's New",
      "assets": [
        {"name": "ZeroDeaths-Setup-win-x64.exe", "browser_download_url": "https://example.com/setup.exe", "size": 12345},
        {"name": "SHA256SUMS.txt", "browser_download_url": "https://example.com/SHA256SUMS.txt", "size": 256}
      ]
    })";
    const auto uinfo = zd::updater::AutoUpdater::parseReleaseJson(relJson, "0.2.0");
    check(uinfo.updateAvailable, "Detects 0.3.0 > 0.2.0");
    check(uinfo.sha256SumsUrl == "https://example.com/SHA256SUMS.txt", "Extracts SHA256SUMS.txt URL");

#ifdef _WIN32
    std::filesystem::create_directories(tmpDir, ec);
    const auto sampleFile = tmpDir / "abc.txt";
    {
        std::ofstream out(sampleFile, std::ios::binary);
        out << "abc";
    }
    const std::string sha = zd::updater::AutoUpdater::computeFileSha256(sampleFile);
    check(sha == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "BCrypt SHA-256('abc') matches standard vector");
#endif

    // 3. MCP Intelligence Tools (diagnostics, CTest results, workspace summary)
    zd::ai::McpRouter mcp;
    mcp.registerIntelligenceTools(
        []() -> std::vector<zd::ai::McpDiagnosticItem> {
            return {
                {"build", "error", "src/main.cpp", 42, 5, "undeclared identifier"},
                {"clangd", "warning", "src/foo.cpp", 10, 1, "unused variable"},
            };
        },
        []() -> std::vector<zd::ai::McpTestResultItem> {
            return {
                {"unit_ok", true, 0.01, ""},
                {"unit_fail", false, 0.12, "Expected 1 == 2"},
            };
        },
        []() {
            return nlohmann::json{{"workspaceRoot", "D:/Demo"}, {"targetCount", 3}};
        });
    const auto listResp = mcp.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"}});
    check(listResp["result"]["tools"].size() == 3, "MCP registers 3 intelligence tools");

    const auto diagResp = mcp.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"},
        {"params", {{"name", "zerodeaths.ide.diagnostics"}, {"arguments", {{"severity", "error"}}}}},
    });
    const auto diagJson = nlohmann::json::parse(diagResp["result"]["content"][0]["text"].get<std::string>());
    check(diagJson["count"] == 1, "MCP diagnostics severity filter returns 1 error");

    const auto testResp = mcp.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 3}, {"method", "tools/call"},
        {"params", {{"name", "zerodeaths.ide.test_results"}, {"arguments", {{"failedOnly", true}}}}},
    });
    const auto testJson = nlohmann::json::parse(testResp["result"]["content"][0]["text"].get<std::string>());
    check(testJson["passed"] == 1 && testJson["failed"] == 1 && testJson["tests"].size() == 1,
          "MCP test_results failedOnly filter works");

    // 4. ACP cancel notification framing
    const auto cancelMsg = zd::ai::AcpSessionManager::buildCancelNotification("sess-42");
    check(cancelMsg["method"] == "session/cancel" && cancelMsg["params"]["sessionId"] == "sess-42",
          "ACP cancel notification payload matches spec");

    // 5. Workspace state parsing & trust key normalization
    zd::core::IdeWorkspaceState wsState;
    wsState.sidebarWidth = 123.0f;
    check(!zd::core::IdeWorkspaceState::fromJson("{not json", wsState) && wsState.sidebarWidth == 123.0f,
          "Malformed workspace state rejected without mutating state");
    check(zd::core::IdeWorkspaceState::fromJson(
              R"({"layout":{"sidebarWidth":410.5},"editor":{"openFiles":["a.cpp",5,"b.cpp"],"lastActiveFile":"a.cpp"}})",
              wsState) &&
              wsState.sidebarWidth == 410.5f && wsState.openFiles.size() == 2 && wsState.lastActiveFile == "a.cpp",
          "Workspace state skips wrong-typed array entries");
    check(!zd::core::IdeWorkspaceState::fromJson(R"({"layout":{"sidebarWidth":"wide"}})", wsState),
          "Type-mismatched workspace state field rejected atomically");
    const std::string wsKey = zd::core::GlobalSessionState::normalizeWorkspaceKey(tmpDir);
    const std::string wsKeyTrailing =
        zd::core::GlobalSessionState::normalizeWorkspaceKey(std::filesystem::path(tmpDir.string() + "/"));
    check(!wsKey.empty() && wsKey == wsKeyTrailing, "Workspace trust key strips trailing separator");
#ifdef _WIN32
    const bool allLower = std::all_of(wsKey.begin(), wsKey.end(), [](unsigned char c) {
        return c < 'A' || c > 'Z';
    });
    check(allLower, "Workspace trust key is case-normalized on Windows");
#endif

    std::filesystem::remove_all(tmpDir, ec);
    std::cout << "hardening_suite_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
