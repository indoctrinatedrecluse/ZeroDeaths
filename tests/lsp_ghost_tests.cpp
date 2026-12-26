// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/ghost_completer.hpp"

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
    using zd::ai::GhostCompleter;

    // 1. Identifier extraction at caret
    check(GhostCompleter::extractIdentifierAtCaret("int my_counter = 0;", 6) == "my_counter",
          "Extracts identifier in middle of word");
    check(GhostCompleter::extractIdentifierAtCaret("foo->bar()", 8) == "bar",
          "Extracts member identifier");
    check(GhostCompleter::extractIdentifierAtCaret("int value;", 9) == "value",
          "Extracts identifier just before punctuation");
    check(GhostCompleter::extractIdentifierAtCaret("   +   ", 4).empty(),
          "Returns empty on whitespace/operator");
    check(GhostCompleter::extractIdentifierAtCaret("int 123abc = 0;", 5).empty(),
          "Rejects digit-leading token");

    // 2. Context slicing caps
    std::string big(3000, 'a');
    big += "\nint x = 1;\n";
    std::string pfx, sfx;
    GhostCompleter::sliceContextWindow(big, 1, 8, pfx, sfx, 100, 50);
    check(pfx.size() == 100, "Prefix respects maxPrefixChars cap");
    check(sfx.find("1;") != std::string::npos, "Suffix captures text after caret");

    // 3. Prompt & sanitization
    const std::string prompt = GhostCompleter::buildCompletionPrompt("src/main.cpp", "cpp", "std::", "");
    check(prompt.find("<CURSOR>") != std::string::npos, "Prompt contains cursor marker");
    check(GhostCompleter::sanitizeCompletionText("```cpp\nvector<int> v;\nreturn v;\n```", "") ==
              "vector<int> v;\nreturn v;",
          "Sanitizer strips markdown fences");
    check(GhostCompleter::sanitizeCompletionText("std::cout << 42;", "    std::") == "cout << 42;",
          "Sanitizer removes echoed line prefix");
    check(GhostCompleter::sanitizeCompletionText("a;\nb;\nc;\nd;\ne;", "", 3) == "a;\nb;\nc;",
          "Sanitizer caps line count");

    // 4. Whole-word symbol rename
    std::string out;
    const std::size_t hits = GhostCompleter::replaceIdentifierWholeWord(
        "int foo = foo_bar + foo(foo);", "foo", "baz", out);
    check(hits == 3, "Replaces exact whole-word occurrences only");
    check(out == "int baz = foo_bar + baz(baz);", "Preserves foo_bar substring");
    check(GhostCompleter::replaceIdentifierWholeWord("int x = 1;", "bad-name", "y", out) == 0,
          "Rejects invalid identifier");

    std::cout << "lsp_ghost_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
