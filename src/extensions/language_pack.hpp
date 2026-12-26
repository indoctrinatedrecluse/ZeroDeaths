// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "events/event_hub.hpp"
#include "extensions/extension_manager.hpp"
#include "resolver/operation_coordinator.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

struct LanguageDef {
    std::string id;
    std::string displayName;
    std::vector<std::string> extensions; // e.g. {".zig"}
    std::string compilerOrRuntime;       // e.g. "zig", "rustc", "go", "nim"
    std::string versionArg;              // e.g. "--version"
    std::string runTemplate;             // e.g. "zig run {file}"
    std::string lspServer;               // e.g. "zls", "rust-analyzer"
    std::string starterSnippet;
    bool installed = false;
    std::filesystem::path exePath;
};

/// Free (NEVER license-gated) multi-language pack covering 26 common & uncommon languages,
/// probing installed compilers/runtimes/LSPs for Foundry & Resolve.
class LanguagePack {
  public:
    static constexpr const char* kExtensionId = "zd.languages.pack";
    static constexpr const char* kResourceKey = "languages.polyglot";

    void registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse = nullptr);
    void seedLanguages();

    /// Probes PATH for each language's compiler/runtime under a bounded SharedRead lease.
    void probeInstalled(zd::resolver::OperationCoordinator& coordinator,
                        zd::events::EventHub* pulse = nullptr);

    const std::vector<LanguageDef>& languages() const { return langs_; }
    const LanguageDef* detectForFile(const std::filesystem::path& filePath) const;

  private:
    std::vector<LanguageDef> langs_;
};

} // namespace zd::extensions
