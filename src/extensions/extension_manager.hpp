// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "toolchains/inventory.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace zd::extensions {

enum class ExtensionKind {
    IdeFeature,
    CompilerToolchain,
    Sdk,
    BuildProvider,
    LanguageService,
    Debugger,
    Analyzer,
    AiProvider,
    ToolIntegration
};

enum class LifecycleState {
    Discovered,
    Enabled,
    Disabled,
    BlockedByConflict,
    Failed
};

struct ExtensionRequirement {
    std::string id;         // extension id, compiler family, or sdk name
    std::string constraint; // e.g. ">= 19.40"
    bool optional = false;
    bool deferred = false;  // valid in 2-phase startup even if cyclic
};

struct ExtensionManifest {
    std::string id;
    std::string displayName;
    std::string version = "1.0.0";
    ExtensionKind kind = ExtensionKind::IdeFeature;
    std::vector<std::string> capabilities;
    std::vector<ExtensionRequirement> requiresExtensions;
    std::vector<ExtensionRequirement> requiresCompilers;
    std::vector<ExtensionRequirement> requiresSdks;
    std::vector<std::string> conflictsWith;
    std::vector<std::string> provides;
    std::vector<std::string> ownsTargets;
    std::vector<std::string> ownsFiles;
    int priority = 50;
    LifecycleState state = LifecycleState::Discovered;
};

struct ConflictItem {
    std::string kind; // "cycle", "version_mismatch", "mutual_exclusion", "target_overlap", "file_collision", "missing_dep", "sdk_mismatch"
    std::string severity; // "error", "warning"
    std::string summary;
    std::vector<std::string> involvedIds;
    std::vector<std::string> suggestedActions;
};

struct GraphNode {
    std::string id;
    std::string kind; // "extension", "compiler", "sdk", "target"
    bool hasConflict = false;
};

struct GraphEdge {
    std::string from;
    std::string to;
    std::string label;
    bool conflict = false;
};

/// Immutable resolution plan produced by `zd-resolve` (petgraph + resolvo).
struct ResolutionPlan {
    std::string planId;
    bool valid = true;
    std::vector<std::string> activationOrder;
    std::vector<std::vector<std::string>> cycles;
    std::vector<ConflictItem> conflicts;
    std::vector<GraphNode> nodes;
    std::vector<GraphEdge> edges;
    std::string rawSummary;

    static bool fromJson(const std::string& jsonText, ResolutionPlan& out);
};

struct ExtensionScanIssue {
    std::string code;
    std::string severity; // "warning" or "error"
    std::filesystem::path path;
    std::string message;
};

/// Foundry: manifest-driven extension lifecycle coordinator wrapping built-in
/// IDE capabilities and user extensions (`extensions/*/manifest.json`).
class ExtensionManager {
  public:
    void registerBuiltinManifests();
    std::size_t scanExtensionsDir(const std::filesystem::path& dir);
    void upsertManifest(ExtensionManifest manifest);

    const std::vector<ExtensionManifest>& manifests() const { return manifests_; }
    bool setEnabled(const std::string& id, bool enabled);

    const std::vector<ExtensionScanIssue>& lastScanIssues() const { return scanIssues_; }
    void clearScanIssues() { scanIssues_.clear(); }

    static bool parseManifestJson(const std::string& jsonText, ExtensionManifest& out,
                                  std::string* errorOut = nullptr);
    std::string buildResolverRequestJson(const zd::toolchains::ToolchainInventory& inventory) const;

    /// Invokes `zd-resolve.exe` (petgraph + resolvo) if available; otherwise runs
    /// a deterministic in-process fallback analyzer so UI/tests never hard-fail.
    ResolutionPlan analyzeConflicts(const zd::toolchains::ToolchainInventory& inventory,
                                    const std::filesystem::path& zdResolveExe = {}) const;

  private:
    std::vector<ExtensionManifest> manifests_;
    std::vector<ExtensionScanIssue> scanIssues_;
};

const char* extensionKindLabel(ExtensionKind kind);
const char* lifecycleStateLabel(LifecycleState state);

} // namespace zd::extensions
