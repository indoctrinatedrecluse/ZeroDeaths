// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace zd::ai {

struct ChatToolBubble {
    std::string kind;       // "command", "write", "tool", "search"
    std::string title;      // short summary label
    std::string detail;     // stdout / diff / args
    std::string targetPath; // non-empty for file writes (click opens diff)
    std::string beforeText; // optional pre-write content for instant canvas diff
    std::string afterText;  // optional post-write content for instant canvas diff
    bool ok = true;
    bool expanded = false;  // minimized by default per spec
};

struct ChatBubbleMessage {
    bool isUser = false;
    std::string agentId;    // "zd.ai.chat", "zd.ai.antigravity", "zd.ai.qoder", "zd.ai.copilot"
    std::string modelName;
    std::string reasoning;  // streamed thinking block (minimizable top bubble)
    bool reasoningExpanded = false;
    std::string text;
    std::vector<ChatToolBubble> tools;
    bool summaryExpanded = false; // minimized-by-default writes+commands summary
    std::string timestamp;
};

struct ChatSessionDoc {
    std::string chatId;
    std::string title;
    std::string workspaceKey;
    std::string agentId;
    std::string updatedAt;
    std::vector<ChatBubbleMessage> messages;
};

struct ChatArchiveMeta {
    std::string chatId;
    std::string title;
    std::string agentId;
    std::string updatedAt;
    std::size_t messageCount = 0;
};

/// Workspace-scoped persistent AI chat history store with strict length & token controls.
/// Storage root: `%LOCALAPPDATA%\ZeroDeaths\.AIChat\<workspace_slug>\<chat_id>.json`
class ChatHistoryStore {
  public:
    static constexpr std::size_t kMaxMessagesPerChat = 80;
    static constexpr std::size_t kMaxChatChars = 120000;
    static constexpr std::size_t kMaxContextChars = 16000;

    static std::filesystem::path defaultStorageRoot();
    static std::string workspaceSlug(const std::filesystem::path& workspaceRoot);
    static std::string generateChatId();

    explicit ChatHistoryStore(std::filesystem::path storageRoot = defaultStorageRoot());

    void setStorageRoot(std::filesystem::path root) { storageRoot_ = std::move(root); }
    const std::filesystem::path& storageRoot() const { return storageRoot_; }

    /// Trims oldest half of messages whenever message count or character cap is exceeded.
    static bool enforceStrictLimits(ChatSessionDoc& doc,
                                    std::size_t maxMessages = kMaxMessagesPerChat,
                                    std::size_t maxChars = kMaxChatChars);

    /// Builds a strictly token-bounded conversation context string for prompting.
    static std::string buildPromptContext(const ChatSessionDoc& doc,
                                          std::size_t maxChars = kMaxContextChars);

    bool saveChat(ChatSessionDoc& doc, std::string* errorOut = nullptr) const;
    bool loadChat(const std::string& workspaceKey,
                  const std::string& chatId,
                  ChatSessionDoc& out) const;
    std::vector<ChatArchiveMeta> listChats(const std::string& workspaceKey) const;
    bool loadLatestChat(const std::string& workspaceKey, ChatSessionDoc& out) const;
    bool deleteChat(const std::string& workspaceKey, const std::string& chatId) const;

    static std::string toJson(const ChatSessionDoc& doc);
    static bool fromJson(const std::string& jsonText, ChatSessionDoc& out);

  private:
    std::filesystem::path workspaceDir(const std::string& workspaceKey) const;
    std::filesystem::path storageRoot_;
};

} // namespace zd::ai
