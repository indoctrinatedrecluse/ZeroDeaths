// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.

#include "extensions/language_pack.hpp"

#include "lsp/clangd_bridge.hpp"

#include <algorithm>
#include <cctype>

namespace zd::extensions {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

void LanguagePack::registerWithIde(ExtensionManager& foundry, zd::events::EventHub* pulse) {
    seedLanguages();
    ExtensionManifest m;
    m.id = kExtensionId;
    m.displayName = "Polyglot Language & Toolchain Pack";
    m.version = "1.0.0";
    m.kind = ExtensionKind::LanguageService;
    m.capabilities = {"workspace.read", "toolchain.probe"};
    m.provides = {"languages.polyglot"};
    m.ownsTargets = {"language_pack_panel"};
    m.priority = 35;
    m.state = LifecycleState::Enabled;
    foundry.upsertManifest(std::move(m));

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.languages";
        ev.category = zd::events::EventCategory::Extension;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "LANGUAGE_PACK_READY";
        ev.title = "Polyglot Language Pack loaded (" + std::to_string(langs_.size()) + " languages)";
        ev.actions = {"inspect_extensions", "inspect_toolchain"};
        pulse->publish(std::move(ev));
    }
}

void LanguagePack::seedLanguages() {
    langs_ = {
        {"c", "C", {".c", ".h"}, "clang", "--version", "clang {file} -o out && out", "clangd",
         "#include <stdio.h>\nint main(void) { puts(\"Hello\"); return 0; }\n", false, {}},
        {"cpp", "C++", {".cpp", ".cc", ".cxx", ".hpp", ".hh", ".hxx"}, "clang++", "--version", "clang++ -std=c++20 {file}", "clangd",
         "#include <iostream>\nint main() { std::cout << \"Hello\\n\"; }\n", false, {}},
        {"rust", "Rust", {".rs"}, "rustc", "--version", "rustc {file}", "rust-analyzer",
         "fn main() {\n    println!(\"Hello\");\n}\n", false, {}},
        {"zig", "Zig", {".zig"}, "zig", "version", "zig run {file}", "zls",
         "const std = @import(\"std\");\npub fn main() void { std.debug.print(\"Hello\\n\", .{}); }\n", false, {}},
        {"nim", "Nim", {".nim"}, "nim", "--version", "nim c -r {file}", "nimlsp",
         "echo \"Hello from Nim\"\n", false, {}},
        {"go", "Go", {".go"}, "go", "version", "go run {file}", "gopls",
         "package main\nimport \"fmt\"\nfunc main() { fmt.Println(\"Hello\") }\n", false, {}},
        {"python", "Python", {".py"}, "python", "--version", "python {file}", "pyright",
         "def main():\n    print(\"Hello\")\n\nif __name__ == \"__main__\":\n    main()\n", false, {}},
        {"js", "JavaScript", {".js", ".mjs", ".cjs"}, "node", "--version", "node {file}", "typescript-language-server",
         "console.log(\"Hello\");\n", false, {}},
        {"ts", "TypeScript", {".ts", ".tsx"}, "tsc", "--version", "npx tsx {file}", "typescript-language-server",
         "const greet = (name: string): string => `Hello, ${name}`;\nconsole.log(greet(\"ZD\"));\n", false, {}},
        {"csharp", "C#", {".cs"}, "dotnet", "--version", "dotnet run", "omnisharp",
         "Console.WriteLine(\"Hello\");\n", false, {}},
        {"java", "Java", {".java"}, "javac", "-version", "java {file}", "jdtls",
         "public class Main { public static void main(String[] args) { System.out.println(\"Hello\"); } }\n", false, {}},
        {"kotlin", "Kotlin", {".kt", ".kts"}, "kotlinc", "-version", "kotlinc {file} -include-runtime -d app.jar", "kotlin-language-server",
         "fun main() { println(\"Hello\") }\n", false, {}},
        {"swift", "Swift", {".swift"}, "swift", "--version", "swift {file}", "sourcekit-lsp",
         "print(\"Hello\")\n", false, {}},
        {"lua", "Lua", {".lua"}, "lua", "-v", "lua {file}", "lua-language-server",
         "print(\"Hello from Lua\")\n", false, {}},
        {"ruby", "Ruby", {".rb"}, "ruby", "--version", "ruby {file}", "solargraph",
         "puts \"Hello\"\n", false, {}},
        {"php", "PHP", {".php"}, "php", "--version", "php {file}", "intelephense",
         "<?php\necho \"Hello\\n\";\n", false, {}},
        {"haskell", "Haskell", {".hs"}, "ghc", "--version", "runghc {file}", "haskell-language-server-wrapper",
         "main :: IO ()\nmain = putStrLn \"Hello\"\n", false, {}},
        {"ocaml", "OCaml", {".ml", ".mli"}, "ocaml", "-version", "ocaml {file}", "ocamllsp",
         "print_endline \"Hello\"\n", false, {}},
        {"elixir", "Elixir", {".ex", ".exs"}, "elixir", "--version", "elixir {file}", "elixir-ls",
         "IO.puts(\"Hello\")\n", false, {}},
        {"erlang", "Erlang", {".erl", ".hrl"}, "erl", "-eval halt().", "escript {file}", "erlang_ls",
         "-module(main).\n-export([start/0]).\nstart() -> io:format(\"Hello~n\").\n", false, {}},
        {"julia", "Julia", {".jl"}, "julia", "--version", "julia {file}", "languageserver",
         "println(\"Hello from Julia\")\n", false, {}},
        {"dart", "Dart", {".dart"}, "dart", "--version", "dart run {file}", "dart",
         "void main() {\n  print('Hello');\n}\n", false, {}},
        {"asm", "Assembly (x86/ARM)", {".asm", ".s", ".S"}, "nasm", "-v", "nasm -f win64 {file}", "asm-lsp",
         "section .text\nglobal main\nmain:\n    xor eax, eax\n    ret\n", false, {}},
        {"glsl", "GLSL / HLSL Shaders", {".glsl", ".vert", ".frag", ".hlsl", ".comp"}, "glslangValidator", "--version", "glslangValidator {file}", "glsl_analyzer",
         "#version 450 core\nlayout(location = 0) out vec4 fragColor;\nvoid main() { fragColor = vec4(1.0); }\n", false, {}},
        {"sql", "SQL", {".sql"}, "sqlite3", "--version", "sqlite3 :memory: < {file}", "sqls",
         "SELECT 'Hello Zero Deaths' AS greeting;\n", false, {}},
        {"powershell", "PowerShell / Shell", {".ps1", ".sh"}, "pwsh", "--version", "pwsh -File {file}", "powershell-editor-services",
         "Write-Host \"Hello Zero Deaths\"\n", false, {}},
    };
}

void LanguagePack::probeInstalled(zd::resolver::OperationCoordinator& coordinator,
                                  zd::events::EventHub* pulse) {
    auto lease = coordinator.tryAcquire(kResourceKey, kExtensionId, zd::resolver::LeaseMode::SharedRead);
    if (!lease.valid()) return;

    int found = 0;
    for (auto& l : langs_) {
        if (auto p = zd::lsp::findExecutable(l.compilerOrRuntime)) {
            l.installed = true;
            l.exePath = *p;
            ++found;
        } else {
            l.installed = false;
            l.exePath.clear();
        }
    }
    coordinator.release(lease);

    if (pulse) {
        zd::events::PulseEvent ev;
        ev.source = "ext.languages";
        ev.category = zd::events::EventCategory::Toolchain;
        ev.severity = zd::events::EventSeverity::Info;
        ev.code = "LANGUAGES_PROBED";
        ev.title = "Language Pack detected " + std::to_string(found) + "/" +
                   std::to_string(langs_.size()) + " compilers/runtimes";
        ev.actions = {"inspect_toolchain", "inspect_extensions"};
        pulse->publish(std::move(ev));
    }
}

const LanguageDef* LanguagePack::detectForFile(const std::filesystem::path& filePath) const {
    const std::string ext = toLower(filePath.extension().string());
    if (ext.empty()) return nullptr;
    for (const auto& l : langs_) {
        for (const auto& e : l.extensions) {
            if (e == ext) return &l;
        }
    }
    return nullptr;
}

} // namespace zd::extensions
