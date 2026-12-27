// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/chat_history.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <functional>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace zd::ai {

namespace {

using json = nlohmann::json;

std::string isoNow() {
    const std::time_t tt = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &tt);
#else
    gmtime_r(&tt, &tm);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

std::size_t estimateChars(const ChatBubbleMessage& m) {
    std::size_t total = m.text.size() + m.reasoning.size();
    for (const auto& t : m.tools) {
        total += t.title.size() + t.detail.size() + t.targetPath.size();
    }
    return total;
}

} // namespace

ChatHistoryStore::ChatHistoryStore(std::filesystem::path storageRoot)
    : storageRoot_(std::move(storageRoot)) {}

std::filesystem::path ChatHistoryStore::defaultStorageRoot() {
#ifdef _WIN32
    if (const char* la = std::getenv("LOCALAPPDATA")) {
        return std::filesystem::path(la) / "ZeroDeaths" / ".AIChat";
    }
#endif
    if (const char* home = std::getenv("HOME")) {
        return std::filesystem::path(home) / ".local" / "share" / "ZeroDeaths" / ".AIChat";
    }
    return std::filesystem::path(".zerodeaths") / "AIChat";
}

std::string ChatHistoryStore::workspaceSlug(const std::filesystem::path& workspaceRoot) {
    if (workspaceRoot.empty()) return "default";
    std::string name = workspaceRoot.filename().string();
    if (name.empty()) name = "workspace";
    std::string safe;
    for (unsigned char c : name) {
        if (std::isalnum(c) || c == '-' || c == '_') safe.push_back(static_cast<char>(c));
        else safe.push_back('_');
    }
    // Include short hash of full path so two folders with the same basename never collide
    const std::size_t h = std::hash<std::string>{}(workspaceRoot.generic_string()) & 0xFFFFFu;
    char hex[8]{};
    std::snprintf(hex, sizeof(hex), "%05zx", h);
    return safe + "_" + hex;
}

std::string ChatHistoryStore::generateChatId() {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();
    static std::size_t seq = 0;
    return "chat-" + std::to_string(ms) + "-" + std::to_string(++seq);
}

std::filesystem::path ChatHistoryStore::workspaceDir(const std::string& workspaceKey) const {
    return storageRoot_ / (workspaceKey.empty() ? "default" : workspaceKey);
}

bool ChatHistoryStore::enforceStrictLimits(ChatSessionDoc& doc,
                                           std::size_t maxMessages,
                                           std::size_t maxChars) {
    bool truncated = false;
    auto totalChars = [&]() {
        std::size_t s = 0;
        for (const auto& m : doc.messages) s += estimateChars(m);
        return s;
    };
    while (doc.messages.size() > maxMessages || totalChars() > maxChars) {
        if (doc.messages.size() <= 1) {
            if (!doc.messages.empty() && doc.messages[0].text.size() > maxChars) {
                doc.messages[0].text.erase(0, doc.messages[0].text.size() / 2);
                truncated = true;
            }
            break;
        }
        const std::size_t drop = std::max<std::size_t>(1, doc.messages.size() / 2);
        doc.messages.erase(doc.messages.begin(), doc.messages.begin() + static_cast<std::ptrdiff_t>(drop));
        truncated = true;
    }
    return truncated;
}

std::string ChatHistoryStore::buildPromptContext(const ChatSessionDoc& doc, std::size_t maxChars) {
    if (doc.messages.empty() || maxChars == 0) return {};
    std::vector<std::string> chunks;
    std::size_t used = 0;
    for (auto it = doc.messages.rbegin(); it != doc.messages.rend(); ++it) {
        std::string line = (it->isUser ? "User: " : "Assistant: ") + it->text + "\n";
        if (line.size() > maxChars / 2) {
            line.resize(maxChars / 2);
            line += "...\n";
        }
        if (used + line.size() > maxChars) break;
        used += line.size();
        chunks.push_back(std::move(line));
    }
    std::reverse(chunks.begin(), chunks.end());
    std::string out;
    for (const auto& c : chunks) out += c;
    return out;
}

std::string ChatHistoryStore::toJson(const ChatSessionDoc& doc) {
    json msgs = json::array();
    for (const auto& m : doc.messages) {
        json tools = json::array();
        for (const auto& t : m.tools) {
            tools.push_back({
                {"kind", t.kind}, {"title", t.title}, {"detail", t.detail},
                {"targetPath", t.targetPath}, {"beforeText", t.beforeText},
                {"afterText", t.afterText}, {"ok", t.ok},
            });
        }
        msgs.push_back({
            {"isUser", m.isUser}, {"agentId", m.agentId}, {"modelName", m.modelName},
            {"reasoning", m.reasoning}, {"text", m.text}, {"tools", tools},
            {"timestamp", m.timestamp},
        });
    }
    return json{
        {"chatId", doc.chatId}, {"title", doc.title},
        {"workspaceKey", doc.workspaceKey}, {"agentId", doc.agentId},
        {"updatedAt", doc.updatedAt}, {"messages", msgs},
    }.dump(2);
}

bool ChatHistoryStore::fromJson(const std::string& jsonText, ChatSessionDoc& out) {
    json j = json::parse(jsonText, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;
    out = ChatSessionDoc{};
    out.chatId = j.value("chatId", std::string{});
    out.title = j.value("title", std::string{"Untitled Chat"});
    out.workspaceKey = j.value("workspaceKey", std::string{});
    out.agentId = j.value("agentId", std::string{"zd.ai.chat"});
    out.updatedAt = j.value("updatedAt", std::string{});
    if (j.contains("messages") && j["messages"].is_array()) {
        for (const auto& jm : j["messages"]) {
            if (!jm.is_object()) continue;
            ChatBubbleMessage m;
            m.isUser = jm.value("isUser", false);
            m.agentId = jm.value("agentId", std::string{});
            m.modelName = jm.value("modelName", std::string{});
            m.reasoning = jm.value("reasoning", std::string{});
            m.text = jm.value("text", std::string{});
            m.timestamp = jm.value("timestamp", std::string{});
            if (jm.contains("tools") && jm["tools"].is_array()) {
                for (const auto& jt : jm["tools"]) {
                    if (!jt.is_object()) continue;
                    m.tools.push_back({
                        jt.value("kind", std::string{"tool"}),
                        jt.value("title", std::string{}),
                        jt.value("detail", std::string{}),
                        jt.value("targetPath", std::string{}),
                        jt.value("beforeText", std::string{}),
                        jt.value("afterText", std::string{}),
                        jt.value("ok", true),
                        false,
                    });
                }
            }
            out.messages.push_back(std::move(m));
        }
    }
    return !out.chatId.empty();
}

bool ChatHistoryStore::saveChat(ChatSessionDoc& doc, std::string* errorOut) const {
    if (doc.chatId.empty()) doc.chatId = generateChatId();
    if (doc.title.empty()) {
        for (const auto& m : doc.messages) {
            if (m.isUser && !m.text.empty()) {
                doc.title = m.text.substr(0, std::min<std::size_t>(48, m.text.size()));
                break;
            }
        }
        if (doc.title.empty()) doc.title = "New Chat";
    }
    doc.updatedAt = isoNow();
    enforceStrictLimits(doc);

    const auto dir = workspaceDir(doc.workspaceKey);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const auto target = dir / (doc.chatId + ".json");
    const auto tmp = target.string() + ".zd-tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (errorOut) *errorOut = "Failed to open chat history temp file.";
            return false;
        }
        const std::string payload = toJson(doc);
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        out.flush();
        if (!out) {
            if (errorOut) *errorOut = "Failed to write chat history.";
            return false;
        }
    }
#ifdef _WIN32
    return MoveFileExW(std::filesystem::path(tmp).c_str(),
                       target.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
#else
    std::filesystem::rename(tmp, target, ec);
    return !ec;
#endif
}

bool ChatHistoryStore::loadChat(const std::string& workspaceKey,
                                const std::string& chatId,
                                ChatSessionDoc& out) const {
    const auto p = workspaceDir(workspaceKey) / (chatId + ".json");
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    return fromJson(ss.str(), out);
}

std::vector<ChatArchiveMeta> ChatHistoryStore::listChats(const std::string& workspaceKey) const {
    std::vector<ChatArchiveMeta> out;
    const auto dir = workspaceDir(workspaceKey);
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return out;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".json") continue;
        std::ifstream in(entry.path(), std::ios::binary);
        if (!in) continue;
        std::ostringstream ss;
        ss << in.rdbuf();
        ChatSessionDoc doc;
        if (!fromJson(ss.str(), doc)) continue;
        out.push_back({doc.chatId, doc.title, doc.agentId, doc.updatedAt, doc.messages.size()});
    }
    std::sort(out.begin(), out.end(), [](const ChatArchiveMeta& a, const ChatArchiveMeta& b) {
        return a.updatedAt > b.updatedAt;
    });
    return out;
}

bool ChatHistoryStore::loadLatestChat(const std::string& workspaceKey, ChatSessionDoc& out) const {
    const auto list = listChats(workspaceKey);
    if (list.empty()) return false;
    return loadChat(workspaceKey, list.front().chatId, out);
}

bool ChatHistoryStore::deleteChat(const std::string& workspaceKey, const std::string& chatId) const {
    std::error_code ec;
    return std::filesystem::remove(workspaceDir(workspaceKey) / (chatId + ".json"), ec);
}

} // namespace zd::ai
