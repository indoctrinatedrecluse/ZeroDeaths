// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "util/num_parse.hpp"
#include "extensions/doc_generator.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <sstream>

namespace zd::extensions {

namespace {

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

} // namespace

void DocGenerator::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Doxygen / Docstring Generator";
    m.version = "1.0.0";
    m.kind = ExtensionKind::ToolIntegration;
    m.capabilities = {"editor.insert", "diagnostics.publish"};
    m.requiresExtensions = {{"zd.lsp.clangd", "", true, false}};
    m.provides = {"docs.generator"};
    m.ownsTargets = {"doc_generator"};
    m.priority = 46;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.docs";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "DOCS_READY";
        ev.title = "Doxygen Generator loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

std::string DocGenerator::generateDocstring(const std::string& signatureLine) {
    const auto openP = signatureLine.find('(');
    const auto closeP = signatureLine.rfind(')');
    if (openP == std::string::npos || closeP == std::string::npos || closeP < openP) {
        return "/**\n * @brief Short summary.\n */\n";
    }
    const std::string prefix = trim(signatureLine.substr(0, openP));
    const std::string paramList = trim(signatureLine.substr(openP + 1, closeP - openP - 1));
    const bool returnsVoid = (prefix.rfind("void ", 0) == 0 || prefix == "void");

    std::ostringstream oss;
    oss << "/**\n * @brief Summary description.\n";
    if (!paramList.empty() && paramList != "void") {
        std::istringstream pss(paramList);
        std::string part;
        while (std::getline(pss, part, ',')) {
            part = trim(part);
            const auto eq = part.find('=');
            if (eq != std::string::npos) part = trim(part.substr(0, eq));
            // Last identifier token is parameter name
            std::size_t end = part.size();
            while (end > 0 && std::isspace(static_cast<unsigned char>(part[end - 1]))) --end;
            std::size_t start = end;
            while (start > 0 && (std::isalnum(static_cast<unsigned char>(part[start - 1])) || part[start - 1] == '_')) {
                --start;
            }
            const std::string pname = part.substr(start, end - start);
            if (!pname.empty()) {
                oss << " * @param " << pname << " Parameter description.\n";
            }
        }
    }
    if (!returnsVoid) {
        oss << " * @return Return value description.\n";
    }
    oss << " */\n";
    return oss.str();
}

std::vector<DoxygenWarning> DocGenerator::parseWarnings(const std::string& rawOutput) {
    static const std::regex kWarnRe(R"(^(.+?):(\d+):\s*warning:\s*(.+)$)");
    std::vector<DoxygenWarning> out;
    std::istringstream iss(rawOutput);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::smatch m;
        if (std::regex_match(line, m, kWarnRe)) {
            out.push_back({m[1].str(), zd::util::parseIntOr(m[2].str(), 0), m[3].str()});
        }
    }
    return out;
}

std::string DocGenerator::generateWithLease(const std::string& signatureLine,
                                            zd::resolver::OperationCoordinator& coordinator,
                                            zd::events::EventHub* pulse) const {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return {};
    auto doc = generateDocstring(signatureLine);
    coordinator.release(lease);
    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.docs";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "DOCSTRING_GENERATED";
        ev.title = "Generated Doxygen comment";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
    return doc;
}

} // namespace zd::extensions
