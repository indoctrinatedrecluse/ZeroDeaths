// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "ai/http_client.hpp"

#include <curl/curl.h>

#include <cstdlib>

namespace zd::ai {

namespace {

using json = nlohmann::json;

std::size_t writeCallback(char* ptr, std::size_t size, std::size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

std::string readEnvVar(const std::string& name) {
    if (name.empty()) {
        return {};
    }
    const char* val = std::getenv(name.c_str());
    return val ? std::string(val) : std::string{};
}

} // namespace

HttpResponse AiHttpClient::postJson(const std::string& url,
                                    const std::string& jsonBody,
                                    const std::vector<std::string>& headers,
                                    long timeoutSeconds) {
    HttpResponse resp;
    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "curl_easy_init failed";
        return resp;
    }

    curl_slist* headerList = nullptr;
    headerList = curl_slist_append(headerList, "Content-Type: application/json");
    for (const auto& h : headers) {
        headerList = curl_slist_append(headerList, h.c_str());
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonBody.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(jsonBody.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);

    const CURLcode rc = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.statusCode);
    if (rc != CURLE_OK) {
        resp.error = curl_easy_strerror(rc);
        resp.ok = false;
    } else {
        resp.ok = (resp.statusCode >= 200 && resp.statusCode < 300);
        if (!resp.ok && resp.error.empty()) {
            resp.error = "HTTP " + std::to_string(resp.statusCode);
        }
    }

    curl_slist_free_all(headerList);
    curl_easy_cleanup(curl);
    return resp;
}

std::future<HttpResponse> AiHttpClient::postJsonAsync(const std::string& url,
                                                      const std::string& jsonBody,
                                                      const std::vector<std::string>& headers,
                                                      long timeoutSeconds) {
    return std::async(std::launch::async, [=]() {
        return postJson(url, jsonBody, headers, timeoutSeconds);
    });
}

bool AiHttpClient::buildCompletionRequest(const ProviderConfig& provider,
                                          const std::string& model,
                                          const std::string& prompt,
                                          std::string& urlOut,
                                          std::vector<std::string>& headersOut,
                                          std::string& bodyOut) {
    headersOut.clear();
    const std::string apiKey = readEnvVar(provider.apiKeyEnvVar);
    const std::string activeModel = model.empty() ? provider.defaultModel : model;

    if (provider.kind == ProviderKind::AnthropicCompatible) {
        urlOut = provider.endpointUrl + "/v1/messages";
        if (!apiKey.empty()) headersOut.push_back("x-api-key: " + apiKey);
        headersOut.push_back("anthropic-version: 2023-06-01");
        bodyOut = json{
            {"model", activeModel},
            {"max_tokens", 1024},
            {"messages", json::array({{{"role", "user"}, {"content", prompt}}})},
        }.dump();
        return true;
    }

    if (provider.kind == ProviderKind::Gemini) {
        urlOut = provider.endpointUrl + "/v1beta/models/" + activeModel + ":generateContent";
        if (!apiKey.empty()) headersOut.push_back("x-goog-api-key: " + apiKey);
        bodyOut = json{
            {"contents", json::array({{{"parts", json::array({{{"text", prompt}}})}}})},
        }.dump();
        return true;
    }

    // OpenAI-compatible, Ollama (/v1), and llama.cpp server (/v1)
    urlOut = provider.endpointUrl;
    if (!urlOut.empty() && urlOut.back() == '/') urlOut.pop_back();
    urlOut += "/chat/completions";
    if (!apiKey.empty()) headersOut.push_back("Authorization: Bearer " + apiKey);
    bodyOut = json{
        {"model", activeModel},
        {"messages", json::array({{{"role", "user"}, {"content", prompt}}})},
    }.dump();
    return true;
}

std::future<HttpResponse> AiHttpClient::sendPromptAsync(const ProviderConfig& provider,
                                                        const std::string& model,
                                                        const std::string& prompt,
                                                        long timeoutSeconds) {
    std::string url;
    std::vector<std::string> headers;
    std::string body;
    buildCompletionRequest(provider, model, prompt, url, headers, body);
    return postJsonAsync(url, body, headers, timeoutSeconds);
}

std::string AiHttpClient::extractResponseText(ProviderKind kind,
                                              const std::string& responseBody) {
    if (responseBody.empty()) {
        return {};
    }
    json doc = json::parse(responseBody, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        return responseBody;
    }

    if (kind == ProviderKind::AnthropicCompatible) {
        if (doc.contains("content") && doc["content"].is_array()) {
            std::string combined;
            for (const auto& block : doc["content"]) {
                if (block.is_object() && block.value("type", std::string{}) == "text" &&
                    block.contains("text") && block["text"].is_string()) {
                    if (!combined.empty()) combined.push_back('\n');
                    combined += block["text"].get<std::string>();
                }
            }
            if (!combined.empty()) return combined;
        }
        return responseBody;
    }

    if (kind == ProviderKind::Gemini) {
        if (doc.contains("candidates") && doc["candidates"].is_array() && !doc["candidates"].empty()) {
            const auto& cand = doc["candidates"][0];
            if (cand.is_object() && cand.contains("content") && cand["content"].is_object()) {
                const auto& parts = cand["content"].value("parts", json::array());
                std::string combined;
                for (const auto& p : parts) {
                    if (p.is_object() && p.contains("text") && p["text"].is_string()) {
                        combined += p["text"].get<std::string>();
                    }
                }
                if (!combined.empty()) return combined;
            }
        }
        return responseBody;
    }

    // OpenAI-compatible, Ollama (/v1), and llama.cpp server (/v1)
    if (doc.contains("choices") && doc["choices"].is_array() && !doc["choices"].empty()) {
        const auto& choice = doc["choices"][0];
        if (choice.is_object()) {
            if (choice.contains("message") && choice["message"].is_object() &&
                choice["message"].contains("content") && choice["message"]["content"].is_string()) {
                return choice["message"]["content"].get<std::string>();
            }
            if (choice.contains("text") && choice["text"].is_string()) {
                return choice["text"].get<std::string>();
            }
        }
    }
    // Ollama native /api/generate or /api/chat fallback
    if (doc.contains("message") && doc["message"].is_object() &&
        doc["message"].contains("content") && doc["message"]["content"].is_string()) {
        return doc["message"]["content"].get<std::string>();
    }
    if (doc.contains("response") && doc["response"].is_string()) {
        return doc["response"].get<std::string>();
    }
    return responseBody;
}

} // namespace zd::ai
