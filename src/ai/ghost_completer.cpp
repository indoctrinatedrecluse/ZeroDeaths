// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/ghost_completer.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace zd::ai {

namespace {

bool isIdentChar(unsigned char c) {
    return std::isalnum(c) != 0 || c == '_';
}

bool isIdentStart(unsigned char c) {
    return std::isalpha(c) != 0 || c == '_';
}

std::string trimCopy(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    std::size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

} // namespace

std::string GhostCompleter::extractIdentifierAtCaret(const std::string& lineText, int col) {
    if (lineText.empty()) return {};
    int idx = std::clamp(col, 0, static_cast<int>(lineText.size()));
    if (idx == static_cast<int>(lineText.size()) || !isIdentChar(static_cast<unsigned char>(lineText[idx]))) {
        if (idx > 0 && isIdentChar(static_cast<unsigned char>(lineText[idx - 1]))) {
            --idx;
        } else {
            return {};
        }
    }
    int start = idx;
    while (start > 0 && isIdentChar(static_cast<unsigned char>(lineText[start - 1]))) --start;
    int end = idx + 1;
    while (end < static_cast<int>(lineText.size()) && isIdentChar(static_cast<unsigned char>(lineText[end]))) ++end;
    std::string ident = lineText.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start));
    if (!isValidIdentifier(ident)) return {};
    return ident;
}

void GhostCompleter::sliceContextWindow(const std::string& fullText,
                                        int row0,
                                        int col0,
                                        std::string& outPrefix,
                                        std::string& outSuffix,
                                        std::size_t maxPrefixChars,
                                        std::size_t maxSuffixChars) {
    std::size_t pos = 0;
    int curRow = 0;
    while (curRow < row0 && pos < fullText.size()) {
        const std::size_t nl = fullText.find('\n', pos);
        if (nl == std::string::npos) {
            pos = fullText.size();
            break;
        }
        pos = nl + 1;
        ++curRow;
    }
    const std::size_t lineEnd = fullText.find('\n', pos);
    const std::size_t maxLinePos = (lineEnd == std::string::npos) ? fullText.size() : lineEnd;
    const std::size_t caretOffset = std::min(maxLinePos, pos + static_cast<std::size_t>(std::max(0, col0)));

    if (caretOffset > maxPrefixChars) {
        outPrefix = fullText.substr(caretOffset - maxPrefixChars, maxPrefixChars);
    } else {
        outPrefix = fullText.substr(0, caretOffset);
    }
    outSuffix = fullText.substr(caretOffset, std::min(maxSuffixChars, fullText.size() - caretOffset));
}

std::string GhostCompleter::buildCompletionPrompt(const std::string& filePath,
                                                  const std::string& languageId,
                                                  const std::string& prefix,
                                                  const std::string& suffix) {
    std::ostringstream oss;
    oss << "Continue the code strictly at <CURSOR>. Output ONLY the raw continuation text with no markdown fences, "
           "no explanations, and no repeated prefix.\n"
        << "File: " << filePath << "\n"
        << "Language: " << (languageId.empty() ? "cpp" : languageId) << "\n"
        << "PREFIX:\n" << prefix << "<CURSOR>\n"
        << "SUFFIX:\n" << suffix << "\n";
    return oss.str();
}

std::string GhostCompleter::sanitizeCompletionText(const std::string& raw,
                                                   const std::string& linePrefixBeforeCaret,
                                                   int maxLines) {
    std::string s = raw;
    // Strip CRLF -> LF
    std::string lf;
    lf.reserve(s.size());
    for (char c : s) {
        if (c != '\r') lf.push_back(c);
    }
    s = trimCopy(lf);

    // Unwrap markdown code fence if model emitted one
    if (s.rfind("```", 0) == 0) {
        const std::size_t nl = s.find('\n');
        if (nl != std::string::npos) {
            s = s.substr(nl + 1);
            const std::size_t close = s.rfind("```");
            if (close != std::string::npos) s = s.substr(0, close);
        }
    }
    // Strip leading newline left after fence removal
    while (!s.empty() && s.front() == '\n') s.erase(s.begin());

    // Remove echoed line prefix if the model repeated the start of the current line
    if (!linePrefixBeforeCaret.empty()) {
        std::string trimmedPfx = linePrefixBeforeCaret;
        while (!trimmedPfx.empty() && (trimmedPfx.front() == ' ' || trimmedPfx.front() == '\t')) {
            trimmedPfx.erase(trimmedPfx.begin());
        }
        if (!trimmedPfx.empty() && s.rfind(trimmedPfx, 0) == 0) {
            s = s.substr(trimmedPfx.size());
        }
    }

    // Limit number of lines so ghost overlay stays crisp and non-intrusive
    if (maxLines > 0) {
        int lines = 1;
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\n') {
                if (lines >= maxLines) {
                    s.resize(i);
                    break;
                }
                ++lines;
            }
        }
    }
    // Trim trailing whitespace only (preserve leading space if continuation needs it)
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n')) s.pop_back();
    return s;
}

bool GhostCompleter::isValidIdentifier(const std::string& name) {
    if (name.empty() || !isIdentStart(static_cast<unsigned char>(name[0]))) return false;
    for (std::size_t i = 1; i < name.size(); ++i) {
        if (!isIdentChar(static_cast<unsigned char>(name[i]))) return false;
    }
    return true;
}

std::size_t GhostCompleter::replaceIdentifierWholeWord(const std::string& text,
                                                       const std::string& oldName,
                                                       const std::string& newName,
                                                       std::string& outText) {
    outText.clear();
    if (!isValidIdentifier(oldName) || oldName == newName) {
        outText = text;
        return 0;
    }
    std::size_t count = 0;
    std::size_t pos = 0;
    outText.reserve(text.size());
    while (pos < text.size()) {
        const std::size_t hit = text.find(oldName, pos);
        if (hit == std::string::npos) {
            outText.append(text, pos, text.size() - pos);
            break;
        }
        const bool leftOk = (hit == 0) || !isIdentChar(static_cast<unsigned char>(text[hit - 1]));
        const std::size_t after = hit + oldName.size();
        const bool rightOk = (after >= text.size()) || !isIdentChar(static_cast<unsigned char>(text[after]));
        if (leftOk && rightOk) {
            outText.append(text, pos, hit - pos);
            outText.append(newName);
            pos = after;
            ++count;
        } else {
            outText.append(text, pos, hit - pos + 1);
            pos = hit + 1;
        }
    }
    return count;
}

} // namespace zd::ai
