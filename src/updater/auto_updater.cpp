// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "updater/auto_updater.hpp"

#include "json.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace zd::updater {

namespace {

using json = nlohmann::json;

std::vector<int> parseSemver(const std::string& raw) {
    std::vector<int> parts;
    std::string cur;
    for (unsigned char c : raw) {
        if (std::isdigit(c)) cur.push_back(static_cast<char>(c));
        else if (!cur.empty()) {
            parts.push_back(std::atoi(cur.c_str()));
            cur.clear();
        }
    }
    if (!cur.empty()) parts.push_back(std::atoi(cur.c_str()));
    while (parts.size() < 3) parts.push_back(0);
    return parts;
}

std::size_t writeStringCb(char* ptr, std::size_t size, std::size_t nmemb, void* ud) {
    static_cast<std::string*>(ud)->append(ptr, size * nmemb);
    return size * nmemb;
}

std::size_t writeFileCb(char* ptr, std::size_t size, std::size_t nmemb, void* ud) {
    auto* out = static_cast<std::ofstream*>(ud);
    out->write(ptr, static_cast<std::streamsize>(size * nmemb));
    return size * nmemb;
}

int progressCb(void* ud, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
    auto* p = static_cast<DownloadProgress*>(ud);
    if (dltotal > 0) p->totalBytes.store(static_cast<std::uint64_t>(dltotal));
    p->downloadedBytes.store(static_cast<std::uint64_t>(std::max<curl_off_t>(0, dlnow)));
    return 0;
}

std::filesystem::path tempUpdateDir() {
    return std::filesystem::temp_directory_path() / "ZeroDeathsUpdater";
}

} // namespace

bool AutoUpdater::isNewerVersion(const std::string& currentVer, const std::string& latestVer) {
    const auto a = parseSemver(currentVer);
    const auto b = parseSemver(latestVer);
    const std::size_t n = std::max(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int av = (i < a.size()) ? a[i] : 0;
        const int bv = (i < b.size()) ? b[i] : 0;
        if (bv > av) return true;
        if (bv < av) return false;
    }
    return false;
}

UpdateInfo AutoUpdater::parseReleaseJson(const std::string& jsonText, const std::string& currentVer) {
    UpdateInfo info;
    info.checked = true;
    info.currentVersion = currentVer;
    json j = json::parse(jsonText, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        info.error = "Invalid release JSON response.";
        return info;
    }
    if (j.contains("message") && !j.contains("tag_name")) {
        info.error = j.value("message", std::string{"No release published yet."});
        return info;
    }
    std::string tag = j.value("tag_name", std::string{});
    if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag = tag.substr(1);
    info.latestVersion = tag;
    info.releaseTitle = j.value("name", tag);
    info.releaseNotesMarkdown = j.value("body", std::string{"No release notes provided."});
    info.htmlUrl = j.value("html_url", std::string{});
    info.updateAvailable = !tag.empty() && isNewerVersion(currentVer, tag);

    if (j.contains("assets") && j["assets"].is_array()) {
        for (const auto& a : j["assets"]) {
            if (!a.is_object()) continue;
            const std::string name = a.value("name", std::string{});
            // Prefer Setup installer exe over portable zip
            if (name.find("Setup") != std::string::npos && name.find(".exe") != std::string::npos) {
                info.assetName = name;
                info.downloadUrl = a.value("browser_download_url", std::string{});
                info.assetSizeBytes = a.value("size", static_cast<std::uint64_t>(0));
                break;
            }
            if (info.downloadUrl.empty() && name.find(".zip") != std::string::npos) {
                info.assetName = name;
                info.downloadUrl = a.value("browser_download_url", std::string{});
                info.assetSizeBytes = a.value("size", static_cast<std::uint64_t>(0));
            }
        }
    }
    return info;
}

UpdateInfo AutoUpdater::checkForUpdates(const std::string& currentVer) const {
    UpdateInfo info;
    info.checked = true;
    info.currentVersion = currentVer;
    CURL* curl = curl_easy_init();
    if (!curl) {
        info.error = "curl_easy_init failed.";
        return info;
    }
    std::string body;
    curl_slist* hdrs = nullptr;
    hdrs = curl_slist_append(hdrs, "Accept: application/vnd.github+json");
    curl_easy_setopt(curl, CURLOPT_URL, kLatestApiUrl);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeStringCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 12L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "ZeroDeaths-Updater/0.1.0");
    long code = 0;
    const CURLcode rc = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK) {
        info.error = curl_easy_strerror(rc);
        return info;
    }
    if (code == 404) {
        info.error = "No published releases found yet.";
        return info;
    }
    return parseReleaseJson(body, currentVer);
}

bool AutoUpdater::downloadUpdate(const std::string& url,
                                 const std::filesystem::path& destPath,
                                 DownloadProgress& progress) const {
    progress.active.store(true);
    progress.finished.store(false);
    progress.ok.store(false);
    progress.downloadedBytes.store(0);
    progress.totalBytes.store(0);
    progress.error.clear();
    progress.savedPath = destPath;

    std::error_code ec;
    if (destPath.has_parent_path()) std::filesystem::create_directories(destPath.parent_path(), ec);
    std::ofstream out(destPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        progress.error = "Could not create temp update file.";
        progress.active.store(false);
        progress.finished.store(true);
        return false;
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        progress.error = "curl_easy_init failed.";
        progress.active.store(false);
        progress.finished.store(true);
        return false;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeFileCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progressCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progress);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 300L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "ZeroDeaths-Updater/0.1.0");
    const CURLcode rc = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    out.close();

    const bool ok = (rc == CURLE_OK && code >= 200 && code < 300);
    if (!ok) {
        progress.error = (rc != CURLE_OK) ? curl_easy_strerror(rc) : ("HTTP " + std::to_string(code));
        std::filesystem::remove(destPath, ec);
    }
    progress.ok.store(ok);
    progress.active.store(false);
    progress.finished.store(true);
    return ok;
}

bool AutoUpdater::launchInstallerAndCleanup(const std::filesystem::path& installerPath) {
#ifdef _WIN32
    const std::string params = "/UPDATE /CLEANUP \"" + installerPath.string() + "\"";
    HINSTANCE h = ShellExecuteA(nullptr, "open", installerPath.string().c_str(),
                                params.c_str(), nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<std::intptr_t>(h) > 32;
#else
    (void)installerPath;
    return false;
#endif
}

void AutoUpdater::cleanupOldTempFiles() {
    std::error_code ec;
    const auto dir = tempUpdateDir();
    if (std::filesystem::is_directory(dir, ec)) {
        std::filesystem::remove_all(dir, ec);
    }
}

} // namespace zd::updater
