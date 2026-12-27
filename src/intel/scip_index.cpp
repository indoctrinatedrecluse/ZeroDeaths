// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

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

    try {
        for (const auto& d : doc["documents"]) {
            if (!d.is_object()) continue;
            auto strField = [](const json& j, const char* k, const std::string& def = {}) {
                return (j.contains(k) && j[k].is_string()) ? j[k].get<std::string>() : def;
            };
            const std::string file = strField(d, "relative_path", strField(d, "path"));

            if (d.contains("symbols") && d["symbols"].is_array()) {
                for (const auto& s : d["symbols"]) {
                    if (!s.is_object()) continue;
                    SymbolRecord rec;
                    rec.symbol = strField(s, "symbol");
                    rec.displayName = strField(s, "display_name", strField(s, "name", rec.symbol));
                    rec.kind = strField(s, "kind");
                    rec.file = file;
                    rec.line = (s.contains("line") && s["line"].is_number_integer()) ? s["line"].get<int>() : 0;
                    rec.column = (s.contains("column") && s["column"].is_number_integer()) ? s["column"].get<int>() : 0;
                    if (s.contains("relationships") && s["relationships"].is_array()) {
                        for (const auto& rel : s["relationships"]) {
                            if (!rel.is_object()) continue;
                            const std::string target = strField(rel, "symbol");
                            std::string kind = strField(rel, "kind");
                            if (kind.empty()) {
                                const bool isImpl = rel.contains("is_implementation") && rel["is_implementation"].is_boolean() &&
                                                    rel["is_implementation"].get<bool>();
                                const bool isRef = rel.contains("is_reference") && rel["is_reference"].is_boolean() &&
                                                   rel["is_reference"].get<bool>();
                                if (isImpl) kind = "implements";
                                else if (isRef) kind = "references";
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
                    occ.symbol = strField(o, "symbol");
                    occ.file = file;
                    const int roles = (o.contains("symbol_roles") && o["symbol_roles"].is_number_integer())
                                          ? o["symbol_roles"].get<int>() : 0;
                    const bool isDefFlag = o.contains("is_definition") && o["is_definition"].is_boolean() &&
                                           o["is_definition"].get<bool>();
                    occ.isDefinition = (roles & kScipDefinitionRole) != 0 || isDefFlag;
                    if (o.contains("range") && o["range"].is_array() && o["range"].size() >= 2 &&
                        o["range"][0].is_number_integer() && o["range"][1].is_number_integer()) {
                        // SCIP range array is 0-based [startLine, startCol, ...]
                        occ.line = o["range"][0].get<int>() + 1;
                        occ.column = o["range"][1].get<int>() + 1;
                    }
                    addOccurrence(std::move(occ));
                }
            }
        }
    } catch (const std::exception& ex) {
        if (errorOut) *errorOut = std::string("Malformed SCIP JSON: ") + ex.what();
        return false;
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
