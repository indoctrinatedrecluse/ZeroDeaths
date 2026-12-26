// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace zd::docs {

enum class DocPreviewKind {
    None,
    Markdown,
    Textile,
};

enum class InlineKind {
    Text,
    Bold,
    Italic,
    Strike,
    Inserted,
    Code,
    Link,
};

struct InlineSpan {
    InlineKind kind = InlineKind::Text;
    std::string text;
    std::string url; // populated when kind == Link
};

enum class BlockKind {
    Heading,
    Paragraph,
    CodeBlock,
    Quote,
    BulletItem,
    NumberedItem,
    Table,
    Rule,
};

struct PreviewBlock {
    BlockKind kind = BlockKind::Paragraph;
    int level = 0;         // Heading: 1..6, Lists: nesting depth 0..n
    int number = 0;        // NumberedItem index
    bool isTask = false;   // BulletItem checkbox
    bool checked = false;  // BulletItem checkbox state
    std::string language;  // CodeBlock language tag
    std::string rawText;   // CodeBlock raw content
    std::vector<InlineSpan> inlines;
    std::vector<std::vector<std::vector<InlineSpan>>> tableRows;
    bool firstRowIsHeader = false;
};

/// Returns Markdown for `.md/.markdown/.mdx`, Textile for `.textile`, else None.
DocPreviewKind detectDocPreviewKind(const std::filesystem::path& path);

const char* docPreviewKindLabel(DocPreviewKind kind);

std::vector<PreviewBlock> parseMarkdown(const std::string& src);
std::vector<PreviewBlock> parseTextile(const std::string& src);
std::vector<PreviewBlock> parseDocForPreview(DocPreviewKind kind, const std::string& src);

} // namespace zd::docs
