// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ai/acp_session.hpp"
#include "core/version.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::ai {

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
        if (!w.empty() && w.find_first_of(L" \t\"") == std::wstring::npos) return w;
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

const char* approvalStateLabel(ApprovalState state) {
    switch (state) {
    case ApprovalState::Pending: return "Pending";
    case ApprovalState::Approved: return "Approved";
    case ApprovalState::Denied: return "Denied";
    }
    return "Pending";
}

AgentSessionInfo AcpSessionManager::createSession(const std::string& agentName,
                                                  const std::filesystem::path& isolatedWorkspace) {
    AgentSessionInfo info;
    info.sessionId = "acp-" + std::to_string(nextSessionNum_++);
    info.agentName = agentName;
    info.isolatedWorkspace = isolatedWorkspace;
    info.active = true;
    sessions_.push_back(info);
    return info;
}

ApprovalRequest AcpSessionManager::requestApproval(const std::string& sessionId,
                                                   const std::string& actionKind,
                                                   const std::string& summary,
                                                   const std::string& commandOrPath) {
    ApprovalRequest req;
    req.id = nextApprovalId_++;
    req.sessionId = sessionId;
    req.actionKind = actionKind;
    req.summary = summary;
    req.commandOrPath = commandOrPath;
    req.state = ApprovalState::Pending;
    approvals_.push_back(req);
    return req;
}

bool AcpSessionManager::resolveApproval(std::uint64_t approvalId, bool approve) {
    for (auto& req : approvals_) {
        if (req.id == approvalId && req.state == ApprovalState::Pending) {
            req.state = approve ? ApprovalState::Approved : ApprovalState::Denied;
            return true;
        }
    }
    return false;
}

void AcpSessionManager::setMessageCallback(MessageCallback cb) {
    std::lock_guard<std::mutex> lock(transportMutex_);
    onMessage_ = std::move(cb);
}

bool AcpSessionManager::launchAgentProcess(const std::string& executable,
                                           const std::vector<std::string>& args,
                                           const std::filesystem::path& workingDirectory) {
    stopAgentProcess();
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outRead = nullptr, outWrite = nullptr;
    HANDLE inRead = nullptr, inWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0) || !CreatePipe(&inRead, &inWrite, &sa, 0)) {
        if (outRead) CloseHandle(outRead);
        if (outWrite) CloseHandle(outWrite);
        if (inRead) CloseHandle(inRead);
        if (inWrite) CloseHandle(inWrite);
        lastAgentError_ = "Failed to create stdio pipes for ACP agent";
        return false;
    }

    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inRead;
    si.hStdOutput = outWrite;
    // Keep stderr strictly separate from stdout so ACP NDJSON framing stays pristine.
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring cmd = buildCmdLine(executable, args);
    std::wstring cwd = workingDirectory.empty() ? std::wstring{} : workingDirectory.wstring();

    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                   nullptr, cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    CloseHandle(outWrite);
    CloseHandle(inRead);

    if (!ok) {
        const DWORD err = GetLastError();
        CloseHandle(outRead);
        CloseHandle(inWrite);
        lastAgentError_ = "Failed to launch ACP agent '" + executable + "' (error " + std::to_string(err) + ")";
        return false;
    }

    processHandle_ = pi.hProcess;
    threadHandle_ = pi.hThread;
    stdinWrite_ = inWrite;
    stdoutRead_ = outRead;
    agentRunning_ = true;
    lastAgentError_.clear();
    readerThread_ = std::thread([this]() { agentReaderLoop(); });
    return true;
#else
    (void)executable;
    (void)args;
    (void)workingDirectory;
    lastAgentError_ = "POSIX ACP stdio transport pending Linux/macOS pass";
    return false;
#endif
}

bool AcpSessionManager::sendNdjson(const json& payload) {
    if (!agentRunning_.load()) {
        return false;
    }
    const std::string line = encodeNdjsonMessage(payload);
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(transportMutex_);
    if (!stdinWrite_) {
        return false;
    }
    DWORD written = 0;
    return WriteFile(static_cast<HANDLE>(stdinWrite_), line.data(),
                     static_cast<DWORD>(line.size()), &written, nullptr) != FALSE;
#else
    (void)line;
    return false;
#endif
}

void AcpSessionManager::agentReaderLoop() {
#ifdef _WIN32
    std::string buf;
    char chunk[4096];
    DWORD n = 0;
    while (agentRunning_.load() && stdoutRead_ &&
           ReadFile(static_cast<HANDLE>(stdoutRead_), chunk, sizeof(chunk), &n, nullptr) && n > 0) {
        buf.append(chunk, n);
        auto msgs = decodeNdjsonStream(buf);
        MessageCallback cb;
        {
            std::lock_guard<std::mutex> lock(transportMutex_);
            cb = onMessage_;
        }
        if (cb) {
            for (const auto& m : msgs) {
                cb(m);
            }
        }
    }
    agentRunning_ = false;
#endif
}

void AcpSessionManager::stopAgentProcess() {
    agentRunning_.store(false);
#ifdef _WIN32
    {
        std::lock_guard<std::mutex> lock(transportMutex_);
        if (stdinWrite_) { CloseHandle(static_cast<HANDLE>(stdinWrite_)); stdinWrite_ = nullptr; }
    }
    if (processHandle_) {
        TerminateProcess(static_cast<HANDLE>(processHandle_), 0);
    }
    if (readerThread_.joinable()) {
        readerThread_.join();
    }
    std::lock_guard<std::mutex> lock(transportMutex_);
    if (stdoutRead_) { CloseHandle(static_cast<HANDLE>(stdoutRead_)); stdoutRead_ = nullptr; }
    if (threadHandle_) { CloseHandle(static_cast<HANDLE>(threadHandle_)); threadHandle_ = nullptr; }
    if (processHandle_) { CloseHandle(static_cast<HANDLE>(processHandle_)); processHandle_ = nullptr; }
#else
    if (readerThread_.joinable()) {
        readerThread_.join();
    }
#endif
}

std::string AcpSessionManager::encodeNdjsonMessage(const json& payload) {
    return payload.dump() + "\n";
}

std::vector<json> AcpSessionManager::decodeNdjsonStream(std::string& buffer) {
    std::vector<json> out;
    while (true) {
        const std::size_t nl = buffer.find('\n');
        if (nl == std::string::npos) {
            break;
        }
        std::string line = buffer.substr(0, nl);
        buffer.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        try {
            out.push_back(json::parse(line));
        } catch (...) {
            // Skip malformed NDJSON frame safely
        }
    }
    return out;
}

json AcpSessionManager::buildInitializeRequest(int id) {
    return {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"method", "initialize"},
        {"params", {
            {"protocolVersion", 1},
            {"clientInfo", {{"name", "Zero Deaths"}, {"version", ZD_APP_VERSION}}},
            {"clientCapabilities", {{"fs", {{"readTextFile", true}, {"writeTextFile", false}}}}},
        }},
    };
}

json AcpSessionManager::buildPromptRequest(int id,
                                           const std::string& sessionId,
                                           const std::string& promptText) {
    return {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"method", "session/prompt"},
        {"params", {
            {"sessionId", sessionId},
            {"prompt", json::array({{{"type", "text"}, {"text", promptText}}})},
        }},
    };
}

json AcpSessionManager::buildCancelNotification(const std::string& sessionId) {
    return {
        {"jsonrpc", "2.0"},
        {"method", "session/cancel"},
        {"params", {{"sessionId", sessionId}}},
    };
}

bool AcpSessionManager::sendCancel(const std::string& sessionId) {
    if (!agentRunning_.load() || sessionId.empty()) return false;
    return sendNdjson(buildCancelNotification(sessionId));
}

} // namespace zd::ai
