// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ui/ai_agent_panel.hpp"

#include <imgui.h>

#include <chrono>

namespace zd::ui {

AiAgentPanel::AiAgentPanel(zd::ai::ModelRouter& router,
                           zd::ai::McpRouter& mcp,
                           zd::ai::AcpSessionManager& acp,
                           zd::vcs::WorkspaceManager& vcs)
    : router_(router), mcp_(mcp), acp_(acp), vcs_(vcs) {}

void AiAgentPanel::render() {
    if (!showPanel) {
        return;
    }
    ImGui::SetNextWindowPos(ImVec2(84.0f, 108.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(700.0f, 500.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("AI Agents (ACP / MCP)", &showPanel)) {
        ImGui::End();
        return;
    }

    if (!statusMsg_.empty()) {
        ImGui::TextColored(ImVec4(0.85f, 0.85f, 0.55f, 1.0f), "%s", statusMsg_.c_str());
    }

    if (ImGui::BeginTabBar("zd_ai_tabs")) {
        if (ImGui::BeginTabItem("Providers & Routing")) {
            renderProvidersTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Agents & Approvals")) {
            renderAgentsTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("MCP Tools")) {
            renderMcpTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::End();
}

void AiAgentPanel::renderProvidersTab() {
    ImGui::Checkbox("Prefer Local Inference (Ollama / llama.cpp)", &preferLocal_);
    ImGui::Separator();
    ImGui::Text("Configured Providers (%zu)", router_.providers().size());
    for (const auto& p : router_.providers()) {
        ImGui::BulletText("%s [%s] -> %s (%s)",
                          p.displayName.c_str(),
                          zd::ai::providerKindLabel(p.kind),
                          p.defaultModel.c_str(),
                          p.isLocal ? "local" : "cloud");
    }

    ImGui::Separator();
    ImGui::Text("Task-Capability Routing");
    const zd::ai::TaskKind tasks[] = {
        zd::ai::TaskKind::InlineCompletion,
        zd::ai::TaskKind::ExplainOrCommit,
        zd::ai::TaskKind::CompilerDiagnosis,
        zd::ai::TaskKind::MultiFileRefactor,
        zd::ai::TaskKind::TestGeneration,
        zd::ai::TaskKind::ArchitectureAnalysis,
    };
    for (auto t : tasks) {
        if (auto d = router_.selectForTask(t, preferLocal_)) {
            ImGui::Text("%-26s -> %s / %s",
                        zd::ai::taskKindLabel(t),
                        d->providerId.c_str(),
                        d->model.c_str());
        }
    }

    // Poll async HTTP response without blocking the ImGui frame
    if (pendingHttp_.has_value() &&
        pendingHttp_->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto resp = pendingHttp_->get();
        pendingHttp_.reset();
        statusMsg_ = resp.ok ? ("HTTP " + std::to_string(resp.statusCode) + " OK")
                             : ("Request failed: " + resp.error);
        lastHttpOutput_ = resp.body.empty() ? resp.error : resp.body;
    }

    ImGui::Separator();
    ImGui::InputTextMultiline("Prompt (async via libcurl)", promptBuf_, sizeof(promptBuf_), ImVec2(-1, 64));
    if (pendingHttp_.has_value()) {
        ImGui::TextDisabled("Waiting for async response...");
    } else if (ImGui::Button("Send Prompt") && promptBuf_[0] != '\0') {
        if (auto decision = router_.selectForTask(zd::ai::TaskKind::ExplainOrCommit, preferLocal_)) {
            for (const auto& p : router_.providers()) {
                if (p.id == decision->providerId) {
                    pendingHttp_ = zd::ai::AiHttpClient::sendPromptAsync(p, decision->model, promptBuf_);
                    statusMsg_ = "Dispatched async request to " + p.displayName;
                    break;
                }
            }
        }
    }
    if (!lastHttpOutput_.empty()) {
        ImGui::BeginChild("zd_http_out", ImVec2(0, 96), true);
        ImGui::TextUnformatted(lastHttpOutput_.c_str());
        ImGui::EndChild();
    }
}

void AiAgentPanel::renderAgentsTab() {
    ImGui::InputText("Agent Workspace Name", newAgentName_, sizeof(newAgentName_));
    if (ImGui::Button("Spawn Isolated Agent Workspace") && newAgentName_[0] != '\0') {
        const auto wsPath = vcs_.root().parent_path() / newAgentName_;
        auto r = vcs_.createWorkspace(newAgentName_, wsPath, zd::vcs::WorkspaceRole::Agent);
        if (r.ok) {
            auto sess = acp_.createSession(newAgentName_, wsPath);
            statusMsg_ = "Created agent session " + sess.sessionId + " in " + wsPath.string();
        } else {
            statusMsg_ = r.stderrText;
        }
    }

    ImGui::Separator();
    ImGui::Text("Active Agent Sessions (%zu)", acp_.sessions().size());
    for (const auto& s : acp_.sessions()) {
        ImGui::BulletText("%s (%s) -> %s",
                          s.sessionId.c_str(),
                          s.agentName.c_str(),
                          s.isolatedWorkspace.generic_string().c_str());
    }

    ImGui::Separator();
    ImGui::Text("Approval Gate Queue (%zu)", acp_.approvals().size());
    for (const auto& req : acp_.approvals()) {
        ImGui::Text("#%llu [%s] %s: %s (%s)",
                    static_cast<unsigned long long>(req.id),
                    zd::ai::approvalStateLabel(req.state),
                    req.actionKind.c_str(),
                    req.summary.c_str(),
                    req.commandOrPath.c_str());
        if (req.state == zd::ai::ApprovalState::Pending) {
            ImGui::SameLine();
            if (ImGui::SmallButton(("Approve##ap" + std::to_string(req.id)).c_str())) {
                acp_.resolveApproval(req.id, true);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(("Deny##dn" + std::to_string(req.id)).c_str())) {
                acp_.resolveApproval(req.id, false);
            }
        }
    }
}

void AiAgentPanel::renderMcpTab() {
    ImGui::Text("Registered IDE MCP Tools");
    for (const auto& s : mcp_.listTools()) {
        ImGui::BulletText("%s — %s", s.name.c_str(), s.description.c_str());
    }
    ImGui::Separator();
    ImGui::InputText("Tool Name", mcpToolName_, sizeof(mcpToolName_));
    ImGui::InputText("Arguments JSON", mcpArgsBuf_, sizeof(mcpArgsBuf_));
    if (ImGui::Button("Invoke MCP Tool")) {
        try {
            nlohmann::json args = nlohmann::json::parse(mcpArgsBuf_);
            nlohmann::json req = {
                {"jsonrpc", "2.0"},
                {"id", 1},
                {"method", "tools/call"},
                {"params", {{"name", mcpToolName_}, {"arguments", args}}},
            };
            lastMcpOutput_ = mcp_.handleJsonRpc(req).dump(2);
        } catch (const std::exception& ex) {
            lastMcpOutput_ = std::string("Invalid JSON args: ") + ex.what();
        }
    }
    if (!lastMcpOutput_.empty()) {
        ImGui::BeginChild("zd_mcp_out", ImVec2(0, 160), true);
        ImGui::TextUnformatted(lastMcpOutput_.c_str());
        ImGui::EndChild();
    }
}

} // namespace zd::ui
