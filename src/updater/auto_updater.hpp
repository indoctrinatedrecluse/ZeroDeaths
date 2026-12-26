// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "core/version.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>

namespace zd::updater {

struct UpdateInfo {
    bool checked = false;
    bool updateAvailable = false;
    std::string currentVersion = ZD_APP_VERSION;
    std::string latestVersion;
    std::string releaseTitle;
    std::string releaseNotesMarkdown;
    std::string downloadUrl;
    std::string assetName;
    std::uint64_t assetSizeBytes = 0;
    std::string sha256SumsUrl;
    std::string expectedSha256;
    std::string htmlUrl;
    std::string error;
};

struct DownloadProgress {
    std::atomic<bool> active{false};
    std::atomic<bool> finished{false};
    std::atomic<bool> ok{false};
    std::atomic<bool> verified{false};
    std::atomic<std::uint64_t> downloadedBytes{0};
    std::atomic<std::uint64_t> totalBytes{0};
    std::string error;
    std::filesystem::path savedPath;
};

struct SignatureCheckResult {
    bool ok = false;
    bool hashMismatch = false;
    std::string thumbprint;
    std::string subject;
    std::string message;
};

/// Real GitHub Releases Auto-Updater with live libcurl download progress, SHA-256 & Authenticode verification.
class AutoUpdater {
  public:
    static constexpr const char* kLatestApiUrl =
        "https://api.github.com/repos/indoctrinatedrecluse/ZeroDeaths/releases/latest";
    static constexpr const char* kPinnedCertThumbprint =
        "011AC7F1A4F7495C9214ACF3DCF0160003478782";

    static bool isNewerVersion(const std::string& currentVer, const std::string& latestVer);
    static UpdateInfo parseReleaseJson(const std::string& jsonText,
                                       const std::string& currentVer);

    /// Looks up the expected lowercase hex SHA-256 digest for `assetName` in a SHA256SUMS.txt file.
    static std::string lookupSha256InSums(const std::string& sumsText,
                                          const std::string& assetName);

    /// Computes lowercase hex SHA-256 digest of a file on disk (Windows CNG / fallback).
    static std::string computeFileSha256(const std::filesystem::path& filePath);

    /// Verifies Windows Authenticode integrity & checks signer against pinned thumbprint or trusted publisher.
    static SignatureCheckResult verifyInstallerSignature(
        const std::filesystem::path& filePath,
        const std::string& pinnedThumbprint = kPinnedCertThumbprint);

    UpdateInfo checkForUpdates(const std::string& currentVer = ZD_APP_VERSION) const;

    bool downloadUpdate(const std::string& url,
                        const std::filesystem::path& destPath,
                        DownloadProgress& progress,
                        const std::string& expectedSha256 = {}) const;

    /// Launches downloaded installer silently in update mode (auto-detects install dir) & cleans up temp files.
    static bool launchInstallerAndCleanup(const std::filesystem::path& installerPath);
    static void cleanupOldTempFiles();
};

} // namespace zd::updater
