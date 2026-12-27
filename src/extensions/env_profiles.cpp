// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/env_profiles.hpp"

#include "json.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace zd::extensions {

namespace {

using json = nlohmann::json;

void emitPulse(zd::events::EventHub* pulse,
               zd::events::EventSeverity sev,
               const std::string& code,
               const std::string& title) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.env";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = title;
    ev.actions = {"inspect_toolchain", "inspect_extensions"};
    pulse->publish(std::move(ev));
}

void setEnvVar(const std::string& key, const std::string& val) {
#ifdef _WIN32
    _putenv_s(key.c_str(), val.c_str());
#else
    setenv(key.c_str(), val.c_str(), 1);
#endif
}

std::string upperAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}

bool isValidEnvKey(const std::string& key) {
    if (key.empty() || key.size() > 128) return false;
    for (char c : key) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return !(key[0] >= '0' && key[0] <= '9');
}

bool isDangerousEnvKey(const std::string& key) {
    const std::string k = upperAscii(key);
    static const char* kBlocked[] = {
        "PATH", "PATHEXT", "SYSTEMROOT", "WINDIR", "COMSPEC", "TEMP", "TMP",
        "USERPROFILE", "APPDATA", "LOCALAPPDATA", "LD_PRELOAD", "LD_LIBRARY_PATH",
        "LD_AUDIT", "DYLD_INSERT_LIBRARIES", "DYLD_LIBRARY_PATH", "NODE_OPTIONS",
        "PYTHONSTARTUP", "PYTHONPATH", "PERL5OPT", "RUBYOPT", "BASH_ENV", "ENV",
        "PROMPT_COMMAND", "CMAKE_TOOLCHAIN_FILE", "CMAKE_PROJECT_INCLUDE",
        "CMAKE_PROJECT_INCLUDE_BEFORE", "GIT_SSH_COMMAND", "GIT_EXEC_PATH",
        "ZD_SANITIZERS", // set only by trusted build presets, not arbitrary profiles
    };
    for (const char* b : kBlocked) {
        if (k == b) return true;
    }
    return k.rfind("DYLD_", 0) == 0 || k.rfind("GIT_CONFIG", 0) == 0;
}

bool validateProfileVars(const EnvProfile& p, std::string* errorOut) {
    for (const auto& [key, val] : p.vars) {
        if (!isValidEnvKey(key)) {
            if (errorOut) *errorOut = "Invalid environment variable name: " + key;
            return false;
        }
        if (isDangerousEnvKey(key)) {
            if (errorOut) *errorOut = "Environment variable is blocked for safety: " + key;
            return false;
        }
        if (val.find('\0') != std::string::npos) {
            if (errorOut) *errorOut = "Environment variable value contains NUL: " + key;
            return false;
        }
    }
    return true;
}

} // namespace

void EnvProfileManager::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Environment & Profile Switcher";
    m.version = "1.0.0";
    m.kind = ExtensionKind::ToolIntegration;
    m.capabilities = {"env.read", "env.write", "storage.env.read", "storage.env.write"};
    m.provides = {"env.profiles"};
    m.ownsTargets = {"env_profile"};
    m.priority = 63;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    seedBuiltins();
    emitPulse(pulse, zd::events::EventSeverity::Info, "ENV_READY",
              "Environment Profiles loaded (" + std::to_string(profiles_.size()) + ")");
}

void EnvProfileManager::seedBuiltins() {
    profiles_ = {
        {"default", "System Default", {}, {}, true},
        {"clang_ninja", "Clang + Ninja", {{"CC", "clang"}, {"CXX", "clang++"}, {"CMAKE_GENERATOR", "Ninja"}}, {}, true},
        {"asan_debug", "ASan + UBSan Debug",
         {{"ZD_SANITIZERS", "address,undefined"}, {"ASAN_OPTIONS", "detect_leaks=0:symbolize=1"}}, {}, true},
        {"release_fast", "Release (O3 / LTO)",
         {{"CMAKE_BUILD_TYPE", "Release"}, {"ZD_OTEL", "0"}}, {}, true},
    };
    if (activeId_.empty()) activeId_ = "default";
}

const EnvProfile* EnvProfileManager::activeProfile() const {
    for (const auto& p : profiles_) {
        if (p.id == activeId_) return &p;
    }
    return profiles_.empty() ? nullptr : &profiles_.front();
}

bool EnvProfileManager::activateProfile(const std::string& id,
                                        zd::resolver::OperationCoordinator& coordinator,
                                        zd::events::EventHub& pulse,
                                        bool applyToProcess,
                                        std::string* errorOut) {
    auto it = std::find_if(profiles_.begin(), profiles_.end(),
                           [&](const EnvProfile& p) { return p.id == id; });
    if (it == profiles_.end()) {
        if (errorOut) *errorOut = "Unknown environment profile: " + id;
        return false;
    }
    if (!validateProfileVars(*it, errorOut)) {
        return false;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Active environment is currently leased";
        return false;
    }
    activeId_ = it->id;
    if (applyToProcess) {
        for (const auto& [k, v] : it->vars) {
            setEnvVar(k, v);
        }
    }
    coordinator.release(lease);

    emitPulse(&pulse, zd::events::EventSeverity::Success, "ENV_ACTIVATED",
              "Activated environment profile: " + it->name);
    return true;
}

bool EnvProfileManager::upsertProfile(EnvProfile profile,
                                      zd::resolver::OperationCoordinator& coordinator,
                                      zd::events::EventHub& pulse,
                                      std::string* errorOut) {
    if (profile.name.empty()) {
        if (errorOut) *errorOut = "Profile name is required";
        return false;
    }
    if (!validateProfileVars(profile, errorOut)) {
        return false;
    }
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Environment store leased";
        return false;
    }
    if (profile.id.empty()) profile.id = "user.env." + std::to_string(profiles_.size() + 1);
    profile.builtin = false;
    auto it = std::find_if(profiles_.begin(), profiles_.end(),
                           [&](const EnvProfile& p) { return p.id == profile.id; });
    if (it != profiles_.end()) *it = profile;
    else profiles_.push_back(profile);
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Success, "ENV_SAVED",
              "Saved environment profile: " + profile.name);
    return true;
}

bool EnvProfileManager::removeProfile(const std::string& id,
                                      zd::resolver::OperationCoordinator& coordinator,
                                      zd::events::EventHub& pulse,
                                      std::string* errorOut) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Environment store leased";
        return false;
    }
    auto it = std::find_if(profiles_.begin(), profiles_.end(),
                           [&](const EnvProfile& p) { return p.id == id && !p.builtin; });
    if (it == profiles_.end()) {
        coordinator.release(lease);
        if (errorOut) *errorOut = "User profile not found";
        return false;
    }
    const std::string name = it->name;
    profiles_.erase(it);
    if (activeId_ == id) activeId_ = "default";
    coordinator.release(lease);
    emitPulse(&pulse, zd::events::EventSeverity::Info, "ENV_REMOVED",
              "Removed environment profile: " + name);
    return true;
}

std::string EnvProfileManager::toJson(const std::vector<EnvProfile>& items, const std::string& activeId) {
    json arr = json::array();
    for (const auto& p : items) {
        if (p.builtin) continue;
        arr.push_back({
            {"id", p.id},
            {"name", p.name},
            {"vars", p.vars},
            {"pathPrepend", p.pathPrepend},
        });
    }
    return json({{"version", 1}, {"activeId", activeId}, {"profiles", arr}}).dump(2);
}

bool EnvProfileManager::fromJson(const std::string& jsonText,
                                 std::vector<EnvProfile>& out,
                                 std::string& outActiveId) {
    json doc = json::parse(jsonText, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return false;
    outActiveId = doc.value("activeId", std::string{"default"});
    out.clear();
    if (doc.contains("profiles") && doc["profiles"].is_array()) {
        for (const auto& item : doc["profiles"]) {
            if (!item.is_object()) continue;
            EnvProfile p;
            p.id = item.value("id", std::string{});
            p.name = item.value("name", std::string{});
            p.builtin = false;
            if (item.contains("vars") && item["vars"].is_object()) {
                for (auto it = item["vars"].begin(); it != item["vars"].end(); ++it) {
                    if (it.value().is_string()) p.vars[it.key()] = it.value().get<std::string>();
                }
            }
            if (item.contains("pathPrepend") && item["pathPrepend"].is_array()) {
                for (const auto& v : item["pathPrepend"]) {
                    if (v.is_string()) p.pathPrepend.push_back(v.get<std::string>());
                }
            }
            if (!p.name.empty()) out.push_back(std::move(p));
        }
    }
    return true;
}

bool EnvProfileManager::loadFromFile(const std::filesystem::path& filePath, zd::events::EventHub* pulse) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::vector<EnvProfile> loaded;
    std::string active;
    if (!fromJson(ss.str(), loaded, active)) {
        emitPulse(pulse, zd::events::EventSeverity::Warning, "ENV_LOAD_FAILED",
                  "Failed to parse env_profiles.json");
        return false;
    }
    for (auto& p : loaded) {
        auto it = std::find_if(profiles_.begin(), profiles_.end(),
                               [&](const EnvProfile& e) { return e.id == p.id; });
        if (it != profiles_.end()) *it = std::move(p);
        else profiles_.push_back(std::move(p));
    }
    if (!active.empty()) activeId_ = active;
    emitPulse(pulse, zd::events::EventSeverity::Info, "ENV_LOADED",
              "Loaded " + std::to_string(loaded.size()) + " custom environment profile(s)");
    return true;
}

bool EnvProfileManager::saveToFile(const std::filesystem::path& filePath,
                                   zd::preservation::PreservationService& preservation,
                                   zd::resolver::OperationCoordinator& coordinator,
                                   zd::events::EventHub& pulse,
                                   std::string* errorOut) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::ExclusiveWrite);
    if (!lease.valid()) {
        if (errorOut) *errorOut = "Environment store leased";
        return false;
    }
    auto sr = preservation.atomicSave(filePath, toJson(profiles_, activeId_), "env-save");
    coordinator.release(lease);
    if (!sr.ok) {
        if (errorOut) *errorOut = sr.error;
        emitPulse(&pulse, zd::events::EventSeverity::Error, "ENV_SAVE_FAILED",
                  "Failed to save env_profiles.json");
        return false;
    }
    return true;
}

} // namespace zd::extensions
