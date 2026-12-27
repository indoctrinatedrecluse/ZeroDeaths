// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/rest_client.hpp"

#include "json.hpp"

#include <curl/curl.h>

#include <chrono>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

std::size_t restWriteBody(char* ptr, std::size_t size, std::size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

std::size_t restWriteHeader(char* ptr, std::size_t size, std::size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

} // namespace

void RestClient::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "HTTP / REST API Client Lab";
    m.version = "1.0.0";
    m.kind = ExtensionKind::ToolIntegration;
    m.capabilities = {"network.http", "workspace.write"};
    m.provides = {"net.rest"};
    m.ownsTargets = {"rest_client_panel"};
    m.priority = 52;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.rest";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "REST_CLIENT_READY";
        ev.title = "HTTP / REST API Client Lab loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::vector<std::string> RestClient::parseHeadersText(const std::string& headersText) {
    std::vector<std::string> out;
    std::istringstream iss(headersText);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find(':') != std::string::npos) out.push_back(line);
    }
    return out;
}

std::string RestClient::prettyPrintIfJson(const std::string& raw) {
    if (raw.empty()) return {};
    try {
        const auto j = nlohmann::json::parse(raw);
        return j.dump(2);
    } catch (...) {
        return raw;
    }
}

RestResponse RestClient::execute(const RestRequestItem& req,
                                 zd::events::EventHub* pulse,
                                 long timeoutSeconds) const {
    RestResponse resp;
    if (req.url.empty()) {
        resp.error = "Request URL is empty.";
        return resp;
    }
    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "curl_easy_init failed.";
        return resp;
    }

    curl_slist* hlist = nullptr;
    for (const auto& h : parseHeadersText(req.headersText)) {
        hlist = curl_slist_append(hlist, h.c_str());
    }
    if (!req.body.empty() && req.headersText.find("Content-Type") == std::string::npos &&
        req.headersText.find("content-type") == std::string::npos) {
        hlist = curl_slist_append(hlist, "Content-Type: application/json");
    }

    curl_easy_setopt(curl, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, req.method.empty() ? "GET" : req.method.c_str());
    if (hlist) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hlist);
    if (!req.body.empty() && req.method != "GET") {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(req.body.size()));
    }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, restWriteBody);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, restWriteHeader);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &resp.headersText);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "ZeroDeaths-RestLab/1.0");

    const auto t0 = std::chrono::steady_clock::now();
    const CURLcode rc = curl_easy_perform(curl);
    const auto t1 = std::chrono::steady_clock::now();
    resp.elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.statusCode);

    if (rc != CURLE_OK) {
        resp.error = curl_easy_strerror(rc);
        resp.ok = false;
    } else {
        resp.ok = (resp.statusCode >= 200 && resp.statusCode < 400);
        resp.prettyBody = prettyPrintIfJson(resp.body);
    }

    curl_slist_free_all(hlist);
    curl_easy_cleanup(curl);

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.rest";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = resp.ok ? zd::events::EventSeverity::Info : zd::events::EventSeverity::Warning;
        ev.code = resp.ok ? "REST_REQUEST_OK" : "REST_REQUEST_FAILED";
        ev.title = req.method + " " + req.url + " -> " + std::to_string(resp.statusCode);
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return resp;
}

bool RestClient::upsertRequest(RestRequestItem item,
                               zd::resolver::OperationCoordinator& coordinator,
                               zd::events::EventHub& pulse,
                               std::string* errorOut) {
    if (item.url.empty()) {
        if (errorOut) *errorOut = "URL required.";
        return false;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "REST collection busy.";
        return false;
    }
    if (item.id.empty()) item.id = "req-" + std::to_string(collection_.size() + 1);
    if (item.name.empty()) item.name = item.method + " " + item.url;
    bool updated = false;
    for (auto& existing : collection_) {
        if (existing.id == item.id) {
            existing = item;
            updated = true;
            break;
        }
    }
    if (!updated) collection_.push_back(item);
    coordinator.release(lease);

    zd::events::PulseEvent ev;
    ev.source = "ext.rest";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = zd::events::EventSeverity::Info;
    ev.code = updated ? "REST_REQUEST_UPDATED" : "REST_REQUEST_ADDED";
    ev.title = "Saved REST request: " + item.name;
    ev.actions = {"inspect_extensions"};
    pulse.publish(std::move(ev));
    return true;
}

bool RestClient::removeRequest(const std::string& id,
                               zd::resolver::OperationCoordinator& coordinator,
                               zd::events::EventHub& pulse,
                               std::string* errorOut) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "REST collection busy.";
        return false;
    }
    const std::size_t before = collection_.size();
    collection_.erase(std::remove_if(collection_.begin(), collection_.end(),
                                     [&](const RestRequestItem& r) { return r.id == id; }),
                      collection_.end());
    coordinator.release(lease);
    if (collection_.size() == before) return false;

    zd::events::PulseEvent ev;
    ev.source = "ext.rest";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = zd::events::EventSeverity::Info;
    ev.code = "REST_REQUEST_REMOVED";
    ev.title = "Removed REST request: " + id;
    ev.actions = {"inspect_extensions"};
    pulse.publish(std::move(ev));
    return true;
}

namespace {
std::string redactHeaderTextForStorage(const std::string& headersText) {
    std::istringstream iss(headersText);
    std::string line;
    std::string out;
    while (std::getline(iss, line)) {
        std::string clean = line;
        if (!clean.empty() && clean.back() == '\r') clean.pop_back();
        const std::size_t colon = clean.find(':');
        if (colon != std::string::npos) {
            std::string name = clean.substr(0, colon);
            for (char& c : name) {
                if (c == '-') c = '_';
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
            const bool sensitive = name == "AUTHORIZATION" || name == "PROXY_AUTHORIZATION" ||
                                   name == "X_API_KEY" || name == "API_KEY" ||
                                   name == "X_GOOG_API_KEY" || name == "COOKIE" ||
                                   name == "SET_COOKIE";
            if (sensitive) clean = clean.substr(0, colon + 1) + " ***redacted***";
        }
        out += clean;
        out += '\n';
    }
    return out;
}
} // namespace

std::string RestClient::toJson(const std::vector<RestRequestItem>& items) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& r : items) {
        arr.push_back({
            {"id", r.id}, {"name", r.name}, {"method", r.method},
            {"url", r.url}, {"headersText", redactHeaderTextForStorage(r.headersText)}, {"body", r.body},
        });
    }
    return arr.dump(2);
}

bool RestClient::fromJson(const std::string& jsonText, std::vector<RestRequestItem>& out) {
    out.clear();
    nlohmann::json arr;
    try { arr = nlohmann::json::parse(jsonText); } catch (...) { return false; }
    if (!arr.is_array()) return false;
    auto sfield = [](const nlohmann::json& j, const char* key, const std::string& fallback = {}) {
        if (!j.contains(key) || !j[key].is_string()) return fallback;
        return j[key].get<std::string>();
    };
    try {
        for (const auto& j : arr) {
            if (!j.is_object()) continue;
            RestRequestItem item;
            item.id = sfield(j, "id");
            item.name = sfield(j, "name");
            item.method = sfield(j, "method", "GET");
            item.url = sfield(j, "url");
            item.headersText = sfield(j, "headersText");
            item.body = sfield(j, "body");
            out.push_back(std::move(item));
        }
    } catch (...) {
        out.clear();
        return false;
    }
    return true;
}

bool RestClient::loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* /*pulse*/) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::vector<RestRequestItem> loaded;
    if (!fromJson(ss.str(), loaded)) return false;
    collection_ = std::move(loaded);
    return true;
}

bool RestClient::saveToFile(const std::filesystem::path& filePath,
                            zd::preservation::PreservationService& preservation,
                            zd::resolver::OperationCoordinator& coordinator,
                            zd::events::EventHub& pulse,
                            std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "REST collection busy.";
        return false;
    }
    const auto res = preservation.atomicSave(filePath, toJson(collection_), "rest-collection-save");
    coordinator.release(lease);
    if (!res.ok) {
        if (errorOut) *errorOut = res.error;
        return false;
    }
    zd::events::PulseEvent ev;
    ev.source = "ext.rest";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = zd::events::EventSeverity::Info;
    ev.code = "REST_COLLECTION_SAVED";
    ev.title = "Saved REST collection (" + std::to_string(collection_.size()) + ")";
    ev.actions = {"inspect_extensions"};
    pulse.publish(std::move(ev));
    return true;
}

} // namespace zd::extensions
