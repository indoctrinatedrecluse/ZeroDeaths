// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/model_router.hpp"

#include "json.hpp"

namespace zd::ai {

namespace {

using json = nlohmann::json;

ProviderKind parseProviderKind(const std::string& s) {
    if (s == "anthropic") return ProviderKind::AnthropicCompatible;
    if (s == "gemini") return ProviderKind::Gemini;
    if (s == "ollama") return ProviderKind::Ollama;
    if (s == "llama_cpp") return ProviderKind::LlamaCppServer;
    return ProviderKind::OpenAiCompatible;
}

std::string providerKindKey(ProviderKind k) {
    switch (k) {
    case ProviderKind::OpenAiCompatible: return "openai_compat";
    case ProviderKind::AnthropicCompatible: return "anthropic";
    case ProviderKind::Gemini: return "gemini";
    case ProviderKind::Ollama: return "ollama";
    case ProviderKind::LlamaCppServer: return "llama_cpp";
    }
    return "openai_compat";
}

std::string taskKey(TaskKind t) {
    switch (t) {
    case TaskKind::InlineCompletion: return "inline_completion";
    case TaskKind::ExplainOrCommit: return "explain_or_commit";
    case TaskKind::CompilerDiagnosis: return "compiler_diagnosis";
    case TaskKind::MultiFileRefactor: return "multi_file_refactor";
    case TaskKind::TestGeneration: return "test_generation";
    case TaskKind::ArchitectureAnalysis: return "architecture_analysis";
    }
    return "explain_or_commit";
}

std::optional<TaskKind> parseTaskKey(const std::string& s) {
    if (s == "inline_completion") return TaskKind::InlineCompletion;
    if (s == "explain_or_commit") return TaskKind::ExplainOrCommit;
    if (s == "compiler_diagnosis") return TaskKind::CompilerDiagnosis;
    if (s == "multi_file_refactor") return TaskKind::MultiFileRefactor;
    if (s == "test_generation") return TaskKind::TestGeneration;
    if (s == "architecture_analysis") return TaskKind::ArchitectureAnalysis;
    return std::nullopt;
}

} // namespace

const char* providerKindLabel(ProviderKind kind) {
    switch (kind) {
    case ProviderKind::OpenAiCompatible: return "OpenAI-compatible";
    case ProviderKind::AnthropicCompatible: return "Anthropic-compatible";
    case ProviderKind::Gemini: return "Gemini";
    case ProviderKind::Ollama: return "Ollama (local)";
    case ProviderKind::LlamaCppServer: return "llama.cpp server (local)";
    }
    return "Unknown";
}

const char* taskKindLabel(TaskKind task) {
    switch (task) {
    case TaskKind::InlineCompletion: return "Inline Completion";
    case TaskKind::ExplainOrCommit: return "Explain / Commit Msg";
    case TaskKind::CompilerDiagnosis: return "Compiler Error Diagnosis";
    case TaskKind::MultiFileRefactor: return "Multi-File Refactor";
    case TaskKind::TestGeneration: return "Test Generation";
    case TaskKind::ArchitectureAnalysis: return "Architecture Analysis";
    }
    return "Task";
}

ModelRouter::ModelRouter() {
    providers_.push_back({"ollama", "Ollama Local", ProviderKind::Ollama,
                          "http://127.0.0.1:11434/v1", "", "qwen2.5-coder:7b", true, true});
    providers_.push_back({"llamacpp", "llama.cpp Server", ProviderKind::LlamaCppServer,
                          "http://127.0.0.1:8080/v1", "", "local-model", true, true});
    providers_.push_back({"gemini", "Gemini (Google AI Studio)", ProviderKind::Gemini,
                          "https://generativelanguage.googleapis.com", "GEMINI_API_KEY", "gemini-2.5-pro", false, true});
    providers_.push_back({"deepseek", "DeepSeek", ProviderKind::OpenAiCompatible,
                          "https://api.deepseek.com/v1", "DEEPSEEK_API_KEY", "deepseek-reasoner", false, true});
    providers_.push_back({"openai", "OpenAI & Compatible", ProviderKind::OpenAiCompatible,
                          "https://api.openai.com/v1", "OPENAI_API_KEY", "gpt-4o", false, true});
    providers_.push_back({"openrouter", "OpenRouter & Compatible", ProviderKind::OpenAiCompatible,
                          "https://openrouter.ai/api/v1", "OPENROUTER_API_KEY", "anthropic/claude-sonnet-4", false, true});
    providers_.push_back({"anthropic", "Claude (Anthropic)", ProviderKind::AnthropicCompatible,
                          "https://api.anthropic.com", "ANTHROPIC_API_KEY", "claude-sonnet-4-20250514", false, true});

    routes_[TaskKind::InlineCompletion] = {"ollama", "qwen2.5-coder:7b"};
    routes_[TaskKind::ExplainOrCommit] = {"ollama", "qwen2.5-coder:7b"};
    routes_[TaskKind::CompilerDiagnosis] = {"gemini", ""};
    routes_[TaskKind::MultiFileRefactor] = {"anthropic", ""};
    routes_[TaskKind::TestGeneration] = {"anthropic", ""};
    routes_[TaskKind::ArchitectureAnalysis] = {"gemini", ""};
}

void ModelRouter::upsertProvider(ProviderConfig config) {
    for (auto& p : providers_) {
        if (p.id == config.id) {
            p = std::move(config);
            return;
        }
    }
    providers_.push_back(std::move(config));
}

void ModelRouter::setRoute(TaskKind task, std::string providerId, std::string modelOverride) {
    routes_[task] = {std::move(providerId), std::move(modelOverride)};
}

const ProviderConfig* ModelRouter::findProvider(const std::string& id) const {
    for (const auto& p : providers_) {
        if (p.id == id) {
            return &p;
        }
    }
    return nullptr;
}

std::optional<RouteDecision> ModelRouter::selectForTask(TaskKind task, bool preferLocal) const {
    if (preferLocal) {
        for (const auto& p : providers_) {
            if (p.enabled && p.isLocal) {
                return RouteDecision{p.id, p.defaultModel, p.endpointUrl, true};
            }
        }
    }

    auto it = routes_.find(task);
    if (it != routes_.end()) {
        if (const auto* p = findProvider(it->second.providerId); p && p->enabled) {
            const std::string model = it->second.modelOverride.empty()
                                          ? p->defaultModel
                                          : it->second.modelOverride;
            return RouteDecision{p->id, model, p->endpointUrl, p->isLocal};
        }
    }

    for (const auto& p : providers_) {
        if (p.enabled) {
            return RouteDecision{p.id, p.defaultModel, p.endpointUrl, p.isLocal};
        }
    }
    return std::nullopt;
}

std::string ModelRouter::toJson() const {
    json provArr = json::array();
    for (const auto& p : providers_) {
        provArr.push_back({
            {"id", p.id},
            {"displayName", p.displayName},
            {"kind", providerKindKey(p.kind)},
            {"endpointUrl", p.endpointUrl},
            {"apiKeyEnvVar", p.apiKeyEnvVar},
            {"defaultModel", p.defaultModel},
            {"isLocal", p.isLocal},
            {"enabled", p.enabled},
        });
    }
    json routeObj = json::object();
    for (const auto& [task, entry] : routes_) {
        routeObj[taskKey(task)] = {
            {"providerId", entry.providerId},
            {"modelOverride", entry.modelOverride},
        };
    }
    json doc = {{"providers", std::move(provArr)}, {"routes", std::move(routeObj)}};
    return doc.dump(2);
}

bool ModelRouter::loadJson(const std::string& jsonText, std::string* errorOut) {
    json doc;
    try {
        doc = json::parse(jsonText);
    } catch (const std::exception& ex) {
        if (errorOut) *errorOut = ex.what();
        return false;
    }

    if (doc.contains("providers") && doc["providers"].is_array()) {
        providers_.clear();
        for (const auto& item : doc["providers"]) {
            if (!item.is_object()) continue;
            ProviderConfig p;
            p.id = item.value("id", std::string{});
            p.displayName = item.value("displayName", p.id);
            p.kind = parseProviderKind(item.value("kind", std::string{"openai_compat"}));
            p.endpointUrl = item.value("endpointUrl", std::string{});
            p.apiKeyEnvVar = item.value("apiKeyEnvVar", std::string{});
            p.defaultModel = item.value("defaultModel", std::string{});
            p.isLocal = item.value("isLocal", false);
            p.enabled = item.value("enabled", true);
            if (!p.id.empty()) {
                providers_.push_back(std::move(p));
            }
        }
    }

    if (doc.contains("routes") && doc["routes"].is_object()) {
        routes_.clear();
        for (auto it = doc["routes"].begin(); it != doc["routes"].end(); ++it) {
            if (auto task = parseTaskKey(it.key()); task && it.value().is_object()) {
                routes_[*task] = {
                    it.value().value("providerId", std::string{}),
                    it.value().value("modelOverride", std::string{}),
                };
            }
        }
    }
    return true;
}

} // namespace zd::ai
