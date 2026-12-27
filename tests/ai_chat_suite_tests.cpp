// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/chat_history.hpp"
#include "ai/http_client.hpp"
#include "ai/model_router.hpp"
#include "ai/secret_vault.hpp"
#include "events/event_hub.hpp"
#include "extensions/ai_chat_suite.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"
#include "toolchains/inventory.hpp"

#include <filesystem>
#include <iostream>
#include <vector>

namespace {

int gChecks = 0;
int gFailures = 0;

void check(bool cond, const char* msg) {
    ++gChecks;
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++gFailures;
    }
}

bool hasEnabledManifest(const zd::extensions::ExtensionManager& foundry, const char* id) {
    for (const auto& m : foundry.manifests()) {
        if (m.id == id && m.state == zd::extensions::LifecycleState::Enabled) return true;
    }
    return false;
}

} // namespace

int main() {
    using namespace zd::ai;
    using namespace zd::extensions;

    // 1. SecretVault (DPAPI + Registry on Windows)
    const std::vector<unsigned char> rawBytes = {0x00, 0x01, 0x02, 0xFE, 0xFF, 'Z', 'D'};
    const std::string b64 = SecretVault::base64Encode(rawBytes);
    std::vector<unsigned char> decoded;
    check(SecretVault::base64Decode(b64, decoded) && decoded == rawBytes, "Base64 round-trip");

    const std::string testProv = "_zd_unit_test_provider_tmp";
    std::string err;
    check(SecretVault::storeApiKey(testProv, "sk-test-secret-12345", &err), "storeApiKey encrypts and saves");
    check(SecretVault::hasApiKey(testProv), "hasApiKey reports true");
    check(SecretVault::loadApiKey(testProv) == "sk-test-secret-12345", "loadApiKey decrypts exact secret");
    check(SecretVault::deleteApiKey(testProv), "deleteApiKey removes test secret");
    check(!SecretVault::hasApiKey(testProv), "hasApiKey false after delete");

    check(SecretVault::storeEndpointOverride(testProv, "https://example.invalid/v1"), "store endpoint override");
    check(SecretVault::loadEndpointOverride(testProv) == "https://example.invalid/v1", "load endpoint override");
    SecretVault::clearEndpointOverride(testProv);

    // 2. ModelRouter includes all requested providers
    ModelRouter router;
    auto hasProv = [&](const char* id) {
        for (const auto& p : router.providers()) if (p.id == id) return true;
        return false;
    };
    check(hasProv("ollama") && hasProv("llamacpp") && hasProv("gemini") &&
              hasProv("deepseek") && hasProv("openai") && hasProv("openrouter") && hasProv("anthropic"),
          "ModelRouter includes Gemini, DeepSeek, OpenAI, OpenRouter, Claude, Ollama, llama.cpp");

    // 3. Reasoning splitter
    std::string r, a;
    AiHttpClient::splitReasoningAndAnswer("<think>Step 1\nStep 2</think>\nFinal answer.", r, a);
    check(r == "Step 1\nStep 2" && a == "Final answer.", "splits completed <think> block");
    AiHttpClient::splitReasoningAndAnswer("<think>Streaming thought...", r, a);
    check(r == "Streaming thought..." && a.empty(), "splits streaming partial <think> block");

    // 4. Workspace-scoped ChatHistoryStore + strict limits
    const auto tmpDir = std::filesystem::temp_directory_path() / "zd_ai_history_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    ChatHistoryStore store(tmpDir);
    const std::string wsKey = ChatHistoryStore::workspaceSlug("D:/Projects/ZeroDeaths");
    const std::string wsKey2 = ChatHistoryStore::workspaceSlug("D:/Other/ZeroDeaths");
    check(wsKey != wsKey2, "workspaceSlug avoids basename collisions");

    ChatSessionDoc doc;
    doc.workspaceKey = wsKey;
    doc.agentId = AiChatSuite::kExtensionId;
    for (int i = 0; i < 100; ++i) {
        ChatBubbleMessage m;
        m.isUser = (i % 2 == 0);
        m.text = "Message #" + std::to_string(i) + " " + std::string(40, 'x');
        doc.messages.push_back(std::move(m));
    }
    check(ChatHistoryStore::enforceStrictLimits(doc, 40, 120000), "strict message cap triggers truncation");
    check(doc.messages.size() <= 40, "oldest half truncated to fit cap");
    const std::string ctx = ChatHistoryStore::buildPromptContext(doc, 600);
    check(ctx.size() <= 600, "buildPromptContext strictly respects token/char budget");

    check(store.saveChat(doc, &err), "saveChat writes atomically");
    check(store.listChats(wsKey).size() == 1, "listChats returns saved chat");
    ChatSessionDoc latest;
    check(store.loadLatestChat(wsKey, latest) && latest.chatId == doc.chatId, "loadLatestChat reopens latest");
    check(store.deleteChat(wsKey, doc.chatId) && store.listChats(wsKey).empty(), "deleteChat removes archive");
    std::filesystem::remove_all(tmpDir, ec);

    // 5. AiChatSuite Foundry/Resolve/Pulse + CLI validation
    zd::events::EventHub pulse;
    zd::toolchains::ToolchainInventory inv;
    ExtensionManager foundry;
    foundry.registerBuiltinManifests();
    AiChatSuite suite;
    suite.registerWithIde(foundry, &pulse);
    check(hasEnabledManifest(foundry, AiChatSuite::kExtensionId) &&
              hasEnabledManifest(foundry, AiChatSuite::kAntigravityId) &&
              hasEnabledManifest(foundry, AiChatSuite::kQoderId) &&
              hasEnabledManifest(foundry, AiChatSuite::kCopilotId),
          "all 4 AI Chat suite extensions registered in Foundry");
    check(std::string(AiChatSuite::unrestrictedModeLabel(AiChatSuite::kExtensionId)) == "YOLO", "AI Chat uses YOLO");
    check(std::string(AiChatSuite::unrestrictedModeLabel(AiChatSuite::kAntigravityId)) == "Turbo", "Antigravity uses Turbo");
    check(std::string(AiChatSuite::unrestrictedModeLabel(AiChatSuite::kQoderId)) == "Auto", "Qoder uses Auto");

    const auto* agySpec = AiChatSuite::findSpec(AiChatSuite::kAntigravityId);
    check(agySpec != nullptr, "Antigravity spec found");
    auto badCheck = AiChatSuite::validateManualExe(*agySpec, "C:\\does_not_exist\\notepad.exe");
    check(!badCheck.validated, "validateManualExe rejects non-existent/mismatched exe");

    auto plan = foundry.analyzeConflicts(inv);
    check(plan.valid && plan.conflicts.empty() && plan.cycles.empty(),
          "Resolve produces conflict-free plan with AI Chat suite");
    check(pulse.sessionLogEntryCount() >= 1, "Pulse session log received AI Chat suite ready event");

    std::cout << "[ai_chat_suite_tests] " << (gChecks - gFailures) << "/" << gChecks << " passed\n";
    return gFailures == 0 ? 0 : 1;
}
