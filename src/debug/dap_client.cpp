// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "debug/dap_client.hpp"

#include <cstdlib>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::debug {

namespace {

using json = nlohmann::json;

#ifdef _WIN32
std::wstring utf8ToWide(const std::string& input) {
    if (input.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), out.data(), needed);
    return out;
}

std::wstring buildCmdLine(const std::string& exe, const std::vector<std::string>& args) {
    auto quote = [](const std::string& s) {
        std::wstring w = utf8ToWide(s);
        if (w.find_first_of(L" \t\"") == std::wstring::npos && !w.empty()) return w;
        return L"\"" + w + L"\"";
    };
    std::wstring out = quote(exe);
    for (const auto& a : args) {
        out.push_back(L' ');
        out += quote(a);
    }
    return out;
}
#endif

} // namespace

DapClient::DapClient() = default;

DapClient::~DapClient() {
    stopAdapter();
}

std::string DapClient::encodeFrame(const json& payload) {
    const std::string body = payload.dump();
    std::ostringstream oss;
    oss << "Content-Length: " << body.size() << "\r\n\r\n" << body;
    return oss.str();
}

std::vector<json> DapClient::decodeFrames(std::string& buffer, std::string* errorOut) {
    std::vector<json> messages;
    while (true) {
        const std::size_t headerEnd = buffer.find("\r\n\r\n");
        if (headerEnd == std::string::npos) {
            break;
        }

        const std::string header = buffer.substr(0, headerEnd);
        std::size_t contentLength = 0;
        bool foundLength = false;

        std::istringstream hs(header);
        std::string line;
        while (std::getline(hs, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            const std::string prefix = "Content-Length:";
            if (line.size() >= prefix.size() && line.compare(0, prefix.size(), prefix) == 0) {
                const char* numStart = line.c_str() + prefix.size();
                char* endPtr = nullptr;
                const unsigned long long val = std::strtoull(numStart, &endPtr, 10);
                if (endPtr == numStart) {
                    if (errorOut) *errorOut = "Invalid Content-Length header";
                    buffer.erase(0, headerEnd + 4);
                    return messages;
                }
                contentLength = static_cast<std::size_t>(val);
                foundLength = true;
            }
        }

        if (!foundLength) {
            if (errorOut) *errorOut = "Missing Content-Length header";
            buffer.erase(0, headerEnd + 4);
            continue;
        }

        const std::size_t bodyStart = headerEnd + 4;
        if (buffer.size() - bodyStart < contentLength) {
            break; // Wait for more bytes
        }

        const std::string body = buffer.substr(bodyStart, contentLength);
        buffer.erase(0, bodyStart + contentLength);

        try {
            messages.push_back(json::parse(body));
        } catch (const std::exception& ex) {
            if (errorOut) *errorOut = std::string("Malformed DAP JSON: ") + ex.what();
        }
    }
    return messages;
}

void DapClient::setEventCallback(EventCallback cb) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    onEvent_ = std::move(cb);
}

bool DapClient::launchAdapter(const std::string& adapterExecutable,
                              const std::vector<std::string>& args,
                              const std::filesystem::path& workingDirectory) {
    stopAdapter();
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
        lastError_ = "Failed to create stdio pipes for DAP adapter";
        return false;
    }

    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inRead;
    si.hStdOutput = outWrite;
    si.hStdError = outWrite;

    PROCESS_INFORMATION pi{};
    std::wstring cmdLine = buildCmdLine(adapterExecutable, args);
    std::wstring cwd = workingDirectory.empty() ? std::wstring{} : workingDirectory.wstring();

    const BOOL ok = CreateProcessW(nullptr,
                                   cmdLine.data(),
                                   nullptr,
                                   nullptr,
                                   TRUE,
                                   CREATE_NO_WINDOW,
                                   nullptr,
                                   cwd.empty() ? nullptr : cwd.c_str(),
                                   &si,
                                   &pi);
    CloseHandle(outWrite);
    CloseHandle(inRead);

    if (!ok) {
        const DWORD err = GetLastError();
        CloseHandle(outRead);
        CloseHandle(inWrite);
        lastError_ = "Failed to launch DAP adapter '" + adapterExecutable + "' (error " + std::to_string(err) + ")";
        return false;
    }

    processHandle_ = pi.hProcess;
    threadHandle_ = pi.hThread;
    stdinWrite_ = inWrite;
    stdoutRead_ = outRead;
    running_ = true;
    lastError_.clear();
    readerThread_ = std::thread([this]() { readerLoop(); });
    return true;
#else
    (void)adapterExecutable;
    (void)args;
    (void)workingDirectory;
    lastError_ = "POSIX DAP transport pending Linux/macOS pass";
    return false;
#endif
}

void DapClient::stopAdapter() {
    const bool wasRunning = running_.exchange(false);
#ifdef _WIN32
    if (processHandle_) {
        TerminateProcess(static_cast<HANDLE>(processHandle_), 0);
    }
    if (readerThread_.joinable()) {
        readerThread_.join();
    }
    std::lock_guard<std::mutex> lock(writeMutex_);
    if (stdinWrite_) { CloseHandle(static_cast<HANDLE>(stdinWrite_)); stdinWrite_ = nullptr; }
    if (stdoutRead_) { CloseHandle(static_cast<HANDLE>(stdoutRead_)); stdoutRead_ = nullptr; }
    if (threadHandle_) { CloseHandle(static_cast<HANDLE>(threadHandle_)); threadHandle_ = nullptr; }
    if (processHandle_) { CloseHandle(static_cast<HANDLE>(processHandle_)); processHandle_ = nullptr; }
#else
    (void)wasRunning;
    if (readerThread_.joinable()) {
        readerThread_.join();
    }
#endif
    (void)wasRunning;
    std::lock_guard<std::mutex> stateLock(stateMutex_);
    pending_.clear();
}

void DapClient::readerLoop() {
#ifdef _WIN32
    std::string buffer;
    char chunk[4096];
    DWORD bytesRead = 0;
    while (running_.load() && stdoutRead_ &&
           ReadFile(static_cast<HANDLE>(stdoutRead_), chunk, sizeof(chunk), &bytesRead, nullptr) &&
           bytesRead > 0) {
        buffer.append(chunk, bytesRead);
        std::string err;
        auto msgs = decodeFrames(buffer, &err);
        for (const auto& msg : msgs) {
            dispatchMessage(msg);
        }
    }
    running_ = false;
#endif
}

void DapClient::dispatchMessage(const json& msg) {
    const std::string type = msg.value("type", std::string{});
    if (type == "response") {
        const int reqSeq = msg.value("request_seq", 0);
        ResponseCallback cb;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            auto it = pending_.find(reqSeq);
            if (it != pending_.end()) {
                cb = std::move(it->second);
                pending_.erase(it);
            }
        }
        if (cb) {
            cb(msg.value("success", false), msg);
        }
    } else if (type == "event") {
        EventCallback cb;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            cb = onEvent_;
        }
        if (cb) {
            cb(msg.value("event", std::string{}), msg.value("body", json::object()));
        }
    }
}

int DapClient::sendRequest(const std::string& command,
                           const json& arguments,
                           ResponseCallback onResponse) {
    if (!running_.load()) {
        return 0;
    }
    const int seq = nextSeq_.fetch_add(1);
    json req = {
        {"seq", seq},
        {"type", "request"},
        {"command", command},
        {"arguments", arguments.is_null() ? json::object() : arguments},
    };
    if (onResponse) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        pending_[seq] = std::move(onResponse);
    }

    const std::string frame = encodeFrame(req);
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(writeMutex_);
    if (!stdinWrite_) {
        return 0;
    }
    DWORD written = 0;
    if (!WriteFile(static_cast<HANDLE>(stdinWrite_), frame.data(), static_cast<DWORD>(frame.size()), &written, nullptr)) {
        lastError_ = "WriteFile failed sending DAP request " + command;
        return 0;
    }
    return seq;
#else
    (void)frame;
    return 0;
#endif
}

int DapClient::initialize(const std::string& clientId) {
    return sendRequest("initialize", {
        {"clientID", clientId},
        {"clientName", "ZeroDeaths"},
        {"adapterID", "lldb-dap"},
        {"linesStartAt1", true},
        {"columnsStartAt1", true},
        {"pathFormat", "path"},
    });
}

int DapClient::launchProgram(const std::filesystem::path& program,
                             const std::vector<std::string>& args,
                             const std::filesystem::path& cwd) {
    return sendRequest("launch", {
        {"program", program.string()},
        {"args", args},
        {"cwd", cwd.empty() ? program.parent_path().string() : cwd.string()},
        {"stopOnEntry", false},
    });
}

int DapClient::setBreakpoints(const std::string& file, const std::vector<Breakpoint>& bps) {
    json bpArr = json::array();
    for (const auto& bp : bps) {
        json entry = {{"line", bp.line}};
        if (!bp.condition.empty()) {
            entry["condition"] = bp.condition;
        }
        bpArr.push_back(std::move(entry));
    }
    return sendRequest("setBreakpoints", {
        {"source", {{"path", file}}},
        {"breakpoints", std::move(bpArr)},
    });
}

int DapClient::configurationDone() {
    return sendRequest("configurationDone", json::object());
}

int DapClient::continueExecution(std::int64_t threadId) {
    return sendRequest("continue", {{"threadId", threadId}});
}

int DapClient::stepOver(std::int64_t threadId) {
    return sendRequest("next", {{"threadId", threadId}});
}

int DapClient::stepInto(std::int64_t threadId) {
    return sendRequest("stepIn", {{"threadId", threadId}});
}

int DapClient::requestThreads(ResponseCallback onResponse) {
    return sendRequest("threads", json::object(), std::move(onResponse));
}

int DapClient::requestStackTrace(std::int64_t threadId, ResponseCallback onResponse) {
    return sendRequest("stackTrace", {{"threadId", threadId}}, std::move(onResponse));
}

int DapClient::disconnect(bool terminateDebuggee) {
    return sendRequest("disconnect", {{"terminateDebuggee", terminateDebuggee}});
}

} // namespace zd::debug
