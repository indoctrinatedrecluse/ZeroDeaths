// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/package_bridge.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

std::string readText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

} // namespace

void PackageBridge::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Package Bridge (vcpkg + Conan)";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Sdk;
    m.capabilities = {"workspace.read", "pkg.manifest.read"};
    m.provides = {"pkg.manifest"};
    m.ownsTargets = {"pkg_manifest_provider"};
    m.priority = 57;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.pkg";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "PKG_READY";
        ev.title = "Package Bridge (vcpkg + Conan) loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::vector<PackageDependency> PackageBridge::parseVcpkgJson(const std::string& jsonText, const std::string& file) {
    std::vector<PackageDependency> out;
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return out;
    if (!doc.contains("dependencies") || !doc["dependencies"].is_array()) return out;
    for (const auto& d : doc["dependencies"]) {
        if (d.is_string()) {
            out.push_back({"vcpkg", d.get<std::string>(), "", file});
        } else if (d.is_object()) {
            auto strOf = [&d](const char* k) -> std::string {
                return (d.contains(k) && d[k].is_string()) ? d[k].get<std::string>() : std::string{};
            };
            const std::string name = strOf("name");
            std::string ver = strOf("version>=");
            if (ver.empty()) ver = strOf("version");
            if (!name.empty()) out.push_back({"vcpkg", name, ver, file});
        }
    }
    return out;
}

std::vector<PackageDependency> PackageBridge::parseConanfileTxt(const std::string& text, const std::string& file) {
    std::vector<PackageDependency> out;
    std::istringstream iss(text);
    std::string line;
    bool inRequires = false;
    while (std::getline(iss, line)) {
        const std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        if (t.front() == '[' && t.back() == ']') {
            inRequires = (t == "[requires]");
            continue;
        }
        if (!inRequires) continue;
        const auto slash = t.find('/');
        if (slash != std::string::npos) {
            out.push_back({"conan", t.substr(0, slash), t.substr(slash + 1), file});
        } else {
            out.push_back({"conan", t, "", file});
        }
    }
    return out;
}

PackageManifestReport PackageBridge::discover(const std::filesystem::path& workspaceRoot,
                                              zd::resolver::OperationCoordinator& coordinator,
                                              zd::events::EventHub* pulse) const {
    PackageManifestReport rep;
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) {
        rep.summary = "Package manifest store leased";
        return rep;
    }

    std::error_code ec;
    const auto vcpkgPath = workspaceRoot / "vcpkg.json";
    if (std::filesystem::is_regular_file(vcpkgPath, ec)) {
        rep.manifestFiles.push_back("vcpkg.json");
        auto deps = parseVcpkgJson(readText(vcpkgPath), "vcpkg.json");
        rep.dependencies.insert(rep.dependencies.end(), deps.begin(), deps.end());
    }
    const auto conanTxt = workspaceRoot / "conanfile.txt";
    if (std::filesystem::is_regular_file(conanTxt, ec)) {
        rep.manifestFiles.push_back("conanfile.txt");
        auto deps = parseConanfileTxt(readText(conanTxt), "conanfile.txt");
        rep.dependencies.insert(rep.dependencies.end(), deps.begin(), deps.end());
    }
    const auto conanPy = workspaceRoot / "conanfile.py";
    if (std::filesystem::is_regular_file(conanPy, ec)) {
        rep.manifestFiles.push_back("conanfile.py");
    }
    coordinator.release(lease);

    rep.summary = std::to_string(rep.manifestFiles.size()) + " manifest(s), " +
                  std::to_string(rep.dependencies.size()) + " declared dep(s)";
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.pkg";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "PKG_SCANNED";
        ev.title = "Package Bridge: " + rep.summary;
        ev.dedupKey = "ext.pkg.scan";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return rep;
}

} // namespace zd::extensions
