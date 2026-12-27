// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "search/workspace_search.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>

namespace zd::search {

namespace {

std::vector<std::string> splitList(const std::string& raw) {
    std::vector<std::string> out;
    std::string cur;
    for (char ch : raw) {
        if (ch == ';' || ch == ',') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else if (!std::isspace(static_cast<unsigned char>(ch))) {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool matchSimpleGlob(const std::string& name, const std::string& pattern) {
    std::size_t ni = 0, pi = 0, starIdx = std::string::npos, matchIdx = 0;
    while (ni < name.size()) {
        if (pi < pattern.size() &&
            (pattern[pi] == '?' ||
             std::tolower(static_cast<unsigned char>(pattern[pi])) ==
                 std::tolower(static_cast<unsigned char>(name[ni])))) {
            ++ni;
            ++pi;
        } else if (pi < pattern.size() && pattern[pi] == '*') {
            starIdx = pi++;
            matchIdx = ni;
        } else if (starIdx != std::string::npos) {
            pi = starIdx + 1;
            ni = ++matchIdx;
        } else {
            return false;
        }
    }
    while (pi < pattern.size() && pattern[pi] == '*') ++pi;
    return pi == pattern.size();
}

bool isWordChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

std::string readFileBytes(const std::filesystem::path& p, bool& isBinary) {
    isBinary = false;
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string s = ss.str();
    const std::size_t probe = std::min<std::size_t>(s.size(), 1024);
    for (std::size_t i = 0; i < probe; ++i) {
        if (s[i] == '\0') {
            isBinary = true;
            return {};
        }
    }
    return s;
}

void offsetToLineCol(const std::string& content, std::size_t offset, int& line, int& col) {
    line = 1;
    col = 1;
    const std::size_t lim = std::min(offset, content.size());
    for (std::size_t i = 0; i < lim; ++i) {
        if (content[i] == '\n') {
            ++line;
            col = 1;
        } else {
            ++col;
        }
    }
}

std::string makePreview(const std::string& content, std::size_t offset, std::size_t len) {
    std::size_t lineStart = offset;
    while (lineStart > 0 && content[lineStart - 1] != '\n') --lineStart;
    std::size_t lineEnd = std::min(offset + len, content.size());
    while (lineEnd < content.size() && content[lineEnd] != '\n' && content[lineEnd] != '\r') ++lineEnd;
    std::string prev = content.substr(lineStart, std::min<std::size_t>(lineEnd - lineStart, 180));
    std::replace(prev.begin(), prev.end(), '\n', ' ');
    std::replace(prev.begin(), prev.end(), '\r', ' ');
    return prev;
}

std::string buildRegexPattern(const SearchOptions& opts) {
    std::string pat = opts.useRegex ? opts.query : WorkspaceSearch::unescapeControlSequences(opts.query);
    if (!opts.useRegex) {
        static const std::string kMeta = R"(\.^$|()[]*+?{})";
        std::string escaped;
        escaped.reserve(pat.size() * 2);
        for (char c : pat) {
            if (kMeta.find(c) != std::string::npos) escaped.push_back('\\');
            escaped.push_back(c);
        }
        pat = std::move(escaped);
    }
    if (opts.wholeWord) {
        pat = "\\b(?:" + pat + ")\\b";
    }
    return pat;
}

} // namespace

std::string WorkspaceSearch::unescapeControlSequences(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '\\' && i + 1 < input.size()) {
            const char n = input[i + 1];
            if (n == 'n') { out.push_back('\n'); ++i; continue; }
            if (n == 'r') { out.push_back('\r'); ++i; continue; }
            if (n == 't') { out.push_back('\t'); ++i; continue; }
            if (n == '\\') { out.push_back('\\'); ++i; continue; }
        }
        out.push_back(input[i]);
    }
    return out;
}

SearchFileResult WorkspaceSearch::searchText(const std::string& content,
                                             const std::filesystem::path& filePath,
                                             const std::string& relPath,
                                             const SearchOptions& opts,
                                             std::string* errorOut) {
    SearchFileResult res;
    res.file = filePath;
    res.relativePath = relPath;
    if (opts.query.empty() || content.empty()) return res;

    if (opts.useRegex) {
        try {
            auto flags = std::regex_constants::ECMAScript;
            if (!opts.caseSensitive) flags |= std::regex_constants::icase;
            const std::regex rx(buildRegexPattern(opts), flags);
            auto it = std::sregex_iterator(content.begin(), content.end(), rx);
            auto end = std::sregex_iterator();
            for (; it != end && res.matches.size() < opts.maxTotalMatches; ++it) {
                const auto& m = *it;
                if (m.length() == 0) continue;
                SearchMatch sm;
                sm.byteOffset = static_cast<std::size_t>(m.position());
                sm.length = static_cast<std::size_t>(m.length());
                int ec = 1;
                offsetToLineCol(content, sm.byteOffset, sm.line, sm.column);
                offsetToLineCol(content, sm.byteOffset + sm.length, sm.endLine, ec);
                sm.preview = makePreview(content, sm.byteOffset, sm.length);
                res.matches.push_back(std::move(sm));
            }
        } catch (const std::regex_error& ex) {
            if (errorOut) *errorOut = std::string("Regex error: ") + ex.what();
        }
        return res;
    }

    const std::string needle = opts.multiline ? unescapeControlSequences(opts.query) : opts.query;
    if (needle.empty()) return res;

    auto lowerCopy = [](const std::string& s) {
        std::string l = s;
        std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return l;
    };

    const std::string hay = opts.caseSensitive ? content : lowerCopy(content);
    const std::string ndl = opts.caseSensitive ? needle : lowerCopy(needle);

    std::size_t pos = 0;
    while (pos <= hay.size() && res.matches.size() < opts.maxTotalMatches) {
        const std::size_t found = hay.find(ndl, pos);
        if (found == std::string::npos) break;

        bool ok = true;
        if (opts.wholeWord) {
            if (found > 0 && isWordChar(content[found - 1])) ok = false;
            const std::size_t after = found + ndl.size();
            if (after < content.size() && isWordChar(content[after])) ok = false;
        }
        if (ok) {
            SearchMatch sm;
            sm.byteOffset = found;
            sm.length = needle.size();
            int ec = 1;
            offsetToLineCol(content, sm.byteOffset, sm.line, sm.column);
            offsetToLineCol(content, sm.byteOffset + (sm.length > 0 ? sm.length - 1 : 0), sm.endLine, ec);
            sm.preview = makePreview(content, sm.byteOffset, sm.length);
            res.matches.push_back(std::move(sm));
        }
        pos = found + std::max<std::size_t>(1, needle.size());
    }
    return res;
}

SearchReport WorkspaceSearch::search(const std::filesystem::path& root, const SearchOptions& opts) {
    SearchReport report;
    if (root.empty() || opts.query.empty()) return report;

    const auto includes = splitList(opts.includeGlobs);
    const auto excludes = splitList(opts.excludeDirs);
    std::set<std::string> excludeSet(excludes.begin(), excludes.end());

    std::error_code ec;
    auto it = std::filesystem::recursive_directory_iterator(
        root, std::filesystem::directory_options::skip_permission_denied, ec);
    const auto end = std::filesystem::recursive_directory_iterator();
    for (; it != end && !ec; it.increment(ec)) {
        const auto& entry = *it;
        const std::string fname = entry.path().filename().string();
        if (entry.is_directory(ec)) {
            if (excludeSet.count(fname)) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!entry.is_regular_file(ec)) continue;
        if (entry.file_size(ec) > 4 * 1024 * 1024) continue; // skip huge files > 4 MB

        if (!includes.empty()) {
            bool matched = false;
            for (const auto& g : includes) {
                if (matchSimpleGlob(fname, g)) { matched = true; break; }
            }
            if (!matched) continue;
        }

        bool isBin = false;
        const std::string content = readFileBytes(entry.path(), isBin);
        if (isBin || content.empty()) continue;

        ++report.filesScanned;
        const std::string rel = std::filesystem::relative(entry.path(), root, ec).generic_string();
        std::string err;
        auto fileRes = searchText(content, entry.path(), rel, opts, &err);
        if (!err.empty()) {
            report.error = err;
            return report;
        }
        if (!fileRes.matches.empty()) {
            report.totalMatches += fileRes.matches.size();
            report.files.push_back(std::move(fileRes));
            if (report.totalMatches >= opts.maxTotalMatches) break;
        }
    }
    return report;
}

ReplaceSummary WorkspaceSearch::replaceInFileAtomic(
    const std::filesystem::path& filePath,
    const SearchOptions& opts,
    const std::string& replacement,
    zd::preservation::PreservationService& preservation) {
    ReplaceSummary sum;
    bool isBin = false;
    const std::string content = readFileBytes(filePath, isBin);
    if (isBin) {
        sum.ok = false;
        sum.error = "Binary file skipped";
        return sum;
    }
    const std::string rep = opts.multiline ? unescapeControlSequences(replacement) : replacement;

    std::string updated;
    std::size_t count = 0;

    if (opts.useRegex) {
        try {
            auto flags = std::regex_constants::ECMAScript;
            if (!opts.caseSensitive) flags |= std::regex_constants::icase;
            const std::regex rx(buildRegexPattern(opts), flags);
            std::string err;
            const auto found = searchText(content, filePath, "", opts, &err);
            if (!err.empty()) {
                sum.ok = false;
                sum.error = err;
                return sum;
            }
            count = found.matches.size();
            if (count == 0) return sum;
            std::string literalFmt;
            literalFmt.reserve(rep.size() * 2);
            for (char c : rep) {
                if (c == '$') literalFmt.push_back('$');
                literalFmt.push_back(c);
            }
            updated = std::regex_replace(content, rx, literalFmt);
        } catch (const std::regex_error& ex) {
            sum.ok = false;
            sum.error = std::string("Regex error: ") + ex.what();
            return sum;
        }
    } else {
        auto found = searchText(content, filePath, "", opts);
        count = found.matches.size();
        if (count == 0) return sum;
        updated.reserve(content.size());
        std::size_t cursor = 0;
        for (const auto& m : found.matches) {
            updated.append(content, cursor, m.byteOffset - cursor);
            updated += rep;
            cursor = m.byteOffset + m.length;
        }
        updated.append(content, cursor, content.size() - cursor);
    }

    auto sr = preservation.atomicSave(filePath, updated, "search-replace");
    if (!sr.ok) {
        sum.ok = false;
        sum.error = sr.error;
        return sum;
    }
    sum.filesModified = 1;
    sum.replacementsMade = count;
    return sum;
}

ReplaceSummary WorkspaceSearch::replaceAllAtomic(
    const SearchReport& report,
    const SearchOptions& opts,
    const std::string& replacement,
    zd::preservation::PreservationService& preservation) {
    ReplaceSummary total;
    for (const auto& f : report.files) {
        auto r = replaceInFileAtomic(f.file, opts, replacement, preservation);
        if (!r.ok) {
            total.ok = false;
            total.error = r.error;
            continue;
        }
        total.filesModified += r.filesModified;
        total.replacementsMade += r.replacementsMade;
    }
    return total;
}

std::string WorkspaceSearch::transformIndent(const std::string& text, int spaces) {
    const std::string pad(static_cast<std::size_t>(std::max(1, spaces)), ' ');
    std::istringstream iss(text);
    std::ostringstream oss;
    std::string line;
    bool first = true;
    while (std::getline(iss, line)) {
        if (!first) oss << '\n';
        first = false;
        oss << (line.empty() ? "" : pad) << line;
    }
    return oss.str();
}

std::string WorkspaceSearch::transformDedent(const std::string& text, int spaces) {
    std::istringstream iss(text);
    std::ostringstream oss;
    std::string line;
    bool first = true;
    while (std::getline(iss, line)) {
        if (!first) oss << '\n';
        first = false;
        int removed = 0;
        std::size_t idx = 0;
        while (idx < line.size() && removed < spaces) {
            if (line[idx] == ' ') { ++idx; ++removed; }
            else if (line[idx] == '\t') { ++idx; break; }
            else break;
        }
        oss << line.substr(idx);
    }
    return oss.str();
}

std::string WorkspaceSearch::transformToggleLineComment(const std::string& text, const std::string& prefix) {
    std::vector<std::string> lines;
    std::istringstream iss(text);
    std::string line;
    bool allCommented = true;
    while (std::getline(iss, line)) {
        const auto pos = line.find_first_not_of(" \t");
        if (pos != std::string::npos && line.compare(pos, prefix.size(), prefix) != 0) {
            allCommented = false;
        }
        lines.push_back(std::move(line));
    }
    std::ostringstream oss;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) oss << '\n';
        const auto pos = lines[i].find_first_not_of(" \t");
        if (pos == std::string::npos) {
            oss << lines[i];
        } else if (allCommented) {
            oss << lines[i].substr(0, pos) << lines[i].substr(pos + prefix.size());
        } else {
            oss << lines[i].substr(0, pos) << prefix << lines[i].substr(pos);
        }
    }
    return oss.str();
}

std::string WorkspaceSearch::transformSortUniqueLines(const std::string& text) {
    std::set<std::string> unique;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) unique.insert(line);
    std::ostringstream oss;
    bool first = true;
    for (const auto& l : unique) {
        if (!first) oss << '\n';
        first = false;
        oss << l;
    }
    return oss.str();
}

std::string WorkspaceSearch::transformWrapLines(const std::string& text,
                                                const std::string& prefix,
                                                const std::string& suffix) {
    std::istringstream iss(text);
    std::ostringstream oss;
    std::string line;
    bool first = true;
    while (std::getline(iss, line)) {
        if (!first) oss << '\n';
        first = false;
        oss << prefix << line << suffix;
    }
    return oss.str();
}

} // namespace zd::search
