// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <string>
#include <vector>

namespace zd::ai {

/// Encrypted per-user API key & custom endpoint URL vault.
/// On Windows, encrypts secrets with DPAPI (`CryptProtectData`) and stores them
/// in `HKCU\Software\ZeroDeaths\Secrets` so they survive uninstalls/reinstalls/updates.
class SecretVault {
  public:
    static bool storeApiKey(const std::string& providerId, const std::string& apiKey, std::string* errorOut = nullptr);
    static std::string loadApiKey(const std::string& providerId);
    static bool deleteApiKey(const std::string& providerId);
    static bool hasApiKey(const std::string& providerId);

    static bool storeEndpointOverride(const std::string& providerId, const std::string& url);
    static std::string loadEndpointOverride(const std::string& providerId);
    static bool clearEndpointOverride(const std::string& providerId);

    static bool setBoolPref(const std::string& name, bool value);
    static bool getBoolPref(const std::string& name, bool defaultValue = false);

    static std::string base64Encode(const std::vector<unsigned char>& data);
    static bool base64Decode(const std::string& encoded, std::vector<unsigned char>& out);
};

} // namespace zd::ai
