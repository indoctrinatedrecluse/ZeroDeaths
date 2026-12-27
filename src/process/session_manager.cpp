// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "process/session_manager.hpp"

#include <algorithm>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#undef WINVER
#define WINVER 0x0A00
#undef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace zd::process {

namespace {

#ifdef _WIN32
std::wstring utf8ToWide(const std::string& input) {
    if (input.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), out.data(), needed);
    return out;
}

std::wstring quoteWindowsArg(const std::string& arg) {
    std::wstring w = utf8ToWide(arg);
    if (w.empty()) {
        return L"\"\"";
    }
    const bool needsQuotes = w.find_first_of(L" \t\"") != std::wstring::npos;
    if (!needsQuotes) {
        return w;
    }
    std::wstring out;
    out.push_back(L'"');
    std::size_t backslashes = 0;
    for (wchar_t ch : w) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out.push_back(ch);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::wstring buildCommandLine(const std::string& executable, const std::vector<std::string>& args) {
    std::wstring cmd = quoteWindowsArg(executable);
    for (const auto& a : args) {
        cmd.push_back(L' ');
        cmd += quoteWindowsArg(a);
    }
    return cmd;
}

bool fileExists(const char* path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}
#endif

} // namespace

void SessionManager::Session::appendChunkLocked(const char* data,
                                                std::size_t size,
                                                std::vector<std::string>& completedLines) {
    for (std::size_t i = 0; i < size; ++i) {
        const char ch = data[i];
        if (ch == '\r') {
            continue;
        }
        if (ch == '\n') {
            scrollback.push_back(partialLine);
            completedLines.push_back(partialLine);
            partialLine.clear();
            while (scrollback.size() > spec.maxScrollbackLines) {
                scrollback.pop_front();
            }
        } else {
            partialLine.push_back(ch);
        }
    }
}

SessionManager::SessionManager() {
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
}

SessionManager::~SessionManager() {
    std::vector<std::shared_ptr<Session>> all;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& [id, sess] : sessions_) {
            all.push_back(sess);
        }
    }
    for (auto& sess : all) {
        terminate(sess->id);
        if (sess->readerThread.joinable()) {
            sess->readerThread.join();
        }
    }
}

std::uint64_t SessionManager::start(const SessionLaunchSpec& spec, LineCallback onLine) {
    auto session = std::make_shared<Session>();
    session->spec = spec;
    session->onLine = std::move(onLine);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        session->id = nextId_++;
        sessions_[session->id] = session;
    }

    session->readerThread = std::thread([this, session]() { runSession(session); });
    return session->id;
}

void SessionManager::runSession(std::shared_ptr<Session> session) {
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outRead = nullptr;
    HANDLE outWrite = nullptr;
    HANDLE inRead = nullptr;
    HANDLE inWrite = nullptr;

    if (!CreatePipe(&outRead, &outWrite, &sa, 0) || !CreatePipe(&inRead, &inWrite, &sa, 0)) {
        if (outRead) CloseHandle(outRead);
        if (outWrite) CloseHandle(outWrite);
        if (inRead) CloseHandle(inRead);
        if (inWrite) CloseHandle(inWrite);
        std::lock_guard<std::mutex> lock(session->mutex);
        session->state = SessionState::FailedToStart;
        session->errorMessage = "Failed to create process pipes";
        return;
    }

    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(STARTUPINFOEXW);
    HPCON hpc = nullptr;

    std::vector<BYTE> attrBuffer;
    if (session->spec.usePseudoConsole) {
        COORD size{static_cast<SHORT>(session->spec.cols), static_cast<SHORT>(session->spec.rows)};
        HRESULT hr = CreatePseudoConsole(size, inRead, outWrite, 0, &hpc);
        if (SUCCEEDED(hr) && hpc) {
            SIZE_T attrSize = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
            attrBuffer.resize(attrSize);
            si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuffer.data());
            if (InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attrSize)) {
                UpdateProcThreadAttribute(si.lpAttributeList,
                                          0,
                                          PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                          hpc,
                                          sizeof(hpc),
                                          nullptr,
                                          nullptr);
            } else {
                ClosePseudoConsole(hpc);
                hpc = nullptr;
                si.lpAttributeList = nullptr;
            }
        }
    }

    if (!hpc) {
        si.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = inRead;
        si.StartupInfo.hStdOutput = outWrite;
        si.StartupInfo.hStdError = outWrite;
    } else {
        // Explicitly clear inherited std handles so ConPTY always owns child I/O
        // even when the host itself was started with redirected stdout/stderr pipes.
        si.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = nullptr;
        si.StartupInfo.hStdOutput = nullptr;
        si.StartupInfo.hStdError = nullptr;
    }

    PROCESS_INFORMATION pi{};
    std::wstring cmdLine = session->spec.rawCommandLine.empty()
                               ? buildCommandLine(session->spec.executable, session->spec.args)
                               : session->spec.rawCommandLine;
    std::wstring cwd = session->spec.workingDirectory.empty()
                           ? std::wstring{}
                           : session->spec.workingDirectory.wstring();

    // Do NOT combine CREATE_NO_WINDOW with PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE —
    // ConPTY is already headless and CREATE_NO_WINDOW breaks console I/O attachment.
    DWORD flags = hpc ? EXTENDED_STARTUPINFO_PRESENT : CREATE_NO_WINDOW;

    const BOOL created = CreateProcessW(nullptr,
                                        cmdLine.data(),
                                        nullptr,
                                        nullptr,
                                        hpc ? FALSE : TRUE,
                                        flags,
                                        nullptr,
                                        cwd.empty() ? nullptr : cwd.c_str(),
                                        &si.StartupInfo,
                                        &pi);

    if (si.lpAttributeList) {
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    CloseHandle(outWrite);
    CloseHandle(inRead);

    if (!created) {
        const DWORD err = GetLastError();
        if (hpc) ClosePseudoConsole(hpc);
        CloseHandle(outRead);
        CloseHandle(inWrite);
        std::lock_guard<std::mutex> lock(session->mutex);
        session->state = SessionState::FailedToStart;
        session->errorMessage = "CreateProcessW failed with error " + std::to_string(err);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->processHandle = pi.hProcess;
        session->threadHandle = pi.hThread;
        session->stdinWrite = inWrite;
        session->stdoutRead = outRead;
        session->pseudoConsole = hpc;
        session->pid = static_cast<std::uint32_t>(pi.dwProcessId);
        session->state = SessionState::Running;
    }

    char buffer[4096];
    auto drainAvailable = [&]() -> bool {
        bool readAny = false;
        while (true) {
            DWORD avail = 0;
            if (!PeekNamedPipe(outRead, nullptr, 0, nullptr, &avail, nullptr)) {
                return readAny;
            }
            if (avail == 0) {
                return readAny;
            }
            const DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(sizeof(buffer)));
            DWORD bytesRead = 0;
            if (!ReadFile(outRead, buffer, toRead, &bytesRead, nullptr) || bytesRead == 0) {
                return readAny;
            }
            readAny = true;
            std::vector<std::string> completed;
            {
                std::lock_guard<std::mutex> lock(session->mutex);
                session->screen.feed(buffer, bytesRead);
                session->appendChunkLocked(buffer, bytesRead, completed);
            }
            if (session->onLine) {
                for (const auto& line : completed) {
                    session->onLine(session->id, line);
                }
            }
        }
    };

    // Poll with PeekNamedPipe + WaitForSingleObject so ConPTY sessions detect child exit
    // immediately instead of deadlocking inside ReadFile(outRead) waiting for EOF.
    while (true) {
        const bool hadData = drainAvailable();
        const DWORD waitRes = WaitForSingleObject(pi.hProcess, hadData ? 0 : 15);
        if (waitRes == WAIT_OBJECT_0) {
            // Drain any final output flushed right as the child exited
            for (int extra = 0; extra < 4; ++extra) {
                if (!drainAvailable()) {
                    Sleep(5);
                }
            }
            break;
        }
        if (waitRes == WAIT_FAILED) {
            break;
        }
    }

    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);

    HPCON hpcToClose = nullptr;
    std::vector<std::string> trailing;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (!session->partialLine.empty()) {
            session->scrollback.push_back(session->partialLine);
            trailing.push_back(session->partialLine);
            session->partialLine.clear();
            while (session->scrollback.size() > session->spec.maxScrollbackLines) {
                session->scrollback.pop_front();
            }
        }
        if (session->pseudoConsole) {
            hpcToClose = static_cast<HPCON>(session->pseudoConsole);
            session->pseudoConsole = nullptr;
        }
        if (session->stdinWrite) {
            CloseHandle(static_cast<HANDLE>(session->stdinWrite));
            session->stdinWrite = nullptr;
        }
        if (session->threadHandle) {
            CloseHandle(static_cast<HANDLE>(session->threadHandle));
            session->threadHandle = nullptr;
        }
        if (session->processHandle) {
            CloseHandle(static_cast<HANDLE>(session->processHandle));
            session->processHandle = nullptr;
        }
        session->exitCode = static_cast<int>(exitCode);
        session->state = SessionState::Exited;
    }

    // Close ConPTY outside session->mutex, keeping outRead open until ClosePseudoConsole returns.
    if (hpcToClose) {
        ClosePseudoConsole(hpcToClose);
    }
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (session->stdoutRead) {
            CloseHandle(static_cast<HANDLE>(session->stdoutRead));
            session->stdoutRead = nullptr;
        }
    }

    if (session->onLine) {
        for (const auto& line : trailing) {
            session->onLine(session->id, line);
        }
    }
#else
    int inPipe[2] = {-1, -1};
    int outPipe[2] = {-1, -1};
    if (::pipe(inPipe) != 0 || ::pipe(outPipe) != 0) {
        if (inPipe[0] >= 0) {
            ::close(inPipe[0]);
            ::close(inPipe[1]);
        }
        if (outPipe[0] >= 0) {
            ::close(outPipe[0]);
            ::close(outPipe[1]);
        }
        std::lock_guard<std::mutex> lock(session->mutex);
        session->state = SessionState::FailedToStart;
        session->errorMessage = "Failed to create process pipes";
        return;
    }

    const std::string cwdStr = session->spec.workingDirectory.empty()
                                   ? std::string{}
                                   : session->spec.workingDirectory.string();
    std::vector<std::string> argStorage;
    argStorage.reserve(session->spec.args.size() + 1);
    argStorage.push_back(session->spec.executable);
    for (const auto& a : session->spec.args) argStorage.push_back(a);
    std::vector<char*> argv;
    argv.reserve(argStorage.size() + 1);
    for (auto& a : argStorage) argv.push_back(a.data());
    argv.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        ::close(outPipe[0]);
        ::close(outPipe[1]);
        std::lock_guard<std::mutex> lock(session->mutex);
        session->state = SessionState::FailedToStart;
        session->errorMessage = "fork failed";
        return;
    }
    if (pid == 0) {
        (void)::setpgid(0, 0);
        ::dup2(inPipe[0], STDIN_FILENO);
        ::dup2(outPipe[1], STDOUT_FILENO);
        ::dup2(outPipe[1], STDERR_FILENO);
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        ::close(outPipe[0]);
        ::close(outPipe[1]);
        if (!cwdStr.empty() && ::chdir(cwdStr.c_str()) != 0) _exit(127);
        ::execvp(argv[0], argv.data());
        _exit(127);
    }

    ::close(inPipe[0]);
    ::close(outPipe[1]);
    const int outFlags = ::fcntl(outPipe[0], F_GETFL, 0);
    if (outFlags >= 0) ::fcntl(outPipe[0], F_SETFL, outFlags | O_NONBLOCK);
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->posixPid = static_cast<int>(pid);
        session->stdinFd = inPipe[1];
        session->stdoutFd = outPipe[0];
        session->pid = static_cast<std::uint32_t>(pid);
        session->state = SessionState::Running;
    }

    auto publishOutput = [&](const char* data, std::size_t len) {
        std::vector<std::string> completed;
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            session->screen.feed(data, len);
            session->appendChunkLocked(data, len, completed);
        }
        if (session->onLine) {
            for (const auto& line : completed) {
                session->onLine(session->id, line);
            }
        }
    };

    char buffer[4096];
    auto drainAvailable = [&]() {
        for (;;) {
            const ssize_t n = ::read(outPipe[0], buffer, sizeof(buffer));
            if (n > 0) {
                publishOutput(buffer, static_cast<std::size_t>(n));
                continue;
            }
            if (n == 0) return;
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            return;
        }
    };

    bool exited = false;
    int status = 0;
    while (!exited) {
        struct pollfd pfd{outPipe[0], POLLIN, 0};
        const int pr = ::poll(&pfd, 1, 25);
        if (pr > 0 && pfd.revents != 0) {
            drainAvailable();
        }
        if (!exited) {
            int waitStatus = 0;
            const pid_t w = ::waitpid(pid, &waitStatus, WNOHANG);
            if (w == pid) {
                exited = true;
                status = waitStatus;
            } else if (w < 0 && errno == ECHILD) {
                exited = true;
                status = 0;
            }
        }
    }
    drainAvailable();

    int exitCode = 1;
    if (WIFEXITED(status)) {
        exitCode = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        exitCode = 128 + WTERMSIG(status);
    }

    std::vector<std::string> trailing;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (session->stdinFd >= 0) {
            ::close(session->stdinFd);
            session->stdinFd = -1;
        }
        if (session->stdoutFd >= 0) {
            ::close(session->stdoutFd);
            session->stdoutFd = -1;
        }
        session->posixPid = -1;
        if (!session->partialLine.empty()) {
            session->scrollback.push_back(session->partialLine);
            trailing.push_back(session->partialLine);
            session->partialLine.clear();
            while (session->scrollback.size() > session->spec.maxScrollbackLines) {
                session->scrollback.pop_front();
            }
        }
        session->exitCode = exitCode;
        session->state = SessionState::Exited;
    }
    if (session->onLine) {
        for (const auto& line : trailing) {
            session->onLine(session->id, line);
        }
    }
#endif
}

bool SessionManager::resize(std::uint64_t sessionId, int cols, int rows) {
    cols = std::clamp(cols, 20, 400);
    rows = std::clamp(rows, 5, 200);
    std::shared_ptr<Session> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(sessionId);
        if (it == sessions_.end()) return false;
        session = it->second;
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    if (session->screen.cols() == cols && session->screen.rows() == rows) return true;
    session->screen.resize(cols, rows);
#ifdef _WIN32
    if (session->pseudoConsole) {
        COORD size{};
        size.X = static_cast<SHORT>(cols);
        size.Y = static_cast<SHORT>(rows);
        ResizePseudoConsole(static_cast<HPCON>(session->pseudoConsole), size);
    }
#endif
    return true;
}

TerminalScreen::Snapshot SessionManager::screenSnapshot(std::uint64_t sessionId) const {
    std::shared_ptr<Session> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(sessionId);
        if (it == sessions_.end()) return {};
        session = it->second;
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    return session->screen.snapshot();
}

bool SessionManager::writeInput(std::uint64_t sessionId, const std::string& data) {
    std::shared_ptr<Session> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(sessionId);
        if (it == sessions_.end()) {
            return false;
        }
        session = it->second;
    }

#ifdef _WIN32
    void* handle = nullptr;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (!session->stdinWrite || session->state != SessionState::Running) {
            return false;
        }
        handle = session->stdinWrite;
    }
    DWORD written = 0;
    return WriteFile(static_cast<HANDLE>(handle),
                     data.data(),
                     static_cast<DWORD>(data.size()),
                     &written,
                     nullptr) != FALSE;
#else
    int fd = -1;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (session->stdinFd < 0 || session->state != SessionState::Running) {
            return false;
        }
        fd = session->stdinFd;
    }
    std::size_t written = 0;
    while (written < data.size()) {
        const ssize_t n = ::write(fd, data.data() + written, data.size() - written);
        if (n > 0) {
            written += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        return false;
    }
    return true;
#endif
}

bool SessionManager::terminate(std::uint64_t sessionId) {
    std::shared_ptr<Session> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(sessionId);
        if (it == sessions_.end()) {
            return false;
        }
        session = it->second;
    }

    session->stopRequested = true;
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(session->mutex);
    if (session->processHandle && session->state == SessionState::Running) {
        return TerminateProcess(static_cast<HANDLE>(session->processHandle), 1) != FALSE;
    }
    return false;
#else
    std::lock_guard<std::mutex> lock(session->mutex);
    if (session->posixPid > 0 && session->state == SessionState::Running) {
        const pid_t pid = static_cast<pid_t>(session->posixPid);
        if (::kill(-pid, SIGTERM) == 0) return true;
        if (::kill(pid, SIGTERM) == 0) return true;
    }
    return false;
#endif
}

bool SessionManager::waitForExit(std::uint64_t sessionId, std::chrono::milliseconds timeout) {
    std::shared_ptr<Session> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(sessionId);
        if (it == sessions_.end()) {
            return false;
        }
        session = it->second;
    }

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            if (session->state == SessionState::Exited || session->state == SessionState::FailedToStart) {
                return true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

void SessionManager::setPanelAttached(std::uint64_t sessionId, bool attached) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(sessionId);
    if (it != sessions_.end()) {
        std::lock_guard<std::mutex> sLock(it->second->mutex);
        it->second->attachedToPanel = attached;
    }
}

void SessionManager::removeExited(std::uint64_t sessionId) {
    std::shared_ptr<Session> toJoin;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(sessionId);
        if (it == sessions_.end()) {
            return;
        }
        std::lock_guard<std::mutex> sLock(it->second->mutex);
        if (it->second->state == SessionState::Exited || it->second->state == SessionState::FailedToStart) {
            toJoin = it->second;
            sessions_.erase(it);
        }
    }
    if (toJoin && toJoin->readerThread.joinable()) {
        toJoin->readerThread.join();
    }
}

SessionSnapshot SessionManager::snapshot(std::uint64_t sessionId) const {
    std::shared_ptr<Session> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = sessions_.find(sessionId);
        if (it == sessions_.end()) {
            return {};
        }
        session = it->second;
    }

    std::lock_guard<std::mutex> sLock(session->mutex);
    SessionSnapshot snap;
    snap.id = session->id;
    snap.label = session->spec.label;
    snap.kind = session->spec.kind;
    snap.state = session->state;
    snap.exitCode = session->exitCode;
    snap.pid = session->pid;
    snap.errorMessage = session->errorMessage;
    snap.attachedToPanel = session->attachedToPanel;
    snap.lines.assign(session->scrollback.begin(), session->scrollback.end());
    if (!session->partialLine.empty()) {
        snap.lines.push_back(session->partialLine);
    }
    return snap;
}

std::vector<SessionSnapshot> SessionManager::listSnapshots() const {
    std::vector<std::uint64_t> ids;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ids.reserve(sessions_.size());
        for (const auto& [id, sess] : sessions_) {
            ids.push_back(id);
        }
    }
    std::sort(ids.begin(), ids.end());
    std::vector<SessionSnapshot> out;
    out.reserve(ids.size());
    for (std::uint64_t id : ids) {
        out.push_back(snapshot(id));
    }
    return out;
}

std::vector<SessionSummary> SessionManager::listSessionSummaries() const {
    std::vector<SessionSummary> out;
    std::lock_guard<std::mutex> lock(mutex_);
    out.reserve(sessions_.size());
    for (const auto& [id, sess] : sessions_) {
        std::lock_guard<std::mutex> sLock(sess->mutex);
        out.push_back({sess->id, sess->spec.label, sess->spec.kind, sess->state, sess->exitCode});
    }
    std::sort(out.begin(), out.end(),
              [](const SessionSummary& a, const SessionSummary& b) { return a.id < b.id; });
    return out;
}

bool SessionManager::hasRunningSession() const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [id, sess] : sessions_) {
        std::lock_guard<std::mutex> sLock(sess->mutex);
        if (sess->state == SessionState::Running) return true;
    }
    return false;
}

std::vector<ShellProfile> SessionManager::discoverShellProfiles() {
    std::vector<ShellProfile> profiles;
#ifdef _WIN32
    profiles.push_back({"PowerShell", "powershell.exe", {"-NoLogo"}});
    profiles.push_back({"CMD", "cmd.exe", {}});
    if (fileExists("C:\\Program Files\\PowerShell\\7\\pwsh.exe")) {
        profiles.push_back({"PowerShell 7", "C:\\Program Files\\PowerShell\\7\\pwsh.exe", {"-NoLogo"}});
    }
    if (fileExists("C:\\Program Files\\Git\\bin\\bash.exe")) {
        profiles.push_back({"Git Bash", "C:\\Program Files\\Git\\bin\\bash.exe", {"--login", "-i"}});
    }
    if (fileExists("C:\\Windows\\System32\\wsl.exe")) {
        profiles.push_back({"WSL", "C:\\Windows\\System32\\wsl.exe", {}});
    }
#else
    profiles.push_back({"Shell", "/bin/sh", {}});
#endif
    return profiles;
}

} // namespace zd::process
