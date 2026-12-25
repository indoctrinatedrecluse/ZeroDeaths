# ZeroDeaths

> A C++20 / Dear ImGui C/C++ IDE built on **Ned**, **Tree-sitter**, **`clangd`**, **`lldb-dap`**, **CMake + Ninja**, **colocated Jujutsu (`jj`) + Git workspaces**, and an **ACP/MCP Rust AI companion sidecar**.

Licensed under the **Apache License 2.0**. See [LICENSE](LICENSE), [NOTICE](NOTICE), [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), and [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) for full attribution. For milestone status, version pins, verification scripts, and upcoming features, see [ROADMAP.md](ROADMAP.md).

---

## Table of Contents

- [Architectural Principles](#architectural-principles)
- [High-Level Architecture](#high-level-architecture)
- [Technology Stack & Subsystems](#technology-stack--subsystems)
  - [1. Editor Core & Rendering](#1-editor-core--rendering)
  - [2. Preservation, Diff & Review Layer](#2-preservation-diff--review-layer)
  - [3. Git & Workspace Studio (Colocated Jujutsu + Git)](#3-git--workspace-studio-colocated-jujutsu--git)
  - [4. C/C++ Intelligence & Semantic Search](#4-cc-intelligence--semantic-search)
  - [5. Build Engineering & Project Model](#5-build-engineering--project-model)
  - [6. Debugging, Profiling & Runtime Inspection](#6-debugging-profiling--runtime-inspection)
  - [7. Testing, Fuzzing & Benchmarking](#7-testing-fuzzing--benchmarking)
  - [8. Persistent Terminal & Process Orchestration](#8-persistent-terminal--process-orchestration)
  - [9. AI Agent Sidecar & Local Inference](#9-ai-agent-sidecar--local-inference)
  - [10. Documentation & Knowledge Systems](#10-documentation--knowledge-systems)
- [Upstream Attribution & License Compliance Matrix](#upstream-attribution--license-compliance-matrix)
- [Excluded & Reference-Only Repositories](#excluded--reference-only-repositories)
- [Quickstart](#quickstart)

---

## Architectural Principles

1. **Dependencies first, full attribution:** Reuse mature upstream projects wherever possible instead of reimplementing core infrastructure. Every adopted dependency is tracked in `NOTICE` and `THIRD_PARTY_NOTICES.md` and credited according to its license terms.
2. **One editor engine:** Embed [**Ned**](https://github.com/nealmick/ned) (`ned_embed`) as the sole text/buffer/rendering engine. Never mix competing editor cores, document models, or input stacks. Upstream `third_party/ned` stays unmodified; branding and editor gutter hooks are applied at build time.
3. **C++20 host + out-of-process workers:** Rust and standalone CLI tooling (Jujutsu, `diffmantic`, `difftastic`, `ast-grep`, `zd-ai`, `sccache`, etc.) run as **async sidecar processes** over standard protocols (**LSP, DAP, ACP, MCP, JSON/CLI**). This avoids C++↔Rust FFI complexity, isolates crashes from the UI thread, and keeps copyleft tool licenses cleanly separated from the IDE binary.
4. **Never block the ImGui frame:** Parsing, LSP/DAP/ACP traffic, VCS queries, builds, diffs, and indexing run on background workers against immutable snapshots, pushing updates back to the UI thread via mutex-guarded/bounded queues.
5. **Extensible interfaces before breadth:** Build backends (`ProjectProvider`), VCS workspaces, AI providers, and plugin commands sit behind thin interfaces so the core stays focused while remaining open to additional backends.
6. **Isolated workspaces for safe editing & AI agents:** User feature work and AI agent runs execute in isolated colocated **`jj` / Git workspaces**, never blindly mutating the primary working tree.

---

## High-Level Architecture

```mermaid
flowchart TB
    UI["ZeroDeaths Host Shell (C++20 + Dear ImGui)"]
    NED["Ned Core via ned_embed (CoW Rope + Tree-sitter + EditorApi)"]
    PRES["Preservation & Review Service (WAL/Snapshots + Atomic Save + Diff)"]
    LUA["Lua 5.4 Plugin Host Seam (Optional)"]

    UI --> NED
    UI --> LUA
    NED --> PRES

    subgraph OUT["Out-of-Process Async Services & Sidecars"]
        LSP["LSP: clangd (+ clang-tidy / clang-format)"]
        INTEL["Intel: ast-grep + SCIP Index + optional semgrep CLI"]
        DAP["DAP: lldb-dap (+ WinDbg dump/symbol bridge)"]
        PROF["Profiling: Tracy Capture / optional Remotery"]
        VCS["Workspace Studio: jj (colocated Git) + libgit2 / optional gitoxide"]
        DIFF["AST Diff: diffmantic (JSON) + difftastic"]
        BUILD["ProjectProvider: CMake (Presets + File API) + Ninja + Meson/Bazel/Buck2"]
        TERM["Persistent PTY Manager (ConPTY / POSIX PTY)"]
        AI["zd-ai Sidecar (Rust: ACP + rmcp MCP + genai)"]
        DOCS["Docs: Dash Docset Reader + Doxygen / Sphinx CLI"]
    end

    NED --> LSP
    NED --> INTEL
    UI --> DAP
    UI --> PROF
    UI --> VCS
    PRES --> DIFF
    UI --> BUILD
    UI --> TERM
    UI --> AI
    UI --> DOCS

    BUILD -- "compile_commands.json" --> LSP
    BUILD -- "targets, flags, executables" --> DAP
    BUILD -- "test & fuzz targets" --> TERM
    VCS -- "isolated workspace path" --> AI
    INTEL -- "structured symbol context" --> AI
    VCS -- "diffs & undo timeline" --> PRES
```

---

## Technology Stack & Subsystems

### 1. Editor Core & Rendering
- **Primary engine:** [**nealmick/ned**](https://github.com/nealmick/ned) (`MIT`, C++20, Dear ImGui) via `ned_embed`, providing a copy-on-write (CoW) rope buffer, event-driven editing pipeline, `EditorApi`, multi-cursor view state, Tree-sitter highlighting, baseline LSP, and `libgit2` gutter markers.
- **Syntax parsing:** [**tree-sitter/tree-sitter**](https://github.com/tree-sitter/tree-sitter) (`MIT`) owns fast, fault-tolerant local syntax (highlighting, folding, structural selection). **`clangd`** owns semantic truth (macros, templates, overloads, types, cross-TU references).
- **UI shell:** Custom frameless skull-and-bones Dear ImGui shell (`IdeShell`) wrapping Ned's editor cavity with activity rail, collapsible resizable sidebar & bottom drawer, command palette, toast notifications, and settings modal.

### 2. Preservation, Diff & Review Layer
- **Transactional atomic saves & WAL history:** Native C++ `PreservationService` writes via `write-temp -> fsync -> shadow backup -> atomic rename` with append-only local history snapshots for crash recovery and rollback outside VCS.
- **Multi-mode diff & 3-way merge:**
  - Pure C++20 LCS line diff and interactive Git/`diff3` conflict resolution (`Accept Ours / Theirs / Base / Both`).
  - AST-aware structural diff via [**HarshK97/diffmantic**](https://github.com/HarshK97/diffmantic) (`MIT`, JSON CLI).
  - Toggleable syntax diff via [**Wilfred/difftastic**](https://github.com/Wilfred/difftastic) (`MIT`, CLI).

### 3. Git & Workspace Studio (Colocated Jujutsu + Git)
- **Primary VCS engine:** [**jj-vcs/jj**](https://github.com/jj-vcs/jj) (`Apache-2.0`) in colocated mode (`.jj/` alongside `.git/`), enabling automatic working-copy commits, operation-log undo, rebase-safe conflicts, and isolated parallel workspaces.
- **Git fallback & interop:** [**libgit2/libgit2**](https://github.com/libgit2/libgit2) (`GPL-2.0` with Linking Exception) and standard `git` CLI fallback for worktrees, status, diff, commit, and history. [**GitoxideLabs/gitoxide**](https://github.com/GitoxideLabs/gitoxide) (`MIT`/`Apache-2.0`) is the planned optional sidecar for large monorepos.
- **Parallel isolated workspaces:** Create and track `Primary`, `Feature`, `Bugfix`, and `Agent` workspaces from one unified view.

### 4. C/C++ Intelligence & Semantic Search
- **Semantic core:** [**`clangd`**](https://github.com/llvm/llvm-project/tree/main/clang-tools-extra/clangd) + [**Clang Tools**](https://clang.llvm.org/docs/ClangTools.html) (`Apache-2.0 WITH LLVM-exception`), kept synced via `compile_commands.json` and generated `.clangd` config. Supports standalone `clang-format` (atomic save) and `clang-tidy` diagnostics merged into the Problems panel.
- **Structural search & rewrite:** [**ast-grep/ast-grep**](https://github.com/ast-grep/ast-grep) (`MIT`, Tree-sitter AST queries/rewrites routed through atomic save).
- **Symbol graph:** [**sourcegraph/scip**](https://github.com/sourcegraph/scip) (`Apache-2.0`) interchange model for local symbol indexing and dependency exploration.
- **Optional static analysis:** [**semgrep/semgrep**](https://github.com/semgrep/semgrep) (`LGPL-2.1` CE engine), invoked strictly as an external CLI process.

### 5. Build Engineering & Project Model
All build systems sit behind a common `ProjectProvider` interface (`src/core/project_provider.hpp`):

```cpp
class ProjectProvider {
public:
    virtual ~ProjectProvider() = default;
    virtual bool discover(const Path& root) = 0;
    virtual Result configure(const Profile& preset) = 0;
    virtual std::vector<BuildTarget> targets() const = 0;
    virtual std::vector<Path> sources(const TargetId& id) const = 0;
    virtual std::optional<Path> compilationDatabase() const = 0;
    virtual ProcessHandle build(const BuildRequest& req) = 0;
    virtual ProcessHandle clean(const Profile& preset) = 0;
    virtual ProcessHandle test(const TestRequest& req) = 0;
    virtual ProcessHandle run(const RunRequest& req) = 0;
};
```

- **Primary backend:** CMake (`CMakePresets.json` + CMake File API v1) + [**ninja-build/ninja**](https://github.com/ninja-build/ninja) (`Apache-2.0`) with parsed diagnostics and `compile_commands.json` sync.
- **Additional backends:** [**Meson**](https://github.com/mesonbuild/meson), [**Bazel**](https://github.com/bazelbuild/bazel), and [**Buck2**](https://github.com/facebook/buck2).
- **Caching & linking:** [**mozilla/sccache**](https://github.com/mozilla/sccache) (`Apache-2.0`, preferred), optional user-installed [**ccache/ccache**](https://github.com/ccache/ccache) (`GPL-3.0+`), and [**rui314/mold**](https://github.com/rui314/mold) (`MIT`, Linux).

### 6. Debugging, Profiling & Runtime Inspection
- **Primary debugger:** [**`lldb-dap`**](https://github.com/llvm/llvm-project/tree/main/lldb) (`Apache-2.0 WITH LLVM-exception`) over stdio Debug Adapter Protocol, decoupled from the IDE process. Supports breakpoints (enabled, disabled, conditional), call stacks, threads, locals/variables, watch expressions, debug console REPL, and execution-line gutter tracking.
- **Windows native diagnostics:** External [**WinDbg**](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/) command generation for `.dmp` crash dumps and symbol servers.
- **Profiling & sanitizers:** [**wolfpld/tracy**](https://github.com/wolfpld/tracy) (`BSD-3-Clause`) capture workflow, optional [**Celtoys/Remotery**](https://github.com/Celtoys/Remotery) (`Apache-2.0`), and ASan/UBSan/TSan/MSan stack-trace report parsing.

### 7. Testing, Fuzzing & Benchmarking
- Target-aware test dashboard supporting **CTest**, [**GoogleTest**](https://github.com/google/googletest) (`BSD-3-Clause`), [**Catch2**](https://github.com/catchorg/Catch2) (`BSL-1.0`), and [**doctest**](https://github.com/doctest/doctest) (`MIT`).
- Microbenchmarking via [**Google Benchmark**](https://github.com/google/benchmark) (`Apache-2.0`) JSON regression comparison.
- Fuzzing integration for [**libFuzzer**](https://llvm.org/docs/LibFuzzer.html) (`Apache-2.0 WITH LLVM-exception`) and optional external [**AFL++**](https://github.com/AFLplusplus/AFLplusplus) (`AGPL-3.0-or-later`, Linux/WSL CLI only), borrowing corpus conventions from [**google/oss-fuzz**](https://github.com/google/oss-fuzz).

### 8. Persistent Terminal & Process Orchestration
- Native Apache-2.0 `SessionManager` decoupling process lifetimes from UI panels via **ConPTY** / redirected pipes (Windows) and POSIX PTY patterns.
- Supports PowerShell, CMD, Git Bash, and WSL profiles, ANSI SGR color rendering, structured exit codes, and dedicated build/test/tool/shell channels.

### 9. AI Agent Sidecar & Local Inference
- **Companion sidecar (`sidecar/zd-ai/`):** A Rust binary built directly on official permissive SDKs:
  - [**`agentclientprotocol/rust-sdk`**](https://github.com/agentclientprotocol/rust-sdk) (`Apache-2.0`) for **agent ↔ IDE** lifecycle, tool-call updates, streaming chunks, and `session/request_permission` approval gates.
  - [**`modelcontextprotocol/rust-sdk`** (`rmcp`)](https://github.com/modelcontextprotocol/rust-sdk) (`Apache-2.0`) exposing path-safe read-only workspace tools over MCP stdio.
  - [**`jeremychone/rust-genai`**](https://github.com/jeremychone/rust-genai) (`MIT OR Apache-2.0`) providing unified multi-provider inference (Gemini, Anthropic, OpenAI, and local Ollama / OpenAI-compatible servers) with streaming and tool calling.
- **Task-capability routing & isolation:** `ModelRouter` routes tasks to cloud or local models ([**ollama/ollama**](https://github.com/ollama/ollama), [**ggml-org/llama.cpp**](https://github.com/ggml-org/llama.cpp)) without storing raw API keys; agent sessions operate in isolated workspaces with human approval cards before file writes.

### 10. Documentation & Knowledge Systems
- Clean-room **Dash docset** reader for offline library docs without linking GPL Zeal.
- External CLI integrations for [**doxygen/doxygen**](https://github.com/doxygen/doxygen) (`GPL-2.0`) and [**sphinx-doc/sphinx**](https://github.com/sphinx-doc/sphinx) (`BSD-2-Clause`).

---

## Upstream Attribution & License Compliance Matrix

### Permissive (Direct Dependency or Bundled Sidecar)

| Repository | License | Integration Mode |
| --- | --- | --- |
| [`nealmick/ned`](https://github.com/nealmick/ned) | MIT | Embedded C++20 core (`ned_embed`) |
| [`tree-sitter/tree-sitter`](https://github.com/tree-sitter/tree-sitter) | MIT | Embedded via Ned |
| [`ocornut/imgui`](https://github.com/ocornut/imgui) | MIT | Embedded via Ned (docking branch) |
| [`agentclientprotocol/rust-sdk`](https://github.com/agentclientprotocol/rust-sdk) | Apache-2.0 | Embedded in `zd-ai` sidecar |
| [`modelcontextprotocol/rust-sdk`](https://github.com/modelcontextprotocol/rust-sdk) | Apache-2.0 | Embedded in `zd-ai` sidecar |
| [`jeremychone/rust-genai`](https://github.com/jeremychone/rust-genai) | MIT / Apache-2.0 | Embedded in `zd-ai` sidecar |
| [`petgraph-rs/petgraph`](https://github.com/petgraph/petgraph) | MIT / Apache-2.0 | Embedded in `zd-resolve` sidecar |
| [`prefix-dev/resolvo`](https://github.com/prefix-dev/resolvo) | BSD-3-Clause | Embedded in `zd-resolve` sidecar |
| [`llvm/llvm-project`](https://github.com/llvm/llvm-project) (`clangd`, Clang Tools, `lldb-dap`, `libFuzzer`) | Apache-2.0 WITH LLVM-exception | External toolchain binaries |
| [`ninja-build/ninja`](https://github.com/ninja-build/ninja) | Apache-2.0 | External build runner |
| [`jj-vcs/jj`](https://github.com/jj-vcs/jj) | Apache-2.0 | Out-of-process VCS sidecar |
| [`GitoxideLabs/gitoxide`](https://github.com/GitoxideLabs/gitoxide) | MIT / Apache-2.0 | Optional out-of-process Git sidecar |
| [`HarshK97/diffmantic`](https://github.com/HarshK97/diffmantic) | MIT | External CLI (JSON AST diff) |
| [`Wilfred/difftastic`](https://github.com/Wilfred/difftastic) | MIT | External CLI (syntax diff) |
| [`ast-grep/ast-grep`](https://github.com/ast-grep/ast-grep) | MIT | External CLI (structural search/rewrite) |
| [`sourcegraph/scip`](https://github.com/sourcegraph/scip) | Apache-2.0 | Protocol / index schema |
| [`ggml-org/llama.cpp`](https://github.com/ggml-org/llama.cpp) | MIT | Local inference server |
| [`ollama/ollama`](https://github.com/ollama/ollama) | MIT | Local inference API |
| [`wolfpld/tracy`](https://github.com/wolfpld/tracy) | BSD-3-Clause | Profiler capture CLI / viewer |
| [`Celtoys/Remotery`](https://github.com/Celtoys/Remotery) | Apache-2.0 | Optional telemetry adapter |
| [`mozilla/sccache`](https://github.com/mozilla/sccache) | Apache-2.0 | External compiler cache |
| [`rui314/mold`](https://github.com/rui314/mold) | MIT (v2.0+) | External Linux linker |
| [`mesonbuild/meson`](https://github.com/mesonbuild/meson) | Apache-2.0 | `ProjectProvider` backend |
| [`bazelbuild/bazel`](https://github.com/bazelbuild/bazel) | Apache-2.0 | `ProjectProvider` backend |
| [`facebook/buck2`](https://github.com/facebook/buck2) | MIT / Apache-2.0 | `ProjectProvider` backend |
| [`google/googletest`](https://github.com/google/googletest) | BSD-3-Clause | Test runner adapter |
| [`catchorg/Catch2`](https://github.com/catchorg/Catch2) | BSL-1.0 | Test runner adapter |
| [`doctest/doctest`](https://github.com/doctest/doctest) | MIT | Test runner adapter |
| [`google/benchmark`](https://github.com/google/benchmark) | Apache-2.0 | Benchmark runner adapter |
| [`sphinx-doc/sphinx`](https://github.com/sphinx-doc/sphinx) | BSD-2-Clause | External doc generator CLI |

### Weak Copyleft / Linking Exception

| Repository | License | Rule |
| --- | --- | --- |
| [`libgit2/libgit2`](https://github.com/libgit2/libgit2) | GPL-2.0 with Linking Exception | Safe to link unmodified; any modifications to `libgit2` must remain GPL-2.0. |
| [`semgrep/semgrep`](https://github.com/semgrep/semgrep) | LGPL-2.1 (CE engine) | Invoke strictly as an optional external CLI process. |
| [`freeCodeCamp/devdocs`](https://github.com/freeCodeCamp/devdocs) | MPL-2.0 | Architecture reference only. |

### Strong Copyleft — External User-Invoked CLI Only (Never Link or Embed)

| Repository | License | Rule |
| --- | --- | --- |
| [`doxygen/doxygen`](https://github.com/doxygen/doxygen) | GPL-2.0 | External CLI only. |
| [`ccache/ccache`](https://github.com/ccache/ccache) | GPL-3.0+ | External CLI only; prefer `sccache`. |
| [`AFLplusplus/AFLplusplus`](https://github.com/AFLplusplus/AFLplusplus) | AGPL-3.0-or-later | External Linux/WSL CLI only. |
| [`zealdocs/zeal`](https://github.com/zealdocs/zeal) | GPL-3.0 | Never linked or copied; Dash docsets read independently. |

### Fair Source / Restricted — Inspiration Only

| Repository | License | Rule |
| --- | --- | --- |
| [`gitbutlerapp/gitbutler`](https://github.com/gitbutlerapp/gitbutler) | FSL-1.1-MIT | UX/workflow inspiration only; no source code reuse. |

---

## Excluded & Reference-Only Repositories

| Repository | Status | Reason |
| --- | --- | --- |
| `ImGui-Terminal` (nested in Ned) | **Disabled (`ZD_ENABLE_TERMINAL=OFF`)** | BUSL-1.1 non-commercial restriction; replaced by native ConPTY/PTY `SessionManager`. |
| `zee-editor/zee` | Reference only | Duplicates Ned's CoW rope + Tree-sitter. |
| `zortax/zgui-editor` | Reference only | Competing Rust editor engine; snapshot/viewport concepts only. |
| `luce-editor/luce` | Reference only | Study Lua 5.4 plugin composition; audit license before reusing any code. |
| `gitbutlerapp/gitbutler` | UX reference only | FSL-1.1-MIT non-compete restriction. |
| `gitbutlerapp/grit` | Watchlist | Emerging MIT Rust Git engine. |
| `fabperso/wimux` | Watchlist | Windows ConPTY multiplexer reference. |
| `stippi/code-assistant`, `rust-infra/tact`, `ZSeven-W/zode` | Reference only | Agent UX, compaction, and tool-surface patterns. |
| `microsoft/terminal`, `wez/wezterm` | Reference only | ConPTY/input and multiplexer architecture. |
| `huggingface/candle` | Optional / deferred | Ollama & `llama.cpp` already cover local inference cleanly. |
| `ssraavi/diffy`, `DDAK/agentX` | Unverified / deferred | Confirm repo URL, license, and guarantees before any reuse. |

---

## Repository Layout

```text
ZeroDeaths/
├── src/
│   ├── ai/             # ModelRouter, AiHttpClient, McpRouter, AcpSessionManager
│   ├── build/          # ProjectProvider backends (CMake+Ninja, Meson, Bazel, Buck2)
│   ├── core/           # Shared interfaces & IdeWorkspaceState (.zerodeaths/state.json)
│   ├── debug/          # DAP stdio client (lldb-dap)
│   ├── diff/           # LCS line diff, 3-way merge, diffmantic/difftastic runners
│   ├── ext/            # PluginRegistry & optional Lua 5.4 host seam
│   ├── extras/         # Clean-room Dash docset reader, Doxygen/Sphinx/WinDbg/fuzz/Semgrep helpers
│   ├── intel/          # ast-grep client & SCIP symbol graph model
│   ├── lsp/            # Toolchain discovery, .clangd sync, clang-format/clang-tidy helpers
│   ├── preservation/   # Atomic saves & append-only WAL snapshot history
│   ├── process/        # Persistent ConPTY/pipe SessionManager & ANSI SGR parser
│   ├── quality/        # Sanitizer, CTest, GTest, GBench, and Tracy helpers
│   ├── ui/             # Frameless skull-and-bones IdeShell, icons, theme, welcome & panels
│   ├── vcs/            # Colocated Jujutsu (jj) + Git workspace manager
│   └── main.cpp        # Host entrypoint, Ned embedding, gutter callbacks & command registration
├── sidecar/
│   ├── zd-ai/          # Rust AI sidecar (agent-client-protocol, rmcp, genai)
│   └── zd-resolve/     # Rust conflict resolution sidecar (petgraph, resolvo)
├── cmake/              # Zero-patch Ned branding & CPack packaging rules
├── resources/          # Skull icon set (.ico/.png/.svg) & Windows VERSIONINFO template
├── scripts/            # Build, packaging & live verification scripts
├── tests/              # CTest suites for zerodeaths_core
├── third_party/ned/    # Pinned upstream Ned submodule (kept unmodified)
├── .github/workflows/  # CI build/test & manual-only release packaging workflows
├── README.md           # Overview, stack, and architecture
└── ROADMAP.md          # Phase status, version pins, shortcuts, and upcoming work
```

---

## Quickstart

```powershell
# Clone submodules and build the optional AI sidecar
git submodule update --init --recursive --depth 1
cargo build --manifest-path sidecar/zd-ai/Cargo.toml

# Build, test, and run Zero Deaths (Windows x64)
.\scripts\build.ps1 -Test -Run
```

See [ROADMAP.md](ROADMAP.md) for verification scripts, shortcuts, platform notes, packaging commands, and development status.
