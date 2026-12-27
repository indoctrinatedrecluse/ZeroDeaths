// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "core/version.hpp"
#include "licensing/license_manager.hpp"

#include "ai/secret_vault.hpp"
#include "json.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#pragma comment(lib, "bcrypt.lib")
#endif

namespace zd::licensing {

namespace {

using json = nlohmann::json;

constexpr const wchar_t* kLicRegRoot = L"Software\\ZeroDeaths\\License";

std::size_t curlWrite(char* ptr, std::size_t size, std::size_t nmemb, void* ud) {
    auto* out = static_cast<std::string*>(ud);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

std::string toUpper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    return s;
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

bool parseIsoToEpoch(const std::string& iso, std::int64_t& out) {
    if (iso.size() < 10) return false;
    int y = 0, m = 0, d = 0, h = 0, mi = 0, s = 0;
    if (std::sscanf(iso.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &y, &m, &d, &h, &mi, &s) < 3) {
        return false;
    }
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = s;
#ifdef _WIN32
    out = static_cast<std::int64_t>(_mkgmtime(&tm));
#else
    out = static_cast<std::int64_t>(timegm(&tm));
#endif
    return out > 0;
}

#ifdef _WIN32
std::string sha256Hex(const std::string& input) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    std::string hex;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        DWORD hashLen = 32, cbData = 0;
        BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cbData, 0);
        if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
            BCryptHashData(hHash, reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
                           static_cast<ULONG>(input.size()), 0);
            std::vector<unsigned char> digest(hashLen);
            if (BCryptFinishHash(hHash, digest.data(), hashLen, 0) == 0) {
                std::ostringstream oss;
                for (unsigned char b : digest) {
                    oss << std::hex << std::setw(2) << std::setfill('0') << std::uppercase << static_cast<int>(b);
                }
                hex = oss.str();
            }
            BCryptDestroyHash(hHash);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return hex;
}

bool regWriteEncrypted(const wchar_t* name, const std::string& plain) {
    HKEY hKey = nullptr;
    DWORD disp = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kLicRegRoot, 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, &disp) != ERROR_SUCCESS) {
        return false;
    }
    DATA_BLOB inB{static_cast<DWORD>(plain.size()), reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()))};
    DATA_BLOB outB{};
    bool ok = false;
    if (CryptProtectData(&inB, L"ZeroDeaths License", nullptr, nullptr, nullptr,
                         CRYPTPROTECT_UI_FORBIDDEN, &outB)) {
        std::vector<unsigned char> enc(outB.pbData, outB.pbData + outB.cbData);
        LocalFree(outB.pbData);
        const std::string b64 = zd::ai::SecretVault::base64Encode(enc);
        std::wstring wb64(b64.begin(), b64.end());
        ok = RegSetValueExW(hKey, name, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(wb64.c_str()),
                            static_cast<DWORD>((wb64.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }
    RegCloseKey(hKey);
    return ok;
}

bool regReadEncrypted(const wchar_t* name, std::string& out) {
    out.clear();
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kLicRegRoot, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, sz = 0;
    if (RegQueryValueExW(hKey, name, nullptr, &type, nullptr, &sz) != ERROR_SUCCESS ||
        type != REG_SZ || sz == 0) {
        RegCloseKey(hKey);
        return false;
    }
    std::wstring wbuf(sz / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(hKey, name, nullptr, &type,
                         reinterpret_cast<BYTE*>(wbuf.data()), &sz) != ERROR_SUCCESS) {
        RegCloseKey(hKey);
        return false;
    }
    RegCloseKey(hKey);
    while (!wbuf.empty() && wbuf.back() == L'\0') wbuf.pop_back();
    std::string b64;
    b64.reserve(wbuf.size());
    for (wchar_t wc : wbuf) b64.push_back(static_cast<char>(wc));
    std::vector<unsigned char> enc;
    if (!zd::ai::SecretVault::base64Decode(b64, enc) || enc.empty()) return false;
    DATA_BLOB inB{static_cast<DWORD>(enc.size()), enc.data()};
    DATA_BLOB outB{};
    if (!CryptUnprotectData(&inB, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &outB)) {
        return false;
    }
    out.assign(reinterpret_cast<char*>(outB.pbData), outB.cbData);
    SecureZeroMemory(outB.pbData, outB.cbData);
    LocalFree(outB.pbData);
    return true;
}

std::string readMachineGuid() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography",
                      0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
        return {};
    }
    wchar_t buf[128]{};
    DWORD sz = sizeof(buf);
    std::string out;
    if (RegQueryValueExW(hKey, L"MachineGuid", nullptr, nullptr,
                         reinterpret_cast<BYTE*>(buf), &sz) == ERROR_SUCCESS) {
        for (wchar_t wc : buf) {
            if (wc == 0) break;
            out.push_back(static_cast<char>(wc));
        }
    }
    RegCloseKey(hKey);
    return out;
}
#endif

struct HttpPostRes {
    bool netOk = false;
    long code = 0;
    std::string body;
    std::string error;
};

HttpPostRes postJson(const std::string& url, const std::string& jsonBody) {
    HttpPostRes res;
    CURL* curl = curl_easy_init();
    if (!curl) {
        res.error = "curl_easy_init failed";
        return res;
    }
    curl_slist* hdrs = nullptr;
    hdrs = curl_slist_append(hdrs, "Content-Type: application/json");
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonBody.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(jsonBody.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWrite);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &res.body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "ZeroDeaths-LicensorClient/" ZD_APP_VERSION);
    const CURLcode rc = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &res.code);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK) {
        res.error = curl_easy_strerror(rc);
        return res;
    }
    res.netOk = true;
    return res;
}

std::string getMachineName() {
#ifdef _WIN32
    char buf[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD n = sizeof(buf);
    if (GetComputerNameA(buf, &n)) return buf;
#endif
    return "workstation";
}

} // namespace

LicenseManager::LicenseManager() {
    state_.hwid = computeHwid();
    loadFromStore();
}

std::string LicenseManager::isoNow() {
    return epochToIso(static_cast<std::int64_t>(std::time(nullptr)));
}

std::string LicenseManager::epochToIso(std::int64_t epochSec) {
    const std::time_t tt = static_cast<std::time_t>(epochSec);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &tt);
#else
    gmtime_r(&tt, &tm);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

int LicenseManager::daysBetweenIso(const std::string& startIso, const std::string& endIso) {
    std::int64_t t0 = 0, t1 = 0;
    if (!parseIsoToEpoch(startIso, t0) || !parseIsoToEpoch(endIso, t1)) return 0;
    return static_cast<int>((t1 - t0) / 86400);
}

std::string LicenseManager::computeHwid() {
#ifdef _WIN32
    const std::string guid = readMachineGuid();
    const std::string raw = guid + "|" + getMachineName() + "|windows-amd64";
    const std::string hex = sha256Hex(raw);
    if (hex.size() >= 24) return "HWID-" + hex.substr(0, 24);
#endif
    const std::string fallback = getMachineName() + "|zd-node";
    std::size_t h = std::hash<std::string>{}(fallback);
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "HWID-%016zX", h);
    return buf;
}

const char* LicenseManager::tierLabel(LicenseTier tier) {
    switch (tier) {
    case LicenseTier::Trial: return "TRIAL";
    case LicenseTier::User: return "USER";
    case LicenseTier::Dev: return "DEV";
    case LicenseTier::Admin: return "ADMIN";
    case LicenseTier::Expired: return "EXPIRED";
    }
    return "TRIAL";
}

LicenseTier LicenseManager::tierFromPrefix(const std::string& keyOrPrefix) {
    const std::string u = toUpper(trim(keyOrPrefix));
    if (u.rfind("ADM", 0) == 0) return LicenseTier::Admin;
    if (u.rfind("DEV", 0) == 0) return LicenseTier::Dev;
    if (u.rfind("USER", 0) == 0) return LicenseTier::User;
    return LicenseTier::Trial;
}

bool LicenseManager::isExtensionGated(const std::string& extensionId) {
    // Free / NEVER gated: core editor, language support, syntax highlighting, snippets,
    // terminal/TUI, docs browser, keybinds, Foundry/Resolve, Pulse, build/debug core.
    static const std::unordered_set<std::string> kGated = {
        "zd.ui.themes", "zd.ui.layouts", "zd.ui.todos", "zd.ui.hexview",
        "zd.ui.scratchpad", "zd.ui.regexlab", "zd.ui.timeline", "zd.ui.clipboard_ring",
        "zd.ui.health_audit", "zd.ui.telemetry", "zd.ui.minimap", "zd.ui.git_heatmap",
        "zd.ui.dep_matrix", "zd.ui.log_viewer", "zd.ui.perf_hud",
        "zd.cpp.bloat", "zd.cpp.perf_diff", "zd.cpp.explorer",
        "zd.debug.crashdump", "zd.debug.symbols",
        "zd.code.format_studio", "zd.build.graph", "zd.net.rest",
        "zd.vcs.actions", "zd.vcs.prs", "zd.vcs.issues",
        "zd.quality.license", "zd.pkg.deps", "zd.test.adapters",
        "zd.docs.doxygen", "zd.env.profiles",
    };
    return kGated.count(extensionId) > 0;
}

bool LicenseManager::canUseExtension(const std::string& extensionId) const {
    if (!isExtensionGated(extensionId)) return true;
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return state_.isPaid();
}

void LicenseManager::evaluateTrialState() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::int64_t nowE = 0;
    parseIsoToEpoch(isoNow(), nowE);
    std::int64_t lastE = 0;
    if (!lastSeenIso_.empty()) parseIsoToEpoch(lastSeenIso_, lastE);
    // Monotonic high-water mark: rolling the system clock back cannot extend the trial.
    const std::int64_t effE = std::max(nowE, lastE);
    if (effE > 0 && effE > lastE) lastSeenIso_ = epochToIso(effE);
    if (state_.trialStartedIso.empty()) {
        state_.trialStartedIso = effE > 0 ? epochToIso(effE) : isoNow();
    }
    int elapsed = 0;
    std::int64_t startE = 0;
    if (effE > 0 && parseIsoToEpoch(state_.trialStartedIso, startE)) {
        elapsed = static_cast<int>(std::max<std::int64_t>(0, (effE - startE) / 86400));
    }
    state_.daysRemaining = std::max(0, kTrialDays - elapsed);
    if (state_.daysRemaining > 0) {
        state_.tier = LicenseTier::Trial;
        state_.prefix = "TRIAL";
        state_.valid = true;
        state_.lastStatusMessage = "Trial active (" + std::to_string(state_.daysRemaining) + " day(s) remaining)";
    } else {
        state_.tier = LicenseTier::Expired;
        state_.prefix = "EXPIRED";
        state_.valid = false;
        state_.lastStatusMessage = "60-day trial expired. Activate a license to unlock paid extensions.";
    }
}

void LicenseManager::loadFromStore() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    state_.hwid = computeHwid();
#ifdef _WIN32
    std::string blob;
    if (regReadEncrypted(L"State", blob)) {
        json j = json::parse(blob, nullptr, false);
        if (!j.is_discarded() && j.is_object()) {
            auto sfield = [&](const char* key, const std::string& fallback = {}) {
                return (j.contains(key) && j[key].is_string()) ? j[key].get<std::string>() : fallback;
            };
            state_.trialStartedIso = sfield("trialStartedIso");
            state_.licenseKey = sfield("licenseKey");
            state_.username = sfield("username");
            state_.expiresAtIso = sfield("expiresAtIso");
            state_.prefix = sfield("prefix", "TRIAL");
            lastSeenIso_ = sfield("lastSeenIso");
        }
    }
#endif
    std::int64_t nowE = 0, lastE = 0;
    parseIsoToEpoch(isoNow(), nowE);
    if (!lastSeenIso_.empty()) parseIsoToEpoch(lastSeenIso_, lastE);
    const std::int64_t effE = std::max(nowE, lastE);
    if (effE > 0 && effE > lastE) lastSeenIso_ = epochToIso(effE);
    if (state_.trialStartedIso.empty()) {
        state_.trialStartedIso = effE > 0 ? epochToIso(effE) : isoNow();
    }

    if (!state_.licenseKey.empty()) {
        state_.tier = tierFromPrefix(state_.licenseKey);
        if (!state_.expiresAtIso.empty()) {
            std::int64_t expE = 0;
            if (effE > 0 && parseIsoToEpoch(state_.expiresAtIso, expE)) {
                const int rem = static_cast<int>(std::max<std::int64_t>(0, (expE - effE) / 86400));
                state_.daysRemaining = std::max(0, rem);
            } else {
                state_.daysRemaining = std::max(0, daysBetweenIso(isoNow(), state_.expiresAtIso));
            }
            if (effE > 0 && parseIsoToEpoch(state_.expiresAtIso, expE) && effE > expE) {
                state_.tier = LicenseTier::Expired;
                state_.valid = false;
                state_.lastStatusMessage = "Paid license expired on " + state_.expiresAtIso;
                return;
            }
        } else {
            state_.daysRemaining = 9999; // lifetime
        }
        state_.valid = true;
        state_.lastStatusMessage = std::string(tierLabel(state_.tier)) + " license active";
    } else {
        evaluateTrialState();
    }
    saveToStore();
}

bool LicenseManager::saveToStore() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    json j = {
        {"trialStartedIso", state_.trialStartedIso},
        {"licenseKey", state_.licenseKey},
        {"username", state_.username},
        {"expiresAtIso", state_.expiresAtIso},
        {"prefix", state_.prefix},
        {"hwid", state_.hwid},
        {"lastSeenIso", lastSeenIso_},
    };
#ifdef _WIN32
    return regWriteEncrypted(L"State", j.dump());
#else
    (void)j;
    return true;
#endif
}

LicenseOpResult LicenseManager::activate(const std::string& licenseKey,
                                         const std::string& username,
                                         const std::string& password,
                                         const std::string& appVersion) {
    LicenseOpResult res;
    const std::string key = toUpper(trim(licenseKey));
    const std::string user = trim(username);
    if (key.empty()) {
        res.message = "License key is required.";
        res.state = state();
        return res;
    }
    const LicenseTier tier = tierFromPrefix(key);
    if (tier == LicenseTier::Trial) {
        res.message = "Invalid key prefix. Expected ADM-, DEV-, or USER-.";
        res.state = state();
        return res;
    }
    if (user.empty()) {
        res.message = "Username is required to assign this license.";
        res.state = state();
        return res;
    }
    if (tier != LicenseTier::Admin && password.empty()) {
        res.message = "Password is required for USER and DEV licenses.";
        res.state = state();
        return res;
    }

    const std::string hwid = state().hwid;
    json payload = {
        {"license_key", key},
        {"product_id", kProductId},
        {"username", user},
        {"password", tier == LicenseTier::Admin ? "" : password},
        {"hwid", hwid},
        {"machine_name", getMachineName()},
        {"platform", "windows-amd64"},
        {"app_version", appVersion},
    };

    const auto http = postJson(serverUrl_ + "/api/v1/license/activate", payload.dump());
    if (!http.netOk) {
        res.message = "Could not reach Licensor server: " + http.error;
        res.state = state();
        return res;
    }
    json body = json::parse(http.body, nullptr, false);
    const bool bodyOk = !body.is_discarded() && body.is_object();
    const bool success = bodyOk && body.contains("success") && body["success"].is_boolean() &&
                         body["success"].get<bool>();
    if (http.code != 200 || !success) {
        res.message = (!body.is_discarded() && body.contains("error") && body["error"].is_string())
            ? body["error"].get<std::string>()
            : ("Activation failed (HTTP " + std::to_string(http.code) + ")");
        res.state = state();
        return res;
    }

    std::lock_guard<std::recursive_mutex> lock(mutex_);
    state_.licenseKey = key;
    state_.username = user;
    state_.tier = tier;
    state_.prefix = tierLabel(tier);
    state_.valid = true;
    state_.expiresAtIso = (body.contains("expires_at") && body["expires_at"].is_string())
        ? body["expires_at"].get<std::string>() : std::string{};
    if (!state_.expiresAtIso.empty()) {
        state_.daysRemaining = std::max(0, daysBetweenIso(isoNow(), state_.expiresAtIso));
    } else {
        state_.daysRemaining = 9999;
    }
    state_.lastStatusMessage = (bodyOk && body.contains("message") && body["message"].is_string())
        ? body["message"].get<std::string>() : "Activated";
    saveToStore();

    res.ok = true;
    res.message = state_.lastStatusMessage;
    res.state = state_;
    return res;
}

LicenseOpResult LicenseManager::revalidate() {
    LicenseOpResult res;
    const LicenseState snap = state();
    if (snap.licenseKey.empty()) {
        evaluateTrialState();
        res.state = state();
        res.ok = res.state.valid;
        res.message = res.state.lastStatusMessage;
        return res;
    }
    json payload = {
        {"license_key", snap.licenseKey},
        {"product_id", kProductId},
        {"hwid", snap.hwid},
        {"username", snap.username},
    };
    const auto http = postJson(serverUrl_ + "/api/v1/license/validate", payload.dump());
    if (!http.netOk) {
        res.ok = snap.valid; // offline grace: preserve local encrypted state
        res.message = "Offline (" + http.error + "); using cached license state.";
        res.state = snap;
        return res;
    }
    json body = json::parse(http.body, nullptr, false);
    if (http.code == 200 && !body.is_discarded() && body.is_object()) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const bool ok = body.contains("valid") && body["valid"].is_boolean() &&
                        body["valid"].get<bool>();
        state_.valid = ok;
        state_.lastStatusMessage = (body.contains("message") && body["message"].is_string())
            ? body["message"].get<std::string>() : (ok ? "Valid" : "Invalid");
        if (!ok) {
            state_.tier = LicenseTier::Expired;
        } else {
            state_.tier = tierFromPrefix(state_.licenseKey);
            if (body.contains("expires_at") && body["expires_at"].is_string()) {
                state_.expiresAtIso = body["expires_at"].get<std::string>();
            }
            if (body.contains("grace_days_left") && body["grace_days_left"].is_number_integer()) {
                state_.daysRemaining = std::max(0, body["grace_days_left"].get<int>());
            }
        }
        saveToStore();
        res.ok = ok;
        res.message = state_.lastStatusMessage;
        res.state = state_;
        return res;
    }
    res.message = "Validation returned HTTP " + std::to_string(http.code);
    res.state = state();
    return res;
}

LicenseOpResult LicenseManager::removeLicense(const std::string& password) {
    LicenseOpResult res;
    const LicenseState snap = state();
    if (!snap.licenseKey.empty()) {
        json payload = {
            {"license_key", snap.licenseKey},
            {"product_id", kProductId},
            {"hwid", snap.hwid},
            {"username", snap.username},
            {"password", password},
        };
        (void)postJson(serverUrl_ + "/api/v1/license/deactivate", payload.dump());
    }
    // Revert cleanly to persistent 60-day trial (trialStartedIso is intentionally PRESERVED!)
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    state_.licenseKey.clear();
    state_.username.clear();
    state_.expiresAtIso.clear();
    evaluateTrialState();
    saveToStore();

    res.ok = true;
    res.message = "Paid license removed. Reverted to " + state_.lastStatusMessage;
    res.state = state_;
    return res;
}

} // namespace zd::licensing
