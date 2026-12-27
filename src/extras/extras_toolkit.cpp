// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extras/extras_toolkit.hpp"

#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace zd::extras {

namespace {

using json = nlohmann::json;

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

std::vector<DocsetEntry> ExtrasToolkit::scanDashDocsets(const std::filesystem::path& docsetsRoot) {
    std::vector<DocsetEntry> out;
    std::error_code ec;
    if (!std::filesystem::exists(docsetsRoot, ec)) {
        return out;
    }

    for (const auto& entry : std::filesystem::directory_iterator(docsetsRoot, ec)) {
        if (!entry.is_directory()) continue;
        const auto ext = entry.path().extension().string();
        if (ext != ".docset") continue;

        const std::string docsetName = entry.path().stem().string();
        const auto docsDir = entry.path() / "Contents" / "Resources" / "Documents";
        if (!std::filesystem::exists(docsDir, ec)) continue;
        {
            std::error_code ce;
            const auto canonDocs = std::filesystem::weakly_canonical(docsDir, ce);
            const auto canonRoot = std::filesystem::weakly_canonical(docsetsRoot, ce);
            if (ce || canonDocs.empty() || canonRoot.empty() ||
                std::string(canonDocs.generic_string()).rfind(canonRoot.generic_string(), 0) != 0) {
                continue;
            }
        }

        const auto customIdx = entry.path() / "Contents" / "Resources" / "zerodeaths_index.json";
        if (std::filesystem::exists(customIdx, ec)) {
            std::ifstream in(customIdx, std::ios::binary);
            if (in) {
                try {
                    json arr;
                    in >> arr;
                    if (arr.is_array()) {
                        std::error_code ce;
                        const auto canonDocs = std::filesystem::weakly_canonical(docsDir, ce);
                        for (const auto& item : arr) {
                            if (!item.is_object()) continue;
                            const std::string relPath = (item.contains("path") && item["path"].is_string())
                                                            ? item["path"].get<std::string>() : std::string{};
                            if (relPath.empty() || relPath.find(':') != std::string::npos ||
                                relPath.find('\0') != std::string::npos) continue;
                            const std::filesystem::path rp(relPath);
                            if (rp.is_absolute() || rp.has_root_name() || rp.has_root_directory()) continue;
                            bool traversal = false;
                            for (const auto& part : rp) {
                                if (part == "..") { traversal = true; break; }
                            }
                            if (traversal) continue;
                            const auto target = (docsDir / rp).lexically_normal();
                            std::error_code te;
                            const auto canonTarget = std::filesystem::weakly_canonical(target, te);
                            if (te || canonDocs.empty()) continue;
                            const std::string ds = canonDocs.generic_string();
                            const std::string ts = canonTarget.generic_string();
                            if (ts.size() <= ds.size() || ts.compare(0, ds.size(), ds) != 0 ||
                                (ds.back() != '/' && ts[ds.size()] != '/')) continue;
                            const std::string name = (item.contains("name") && item["name"].is_string())
                                                         ? item["name"].get<std::string>() : std::string{};
                            const std::string type = (item.contains("type") && item["type"].is_string())
                                                         ? item["type"].get<std::string>() : std::string{"Entry"};
                            out.push_back({name, type, docsetName, target});
                        }
                        continue;
                    }
                } catch (...) {
                    // Fall back to HTML file walk
                }
            }
        }

        for (const auto& docFile : std::filesystem::recursive_directory_iterator(docsDir, ec)) {
            if (!docFile.is_regular_file()) continue;
            const auto fext = toLower(docFile.path().extension().string());
            if (fext == ".html" || fext == ".htm") {
                out.push_back({docFile.path().stem().string(), "Page", docsetName, docFile.path()});
            }
        }
    }
    return out;
}

std::vector<DocsetEntry> ExtrasToolkit::searchDocsets(const std::vector<DocsetEntry>& index,
                                                      const std::string& query) {
    const std::string lowQ = toLower(query);
    std::vector<DocsetEntry> matches;
    for (const auto& e : index) {
        if (lowQ.empty() || toLower(e.name).find(lowQ) != std::string::npos) {
            matches.push_back(e);
        }
    }
    return matches;
}

std::vector<std::string> ExtrasToolkit::buildDoxygenArgs(const std::filesystem::path& doxyfilePath) {
    return {doxyfilePath.string()};
}

std::vector<std::string> ExtrasToolkit::buildSphinxArgs(const std::filesystem::path& sourceDir,
                                                        const std::filesystem::path& buildDir) {
    return {"-b", "html", sourceDir.string(), buildDir.string()};
}

std::vector<std::string> ExtrasToolkit::buildWinDbgDumpArgs(const std::filesystem::path& dumpFile,
                                                            const std::string& symbolPath) {
    std::vector<std::string> args = {"-z", dumpFile.string()};
    if (!symbolPath.empty()) {
        args.push_back("-y");
        args.push_back(symbolPath);
    }
    return args;
}

std::vector<std::string> ExtrasToolkit::buildLibFuzzerArgs(const std::filesystem::path& corpusDir,
                                                           int maxRuns) {
    std::vector<std::string> args = {corpusDir.string()};
    if (maxRuns > 0) {
        args.push_back("-runs=" + std::to_string(maxRuns));
    }
    return args;
}

std::vector<std::string> ExtrasToolkit::buildAflFuzzArgs(const std::filesystem::path& inputDir,
                                                         const std::filesystem::path& outputDir,
                                                         const std::filesystem::path& targetExe) {
    return {"-i", inputDir.string(), "-o", outputDir.string(), "--", targetExe.string(), "@@"};
}

std::vector<SemgrepFinding> ExtrasToolkit::parseSemgrepJson(const std::string& jsonText) {
    std::vector<SemgrepFinding> out;
    json doc;
    try {
        doc = json::parse(jsonText);
    } catch (...) {
        return out;
    }
    if (!doc.contains("results") || !doc["results"].is_array()) {
        return out;
    }
    for (const auto& r : doc["results"]) {
        if (!r.is_object()) continue;
        SemgrepFinding f;
        f.checkId = r.value("check_id", std::string{});
        f.file = r.value("path", std::string{});
        if (r.contains("start") && r["start"].is_object()) {
            f.line = r["start"].value("line", 0);
        }
        if (r.contains("extra") && r["extra"].is_object()) {
            f.severity = r["extra"].value("severity", std::string{"INFO"});
            f.message = r["extra"].value("message", std::string{});
        }
        out.push_back(std::move(f));
    }
    return out;
}

} // namespace zd::extras
