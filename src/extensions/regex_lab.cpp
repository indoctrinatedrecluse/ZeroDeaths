// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/regex_lab.hpp"

#include <regex>
#include <vector>

namespace zd::extensions {

void RegexLab::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Regex & Format Tester Lab";
    m.version = "1.0.0";
    m.kind = ExtensionKind::IdeFeature;
    m.capabilities = {"diagnostics.publish"};
    m.provides = {"ui.regexlab"};
    m.ownsTargets = {"regex_lab_panel"};
    m.priority = 49;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.regexlab";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "REGEXLAB_READY";
        ev.title = "Regex Tester Lab loaded";
        ev.actions = {"inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

RegexLabResult RegexLab::evaluate(const std::string& pattern,
                                  const std::string& input,
                                  const std::string& replacement,
                                  bool caseSensitive,
                                  zd::resolver::OperationCoordinator* coordinator,
                                  zd::events::EventHub* pulse) {
    RegexLabResult res;
    if (pattern.empty()) return res;
    if (pattern.size() > 512 || input.size() > 16384) {
        res.valid = false;
        res.error = "Pattern/input exceeds regex lab safety limits";
        return res;
    }
    {
        bool inClass = false;
        bool escaped = false;
        std::vector<bool> groupQuant;
        for (std::size_t i = 0; i < pattern.size(); ++i) {
            const char c = pattern[i];
            if (escaped) { escaped = false; continue; }
            if (c == '\\') { escaped = true; continue; }
            if (inClass) { if (c == ']') inClass = false; continue; }
            if (c == '[') { inClass = true; continue; }
            if (c == '(') {
                groupQuant.push_back(false);
            } else if (c == ')') {
                if (!groupQuant.empty()) {
                    const bool inner = groupQuant.back();
                    groupQuant.pop_back();
                    const bool outerQuant = (i + 1 < pattern.size()) &&
                                            (pattern[i + 1] == '*' || pattern[i + 1] == '+' ||
                                             pattern[i + 1] == '?' || pattern[i + 1] == '{');
                    if (inner && outerQuant) {
                        res.valid = false;
                        res.error = "Pattern rejected: nested quantifiers can cause catastrophic backtracking";
                        return res;
                    }
                    if (inner && !groupQuant.empty()) groupQuant.back() = true;
                }
            } else if (c == '*' || c == '+' || c == '?' || c == '{') {
                if (!groupQuant.empty()) groupQuant.back() = true;
            }
        }
    }

    zd::resolver::LeaseToken lease;
    if (coordinator) {
        lease = coordinator->tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
        if (!lease.valid()) {
            res.valid = false;
            res.error = "Regex lab busy";
            return res;
        }
    }

    try {
        auto flags = std::regex_constants::ECMAScript;
        if (!caseSensitive) flags |= std::regex_constants::icase;
        const std::regex re(pattern, flags);

        auto begin = std::sregex_iterator(input.begin(), input.end(), re);
        auto end = std::sregex_iterator();
        for (auto it = begin; it != end && res.matches.size() < 200; ++it) {
            RegexLabMatch m;
            m.offset = static_cast<std::size_t>(it->position());
            m.fullMatch = it->str();
            for (std::size_t gi = 1; gi < it->size(); ++gi) {
                m.groups.push_back((*it)[gi].str());
            }
            res.matches.push_back(std::move(m));
        }
        res.replaced = std::regex_replace(input, re, replacement);
    } catch (const std::regex_error& ex) {
        res.valid = false;
        res.error = ex.what();
        if (pulse) {
            zd::events::PulseEvent ev;
            ev.source = "ext.regexlab";
            ev.category = zd::events::EventCategory::Extension;
            ev.severity = zd::events::EventSeverity::Warning;
            ev.code = "REGEX_INVALID";
            ev.title = std::string("Invalid regex: ") + ex.what();
            ev.dedupKey = "ext.regexlab.err";
            ev.actions = {"inspect_extensions"};
            pulse->publish(std::move(ev));
        }
    }

    if (coordinator && lease.valid()) coordinator->release(lease);
    return res;
}

} // namespace zd::extensions
