// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0

#include "intel/scip_index.hpp"

#include <algorithm>
#include <cctype>

namespace zd::intel {

namespace {

using json = nlohmann::json;

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

constexpr int kScipDefinitionRole = 0x1;

} // namespace

void ScipIndex::clear() {
    symbols_.clear();
    occurrences_.clear();
}

void ScipIndex::addSymbol(SymbolRecord rec) {
    if (rec.symbol.empty()) {
        return;
    }
    if (rec.displayName.empty()) {
        rec.displayName = rec.symbol;
    }
    symbols_[rec.symbol] = std::move(rec);
}

void ScipIndex::addOccurrence(SymbolOccurrence occ) {
    if (occ.symbol.empty()) {
        return;
    }
    if (occ.isDefinition) {
        auto& rec = symbols_[occ.symbol];
        if (rec.symbol.empty()) {
            rec.symbol = occ.symbol;
            rec.displayName = occ.symbol;
        }
        if (rec.file.empty()) {
            rec.file = occ.file;
            rec.line = occ.line;
            rec.column = occ.column;
        }
    }
    occurrences_.push_back(std::move(occ));
}

void ScipIndex::addRelationship(const std::string& fromSymbol,
                                const std::string& toSymbol,
                                const std::string& kind) {
    if (fromSymbol.empty() || toSymbol.empty()) {
        return;
    }
    auto& rec = symbols_[fromSymbol];
    if (rec.symbol.empty()) {
        rec.symbol = fromSymbol;
        rec.displayName = fromSymbol;
    }
    rec.relationships.push_back({toSymbol, kind});
}

bool ScipIndex::loadJson(const std::string& jsonText, std::string* errorOut) {
    json doc;
    try {
        doc = json::parse(jsonText);
    } catch (const std::exception& ex) {
        if (errorOut) *errorOut = std::string("Invalid SCIP JSON: ") + ex.what();
        return false;
    }

    if (!doc.contains("documents") || !doc["documents"].is_array()) {
        if (errorOut) *errorOut = "SCIP JSON missing 'documents' array";
        return false;
    }

    for (const auto& d : doc["documents"]) {
        if (!d.is_object()) continue;
        const std::string file = d.value("relative_path", d.value("path", std::string{}));

        if (d.contains("symbols") && d["symbols"].is_array()) {
            for (const auto& s : d["symbols"]) {
                if (!s.is_object()) continue;
                SymbolRecord rec;
                rec.symbol = s.value("symbol", std::string{});
                rec.displayName = s.value("display_name", s.value("name", rec.symbol));
                rec.kind = s.value("kind", std::string{});
                rec.file = file;
                rec.line = s.value("line", 0);
                rec.column = s.value("column", 0);
                if (s.contains("relationships") && s["relationships"].is_array()) {
                    for (const auto& rel : s["relationships"]) {
                        if (!rel.is_object()) continue;
                        const std::string target = rel.value("symbol", std::string{});
                        std::string kind = rel.value("kind", std::string{});
                        if (kind.empty()) {
                            if (rel.value("is_implementation", false)) kind = "implements";
                            else if (rel.value("is_reference", false)) kind = "references";
                            else kind = "related";
                        }
                        if (!target.empty()) {
                            rec.relationships.push_back({target, kind});
                        }
                    }
                }
                addSymbol(std::move(rec));
            }
        }

        if (d.contains("occurrences") && d["occurrences"].is_array()) {
            for (const auto& o : d["occurrences"]) {
                if (!o.is_object()) continue;
                SymbolOccurrence occ;
                occ.symbol = o.value("symbol", std::string{});
                occ.file = file;
                const int roles = o.value("symbol_roles", 0);
                occ.isDefinition = (roles & kScipDefinitionRole) != 0 || o.value("is_definition", false);
                if (o.contains("range") && o["range"].is_array() && o["range"].size() >= 2) {
                    // SCIP range array is 0-based [startLine, startCol, ...]
                    occ.line = o["range"][0].get<int>() + 1;
                    occ.column = o["range"][1].get<int>() + 1;
                }
                addOccurrence(std::move(occ));
            }
        }
    }
    return true;
}

std::vector<SymbolRecord> ScipIndex::findSymbols(const std::string& query) const {
    const std::string lowQ = toLower(query);
    std::vector<SymbolRecord> out;
    for (const auto& [sym, rec] : symbols_) {
        if (lowQ.empty() ||
            toLower(rec.displayName).find(lowQ) != std::string::npos ||
            toLower(sym).find(lowQ) != std::string::npos) {
            out.push_back(rec);
        }
    }
    std::sort(out.begin(), out.end(), [](const SymbolRecord& a, const SymbolRecord& b) {
        return a.displayName < b.displayName;
    });
    return out;
}

std::vector<SymbolOccurrence> ScipIndex::definitionsOf(const std::string& symbol) const {
    std::vector<SymbolOccurrence> out;
    for (const auto& occ : occurrences_) {
        if (occ.symbol == symbol && occ.isDefinition) {
            out.push_back(occ);
        }
    }
    return out;
}

std::vector<SymbolOccurrence> ScipIndex::referencesTo(const std::string& symbol) const {
    std::vector<SymbolOccurrence> out;
    for (const auto& occ : occurrences_) {
        if (occ.symbol == symbol && !occ.isDefinition) {
            out.push_back(occ);
        }
    }
    return out;
}

std::vector<SymbolRelationship> ScipIndex::dependenciesOf(const std::string& symbol) const {
    auto it = symbols_.find(symbol);
    if (it == symbols_.end()) {
        return {};
    }
    return it->second.relationships;
}

std::vector<std::string> ScipIndex::dependentsOf(const std::string& symbol) const {
    std::vector<std::string> out;
    for (const auto& [sym, rec] : symbols_) {
        for (const auto& rel : rec.relationships) {
            if (rel.targetSymbol == symbol) {
                out.push_back(sym);
                break;
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

json ScipIndex::toSummaryJson(const std::string& symbol) const {
    json out;
    out["symbol"] = symbol;
    auto defs = definitionsOf(symbol);
    json defArr = json::array();
    for (const auto& d : defs) {
        defArr.push_back({{"file", d.file}, {"line", d.line}, {"column", d.column}});
    }
    out["definitions"] = std::move(defArr);
    out["referenceCount"] = referencesTo(symbol).size();

    json depArr = json::array();
    for (const auto& r : dependenciesOf(symbol)) {
        depArr.push_back({{"target", r.targetSymbol}, {"kind", r.kind}});
    }
    out["dependencies"] = std::move(depArr);
    out["dependents"] = dependentsOf(symbol);
    return out;
}

} // namespace zd::intel
