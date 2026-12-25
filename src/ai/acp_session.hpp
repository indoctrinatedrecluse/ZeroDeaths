// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "json.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::ai {

enum class ApprovalState {
    Pending,
    Approved,
    Denied
};

struct ApprovalRequest {
    std::uint64_t id = 0;
    std::string sessionId;
    std::string actionKind; // e.g. "shell_exec", "file_write", "build"
    std::string summary;
    std::string commandOrPath;
    ApprovalState state = ApprovalState::Pending;
};

struct AgentSessionInfo {
    std::string sessionId;
    std::string agentName;
    std::filesystem::path isolatedWorkspace; // colocated jj / Git workspace path
    bool active = true;
};

/// Agent Client Protocol (ACP) session coordinator & human approval gatekeeper.
/// Uses newline-delimited JSON-RPC 2.0 messages and isolates every agent session
/// to its own colocated `jj` / Git workspace path.
class AcpSessionManager {
  public:
    AgentSessionInfo createSession(const std::string& agentName,
                                   const std::filesystem::path& isolatedWorkspace);
    const std::vector<AgentSessionInfo>& sessions() const { return sessions_; }

    /// Enqueues a permission request that must be approved before side-effects run.
    ApprovalRequest requestApproval(const std::string& sessionId,
                                    const std::string& actionKind,
                                    const std::string& summary,
                                    const std::string& commandOrPath);

    bool resolveApproval(std::uint64_t approvalId, bool approve);
    const std::vector<ApprovalRequest>& approvals() const { return approvals_; }

    static std::string encodeNdjsonMessage(const nlohmann::json& payload);
    static std::vector<nlohmann::json> decodeNdjsonStream(std::string& buffer);

    static nlohmann::json buildInitializeRequest(int id);
    static nlohmann::json buildPromptRequest(int id,
                                             const std::string& sessionId,
                                             const std::string& promptText);

  private:
    std::uint64_t nextSessionNum_ = 1;
    std::uint64_t nextApprovalId_ = 1;
    std::vector<AgentSessionInfo> sessions_;
    std::vector<ApprovalRequest> approvals_;
};

const char* approvalStateLabel(ApprovalState state);

} // namespace zd::ai
