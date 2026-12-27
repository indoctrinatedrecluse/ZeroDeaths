// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "util/num_parse.hpp"
#include "docs/doc_preview.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace zd::docs {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string trim(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string rstripCr(std::string line) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return line;
}

std::vector<std::string> splitLines(const std::string& src) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= src.size()) {
        const auto pos = src.find('\n', start);
        if (pos == std::string::npos) {
            lines.push_back(rstripCr(src.substr(start)));
            break;
        }
        lines.push_back(rstripCr(src.substr(start, pos - start)));
        start = pos + 1;
    }
    return lines;
}

bool isAllChar(const std::string& s, char ch) {
    if (s.empty()) return false;
    for (char c : s) {
        if (c != ch && c != ' ') return false;
    }
    return s.find(ch) != std::string::npos;
}

std::vector<InlineSpan> parseMarkdownInlines(const std::string& s) {
    std::vector<InlineSpan> out;
    std::string buf;
    auto flushText = [&]() {
        if (!buf.empty()) {
            out.push_back({InlineKind::Text, std::move(buf), {}});
            buf.clear();
        }
    };

    std::size_t i = 0;
    while (i < s.size()) {
        // Inline code `...`
        if (s[i] == '`') {
            const auto end = s.find('`', i + 1);
            if (end != std::string::npos) {
                flushText();
                out.push_back({InlineKind::Code, s.substr(i + 1, end - i - 1), {}});
                i = end + 1;
                continue;
            }
        }
        // Link [label](url)
        if (s[i] == '[') {
            const auto rb = s.find(']', i + 1);
            if (rb != std::string::npos && rb + 1 < s.size() && s[rb + 1] == '(') {
                const auto rp = s.find(')', rb + 2);
                if (rp != std::string::npos) {
                    flushText();
                    out.push_back({InlineKind::Link,
                                   s.substr(i + 1, rb - i - 1),
                                   s.substr(rb + 2, rp - rb - 2)});
                    i = rp + 1;
                    continue;
                }
            }
        }
        // Bold **...** or __...__
        if (i + 1 < s.size() && ((s[i] == '*' && s[i + 1] == '*') || (s[i] == '_' && s[i + 1] == '_'))) {
            const std::string delim = s.substr(i, 2);
            const auto end = s.find(delim, i + 2);
            if (end != std::string::npos && end > i + 2) {
                flushText();
                out.push_back({InlineKind::Bold, s.substr(i + 2, end - i - 2), {}});
                i = end + 2;
                continue;
            }
        }
        // Strikethrough ~~...~~
        if (i + 1 < s.size() && s[i] == '~' && s[i + 1] == '~') {
            const auto end = s.find("~~", i + 2);
            if (end != std::string::npos && end > i + 2) {
                flushText();
                out.push_back({InlineKind::Strike, s.substr(i + 2, end - i - 2), {}});
                i = end + 2;
                continue;
            }
        }
        // Italic *...* or _..._
        if (s[i] == '*' || s[i] == '_') {
            const char ch = s[i];
            const auto end = s.find(ch, i + 1);
            if (end != std::string::npos && end > i + 1 && s[i + 1] != ' ' && s[end - 1] != ' ') {
                flushText();
                out.push_back({InlineKind::Italic, s.substr(i + 1, end - i - 1), {}});
                i = end + 1;
                continue;
            }
        }
        buf.push_back(s[i]);
        ++i;
    }
    flushText();
    return out;
}

std::vector<InlineSpan> parseTextileInlines(const std::string& s) {
    std::vector<InlineSpan> out;
    std::string buf;
    auto flushText = [&]() {
        if (!buf.empty()) {
            out.push_back({InlineKind::Text, std::move(buf), {}});
            buf.clear();
        }
    };

    std::size_t i = 0;
    while (i < s.size()) {
        // Redmine link: "label":url
        if (s[i] == '"') {
            const auto endQ = s.find("\":", i + 1);
            if (endQ != std::string::npos && endQ > i + 1) {
                std::size_t u = endQ + 2;
                while (u < s.size() && !std::isspace(static_cast<unsigned char>(s[u])) &&
                       s[u] != ',' && s[u] != ')' && s[u] != '|') {
                    ++u;
                }
                while (u > endQ + 2 && (s[u - 1] == '.' || s[u - 1] == ';' || s[u - 1] == ':' ||
                                        s[u - 1] == '!' || s[u - 1] == '?')) {
                    --u;
                }
                if (u > endQ + 2) {
                    flushText();
                    out.push_back({InlineKind::Link,
                                   s.substr(i + 1, endQ - i - 1),
                                   s.substr(endQ + 2, u - (endQ + 2))});
                    i = u;
                    continue;
                }
            }
        }
        // Inline code @...@
        if (s[i] == '@') {
            const auto end = s.find('@', i + 1);
            if (end != std::string::npos && end > i + 1) {
                flushText();
                out.push_back({InlineKind::Code, s.substr(i + 1, end - i - 1), {}});
                i = end + 1;
                continue;
            }
        }
        // Bold *...*
        if (s[i] == '*' && i + 1 < s.size() && s[i + 1] != ' ') {
            const auto end = s.find('*', i + 1);
            if (end != std::string::npos && end > i + 1 && s[end - 1] != ' ') {
                flushText();
                out.push_back({InlineKind::Bold, s.substr(i + 1, end - i - 1), {}});
                i = end + 1;
                continue;
            }
        }
        // Italic _..._
        if (s[i] == '_' && i + 1 < s.size() && s[i + 1] != ' ') {
            const auto end = s.find('_', i + 1);
            if (end != std::string::npos && end > i + 1 && s[end - 1] != ' ') {
                flushText();
                out.push_back({InlineKind::Italic, s.substr(i + 1, end - i - 1), {}});
                i = end + 1;
                continue;
            }
        }
        // Inserted +...+
        if (s[i] == '+' && i + 1 < s.size() && s[i + 1] != ' ') {
            const auto end = s.find('+', i + 1);
            if (end != std::string::npos && end > i + 1 && s[end - 1] != ' ') {
                flushText();
                out.push_back({InlineKind::Inserted, s.substr(i + 1, end - i - 1), {}});
                i = end + 1;
                continue;
            }
        }
        // Deleted/strikethrough -...- (require boundary so hyphenated words stay intact)
        if (s[i] == '-' && (i == 0 || std::isspace(static_cast<unsigned char>(s[i - 1]))) &&
            i + 1 < s.size() && s[i + 1] != ' ' && s[i + 1] != '-') {
            const auto end = s.find('-', i + 1);
            if (end != std::string::npos && end > i + 1 && s[end - 1] != ' ') {
                flushText();
                out.push_back({InlineKind::Strike, s.substr(i + 1, end - i - 1), {}});
                i = end + 1;
                continue;
            }
        }
        buf.push_back(s[i]);
        ++i;
    }
    flushText();
    return out;
}

std::vector<std::string> splitTableCells(const std::string& line) {
    std::string t = trim(line);
    if (!t.empty() && t.front() == '|') t.erase(t.begin());
    if (!t.empty() && t.back() == '|') t.pop_back();
    std::vector<std::string> cells;
    std::size_t start = 0;
    while (start <= t.size()) {
        const auto pos = t.find('|', start);
        if (pos == std::string::npos) {
            cells.push_back(trim(t.substr(start)));
            break;
        }
        cells.push_back(trim(t.substr(start, pos - start)));
        start = pos + 1;
    }
    return cells;
}

bool isMdTableSeparator(const std::string& line) {
    const auto cells = splitTableCells(line);
    if (cells.empty()) return false;
    for (const auto& c : cells) {
        if (c.empty()) return false;
        bool hasDash = false;
        for (char ch : c) {
            if (ch == '-') hasDash = true;
            else if (ch != ':' && ch != ' ') return false;
        }
        if (!hasDash) return false;
    }
    return true;
}

} // namespace

DocPreviewKind detectDocPreviewKind(const std::filesystem::path& path) {
    const std::string ext = toLower(path.extension().string());
    if (ext == ".md" || ext == ".markdown" || ext == ".mdx") return DocPreviewKind::Markdown;
    if (ext == ".textile") return DocPreviewKind::Textile;
    return DocPreviewKind::None;
}

const char* docPreviewKindLabel(DocPreviewKind kind) {
    switch (kind) {
    case DocPreviewKind::Markdown: return "MARKDOWN";
    case DocPreviewKind::Textile:  return "REDMINE TEXTILE";
    case DocPreviewKind::None:     return "";
    }
    return "";
}

std::vector<PreviewBlock> parseMarkdown(const std::string& src) {
    std::vector<PreviewBlock> blocks;
    const auto lines = splitLines(src);
    std::size_t i = 0;
    while (i < lines.size()) {
        const std::string& raw = lines[i];
        const std::string t = trim(raw);

        if (t.empty()) {
            ++i;
            continue;
        }

        // Fenced code block ```lang
        if (t.rfind("```", 0) == 0 || t.rfind("~~~", 0) == 0) {
            const std::string fence = t.substr(0, 3);
            PreviewBlock blk;
            blk.kind = BlockKind::CodeBlock;
            blk.language = trim(t.substr(3));
            ++i;
            std::string body;
            while (i < lines.size() && trim(lines[i]).rfind(fence, 0) != 0) {
                if (!body.empty()) body.push_back('\n');
                body += lines[i];
                ++i;
            }
            if (i < lines.size()) ++i; // consume closing fence
            blk.rawText = std::move(body);
            blocks.push_back(std::move(blk));
            continue;
        }

        // ATX Heading # .. ######
        if (t.front() == '#') {
            int lvl = 0;
            while (lvl < 6 && static_cast<std::size_t>(lvl) < t.size() && t[lvl] == '#') ++lvl;
            if (static_cast<std::size_t>(lvl) < t.size() && t[lvl] == ' ') {
                PreviewBlock blk;
                blk.kind = BlockKind::Heading;
                blk.level = lvl;
                blk.inlines = parseMarkdownInlines(trim(t.substr(lvl + 1)));
                blocks.push_back(std::move(blk));
                ++i;
                continue;
            }
        }

        // Horizontal rule
        if ((t.size() >= 3) && (isAllChar(t, '-') || isAllChar(t, '*') || isAllChar(t, '_'))) {
            PreviewBlock blk;
            blk.kind = BlockKind::Rule;
            blocks.push_back(std::move(blk));
            ++i;
            continue;
        }

        // Blockquote >
        if (t.front() == '>') {
            std::string qtext;
            while (i < lines.size() && !trim(lines[i]).empty() && trim(lines[i]).front() == '>') {
                std::string qt = trim(lines[i]).substr(1);
                if (!qt.empty() && qt.front() == ' ') qt.erase(qt.begin());
                if (!qtext.empty()) qtext.push_back('\n');
                qtext += qt;
                ++i;
            }
            PreviewBlock blk;
            blk.kind = BlockKind::Quote;
            blk.inlines = parseMarkdownInlines(qtext);
            blocks.push_back(std::move(blk));
            continue;
        }

        // Markdown table
        if (t.find('|') != std::string::npos && i + 1 < lines.size() && isMdTableSeparator(lines[i + 1])) {
            PreviewBlock blk;
            blk.kind = BlockKind::Table;
            blk.firstRowIsHeader = true;
            std::vector<std::vector<InlineSpan>> headerRow;
            for (const auto& cell : splitTableCells(raw)) {
                headerRow.push_back(parseMarkdownInlines(cell));
            }
            blk.tableRows.push_back(std::move(headerRow));
            i += 2;
            while (i < lines.size() && trim(lines[i]).find('|') != std::string::npos && !trim(lines[i]).empty()) {
                std::vector<std::vector<InlineSpan>> row;
                for (const auto& cell : splitTableCells(lines[i])) {
                    row.push_back(parseMarkdownInlines(cell));
                }
                blk.tableRows.push_back(std::move(row));
                ++i;
            }
            blocks.push_back(std::move(blk));
            continue;
        }

        // Bullet / task list item
        std::size_t indent = 0;
        while (indent < raw.size() && (raw[indent] == ' ' || raw[indent] == '\t')) ++indent;
        const std::string afterIndent = raw.substr(indent);
        if (afterIndent.size() >= 2 &&
            (afterIndent[0] == '-' || afterIndent[0] == '*' || afterIndent[0] == '+') &&
            afterIndent[1] == ' ') {
            PreviewBlock blk;
            blk.kind = BlockKind::BulletItem;
            blk.level = static_cast<int>(indent / 2);
            std::string body = trim(afterIndent.substr(2));
            if (body.size() >= 3 && body[0] == '[' && body[2] == ']' &&
                (body[1] == ' ' || body[1] == 'x' || body[1] == 'X')) {
                blk.isTask = true;
                blk.checked = (body[1] == 'x' || body[1] == 'X');
                body = trim(body.substr(3));
            }
            blk.inlines = parseMarkdownInlines(body);
            blocks.push_back(std::move(blk));
            ++i;
            continue;
        }

        // Numbered list item `1. text`
        std::size_t d = 0;
        while (d < afterIndent.size() && std::isdigit(static_cast<unsigned char>(afterIndent[d]))) ++d;
        if (d > 0 && d + 1 < afterIndent.size() && afterIndent[d] == '.' && afterIndent[d + 1] == ' ') {
            PreviewBlock blk;
            blk.kind = BlockKind::NumberedItem;
            blk.level = static_cast<int>(indent / 2);
            blk.number = zd::util::parseIntOr(afterIndent.substr(0, d), 0);
            blk.inlines = parseMarkdownInlines(trim(afterIndent.substr(d + 2)));
            blocks.push_back(std::move(blk));
            ++i;
            continue;
        }

        // Paragraph (merge consecutive plain lines)
        std::string para = t;
        ++i;
        while (i < lines.size()) {
            const std::string nt = trim(lines[i]);
            if (nt.empty() || nt.front() == '#' || nt.front() == '>' ||
                nt.rfind("```", 0) == 0 || nt.rfind("~~~", 0) == 0 ||
                (nt.size() >= 2 && (nt[0] == '-' || nt[0] == '*') && nt[1] == ' ')) {
                break;
            }
            para.push_back(' ');
            para += nt;
            ++i;
        }
        PreviewBlock blk;
        blk.kind = BlockKind::Paragraph;
        blk.inlines = parseMarkdownInlines(para);
        blocks.push_back(std::move(blk));
    }
    return blocks;
}

std::vector<PreviewBlock> parseTextile(const std::string& src) {
    std::vector<PreviewBlock> blocks;
    const auto lines = splitLines(src);
    std::size_t i = 0;
    while (i < lines.size()) {
        const std::string t = trim(lines[i]);
        if (t.empty()) {
            ++i;
            continue;
        }

        // <pre>...</pre> or <pre><code class="lang">...</code></pre>
        if (t.rfind("<pre", 0) == 0) {
            PreviewBlock blk;
            blk.kind = BlockKind::CodeBlock;
            std::string lineRest = t;
            const auto gt = lineRest.find('>');
            if (gt != std::string::npos) lineRest = lineRest.substr(gt + 1);
            std::string body;
            auto consumeLine = [&](std::string l) {
                if (auto c = l.find("</pre>"); c != std::string::npos) {
                    l = l.substr(0, c);
                    if (!l.empty()) {
                        if (!body.empty()) body.push_back('\n');
                        body += l;
                    }
                    return true;
                }
                if (!body.empty()) body.push_back('\n');
                body += l;
                return false;
            };
            bool closed = consumeLine(lineRest);
            ++i;
            while (!closed && i < lines.size()) {
                closed = consumeLine(lines[i]);
                ++i;
            }
            blk.rawText = std::move(body);
            blocks.push_back(std::move(blk));
            continue;
        }

        // bc. or bc.. code block
        if (t.rfind("bc.", 0) == 0) {
            const bool extended = (t.rfind("bc..", 0) == 0);
            PreviewBlock blk;
            blk.kind = BlockKind::CodeBlock;
            std::string body = trim(t.substr(extended ? 4 : 3));
            ++i;
            while (i < lines.size()) {
                const std::string nt = trim(lines[i]);
                if (!extended && nt.empty()) break;
                if (extended && (nt.rfind("p.", 0) == 0 || (nt.size() >= 3 && nt[0] == 'h' &&
                    nt[1] >= '1' && nt[1] <= '6' && nt[2] == '.'))) {
                    break;
                }
                if (!body.empty()) body.push_back('\n');
                body += lines[i];
                ++i;
            }
            blk.rawText = std::move(body);
            blocks.push_back(std::move(blk));
            continue;
        }

        // Redmine heading h1. .. h6.
        if (t.size() >= 4 && (t[0] == 'h' || t[0] == 'H') &&
            t[1] >= '1' && t[1] <= '6' && t[2] == '.' && t[3] == ' ') {
            PreviewBlock blk;
            blk.kind = BlockKind::Heading;
            blk.level = t[1] - '0';
            blk.inlines = parseTextileInlines(trim(t.substr(4)));
            blocks.push_back(std::move(blk));
            ++i;
            continue;
        }

        // Blockquote bq.
        if (t.rfind("bq. ", 0) == 0) {
            PreviewBlock blk;
            blk.kind = BlockKind::Quote;
            blk.inlines = parseTextileInlines(trim(t.substr(4)));
            blocks.push_back(std::move(blk));
            ++i;
            continue;
        }

        // Horizontal rule ----
        if (t.size() >= 3 && isAllChar(t, '-')) {
            PreviewBlock blk;
            blk.kind = BlockKind::Rule;
            blocks.push_back(std::move(blk));
            ++i;
            continue;
        }

        // Redmine table |_. header | cell |
        if (t.front() == '|' && t.back() == '|') {
            PreviewBlock blk;
            blk.kind = BlockKind::Table;
            bool first = true;
            while (i < lines.size()) {
                const std::string lt = trim(lines[i]);
                if (lt.empty() || lt.front() != '|' || lt.back() != '|') break;
                const auto rawCells = splitTableCells(lt);
                std::vector<std::vector<InlineSpan>> row;
                bool isHdrRow = false;
                for (std::string c : rawCells) {
                    if (c.rfind("_.", 0) == 0) {
                        isHdrRow = true;
                        c = trim(c.substr(2));
                    }
                    row.push_back(parseTextileInlines(c));
                }
                if (first && isHdrRow) blk.firstRowIsHeader = true;
                first = false;
                blk.tableRows.push_back(std::move(row));
                ++i;
            }
            blocks.push_back(std::move(blk));
            continue;
        }

        // Bullet list * / ** / ***
        if (t.front() == '*') {
            int depth = 0;
            while (static_cast<std::size_t>(depth) < t.size() && t[depth] == '*') ++depth;
            if (static_cast<std::size_t>(depth) < t.size() && t[depth] == ' ') {
                PreviewBlock blk;
                blk.kind = BlockKind::BulletItem;
                blk.level = depth - 1;
                blk.inlines = parseTextileInlines(trim(t.substr(depth + 1)));
                blocks.push_back(std::move(blk));
                ++i;
                continue;
            }
        }

        // Numbered list # / ## / ###
        if (t.front() == '#') {
            int depth = 0;
            while (static_cast<std::size_t>(depth) < t.size() && t[depth] == '#') ++depth;
            if (static_cast<std::size_t>(depth) < t.size() && t[depth] == ' ') {
                PreviewBlock blk;
                blk.kind = BlockKind::NumberedItem;
                blk.level = depth - 1;
                blk.number = 0; // renderer maintains running counter per depth
                blk.inlines = parseTextileInlines(trim(t.substr(depth + 1)));
                blocks.push_back(std::move(blk));
                ++i;
                continue;
            }
        }

        // Explicit p. paragraph or plain text
        std::string text = (t.rfind("p. ", 0) == 0) ? trim(t.substr(3)) : t;
        PreviewBlock blk;
        blk.kind = BlockKind::Paragraph;
        blk.inlines = parseTextileInlines(text);
        blocks.push_back(std::move(blk));
        ++i;
    }
    return blocks;
}

std::vector<PreviewBlock> parseDocForPreview(DocPreviewKind kind, const std::string& src) {
    if (kind == DocPreviewKind::Markdown) return parseMarkdown(src);
    if (kind == DocPreviewKind::Textile)  return parseTextile(src);
    return {};
}

} // namespace zd::docs
