// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "intel/ast_grep_client.hpp"
#include "intel/scip_index.hpp"
#include "preservation/preservation_service.hpp"
#include "process/session_manager.hpp"
#include "quality/quality_tools.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace zd::ui {

/// Phase 3 panel combining structural search (`ast-grep`), semantic symbol exploration
/// (`SCIP`), test/benchmark dashboards, and sanitizer/Tracy profiler workflows.
class QualityIntelPanel {
  public:
    using OpenLocationCallback = std::function<void(const std::filesystem::path& file, int line1, int col1)>;

    QualityIntelPanel(zd::intel::AstGrepClient& astGrep,
                      zd::intel::ScipIndex& scip,
                      zd::preservation::PreservationService& preservation,
                      zd::process::SessionManager& sessions);

    void setWorkspaceRoot(const std::filesystem::path& root) { workspaceRoot_ = root; }
    void setTracyCaptureExe(std::filesystem::path exe) { tracyCaptureExe_ = std::move(exe); }
    void setOnOpenLocation(OpenLocationCallback cb) { onOpenLocation_ = std::move(cb); }
    void render();

    bool showPanel = false;

  private:
    void renderAstGrepTab();
    void renderScipTab();
    void renderTestsBenchmarksTab();
    void renderSanitizersProfilerTab();

    zd::intel::AstGrepClient& astGrep_;
    zd::intel::ScipIndex& scip_;
    zd::preservation::PreservationService& preservation_;
    zd::process::SessionManager& sessions_;
    OpenLocationCallback onOpenLocation_;

    std::filesystem::path workspaceRoot_;
    std::filesystem::path tracyCaptureExe_;

    char patternBuf_[256]{};
    char replaceBuf_[256]{};
    char scipQueryBuf_[128]{};
    char sanitizerInputBuf_[2048]{};

    std::vector<zd::intel::AstMatch> astMatches_;
    std::vector<zd::quality::SanitizerReport> sanitizerReports_;
    std::vector<zd::quality::TestCaseResult> testResults_;
    std::vector<zd::quality::BenchmarkDelta> benchDeltas_;
    std::string statusMsg_;
};

} // namespace zd::ui
