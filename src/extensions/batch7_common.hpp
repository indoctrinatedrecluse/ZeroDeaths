// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "lsp/clangd_bridge.hpp"
#include "resolver/operation_coordinator.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace zd::extensions::batch7 {

inline std::string trimCopy(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

inline std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

inline std::vector<std::string> tokenizeCommandLine(const std::string& input) {
    std::vector<std::string> args;
    std::string cur;
    bool inSingle = false;
    bool inDouble = false;
    bool hasToken = false;
    for (std::size_t i = 0; i < input.size(); ++i) {
        const char c = input[i];
        if (inSingle) {
            if (c == '\'') inSingle = false;
            else cur.push_back(c);
            hasToken = true;
            continue;
        }
        if (inDouble) {
            if (c == '"') {
                inDouble = false;
            } else if (c == '\\' && i + 1 < input.size() &&
                       (input[i + 1] == '"' || input[i + 1] == '\\')) {
                cur.push_back(input[++i]);
            } else {
                cur.push_back(c);
            }
            hasToken = true;
            continue;
        }
        if (c == '\'') {
            inSingle = true;
            hasToken = true;
        } else if (c == '"') {
            inDouble = true;
            hasToken = true;
        } else if (std::isspace(static_cast<unsigned char>(c))) {
            if (hasToken) {
                args.push_back(cur);
                cur.clear();
                hasToken = false;
            }
        } else {
            cur.push_back(c);
            hasToken = true;
        }
    }
    if (hasToken) args.push_back(cur);
    return args;
}

inline bool readTextFileLimited(const std::filesystem::path& path,
                                std::size_t maxBytes,
                                std::string& out,
                                std::string* errorOut = nullptr) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        if (errorOut) *errorOut = "File not found: " + path.generic_string();
        return false;
    }
    const auto sz = std::filesystem::file_size(path, ec);
    if (ec) {
        if (errorOut) *errorOut = "Unable to stat file: " + ec.message();
        return false;
    }
    if (sz > maxBytes) {
        if (errorOut) {
            *errorOut = "File exceeds limit (" + std::to_string(sz) + " > " +
                        std::to_string(maxBytes) + " bytes)";
        }
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (errorOut) *errorOut = "Unable to open file: " + path.generic_string();
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

inline std::string readTextFileLimited(const std::filesystem::path& path,
                                       std::size_t maxBytes,
                                       std::string* errorOut = nullptr) {
    std::string text;
    if (!readTextFileLimited(path, maxBytes, text, errorOut)) return {};
    return text;
}

inline std::filesystem::path resolvePath(const std::filesystem::path& workspace,
                                         const std::string& value) {
    std::filesystem::path p(value);
    if (p.is_relative() && !workspace.empty()) p = workspace / p;
    return p.lexically_normal();
}

inline std::string genericPath(const std::filesystem::path& p) {
    return p.lexically_normal().generic_string();
}

inline bool pathWithinRoot(const std::filesystem::path& root,
                           const std::filesystem::path& candidate) {
    if (root.empty()) return true;
    std::error_code ec;
    const auto r = std::filesystem::weakly_canonical(root, ec);
    if (ec) return true;
    const auto c = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) return false;
    const auto rs = r.generic_string();
    const auto cs = c.generic_string();
    if (cs == rs) return true;
    return cs.size() > rs.size() && cs.compare(0, rs.size(), rs) == 0 &&
           (rs.back() == '/' || cs[rs.size()] == '/');
}

inline std::uint64_t fnv1a64(const std::string& data) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : data) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    return hash;
}

inline std::string hex64(std::uint64_t value) {
    static const char* digits = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = digits[value & 0xF];
        value >>= 4;
    }
    return out;
}

inline std::string pathBaseName(const std::string& value) {
    std::string s = value;
    std::replace(s.begin(), s.end(), '\\', '/');
    const auto pos = s.rfind('/');
    return pos == std::string::npos ? s : s.substr(pos + 1);
}

inline std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const auto nl = text.find('\n', start);
        const auto end = (nl == std::string::npos) ? text.size() : nl;
        std::string line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    if (!lines.empty() && lines.back().empty() && !text.empty() && text.back() == '\n') {
        lines.pop_back();
    }
    return lines;
}

inline std::optional<std::filesystem::path> findTool(const std::string& name) {
    if (name.empty()) return std::nullopt;
    const std::filesystem::path asPath(name);
    if (asPath.is_absolute() || name.find('/') != std::string::npos ||
        name.find('\\') != std::string::npos) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(asPath, ec)) return asPath;
    }
    return zd::lsp::findExecutable(name);
}

inline void emitInfo(zd::events::EventHub* pulse, const char* source,
                     const std::string& code, const std::string& title,
                     std::initializer_list<const char*> actions = {"inspect_extensions"}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = source;
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = zd::events::EventSeverity::Info;
    ev.code = code;
    ev.title = title;
    ev.actions.assign(actions.begin(), actions.end());
    pulse->publish(std::move(ev));
}

inline void emitIssue(zd::events::EventHub* pulse, const char* source,
                      zd::events::EventSeverity severity, const std::string& code,
                      const std::string& title, const std::string& message,
                      const std::string& resourceFile = {},
                      int resourceLine = 0,
                      std::initializer_list<const char*> actions = {"inspect_extensions"},
                      const std::string& dedupKey = {}) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = source;
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = severity;
    ev.code = code;
    ev.title = title;
    ev.message = message;
    ev.resourceFile = resourceFile;
    ev.resourceLine = resourceLine;
    ev.actions.assign(actions.begin(), actions.end());
    ev.dedupKey = dedupKey;
    pulse->publish(std::move(ev));
}

inline std::size_t parseSize(const std::string& s, std::size_t fallback) {
    std::size_t v = 0;
    const auto* first = s.data();
    const auto* last = s.data() + s.size();
    const auto res = std::from_chars(first, last, v);
    if (res.ec != std::errc()) return fallback;
    return v;
}

inline int parseInt(const std::string& s, int fallback) {
    int v = 0;
    const auto* first = s.data();
    const auto* last = s.data() + s.size();
    const auto res = std::from_chars(first, last, v);
    if (res.ec != std::errc()) return fallback;
    return v;
}

class LeaseGuard {
  public:
    LeaseGuard(zd::resolver::OperationCoordinator& coordinator,
               const zd::resolver::LeaseToken& token)
        : coordinator_(coordinator), token_(token) {}
    ~LeaseGuard() {
        if (token_.valid()) coordinator_.release(token_);
    }
    LeaseGuard(const LeaseGuard&) = delete;
    LeaseGuard& operator=(const LeaseGuard&) = delete;
    bool held() const { return token_.valid(); }
    void releaseNow() {
        if (token_.valid()) {
            coordinator_.release(token_);
            token_ = {};
        }
    }

  private:
    zd::resolver::OperationCoordinator& coordinator_;
    zd::resolver::LeaseToken token_;
};

} // namespace zd::extensions::batch7
