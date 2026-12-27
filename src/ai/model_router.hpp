// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace zd::ai {

enum class ProviderKind {
    OpenAiCompatible,
    AnthropicCompatible,
    Gemini,
    Ollama,
    LlamaCppServer
};

enum class TaskKind {
    InlineCompletion,
    ExplainOrCommit,
    CompilerDiagnosis,
    MultiFileRefactor,
    TestGeneration,
    ArchitectureAnalysis
};

struct ProviderConfig {
    std::string id;
    std::string displayName;
    ProviderKind kind = ProviderKind::OpenAiCompatible;
    std::string endpointUrl;
    std::string apiKeyEnvVar; // env var name (never stores raw secrets)
    std::string defaultModel;
    bool isLocal = false;
    bool enabled = true;
};

struct RouteDecision {
    std::string providerId;
    std::string model;
    std::string endpointUrl;
    bool isLocal = false;
};

/// Task-capability model router supporting cloud & local inference providers
/// (OpenAI-compatible, Anthropic-compatible, Gemini, Ollama, llama.cpp server).
class ModelRouter {
  public:
    ModelRouter();

    void upsertProvider(ProviderConfig config);
    const std::vector<ProviderConfig>& providers() const { return providers_; }
    void setRoute(TaskKind task, std::string providerId, std::string modelOverride = {});

    std::optional<RouteDecision> selectForTask(TaskKind task, bool preferLocal = false) const;

    std::string toJson() const;
    bool loadJson(const std::string& jsonText, std::string* errorOut = nullptr);

  private:
    struct RouteEntry {
        std::string providerId;
        std::string modelOverride;
    };

    const ProviderConfig* findProvider(const std::string& id) const;

    std::vector<ProviderConfig> providers_;
    std::unordered_map<TaskKind, RouteEntry> routes_;
};

const char* providerKindLabel(ProviderKind kind);
const char* taskKindLabel(TaskKind kind);

} // namespace zd::ai
