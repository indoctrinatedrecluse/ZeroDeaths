// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "util/num_parse.hpp"
#include "extensions/struct_layout.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <sstream>

namespace zd::extensions {

namespace {

void emitStructEvent(zd::events::EventHub* pulse,
                     zd::events::EventSeverity sev,
                     const std::string& code,
                     const std::string& title,
                     const std::string& msg) {
    if (!pulse) return;
    zd::events::PulseEvent ev;
    ev.source = "ext.struct_layout";
    ev.category = zd::events::EventCategory::Extension;
    ev.severity = sev;
    ev.code = code;
    ev.title = title;
    ev.message = msg;
    ev.actions = {"inspect_extensions"};
    pulse->publish(std::move(ev));
}

std::string trimCopy(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    std::size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return s.substr(i);
}

std::size_t alignUp(std::size_t val, std::size_t align) {
    if (align <= 1) return val;
    const std::size_t rem = val % align;
    return rem == 0 ? val : (val + align - rem);
}

void computeOffsets(std::vector<StructFieldLayout>& fields,
                    std::size_t packValue,
                    std::size_t& outTotalSize,
                    std::size_t& outMaxAlign,
                    std::size_t& outTailPad,
                    std::size_t& outTotalPad) {
    std::size_t offset = 0;
    std::size_t maxA = 1;
    std::size_t totalPad = 0;
    for (auto& f : fields) {
        const std::size_t effAlign = (packValue > 0) ? std::min(f.alignBytes, packValue) : f.alignBytes;
        const std::size_t aligned = alignUp(offset, effAlign);
        f.paddingBefore = aligned - offset;
        f.offsetBytes = aligned;
        totalPad += f.paddingBefore;
        const std::size_t count = std::clamp<std::size_t>(std::max<std::size_t>(1, f.arrayCount), 1, 1000000);
        const std::size_t elemBytes = std::min<std::size_t>(f.sizeBytes, 1u << 20);
        offset = (aligned > (1u << 24)) ? aligned
                                        : std::min<std::size_t>(aligned + elemBytes * count, 1u << 24);
        maxA = std::max(maxA, effAlign);
    }
    const std::size_t finalSize = alignUp(offset, maxA);
    outTailPad = finalSize - offset;
    outTotalPad = totalPad + outTailPad;
    outTotalSize = finalSize;
    outMaxAlign = maxA;
}

} // namespace

void StructLayoutAnalyzer::registerWithIde(ExtensionManager& extMgr, zd::events::EventHub* pulse) {
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "C/C++ Struct Padding & Memory Layout Visualizer";
    m.version = "1.0.0";
    m.kind = ExtensionKind::Analyzer;
    m.capabilities = {"ui.canvas", "cpp.analyze", "workspace.read"};
    m.requiresExtensions = {
        {"zd.cpp.includes", "", true, true},
    };
    m.provides = {"ui.struct_layout", "cpp.padding_analyzer"};
    m.ownsTargets = {"struct_layout_panel"};
    m.priority = 56;
    m.state = LifecycleState::Enabled;
    extMgr.upsertManifest(std::move(m));

    emitStructEvent(pulse, zd::events::EventSeverity::Info, "STRUCT_LAYOUT_READY",
                    "Struct Padding Visualizer loaded",
                    "Parses C/C++ structs, visualizes byte padding & 64B cache lines, and suggests optimal order.");
}

std::pair<std::size_t, std::size_t> StructLayoutAnalyzer::typeMetrics(const std::string& rawType,
                                                                      std::size_t pointerSize) {
    std::string t = trimCopy(rawType);
    if (t.find('*') != std::string::npos || t.find('&') != std::string::npos) {
        return {pointerSize, pointerSize};
    }
    // Strip cv-qualifiers
    static const std::regex kQualRe(R"re(\b(?:const|volatile|mutable|struct|class)\s+)re");
    t = std::regex_replace(t, kQualRe, "");
    t = trimCopy(t);

    if (t == "bool" || t == "char" || t == "signed char" || t == "unsigned char" ||
        t == "int8_t" || t == "uint8_t" || t == "std::int8_t" || t == "std::uint8_t" ||
        t == "std::byte" || t == "byte") return {1, 1};
    if (t == "short" || t == "unsigned short" || t == "short int" ||
        t == "int16_t" || t == "uint16_t" || t == "std::int16_t" || t == "std::uint16_t" ||
        t == "char16_t") return {2, 2};
    if (t == "int" || t == "unsigned" || t == "unsigned int" || t == "signed int" ||
        t == "int32_t" || t == "uint32_t" || t == "std::int32_t" || t == "std::uint32_t" ||
        t == "float" || t == "char32_t") return {4, 4};
    if (t == "long long" || t == "unsigned long long" || t == "double" ||
        t == "int64_t" || t == "uint64_t" || t == "std::int64_t" || t == "std::uint64_t" ||
        t == "size_t" || t == "std::size_t" || t == "ptrdiff_t" || t == "intptr_t" || t == "uintptr_t") {
        return {8, 8};
    }
    if (t == "long" || t == "unsigned long") return {pointerSize == 8 ? 4 : 4, pointerSize == 8 ? 4 : 4};
    if (t == "long double") return {16, 16};
    if (t == "std::string" || t == "string") return {32, 8};
    if (t.rfind("std::vector", 0) == 0 || t.rfind("vector<", 0) == 0) return {24, 8};
    return {pointerSize, pointerSize}; // conservative fallback
}

std::vector<StructLayoutReport> StructLayoutAnalyzer::analyzeCode(const std::string& cppSource,
                                                                  std::size_t packValue,
                                                                  std::size_t pointerSize) {
    std::vector<StructLayoutReport> reports;
    static const std::regex kStructRe(R"re(\b(?:struct|class)\s+([A-Za-z_][A-Za-z0-9_]*)\s*(?::[^{]*)?\{)re");
    static const std::regex kFieldRe(
        R"re(^\s*([A-Za-z_][A-Za-z0-9_:<>\s\*&]*?)\s+([A-Za-z_][A-Za-z0-9_]*)(?:\[(\d+)\])?(?:\s*=\s*[^;]+)?\s*;)re");

    std::size_t searchPos = 0;
    std::smatch sm;
    while (std::regex_search(cppSource.cbegin() + static_cast<std::ptrdiff_t>(searchPos),
                             cppSource.cend(), sm, kStructRe)) {
        const std::size_t matchStart = searchPos + static_cast<std::size_t>(sm.position(0));
        const std::size_t openBrace = matchStart + static_cast<std::size_t>(sm.length(0)) - 1;
        int depth = 1;
        std::size_t closeBrace = openBrace + 1;
        while (closeBrace < cppSource.size() && depth > 0) {
            if (cppSource[closeBrace] == '{') ++depth;
            else if (cppSource[closeBrace] == '}') --depth;
            ++closeBrace;
        }
        if (depth != 0) break;

        StructLayoutReport rep;
        rep.structName = sm[1].str();
        rep.packValue = packValue;

        const std::string body = cppSource.substr(openBrace + 1, closeBrace - openBrace - 2);
        std::istringstream iss(body);
        std::string line;
        while (std::getline(iss, line)) {
            const std::string t = trimCopy(line);
            if (t.empty() || t.rfind("//", 0) == 0 || t.rfind("public:", 0) == 0 ||
                t.rfind("private:", 0) == 0 || t.rfind("protected:", 0) == 0 ||
                t.find('(') != std::string::npos || t.rfind("static ", 0) == 0 ||
                t.rfind("using ", 0) == 0 || t.rfind("typedef ", 0) == 0) {
                continue;
            }
            std::smatch fm;
            if (std::regex_search(t, fm, kFieldRe)) {
                StructFieldLayout fl;
                fl.type = trimCopy(fm[1].str());
                fl.name = fm[2].str();
                if (fm[3].matched) {
                    const std::size_t parsed = zd::util::parseSizeOr(fm[3].str(), 1);
                    fl.arrayCount = std::clamp<std::size_t>(parsed == 0 ? 1 : parsed, 1, 1000000);
                }
                const auto [sz, al] = typeMetrics(fl.type, pointerSize);
                fl.sizeBytes = sz;
                fl.alignBytes = al;
                rep.fields.push_back(std::move(fl));
            }
        }

        if (!rep.fields.empty()) {
            computeOffsets(rep.fields, packValue, rep.totalSize, rep.maxAlign, rep.tailPadding, rep.totalPadding);
            rep.cacheLines = (rep.totalSize + 63) / 64;

            // Compute optimal descending-alignment field ordering
            rep.optimalOrder = rep.fields;
            std::stable_sort(rep.optimalOrder.begin(), rep.optimalOrder.end(),
                             [](const StructFieldLayout& a, const StructFieldLayout& b) {
                                 if (a.alignBytes != b.alignBytes) return a.alignBytes > b.alignBytes;
                                 return a.sizeBytes > b.sizeBytes;
                             });
            std::size_t optAlign = 1, optTail = 0, optPad = 0;
            computeOffsets(rep.optimalOrder, packValue, rep.optimalSize, optAlign, optTail, optPad);

            std::ostringstream sn;
            sn << "struct " << rep.structName << " {\n";
            for (const auto& f : rep.optimalOrder) {
                sn << "    " << f.type << " " << f.name;
                if (f.arrayCount > 1) sn << "[" << f.arrayCount << "]";
                sn << "; // offset " << f.offsetBytes << ", align " << f.alignBytes << "\n";
            }
            sn << "}; // total " << rep.optimalSize << "B (saves "
               << (rep.totalSize > rep.optimalSize ? (rep.totalSize - rep.optimalSize) : 0) << "B)\n";
            rep.reorderedSnippet = sn.str();
            reports.push_back(std::move(rep));
        }

        searchPos = closeBrace;
    }
    return reports;
}

} // namespace zd::extensions
