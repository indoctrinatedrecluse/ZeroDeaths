// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "json.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace zd::intel {

struct SymbolOccurrence {
    std::string symbol;
    std::string file;
    int line = 0;   // 1-based
    int column = 0; // 1-based
    bool isDefinition = false;
};

struct SymbolRelationship {
    std::string targetSymbol;
    std::string kind; // e.g. "calls", "inherits", "implements", "header", "target", "test"
};

struct SymbolRecord {
    std::string symbol;
    std::string displayName;
    std::string kind;
    std::string file;
    int line = 0;
    int column = 0;
    std::vector<SymbolRelationship> relationships;
};

/// Local project-wide SCIP-compatible symbol index powering the Semantic Dependency
/// Explorer and structured AI/MCP context queries (Phase 4).
class ScipIndex {
  public:
    void clear();

    /// Loads SCIP-shaped JSON interchange payload (`documents[].symbols`, `occurrences`).
    bool loadJson(const std::string& jsonText, std::string* errorOut = nullptr);

    void addSymbol(SymbolRecord rec);
    void addOccurrence(SymbolOccurrence occ);
    void addRelationship(const std::string& fromSymbol,
                         const std::string& toSymbol,
                         const std::string& kind);

    std::vector<SymbolRecord> findSymbols(const std::string& query) const;
    std::vector<SymbolOccurrence> definitionsOf(const std::string& symbol) const;
    std::vector<SymbolOccurrence> referencesTo(const std::string& symbol) const;
    std::vector<SymbolRelationship> dependenciesOf(const std::string& symbol) const;
    std::vector<std::string> dependentsOf(const std::string& symbol) const;

    std::size_t symbolCount() const { return symbols_.size(); }
    std::size_t occurrenceCount() const { return occurrences_.size(); }

    /// Exports a compact JSON summary suitable for MCP resource/tool responses.
    nlohmann::json toSummaryJson(const std::string& symbol) const;

  private:
    std::unordered_map<std::string, SymbolRecord> symbols_;
    std::vector<SymbolOccurrence> occurrences_;
};

} // namespace zd::intel
