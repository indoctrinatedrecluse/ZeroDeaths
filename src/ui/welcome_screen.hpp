// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace zd::ui {

struct WelcomeCallbacks {
    std::function<void()> onOpenBuild;
    std::function<void()> onOpenVcsStudio;
    std::function<void()> onOpenIntel;
    std::function<void()> onOpenAi;
    std::function<void()> onOpenExtras;
    std::function<void()> onOpenToolchain;
    std::function<void()> onDismiss;
};

/// Branded Zero Deaths welcome overlay displaying the custom skull emblem,
/// quick-launch actions, and proprietary / upstream open-source attribution.
class WelcomeScreen {
  public:
    ~WelcomeScreen();

    bool loadLogo(const std::filesystem::path& pngPath);
    unsigned int logoTexture() const { return logoTexture_; }

    void render(const WelcomeCallbacks& callbacks);
    void renderInRect(float x, float y, float w, float h, const WelcomeCallbacks& callbacks);

    bool visible = true;

  private:
    unsigned int logoTexture_ = 0;
    int logoWidth_ = 0;
    int logoHeight_ = 0;
    bool loadAttempted_ = false;
};

} // namespace zd::ui
