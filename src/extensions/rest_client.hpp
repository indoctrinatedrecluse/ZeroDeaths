// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "preservation/preservation_service.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct RestRequestItem {
    std::string id;
    std::string name;
    std::string method = "GET"; // GET, POST, PUT, PATCH, DELETE
    std::string url;
    std::string headersText; // one "Key: Value" per line
    std::string body;
};

struct RestResponse {
    bool ok = false;
    long statusCode = 0;
    double elapsedMs = 0.0;
    std::string headersText;
    std::string body;
    std::string prettyBody;
    std::string error;
};

/// Real libcurl-powered HTTP / REST API Client Lab (`zd.net.rest`).
class RestClient {
  public:
    static constexpr const char* kExtensionId = "zd.net.rest";
    static constexpr const char* kResourceKey = "net.rest";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);

    static std::vector<std::string> parseHeadersText(const std::string& headersText);
    static std::string prettyPrintIfJson(const std::string& raw);

    RestResponse execute(const RestRequestItem& req,
                         zd::events::EventHub* pulse = nullptr,
                         long timeoutSeconds = 20) const;

    const std::vector<RestRequestItem>& collection() const { return collection_; }
    bool upsertRequest(RestRequestItem item,
                       zd::resolver::OperationCoordinator& coordinator,
                       zd::events::EventHub& pulse,
                       std::string* errorOut = nullptr);
    bool removeRequest(const std::string& id,
                       zd::resolver::OperationCoordinator& coordinator,
                       zd::events::EventHub& pulse,
                       std::string* errorOut = nullptr);

    bool loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse = nullptr);
    bool saveToFile(const std::filesystem::path& filePath,
                    zd::preservation::PreservationService& preservation,
                    zd::resolver::OperationCoordinator& coordinator,
                    zd::events::EventHub& pulse,
                    std::string* errorOut = nullptr) const;

    static std::string toJson(const std::vector<RestRequestItem>& items);
    static bool fromJson(const std::string& jsonText, std::vector<RestRequestItem>& out);

  private:
    std::vector<RestRequestItem> collection_;
};

} // namespace zd::extensions
