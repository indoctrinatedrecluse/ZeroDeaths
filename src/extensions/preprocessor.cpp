// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/preprocessor.hpp"

#include "extensions/batch7_common.hpp"
#include "util/win_proc.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <set>

namespace zd::extensions {

namespace {

using namespace batch7;

std::string stripCommentsPreserveLines(const std::string& src) {
    enum class State { Normal, LineComment, BlockComment, StringLit, CharLit };
    State st = State::Normal;
    std::string out;
    out.reserve(src.size());
    for (std::size_t i = 0; i < src.size(); ++i) {
        const char c = src[i];
        const char n = (i + 1 < src.size()) ? src[i + 1] : '\0';
        switch (st) {
        case State::Normal:
            if (c == '/' && n == '/') {
                st = State::LineComment;
                out.push_back(' ');
                ++i;
            } else if (c == '/' && n == '*') {
                st = State::BlockComment;
                out.push_back(' ');
                ++i;
            } else {
                if (c == '"') st = State::StringLit;
                else if (c == '\'') st = State::CharLit;
                out.push_back(c);
            }
            break;
        case State::LineComment:
            if (c == '\n') {
                st = State::Normal;
                out.push_back('\n');
            } else {
                out.push_back(' ');
            }
            break;
        case State::BlockComment:
            if (c == '*' && n == '/') {
                st = State::Normal;
                out.push_back(' ');
                out.push_back(' ');
                ++i;
            } else if (c == '\n') {
                out.push_back('\n');
            } else {
                out.push_back(' ');
            }
            break;
        case State::StringLit:
        case State::CharLit: {
            out.push_back(c);
            const char quote = (st == State::StringLit) ? '"' : '\'';
            if (c == '\\' && i + 1 < src.size()) {
                out.push_back(src[++i]);
            } else if (c == quote) {
                st = State::Normal;
            }
            break;
        }
        }
    }
    return out;
}

bool parseDefineDirective(const std::string& rest, const std::string& fileLabel, int line,
                          bool active, MacroDef& out, std::string* errorOut) {
    const std::string s = trimCopy(rest);
    if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) {
        if (errorOut) *errorOut = "Malformed #define at line " + std::to_string(line);
        return false;
    }
    std::size_t i = 0;
    while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
    out = MacroDef{};
    out.name = s.substr(0, i);
    out.file = fileLabel;
    out.line = line;
    out.active = active;
    if (i < s.size() && s[i] == '(') {
        out.functionLike = true;
        std::size_t close = s.find(')', i + 1);
        if (close == std::string::npos) {
            if (errorOut) *errorOut = "Unterminated macro parameter list at line " + std::to_string(line);
            return false;
        }
        out.params = trimCopy(s.substr(i + 1, close - i - 1));
        out.body = trimCopy(s.substr(close + 1));
    } else {
        out.functionLike = false;
        out.body = trimCopy(s.substr(i));
    }
    return true;
}

struct Frame {
    int line = 0;
    bool parentActive = true;
    bool branchTaken = false;
    bool active = true;
};

bool isIdentStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}

bool isIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

std::string rewriteDefined(const std::string& expr,
                           const std::map<std::string, std::string>& env) {
    std::string out;
    for (std::size_t i = 0; i < expr.size();) {
        if (!isIdentStart(expr[i])) {
            out.push_back(expr[i++]);
            continue;
        }
        std::size_t j = i;
        while (j < expr.size() && isIdentChar(expr[j])) ++j;
        const std::string word = expr.substr(i, j - i);
        if (word != "defined") {
            out += word;
            i = j;
            continue;
        }
        std::size_t k = j;
        while (k < expr.size() && std::isspace(static_cast<unsigned char>(expr[k]))) ++k;
        bool paren = false;
        if (k < expr.size() && expr[k] == '(') {
            paren = true;
            ++k;
            while (k < expr.size() && std::isspace(static_cast<unsigned char>(expr[k]))) ++k;
        }
        std::size_t nameStart = k;
        while (k < expr.size() && isIdentChar(expr[k])) ++k;
        const std::string name = expr.substr(nameStart, k - nameStart);
        bool closed = false;
        if (paren) {
            while (k < expr.size() && std::isspace(static_cast<unsigned char>(expr[k]))) ++k;
            if (k < expr.size() && expr[k] == ')') {
                closed = true;
                ++k;
            }
        }
        if (name.empty() || (paren && !closed)) {
            out += word;
            i = j;
            continue;
        }
        out += env.find(name) != env.end() ? "1" : "0";
        i = k;
    }
    return out;
}

class ExprParser {
  public:
    using IdentResolver = std::function<long long(const std::string&)>;
    ExprParser(const std::string& text, IdentResolver resolver)
        : s_(text), resolver_(std::move(resolver)) {}

    bool parse(long long& out) {
        out = parseLogicalOr();
        skipWs();
        return ok_ && i_ >= s_.size();
    }

  private:
    void skipWs() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }
    bool match(const char* tok) {
        skipWs();
        const std::size_t len = std::char_traits<char>::length(tok);
        if (s_.compare(i_, len, tok) == 0) {
            i_ += len;
            return true;
        }
        return false;
    }
    long long parseLogicalOr() {
        long long v = parseLogicalAnd();
        while (match("||")) {
            const long long r = parseLogicalAnd();
            v = (v != 0 || r != 0) ? 1 : 0;
        }
        return v;
    }
    long long parseLogicalAnd() {
        long long v = parseBitOr();
        while (match("&&")) {
            const long long r = parseBitOr();
            v = (v != 0 && r != 0) ? 1 : 0;
        }
        return v;
    }
    long long parseBitOr() {
        long long v = parseBitXor();
        while (true) {
            skipWs();
            if (i_ + 1 < s_.size() && s_[i_] == '|' && s_[i_ + 1] == '|') break;
            if (!match("|")) break;
            v |= parseBitXor();
        }
        return v;
    }
    long long parseBitXor() {
        long long v = parseBitAnd();
        while (match("^")) v ^= parseBitAnd();
        return v;
    }
    long long parseBitAnd() {
        long long v = parseEquality();
        while (true) {
            skipWs();
            if (i_ + 1 < s_.size() && s_[i_] == '&' && s_[i_ + 1] == '&') break;
            if (!match("&")) break;
            v &= parseEquality();
        }
        return v;
    }
    long long parseEquality() {
        long long v = parseRelational();
        while (true) {
            if (match("==")) v = (v == parseRelational()) ? 1 : 0;
            else if (match("!=")) v = (v != parseRelational()) ? 1 : 0;
            else break;
        }
        return v;
    }
    long long parseRelational() {
        long long v = parseShift();
        while (true) {
            if (match("<=")) v = (v <= parseShift()) ? 1 : 0;
            else if (match(">=")) v = (v >= parseShift()) ? 1 : 0;
            else if (match("<")) v = (v < parseShift()) ? 1 : 0;
            else if (match(">")) v = (v > parseShift()) ? 1 : 0;
            else break;
        }
        return v;
    }
    long long parseShift() {
        long long v = parseAdd();
        while (true) {
            if (match("<<")) v = v << parseAdd();
            else if (match(">>")) v = v >> parseAdd();
            else break;
        }
        return v;
    }
    long long parseAdd() {
        long long v = parseMul();
        while (true) {
            if (match("+")) v += parseMul();
            else if (match("-")) v -= parseMul();
            else break;
        }
        return v;
    }
    long long parseMul() {
        long long v = parseUnary();
        while (true) {
            if (match("*")) {
                v *= parseUnary();
            } else if (match("/")) {
                const long long r = parseUnary();
                if (r == 0) { ok_ = false; return 0; }
                v /= r;
            } else if (match("%")) {
                const long long r = parseUnary();
                if (r == 0) { ok_ = false; return 0; }
                v %= r;
            } else {
                break;
            }
        }
        return v;
    }
    long long parseUnary() {
        if (match("!")) return parseUnary() == 0 ? 1 : 0;
        if (match("~")) return ~parseUnary();
        if (match("-")) return -parseUnary();
        if (match("+")) return parseUnary();
        return parsePrimary();
    }
    long long parsePrimary() {
        skipWs();
        if (i_ >= s_.size()) { ok_ = false; return 0; }
        if (s_[i_] == '(') {
            ++i_;
            const long long v = parseBitOr();
            skipWs();
            if (i_ < s_.size() && s_[i_] == ')') ++i_;
            else ok_ = false;
            return v;
        }
        if (std::isdigit(static_cast<unsigned char>(s_[i_]))) {
            const std::size_t start = i_;
            if (s_[i_] == '0' && i_ + 1 < s_.size() && (s_[i_ + 1] == 'x' || s_[i_ + 1] == 'X')) {
                i_ += 2;
                while (i_ < s_.size() && std::isxdigit(static_cast<unsigned char>(s_[i_]))) ++i_;
            } else {
                while (i_ < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[i_])) || s_[i_] == '_')) ++i_;
            }
            const std::string tok = s_.substr(start, i_ - start);
            char* end = nullptr;
            const long long v = std::strtoll(tok.c_str(), &end, 0);
            if (!end || *end != '\0') { ok_ = false; return 0; }
            return v;
        }
        if (isIdentStart(s_[i_])) {
            const std::size_t start = i_;
            while (i_ < s_.size() && isIdentChar(s_[i_])) ++i_;
            const std::string id = s_.substr(start, i_ - start);
            if (id == "true") return 1;
            if (id == "false") return 0;
            return resolver_ ? resolver_(id) : 0;
        }
        ok_ = false;
        return 0;
    }

    const std::string& s_;
    IdentResolver resolver_;
    std::size_t i_ = 0;
    bool ok_ = true;
};

long long evaluateNumeric(const std::string& expr,
                          const std::map<std::string, std::string>& env,
                          int depth) {
    const std::string rewritten = rewriteDefined(expr, env);
    ExprParser parser(rewritten, [&](const std::string& id) -> long long {
        const auto it = env.find(id);
        if (it == env.end() || depth > 12) return 0;
        const std::string val = trimCopy(it->second);
        if (val.empty()) return 0;
        char* end = nullptr;
        const long long num = std::strtoll(val.c_str(), &end, 0);
        if (end && *end == '\0') return num;
        return evaluateNumeric(val, env, depth + 1);
    });
    long long out = 0;
    if (!parser.parse(out)) return 0;
    return out;
}

std::vector<std::string> splitParams(const std::string& params) {
    std::vector<std::string> out;
    const std::string p = trimCopy(params);
    if (p.empty()) return out;
    std::size_t start = 0;
    while (start <= p.size()) {
        const auto c = p.find(',', start);
        const std::string part = trimCopy(p.substr(start, c == std::string::npos ? std::string::npos : c - start));
        if (!part.empty()) out.push_back(part);
        if (c == std::string::npos) break;
        start = c + 1;
    }
    return out;
}

std::vector<std::string> splitArgs(const std::string& inside) {
    std::vector<std::string> out;
    if (trimCopy(inside).empty()) return out;
    int depth = 0;
    bool inStr = false, inChr = false;
    std::size_t start = 0;
    for (std::size_t i = 0; i < inside.size(); ++i) {
        const char c = inside[i];
        if (inStr) {
            if (c == '\\' && i + 1 < inside.size()) ++i;
            else if (c == '"') inStr = false;
            continue;
        }
        if (inChr) {
            if (c == '\\' && i + 1 < inside.size()) ++i;
            else if (c == '\'') inChr = false;
            continue;
        }
        if (c == '"') { inStr = true; continue; }
        if (c == '\'') { inChr = true; continue; }
        if (c == '(') ++depth;
        else if (c == ')') --depth;
        else if (c == ',' && depth == 0) {
            out.push_back(trimCopy(inside.substr(start, i - start)));
            start = i + 1;
        }
    }
    out.push_back(trimCopy(inside.substr(start)));
    return out;
}

std::string substituteParams(const std::string& body, const std::vector<std::string>& params,
                             const std::vector<std::string>& args) {
    std::string out;
    for (std::size_t i = 0; i < body.size();) {
        const char c = body[i];
        if (c == '"' || c == '\'') {
            const char q = c;
            out.push_back(c);
            ++i;
            while (i < body.size()) {
                out.push_back(body[i]);
                if (body[i] == '\\' && i + 1 < body.size()) {
                    out.push_back(body[++i]);
                    ++i;
                    continue;
                }
                if (body[i] == q) { ++i; break; }
                ++i;
            }
            continue;
        }
        if (!isIdentStart(c)) {
            out.push_back(c);
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < body.size() && isIdentChar(body[j])) ++j;
        const std::string id = body.substr(i, j - i);
        bool replaced = false;
        for (std::size_t p = 0; p < params.size(); ++p) {
            if (params[p] == id) {
                out += (p < args.size()) ? args[p] : std::string{};
                replaced = true;
                break;
            }
        }
        if (!replaced) out += id;
        i = j;
    }
    return out;
}

class Expander {
  public:
    Expander(std::map<std::string, MacroDef>& macros, int maxDepth,
             std::vector<std::string>* trace)
        : macros_(macros), maxDepth_(maxDepth), trace_(trace) {}

    std::string expand(const std::string& text, int depth) {
        if (depth > maxDepth_) return text;
        std::string out;
        for (std::size_t i = 0; i < text.size();) {
            const char c = text[i];
            if (c == '"' || c == '\'') {
                const char q = c;
                out.push_back(c);
                ++i;
                while (i < text.size()) {
                    out.push_back(text[i]);
                    if (text[i] == '\\' && i + 1 < text.size()) {
                        out.push_back(text[++i]);
                        ++i;
                        continue;
                    }
                    if (text[i] == q) { ++i; break; }
                    ++i;
                }
                continue;
            }
            if (!isIdentStart(c)) {
                out.push_back(c);
                ++i;
                continue;
            }
            std::size_t j = i;
            while (j < text.size() && isIdentChar(text[j])) ++j;
            const std::string id = text.substr(i, j - i);
            const auto it = macros_.find(id);
            if (it == macros_.end()) {
                out += id;
                i = j;
                continue;
            }
            const MacroDef& mac = it->second;
            if (!mac.functionLike) {
                const std::string repl = expand(mac.body, depth + 1);
                recordTrace(id, repl);
                out += repl;
                i = j;
                continue;
            }
            std::size_t k = j;
            while (k < text.size() && std::isspace(static_cast<unsigned char>(text[k]))) ++k;
            if (k >= text.size() || text[k] != '(') {
                out += id;
                i = j;
                continue;
            }
            const std::size_t argsStart = k + 1;
            int paren = 1;
            bool inStr = false, inChr = false;
            std::size_t argEnd = std::string::npos;
            for (std::size_t q = argsStart; q < text.size(); ++q) {
                const char ch = text[q];
                if (inStr) {
                    if (ch == '\\' && q + 1 < text.size()) ++q;
                    else if (ch == '"') inStr = false;
                    continue;
                }
                if (inChr) {
                    if (ch == '\\' && q + 1 < text.size()) ++q;
                    else if (ch == '\'') inChr = false;
                    continue;
                }
                if (ch == '"') inStr = true;
                else if (ch == '\'') inChr = true;
                else if (ch == '(') ++paren;
                else if (ch == ')') {
                    --paren;
                    if (paren == 0) { argEnd = q; break; }
                }
            }
            if (argEnd == std::string::npos) {
                out += id;
                i = j;
                continue;
            }
            const std::vector<std::string> params = splitParams(mac.params);
            std::vector<std::string> args = splitArgs(text.substr(argsStart, argEnd - argsStart));
            if (params.size() == 1 && args.empty()) args.push_back("");
            for (auto& arg : args) arg = expand(arg, depth + 1);
            std::string body = substituteParams(mac.body, params, args);
            const std::string repl = expand(body, depth + 1);
            recordTrace(id, repl);
            out += repl;
            i = argEnd + 1;
        }
        return out;
    }

  private:
    void recordTrace(const std::string& name, const std::string& repl) {
        if (!trace_) return;
        std::string oneLine = repl;
        std::replace(oneLine.begin(), oneLine.end(), '\n', ' ');
        if (oneLine.size() > 160) oneLine.resize(160);
        trace_->push_back("line " + std::to_string(currentLine_) + ": " + name + " -> " + oneLine);
    }

  public:
    int currentLine_ = 1;

  private:
    std::map<std::string, MacroDef>& macros_;
    int maxDepth_ = 16;
    std::vector<std::string>* trace_ = nullptr;
};

std::string expandSource(const std::string& source,
                         const std::map<std::string, std::string>& defines,
                         bool stripComments, int maxDepth,
                         std::vector<std::string>* trace) {
    const std::string src = stripComments ? stripCommentsPreserveLines(source) : source;
    std::map<std::string, MacroDef> macroTable;
    std::map<std::string, std::string> condEnv = defines;
    for (const auto& [name, value] : defines) {
        MacroDef m;
        m.name = name;
        m.body = value;
        macroTable[name] = m;
    }
    Expander expander(macroTable, maxDepth, trace);
    std::vector<Frame> stack;
    auto currentActive = [&]() { return stack.empty() ? true : stack.back().active; };

    std::string out;
    const auto lines = splitLines(src);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const int lineNo = static_cast<int>(i + 1);
        expander.currentLine_ = lineNo;
        const std::string& raw = lines[i];
        const std::string leadTrim = trimCopy(raw);
        if (leadTrim.empty() || leadTrim.front() != '#') {
            if (currentActive()) {
                out += expander.expand(raw, 0);
                out += "\n";
            }
            continue;
        }
        std::size_t p = leadTrim.find('#') + 1;
        while (p < leadTrim.size() && std::isspace(static_cast<unsigned char>(leadTrim[p]))) ++p;
        std::size_t k = p;
        while (k < leadTrim.size() && !std::isspace(static_cast<unsigned char>(leadTrim[k]))) ++k;
        const std::string kw = leadTrim.substr(p, k - p);
        const std::string rest = trimCopy(leadTrim.substr(k));
        if (kw == "if" || kw == "ifdef" || kw == "ifndef") {
            bool cond = false;
            if (kw == "if") cond = evaluateNumeric(rest, condEnv, 0) != 0;
            else {
                std::size_t e = 0;
                while (e < rest.size() && isIdentChar(rest[e])) ++e;
                const std::string name = rest.substr(0, e);
                const bool def = condEnv.find(name) != condEnv.end();
                cond = (kw == "ifdef") ? def : !def;
            }
            Frame f;
            f.line = lineNo;
            f.parentActive = currentActive();
            f.active = f.parentActive && cond;
            f.branchTaken = f.active;
            stack.push_back(f);
        } else if (kw == "elif") {
            if (!stack.empty()) {
                Frame& f = stack.back();
                const bool cond = evaluateNumeric(rest, condEnv, 0) != 0;
                const bool take = f.parentActive && !f.branchTaken && cond;
                f.active = take;
                if (take) f.branchTaken = true;
            }
        } else if (kw == "else") {
            if (!stack.empty()) {
                Frame& f = stack.back();
                f.active = f.parentActive && !f.branchTaken;
                f.branchTaken = true;
            }
        } else if (kw == "endif") {
            if (!stack.empty()) stack.pop_back();
        } else if (kw == "define") {
            if (currentActive()) {
                MacroDef m;
                if (parseDefineDirective(rest, {}, lineNo, true, m, nullptr)) {
                    macroTable[m.name] = m;
                    if (!m.functionLike) condEnv[m.name] = m.body;
                }
            }
        } else if (kw == "undef") {
            if (currentActive()) {
                std::size_t e = 0;
                while (e < rest.size() && isIdentChar(rest[e])) ++e;
                const std::string name = rest.substr(0, e);
                macroTable.erase(name);
                condEnv.erase(name);
            }
        }
    }
    return out;
}

} // namespace

void PreprocessorExplorer::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Preprocessor & Macro Expansion Explorer";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"cpp.analyze", "workspace.read", "process.spawn", "diagnostics.publish",
                      "ui.canvas"};
    m.requiresExtensions = {{"zd.lsp.clangd", "", true, true},
                            {"zd.build.cmake", "", true, true}};
    m.provides = {"cpp.preprocessor", "cpp.macro_expansion"};
    m.ownsTargets = {"preprocessor_panel"};
    m.priority = 59;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));
    emitInfo(pulse, kPulseSource, "PREPROCESSOR_READY", "Preprocessor Explorer loaded",
             {"open_preprocessor", "inspect_extensions"});
}

std::vector<MacroDef> PreprocessorExplorer::extractMacros(const std::string& source,
                                                          const std::string& fileLabel) {
    const std::string cleaned = stripCommentsPreserveLines(source);
    std::vector<MacroDef> out;
    const auto lines = splitLines(cleaned);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string t = trimCopy(lines[i]);
        if (t.rfind("#", 0) != 0) continue;
        std::size_t p = 1;
        while (p < t.size() && std::isspace(static_cast<unsigned char>(t[p]))) ++p;
        if (t.compare(p, 6, "define") != 0) continue;
        if (p + 6 < t.size() && !std::isspace(static_cast<unsigned char>(t[p + 6]))) continue;
        MacroDef m;
        if (parseDefineDirective(t.substr(p + 6), fileLabel, static_cast<int>(i + 1), true, m, nullptr)) {
            out.push_back(std::move(m));
        }
    }
    return out;
}

bool PreprocessorExplorer::evaluateCondition(const std::string& expression,
                                             const std::map<std::string, std::string>& defines) {
    return evaluateNumeric(expression, defines, 0) != 0;
}

PreprocessorAnalysis PreprocessorExplorer::analyzeSource(
    const std::string& source, const std::string& fileLabel,
    const std::map<std::string, std::string>& defines) {
    PreprocessorAnalysis out;
    out.file = fileLabel;
    const std::string cleaned = stripCommentsPreserveLines(source);
    const auto lines = splitLines(cleaned);
    std::map<std::string, std::string> env = defines;
    std::vector<Frame> stack;
    auto currentActive = [&]() { return stack.empty() ? true : stack.back().active; };

    for (std::size_t i = 0; i < lines.size(); ++i) {
        const int lineNo = static_cast<int>(i + 1);
        const std::string t = trimCopy(lines[i]);
        if (t.empty() || t.front() != '#') continue;
        std::size_t p = 1;
        while (p < t.size() && std::isspace(static_cast<unsigned char>(t[p]))) ++p;
        std::size_t k = p;
        while (k < t.size() && !std::isspace(static_cast<unsigned char>(t[k]))) ++k;
        const std::string kw = t.substr(p, k - p);
        const std::string rest = trimCopy(t.substr(k));

        if (kw == "if" || kw == "ifdef" || kw == "ifndef") {
            bool cond = false;
            std::string expr = rest;
            if (kw == "if") {
                cond = evaluateNumeric(rest, env, 0) != 0;
            } else {
                std::size_t e = 0;
                while (e < rest.size() && isIdentChar(rest[e])) ++e;
                expr = rest.substr(0, e);
                if (expr.empty()) out.warnings.push_back("Empty #" + kw + " at line " + std::to_string(lineNo));
                const bool def = env.find(expr) != env.end();
                cond = (kw == "ifdef") ? def : !def;
            }
            Frame f;
            f.line = lineNo;
            f.parentActive = currentActive();
            f.active = f.parentActive && cond;
            f.branchTaken = f.active;
            stack.push_back(f);
            out.conditionals.push_back({lineNo, kw, expr, f.active});
        } else if (kw == "elif") {
            if (stack.empty()) {
                out.warnings.push_back("Unmatched #elif at line " + std::to_string(lineNo));
                continue;
            }
            Frame& f = stack.back();
            const bool cond = evaluateNumeric(rest, env, 0) != 0;
            const bool take = f.parentActive && !f.branchTaken && cond;
            f.active = take;
            if (take) f.branchTaken = true;
            out.conditionals.push_back({lineNo, "elif", rest, take});
        } else if (kw == "else") {
            if (stack.empty()) {
                out.warnings.push_back("Unmatched #else at line " + std::to_string(lineNo));
                continue;
            }
            Frame& f = stack.back();
            f.active = f.parentActive && !f.branchTaken;
            f.branchTaken = true;
            out.conditionals.push_back({lineNo, "else", "", f.active});
        } else if (kw == "endif") {
            if (stack.empty()) {
                out.warnings.push_back("Unmatched #endif at line " + std::to_string(lineNo));
                continue;
            }
            stack.pop_back();
            out.conditionals.push_back({lineNo, "endif", "", currentActive()});
        } else if (kw == "define") {
            MacroDef m;
            std::string err;
            if (!parseDefineDirective(rest, fileLabel, lineNo, currentActive(), m, &err)) {
                out.warnings.push_back(err);
                continue;
            }
            out.macros.push_back(m);
            if (m.active && !m.functionLike) env[m.name] = m.body;
        } else if (kw == "undef") {
            if (currentActive()) {
                std::size_t e = 0;
                while (e < rest.size() && isIdentChar(rest[e])) ++e;
                env.erase(rest.substr(0, e));
            }
        }
    }
    for (const auto& f : stack) {
        out.warnings.push_back("Unterminated conditional starting at line " + std::to_string(f.line));
    }
    for (const auto& m : out.macros) if (m.active) ++out.activeMacros;
    for (const auto& c : out.conditionals) if (c.active) ++out.activeConditionals;
    return out;
}

std::string PreprocessorExplorer::expandMacros(const std::string& source,
                                               const std::map<std::string, std::string>& defines,
                                               bool stripComments, int maxDepth) {
    return expandSource(source, defines, stripComments, maxDepth, nullptr);
}

std::vector<std::string> PreprocessorExplorer::traceExpansions(
    const std::string& source, const std::map<std::string, std::string>& defines) {
    std::vector<std::string> trace;
    expandSource(source, defines, true, 16, &trace);
    return trace;
}

std::vector<ConfigMatrixEntry> PreprocessorExplorer::buildConfigMatrix(
    const std::vector<std::pair<std::string, std::string>>& files,
    const std::map<std::string, std::string>& defines) {
    std::vector<ConfigMatrixEntry> out;
    for (const auto& [label, content] : files) {
        const auto analysis = analyzeSource(content, label, defines);
        ConfigMatrixEntry e;
        e.file = label;
        e.macroCount = static_cast<int>(analysis.macros.size());
        e.conditionalCount = static_cast<int>(analysis.conditionals.size());
        e.activeConditionalCount = analysis.activeConditionals;
        std::set<std::string> names;
        for (const auto& m : analysis.macros) names.insert(m.name);
        e.macroNames.assign(names.begin(), names.end());
        out.push_back(std::move(e));
    }
    return out;
}

PreprocessorAnalysis PreprocessorExplorer::analyzeFile(
    const std::filesystem::path& filePath, const std::map<std::string, std::string>& defines,
    zd::resolver::OperationCoordinator& coordinator, zd::events::EventHub* pulse) const {
    const auto lease = coordinator.tryAcquire("ext:preprocessor:read", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead,
                                              std::chrono::seconds(30));
    if (!lease.valid()) {
        PreprocessorAnalysis out;
        out.file = genericPath(filePath);
        out.warnings.push_back("Preprocessor source is locked by an exclusive operation.");
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "PREPROCESSOR_READ_BUSY", "Preprocessor file busy", out.warnings.front(),
                  genericPath(filePath), 1, {"open_preprocessor"});
        return out;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    std::string text;
    std::string err;
    const bool ok = readTextFileLimited(filePath, 16u * 1024u * 1024u, text, &err);
    guard.releaseNow();
    if (!ok) {
        PreprocessorAnalysis out;
        out.file = genericPath(filePath);
        out.warnings.push_back(err);
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "PREPROCESSOR_READ_FAILED", "Could not read source for preprocessing", err,
                  genericPath(filePath), 1, {"open_preprocessor"},
                  "ext.preprocessor.read.failed." + genericPath(filePath));
        return out;
    }
    PreprocessorAnalysis out = analyzeSource(text, genericPath(filePath), defines);
    if (!out.warnings.empty()) {
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "PREPROCESSOR_WARNINGS", "Preprocessor directives need attention",
                  out.warnings.front(), genericPath(filePath), 1, {"open_preprocessor"},
                  "ext.preprocessor.warnings." + genericPath(filePath));
    } else {
        if (pulse) pulse->resolveByCodePrefix("PREPROCESSOR_WARNINGS");
        emitInfo(pulse, kPulseSource, "PREPROCESSOR_ANALYZED",
                 "Preprocessor analysis: " + std::to_string(out.macros.size()) + " macro(s), " +
                     std::to_string(out.conditionals.size()) + " conditional(s)",
                 {"open_preprocessor"});
    }
    return out;
}

PreprocessorRunResult PreprocessorExplorer::runCompilerPreprocess(
    const std::filesystem::path& file, const std::string& compilerExe,
    const std::vector<std::string>& extraArgs, const std::filesystem::path& cwd,
    unsigned long timeoutMs, zd::resolver::OperationCoordinator& coordinator,
    zd::events::EventHub* pulse) const {
    PreprocessorRunResult res;
    const std::string exeName = compilerExe.empty() ? "clang++" : compilerExe;
    const auto resolved = findTool(exeName);
    if (!resolved) {
        res.error = "Compiler executable not found: " + exeName;
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "PREPROCESSOR_TOOL_MISSING", "Preprocessor compiler not found", res.error,
                  {}, 0, {"open_preprocessor", "inspect_toolchain"},
                  "ext.preprocessor.tool.missing");
        return res;
    }
    const auto lease = coordinator.tryAcquire("ext:preprocessor:run", kExtensionId,
                                              zd::resolver::LeaseMode::SharedRead,
                                              std::chrono::seconds(120));
    if (!lease.valid()) {
        res.error = "Preprocessor command cannot start: lease unavailable.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "PREPROCESSOR_RUN_BUSY", "Preprocessor operation busy", res.error, {}, 0,
                  {"open_preprocessor"}, "ext.preprocessor.busy");
        return res;
    }
    batch7::LeaseGuard guard(coordinator, lease);
    std::vector<std::string> args = extraArgs;
    bool hasPreprocessFlag = false;
    for (const auto& a : args) {
        if (a == "-E" || a == "/P" || a == "-P" || a == "/EP") hasPreprocessFlag = true;
    }
    if (!hasPreprocessFlag) {
        const std::string low = toLowerCopy(resolved->filename().string());
        const bool msvc = low == "cl.exe" || low == "clang-cl.exe" || low == "clang-cl";
        args.insert(args.begin(), msvc ? "/P" : "-E");
    }
    args.push_back(file.string());
    const auto proc = zd::util::runProcessCapture(resolved->string(), args, cwd, timeoutMs,
                                                  8u * 1024u * 1024u);
    guard.releaseNow();
    res.started = proc.started;
    res.timedOut = proc.timedOut;
    res.exitCode = proc.exitCode;
    res.output = proc.stdoutText;
    if (!proc.stderrText.empty()) {
        if (!res.output.empty()) res.output += "\n";
        res.output += proc.stderrText;
    }
    if (!proc.started) {
        res.error = "Failed to spawn preprocessor: " +
                    (proc.stderrText.empty() ? std::string("spawn error") : proc.stderrText);
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "PREPROCESSOR_RUN_FAILED", "Preprocessor failed to start", res.error,
                  genericPath(file), 1, {"open_preprocessor"}, "ext.preprocessor.run.failed");
        return res;
    }
    if (proc.timedOut) {
        res.error = "Preprocessor timed out after " + std::to_string(timeoutMs) + " ms.";
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "PREPROCESSOR_RUN_TIMEOUT", "Preprocessor timed out", res.error,
                  genericPath(file), 1, {"open_preprocessor"}, "ext.preprocessor.run.timeout");
        return res;
    }
    res.ok = proc.exitCode == 0;
    if (!res.ok) {
        std::string tail = trimCopy(proc.stderrText.empty() ? proc.stdoutText : proc.stderrText);
        if (tail.size() > 320) tail.resize(320);
        res.error = "Preprocessor exited with code " + std::to_string(proc.exitCode) +
                    (tail.empty() ? "." : ": " + tail);
        emitIssue(pulse, kPulseSource, zd::events::EventSeverity::Warning,
                  "PREPROCESSOR_RUN_EXIT", "Preprocessor command failed", res.error,
                  genericPath(file), 1, {"open_preprocessor"}, "ext.preprocessor.run.exit");
        return res;
    }
    if (res.output.size() > 512u * 1024u) res.output.resize(512u * 1024u);
    emitInfo(pulse, kPulseSource, "PREPROCESSOR_OK", "Preprocessor output captured",
             {"open_preprocessor"});
    return res;
}

} // namespace zd::extensions
