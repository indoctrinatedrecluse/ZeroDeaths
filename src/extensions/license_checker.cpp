// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/license_checker.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

bool isSourceExt(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    static const char* kExts[] = {".cpp", ".cc", ".cxx", ".c", ".hpp", ".hh", ".hxx", ".h", ".rs"};
    for (const char* e : kExts) {
        if (ext == e) return true;
    }
    return false;
}

std::string readTop(const std::filesystem::path& p, std::size_t maxBytes = 1024) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::string buf(maxBytes, '\0');
    in.read(buf.data(), static_cast<std::streamsize>(maxBytes));
    buf.resize(static_cast<std::size_t>(in.gcount()));
    return buf;
}

std::string readAll(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool hasProprietaryHeader(const std::string& text) {
    return text.find("All Rights Reserved.") != std::string::npos &&
           text.find("Proprietary — see LICENSE file.") != std::string::npos;
}

} // namespace

void LicenseChecker::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "License & SPDX Header Checker";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"workspace.read", "file.write", "diagnostics.publish"};
    m.provides = {"quality.license"};
    m.ownsTargets = {"license_checker"};
    m.priority = 54;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.license";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "LICENSE_READY";
        ev.title = "License & SPDX Checker loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::string LicenseChecker::extractSpdx(const std::string& text) {
    const std::string key = "SPDX-License-Identifier:";
    const auto pos = text.find(key);
    if (pos == std::string::npos) return {};
    std::size_t s = pos + key.size();
    while (s < text.size() && (text[s] == ' ' || text[s] == '\t')) ++s;
    std::size_t e = s;
    while (e < text.size() && text[e] != '\r' && text[e] != '\n' &&
           !(text[e] == '*' && e + 1 < text.size() && text[e + 1] == '/')) {
        ++e;
    }
    std::string val = text.substr(s, e - s);
    while (!val.empty() && std::isspace(static_cast<unsigned char>(val.back()))) val.pop_back();
    return val;
}

bool LicenseChecker::isPermissiveSpdx(const std::string& spdx) {
    static const char* kAllowed[] = {
        "Apache-2.0", "MIT", "BSD-2-Clause", "BSD-3-Clause", "ISC", "Zlib", "CC0-1.0", "Unlicense"
    };
    static const char* kExceptions[] = {
        "LLVM-exception", "GCC-exception-3.1", "Classpath-exception-2.0", "Bison-exception-2.2"
    };
    std::string expr = spdx;
    for (char& c : expr) {
        if (c == '(' || c == ')') c = ' ';
    }
    std::istringstream iss(expr);
    std::string token;
    bool sawLicense = false;
    bool expectException = false;
    while (iss >> token) {
        if (token == "AND" || token == "OR") {
            expectException = false;
            continue;
        }
        if (token == "WITH") {
            expectException = true;
            continue;
        }
        if (expectException) {
            bool okExc = false;
            for (const char* e : kExceptions) {
                if (token == e) { okExc = true; break; }
            }
            if (!okExc) return false;
            expectException = false;
            continue;
        }
        bool ok = false;
        for (const char* a : kAllowed) {
            if (token == a) { ok = true; break; }
        }
        if (!ok) return false;
        sawLicense = true;
    }
    return sawLicense && !expectException;
}

LicenseReport LicenseChecker::scanFiles(const std::filesystem::path& workspaceRoot,
                                        const std::vector<std::filesystem::path>& files,
                                        zd::resolver::OperationCoordinator& coordinator,
                                        zd::events::EventHub* pulse) const {
    LicenseReport rep;
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return rep;

    std::error_code ec;
    for (const auto& fp : files) {
        if (!isSourceExt(fp)) continue;
        const std::string g = fp.generic_string();
        if (g.find("/third_party/") != std::string::npos) continue;

        const std::string top = readTop(fp);
        const std::string spdx = extractSpdx(top);
        const std::string rel = workspaceRoot.empty()
                                    ? fp.filename().string()
                                    : std::filesystem::relative(fp, workspaceRoot, ec).generic_string();
        ++rep.filesScanned;
        if (hasProprietaryHeader(top)) {
            ++rep.compliant;
        } else if (spdx.empty()) {
            ++rep.missing;
            rep.findings.push_back({fp.string(), rel, "missing", ""});
        } else if (!isPermissiveSpdx(spdx)) {
            ++rep.nonPermissive;
            rep.findings.push_back({fp.string(), rel, "non_permissive", spdx});
        } else {
            ++rep.compliant;
        }
    }
    coordinator.release(lease);

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.license";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = (rep.missing > 0 || rep.nonPermissive > 0) ? zd::events::EventSeverity::Warning
                                                                 : zd::events::EventSeverity::Success;
        ev.code = "LICENSE_SCANNED";
        ev.title = "SPDX check: " + std::to_string(rep.compliant) + "/" + std::to_string(rep.filesScanned) +
                   " compliant (" + std::to_string(rep.missing) + " missing, " +
                   std::to_string(rep.nonPermissive) + " non-permissive)";
        ev.dedupKey = "ext.license.scan";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return rep;
}

bool LicenseChecker::prependProprietaryHeaderAtomic(const std::filesystem::path& filePath,
                                                    zd::preservation::PreservationService& preservation,
                                                    zd::resolver::OperationCoordinator& coordinator,
                                                    zd::events::EventHub& pulse,
                                                    std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "License scan resource leased";
        return false;
    }
    const std::string cur = readAll(filePath);
    if (hasProprietaryHeader(cur) || !extractSpdx(cur).empty()) {
        coordinator.release(lease);
        return true;
    }
    const std::string updated =
        "// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.\n"
        "// Proprietary — see LICENSE file.\n\n" + cur;
    auto sr = preservation.atomicSave(filePath, updated, "proprietary-header");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        return false;
    }
    zd::events::PulseEvent ev;
    ev.source = "ext.license";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = zd::events::EventSeverity::Success;
    ev.code = "SPDX_ADDED";
    ev.title = "Added proprietary header to " + filePath.filename().string();
    ev.resourceFile = filePath.string();
    ev.resourceLine = 1;
    ev.actions = {"open_source"};
    pulse.publish(std::move(ev));
    return true;
}

} // namespace zd::extensions
