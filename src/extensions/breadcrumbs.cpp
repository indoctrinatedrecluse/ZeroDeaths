// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/breadcrumbs.hpp"

namespace zd::extensions {

void BreadcrumbsExtension::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Breadcrumbs & Symbol Bar";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"editor.read"};
    m.requiresExtensions = {{"zd.lsp.clangd", "", true, true}};
    m.provides = {"ui.breadcrumbs"};
    m.ownsTargets = {"editor_breadcrumb_bar"};
    m.priority = 50;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.breadcrumbs";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "BREADCRUMBS_READY";
        ev.title = "Breadcrumbs & Symbol Bar loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

BreadcrumbTrail BreadcrumbsExtension::buildTrail(const std::filesystem::path& workspaceRoot,
                                                 const std::filesystem::path& activeFile,
                                                 const std::vector<zd::cpp::OutlineSymbol>& outline,
                                                 int caretLine1) {
    BreadcrumbTrail trail;
    if (activeFile.empty()) return trail;

    std::error_code ec;
    const std::filesystem::path rel =
        workspaceRoot.empty() ? activeFile.filename()
                              : std::filesystem::relative(activeFile, workspaceRoot, ec);
    const std::filesystem::path& chosen = ec ? activeFile.filename() : rel;
    for (const auto& part : chosen) {
        const std::string s = part.string();
        if (!s.empty() && s != ".") trail.pathSegments.push_back(s);
    }

    int bestLine = -1;
    for (const auto& sym : outline) {
        if (sym.line <= caretLine1 && sym.line >= bestLine) {
            bestLine = sym.line;
            trail.activeSymbol = sym.name;
            trail.activeSymbolKind = sym.kind;
            trail.symbolLine = sym.line;
        }
    }
    return trail;
}

BreadcrumbTrail BreadcrumbsExtension::buildTrailWithLease(
    const std::filesystem::path& workspaceRoot,
    const std::filesystem::path& activeFile,
    const std::vector<zd::cpp::OutlineSymbol>& outline,
    int caretLine1,
    zd::resolver::OperationCoordinator& coordinator) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};
    auto trail = buildTrail(workspaceRoot, activeFile, outline, caretLine1);
    coordinator.release(lease);
    return trail;
}

} // namespace zd::extensions
