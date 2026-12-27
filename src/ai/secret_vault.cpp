// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "ai/secret_vault.hpp"

#include <unordered_map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>
#endif

namespace zd::ai {

namespace {

constexpr const wchar_t* kRegRoot = L"Software\\ZeroDeaths\\Secrets";
constexpr const char* kB64Chars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

#ifdef _WIN32
std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

bool regWriteString(const std::wstring& valueName, const std::string& utf8Value, std::string* errOut = nullptr) {
    HKEY hKey = nullptr;
    DWORD disp = 0;
    const LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, kRegRoot, 0, nullptr,
                                    REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, &disp);
    if (rc != ERROR_SUCCESS) {
        if (errOut) *errOut = "Failed to open HKCU registry key.";
        return false;
    }
    const std::wstring wval = toWide(utf8Value);
    const DWORD bytes = static_cast<DWORD>((wval.size() + 1) * sizeof(wchar_t));
    const LONG sw = RegSetValueExW(hKey, valueName.c_str(), 0, REG_SZ,
                                   reinterpret_cast<const BYTE*>(wval.c_str()), bytes);
    RegCloseKey(hKey);
    if (sw != ERROR_SUCCESS && errOut) *errOut = "Failed to write registry value.";
    return sw == ERROR_SUCCESS;
}

bool regReadString(const std::wstring& valueName, std::string& out) {
    out.clear();
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegRoot, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExW(hKey, valueName.c_str(), nullptr, &type, nullptr, &size) != ERROR_SUCCESS ||
        type != REG_SZ || size == 0) {
        RegCloseKey(hKey);
        return false;
    }
    std::wstring wbuf(size / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(hKey, valueName.c_str(), nullptr, &type,
                         reinterpret_cast<BYTE*>(wbuf.data()), &size) != ERROR_SUCCESS) {
        RegCloseKey(hKey);
        return false;
    }
    RegCloseKey(hKey);
    while (!wbuf.empty() && wbuf.back() == L'\0') wbuf.pop_back();
    if (wbuf.empty()) return true;
    const int n = WideCharToMultiByte(CP_UTF8, 0, wbuf.c_str(), static_cast<int>(wbuf.size()),
                                      nullptr, 0, nullptr, nullptr);
    if (n <= 0) return false;
    out.resize(static_cast<std::size_t>(n));
    WideCharToMultiByte(CP_UTF8, 0, wbuf.c_str(), static_cast<int>(wbuf.size()),
                        out.data(), n, nullptr, nullptr);
    return true;
}

bool regDeleteValue(const std::wstring& valueName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegRoot, 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    const LONG rc = RegDeleteValueW(hKey, valueName.c_str());
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}
#else
std::unordered_map<std::string, std::string>& memFallback() {
    static std::unordered_map<std::string, std::string> store;
    return store;
}
#endif

} // namespace

std::string SecretVault::base64Encode(const std::vector<unsigned char>& data) {
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    int val = 0, valb = -6;
    for (unsigned char c : data) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            out.push_back(kB64Chars[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }
    if (valb > -6) out.push_back(kB64Chars[((val << 8) >> (valb + 8)) & 0x3F]);
    while (out.size() % 4) out.push_back('=');
    return out;
}

bool SecretVault::base64Decode(const std::string& encoded, std::vector<unsigned char>& out) {
    out.clear();
    static const int kRev[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
    };
    int val = 0, valb = -8;
    for (unsigned char c : encoded) {
        if (c == '=') break;
        const int d = (c < 128) ? kRev[c] : -1;
        if (d == -1) return false;
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<unsigned char>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return true;
}

bool SecretVault::storeApiKey(const std::string& providerId, const std::string& apiKey, std::string* errorOut) {
    if (providerId.empty()) {
        if (errorOut) *errorOut = "Provider ID is empty.";
        return false;
    }
    if (apiKey.empty()) {
        return deleteApiKey(providerId);
    }
#ifdef _WIN32
    DATA_BLOB inBlob{};
    inBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(apiKey.data()));
    inBlob.cbData = static_cast<DWORD>(apiKey.size());
    DATA_BLOB outBlob{};
    if (!CryptProtectData(&inBlob, L"ZeroDeaths API Key", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        if (errorOut) *errorOut = "Windows DPAPI encryption failed.";
        return false;
    }
    std::vector<unsigned char> enc(outBlob.pbData, outBlob.pbData + outBlob.cbData);
    LocalFree(outBlob.pbData);
    return regWriteString(L"key_" + toWide(providerId), base64Encode(enc), errorOut);
#else
    memFallback()["key_" + providerId] = apiKey;
    return true;
#endif
}

std::string SecretVault::loadApiKey(const std::string& providerId) {
    if (providerId.empty()) return {};
#ifdef _WIN32
    std::string b64;
    if (!regReadString(L"key_" + toWide(providerId), b64) || b64.empty()) return {};
    std::vector<unsigned char> enc;
    if (!base64Decode(b64, enc) || enc.empty()) return {};
    DATA_BLOB inBlob{};
    inBlob.pbData = enc.data();
    inBlob.cbData = static_cast<DWORD>(enc.size());
    DATA_BLOB outBlob{};
    if (!CryptUnprotectData(&inBlob, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return {};
    }
    std::string plain(reinterpret_cast<char*>(outBlob.pbData), outBlob.cbData);
    SecureZeroMemory(outBlob.pbData, outBlob.cbData);
    LocalFree(outBlob.pbData);
    return plain;
#else
    auto it = memFallback().find("key_" + providerId);
    return (it == memFallback().end()) ? std::string{} : it->second;
#endif
}

bool SecretVault::deleteApiKey(const std::string& providerId) {
    if (providerId.empty()) return false;
#ifdef _WIN32
    return regDeleteValue(L"key_" + toWide(providerId));
#else
    return memFallback().erase("key_" + providerId) > 0;
#endif
}

bool SecretVault::hasApiKey(const std::string& providerId) {
    return !loadApiKey(providerId).empty();
}

bool SecretVault::storeEndpointOverride(const std::string& providerId, const std::string& url) {
    if (providerId.empty()) return false;
    if (url.empty()) return clearEndpointOverride(providerId);
#ifdef _WIN32
    return regWriteString(L"ep_" + toWide(providerId), url);
#else
    memFallback()["ep_" + providerId] = url;
    return true;
#endif
}

std::string SecretVault::loadEndpointOverride(const std::string& providerId) {
    if (providerId.empty()) return {};
#ifdef _WIN32
    std::string out;
    regReadString(L"ep_" + toWide(providerId), out);
    return out;
#else
    auto it = memFallback().find("ep_" + providerId);
    return (it == memFallback().end()) ? std::string{} : it->second;
#endif
}

bool SecretVault::clearEndpointOverride(const std::string& providerId) {
    if (providerId.empty()) return false;
#ifdef _WIN32
    return regDeleteValue(L"ep_" + toWide(providerId));
#else
    return memFallback().erase("ep_" + providerId) > 0;
#endif
}

bool SecretVault::setBoolPref(const std::string& name, bool value) {
#ifdef _WIN32
    return regWriteString(L"pref_" + toWide(name), value ? "1" : "0");
#else
    memFallback()["pref_" + name] = value ? "1" : "0";
    return true;
#endif
}

bool SecretVault::getBoolPref(const std::string& name, bool defaultValue) {
#ifdef _WIN32
    std::string out;
    if (!regReadString(L"pref_" + toWide(name), out)) return defaultValue;
    return out == "1";
#else
    auto it = memFallback().find("pref_" + name);
    return (it == memFallback().end()) ? defaultValue : (it->second == "1");
#endif
}

} // namespace zd::ai
