// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "cpp/cpp_tools.hpp"

#include "lsp/clangd_bridge.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <sstream>

namespace zd::cpp {

namespace {

std::string lowerExt(const std::filesystem::path& p) {
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return e;
}

} // namespace

bool CppTools::isCppSource(const std::filesystem::path& p) {
    const std::string e = lowerExt(p);
    return e == ".cpp" || e == ".cc" || e == ".cxx" || e == ".c" || e == ".c++";
}

bool CppTools::isCppHeader(const std::filesystem::path& p) {
    const std::string e = lowerExt(p);
    return e == ".hpp" || e == ".h" || e == ".hxx" || e == ".hh" || e == ".inl";
}

std::optional<std::filesystem::path> CppTools::switchHeaderSource(
    const std::filesystem::path& filePath,
    const std::filesystem::path& workspaceRoot) {
    if (filePath.empty()) return std::nullopt;
    const std::string stem = filePath.stem().string();
    const bool src = isCppSource(filePath);
    const bool hdr = isCppHeader(filePath);
    if (!src && !hdr) return std::nullopt;

    const std::vector<std::string> targetExts =
        src ? std::vector<std::string>{".hpp", ".h", ".hxx", ".hh"}
            : std::vector<std::string>{".cpp", ".cc", ".cxx", ".c"};

    std::error_code ec;
    // 1. Same directory
    const auto parent = filePath.parent_path();
    for (const auto& ext : targetExts) {
        const auto cand = parent / (stem + ext);
        if (std::filesystem::is_regular_file(cand, ec)) return cand;
    }

    // 2. Mirror src <-> include inside workspaceRoot
    if (!workspaceRoot.empty()) {
        std::string rel = std::filesystem::relative(parent, workspaceRoot, ec).generic_string();
        auto tryReplace = [&](const std::string& from, const std::string& to) -> std::optional<std::filesystem::path> {
            const auto pos = rel.find(from);
            if (pos != std::string::npos) {
                std::string alt = rel;
                alt.replace(pos, from.size(), to);
                for (const auto& ext : targetExts) {
                    const auto cand = workspaceRoot / alt / (stem + ext);
                    if (std::filesystem::is_regular_file(cand, ec)) return cand;
                }
            }
            return std::nullopt;
        };
        if (auto m = tryReplace("src", "include")) return m;
        if (auto m = tryReplace("include", "src")) return m;

        // 3. Recursive fallback scan inside workspace
        auto it = std::filesystem::recursive_directory_iterator(
            workspaceRoot, std::filesystem::directory_options::skip_permission_denied, ec);
        const auto end = std::filesystem::recursive_directory_iterator();
        for (; it != end && !ec; it.increment(ec)) {
            if (it->is_directory(ec)) {
                const auto name = it->path().filename().string();
                if (name == ".git" || name == ".jj" || name == "build" || name == "target" ||
                    name == "third_party" || name == "vcpkg_installed") {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if (!it->is_regular_file(ec)) continue;
            if (it->path().stem() != stem) continue;
            const std::string e = lowerExt(it->path());
            if (std::find(targetExts.begin(), targetExts.end(), e) != targetExts.end()) {
                return it->path();
            }
        }
    }
    return std::nullopt;
}

std::vector<OutlineSymbol> CppTools::parseOutline(const std::string& sourceText) {
    std::vector<OutlineSymbol> out;
    std::istringstream iss(sourceText);
    std::string line;
    int lineNo = 0;

    static const std::regex kNsRx(R"(^\s*namespace\s+([A-Za-z_][A-Za-z0-9_:]*)\s*\{?)");
    static const std::regex kTypeRx(R"(^\s*(class|struct|enum(?:\s+class)?)\s+([A-Za-z_][A-Za-z0-9_]*)\b)");
    static const std::regex kFnRx(
        R"(^\s*(?:template\s*<[^>]*>\s*)?(?:(?:inline|static|virtual|constexpr|explicit|friend|extern)\s+)*[A-Za-z_][A-Za-z0-9_:<>&*\s]*\s+([~A-Za-z_][A-Za-z0-9_:~]*)\s*\([^;]*\)\s*(?:const\s*)?(?:noexcept\s*)?(?:override\s*)?(?:final\s*)?\{?)");

    while (std::getline(iss, line)) {
        ++lineNo;
        if (line.empty()) continue;
        std::smatch m;
        if (std::regex_search(line, m, kNsRx)) {
            out.push_back({m[1].str(), "namespace", lineNo});
        } else if (std::regex_search(line, m, kTypeRx)) {
            if (line.find(';') == std::string::npos || line.find('{') != std::string::npos) {
                const std::string k = m[1].str().rfind("enum", 0) == 0 ? "enum" : m[1].str();
                out.push_back({m[2].str(), k, lineNo});
            }
        } else if (line.find('(') != std::string::npos &&
                   line.find(';') == std::string::npos &&
                   line.find("if ") == std::string::npos &&
                   line.find("if(") == std::string::npos &&
                   line.find("for ") == std::string::npos &&
                   line.find("for(") == std::string::npos &&
                   line.find("while ") == std::string::npos &&
                   line.find("while(") == std::string::npos &&
                   line.find("switch ") == std::string::npos &&
                   line.find("return ") == std::string::npos &&
                   std::regex_search(line, m, kFnRx)) {
            const std::string name = m[1].str();
            if (name != "if" && name != "for" && name != "while" && name != "switch" && name != "catch") {
                out.push_back({name, "function", lineNo});
            }
        }
    }
    return out;
}

std::vector<IncludeEntry> CppTools::parseIncludes(const std::string& sourceText) {
    std::vector<IncludeEntry> out;
    std::istringstream iss(sourceText);
    std::string line;
    int lineNo = 0;
    static const std::regex kIncRx(R"(^\s*#\s*include\s*([<"])([^>"]+)[>"])");
    while (std::getline(iss, line)) {
        ++lineNo;
        std::smatch m;
        if (std::regex_search(line, m, kIncRx)) {
            out.push_back({m[2].str(), m[1].str() == "<", lineNo});
        }
    }
    return out;
}

bool CppTools::createClassPair(const std::filesystem::path& targetDir,
                               const std::string& className,
                               const std::string& namespaceName,
                               zd::preservation::PreservationService& preservation,
                               std::filesystem::path& outHeader,
                               std::filesystem::path& outSource,
                               std::string* errorOut) {
    if (className.empty()) {
        if (errorOut) *errorOut = "Class name cannot be empty";
        return false;
    }
    outHeader = targetDir / (className + ".hpp");
    outSource = targetDir / (className + ".cpp");

    std::ostringstream hpp, cpp;
    hpp << "#pragma once\n\n";
    if (!namespaceName.empty()) hpp << "namespace " << namespaceName << " {\n\n";
    hpp << "class " << className << " {\n"
        << "  public:\n"
        << "    " << className << "();\n"
        << "    ~" << className << "();\n"
        << "};\n";
    if (!namespaceName.empty()) hpp << "\n} // namespace " << namespaceName << "\n";

    cpp << "#include \"" << className << ".hpp\"\n\n";
    if (!namespaceName.empty()) cpp << "namespace " << namespaceName << " {\n\n";
    cpp << className << "::" << className << "() = default;\n"
        << className << "::~" << className << "() = default;\n";
    if (!namespaceName.empty()) cpp << "\n} // namespace " << namespaceName << "\n";

    auto rh = preservation.atomicSave(outHeader, hpp.str(), "new-cpp-header");
    if (!rh.ok) {
        if (errorOut) *errorOut = rh.error;
        return false;
    }
    auto rs = preservation.atomicSave(outSource, cpp.str(), "new-cpp-source");
    if (!rs.ok) {
        if (errorOut) *errorOut = rs.error;
        return false;
    }
    return true;
}

SingleFileBuildSpec CppTools::buildSingleFileSpec(const std::filesystem::path& sourceFile,
                                                  const std::filesystem::path& outDir,
                                                  bool withSanitizers,
                                                  bool withDebug,
                                                  const std::string& preferredCompiler) {
    SingleFileBuildSpec spec;
    const bool isC = (lowerExt(sourceFile) == ".c");
    std::optional<std::filesystem::path> compiler;
    if (!preferredCompiler.empty()) {
        compiler = preferredCompiler;
    } else if (isC) {
        if (auto p = zd::lsp::findExecutable("clang")) compiler = p;
        else if (auto p = zd::lsp::findExecutable("gcc")) compiler = p;
    } else {
        if (auto p = zd::lsp::findExecutable("clang++")) compiler = p;
        else if (auto p = zd::lsp::findExecutable("g++")) compiler = p;
    }

    if (!compiler) {
        spec.error = "No C/C++ compiler found (install LLVM clang++/clang or MinGW g++).";
        return spec;
    }

    spec.compilerExe = compiler->string();
#ifdef _WIN32
    spec.outputExe = outDir / (sourceFile.stem().string() + ".exe");
#else
    spec.outputExe = outDir / sourceFile.stem().string();
#endif
    spec.compileArgs.push_back(isC ? "-std=c11" : "-std=c++20");
    spec.compileArgs.push_back("-Wall");
    spec.compileArgs.push_back("-Wextra");
    if (withDebug) spec.compileArgs.push_back("-g");
    if (withSanitizers) spec.compileArgs.push_back("-fsanitize=address,undefined");
    spec.compileArgs.push_back(sourceFile.string());
    spec.compileArgs.push_back("-o");
    spec.compileArgs.push_back(spec.outputExe.string());
    return spec;
}

std::vector<std::string> CppTools::buildPreprocessArgs(const std::filesystem::path& sourceFile) {
    const bool isC = (lowerExt(sourceFile) == ".c");
    return {isC ? "-std=c11" : "-std=c++20", "-E", "-P", sourceFile.string()};
}

std::vector<std::string> CppTools::buildAssemblyArgs(const std::filesystem::path& sourceFile) {
    const bool isC = (lowerExt(sourceFile) == ".c");
    return {isC ? "-std=c11" : "-std=c++20", "-S", "-O2", "-o", "-", sourceFile.string()};
}

} // namespace zd::cpp
