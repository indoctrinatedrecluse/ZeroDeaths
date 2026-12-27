// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "debug/dap_client.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <csignal>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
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

// LLVM's Windows liblldb.dll delay-loads python3.dll. If python3.dll isn't
// already on PATH, locate an installed Python runtime dir and prepend it to
// the child adapter's environment block so launching ZeroDeaths.exe directly
// (without a wrapper script) still debugs reliably.
std::wstring findPythonDllDir() {
    wchar_t foundBuf[MAX_PATH]{};
    if (SearchPathW(nullptr, L"python3.dll", nullptr, MAX_PATH, foundBuf, nullptr) > 0) {
        return {};
    }

    std::vector<std::filesystem::path> roots;
    if (const wchar_t* localAppData = _wgetenv(L"LOCALAPPDATA")) {
        roots.push_back(std::filesystem::path(localAppData) / L"Python");
        roots.push_back(std::filesystem::path(localAppData) / L"Programs" / L"Python");
    }
    if (const wchar_t* progFiles = _wgetenv(L"ProgramFiles")) {
        roots.push_back(std::filesystem::path(progFiles));
    }

    std::vector<std::filesystem::path> candidates;
    std::error_code ec;
    for (const auto& root : roots) {
        if (!std::filesystem::exists(root, ec)) continue;
        for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
            if (!entry.is_directory(ec)) continue;
            const auto name = entry.path().filename().wstring();
            if (name.rfind(L"pythoncore-", 0) == 0 || name.rfind(L"Python", 0) == 0) {
                if (std::filesystem::exists(entry.path() / L"python3.dll", ec)) {
                    candidates.push_back(entry.path());
                }
            }
        }
    }
    if (candidates.empty()) {
        return {};
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const std::filesystem::path& a, const std::filesystem::path& b) {
                  return a.filename().wstring() > b.filename().wstring();
              });
    return candidates.front().wstring();
}

std::vector<wchar_t> buildChildEnvWithPrependedPath(const std::wstring& extraDir) {
    if (extraDir.empty()) return {};
    LPWCH rawEnv = GetEnvironmentStringsW();
    if (!rawEnv) return {};

    std::vector<wchar_t> block;
    bool updatedPath = false;
    const wchar_t* p = rawEnv;
    while (*p != L'\0') {
        std::wstring entry(p);
        p += entry.size() + 1;
        if (!updatedPath && entry.size() >= 5 && _wcsnicmp(entry.c_str(), L"PATH=", 5) == 0) {
            entry = L"PATH=" + extraDir + L";" + entry.substr(5);
            updatedPath = true;
        }
        block.insert(block.end(), entry.begin(), entry.end());
        block.push_back(L'\0');
    }
    if (!updatedPath) {
        const std::wstring pathEntry = L"PATH=" + extraDir;
        block.insert(block.end(), pathEntry.begin(), pathEntry.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    FreeEnvironmentStringsW(rawEnv);
    return block;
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
            if (buffer.size() > 1024 * 1024) buffer.clear();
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
                constexpr unsigned long long kMaxDapFrame = 64ull * 1024ull * 1024ull;
                if (val > kMaxDapFrame) {
                    if (errorOut) *errorOut = "DAP Content-Length exceeds 64 MiB limit";
                    buffer.erase(0, headerEnd + 4);
                    continue;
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
            break;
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

json DapClient::buildSetBreakpointsArgs(const std::string& file, const std::vector<Breakpoint>& bps) {
    json bpArr = json::array();
    for (const auto& bp : bps) {
        if (!bp.enabled) {
            continue;
        }
        json entry = {{"line", bp.line}};
        if (!bp.condition.empty()) {
            entry["condition"] = bp.condition;
        }
        bpArr.push_back(std::move(entry));
    }
    return {
        {"source", {{"path", file}}},
        {"breakpoints", std::move(bpArr)},
    };
}

std::vector<ThreadInfo> DapClient::parseThreadsResponse(const json& response) {
    std::vector<ThreadInfo> out;
    if (!response.is_object() || !response.contains("body") || !response["body"].is_object()) {
        return out;
    }
    const auto& body = response["body"];
    if (!body.contains("threads") || !body["threads"].is_array()) {
        return out;
    }
    for (const auto& t : body["threads"]) {
        if (!t.is_object()) continue;
        ThreadInfo info;
        info.id = t.value("id", static_cast<std::int64_t>(0));
        info.name = t.value("name", "Thread " + std::to_string(info.id));
        out.push_back(std::move(info));
    }
    return out;
}

std::vector<StackFrameInfo> DapClient::parseStackTraceResponse(const json& response) {
    std::vector<StackFrameInfo> out;
    if (!response.is_object() || !response.contains("body") || !response["body"].is_object()) {
        return out;
    }
    const auto& body = response["body"];
    if (!body.contains("stackFrames") || !body["stackFrames"].is_array()) {
        return out;
    }
    for (const auto& f : body["stackFrames"]) {
        if (!f.is_object()) continue;
        StackFrameInfo sf;
        sf.id = f.value("id", static_cast<std::int64_t>(0));
        sf.name = f.value("name", std::string{"<frame>"});
        sf.line = f.value("line", 0);
        sf.column = f.value("column", 1);
        if (f.contains("source") && f["source"].is_object()) {
            sf.sourcePath = f["source"].value("path", f["source"].value("name", std::string{}));
        }
        out.push_back(std::move(sf));
    }
    return out;
}

std::vector<ScopeInfo> DapClient::parseScopesResponse(const json& response) {
    std::vector<ScopeInfo> out;
    if (!response.is_object() || !response.contains("body") || !response["body"].is_object()) {
        return out;
    }
    const auto& body = response["body"];
    if (!body.contains("scopes") || !body["scopes"].is_array()) {
        return out;
    }
    for (const auto& s : body["scopes"]) {
        if (!s.is_object()) continue;
        ScopeInfo si;
        si.name = s.value("name", std::string{"Scope"});
        si.variablesReference = s.value("variablesReference", static_cast<std::int64_t>(0));
        si.expensive = s.value("expensive", false);
        out.push_back(std::move(si));
    }
    return out;
}

std::vector<VariableInfo> DapClient::parseVariablesResponse(const json& response) {
    std::vector<VariableInfo> out;
    if (!response.is_object() || !response.contains("body") || !response["body"].is_object()) {
        return out;
    }
    const auto& body = response["body"];
    if (!body.contains("variables") || !body["variables"].is_array()) {
        return out;
    }
    for (const auto& v : body["variables"]) {
        if (!v.is_object()) continue;
        VariableInfo vi;
        vi.name = v.value("name", std::string{});
        vi.value = v.value("value", std::string{});
        vi.type = v.value("type", std::string{});
        vi.variablesReference = v.value("variablesReference", static_cast<std::int64_t>(0));
        out.push_back(std::move(vi));
    }
    return out;
}

WatchEntry DapClient::parseEvaluateResponse(const std::string& expression,
                                            bool success,
                                            const json& response) {
    WatchEntry entry;
    entry.expression = expression;
    if (!success) {
        entry.error = true;
        entry.value = response.value("message", std::string{"<error>"});
        return entry;
    }
    if (response.is_object() && response.contains("body") && response["body"].is_object()) {
        const auto& body = response["body"];
        entry.value = body.value("result", std::string{});
        entry.type = body.value("type", std::string{});
    }
    return entry;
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
    const std::wstring pyDir = findPythonDllDir();
    std::vector<wchar_t> envBlock = buildChildEnvWithPrependedPath(pyDir);
    const DWORD flags = CREATE_NO_WINDOW | (envBlock.empty() ? 0 : CREATE_UNICODE_ENVIRONMENT);

    const BOOL ok = CreateProcessW(nullptr,
                                   cmdLine.data(),
                                   nullptr,
                                   nullptr,
                                   TRUE,
                                   flags,
                                   envBlock.empty() ? nullptr : envBlock.data(),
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
    int inPipe[2] = {-1, -1};
    int outPipe[2] = {-1, -1};
    if (pipe(inPipe) != 0 || pipe(outPipe) != 0) {
        if (inPipe[0] >= 0) { close(inPipe[0]); close(inPipe[1]); }
        if (outPipe[0] >= 0) { close(outPipe[0]); close(outPipe[1]); }
        lastError_ = "Failed to create stdio pipes for POSIX DAP adapter";
        return false;
    }
    const pid_t pid = fork();
    if (pid < 0) {
        close(inPipe[0]); close(inPipe[1]);
        close(outPipe[0]); close(outPipe[1]);
        lastError_ = "fork() failed launching DAP adapter";
        return false;
    }
    if (pid == 0) {
        dup2(inPipe[0], STDIN_FILENO);
        dup2(outPipe[1], STDOUT_FILENO);
        dup2(outPipe[1], STDERR_FILENO);
        close(inPipe[0]); close(inPipe[1]);
        close(outPipe[0]); close(outPipe[1]);
        if (!workingDirectory.empty()) {
            (void)chdir(workingDirectory.c_str());
        }
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(adapterExecutable.c_str()));
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp(adapterExecutable.c_str(), argv.data());
        _exit(127);
    }
    close(inPipe[0]);
    close(outPipe[1]);
    posixPid_ = static_cast<int>(pid);
    posixStdinWrite_ = inPipe[1];
    posixStdoutRead_ = outPipe[0];
    running_ = true;
    lastError_.clear();
    readerThread_ = std::thread([this]() { readerLoop(); });
    return true;
#endif
}

void DapClient::stopAdapter() {
    running_.store(false);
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
    if (posixPid_ > 0) {
        kill(static_cast<pid_t>(posixPid_), SIGTERM);
        int status = 0;
        waitpid(static_cast<pid_t>(posixPid_), &status, 0);
        posixPid_ = -1;
    }
    if (readerThread_.joinable()) {
        readerThread_.join();
    }
    std::lock_guard<std::mutex> lock(writeMutex_);
    if (posixStdinWrite_ >= 0) { close(posixStdinWrite_); posixStdinWrite_ = -1; }
    if (posixStdoutRead_ >= 0) { close(posixStdoutRead_); posixStdoutRead_ = -1; }
#endif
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
            try {
                dispatchMessage(msg);
            } catch (...) {
                // A malformed adapter message must not terminate the reader thread.
            }
        }
    }
    running_ = false;
#else
    std::string buffer;
    char chunk[4096];
    while (running_.load() && posixStdoutRead_ >= 0) {
        const ssize_t n = read(posixStdoutRead_, chunk, sizeof(chunk));
        if (n <= 0) break;
        buffer.append(chunk, static_cast<std::size_t>(n));
        std::string err;
        auto msgs = decodeFrames(buffer, &err);
        for (const auto& msg : msgs) {
            try {
                dispatchMessage(msg);
            } catch (...) {
                // A malformed adapter message must not terminate the reader thread.
            }
        }
    }
    running_ = false;
#endif
}

void DapClient::dispatchMessage(const json& msg) {
    if (!msg.is_object()) return;
    const std::string type = (msg.contains("type") && msg["type"].is_string())
                                 ? msg["type"].get<std::string>() : std::string{};
    if (type == "response") {
        const int reqSeq = (msg.contains("request_seq") && msg["request_seq"].is_number_integer())
                               ? msg["request_seq"].get<int>() : 0;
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
            const bool success = (msg.contains("success") && msg["success"].is_boolean())
                                     ? msg["success"].get<bool>() : false;
            try {
                cb(success, msg);
            } catch (...) {
            }
        }
    } else if (type == "event") {
        EventCallback cb;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            cb = onEvent_;
        }
        if (cb) {
            const std::string eventName = (msg.contains("event") && msg["event"].is_string())
                                              ? msg["event"].get<std::string>() : std::string{};
            const json body = (msg.contains("body") && msg["body"].is_object())
                                  ? msg["body"] : json::object();
            try {
                cb(eventName, body);
            } catch (...) {
            }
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
    std::lock_guard<std::mutex> lock(writeMutex_);
    if (posixStdinWrite_ < 0) return 0;
    const ssize_t written = write(posixStdinWrite_, frame.data(), frame.size());
    if (written < 0) {
        lastError_ = "write() failed sending DAP request " + command;
        return 0;
    }
    return seq;
#endif
}

int DapClient::initialize(const std::string& clientId, ResponseCallback onResponse) {
    return sendRequest("initialize", {
        {"clientID", clientId},
        {"clientName", "Zero Deaths"},
        {"adapterID", "lldb-dap"},
        {"linesStartAt1", true},
        {"columnsStartAt1", true},
        {"pathFormat", "path"},
    }, std::move(onResponse));
}

int DapClient::launchProgram(const std::filesystem::path& program,
                             const std::vector<std::string>& args,
                             const std::filesystem::path& cwd,
                             bool stopOnEntry,
                             ResponseCallback onResponse) {
    return sendRequest("launch", {
        {"program", program.string()},
        {"args", args},
        {"cwd", cwd.empty() ? program.parent_path().string() : cwd.string()},
        {"stopOnEntry", stopOnEntry},
    }, std::move(onResponse));
}

int DapClient::setBreakpoints(const std::string& file,
                              const std::vector<Breakpoint>& bps,
                              ResponseCallback onResponse) {
    return sendRequest("setBreakpoints", buildSetBreakpointsArgs(file, bps), std::move(onResponse));
}

int DapClient::configurationDone(ResponseCallback onResponse) {
    return sendRequest("configurationDone", json::object(), std::move(onResponse));
}

int DapClient::continueExecution(std::int64_t threadId) {
    return sendRequest("continue", {{"threadId", threadId}});
}

int DapClient::pause(std::int64_t threadId) {
    return sendRequest("pause", {{"threadId", threadId}});
}

int DapClient::stepOver(std::int64_t threadId) {
    return sendRequest("next", {{"threadId", threadId}});
}

int DapClient::stepInto(std::int64_t threadId) {
    return sendRequest("stepIn", {{"threadId", threadId}});
}

int DapClient::stepOut(std::int64_t threadId) {
    return sendRequest("stepOut", {{"threadId", threadId}});
}

int DapClient::requestThreads(ResponseCallback onResponse) {
    return sendRequest("threads", json::object(), std::move(onResponse));
}

int DapClient::requestStackTrace(std::int64_t threadId, ResponseCallback onResponse, int levels) {
    return sendRequest("stackTrace", {{"threadId", threadId}, {"levels", levels}}, std::move(onResponse));
}

int DapClient::requestScopes(std::int64_t frameId, ResponseCallback onResponse) {
    return sendRequest("scopes", {{"frameId", frameId}}, std::move(onResponse));
}

int DapClient::requestVariables(std::int64_t variablesReference, ResponseCallback onResponse) {
    return sendRequest("variables", {{"variablesReference", variablesReference}}, std::move(onResponse));
}

int DapClient::evaluateExpression(const std::string& expression,
                                  std::int64_t frameId,
                                  const std::string& context,
                                  ResponseCallback onResponse) {
    json args = {{"expression", expression}, {"context", context}};
    if (frameId > 0) {
        args["frameId"] = frameId;
    }
    return sendRequest("evaluate", std::move(args), std::move(onResponse));
}

int DapClient::disconnect(bool terminateDebuggee) {
    return sendRequest("disconnect", {{"terminateDebuggee", terminateDebuggee}});
}

} // namespace zd::debug
