// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "core/ide_state.hpp"
#include "docs/doc_preview.hpp"

#include <cstdlib>
#include <iostream>

namespace {

int gFailures = 0;

#define EXPECT_TRUE(cond, msg)                                        \
    do {                                                              \
        if (!(cond)) {                                                \
            std::cerr << "[FAIL] " << msg << " (" << #cond << ")\n"; \
            ++gFailures;                                              \
        }                                                             \
    } while (0)

void testDetection() {
    using zd::docs::detectDocPreviewKind;
    using zd::docs::DocPreviewKind;
    EXPECT_TRUE(detectDocPreviewKind("README.md") == DocPreviewKind::Markdown, ".md -> Markdown");
    EXPECT_TRUE(detectDocPreviewKind("notes.MARKDOWN") == DocPreviewKind::Markdown, ".MARKDOWN -> Markdown");
    EXPECT_TRUE(detectDocPreviewKind("doc.mdx") == DocPreviewKind::Markdown, ".mdx -> Markdown");
    EXPECT_TRUE(detectDocPreviewKind("wiki.textile") == DocPreviewKind::Textile, ".textile -> Textile");
    EXPECT_TRUE(detectDocPreviewKind("main.cpp") == DocPreviewKind::None, ".cpp -> None");
    EXPECT_TRUE(detectDocPreviewKind("notes.txt") == DocPreviewKind::None, ".txt -> None");
}

void testMarkdown() {
    using namespace zd::docs;
    const std::string md =
        "# Title\n\n"
        "Hello **bold** and `code` with [link](https://example.com).\n\n"
        "- [x] Done task\n"
        "- [ ] Open task\n\n"
        "> Quoted line\n\n"
        "```cpp\nint x = 1;\n```\n\n"
        "| Col A | Col B |\n"
        "| --- | --- |\n"
        "| 1 | 2 |\n";

    const auto blocks = parseMarkdown(md);
    EXPECT_TRUE(blocks.size() == 7, "Expected 7 markdown blocks");
    EXPECT_TRUE(blocks[0].kind == BlockKind::Heading && blocks[0].level == 1, "H1 heading");
    EXPECT_TRUE(blocks[1].kind == BlockKind::Paragraph, "Paragraph");
    bool sawBold = false, sawCode = false, sawLink = false;
    for (const auto& sp : blocks[1].inlines) {
        if (sp.kind == InlineKind::Bold && sp.text == "bold") sawBold = true;
        if (sp.kind == InlineKind::Code && sp.text == "code") sawCode = true;
        if (sp.kind == InlineKind::Link && sp.text == "link" && sp.url == "https://example.com") sawLink = true;
    }
    EXPECT_TRUE(sawBold && sawCode && sawLink, "Markdown inline spans");
    EXPECT_TRUE(blocks[2].kind == BlockKind::BulletItem && blocks[2].isTask && blocks[2].checked, "Checked task");
    EXPECT_TRUE(blocks[3].kind == BlockKind::BulletItem && blocks[3].isTask && !blocks[3].checked, "Unchecked task");
    EXPECT_TRUE(blocks[4].kind == BlockKind::Quote, "Blockquote");
    EXPECT_TRUE(blocks[5].kind == BlockKind::CodeBlock && blocks[5].language == "cpp", "Fenced code block");
    EXPECT_TRUE(blocks[6].kind == BlockKind::Table && blocks[6].firstRowIsHeader && blocks[6].tableRows.size() == 2,
                "Markdown table");
}

void testTextile() {
    using namespace zd::docs;
    const std::string tx =
        "h2. Redmine Spec\n\n"
        "See *important* _note_ with @var@ and \"Docs\":https://redmine.org.\n\n"
        "bq. Block quote\n\n"
        "bc. printf(\"hi\");\n\n"
        "|_. Name |_. Value |\n"
        "| foo | bar |\n\n"
        "* Item 1\n"
        "** Sub item\n";

    const auto blocks = parseTextile(tx);
    EXPECT_TRUE(blocks.size() >= 7, "Expected >= 7 textile blocks");
    EXPECT_TRUE(blocks[0].kind == BlockKind::Heading && blocks[0].level == 2, "Textile h2");
    bool sawBold = false, sawItalic = false, sawCode = false, sawLink = false;
    for (const auto& sp : blocks[1].inlines) {
        if (sp.kind == InlineKind::Bold && sp.text == "important") sawBold = true;
        if (sp.kind == InlineKind::Italic && sp.text == "note") sawItalic = true;
        if (sp.kind == InlineKind::Code && sp.text == "var") sawCode = true;
        if (sp.kind == InlineKind::Link && sp.text == "Docs" && sp.url == "https://redmine.org") sawLink = true;
    }
    EXPECT_TRUE(sawBold && sawItalic && sawCode && sawLink, "Textile inline spans");
    EXPECT_TRUE(blocks[2].kind == BlockKind::Quote, "Textile bq");
    EXPECT_TRUE(blocks[3].kind == BlockKind::CodeBlock, "Textile bc");
    EXPECT_TRUE(blocks[4].kind == BlockKind::Table && blocks[4].firstRowIsHeader && blocks[4].tableRows.size() == 2,
                "Textile table");
    EXPECT_TRUE(blocks[5].kind == BlockKind::BulletItem && blocks[5].level == 0, "Textile bullet depth 0");
    EXPECT_TRUE(blocks[6].kind == BlockKind::BulletItem && blocks[6].level == 1, "Textile bullet depth 1");
}

} // namespace

void testWorkspaceRestoreState() {
    using zd::core::IdeWorkspaceState;
    IdeWorkspaceState st;
    st.lastActiveFile = "src/main.cpp";
    st.lastCaretRow = 42;
    st.lastCaretCol = 7;
    st.openFiles = {"src/main.cpp", "README.md"};
    st.livePreviewOpen = true;
    st.livePreviewFile = "README.md";

    const std::string json = IdeWorkspaceState::toJson(st);
    IdeWorkspaceState out;
    EXPECT_TRUE(IdeWorkspaceState::fromJson(json, out), "IdeWorkspaceState round-trip parse");
    EXPECT_TRUE(out.lastActiveFile == "src/main.cpp", "lastActiveFile restored");
    EXPECT_TRUE(out.lastCaretRow == 42 && out.lastCaretCol == 7, "caret restored");
    EXPECT_TRUE(out.openFiles.size() == 2 && out.openFiles[1] == "README.md", "openFiles restored");
    EXPECT_TRUE(out.livePreviewOpen && out.livePreviewFile == "README.md", "livePreview restored");
}

int main() {
    testDetection();
    testMarkdown();
    testTextile();
    testWorkspaceRestoreState();
    if (gFailures != 0) {
        std::cerr << "FAILED with " << gFailures << " error(s).\n";
        return EXIT_FAILURE;
    }
    std::cout << "doc_preview_tests: ALL PASSED\n";
    return EXIT_SUCCESS;
}
