// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#else
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#endif

namespace zd::util {

struct ProcessCaptureResult {
    bool started = false;
    bool timedOut = false;
    int exitCode = -1;
    std::string stdoutText;
    std::string stderrText;
};

#ifdef _WIN32

inline std::wstring utf8ToWide(std::string_view input) {
    if (input.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), out.data(), needed);
    return out;
}

inline std::wstring quoteWindowsArg(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    const bool needsQuotes = arg.find_first_of(L" \t\"") != std::wstring::npos;
    if (!needsQuotes) return arg;
    std::wstring out;
    out.push_back(L'"');
    std::size_t backslashes = 0;
    for (wchar_t ch : arg) {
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

inline std::wstring quoteWindowsArg(const std::string& arg) {
    return quoteWindowsArg(utf8ToWide(arg));
}

inline std::wstring buildWindowsCommandLine(const std::string& exe,
                                            const std::vector<std::string>& args) {
    std::wstring cmd = quoteWindowsArg(exe);
    for (const auto& a : args) {
        cmd.push_back(L' ');
        cmd += quoteWindowsArg(a);
    }
    return cmd;
}

inline ProcessCaptureResult runProcessCapture(const std::wstring& commandLine,
                                              const std::filesystem::path& cwd,
                                              unsigned long timeoutMs = 20000,
                                              std::size_t maxOutputBytes = 8u * 1024u * 1024u) {
    ProcessCaptureResult res;
    if (commandLine.empty()) {
        res.stderrText = "Command line is empty.";
        return res;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outR = nullptr, outW = nullptr;
    HANDLE errR = nullptr, errW = nullptr;
    if (!CreatePipe(&outR, &outW, &sa, 0)) {
        res.stderrText = "Failed to create stdout pipe.";
        return res;
    }
    if (!CreatePipe(&errR, &errW, &sa, 0)) {
        CloseHandle(outR);
        CloseHandle(outW);
        res.stderrText = "Failed to create stderr pipe.";
        return res;
    }
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = outW;
    si.hStdError = errW;
    si.hStdInput = nullptr;

    std::wstring wcwd = cwd.empty() ? std::wstring{} : cwd.wstring();
    std::vector<wchar_t> mutableCmd(commandLine.begin(), commandLine.end());
    mutableCmd.push_back(L'\0');

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr,
                                   wcwd.empty() ? nullptr : wcwd.c_str(), &si, &pi);
    CloseHandle(outW);
    CloseHandle(errW);
    if (!ok) {
        CloseHandle(outR);
        CloseHandle(errR);
        res.stderrText = "Failed to spawn process.";
        return res;
    }
    res.started = true;

    struct Shared {
        std::mutex m;
        std::string out;
        std::string err;
    };
    auto shared = std::make_shared<Shared>();
    auto reader = [maxOutputBytes](HANDLE h, Shared& s, std::string* dst) {
        char buf[4096];
        DWORD n = 0;
        while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) {
            std::lock_guard<std::mutex> lk(s.m);
            if (dst->size() < maxOutputBytes) {
                const std::size_t room = maxOutputBytes - dst->size();
                dst->append(buf, std::min<std::size_t>(n, room));
            }
        }
    };
    std::thread outThread(reader, outR, std::ref(*shared), &shared->out);
    std::thread errThread(reader, errR, std::ref(*shared), &shared->err);
    (void)outThread;
    (void)errThread;
    // Reader threads capture raw pipe handles; read pipes concurrently to avoid
    // child deadlock when output fills the pipe buffer, then wait with timeout.
    const DWORD startTick = GetTickCount();
    bool exited = false;
    while (true) {
        const DWORD waitRes = WaitForSingleObject(pi.hProcess, 35);
        if (waitRes == WAIT_OBJECT_0) {
            exited = true;
            break;
        }
        if (GetTickCount() - startTick > timeoutMs) {
            res.timedOut = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 2000);
            break;
        }
    }

    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    res.exitCode = static_cast<int>(code);

    // Give reader threads a chance to drain after exit.
    outThread.join();
    errThread.join();
    CloseHandle(outR);
    CloseHandle(errR);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    {
        std::lock_guard<std::mutex> lk(shared->m);
        res.stdoutText = std::move(shared->out);
        res.stderrText = std::move(shared->err);
    }
    if (res.timedOut) {
        if (!res.stderrText.empty()) res.stderrText += "\n";
        res.stderrText += exited ? "" : "Process timed out.";
    }
    return res;
}

inline ProcessCaptureResult runProcessCapture(const std::string& exe,
                                              const std::vector<std::string>& args,
                                              const std::filesystem::path& cwd,
                                              unsigned long timeoutMs = 20000,
                                              std::size_t maxOutputBytes = 8u * 1024u * 1024u) {
    return runProcessCapture(buildWindowsCommandLine(exe, args), cwd, timeoutMs, maxOutputBytes);
}

#else // !_WIN32

inline ProcessCaptureResult runProcessCapture(const std::string& exe,
                                              const std::vector<std::string>& args,
                                              const std::filesystem::path& cwd,
                                              unsigned long timeoutMs = 20000,
                                              std::size_t maxOutputBytes = 8u * 1024u * 1024u) {
    ProcessCaptureResult res;
    if (exe.empty()) {
        res.stderrText = "Executable is empty.";
        return res;
    }

    int outPipe[2] = {-1, -1};
    int errPipe[2] = {-1, -1};
    if (::pipe(outPipe) != 0) {
        res.stderrText = "Failed to create stdout pipe.";
        return res;
    }
    if (::pipe(errPipe) != 0) {
        ::close(outPipe[0]);
        ::close(outPipe[1]);
        res.stderrText = "Failed to create stderr pipe.";
        return res;
    }
    const int devNull = ::open("/dev/null", O_RDONLY);

    const std::string cwdStr = cwd.empty() ? std::string{} : cwd.string();
    std::vector<std::string> argStorage;
    argStorage.reserve(args.size() + 1);
    argStorage.push_back(exe);
    for (const auto& a : args) argStorage.push_back(a);
    std::vector<char*> argv;
    argv.reserve(argStorage.size() + 1);
    for (auto& a : argStorage) argv.push_back(a.data());
    argv.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(outPipe[0]);
        ::close(outPipe[1]);
        ::close(errPipe[0]);
        ::close(errPipe[1]);
        if (devNull >= 0) ::close(devNull);
        res.stderrText = "Failed to fork process.";
        return res;
    }
    if (pid == 0) {
        (void)::setpgid(0, 0);
        if (devNull >= 0) {
            ::dup2(devNull, STDIN_FILENO);
            ::close(devNull);
        }
        ::dup2(outPipe[1], STDOUT_FILENO);
        ::dup2(errPipe[1], STDERR_FILENO);
        ::close(outPipe[0]);
        ::close(outPipe[1]);
        ::close(errPipe[0]);
        ::close(errPipe[1]);
        if (!cwdStr.empty() && ::chdir(cwdStr.c_str()) != 0) _exit(127);
        ::execvp(argv[0], argv.data());
        _exit(127);
    }

    res.started = true;
    ::close(outPipe[1]);
    ::close(errPipe[1]);
    if (devNull >= 0) ::close(devNull);

    const int outFlags = ::fcntl(outPipe[0], F_GETFL, 0);
    if (outFlags >= 0) ::fcntl(outPipe[0], F_SETFL, outFlags | O_NONBLOCK);
    const int errFlags = ::fcntl(errPipe[0], F_GETFL, 0);
    if (errFlags >= 0) ::fcntl(errPipe[0], F_SETFL, errFlags | O_NONBLOCK);

    auto drain = [maxOutputBytes](int fd, std::string& dst, bool& openFlag) {
        char buf[4096];
        for (;;) {
            const ssize_t n = ::read(fd, buf, sizeof(buf));
            if (n > 0) {
                if (dst.size() < maxOutputBytes) {
                    const std::size_t room = maxOutputBytes - dst.size();
                    dst.append(buf, std::min<std::size_t>(static_cast<std::size_t>(n), room));
                }
                continue;
            }
            if (n == 0) {
                openFlag = false;
                ::close(fd);
                return;
            }
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            openFlag = false;
            ::close(fd);
            return;
        }
    };

    bool outOpen = true;
    bool errOpen = true;
    bool exited = false;
    int status = 0;
    const auto start = std::chrono::steady_clock::now();
    while (!(exited && !outOpen && !errOpen)) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - start)
                                 .count();
        if (elapsed > static_cast<long long>(timeoutMs)) {
            res.timedOut = true;
            break;
        }

        struct pollfd pfds[2];
        nfds_t nfds = 0;
        int outIdx = -1;
        int errIdx = -1;
        if (outOpen) {
            pfds[nfds] = {outPipe[0], POLLIN, 0};
            outIdx = static_cast<int>(nfds++);
        }
        if (errOpen) {
            pfds[nfds] = {errPipe[0], POLLIN, 0};
            errIdx = static_cast<int>(nfds++);
        }
        if (nfds > 0) {
            const int pr = ::poll(pfds, nfds, 35);
            if (pr > 0) {
                if (outOpen && outIdx >= 0 && pfds[outIdx].revents != 0) {
                    drain(outPipe[0], res.stdoutText, outOpen);
                }
                if (errOpen && errIdx >= 0 && pfds[errIdx].revents != 0) {
                    drain(errPipe[0], res.stderrText, errOpen);
                }
            }
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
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

    if (res.timedOut) {
        if (!exited) {
            (void)::kill(-pid, SIGKILL);
            (void)::kill(pid, SIGKILL);
            int waitStatus = 0;
            if (::waitpid(pid, &waitStatus, 0) == pid) {
                exited = true;
                status = waitStatus;
            }
        }
    } else if (!exited) {
        int waitStatus = 0;
        if (::waitpid(pid, &waitStatus, 0) == pid) {
            exited = true;
            status = waitStatus;
        }
    }
    if (outOpen) ::close(outPipe[0]);
    if (errOpen) ::close(errPipe[0]);

    if (exited) {
        if (WIFEXITED(status)) {
            res.exitCode = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            res.exitCode = 128 + WTERMSIG(status);
        }
    }
    if (res.timedOut) {
        if (!res.stderrText.empty()) res.stderrText += "\n";
        res.stderrText += "Process timed out.";
    }
    return res;
}

#endif // _WIN32

} // namespace zd::util
