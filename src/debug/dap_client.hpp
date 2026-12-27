// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "json.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace zd::debug {

struct Breakpoint {
    std::string file;
    int line = 0; // 1-based
    bool enabled = true;
    bool verified = false;
    std::string condition;
};

struct ThreadInfo {
    std::int64_t id = 0;
    std::string name;
};

struct StackFrameInfo {
    std::int64_t id = 0;
    std::string name;
    std::string sourcePath;
    int line = 0;
    int column = 0;
};

struct ScopeInfo {
    std::string name;
    std::int64_t variablesReference = 0;
    bool expensive = false;
};

struct VariableInfo {
    std::string name;
    std::string value;
    std::string type;
    std::int64_t variablesReference = 0;
};

struct WatchEntry {
    std::string expression;
    std::string value;
    std::string type;
    bool error = false;
};

/// Minimal Debug Adapter Protocol (DAP) client over stdio (`Content-Length:` framed JSON),
/// targeting `lldb-dap` while remaining compatible with any DAP server.
class DapClient {
  public:
    using EventCallback = std::function<void(const std::string& eventName, const nlohmann::json& body)>;
    using ResponseCallback = std::function<void(bool success, const nlohmann::json& response)>;

    DapClient();
    ~DapClient();

    DapClient(const DapClient&) = delete;
    DapClient& operator=(const DapClient&) = delete;

    /// Encodes a JSON message with DAP `Content-Length` HTTP-style framing.
    static std::string encodeFrame(const nlohmann::json& payload);

    /// Incrementally extracts all complete JSON messages from `buffer`, leaving any partial tail.
    static std::vector<nlohmann::json> decodeFrames(std::string& buffer, std::string* errorOut = nullptr);

    /// Builds `setBreakpoints` arguments containing only enabled breakpoints.
    static nlohmann::json buildSetBreakpointsArgs(const std::string& file,
                                                  const std::vector<Breakpoint>& bps);

    /// Typed response parsers for live Threads, Call Stack, Scopes, Variables, and Watch views.
    static std::vector<ThreadInfo> parseThreadsResponse(const nlohmann::json& response);
    static std::vector<StackFrameInfo> parseStackTraceResponse(const nlohmann::json& response);
    static std::vector<ScopeInfo> parseScopesResponse(const nlohmann::json& response);
    static std::vector<VariableInfo> parseVariablesResponse(const nlohmann::json& response);
    static WatchEntry parseEvaluateResponse(const std::string& expression,
                                            bool success,
                                            const nlohmann::json& response);

    void setEventCallback(EventCallback cb);

    bool launchAdapter(const std::string& adapterExecutable,
                       const std::vector<std::string>& args = {},
                       const std::filesystem::path& workingDirectory = {});
    void stopAdapter();
    bool isRunning() const { return running_.load(); }
    const std::string& lastError() const { return lastError_; }

    int sendRequest(const std::string& command,
                    const nlohmann::json& arguments,
                    ResponseCallback onResponse = {});

    int initialize(const std::string& clientId = "zerodeaths", ResponseCallback onResponse = {});
    int launchProgram(const std::filesystem::path& program,
                      const std::vector<std::string>& args = {},
                      const std::filesystem::path& cwd = {},
                      bool stopOnEntry = false,
                      ResponseCallback onResponse = {});
    int setBreakpoints(const std::string& file,
                       const std::vector<Breakpoint>& bps,
                       ResponseCallback onResponse = {});
    int configurationDone(ResponseCallback onResponse = {});
    int continueExecution(std::int64_t threadId = 0);
    int pause(std::int64_t threadId = 0);
    int stepOver(std::int64_t threadId);
    int stepInto(std::int64_t threadId);
    int stepOut(std::int64_t threadId);
    int requestThreads(ResponseCallback onResponse);
    int requestStackTrace(std::int64_t threadId, ResponseCallback onResponse, int levels = 40);
    int requestScopes(std::int64_t frameId, ResponseCallback onResponse);
    int requestVariables(std::int64_t variablesReference, ResponseCallback onResponse);
    int evaluateExpression(const std::string& expression,
                           std::int64_t frameId,
                           const std::string& context,
                           ResponseCallback onResponse);
    int disconnect(bool terminateDebuggee = true);

  private:
    void readerLoop();
    void dispatchMessage(const nlohmann::json& msg);

    std::atomic<bool> running_{false};
    std::atomic<int> nextSeq_{1};
    std::string lastError_;

    mutable std::mutex writeMutex_;
    mutable std::mutex stateMutex_;
    std::unordered_map<int, ResponseCallback> pending_;
    EventCallback onEvent_;

#ifdef _WIN32
    void* processHandle_ = nullptr;
    void* threadHandle_ = nullptr;
    void* stdinWrite_ = nullptr;
    void* stdoutRead_ = nullptr;
#else
    int posixPid_ = -1;
    int posixStdinWrite_ = -1;
    int posixStdoutRead_ = -1;
#endif
    std::thread readerThread_;
};

} // namespace zd::debug
