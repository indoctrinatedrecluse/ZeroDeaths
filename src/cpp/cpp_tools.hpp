// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#pragma once

#include "preservation/preservation_service.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace zd::cpp {

struct OutlineSymbol {
    std::string name;
    std::string kind; // "namespace", "class", "struct", "enum", "function"
    int line = 1;
};

struct IncludeEntry {
    std::string header;
    bool isSystem = false;
    int line = 1;
};

struct SingleFileBuildSpec {
    std::string compilerExe;
    std::vector<std::string> compileArgs;
    std::filesystem::path outputExe;
    std::string error;
};

/// C/C++-specific productivity utilities: header/source switching, outline &
/// include parsing, atomic class pair creation, and single-file build/run/asm/preprocess.
class CppTools {
  public:
    static bool isCppSource(const std::filesystem::path& p);
    static bool isCppHeader(const std::filesystem::path& p);

    /// Switches between `.cpp/.cc/.cxx/.c` and `.hpp/.h/.hxx/.hh` across the same dir,
    /// `include/`<->`src/` mirrors, or recursively inside `workspaceRoot`.
    static std::optional<std::filesystem::path> switchHeaderSource(
        const std::filesystem::path& filePath,
        const std::filesystem::path& workspaceRoot = {});

    static std::vector<OutlineSymbol> parseOutline(const std::string& sourceText);
    static std::vector<IncludeEntry> parseIncludes(const std::string& sourceText);

    /// Atomically creates `<ClassName>.hpp` and `<ClassName>.cpp` with `#pragma once`.
    static bool createClassPair(const std::filesystem::path& targetDir,
                                const std::string& className,
                                const std::string& namespaceName,
                                zd::preservation::PreservationService& preservation,
                                std::filesystem::path& outHeader,
                                std::filesystem::path& outSource,
                                std::string* errorOut = nullptr);

    /// Discovers a compiler (`clang++`, `g++`, `clang`, `gcc`) and creates a standalone
    /// single-file compile command for running or debugging individual C/C++ files.
    static SingleFileBuildSpec buildSingleFileSpec(const std::filesystem::path& sourceFile,
                                                   const std::filesystem::path& outDir,
                                                   bool withSanitizers = false,
                                                   bool withDebug = true,
                                                   const std::string& preferredCompiler = {});

    static std::vector<std::string> buildPreprocessArgs(const std::filesystem::path& sourceFile);
    static std::vector<std::string> buildAssemblyArgs(const std::filesystem::path& sourceFile);
};

} // namespace zd::cpp
