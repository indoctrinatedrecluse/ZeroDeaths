// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "diff/diff_engine.hpp"
#include "lsp/clangd_bridge.hpp"
#include "preservation/preservation_service.hpp"
#include "vcs/workspace_manager.hpp"

#include <cstdlib>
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

fs::path makeTempDir(const std::string& name) {
    auto dir = fs::temp_directory_path() / ("zerodeaths_p2_" + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

void writeFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << text;
}

void testRepoKindDetection() {
    const auto base = makeTempDir("repokind");
    const auto noneDir = base / "none";
    const auto gitDir = base / "git";
    const auto jjDir = base / "jj";
    const auto coloDir = base / "colocated";

    fs::create_directories(noneDir);
    fs::create_directories(gitDir / ".git");
    fs::create_directories(jjDir / ".jj");
    fs::create_directories(coloDir / ".jj");
    fs::create_directories(coloDir / ".git");

    check(zd::vcs::WorkspaceManager::detectRepoKind(noneDir) == zd::vcs::RepoKind::None,
          "detects plain directory");
    check(zd::vcs::WorkspaceManager::detectRepoKind(gitDir) == zd::vcs::RepoKind::GitOnly,
          "detects Git-only repo");
    check(zd::vcs::WorkspaceManager::detectRepoKind(jjDir) == zd::vcs::RepoKind::JjOnly,
          "detects jj-only repo");
    check(zd::vcs::WorkspaceManager::detectRepoKind(coloDir) == zd::vcs::RepoKind::ColocatedJjGit,
          "detects colocated jj + Git repo");

    std::error_code ec;
    fs::remove_all(base, ec);
}

void testJjParsers() {
    const std::string wsOut =
        "default: qpvuntsm 1234abcd (empty) (no description set)\n"
        "agent-refactor: yostqsxw 9876fedc refactor parser\n";
    auto ws = zd::vcs::WorkspaceManager::parseJjWorkspaces(wsOut, "D:/repo");
    check(ws.size() == 2, "parses two jj workspaces");
    if (ws.size() == 2) {
        check(ws[0].isPrimary && ws[0].role == zd::vcs::WorkspaceRole::Primary,
              "default jj workspace marked Primary");
        check(!ws[1].isPrimary && ws[1].role == zd::vcs::WorkspaceRole::Agent,
              "agent-refactor workspace inferred as Agent role");
    }

    const std::string opOut =
        "abc123\t2026-12-25 12:00:00\tsnapshot working copy\n"
        "def456\t2026-12-25 11:55:00\tcreate workspace agent-refactor\n";
    auto ops = zd::vcs::WorkspaceManager::parseJjOpLog(opOut);
    check(ops.size() == 2 && ops[0].opId == "abc123", "parses jj operation log");

    const std::string jjSt =
        "Working copy changes:\n"
        "M src/main.cpp\n"
        "A src/new.cpp\n"
        "There are unresolved conflicts at these paths:\n"
        "C src/conflict.cpp\n";
    auto st = zd::vcs::WorkspaceManager::parseJjStatus(jjSt);
    check(st.size() == 3 && st[2].conflicted, "parses jj status and marks conflicts");
}

void testLiveGitWorktreesAndStatus() {
    const auto tc = zd::lsp::discoverToolchain();
    if (!tc.git.found) {
        std::cout << "[SKIP] git not found" << std::endl;
        return;
    }

    const auto base = makeTempDir("livegit");
    const auto repo = base / "repo";
    const auto wt = base / "agent-wt";
    fs::create_directories(repo);

    auto runGit = [&](const std::string& args) {
#ifdef _WIN32
        const std::string redirect = " >nul 2>&1";
#else
        const std::string redirect = " >/dev/null 2>&1";
#endif
        const std::string cmd = "git -C \"" + repo.string() + "\" " + args + redirect;
        return std::system(cmd.c_str()) == 0;
    };

    check(runGit("init -b main"), "live git init");
    runGit("config user.name \"ZD Test\"");
    runGit("config user.email \"zd@example.com\"");
    writeFile(repo / "hello.cpp", "int main() { return 0; }\n");
    check(runGit("add hello.cpp") && runGit("commit -m \"initial\""), "live git initial commit");

    zd::vcs::WorkspaceManager mgr;
    mgr.setTools("jj", tc.git.path.string(), false, true);
    mgr.setRepositoryRoot(repo);
    check(mgr.repoKind() == zd::vcs::RepoKind::GitOnly, "WorkspaceManager sees live Git repo");

    // Modify file and verify status + HEAD read
    writeFile(repo / "hello.cpp", "int main() { return 42; }\n");
    auto st = mgr.readStatus();
    check(st.size() == 1 && st[0].path == "hello.cpp", "live git status detects modification");

    auto head = mgr.readHeadFile("hello.cpp");
    check(head.ok && head.stdoutText.find("return 0;") != std::string::npos,
          "readHeadFile reads original committed content");

    auto log = mgr.readLog(10);
    check(log.size() == 1 && log[0].summary == "initial", "live git log parsed");

    // Create & remove isolated agent worktree
    auto created = mgr.createWorkspace("agent-task", wt, zd::vcs::WorkspaceRole::Agent);
    check(created.ok && fs::exists(wt / "hello.cpp"), "creates isolated agent git worktree");

    auto workspaces = mgr.listWorkspaces();
    check(workspaces.size() == 2, "listWorkspaces sees primary + agent worktree");
    if (workspaces.size() == 2) {
        check(workspaces[1].role == zd::vcs::WorkspaceRole::Agent, "agent worktree tagged Agent");
        auto removed = mgr.removeWorkspace(workspaces[1]);
        check(removed.ok, "removes isolated agent worktree cleanly");
    }

    std::error_code ec;
    fs::remove_all(base, ec);
}

void testLineDiff() {
    const std::string before = "a\nb\nc\nd\n";
    const std::string after = "a\nb\nC_MOD\nd\ne\n";
    auto hunks = zd::diff::DiffEngine::computeLineDiff(before, after, 1);
    check(!hunks.empty(), "line diff produces hunk");
    if (!hunks.empty()) {
        bool sawRemoved = false, sawAdded = false;
        for (const auto& l : hunks[0].lines) {
            if (l.kind == zd::diff::DiffLineKind::Removed && l.text == "c") sawRemoved = true;
            if (l.kind == zd::diff::DiffLineKind::Added && l.text == "C_MOD") sawAdded = true;
        }
        check(sawRemoved && sawAdded, "line diff captures removed and added lines");
    }
    check(zd::diff::DiffEngine::computeLineDiff(before, before).empty(),
          "identical files produce zero hunks");
}

void testConflictParsingAndAtomicResolve() {
    const std::string conflicted =
        "int header = 1;\n"
        "<<<<<<< HEAD\n"
        "int val = 10;\n"
        "||||||| base\n"
        "int val = 0;\n"
        "=======\n"
        "int val = 20;\n"
        ">>>>>>> feature\n"
        "int footer = 2;\n";

    auto blocks = zd::diff::DiffEngine::parseConflicts(conflicted);
    check(blocks.size() == 1 && blocks[0].hasBase, "parses diff3 conflict block with base");

    auto resOurs = zd::diff::DiffEngine::resolveConflict(conflicted, 0, zd::diff::ConflictResolution::Ours);
    check(resOurs && resOurs->find("int val = 10;") != std::string::npos &&
          resOurs->find("<<<<<<<") == std::string::npos,
          "resolves conflict to Ours");

    auto resBase = zd::diff::DiffEngine::resolveConflict(conflicted, 0, zd::diff::ConflictResolution::Base);
    check(resBase && resBase->find("int val = 0;") != std::string::npos,
          "resolves conflict to Base");

    const auto dir = makeTempDir("conflict");
    const auto file = dir / "merge.cpp";
    writeFile(file, conflicted);
    zd::preservation::PreservationService pres(dir / ".history");

    auto saved = zd::diff::DiffEngine::resolveConflictAtomic(
        file, 0, zd::diff::ConflictResolution::Theirs, pres);
    check(saved.ok && saved.backupSnapshot.has_value(),
          "resolveConflictAtomic writes file and creates shadow backup");
    {
        std::ifstream in(file, std::ios::binary);
        std::string out((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        check(out.find("int val = 20;") != std::string::npos, "resolved file contains Theirs");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

void testDiffmanticJsonParser() {
    const std::string sample = R"({
      "changes": [
        {"kind": "moved", "symbol": "computeHash", "node_type": "function_definition", "old_line": 12, "new_line": 48},
        {"kind": "renamed", "symbol": "oldName -> newName", "node_type": "identifier", "old_line": 5, "new_line": 5}
      ]
    })";
    auto entries = zd::diff::DiffEngine::parseDiffmanticJson(sample);
    check(entries.size() == 2, "parses two diffmantic AST entries");
    if (entries.size() == 2) {
        check(entries[0].kind == zd::diff::AstChangeKind::Moved && entries[0].symbol == "computeHash",
              "moved function AST entry parsed");
        check(entries[1].kind == zd::diff::AstChangeKind::Renamed, "renamed AST entry parsed");
    }
    check(zd::diff::DiffEngine::parseDiffmanticJson("{invalid").empty(),
          "malformed diffmantic JSON ignored safely");
}

void testSplitInlineAndUnifiedDiffParser() {
    using namespace zd::diff;
    std::vector<InlineSpan> ls, rs;
    DiffEngine::computeIntraLineHighlights("int count = 10;", "int count = 42;", ls, rs);
    check(ls.size() == 1 && rs.size() == 1 && ls[0].start == 12 && ls[0].length == 2 &&
              rs[0].start == 12 && rs[0].length == 2,
          "intra-line highlights pinpoint changed token exactly");

    const std::string before = "line1\nint count = 10;\nline3\n";
    const std::string after  = "line1\nint count = 42;\nline3\nline4\n";
    const auto hunks = DiffEngine::computeLineDiff(before, after, 3);
    const auto stats = DiffEngine::computeStats(hunks);
    check(stats.added == 2 && stats.removed == 1 && stats.hunks == 1, "diff stats count added/removed/hunks");

    const auto split = DiffEngine::computeSplitRows(hunks);
    bool foundHdr = false, foundPairedHighlight = false;
    for (const auto& r : split) {
        if (r.isHunkHeader) foundHdr = true;
        if (r.hasLeft && r.hasRight && !r.leftHighlights.empty() && !r.rightHighlights.empty()) {
            foundPairedHighlight = true;
        }
    }
    check(foundHdr && foundPairedHighlight, "split rows contain hunk header and paired intra-line highlights");

    const std::string patch =
        "diff --git a/src/a.cpp b/src/a.cpp\n"
        "--- a/src/a.cpp\n"
        "+++ b/src/a.cpp\n"
        "@@ -1,2 +1,2 @@\n"
        "-int x = 1;\n"
        "+int x = 2;\n"
        " return x;\n"
        "diff --git a/src/b.hpp b/src/b.hpp\n"
        "new file mode 100644\n"
        "--- /dev/null\n"
        "+++ b/src/b.hpp\n"
        "@@ -0,0 +1,2 @@\n"
        "+#pragma once\n"
        "+int helper();\n";
    const auto docs = DiffEngine::parseUnifiedDiffText(patch);
    check(docs.size() == 2, "unified diff parser extracts multiple files");
    if (docs.size() == 2) {
        check(docs[0].relativePath == "src/a.cpp" && docs[0].statusBadge == "M" &&
                  docs[0].stats.added == 1 && docs[0].stats.removed == 1,
              "modified file parsed accurately");
        check(docs[1].relativePath == "src/b.hpp" && docs[1].statusBadge == "A" &&
                  docs[1].stats.added == 2 && docs[1].stats.removed == 0,
              "created file parsed accurately");
    }
}

} // namespace

int main() {
    std::cout << "-> testRepoKindDetection" << std::endl; testRepoKindDetection();
    std::cout << "-> testJjParsers" << std::endl; testJjParsers();
    std::cout << "-> testLiveGitWorktreesAndStatus" << std::endl; testLiveGitWorktreesAndStatus();
    std::cout << "-> testLineDiff" << std::endl; testLineDiff();
    std::cout << "-> testConflictParsingAndAtomicResolve" << std::endl; testConflictParsingAndAtomicResolve();
    std::cout << "-> testDiffmanticJsonParser" << std::endl; testDiffmanticJsonParser();
    std::cout << "-> testSplitInlineAndUnifiedDiffParser" << std::endl; testSplitInlineAndUnifiedDiffParser();

    if (gFailures > 0) {
        std::cerr << "\nPhase 2 tests failed: " << gFailures << std::endl;
        return 1;
    }
    std::cout << "\nAll Phase 2 tests passed." << std::endl;
    return 0;
}
