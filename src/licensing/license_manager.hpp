// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "core/version.hpp"

#include <cstdint>
#include <mutex>
#include <string>

namespace zd::licensing {

enum class LicenseTier {
    Trial,
    User,
    Dev,
    Admin,
    Expired
};

struct LicenseState {
    LicenseTier tier = LicenseTier::Trial;
    std::string prefix = "TRIAL"; // "TRIAL", "USER", "DEV", "ADM"
    std::string licenseKey;       // decrypted in memory only
    std::string username;
    std::string hwid;
    std::string expiresAtIso;
    std::string trialStartedIso;
    std::string lastStatusMessage;
    int daysRemaining = 60;
    bool valid = true;
    bool isPaid() const {
        return valid && (tier == LicenseTier::User || tier == LicenseTier::Dev || tier == LicenseTier::Admin);
    }
    bool isLockedOut() const {
        return !valid || tier == LicenseTier::Expired;
    }
};

struct LicenseOpResult {
    bool ok = false;
    std::string message;
    LicenseState state;
};

/// Real Licensor API client + DPAPI-encrypted Windows Registry persistence + HWID node-locking.
/// Server contract verified directly against D:\Projects\Licensor.
class LicenseManager {
  public:
    static constexpr const char* kDefaultServerUrl = "https://licensor-h5zdysrkqa-uc.a.run.app";
    static constexpr const char* kProductId = "zero-deaths";
    static constexpr int kTrialDays = 60;

    LicenseManager();

    /// Computes a stable SHA-256 hardware fingerprint (machine GUID + hostname + OS + arch).
    static std::string computeHwid();

    /// Loads encrypted license or persistent 60-day trial state from Registry.
    void loadFromStore();

    /// Saves current license state encrypted via DPAPI to Registry (survives uninstall/reinstall).
    bool saveToStore() const;

    LicenseState state() const {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return state_;
    }
    static const char* tierLabel(LicenseTier tier);
    static LicenseTier tierFromPrefix(const std::string& keyOrPrefix);

    /// True if `extensionId` requires an active Paid license (USER/DEV/ADM).
    /// Language support, snippets, core editor, build, debug, VCS core, terminal,
    /// docs browser, keybinds, Foundry/Resolve, and Pulse are ALWAYS free!
    static bool isExtensionGated(const std::string& extensionId);

    /// Returns true if the extension is currently allowed to run under the active license.
    bool canUseExtension(const std::string& extensionId) const;

    /// Activates a paid license via POST /api/v1/license/activate.
    /// ADM-xxxx-xxxx-xxxx skips password check (records username + HWID).
    /// USER- / DEV- verify username + password + HWID.
    LicenseOpResult activate(const std::string& licenseKey,
                             const std::string& username,
                             const std::string& password,
                             const std::string& appVersion = ZD_APP_VERSION);

    /// Validates active paid license heartbeat via POST /api/v1/license/validate.
    LicenseOpResult revalidate();

    /// Deactivates seat via POST /api/v1/license/deactivate (best-effort) and reverts to persistent 60-day trial.
    LicenseOpResult removeLicense(const std::string& password = {});

    void setServerUrl(std::string url) { serverUrl_ = std::move(url); }
    const std::string& serverUrl() const { return serverUrl_; }

  private:
    static std::string isoNow();
    static std::string epochToIso(std::int64_t epochSec);
    static int daysBetweenIso(const std::string& startIso, const std::string& endIso);
    void evaluateTrialState();

    mutable std::recursive_mutex mutex_;
    std::string serverUrl_ = kDefaultServerUrl;
    LicenseState state_;
    std::string lastSeenIso_;
};

} // namespace zd::licensing
