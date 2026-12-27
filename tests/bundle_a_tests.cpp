// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "core/ide_state.hpp"
#include "lsp/clangd_bridge.hpp"
#include "quality/quality_tools.hpp"
#include "vcs/workspace_manager.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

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

void testCtestOutputParser() {
    const std::string output =
        "Test project D:/Projects/ZeroDeaths/build/win-x64-debug\n"
        "    Start 1: zerodeaths_phase1_tests\n"
        "1/3 Test #1: zerodeaths_phase1_tests ..........   Passed    0.32 sec\n"
        "2/3 Test #2: zerodeaths_fail_demo .............***Failed    0.15 sec\n"
        "3/3 Test #3: zerodeaths_slow_demo .............***Timeout   5.00 sec\n";
    auto results = zd::quality::QualityTools::parseCtestOutput(output);
    check(results.size() == 3, "parseCtestOutput parses all 3 test rows");
    check(results[0].name == "zerodeaths_phase1_tests" && results[0].passed &&
              results[0].timeSeconds > 0.3,
          "first passed CTest row parsed accurately");
    check(results[1].name == "zerodeaths_fail_demo" && !results[1].passed &&
              results[1].failureMessage.find("Failed") != std::string::npos,
          "failed CTest row parsed accurately");
    check(results[2].name == "zerodeaths_slow_demo" && !results[2].passed &&
              results[2].failureMessage.find("Timeout") != std::string::npos,
          "timeout CTest row parsed accurately");
}

void testSettingsStatePersistence() {
    zd::core::IdeWorkspaceState in;
    in.formatOnSave = true;
    in.showToasts = false;
    const std::string jsonText = zd::core::IdeWorkspaceState::toJson(in);
    zd::core::IdeWorkspaceState out;
    check(zd::core::IdeWorkspaceState::fromJson(jsonText, out), "state JSON parses");
    check(out.formatOnSave == true && out.showToasts == false,
          "formatOnSave and showToasts round-trip cleanly");
}

void testGitCommitAndDiscard() {
    namespace fs = std::filesystem;
    if (!zd::lsp::findExecutable("git")) {
        return;
    }
    const fs::path tmp = fs::temp_directory_path() / "zd_bundle_a_git_test";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);

    // Initialize a local test git repo
    const std::string initCmd = "cd /d \"" + tmp.string() + "\" && git init -q && git config user.name \"ZD Test\" && git config user.email \"zd@example.com\"";
    if (std::system(initCmd.c_str()) != 0) {
        fs::remove_all(tmp, ec);
        return;
    }

    {
        std::ofstream f(tmp / "hello.txt");
        f << "line1\n";
    }

    zd::vcs::WorkspaceManager wm;
    wm.setTools("jj", "git", false, true);
    wm.setRepositoryRoot(tmp);

    auto cRes = wm.commitOrDescribe("initial commit");
    check(cRes.ok, "commitOrDescribe commits in Git-only repo");

    // Modify file and discard
    {
        std::ofstream f(tmp / "hello.txt", std::ios::trunc);
        f << "modified\n";
    }
    auto dRes = wm.discardFile("hello.txt");
    check(dRes.ok, "discardFile restores modified file");
    {
        std::ifstream in(tmp / "hello.txt");
        std::string content;
        std::getline(in, content);
        check(content == "line1", "discardFile restored original content");
    }

    auto emptyCommit = wm.commitOrDescribe("");
    check(!emptyCommit.ok, "commitOrDescribe rejects empty commit message");

    fs::remove_all(tmp, ec);
}

} // namespace

int main() {
    testCtestOutputParser();
    testSettingsStatePersistence();
    testGitCommitAndDiscard();

    std::cout << "[bundle_a_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
