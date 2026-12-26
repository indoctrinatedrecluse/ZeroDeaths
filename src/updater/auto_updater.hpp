// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>

namespace zd::updater {

struct UpdateInfo {
    bool checked = false;
    bool updateAvailable = false;
    std::string currentVersion = "0.1.0";
    std::string latestVersion;
    std::string releaseTitle;
    std::string releaseNotesMarkdown;
    std::string downloadUrl;
    std::string assetName;
    std::uint64_t assetSizeBytes = 0;
    std::string htmlUrl;
    std::string error;
};

struct DownloadProgress {
    std::atomic<bool> active{false};
    std::atomic<bool> finished{false};
    std::atomic<bool> ok{false};
    std::atomic<std::uint64_t> downloadedBytes{0};
    std::atomic<std::uint64_t> totalBytes{0};
    std::string error;
    std::filesystem::path savedPath;
};

/// Real GitHub Releases Auto-Updater with live libcurl download progress & cleanup.
class AutoUpdater {
  public:
    static constexpr const char* kLatestApiUrl =
        "https://api.github.com/repos/indoctrinatedrecluse/ZeroDeaths/releases/latest";

    static bool isNewerVersion(const std::string& currentVer, const std::string& latestVer);
    static UpdateInfo parseReleaseJson(const std::string& jsonText,
                                       const std::string& currentVer);

    UpdateInfo checkForUpdates(const std::string& currentVer = "0.1.0") const;

    bool downloadUpdate(const std::string& url,
                        const std::filesystem::path& destPath,
                        DownloadProgress& progress) const;

    /// Launches downloaded installer silently in update mode (auto-detects install dir) & cleans up temp files.
    static bool launchInstallerAndCleanup(const std::filesystem::path& installerPath);
    static void cleanupOldTempFiles();
};

} // namespace zd::updater
