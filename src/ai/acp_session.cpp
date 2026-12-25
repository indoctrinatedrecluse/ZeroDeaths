// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ai/acp_session.hpp"

namespace zd::ai {

namespace {

using json = nlohmann::json;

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
            {"clientInfo", {{"name", "ZeroDeaths"}, {"version", "0.1.0"}}},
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

} // namespace zd::ai
