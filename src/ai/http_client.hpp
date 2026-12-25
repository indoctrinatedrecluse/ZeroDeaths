// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "ai/model_router.hpp"
#include "json.hpp"

#include <functional>
#include <future>
#include <string>
#include <vector>

namespace zd::ai {

struct HttpResponse {
    bool ok = false;
    long statusCode = 0;
    std::string body;
    std::string error;
};

/// Real async HTTP transport using `libcurl` (already linked via vcpkg)
/// for OpenAI-compatible, Anthropic-compatible, Gemini, Ollama, and llama.cpp server calls.
class AiHttpClient {
  public:
    static HttpResponse postJson(const std::string& url,
                                 const std::string& jsonBody,
                                 const std::vector<std::string>& headers = {},
                                 long timeoutSeconds = 30);

    static std::future<HttpResponse> postJsonAsync(const std::string& url,
                                                   const std::string& jsonBody,
                                                   const std::vector<std::string>& headers = {},
                                                   long timeoutSeconds = 30);

    /// Builds a provider-appropriate request URL, headers (reading API key from env var only),
    /// and JSON payload for a single-turn chat/completion prompt.
    static bool buildCompletionRequest(const ProviderConfig& provider,
                                       const std::string& model,
                                       const std::string& prompt,
                                       std::string& urlOut,
                                       std::vector<std::string>& headersOut,
                                       std::string& bodyOut);

    /// Dispatches a routed prompt asynchronously without blocking the ImGui frame.
    static std::future<HttpResponse> sendPromptAsync(const ProviderConfig& provider,
                                                     const std::string& model,
                                                     const std::string& prompt,
                                                     long timeoutSeconds = 30);

    /// Extracts human-readable assistant text from OpenAI/Ollama/llama.cpp,
    /// Anthropic, or Gemini JSON response bodies. Falls back to `responseBody`
    /// if the payload is not JSON or does not match a known schema.
    static std::string extractResponseText(ProviderKind kind,
                                           const std::string& responseBody);
};

} // namespace zd::ai
