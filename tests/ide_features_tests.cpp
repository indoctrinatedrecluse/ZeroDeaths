// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "cpp/cpp_tools.hpp"
#include "preservation/preservation_service.hpp"
#include "process/terminal_screen.hpp"
#include "search/workspace_search.hpp"
#include "vcs/workspace_manager.hpp"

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

void testTerminalScreenAndKeys() {
    using namespace zd::process;
    TerminalScreen scr(40, 10);
    const std::string init = "Primary line\r\n";
    scr.feed(init.data(), init.size());
    check(!scr.isAltScreen(), "starts on primary screen");
    check(scr.rowText(0) == "Primary line", "primary text rendered");

    // Enter alt screen (used by ir edit / nettop / pmon / fm / gitv)
    const std::string alt = "\x1b[?1049h\x1b[2J\x1b[1;1H\x1b[38;2;200;50;65;7m┌─ir─┐\x1b[0m";
    scr.feed(alt.data(), alt.size());
    check(scr.isAltScreen(), "DECSET 1049h activates alt screen");
    auto snap = scr.snapshot();
    check(snap.cells[0].utf8 == "┌" && snap.cells[0].inverse, "UTF-8 box drawing + inverse SGR stored");
    check(snap.cells[1].utf8 == "─", "UTF-8 horizontal bar stored");
    check(scr.rowText(0) == "┌─ir─┐", "alt screen row text matches");

    // Exit alt screen restores primary content
    const std::string exitAlt = "\x1b[?1049l";
    scr.feed(exitAlt.data(), exitAlt.size());
    check(!scr.isAltScreen(), "DECRST 1049l restores primary screen");
    check(scr.rowText(0) == "Primary line", "primary content preserved across alt screen");

    // Key encodings required by ir edit, nettop, pmon, fm, gitv, hexview, watch
    check(TerminalScreen::encodeKeyEvent({TermKey::Char, 'c', true}) == "\x03", "Ctrl+C -> ETX");
    check(TerminalScreen::encodeKeyEvent({TermKey::Char, 's', true}) == "\x13", "Ctrl+S -> DC3");
    check(TerminalScreen::encodeKeyEvent({TermKey::Char, 'q', true}) == "\x11", "Ctrl+Q -> DC1");
    check(TerminalScreen::encodeKeyEvent({TermKey::Char, 'z', true}) == "\x1a", "Ctrl+Z -> SUB");
    check(TerminalScreen::encodeKeyEvent({TermKey::Char, 'y', true}) == "\x19", "Ctrl+Y -> EM");
    check(TerminalScreen::encodeKeyEvent({TermKey::Char, 'f', true}) == "\x06", "Ctrl+F -> ACK");
    check(TerminalScreen::encodeKeyEvent({TermKey::Char, 'g', true}) == "\x07", "Ctrl+G -> BEL");
    check(TerminalScreen::encodeKeyEvent({TermKey::Tab, 0, false, true}) == "\x1b[Z", "Shift+Tab -> ESC[Z");
    check(TerminalScreen::encodeKeyEvent({TermKey::Left, 0, true}) == "\x1b[1;5D", "Ctrl+Left");
    check(TerminalScreen::encodeKeyEvent({TermKey::Right, 0, false, true}) == "\x1b[1;2C", "Shift+Right");
    check(TerminalScreen::encodeKeyEvent({TermKey::Home, 0, true}) == "\x1b[1;5H", "Ctrl+Home");
    check(TerminalScreen::encodeKeyEvent({TermKey::End, 0, true}) == "\x1b[1;5F", "Ctrl+End");
    check(TerminalScreen::encodeKeyEvent({TermKey::PageUp}) == "\x1b[5~", "PageUp");
    check(TerminalScreen::encodeKeyEvent({TermKey::PageDown}) == "\x1b[6~", "PageDown");
    check(TerminalScreen::encodeKeyEvent({TermKey::Delete, 0, true}) == "\x1b[3;5~", "Ctrl+Delete");
    check(TerminalScreen::encodeKeyEvent({TermKey::Backspace, 0, true}) == "\x17", "Ctrl+Backspace");
    check(TerminalScreen::encodeKeyEvent({TermKey::Escape}) == "\x1b", "Escape");
    check(TerminalScreen::encodeKeyEvent({TermKey::F1}) == "\x1bOP", "F1");
    check(TerminalScreen::encodeKeyEvent({TermKey::F10}) == "\x1b[21~", "F10");
    check(TerminalScreen::encodeKeyEvent({TermKey::Up, 0, false, false, false, true}) == "\x1bOA", "DECCKM Up");
}

void testWorkspaceSearchAndMultiline() {
    using namespace zd::search;
    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_search_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    const auto f1 = tmpDir / "demo.cpp";
    {
        std::ofstream out(f1, std::ios::binary);
        out << "int foo() {\n    return foo_bar;\n}\n";
    }
    const auto f2 = tmpDir / "notes.txt";
    {
        std::ofstream out(f2, std::ios::binary);
        out << "foo notes\n";
    }

    SearchOptions opts;
    opts.query = "foo";
    opts.wholeWord = true;
    opts.includeGlobs = "*.cpp";
    auto rep = WorkspaceSearch::search(tmpDir, opts);
    check(rep.files.size() == 1 && rep.totalMatches == 1, "whole-word + glob filter matches only demo.cpp:foo");

    SearchOptions mOpts;
    mOpts.query = "int foo() {\\n    return foo_bar;";
    mOpts.multiline = true;
    zd::preservation::PreservationService pres(tmpDir / ".history");
    auto rsum = WorkspaceSearch::replaceInFileAtomic(f1, mOpts, "int baz() {\\n    return 42;", pres);
    check(rsum.ok && rsum.replacementsMade == 1, "multiline atomic replace succeeds");
    {
        std::ifstream in(f1);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        check(text.find("return 42;") != std::string::npos, "multiline replacement persisted");
    }

    check(WorkspaceSearch::transformIndent("a\nb", 2) == "  a\n  b", "transformIndent");
    check(WorkspaceSearch::transformDedent("  a\n  b", 2) == "a\nb", "transformDedent");
    check(WorkspaceSearch::transformToggleLineComment("a\nb") == "// a\n// b", "transformToggleLineComment add");
    check(WorkspaceSearch::transformToggleLineComment("// a\n// b") == "a\nb", "transformToggleLineComment remove");
    check(WorkspaceSearch::transformSortUniqueLines("b\na\nb") == "a\nb", "transformSortUniqueLines");
    check(WorkspaceSearch::transformWrapLines("x\ny", "[", "]") == "[x]\n[y]", "transformWrapLines");

    std::filesystem::remove_all(tmpDir, ec);
}

void testCppTools() {
    using namespace zd::cpp;
    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_cpp_tools_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir / "include", ec);
    std::filesystem::create_directories(tmpDir / "src", ec);

    zd::preservation::PreservationService pres(tmpDir / ".history");
    std::filesystem::path hpp, cpp;
    check(CppTools::createClassPair(tmpDir / "src", "SkullWidget", "zd::ui", pres, hpp, cpp),
          "createClassPair writes .hpp + .cpp");
    check(std::filesystem::exists(hpp) && std::filesystem::exists(cpp), "pair files exist");

    auto switched = CppTools::switchHeaderSource(cpp, tmpDir);
    check(switched.has_value() && switched->filename() == "SkullWidget.hpp", "switches .cpp -> .hpp");

    const std::string code =
        "#include <vector>\n"
        "#include \"SkullWidget.hpp\"\n"
        "namespace zd {\n"
        "class Engine {\n"
        "  void run() const {\n"
        "  }\n"
        "};\n";
    auto incs = CppTools::parseIncludes(code);
    check(incs.size() == 2 && incs[0].isSystem && !incs[1].isSystem, "parseIncludes classifies system vs local");
    auto syms = CppTools::parseOutline(code);
    check(syms.size() >= 3, "parseOutline extracts namespace, class, and function");

    auto ppArgs = CppTools::buildPreprocessArgs(cpp);
    auto asmArgs = CppTools::buildAssemblyArgs(cpp);
    check(!ppArgs.empty() && !asmArgs.empty(), "preprocess & assembly args generated");

    std::filesystem::remove_all(tmpDir, ec);
}

void testGitStudioParsers() {
    using namespace zd::vcs;
    const std::string st = "M  src/a.cpp\n M src/b.cpp\n?? new.txt\n";
    auto entries = WorkspaceManager::parseGitStatusPorcelain(st);
    check(entries.size() == 3, "parsed 3 git status entries");
    check(entries[0].staged && !entries[1].staged && !entries[2].staged, "staged vs unstaged classified");

    const std::string graph =
        "abc1234\tdef5678 9990001\tAlice\tMerge feature\t2026-12-25\tHEAD -> master\n"
        "def5678\t1112223\tBob\tBase commit\t2026-12-24\t\n";
    auto log = WorkspaceManager::parseGitGraphLog(graph);
    check(log.size() == 2 && log[0].parents.size() == 2 && log[0].refs == "HEAD -> master",
          "parseGitGraphLog extracts parents and refs");

    const std::string br = "*\tmaster\n \tfeature/tui\n \torigin/master\n";
    auto branches = WorkspaceManager::parseGitBranches(br);
    check(branches.size() == 3 && branches[0].isCurrent && branches[2].isRemote,
          "parseGitBranches classifies current and remote branches");
}

} // namespace

int main() {
    testTerminalScreenAndKeys();
    testWorkspaceSearchAndMultiline();
    testCppTools();
    testGitStudioParsers();
    std::cout << "[ide_features_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
