// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zd::process {

struct TerminalCell {
    std::string utf8 = " "; // Single Unicode scalar (UTF-8 encoded)
    std::uint32_t fg = 0xFFD7E4EAu; // ABGR packed (ImU32 layout)
    std::uint32_t bg = 0xFF100C0Au; // Abyss dark default
    bool bold = false;
    bool dim = false;
    bool italic = false;
    bool underline = false;
    bool inverse = false;
};

enum class TermKey {
    Char,
    Enter,
    Backspace,
    Delete,
    Insert,
    Tab,
    Escape,
    Up,
    Down,
    Left,
    Right,
    Home,
    End,
    PageUp,
    PageDown,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12
};

struct TermKeyEvent {
    TermKey key = TermKey::Char;
    std::uint32_t codepoint = 0; // Unicode scalar when key == Char
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
    bool appCursorKeys = false;  // DECCKM (?1h)
};

/// Pure C++20 VT100/xterm terminal screen buffer with alternate-screen support
/// (`ESC[?1049h/l`), cursor positioning, scrolling regions, UTF-8 box-drawing,
/// and 16/256/24-bit SGR styling for interactive TUI apps (e.g. `ir edit`,
/// `ir nettop`, `ir pmon`, `ir fm`, `ir gitv`, `ir hexview`, `ir sysinfo`).
class TerminalScreen {
  public:
    struct Snapshot {
        int cols = 120;
        int rows = 32;
        int cursorRow = 0;
        int cursorCol = 0;
        bool cursorVisible = true;
        bool altScreen = false;
        bool appCursorKeys = false;
        bool win32InputMode = false;
        std::vector<TerminalCell> cells; // size == cols * rows
        std::vector<std::string> scrollback;
    };

    TerminalScreen(int cols = 120, int rows = 32, std::size_t maxScrollback = 4000);

    void feed(const char* data, std::size_t size);
    void resize(int newCols, int newRows);
    void clear();

    bool isAltScreen() const { return altScreen_; }
    bool isAppCursorKeys() const { return appCursorKeys_; }
    bool isWin32InputMode() const { return win32InputMode_; }
    int cols() const { return cols_; }
    int rows() const { return rows_; }

    Snapshot snapshot() const;
    std::string rowText(int row) const;

    /// Encodes a keyboard event into the exact VT/xterm byte sequence expected
    /// by ConPTY / ratatui / crossterm / ncurses TUIs (including `ir` tools).
    static std::string encodeKeyEvent(const TermKeyEvent& ev);

  private:
    enum class State {
        Ground,
        Escape,
        Csi,
        Osc,
        OscEsc,
        Charset
    };

    struct ScreenBuf {
        int cols = 120;
        int rows = 32;
        int cursorRow = 0;
        int cursorCol = 0;
        int savedRow = 0;
        int savedCol = 0;
        int scrollTop = 0;
        int scrollBottom = 31;
        std::vector<TerminalCell> cells;

        void reset(int c, int r, const TerminalCell& blank);
        TerminalCell& at(int r, int c) { return cells[static_cast<std::size_t>(r * cols + c)]; }
        const TerminalCell& at(int r, int c) const { return cells[static_cast<std::size_t>(r * cols + c)]; }
    };

    void putUtf8Char(const std::string& ch);
    void executeControl(unsigned char b);
    void dispatchCsi(char finalByte, const std::string& params);
    void applySgr(const std::string& params);
    void lineFeed();
    void reverseIndex();
    void scrollRegionUp(int top, int bottom, int count, bool pushScrollback);
    void scrollRegionDown(int top, int bottom, int count);
    void clearRow(int r, int fromCol, int toCol);
    void setAltScreen(bool enable);
    TerminalCell blankCell() const;

    int cols_ = 120;
    int rows_ = 32;
    std::size_t maxScrollback_ = 4000;

    ScreenBuf mainBuf_;
    ScreenBuf altBuf_;
    ScreenBuf* active_ = &mainBuf_;
    bool altScreen_ = false;
    bool cursorVisible_ = true;
    bool appCursorKeys_ = false;
    bool win32InputMode_ = false;
    bool wrapPending_ = false;

    TerminalCell curStyle_;
    State state_ = State::Ground;
    std::string paramBuf_;
    std::string utf8Buf_;
    int utf8Expected_ = 0;

    std::vector<std::string> scrollback_;
};

} // namespace zd::process
