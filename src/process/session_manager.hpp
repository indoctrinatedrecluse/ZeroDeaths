// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "process/terminal_screen.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace zd::process {

enum class SessionKind {
    Shell,
    Build,
    Test,
    Agent,
    Tool
};

enum class SessionState {
    Starting,
    Running,
    Exited,
    FailedToStart
};

struct ShellProfile {
    std::string name;
    std::string executable;
    std::vector<std::string> args;
};

struct SessionLaunchSpec {
    std::string label;
    SessionKind kind = SessionKind::Tool;
    std::string executable;
    std::vector<std::string> args;
    std::wstring rawCommandLine; // When non-empty, passed verbatim to CreateProcessW (e.g. cmd.exe /c scripts)
    std::filesystem::path workingDirectory;
    bool usePseudoConsole = false; // ConPTY on Windows for interactive shells
    std::uint16_t cols = 120;
    std::uint16_t rows = 32;
    std::size_t maxScrollbackLines = 4000;
};

struct SessionSummary {
    std::uint64_t id = 0;
    std::string label;
    SessionKind kind = SessionKind::Tool;
    SessionState state = SessionState::Starting;
    int exitCode = 0;
};

struct SessionSnapshot {
    std::uint64_t id = 0;
    std::string label;
    SessionKind kind = SessionKind::Tool;
    SessionState state = SessionState::Starting;
    int exitCode = 0;
    std::uint32_t pid = 0;
    std::string errorMessage;
    std::vector<std::string> lines;
    bool attachedToPanel = true;
};

/// Persistent process/terminal session manager decoupled from UI panels.
/// Closing a UI panel marks it detached without killing the running process.
class SessionManager {
  public:
    using LineCallback = std::function<void(std::uint64_t sessionId, const std::string& line)>;

    SessionManager();
    ~SessionManager();

    SessionManager(const SessionManager&) = delete;
    SessionManager& operator=(const SessionManager&) = delete;

    std::uint64_t start(const SessionLaunchSpec& spec, LineCallback onLine = {});
    bool writeInput(std::uint64_t sessionId, const std::string& data);
    bool resize(std::uint64_t sessionId, int cols, int rows);
    bool terminate(std::uint64_t sessionId);
    bool waitForExit(std::uint64_t sessionId, std::chrono::milliseconds timeout);

    void setPanelAttached(std::uint64_t sessionId, bool attached);
    void removeExited(std::uint64_t sessionId);

    SessionSnapshot snapshot(std::uint64_t sessionId) const;
    TerminalScreen::Snapshot screenSnapshot(std::uint64_t sessionId) const;
    std::vector<SessionSnapshot> listSnapshots() const;
    std::vector<SessionSummary> listSessionSummaries() const;
    bool hasRunningSession() const;

    static std::vector<ShellProfile> discoverShellProfiles();

  private:
    struct Session {
        std::uint64_t id = 0;
        SessionLaunchSpec spec;
        LineCallback onLine;

        mutable std::mutex mutex;
        SessionState state = SessionState::Starting;
        int exitCode = 0;
        std::uint32_t pid = 0;
        std::string errorMessage;
        std::deque<std::string> scrollback;
        std::string partialLine;
        TerminalScreen screen;
        bool attachedToPanel = true;
        std::atomic<bool> stopRequested{false};

#ifdef _WIN32
        void* processHandle = nullptr;
        void* threadHandle = nullptr;
        void* stdinWrite = nullptr;
        void* stdoutRead = nullptr;
        void* pseudoConsole = nullptr;
#else
        int posixPid = -1;
        int stdinFd = -1;
        int stdoutFd = -1;
#endif
        std::thread readerThread;

        void appendChunkLocked(const char* data, std::size_t size, std::vector<std::string>& completedLines);
    };

    void runSession(std::shared_ptr<Session> session);

    mutable std::mutex mutex_;
    std::uint64_t nextId_ = 1;
    std::unordered_map<std::uint64_t, std::shared_ptr<Session>> sessions_;
};

} // namespace zd::process
