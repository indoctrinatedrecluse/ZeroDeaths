// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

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
    bool verified = false;
    std::string condition;
};

struct StackFrameInfo {
    std::int64_t id = 0;
    std::string name;
    std::string sourcePath;
    int line = 0;
    int column = 0;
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

    int initialize(const std::string& clientId = "zerodeaths");
    int launchProgram(const std::filesystem::path& program,
                      const std::vector<std::string>& args = {},
                      const std::filesystem::path& cwd = {});
    int setBreakpoints(const std::string& file, const std::vector<Breakpoint>& bps);
    int configurationDone();
    int continueExecution(std::int64_t threadId = 0);
    int stepOver(std::int64_t threadId);
    int stepInto(std::int64_t threadId);
    int requestThreads(ResponseCallback onResponse);
    int requestStackTrace(std::int64_t threadId, ResponseCallback onResponse);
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
#endif
    std::thread readerThread_;
};

} // namespace zd::debug
