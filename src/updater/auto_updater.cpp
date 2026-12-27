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
#include <bcrypt.h>
#include <shellapi.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>
#endif

namespace zd::updater {

namespace {

using json = nlohmann::json;

struct SemverParts {
    long long major = 0;
    long long minor = 0;
    long long patch = 0;
    std::string prerelease;
};

std::string trimCopy(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

long long parseVersionNumber(const std::string& s) {
    long long v = 0;
    for (unsigned char c : s) {
        if (!std::isdigit(c)) return -1;
        v = v * 10 + (c - '0');
        if (v > 1000000000LL) return -1;
    }
    return s.empty() ? -1 : v;
}

bool parseSemver(const std::string& raw, SemverParts& out) {
    std::string s = trimCopy(raw);
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(s.begin());
    const std::size_t plus = s.find('+');
    if (plus != std::string::npos) s.resize(plus);
    const std::size_t dash = s.find('-');
    if (dash != std::string::npos) {
        out.prerelease = s.substr(dash + 1);
        s.resize(dash);
    }
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= s.size()) {
        const std::size_t dot = s.find('.', start);
        if (dot == std::string::npos) {
            parts.push_back(s.substr(start));
            break;
        }
        parts.push_back(s.substr(start, dot - start));
        start = dot + 1;
    }
    if (parts.empty() || parts.size() > 3) return false;
    const long long nums[3] = {
        parseVersionNumber(parts[0]),
        parts.size() > 1 ? parseVersionNumber(parts[1]) : 0,
        parts.size() > 2 ? parseVersionNumber(parts[2]) : 0,
    };
    if (nums[0] < 0 || nums[1] < 0 || nums[2] < 0) return false;
    out.major = nums[0];
    out.minor = nums[1];
    out.patch = nums[2];
    return true;
}

int comparePrerelease(const std::string& a, const std::string& b) {
    if (a.empty() && b.empty()) return 0;
    if (a.empty()) return 1;  // release > prerelease
    if (b.empty()) return -1;
    std::size_t ia = 0, ib = 0;
    while (ia <= a.size() || ib <= b.size()) {
        std::size_t da = a.find('.', ia);
        if (da == std::string::npos) da = a.size();
        std::size_t db = b.find('.', ib);
        if (db == std::string::npos) db = b.size();
        const std::string pa = (ia < a.size()) ? a.substr(ia, da - ia) : std::string{};
        const std::string pb = (ib < b.size()) ? b.substr(ib, db - ib) : std::string{};
        if (pa.empty() && pb.empty()) return 0;
        if (pa.empty()) return -1;
        if (pb.empty()) return 1;
        const bool na = parseVersionNumber(pa) >= 0;
        const bool nb = parseVersionNumber(pb) >= 0;
        if (na && nb) {
            const long long va = parseVersionNumber(pa), vb = parseVersionNumber(pb);
            if (va != vb) return va < vb ? -1 : 1;
        } else if (na != nb) {
            return na ? -1 : 1;
        } else if (pa != pb) {
            return pa < pb ? -1 : 1;
        }
        ia = da + 1;
        ib = db + 1;
    }
    return 0;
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
    SemverParts a, b;
    if (!parseSemver(latestVer, b)) return false;
    if (!parseSemver(currentVer, a)) return false;
    if (b.major != a.major) return b.major > a.major;
    if (b.minor != a.minor) return b.minor > a.minor;
    if (b.patch != a.patch) return b.patch > a.patch;
    return comparePrerelease(a.prerelease, b.prerelease) < 0;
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
    auto strField = [](const json& obj, const char* key, const std::string& fallback = {}) {
        if (!obj.contains(key) || !obj[key].is_string()) return fallback;
        return obj[key].get<std::string>();
    };
    if (j.contains("message") && !j.contains("tag_name")) {
        info.error = strField(j, "message", "No release published yet.");
        return info;
    }
    std::string tag = strField(j, "tag_name");
    if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag = tag.substr(1);
    info.latestVersion = tag;
    info.releaseTitle = strField(j, "name", tag);
    info.releaseNotesMarkdown = strField(j, "body", "No release notes provided.");
    info.htmlUrl = strField(j, "html_url");
    info.updateAvailable = !tag.empty() && isNewerVersion(currentVer, tag);

    if (j.contains("assets") && j["assets"].is_array()) {
        for (const auto& a : j["assets"]) {
            if (!a.is_object()) continue;
            const std::string name = strField(a, "name");
            if (name == "SHA256SUMS.txt") {
                info.sha256SumsUrl = strField(a, "browser_download_url");
                continue;
            }
            // Prefer Setup installer exe over portable zip
            const bool isExe = name.find("Setup") != std::string::npos && name.find(".exe") != std::string::npos;
            if (isExe) {
                info.assetName = name;
                info.downloadUrl = strField(a, "browser_download_url");
                info.assetSizeBytes = (a.contains("size") && a["size"].is_number_unsigned())
                    ? a["size"].get<std::uint64_t>() : 0;
            } else if (info.downloadUrl.empty() && name.find(".zip") != std::string::npos) {
                info.assetName = name;
                info.downloadUrl = strField(a, "browser_download_url");
                info.assetSizeBytes = (a.contains("size") && a["size"].is_number_unsigned())
                    ? a["size"].get<std::uint64_t>() : 0;
            }
        }
    }
    return info;
}

std::string AutoUpdater::lookupSha256InSums(const std::string& sumsText,
                                            const std::string& assetName) {
    if (assetName.empty()) return {};
    std::size_t pos = 0;
    while (pos < sumsText.size()) {
        std::size_t end = sumsText.find('\n', pos);
        if (end == std::string::npos) end = sumsText.size();
        std::string line = sumsText.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        const std::size_t sp = line.find_first_of(" \t");
        if (sp == std::string::npos || sp < 64) continue;
        std::string hash = line.substr(0, sp);
        std::size_t nameStart = line.find_first_not_of(" \t*", sp);
        if (nameStart == std::string::npos) continue;
        const std::string name = line.substr(nameStart);
        if (name == assetName) {
            std::transform(hash.begin(), hash.end(), hash.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return hash;
        }
    }
    return {};
}

std::string AutoUpdater::computeFileSha256(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return {};
#ifdef _WIN32
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    DWORD hashObjLen = 0, dataLen = 0;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&hashObjLen),
                          sizeof(DWORD), &dataLen, 0) < 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return {};
    }
    std::vector<unsigned char> hashObj(hashObjLen);
    if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), hashObjLen, nullptr, 0, 0) < 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return {};
    }
    char buf[65536];
    while (in.good()) {
        in.read(buf, sizeof(buf));
        const std::streamsize n = in.gcount();
        if (n > 0) {
            if (BCryptHashData(hHash, reinterpret_cast<PUCHAR>(buf), static_cast<ULONG>(n), 0) < 0) {
                BCryptDestroyHash(hHash);
                BCryptCloseAlgorithmProvider(hAlg, 0);
                return {};
            }
        }
    }
    unsigned char digest[32]{};
    const NTSTATUS st = BCryptFinishHash(hHash, digest, sizeof(digest), 0);
    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    if (st < 0) return {};
    static const char* kHex = "0123456789abcdef";
    std::string out(64, '0');
    for (int i = 0; i < 32; ++i) {
        out[i * 2] = kHex[(digest[i] >> 4) & 0xF];
        out[i * 2 + 1] = kHex[digest[i] & 0xF];
    }
    return out;
#else
    (void)in;
    return {};
#endif
}

SignatureCheckResult AutoUpdater::verifyInstallerSignature(const std::filesystem::path& filePath,
                                                           const std::string& pinnedThumbprint) {
    SignatureCheckResult res;
#ifdef _WIN32
    const std::wstring wpath = filePath.wstring();
    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = wpath.c_str();

    GUID policyGuid = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_DATA wt{};
    wt.cbStruct = sizeof(wt);
    wt.dwUIChoice = WTD_UI_NONE;
    wt.fdwRevocationChecks = WTD_REVOKE_NONE;
    wt.dwUnionChoice = WTD_CHOICE_FILE;
    wt.dwStateAction = WTD_STATEACTION_VERIFY;
    wt.pFile = &fileInfo;
    const LONG wtStatus = WinVerifyTrust(nullptr, &policyGuid, &wt);
    wt.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policyGuid, &wt);

    if (wtStatus == static_cast<LONG>(TRUST_E_BAD_DIGEST)) {
        res.hashMismatch = true;
        res.message = "Installer Authenticode digest mismatch (file tampered or corrupted).";
        return res;
    }

    // Extract embedded signer certificate thumbprint & subject
    HCERTSTORE hStore = nullptr;
    HCRYPTMSG hMsg = nullptr;
    DWORD encoding = 0, contentType = 0, formatType = 0;
    if (CryptQueryObject(CERT_QUERY_OBJECT_FILE, wpath.c_str(),
                         CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED,
                         CERT_QUERY_FORMAT_FLAG_BINARY, 0,
                         &encoding, &contentType, &formatType,
                         &hStore, &hMsg, nullptr)) {
        DWORD signerInfoSize = 0;
        if (CryptMsgGetParam(hMsg, CMSG_SIGNER_INFO_PARAM, 0, nullptr, &signerInfoSize) && signerInfoSize > 0) {
            std::vector<unsigned char> siBuf(signerInfoSize);
            auto* si = reinterpret_cast<PCMSG_SIGNER_INFO>(siBuf.data());
            if (CryptMsgGetParam(hMsg, CMSG_SIGNER_INFO_PARAM, 0, si, &signerInfoSize)) {
                CERT_INFO ci{};
                ci.Issuer = si->Issuer;
                ci.SerialNumber = si->SerialNumber;
                if (PCCERT_CONTEXT ctx = CertFindCertificateInStore(
                        hStore, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0,
                        CERT_FIND_SUBJECT_CERT, &ci, nullptr)) {
                    BYTE tpBytes[20]{};
                    DWORD tpLen = sizeof(tpBytes);
                    if (CertGetCertificateContextProperty(ctx, CERT_SHA1_HASH_PROP_ID, tpBytes, &tpLen)) {
                        static const char* kHex = "0123456789ABCDEF";
                        res.thumbprint.resize(tpLen * 2);
                        for (DWORD i = 0; i < tpLen; ++i) {
                            res.thumbprint[i * 2] = kHex[(tpBytes[i] >> 4) & 0xF];
                            res.thumbprint[i * 2 + 1] = kHex[tpBytes[i] & 0xF];
                        }
                    }
                    char subj[256]{};
                    CertGetNameStringA(ctx, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, subj, sizeof(subj));
                    res.subject = subj;
                    CertFreeCertificateContext(ctx);
                }
            }
        }
        if (hMsg) CryptMsgClose(hMsg);
        if (hStore) CertCloseStore(hStore, 0);
    }

    if (wtStatus == ERROR_SUCCESS) {
        res.ok = true;
        res.message = "Verified trusted Authenticode signature (" + res.subject + ").";
        return res;
    }
    if (!pinnedThumbprint.empty() && !res.thumbprint.empty()) {
        std::string a = res.thumbprint, b = pinnedThumbprint;
        std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (a == b) {
            res.ok = true;
            res.message = "Verified pinned publisher certificate (" + res.subject + ").";
            return res;
        }
    }
    res.message = res.thumbprint.empty()
                      ? "Installer is unsigned or signature could not be read."
                      : ("Installer signer thumbprint mismatch: " + res.thumbprint);
    return res;
#else
    (void)filePath;
    (void)pinnedThumbprint;
    res.ok = true;
    res.message = "Authenticode verification skipped on non-Windows host.";
    return res;
#endif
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
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "ZeroDeaths-Updater/" ZD_APP_VERSION);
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
    info = parseReleaseJson(body, currentVer);
    if (!info.sha256SumsUrl.empty() && !info.assetName.empty()) {
        CURL* c2 = curl_easy_init();
        if (c2) {
            std::string sumsBody;
            curl_easy_setopt(c2, CURLOPT_URL, info.sha256SumsUrl.c_str());
            curl_easy_setopt(c2, CURLOPT_WRITEFUNCTION, writeStringCb);
            curl_easy_setopt(c2, CURLOPT_WRITEDATA, &sumsBody);
            curl_easy_setopt(c2, CURLOPT_TIMEOUT, 10L);
            curl_easy_setopt(c2, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(c2, CURLOPT_MAXREDIRS, 5L);
            curl_easy_setopt(c2, CURLOPT_PROTOCOLS_STR, "https");
            curl_easy_setopt(c2, CURLOPT_REDIR_PROTOCOLS_STR, "https");
            curl_easy_setopt(c2, CURLOPT_USERAGENT, "ZeroDeaths-Updater/" ZD_APP_VERSION);
            if (curl_easy_perform(c2) == CURLE_OK) {
                info.expectedSha256 = lookupSha256InSums(sumsBody, info.assetName);
            }
            curl_easy_cleanup(c2);
        }
    }
    return info;
}

bool AutoUpdater::downloadUpdate(const std::string& url,
                                 const std::filesystem::path& destPath,
                                 DownloadProgress& progress,
                                 const std::string& expectedSha256) const {
    progress.active.store(true);
    progress.finished.store(false);
    progress.ok.store(false);
    progress.verified.store(false);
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
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 300L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "ZeroDeaths-Updater/" ZD_APP_VERSION);
    const CURLcode rc = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    out.close();

    bool ok = (rc == CURLE_OK && code >= 200 && code < 300);
    if (!ok) {
        progress.error = (rc != CURLE_OK) ? curl_easy_strerror(rc) : ("HTTP " + std::to_string(code));
        std::filesystem::remove(destPath, ec);
    } else {
        bool verified = false;
        std::string expectedLower = expectedSha256;
        std::transform(expectedLower.begin(), expectedLower.end(), expectedLower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool shaFormatOk = expectedLower.size() == 64 &&
            std::all_of(expectedLower.begin(), expectedLower.end(),
                        [](unsigned char c) { return std::isxdigit(c) != 0; });
        if (!shaFormatOk) {
            ok = false;
            progress.error = "Update rejected: missing or malformed SHA-256 checksum from release metadata.";
            std::filesystem::remove(destPath, ec);
        } else {
            const std::string actual = computeFileSha256(destPath);
            if (actual.empty() || actual != expectedLower) {
                ok = false;
                progress.error = "SHA-256 verification failed! Expected " + expectedLower.substr(0, 12) +
                                 "..., got " + (actual.empty() ? std::string("<unreadable>") : actual.substr(0, 12)) + "...";
                std::filesystem::remove(destPath, ec);
            } else {
                verified = true;
            }
        }
        if (ok && destPath.extension() == ".exe") {
            const auto sig = verifyInstallerSignature(destPath);
            if (!sig.ok) {
                ok = false;
                verified = false;
                progress.error = sig.message;
                std::filesystem::remove(destPath, ec);
            }
        }
        progress.verified.store(verified && ok);
    }
    progress.ok.store(ok);
    progress.active.store(false);
    progress.finished.store(true);
    return ok;
}

bool AutoUpdater::launchInstallerAndCleanup(const std::filesystem::path& installerPath) {
#ifdef _WIN32
    const std::wstring params = L"/UPDATE /CLEANUP \"" + installerPath.wstring() + L"\"";
    HINSTANCE h = ShellExecuteW(nullptr, L"open", installerPath.wstring().c_str(),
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
