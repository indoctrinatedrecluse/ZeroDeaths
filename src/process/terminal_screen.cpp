// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "util/num_parse.hpp"
#include "process/terminal_screen.hpp"

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace zd::process {

namespace {

constexpr std::uint32_t packAbgr(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) {
    return (static_cast<std::uint32_t>(a) << 24) |
           (static_cast<std::uint32_t>(b) << 16) |
           (static_cast<std::uint32_t>(g) << 8) |
           static_cast<std::uint32_t>(r);
}

constexpr std::uint32_t kDefaultFg = packAbgr(234, 228, 215); // Bone ivory
constexpr std::uint32_t kDefaultBg = packAbgr(12, 14, 20);    // Obsidian abyss

std::uint32_t ansi16Color(int code, bool bright) {
    switch (code) {
    case 0: return bright ? packAbgr(110, 118, 129) : packAbgr(38, 42, 52);
    case 1: return bright ? packAbgr(240, 96, 108) : packAbgr(208, 66, 78);
    case 2: return bright ? packAbgr(126, 231, 135) : packAbgr(95, 200, 115);
    case 3: return bright ? packAbgr(248, 214, 110) : packAbgr(229, 185, 75);
    case 4: return bright ? packAbgr(121, 192, 255) : packAbgr(88, 152, 224);
    case 5: return bright ? packAbgr(210, 168, 255) : packAbgr(178, 130, 224);
    case 6: return bright ? packAbgr(120, 220, 228) : packAbgr(84, 184, 196);
    case 7: return bright ? packAbgr(250, 246, 238) : packAbgr(234, 228, 215);
    default: return kDefaultFg;
    }
}

std::uint32_t ansi256Color(int idx) {
    if (idx < 0) return kDefaultFg;
    if (idx < 8) return ansi16Color(idx, false);
    if (idx < 16) return ansi16Color(idx - 8, true);
    if (idx < 232) {
        const int n = idx - 16;
        const int r = n / 36;
        const int g = (n / 6) % 6;
        const int b = n % 6;
        auto scale = [](int v) -> std::uint8_t {
            return v == 0 ? 0 : static_cast<std::uint8_t>(55 + v * 40);
        };
        return packAbgr(scale(r), scale(g), scale(b));
    }
    const int gray = std::clamp(8 + (idx - 232) * 10, 0, 255);
    return packAbgr(static_cast<std::uint8_t>(gray),
                    static_cast<std::uint8_t>(gray),
                    static_cast<std::uint8_t>(gray));
}

std::vector<int> parseCsiParams(const std::string& raw) {
    std::vector<int> out;
    if (raw.empty()) return out;
    std::string cur;
    for (char ch : raw) {
        if (ch == ';' || ch == ':') {
            out.push_back(cur.empty() ? 0 : zd::util::parseIntOr(cur, 0));
            cur.clear();
        } else if (ch >= '0' && ch <= '9') {
            if (cur.size() < 7) cur.push_back(ch);
        }
    }
    out.push_back(cur.empty() ? 0 : zd::util::parseIntOr(cur, 0));
    return out;
}

int paramOr(const std::vector<int>& p, std::size_t idx, int defVal) {
    if (idx >= p.size() || p[idx] == 0) return defVal;
    return p[idx];
}

std::string encodeUtf8(std::uint32_t cp) {
    std::string s;
    if (cp <= 0x7F) {
        s.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        s.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        s.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        s.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        s.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return s;
}

int xtermMod(bool shift, bool alt, bool ctrl) {
    int m = 1;
    if (shift) m += 1;
    if (alt) m += 2;
    if (ctrl) m += 4;
    return m;
}

} // namespace

void TerminalScreen::ScreenBuf::reset(int c, int r, const TerminalCell& blank) {
    cols = std::max(2, c);
    rows = std::max(2, r);
    cursorRow = 0;
    cursorCol = 0;
    savedRow = 0;
    savedCol = 0;
    scrollTop = 0;
    scrollBottom = rows - 1;
    cells.assign(static_cast<std::size_t>(cols * rows), blank);
}

TerminalCell TerminalScreen::blankCell() const {
    TerminalCell c;
    c.utf8 = " ";
    c.fg = kDefaultFg;
    c.bg = kDefaultBg;
    return c;
}

TerminalScreen::TerminalScreen(int cols, int rows, std::size_t maxScrollback)
    : cols_(std::max(2, cols)), rows_(std::max(2, rows)), maxScrollback_(maxScrollback) {
    curStyle_ = blankCell();
    mainBuf_.reset(cols_, rows_, blankCell());
    altBuf_.reset(cols_, rows_, blankCell());
    active_ = &mainBuf_;
}

void TerminalScreen::clear() {
    mainBuf_.reset(cols_, rows_, blankCell());
    altBuf_.reset(cols_, rows_, blankCell());
    active_ = &mainBuf_;
    altScreen_ = false;
    scrollback_.clear();
    wrapPending_ = false;
    curStyle_ = blankCell();
}

void TerminalScreen::resize(int newCols, int newRows) {
    newCols = std::max(2, newCols);
    newRows = std::max(2, newRows);
    if (newCols == cols_ && newRows == rows_) return;

    auto resizeBuf = [&](ScreenBuf& buf) {
        std::vector<TerminalCell> next(static_cast<std::size_t>(newCols * newRows), blankCell());
        const int copyR = std::min(buf.rows, newRows);
        const int copyC = std::min(buf.cols, newCols);
        for (int r = 0; r < copyR; ++r) {
            for (int c = 0; c < copyC; ++c) {
                next[static_cast<std::size_t>(r * newCols + c)] = buf.at(r, c);
            }
        }
        buf.cols = newCols;
        buf.rows = newRows;
        buf.cells = std::move(next);
        buf.cursorRow = std::clamp(buf.cursorRow, 0, newRows - 1);
        buf.cursorCol = std::clamp(buf.cursorCol, 0, newCols - 1);
        buf.savedRow = std::clamp(buf.savedRow, 0, newRows - 1);
        buf.savedCol = std::clamp(buf.savedCol, 0, newCols - 1);
        buf.scrollTop = 0;
        buf.scrollBottom = newRows - 1;
    };

    resizeBuf(mainBuf_);
    resizeBuf(altBuf_);
    cols_ = newCols;
    rows_ = newRows;
    wrapPending_ = false;
}

void TerminalScreen::setAltScreen(bool enable) {
    if (enable == altScreen_) return;
    altScreen_ = enable;
    wrapPending_ = false;
    if (enable) {
        altBuf_.reset(cols_, rows_, blankCell());
        active_ = &altBuf_;
    } else {
        active_ = &mainBuf_;
    }
}

void TerminalScreen::clearRow(int r, int fromCol, int toCol) {
    if (r < 0 || r >= active_->rows) return;
    fromCol = std::clamp(fromCol, 0, active_->cols);
    toCol = std::clamp(toCol, 0, active_->cols);
    TerminalCell b = curStyle_;
    b.utf8 = " ";
    b.bold = false;
    b.italic = false;
    b.underline = false;
    b.inverse = false;
    for (int c = fromCol; c < toCol; ++c) {
        active_->at(r, c) = b;
    }
}

void TerminalScreen::scrollRegionUp(int top, int bottom, int count, bool pushScrollback) {
    top = std::clamp(top, 0, active_->rows - 1);
    bottom = std::clamp(bottom, top, active_->rows - 1);
    count = std::clamp(count, 1, bottom - top + 1);

    if (pushScrollback && !altScreen_ && top == 0) {
        for (int i = 0; i < count; ++i) {
            std::string txt = rowText(i);
            scrollback_.push_back(std::move(txt));
        }
        while (scrollback_.size() > maxScrollback_) {
            scrollback_.erase(scrollback_.begin());
        }
    }

    for (int r = top; r <= bottom - count; ++r) {
        for (int c = 0; c < active_->cols; ++c) {
            active_->at(r, c) = active_->at(r + count, c);
        }
    }
    for (int r = bottom - count + 1; r <= bottom; ++r) {
        clearRow(r, 0, active_->cols);
    }
}

void TerminalScreen::scrollRegionDown(int top, int bottom, int count) {
    top = std::clamp(top, 0, active_->rows - 1);
    bottom = std::clamp(bottom, top, active_->rows - 1);
    count = std::clamp(count, 1, bottom - top + 1);

    for (int r = bottom; r >= top + count; --r) {
        for (int c = 0; c < active_->cols; ++c) {
            active_->at(r, c) = active_->at(r - count, c);
        }
    }
    for (int r = top; r < top + count; ++r) {
        clearRow(r, 0, active_->cols);
    }
}

void TerminalScreen::lineFeed() {
    wrapPending_ = false;
    if (active_->cursorRow == active_->scrollBottom) {
        scrollRegionUp(active_->scrollTop, active_->scrollBottom, 1, true);
    } else if (active_->cursorRow < active_->rows - 1) {
        active_->cursorRow += 1;
    }
}

void TerminalScreen::reverseIndex() {
    wrapPending_ = false;
    if (active_->cursorRow == active_->scrollTop) {
        scrollRegionDown(active_->scrollTop, active_->scrollBottom, 1);
    } else if (active_->cursorRow > 0) {
        active_->cursorRow -= 1;
    }
}

void TerminalScreen::putUtf8Char(const std::string& ch) {
    if (wrapPending_) {
        active_->cursorCol = 0;
        lineFeed();
    }
    if (active_->cursorRow >= 0 && active_->cursorRow < active_->rows &&
        active_->cursorCol >= 0 && active_->cursorCol < active_->cols) {
        TerminalCell cell = curStyle_;
        cell.utf8 = ch;
        active_->at(active_->cursorRow, active_->cursorCol) = std::move(cell);
    }
    if (active_->cursorCol + 1 >= active_->cols) {
        wrapPending_ = true;
    } else {
        active_->cursorCol += 1;
    }
}

void TerminalScreen::executeControl(unsigned char b) {
    switch (b) {
    case '\r':
        active_->cursorCol = 0;
        wrapPending_ = false;
        break;
    case '\n':
    case '\v':
    case '\f':
        lineFeed();
        break;
    case '\b':
        wrapPending_ = false;
        if (active_->cursorCol > 0) active_->cursorCol -= 1;
        break;
    case '\t': {
        wrapPending_ = false;
        const int nextStop = ((active_->cursorCol / 8) + 1) * 8;
        active_->cursorCol = std::min(nextStop, active_->cols - 1);
        break;
    }
    default:
        break;
    }
}

void TerminalScreen::applySgr(const std::string& params) {
    if (params.empty()) {
        curStyle_ = blankCell();
        return;
    }
    const auto codes = parseCsiParams(params);
    for (std::size_t i = 0; i < codes.size(); ++i) {
        const int c = codes[i];
        if (c == 0) {
            curStyle_ = blankCell();
        } else if (c == 1) {
            curStyle_.bold = true;
        } else if (c == 2) {
            curStyle_.dim = true;
        } else if (c == 3) {
            curStyle_.italic = true;
        } else if (c == 4) {
            curStyle_.underline = true;
        } else if (c == 7) {
            curStyle_.inverse = true;
        } else if (c == 22) {
            curStyle_.bold = false;
            curStyle_.dim = false;
        } else if (c == 23) {
            curStyle_.italic = false;
        } else if (c == 24) {
            curStyle_.underline = false;
        } else if (c == 27) {
            curStyle_.inverse = false;
        } else if (c == 39) {
            curStyle_.fg = kDefaultFg;
        } else if (c == 49) {
            curStyle_.bg = kDefaultBg;
        } else if (c >= 30 && c <= 37) {
            curStyle_.fg = ansi16Color(c - 30, curStyle_.bold);
        } else if (c >= 90 && c <= 97) {
            curStyle_.fg = ansi16Color(c - 90, true);
        } else if (c >= 40 && c <= 47) {
            curStyle_.bg = ansi16Color(c - 40, false);
        } else if (c >= 100 && c <= 107) {
            curStyle_.bg = ansi16Color(c - 100, true);
        } else if ((c == 38 || c == 48) && i + 1 < codes.size()) {
            std::uint32_t& target = (c == 38) ? curStyle_.fg : curStyle_.bg;
            if (codes[i + 1] == 5 && i + 2 < codes.size()) {
                target = ansi256Color(codes[i + 2]);
                i += 2;
            } else if (codes[i + 1] == 2 && i + 4 < codes.size()) {
                target = packAbgr(static_cast<std::uint8_t>(std::clamp(codes[i + 2], 0, 255)),
                                  static_cast<std::uint8_t>(std::clamp(codes[i + 3], 0, 255)),
                                  static_cast<std::uint8_t>(std::clamp(codes[i + 4], 0, 255)));
                i += 4;
            }
        }
    }
}

void TerminalScreen::dispatchCsi(char finalByte, const std::string& rawParams) {
    const bool isPrivate = (!rawParams.empty() && rawParams[0] == '?');
    const std::string cleanParams = isPrivate ? rawParams.substr(1) : rawParams;
    const auto p = parseCsiParams(cleanParams);

    if (isPrivate) {
        const bool enable = (finalByte == 'h');
        if (finalByte == 'h' || finalByte == 'l') {
            for (int mode : p) {
                if (mode == 1049 || mode == 1047 || mode == 47) {
                    setAltScreen(enable);
                } else if (mode == 25) {
                    cursorVisible_ = enable;
                } else if (mode == 1) {
                    appCursorKeys_ = enable;
                } else if (mode == 9001) {
                    win32InputMode_ = enable;
                }
            }
        }
        return;
    }

    switch (finalByte) {
    case 'm':
        applySgr(cleanParams);
        break;
    case 'H':
    case 'f':
        active_->cursorRow = std::clamp(paramOr(p, 0, 1) - 1, 0, active_->rows - 1);
        active_->cursorCol = std::clamp(paramOr(p, 1, 1) - 1, 0, active_->cols - 1);
        wrapPending_ = false;
        break;
    case 'A':
        active_->cursorRow = std::max(0, active_->cursorRow - paramOr(p, 0, 1));
        wrapPending_ = false;
        break;
    case 'B':
        active_->cursorRow = std::min(active_->rows - 1, active_->cursorRow + paramOr(p, 0, 1));
        wrapPending_ = false;
        break;
    case 'C':
        active_->cursorCol = std::min(active_->cols - 1, active_->cursorCol + paramOr(p, 0, 1));
        wrapPending_ = false;
        break;
    case 'D':
        active_->cursorCol = std::max(0, active_->cursorCol - paramOr(p, 0, 1));
        wrapPending_ = false;
        break;
    case 'E':
        active_->cursorRow = std::min(active_->rows - 1, active_->cursorRow + paramOr(p, 0, 1));
        active_->cursorCol = 0;
        wrapPending_ = false;
        break;
    case 'F':
        active_->cursorRow = std::max(0, active_->cursorRow - paramOr(p, 0, 1));
        active_->cursorCol = 0;
        wrapPending_ = false;
        break;
    case 'G':
        active_->cursorCol = std::clamp(paramOr(p, 0, 1) - 1, 0, active_->cols - 1);
        wrapPending_ = false;
        break;
    case 'd':
        active_->cursorRow = std::clamp(paramOr(p, 0, 1) - 1, 0, active_->rows - 1);
        wrapPending_ = false;
        break;
    case 'J': {
        const int mode = p.empty() ? 0 : p[0];
        if (mode == 2 || mode == 3) {
            for (int r = 0; r < active_->rows; ++r) clearRow(r, 0, active_->cols);
            if (mode == 3 && !altScreen_) scrollback_.clear();
        } else if (mode == 0) {
            clearRow(active_->cursorRow, active_->cursorCol, active_->cols);
            for (int r = active_->cursorRow + 1; r < active_->rows; ++r) clearRow(r, 0, active_->cols);
        } else if (mode == 1) {
            for (int r = 0; r < active_->cursorRow; ++r) clearRow(r, 0, active_->cols);
            clearRow(active_->cursorRow, 0, active_->cursorCol + 1);
        }
        break;
    }
    case 'K': {
        const int mode = p.empty() ? 0 : p[0];
        if (mode == 0) clearRow(active_->cursorRow, active_->cursorCol, active_->cols);
        else if (mode == 1) clearRow(active_->cursorRow, 0, active_->cursorCol + 1);
        else if (mode == 2) clearRow(active_->cursorRow, 0, active_->cols);
        break;
    }
    case 'X': {
        const int n = paramOr(p, 0, 1);
        clearRow(active_->cursorRow, active_->cursorCol, active_->cursorCol + n);
        break;
    }
    case 'L':
        scrollRegionDown(active_->cursorRow, active_->scrollBottom, paramOr(p, 0, 1));
        break;
    case 'M':
        scrollRegionUp(active_->cursorRow, active_->scrollBottom, paramOr(p, 0, 1), false);
        break;
    case 'S':
        scrollRegionUp(active_->scrollTop, active_->scrollBottom, paramOr(p, 0, 1), true);
        break;
    case 'T':
        scrollRegionDown(active_->scrollTop, active_->scrollBottom, paramOr(p, 0, 1));
        break;
    case 'P': {
        const int n = paramOr(p, 0, 1);
        const int r = active_->cursorRow;
        for (int c = active_->cursorCol; c < active_->cols; ++c) {
            if (c + n < active_->cols) {
                active_->at(r, c) = active_->at(r, c + n);
            } else {
                active_->at(r, c) = blankCell();
            }
        }
        break;
    }
    case '@': {
        const int n = paramOr(p, 0, 1);
        const int r = active_->cursorRow;
        for (int c = active_->cols - 1; c >= active_->cursorCol; --c) {
            if (c - n >= active_->cursorCol) {
                active_->at(r, c) = active_->at(r, c - n);
            } else {
                active_->at(r, c) = blankCell();
            }
        }
        break;
    }
    case 'r': {
        const int top = std::clamp(paramOr(p, 0, 1) - 1, 0, active_->rows - 1);
        const int bot = std::clamp(paramOr(p, 1, active_->rows) - 1, top, active_->rows - 1);
        active_->scrollTop = top;
        active_->scrollBottom = bot;
        active_->cursorRow = 0;
        active_->cursorCol = 0;
        wrapPending_ = false;
        break;
    }
    case 's':
        active_->savedRow = active_->cursorRow;
        active_->savedCol = active_->cursorCol;
        break;
    case 'u':
        active_->cursorRow = std::clamp(active_->savedRow, 0, active_->rows - 1);
        active_->cursorCol = std::clamp(active_->savedCol, 0, active_->cols - 1);
        wrapPending_ = false;
        break;
    default:
        break;
    }
}

void TerminalScreen::feed(const char* data, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) {
        const unsigned char b = static_cast<unsigned char>(data[i]);
        switch (state_) {
        case State::Ground:
            if (b == 0x1B) {
                state_ = State::Escape;
            } else if (b < 0x20 || b == 0x7F) {
                executeControl(b);
            } else if (b < 0x80) {
                utf8Buf_.clear();
                utf8Expected_ = 0;
                putUtf8Char(std::string(1, static_cast<char>(b)));
            } else if ((b & 0xE0) == 0xC0) {
                utf8Buf_.assign(1, static_cast<char>(b));
                utf8Expected_ = 2;
            } else if ((b & 0xF0) == 0xE0) {
                utf8Buf_.assign(1, static_cast<char>(b));
                utf8Expected_ = 3;
            } else if ((b & 0xF8) == 0xF0) {
                utf8Buf_.assign(1, static_cast<char>(b));
                utf8Expected_ = 4;
            } else if ((b & 0xC0) == 0x80 && utf8Expected_ > 0) {
                utf8Buf_.push_back(static_cast<char>(b));
                if (static_cast<int>(utf8Buf_.size()) >= utf8Expected_) {
                    putUtf8Char(utf8Buf_);
                    utf8Buf_.clear();
                    utf8Expected_ = 0;
                }
            }
            break;

        case State::Escape:
            if (b == '[') {
                paramBuf_.clear();
                state_ = State::Csi;
            } else if (b == ']') {
                state_ = State::Osc;
            } else if (b == '(' || b == ')' || b == '*' || b == '+') {
                state_ = State::Charset;
            } else if (b == '7') {
                active_->savedRow = active_->cursorRow;
                active_->savedCol = active_->cursorCol;
                state_ = State::Ground;
            } else if (b == '8') {
                active_->cursorRow = std::clamp(active_->savedRow, 0, active_->rows - 1);
                active_->cursorCol = std::clamp(active_->savedCol, 0, active_->cols - 1);
                state_ = State::Ground;
            } else if (b == 'M') {
                reverseIndex();
                state_ = State::Ground;
            } else if (b == 'c') {
                clear();
                state_ = State::Ground;
            } else {
                state_ = State::Ground;
            }
            break;

        case State::Csi:
            if (b >= 0x40 && b <= 0x7E) {
                dispatchCsi(static_cast<char>(b), paramBuf_);
                paramBuf_.clear();
                state_ = State::Ground;
            } else if (b == 0x1B) {
                state_ = State::Escape;
            } else if (paramBuf_.size() < 128) {
                paramBuf_.push_back(static_cast<char>(b));
            }
            break;

        case State::Osc:
            if (b == 0x07) {
                state_ = State::Ground;
            } else if (b == 0x1B) {
                state_ = State::OscEsc;
            }
            break;

        case State::OscEsc:
            state_ = (b == '\\') ? State::Ground : State::Osc;
            break;

        case State::Charset:
            state_ = State::Ground;
            break;
        }
    }
}

std::string TerminalScreen::rowText(int row) const {
    if (row < 0 || row >= active_->rows) return {};
    std::string line;
    line.reserve(static_cast<std::size_t>(active_->cols));
    for (int c = 0; c < active_->cols; ++c) {
        line += active_->at(row, c).utf8;
    }
    while (!line.empty() && line.back() == ' ') line.pop_back();
    return line;
}

TerminalScreen::Snapshot TerminalScreen::snapshot() const {
    Snapshot s;
    s.cols = active_->cols;
    s.rows = active_->rows;
    s.cursorRow = active_->cursorRow;
    s.cursorCol = active_->cursorCol;
    s.cursorVisible = cursorVisible_;
    s.altScreen = altScreen_;
    s.appCursorKeys = appCursorKeys_;
    s.win32InputMode = win32InputMode_;
    s.cells = active_->cells;
    s.scrollback = scrollback_;
    return s;
}

std::string TerminalScreen::encodeKeyEvent(const TermKeyEvent& ev) {
    // Emit standard VT/xterm bytes by default (verified live against ConPTY + ir TUIs:
    // pmon, nettop, sysinfo, watch, and edit — Ctrl+F/G/Z/Y/Q/C/Esc/End all work cleanly).
    const int mod = xtermMod(ev.shift, ev.alt, ev.ctrl);
    const bool hasMod = (mod > 1);

    auto modArrow = [&](char letter) -> std::string {
        if (hasMod) {
            return "\x1b[1;" + std::to_string(mod) + std::string(1, letter);
        }
        return std::string(ev.appCursorKeys ? "\x1bO" : "\x1b[") + letter;
    };

    auto tildeKey = [&](int num) -> std::string {
        if (hasMod) {
            return "\x1b[" + std::to_string(num) + ";" + std::to_string(mod) + "~";
        }
        return "\x1b[" + std::to_string(num) + "~";
    };

    switch (ev.key) {
    case TermKey::Enter:
        return ev.alt ? "\x1b\r" : "\r";
    case TermKey::Escape:
        return "\x1b";
    case TermKey::Tab:
        return ev.shift ? "\x1b[Z" : (ev.alt ? "\x1b\t" : "\t");
    case TermKey::Backspace:
        if (ev.ctrl) return "\x17"; // Ctrl+W / word erase widely supported across shells & ir edit
        if (ev.alt) return "\x1b\x7f";
        return "\x7f";
    case TermKey::Delete:
        return tildeKey(3);
    case TermKey::Insert:
        return tildeKey(2);
    case TermKey::Up:
        return modArrow('A');
    case TermKey::Down:
        return modArrow('B');
    case TermKey::Right:
        return modArrow('C');
    case TermKey::Left:
        return modArrow('D');
    case TermKey::Home:
        return hasMod ? ("\x1b[1;" + std::to_string(mod) + "H")
                      : (ev.appCursorKeys ? "\x1bOH" : "\x1b[H");
    case TermKey::End:
        return hasMod ? ("\x1b[1;" + std::to_string(mod) + "F")
                      : (ev.appCursorKeys ? "\x1bOF" : "\x1b[F");
    case TermKey::PageUp:
        return tildeKey(5);
    case TermKey::PageDown:
        return tildeKey(6);
    case TermKey::F1:
        return hasMod ? ("\x1b[1;" + std::to_string(mod) + "P") : "\x1bOP";
    case TermKey::F2:
        return hasMod ? ("\x1b[1;" + std::to_string(mod) + "Q") : "\x1bOQ";
    case TermKey::F3:
        return hasMod ? ("\x1b[1;" + std::to_string(mod) + "R") : "\x1bOR";
    case TermKey::F4:
        return hasMod ? ("\x1b[1;" + std::to_string(mod) + "S") : "\x1bOS";
    case TermKey::F5: return tildeKey(15);
    case TermKey::F6: return tildeKey(17);
    case TermKey::F7: return tildeKey(18);
    case TermKey::F8: return tildeKey(19);
    case TermKey::F9: return tildeKey(20);
    case TermKey::F10: return tildeKey(21);
    case TermKey::F11: return tildeKey(23);
    case TermKey::F12: return tildeKey(24);
    case TermKey::Char: {
        std::uint32_t cp = ev.codepoint;
        if (ev.ctrl) {
            if (cp >= 'a' && cp <= 'z') cp -= 32;
            if (cp >= '@' && cp <= '_') {
                std::string out(1, static_cast<char>(cp - '@'));
                return ev.alt ? ("\x1b" + out) : out;
            }
            if (cp == ' ') return "\x00";
        }
        if (cp == 0) return {};
        std::string s = encodeUtf8(cp);
        return ev.alt ? ("\x1b" + s) : s;
    }
    }
    return {};
}

} // namespace zd::process
