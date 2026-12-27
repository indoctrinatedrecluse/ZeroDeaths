// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "ext/plugin_registry.hpp"
#include "extras/extras_toolkit.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::ui {

/// Phase 5 panel:
/// - Command Palette / Plugin Registry (Lua 5.4 host seam)
/// - Native Dash offline docset search + Doxygen / Sphinx external CLI triggers
/// - Extra build providers (Meson/Bazel/Buck2), WinDbg dump args, libFuzzer/AFL++, Semgrep
class ExtrasPanel {
  public:
    explicit ExtrasPanel(zd::ext::PluginRegistry& plugins);

    void setWorkspaceRoot(const std::filesystem::path& root);
    void render();

    bool showPanel = false;

  private:
    void renderCommandsTab();
    void renderDocsTab();
    void renderExtrasTab();

    zd::ext::PluginRegistry& plugins_;
    std::filesystem::path workspaceRoot_;
    std::vector<std::string> detectedBuildSystems_;
    std::vector<zd::extras::DocsetEntry> docsetIndex_;

    char cmdFilterBuf_[128]{};
    char docQueryBuf_[128]{};
    char dumpPathBuf_[260]{};
    char semgrepJsonBuf_[1024]{};
    std::vector<zd::extras::SemgrepFinding> semgrepFindings_;
    std::string statusMsg_;
};

} // namespace zd::ui
