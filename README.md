# ZeroDeaths

> A C++20 / Dear ImGui C/C++ IDE built on **Ned**, **Tree-sitter**, **`clangd`**, **`lldb-dap`**, **CMake + Ninja**, and **colocated Jujutsu (`jj`) + Git workspaces**, designed around upstream dependencies, out-of-process protocol boundaries, and strict license attribution.

---

## Table of Contents

- [Architectural Principles](#architectural-principles)
- [High-Level Architecture](#high-level-architecture)
- [Subsystem Blueprint](#subsystem-blueprint)
  - [1. Editor Core & Rendering](#1-editor-core--rendering)
  - [2. Preservation, Diff & Review Layer](#2-preservation-diff--review-layer)
  - [3. Git & Workspace Studio (Colocated Jujutsu + Git)](#3-git--workspace-studio-colocated-jujutsu--git)
  - [4. C/C++ Intelligence & Semantic Search](#4-cc-intelligence--semantic-search)
  - [5. Build Engineering & Project Model](#5-build-engineering--project-model)
  - [6. Debugging, Profiling & Runtime Inspection](#6-debugging-profiling--runtime-inspection)
  - [7. Testing, Fuzzing & Benchmarking](#7-testing-fuzzing--benchmarking)
  - [8. Persistent Terminal & Process Orchestration](#8-persistent-terminal--process-orchestration)
  - [9. AI Agent & Local Inference Subsystem](#9-ai-agent--local-inference-subsystem)
  - [10. Documentation & Knowledge Systems](#10-documentation--knowledge-systems)
- [Phased Roadmap](#phased-roadmap)
- [Sifting Summary: What Was Excluded or Reference-Only](#sifting-summary-what-was-excluded-or-reference-only)
- [Upstream Attribution & License Compliance Matrix](#upstream-attribution--license-compliance-matrix)
- [Pre-Adoption Verification Checklist](#pre-adoption-verification-checklist)
- [Next Steps](#next-steps)

---

## Architectural Principles

1. **Dependencies first, full attribution:** Reuse mature upstream projects wherever possible instead of reimplementing core infrastructure. Every adopted dependency is tracked in a `THIRD_PARTY_NOTICES.md` file (to be added in Phase 0) and credited according to its exact license terms.
2. **One editor engine:** Embed [**Ned**](https://github.com/nealmick/ned) (`ned_embed` / `ImGui_Ned_Embed`) as the sole text/buffer/rendering engine. Never mix two competing editor cores, document models, or input stacks.
3. **C++20 host + out-of-process workers:** Many of the strongest tooling components (Jujutsu, `diffmantic`, `difftastic`, `ast-grep`, ACP agents, `sccache`, etc.) are written in Rust or distributed as standalone binaries. Running them as **async sidecar processes** over standard protocols (**LSP, DAP, ACP, MCP, JSON/CLI**) eliminates C++↔Rust FFI complexity, isolates crashes from the UI thread, and keeps copyleft tool licenses cleanly separated from the IDE binary.
4. **Never block the ImGui frame:** All parsing, LSP/DAP/ACP traffic, VCS queries, builds, diffs, and indexing run on background workers against immutable snapshots, cancelling stale work automatically and delivering updates to the UI thread via lock-free/bounded event queues.
5. **Extensible interfaces before breadth:** Abstract build backends (`ProjectProvider`), VCS workspaces (`WorkspaceProvider`), AI providers, and terminal sessions behind thin interfaces so v1 stays focused (CMake + Ninja, `jj`/Git, `clangd`, `lldb-dap`) while remaining open to Meson/Bazel/Buck2, extra agents, and extra analyzers later.
6. **Isolated workspaces for safe editing & AI agents:** Both user feature branches and AI agent runs execute in isolated colocated **`jj` / Git workspaces**, never blindly mutating the primary working tree.

---

## High-Level Architecture

```mermaid
flowchart TB
    UI["ZeroDeaths Host Shell (C++20 + Dear ImGui)"]
    NED["Ned Core via ned_embed (CoW Rope + Tree-sitter + EditorApi + Event Bus)"]
    PRES["Preservation & Review Service (WAL/Snapshots + Atomic Save + Diff)"]
    LUA["Lua 5.4 Plugin Host (Future Extensibility)"]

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
        BUILD["ProjectProvider: CMake (Presets + File API) + Ninja + sccache/ccache"]
        TERM["Persistent PTY Manager (ConPTY / POSIX PTY)"]
        AI["AI Gateway: ACP Agents + MCP Tools + Provider Router"]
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

## Subsystem Blueprint

### 1. Editor Core & Rendering

- **Primary engine:** [**nealmick/ned**](https://github.com/nealmick/ned) (`MIT`, C++20, Dear ImGui) consumed via `ned_embed` / `ImGui_Ned_Embed`.
  - Already provides: copy-on-write (CoW) rope buffer, event-driven `Commands -> Operations -> Document State` pipeline, `EditorApi`, multi-cursor selection in view state, Tree-sitter highlighting, baseline LSP (`lsp.json`), `libgit2` gutter markers, docked multi-tab file explorer, and an overlay terminal.
- **Syntax parsing:** [**tree-sitter/tree-sitter**](https://github.com/tree-sitter/tree-sitter) (`MIT`), already integrated in Ned.
  - Strict responsibility split: **Tree-sitter** owns fast, fault-tolerant local syntax (highlighting, folding, structural selection, indentation, outline). **`clangd`** owns semantic truth (macros, templates, overloads, types, cross-TU references).
- **Large-file & concurrency lessons (reference-only):**
  - Borrow viewport-only rendering and stale-result cancellation against immutable buffer snapshots inspired by [**zortax/zgui-editor**](https://github.com/zortax/zgui-editor) (`Apache-2.0`) and async Tree-sitter ergonomics from [**zee-editor/zee**](https://github.com/zee-editor/zee) (`Apache-2.0`).
- **Plugin architecture (later phase):**
  - Keep a thin command/event extension seam inspired by [**luce-editor/luce**](https://github.com/luce-editor/luce) (Lua 5.4 plugin engine, command palette, split-view composition). *License audit required before reusing any code directly.*

### 2. Preservation, Diff & Review Layer

Replaces the original idea of embedding Zee directly with a native C++ service built on top of Ned's existing CoW rope:

- **Instant non-destructive snapshots & crash recovery:** Because Ned's document buffer is copy-on-write, taking in-memory snapshots is O(1). Persist incremental edits and checkpoints to an append-only journal / SQLite local history store so buffers survive crashes and support per-file rollback outside Git/Jujutsu.
- **Transactional atomic saves:** All saves and batch refactors (`clang-tidy --fix`, `ast-grep` rewrites, AI patch applications) go through `write-temp -> fsync -> atomic rename`, recording a pre-edit shadow backup for one-click rollback.
- **Multi-mode diff viewer (side-by-side & inline ImGui view):**
  - **Standard line diff & interactive 3-way merge:** Backed by Git/`libgit2`/`jj` conflict markers for deterministic staging and conflict resolution.
  - **AST-aware structural diff:** [**HarshK97/diffmantic**](https://github.com/HarshK97/diffmantic) (`MIT`, CLI with JSON output) — understands moved functions, renamed elements, and C/C++ structural edits (with line-diff fallback for unsupported files).
  - **Alternate syntax diff:** [**Wilfred/difftastic**](https://github.com/Wilfred/difftastic) (`MIT`, CLI) — toggleable read-only diff view for complex C++ changes.
- **Pre-save / pre-commit review queue:** Unified panel showing pending hunks, `clang-tidy` diagnostics, and AST diff summaries before committing or accepting agent edits.

### 3. Git & Workspace Studio (Colocated Jujutsu + Git)

Instead of a minimal Source Control sidebar, ZeroDeaths ships a **unified Workspace Studio** built around **colocated Jujutsu (`jj`) + Git** repositories:

- **Primary VCS engine:** [**jj-vcs/jj**](https://github.com/jj-vcs/jj) (`Apache-2.0`, invoked via CLI/structured output sidecar).
  - Colocated mode keeps `.jj/` and `.git/` side-by-side so existing Git tools, CI, remotes, and team workflows work unchanged.
  - Unlocks automatic working-copy commits, first-class operation log & instant undo, rebase-safe conflict preservation (conflicts are stored as data rather than blocking work), and stacked changes.
- **Git interop & fast read paths:**
  - [**libgit2/libgit2**](https://github.com/libgit2/libgit2) (`GPL-2.0` with Linking Exception, already in Ned's ecosystem) for fast in-process repository status, blame, gutter markers, and fallback non-`jj` repos.
  - [**GitoxideLabs/gitoxide**](https://github.com/GitoxideLabs/gitoxide) (`MIT`/`Apache-2.0`) as an optional sidecar/future backend if `libgit2` hits performance limits on huge monorepos.
  - [**gitbutlerapp/grit**](https://github.com/gitbutlerapp/grit) (`MIT`) tracked as an emerging Rust Git engine—not adopted in v1 until maturity catches up with `git`/`gitoxide`.
- **Headline feature — Parallel Isolated Workspaces:**
  - Create and track multiple workspaces from one repository graph: `main`, a feature workspace, a bugfix workspace, and one or more **AI agent workspaces** (via `jj workspace add` or `git worktree add`).
  - Inspect all active workspaces in a unified graph, review changes via `diffmantic` / `difftastic`, and cherry-pick / squash / promote verified changes back to your primary workspace.
- **UX reference (no code reuse):** Study [**gitbutlerapp/gitbutler**](https://github.com/gitbutlerapp/gitbutler) for stacked-branch ergonomics, undo timeline presentation, and forge workflows. *Strictly excluded from code reuse due to FSL-1.1-MIT non-compete terms.*

### 4. C/C++ Intelligence & Semantic Search

- **Semantic core:** [**`clangd`**](https://github.com/llvm/llvm-project/tree/main/clang-tools-extra/clangd) + [**Clang Tools**](https://clang.llvm.org/docs/ClangTools.html) (`Apache-2.0 WITH LLVM-exception`).
  - Driven directly by `compile_commands.json` generated by the Build subsystem.
  - Extend Ned's LSP client to support: diagnostics panel, completion, hover, signature help, inlay hints, semantic tokens, code actions/quick fixes, rename, document/workspace symbols, call hierarchy, and formatting.
  - Support both `clangd`-embedded `clang-tidy`/`clang-format` and explicit standalone batch invocations for CI-parity review runs.
- **Structural search & rewrite:** [**ast-grep/ast-grep**](https://github.com/ast-grep/ast-grep) (`MIT`, CLI/JSON) using Tree-sitter patterns for C/C++ AST queries and scripted refactors (routed through the Preservation atomic-save layer).
- **Cross-project symbol graph:** [**sourcegraph/scip**](https://github.com/sourcegraph/scip) (`Apache-2.0`) as the interchange format for a local project-wide index powering the **Semantic Dependency Explorer**:
  - Select any class/function to inspect callers/callees, header dependencies, overrides, dependent types, owning build targets, covering tests, and symbol Git/`jj` history.
  - Expose the same structured graph to AI agents via MCP.
- **Optional rule-based static analysis:** [**semgrep/semgrep**](https://github.com/semgrep/semgrep) (`LGPL-2.1` CE engine) strictly as an optional external CLI runner for custom coding standards and security checks (never linked).

### 5. Build Engineering & Project Model

Define a common abstract interface from day one so CMake is never hardcoded into the UI:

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

- **v1 provider — CMake + Ninja:**
  - Parse `CMakePresets.json` / `CMakeUserPresets.json` for configure/build/test/workflow profiles (including sanitizer presets).
  - Query the **CMake File API** (`codemodel-v2`, `toolchains-v1`, `cmakeFiles-v1`, `cache-v2`) to populate target trees, source lists, compiler toolchains, and LLDB launch targets.
  - Drive [**ninja-build/ninja**](https://github.com/ninja-build/ninja) (`Apache-2.0`) for fast incremental builds with parsed, clickable compiler/linker diagnostics.
  - Export `CMAKE_EXPORT_COMPILE_COMMANDS=ON` and automatically refresh `clangd` when configuration changes.
  - Support external CMake linting/formatting tools (e.g., `cmake-lint` / `gersemi`) and Tree-sitter CMake grammar checks.
- **Compiler caching & fast linking:**
  - [**mozilla/sccache**](https://github.com/mozilla/sccache) (`Apache-2.0`, preferred permissive default) and optional external [**ccache/ccache**](https://github.com/ccache/ccache) (`GPL-3.0+`, user-installed CLI only).
  - [**rui314/mold**](https://github.com/rui314/mold) (`MIT` since v2.0) on **Linux**; keep MSVC `link.exe` / `lld-link` on Windows.
- **Future `ProjectProvider` backends (Phase 4+):** [**Meson**](https://github.com/mesonbuild/meson) (`Apache-2.0`), [**Bazel**](https://github.com/bazelbuild/bazel) (`Apache-2.0`), and [**Buck2**](https://github.com/facebook/buck2) (`MIT`/`Apache-2.0`, especially promising for hermetic agent verification builds).

### 6. Debugging, Profiling & Runtime Inspection

- **Primary debugger:** [**`lldb-dap`**](https://github.com/llvm/llvm-project/tree/main/lldb) (`Apache-2.0 WITH LLVM-exception`) over stdio/JSON-RPC (Debug Adapter Protocol).
  - Decouples debugger crashes from the IDE and avoids linking `liblldb` across platforms.
  - Validate Windows debug-info matrix early (`clang-cl` / LLVM / MinGW DWARF vs. MSVC PDB).
- **Windows native diagnostics:** External [**WinDbg**](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/) integration for crash dumps (`.dmp`), Windows symbol servers, and kernel/native post-mortem diagnostics when LLDB falls short on Windows-specific dumps.
- **Real-time profiling:** [**wolfpld/tracy**](https://github.com/wolfpld/tracy) (`BSD-3-Clause`) integration — launch instrumented targets, capture CPU/GPU/allocation/lock timelines, and jump from Tracy zones straight to source lines in Ned.
  - [**Celtoys/Remotery**](https://github.com/Celtoys/Remotery) (`Apache-2.0`) kept as an optional lightweight alternative telemetry adapter.
- **Sanitizers & build profiling:** First-class presets for **ASan**, **UBSan**, **TSan**, and **MSan** (where supported) plus Clang `-ftime-trace` build-time profiling. Parse sanitizer stack traces into clickable IDE navigation events tied to the producing build preset.

### 7. Testing, Fuzzing & Benchmarking

A target-aware **Test & Quality Dashboard** backed by `ProjectProvider`:

- **Unit testing:** Automatic discovery and execution via CTest plus native adapters for:
  - [**GoogleTest**](https://github.com/google/googletest) (`BSD-3-Clause`)
  - [**Catch2**](https://github.com/catchorg/Catch2) (`BSL-1.0`)
  - [**doctest**](https://github.com/doctest/doctest) (`MIT`)
- **Microbenchmarking:** [**Google Benchmark**](https://github.com/google/benchmark) (`Apache-2.0`) runner with JSON result storage and historical regression comparison per commit / `jj` change.
- **Fuzzing:**
  - [**libFuzzer**](https://llvm.org/docs/LibFuzzer.html) (`Apache-2.0 WITH LLVM-exception`) built directly into Clang/LLVM fuzz target presets with crash-input replay in `lldb-dap`.
  - Optional external [**AFL++**](https://github.com/AFLplusplus/AFLplusplus) (`AGPL-3.0-or-later` / some `Apache-2.0` files) invoked solely as a user-installed CLI on Linux/WSL (never bundled or linked).
  - Adopt corpus layout and continuous-fuzzing directory conventions inspired by [**google/oss-fuzz**](https://github.com/google/oss-fuzz) (`Apache-2.0`).

### 8. Persistent Terminal & Process Orchestration

- **Core design:** Decouple process lifetime completely from UI panels using **ConPTY** on Windows and **PTY** on Linux/macOS. Closing a tab or output panel never terminates a running build, test suite, or agent.
- **Features:**
  - Profiles for **PowerShell**, **CMD**, **Git Bash**, and **WSL** (plus POSIX shells).
  - Multiple tabs/splits, structured exit codes, searchable persistent execution logs, and dedicated **build / test / agent** session channels.
- **Architectural references:** Study [**microsoft/terminal**](https://github.com/microsoft/terminal) (`MIT`) for ConPTY/input handling, [**wez/wezterm**](https://github.com/wez/wezterm) (`MIT`) for multiplexer/session design, and track [**fabperso/wimux**](https://github.com/fabperso/wimux) (`MIT`) for native Windows ConPTY session persistence patterns.

### 9. AI Agent & Local Inference Subsystem

Built as a **pluggable subsystem**, never a hardcoded chat sidebar:

- **Protocols (keep responsibilities distinct):**
  - **ACP** ([`agentclientprotocol/rust-sdk`](https://github.com/agentclientprotocol/rust-sdk), `Apache-2.0` / protocol spec) for **agent ↔ IDE** lifecycle, streaming edits, plans, and permissions. Users can attach any ACP-compatible agent.
  - **MCP** ([`modelcontextprotocol.io`](https://modelcontextprotocol.io/)) strictly for **tools & resources** (SCIP symbol graph, CMake target queries, `clangd` lookups, compiler diagnostics, docs, external services).
- **Safety & workspace isolation:** Every agent session spawns in its own **colocated `jj` / Git workspace** with a dedicated persistent terminal session, explicit human approval gates for shell/build commands, and `diffmantic` + `clang-tidy` review before promoting changes back to the user's workspace.
- **Provider abstraction & task-capability routing:**
  - Unified interface supporting **OpenAI-compatible**, **Anthropic-compatible**, **Gemini**, [**ollama/ollama**](https://github.com/ollama/ollama) (`MIT`, local API), and [**ggml-org/llama.cpp**](https://github.com/ggml-org/llama.cpp) (`MIT`, local server) from early on.
  - Optional future backend: [**huggingface/candle**](https://github.com/huggingface/candle) (`MIT`/`Apache-2.0`) only if an out-of-process Rust inference worker is desired.
  - Route tasks by capability profile rather than a single global model:
    - *Inline completion* → low-latency code-specialized local/cloud model
    - *Explain / commit messages* → small fast model
    - *Compiler error diagnosis / C++ Q&A* → C++-strong reasoning model
    - *Multi-file refactoring / test generation* → strong coding + tool-calling model
    - *Architecture analysis* → large-context reasoning model
- **Agent design references:** Study [**stippi/code-assistant**](https://github.com/stippi/code-assistant) (`MIT`, ACP + MCP + tool loop), [**rust-infra/tact**](https://github.com/rust-infra/tact) (`MIT`, sub-agents, compaction, hooks), and [**ZSeven-W/zode**](https://github.com/ZSeven-W/zode) (`MIT`, microkernel tool surface).

### 10. Documentation & Knowledge Systems

- **Offline context-sensitive docs panel:** Read **Dash-format docsets** natively (for C/C++ standard library like `std::jthread`, compiler support tables, and third-party libraries) **without** linking GPL Zeal. Select a symbol → show local docset entry + project usages from `clangd`/SCIP.
- **Project doc generators (external CLIs):**
  - [**doxygen/doxygen**](https://github.com/doxygen/doxygen) (`GPL-2.0`, external CLI only) for C/C++ API extraction.
  - [**sphinx-doc/sphinx**](https://github.com/sphinx-doc/sphinx) (`BSD-2-Clause`, external CLI) for narrative/manual docs.
- **Reference-only:** [**freeCodeCamp/devdocs**](https://github.com/freeCodeCamp/devdocs) (`MPL-2.0`) for aggregation/search indexing architecture; [**zealdocs/zeal**](https://github.com/zealdocs/zeal) (`GPL-3.0`) strictly as docset ecosystem inspiration (never linked/embedded).

---

## Phased Roadmap

Keeping all of the above coherent requires shipping a sharp C/C++ core before layering the studio, AI, and quality workbenches:

| Phase | Milestone | Key Deliverables |
| --- | --- | --- |
| **Phase 0** | **Repo Foundation & License Ledger** | CMake + vcpkg build skeleton for ZeroDeaths; pull `nealmick/ned` (`ned_embed`); generate `THIRD_PARTY_NOTICES.md`; verify Windows `clang-cl`/MSVC/LLVM + `lldb-dap` toolchain matrix. |
| **Phase 1** | **Usable C/C++ IDE Core** | `ProjectProvider` interface + CMake Presets/File API + Ninja + `compile_commands.json` sync; upgraded `clangd` LSP (completion, hover, inlay hints, diagnostics panel, code actions, `clang-format`, `clang-tidy`); basic `lldb-dap` debugging; persistent ConPTY/PTY session manager; atomic save + CoW rope crash-recovery WAL. |
| **Phase 2** | **Colocated `jj` + Git Studio & AST Review** | Colocated `jj` + `libgit2` workspace manager; parallel isolated workspaces + unified graph + undo log; side-by-side/inline ImGui diff viewer with 3-way merge; `diffmantic` JSON AST diff + `difftastic` toggle; pre-commit review queue. |
| **Phase 3** | **Code Intelligence, Profiling & Testing** | `ast-grep` structural search/rewrite (routed via atomic save); `SCIP` symbol index + Semantic Dependency Explorer; `Tracy` capture/source correlation; ASan/UBSan/TSan presets + clickable reports; Test & Quality Dashboard (CTest, GoogleTest, Catch2, doctest, Google Benchmark). |
| **Phase 4** | **AI Agents (ACP/MCP) & Local Inference** | ACP client + MCP server exposing SCIP/CMake/`clangd`/diagnostics; agent runs isolated in `jj` workspaces with command approval gates & `diffmantic` review; multi-provider model router (OpenAI-compat, Anthropic, Gemini, Ollama, `llama.cpp` server). |
| **Phase 5** | **Extensions, Extra Builds, Fuzzing & Docs** | Lua 5.4 plugin API; `WinDbg` dump/symbol bridge; Dash docset reader + Doxygen/Sphinx CLI triggers; `libFuzzer` presets + optional external `AFL++`; optional `Meson`/`Bazel`/`Buck2` `ProjectProvider`s, `sccache`/`mold`, and optional `semgrep` CLI. |

---

## Sifting Summary: What Was Excluded or Reference-Only

| Repository | Status | Reason |
| --- | --- | --- |
| `zee-editor/zee` | Reference only | Standalone Rust terminal editor; duplicates Ned's CoW rope + Tree-sitter. |
| `zortax/zgui-editor` | Reference only | Competing UI/editor engine (Rust `zgui`); borrow snapshot-cancellation & viewport ideas only. |
| `luce-editor/luce` | Reference only | Competing ImGui editor; study Lua 5.4 plugin host & layout. Verify license before reusing any code. |
| `gitbutlerapp/gitbutler` | **UX reference only (no code)** | **FSL-1.1-MIT** prohibits building competing products for 2 years. |
| `zealdocs/zeal` | **Excluded from linking** | **GPL-3.0**. Support Dash docset format directly instead. |
| `ssraavi/diffy` | Deferred / unverified | Could not confirm public repo URL or license during planning. |
| `DDAK/agentX` | Reference only (unverified) | Verify exact GitHub owner, license, and sandbox guarantees before relying on it. |
| `huggingface/candle` | Optional / deferred | Ollama & `llama.cpp` cover local inference cleanly without adding a Rust ML runtime. |
| `gitbutlerapp/grit` | Watchlist | Promising MIT Rust Git engine; wait for maturity vs. `libgit2` / `gitoxide`. |
| `fabperso/wimux` | Watchlist | Interesting Windows ConPTY mux; validate maturity before depending on it. |
| `Celtoys/Remotery` | Optional alternative | `Tracy` is the primary profiler; keep Remotery as an optional adapter only. |

---

## Upstream Attribution & License Compliance Matrix

> Final license texts and copyright notices must be verified against each pinned release/commit tag and copied into `THIRD_PARTY_NOTICES.md` when integrated.

### Permissive (Direct Dependency or Bundled Sidecar)

| Repository | License | Integration Mode |
| --- | --- | --- |
| [`nealmick/ned`](https://github.com/nealmick/ned) | MIT | Embedded C++20 core (`ned_embed`) |
| [`tree-sitter/tree-sitter`](https://github.com/tree-sitter/tree-sitter) | MIT | Embedded via Ned |
| [`llvm/llvm-project`](https://github.com/llvm/llvm-project) (`clangd`, Clang Tools, `lldb-dap`, `libFuzzer`) | Apache-2.0 WITH LLVM-exception | External / bundled toolchain binaries |
| [`ninja-build/ninja`](https://github.com/ninja-build/ninja) | Apache-2.0 | External / bundled build runner |
| [`jj-vcs/jj`](https://github.com/jj-vcs/jj) | Apache-2.0 | Out-of-process VCS sidecar (colocated with Git) |
| [`GitoxideLabs/gitoxide`](https://github.com/GitoxideLabs/gitoxide) | MIT / Apache-2.0 | Optional out-of-process Git sidecar |
| [`gitbutlerapp/grit`](https://github.com/gitbutlerapp/grit) | MIT | Watchlist (future alternative Git engine) |
| [`HarshK97/diffmantic`](https://github.com/HarshK97/diffmantic) | MIT | External CLI (JSON AST diff) |
| [`Wilfred/difftastic`](https://github.com/Wilfred/difftastic) | MIT | External CLI (syntax diff) |
| [`ast-grep/ast-grep`](https://github.com/ast-grep/ast-grep) | MIT | External CLI (structural search/rewrite) |
| [`sourcegraph/scip`](https://github.com/sourcegraph/scip) | Apache-2.0 | Protocol / index schema |
| [`agentclientprotocol/rust-sdk`](https://github.com/agentclientprotocol/rust-sdk) | Apache-2.0 | Protocol spec / agent ecosystem |
| [`ggml-org/llama.cpp`](https://github.com/ggml-org/llama.cpp) | MIT | Local inference server / optional lib |
| [`ollama/ollama`](https://github.com/ollama/ollama) | MIT | External local inference API |
| [`huggingface/candle`](https://github.com/huggingface/candle) | MIT / Apache-2.0 | Optional future Rust worker |
| [`wolfpld/tracy`](https://github.com/wolfpld/tracy) | BSD-3-Clause | Profiler integration / capture viewer |
| [`Celtoys/Remotery`](https://github.com/Celtoys/Remotery) | Apache-2.0 | Optional telemetry adapter |
| [`mozilla/sccache`](https://github.com/mozilla/sccache) | Apache-2.0 | External / bundled compiler cache |
| [`rui314/mold`](https://github.com/rui314/mold) | MIT (v2.0+) | External Linux linker |
| [`mesonbuild/meson`](https://github.com/mesonbuild/meson) | Apache-2.0 | Future `ProjectProvider` backend |
| [`bazelbuild/bazel`](https://github.com/bazelbuild/bazel) | Apache-2.0 | Future `ProjectProvider` backend |
| [`facebook/buck2`](https://github.com/facebook/buck2) | MIT / Apache-2.0 | Future `ProjectProvider` backend |
| [`google/googletest`](https://github.com/google/googletest) | BSD-3-Clause | Test runner adapter |
| [`catchorg/Catch2`](https://github.com/catchorg/Catch2) | BSL-1.0 | Test runner adapter |
| [`doctest/doctest`](https://github.com/doctest/doctest) | MIT | Test runner adapter |
| [`google/benchmark`](https://github.com/google/benchmark) | Apache-2.0 | Benchmark runner adapter |
| [`google/oss-fuzz`](https://github.com/google/oss-fuzz) | Apache-2.0 | Workflow / corpus convention reference |
| [`sphinx-doc/sphinx`](https://github.com/sphinx-doc/sphinx) | BSD-2-Clause | External doc generator CLI |
| [`microsoft/terminal`](https://github.com/microsoft/terminal) | MIT | Reference (ConPTY / input) |
| [`wez/wezterm`](https://github.com/wez/wezterm) | MIT | Reference (mux / sessions) |
| [`fabperso/wimux`](https://github.com/fabperso/wimux) | MIT | Watchlist / reference (Windows ConPTY mux) |
| [`stippi/code-assistant`](https://github.com/stippi/code-assistant) | MIT | Architecture reference / compatible ACP agent |
| [`rust-infra/tact`](https://github.com/rust-infra/tact) | MIT | Architecture reference (agent sessions) |
| [`ZSeven-W/zode`](https://github.com/ZSeven-W/zode) | MIT | Architecture reference (plugin tool surface) |
| [`zee-editor/zee`](https://github.com/zee-editor/zee) | Apache-2.0 | Reference (async Tree-sitter + rope) |
| [`zortax/zgui-editor`](https://github.com/zortax/zgui-editor) | Apache-2.0 | Reference (viewport rendering + snapshots) |

### Weak Copyleft / Linking Exception

| Repository | License | Rule |
| --- | --- | --- |
| [`libgit2/libgit2`](https://github.com/libgit2/libgit2) | GPL-2.0 with Linking Exception | Safe to link unmodified; any changes made to `libgit2` itself must remain GPL-2.0. |
| [`freeCodeCamp/devdocs`](https://github.com/freeCodeCamp/devdocs) | MPL-2.0 | Architecture reference only; file-level copyleft if modified files are redistributed. |
| [`semgrep/semgrep`](https://github.com/semgrep/semgrep) | LGPL-2.1 (CE engine) | Invoke strictly as an optional external CLI process. |

### Strong Copyleft — External User-Invoked CLI Only (Never Link or Embed)

| Repository | License | Rule |
| --- | --- | --- |
| [`doxygen/doxygen`](https://github.com/doxygen/doxygen) | GPL-2.0 | Shell out to user-installed / external `doxygen` CLI only. |
| [`ccache/ccache`](https://github.com/ccache/ccache) | GPL-3.0+ | Shell out only; prefer `sccache` (`Apache-2.0`) if bundling a cache. |
| [`AFLplusplus/AFLplusplus`](https://github.com/AFLplusplus/AFLplusplus) | AGPL-3.0-or-later (some Apache-2.0 files) | Shell out on Linux/WSL only; never link or redistribute inside the IDE binary. |
| [`zealdocs/zeal`](https://github.com/zealdocs/zeal) | GPL-3.0 | Do not link or copy code; implement Dash docset reading independently. |

### Fair Source / Restricted — Inspiration Only

| Repository | License | Rule |
| --- | --- | --- |
| [`gitbutlerapp/gitbutler`](https://github.com/gitbutlerapp/gitbutler) | FSL-1.1-MIT | UX/workflow inspiration only; do not incorporate source code while non-compete applies. |

### Unverified — Audit Before Any Code Reuse

- [`luce-editor/luce`](https://github.com/luce-editor/luce) — Confirm root `LICENSE` file before borrowing code or design assets.
- `ssraavi/diffy` — Confirm exact public repository URL, maintenance status, and license.
- `DDAK/agentX` — Confirm exact repository owner, license, and sandbox guarantees.
- **CMake** (`BSD-3-Clause`) & **WinDbg** (Microsoft proprietary terms) — Keep as external installed dependencies, not redistributed binaries unless terms are confirmed.

---

## Pre-Adoption Verification Checklist

Before pinning dependencies in Phase 0:

1. Verify `nealmick/ned` (`ned_embed`) builds cleanly on Windows x64 (`vcpkg` + CMake + Ninja) and inspect its exact `EditorApi` hooks for LSP, save lifecycle, and custom panels.
2. Confirm `jj` CLI behavior and output format (colocated mode, `jj workspace add`, undo/op log, conflict JSON/template output) on Windows.
3. Validate `lldb-dap` debugging compatibility with your target Windows compiler (`clang-cl` vs MSVC vs MinGW).
4. Pin exact commits/tags and generate `THIRD_PARTY_NOTICES.md` with full license texts for every included component.

---

## Next Steps

### Phase 0 Status (Complete)

- [x] Licensed **ZeroDeaths** under **Apache License 2.0** ([LICENSE](LICENSE), [NOTICE](NOTICE), [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).
- [x] Added [`nealmick/ned`](https://github.com/nealmick/ned) as a Git submodule at `third_party/ned` (pinned at `2d3e9b53`) with all 23 nested submodules (`imgui` docking branch, `tree-sitter` + 18 grammars, `libgit2`, `lsp-framework`, `nativefiledialog`, `ImGui-Terminal`).
- [x] Scaffolded [CMakeLists.txt](CMakeLists.txt), [CMakePresets.json](CMakePresets.json), [vcpkg.json](vcpkg.json), [scripts/build-win.ps1](scripts/build-win.ps1), [src/core/project_provider.hpp](src/core/project_provider.hpp), and [src/main.cpp](src/main.cpp).
- [x] Verified Windows x64 static build (`build/win-x64-debug/ZeroDeaths.exe`) using Visual Studio 2026 (v18.12.1), Ninja, and bundled `vcpkg`.
- [x] Defaulted `-DZD_ENABLE_TERMINAL=OFF` in [CMakeLists.txt](CMakeLists.txt) and [CMakePresets.json](CMakePresets.json) so ZeroDeaths ships under pure **Apache-2.0** without Ned's nested `ImGui-Terminal` (`1a6733b`, **BUSL-1.1** non-commercial until 2030-04-27). Replaced by our native ConPTY/PTY session manager in Phase 1.
- [ ] Install/configure optional external toolchains not yet on `PATH`: LLVM (`clang-cl`, `clangd`, `lldb-dap`) and Jujutsu (`jj`).

### Build & Run Quickstart (Windows x64)

```powershell
git submodule update --init --recursive --depth 1
.\scripts\build.ps1 -Run               # Build Debug and launch Zero Deaths
.\scripts\build.ps1 -Test -Run         # Build, run all 8 CTest suites, and launch
.\scripts\build.ps1 -Config release -Run
.\scripts\verify-live-tools.ps1        # Smoke-check all 13 external tool checks
.\scripts\verify-live-dap.ps1          # Live end-to-end lldb-dap session (CodeView/PDB)
```

### Daily-Driver Shortcuts & Features

| Shortcut | Action |
| --- | --- |
| `Ctrl+Shift+P` | Open Command Palette |
| ``Ctrl+` `` | Toggle Bottom Drawer / Terminal |
| `Ctrl+Shift+B` | Build (CMake + Ninja) |
| `F5` | Start Debugging (with breakpoints) or Continue when paused |
| `Ctrl+F5` | Run Selected Target (no debugger) |
| `Shift+F5` | Stop Debugging |
| `F9` | Toggle Breakpoint at Caret (or click the editor gutter) |
| `F10` / `F11` / `Shift+F11` | Step Over / Step Into / Step Out |

- **Gutter Breakpoints & Execution Arrow:** Crimson dots (enabled), hollow rings (disabled), click-to-toggle, and a gold execution pointer arrow with auto-jump on DAP `stopped` events (implemented via build-time enhanced `gutter_view.cpp`; `third_party/ned` stays unmodified).
- **Title Bar Target Picker:** Compact target dropdown beside quick Configure / Build / Run / Test / Debug icons with full Win32 frameless Min/Max/Close & Aero Snap.
- **Persistent Workspace State:** `.zerodeaths/state.json` stores layout/splitter sizes, active tabs, preset, target ID, breakpoints, watch expressions, AI preference, and `ModelRouter` config.
- **Windows `lldb-dap` Note:** LLVM's `liblldb.dll` delay-loads `python3.dll`. `DapClient::launchAdapter` automatically locates `%LOCALAPPDATA%\Python\pythoncore-*` (or `%ProgramFiles%\Python*`) and prepends it to the child adapter's `PATH` if `python3.dll` isn't already on `PATH`. Default Windows CodeView/PDB (`clang++ -g`) debugs cleanly with zero linker warnings.
- **Code Quality & Structural Rewrites:** `File -> Format Active File (clang-format)` (saves with WAL backup via `PreservationService`), `File -> Lint Active File (clang-tidy)` (merges findings into `Problems` tagged `[tidy]`), and `ast-grep` atomic rewrite preview/apply inside Search & Intel.
- **Release Packaging, CI, POSIX & Lua 5.4 Readiness (Not Published):**
  - **Local packaging:** `cmake/packaging.cmake` (CPack) and `.\scripts\package-release.ps1 -Config release` (creates local archives + SHA-256 checksums in `dist/`; never tags or uploads).
  - **CI & Manual Release Gate:** `.github/workflows/ci.yml` runs Windows x64 build + CTest on push/PR; `.github/workflows/release-package.yml` is strictly `workflow_dispatch` with `confirm_publish: false` by default.
  - **POSIX Backends:** `DapClient` and `DiffEngine` now include guarded `#else` POSIX `fork`/`execvp`/pipe implementations alongside the Windows backends.
  - **Lua 5.4 Plugin Host Seam:** `src/ext/lua_plugin_host.{hpp,cpp}` behind `-DZD_ENABLE_LUA=OFF` (discovers `*.lua` scripts cleanly when disabled; exposes `zd.log`, `zd.register_command`, and `zd.on` when enabled).
- **AI Companion Sidecar (`sidecar/zd-ai/`, Option 2):** Built directly on top of the official **`agent-client-protocol` (`5.10.0`, Apache-2.0)**, **`rmcp` (`3.17.0`, Apache-2.0, `chrono` excluded)**, and **`genai` (`0.2.0-rc.2`, MIT OR Apache-2.0)** Rust SDKs. Owns multi-turn session history, token-by-token streaming (`exec_chat_stream`), multi-provider routing (Gemini / Anthropic / OpenAI / local Ollama via `ZD_AI_MODEL` and provider API-key env vars), built-in ACP slash commands (`/status`, `/files`, `/read`, `/search`, `/help`), and a path-safe read-only MCP stdio server (`zd-ai --mcp-stdio [root]`). Verify with `.\scripts\verify-live-acp.ps1` and `.\scripts\verify-live-mcp.ps1`.

### Phase 1 Status (Complete)

- [x] Implemented `zerodeaths_core` (pure Apache-2.0, zero ImGui/OpenGL deps) + CTest suite (`tests/phase1_tests.cpp`, **35/35 checks passing**).
- [x] `CMakeProjectProvider` (`src/build/cmake_project_provider.{hpp,cpp}`) — `CMakePresets.json` parser with inheritance & macro expansion + sanitizer detection, CMake File API v1 query writer & reply loader (`codemodel-v2`, targets, artifacts, sources), `compile_commands.json` sync, and MSVC/Clang/GCC/linker diagnostic parser.
- [x] `PreservationService` (`src/preservation/preservation_service.{hpp,cpp}`) — transactional atomic saves (`write-temp -> fsync -> shadow backup -> atomic rename`), append-only WAL local history snapshots, restore, and pruning.
- [x] `SessionManager` (`src/process/session_manager.{hpp,cpp}`) — native Apache-2.0 persistent process/terminal session manager (Windows ConPTY + async redirected pipes, shell profile discovery, lifetime decoupled from UI panels).
- [x] `DapClient` (`src/debug/dap_client.{hpp,cpp}`) — `Content-Length` framed stdio DAP client targeting `lldb-dap`.
- [x] `clangd_bridge` (`src/lsp/clangd_bridge.{hpp,cpp}`) — toolchain discovery (`cmake`, `ninja`, `ctest`, `clangd`, `clang-format`, `clang-tidy`, `lldb-dap`, `jj`, `git`) and `.clangd` generation.
- [x] Dockable ImGui panels (`src/ui/ide_panels.{hpp,cpp}`) wired alongside Ned's `Workbench` in [src/main.cpp](src/main.cpp).

### Phase 2 Status (Complete)

- [x] `WorkspaceManager` (`src/vcs/workspace_manager.{hpp,cpp}`) — colocated `jj` + Git repo detection, `jj git init --colocate`, parallel isolated workspaces (`Primary` / `Feature` / `Bugfix` / `Agent`), operation-log undo timeline, and seamless `git` worktree/status/log fallback when `jj` is not installed.
- [x] `DiffEngine` (`src/diff/diff_engine.{hpp,cpp}`) — pure C++20 LCS line diff with contextual hunks, Git/`diff3` conflict parsing & atomic resolution (with WAL shadow backups via `PreservationService`), plus optional external `diffmantic` JSON AST diff and `difftastic` CLI runners.
- [x] `VcsStudioPanel` (`src/ui/vcs_studio_panel.{hpp,cpp}`) — Workspace Studio & Diff/Merge Viewer wired into `IdePanels` and [src/main.cpp](src/main.cpp).
- [x] CTest verification (`tests/phase2_tests.cpp`, **32/32 checks passing**, including live `git` repo/worktree create & remove; combined **67/67** checks passing across Phase 1 & Phase 2).

### Phase 3 Status (Complete)

- [x] `AstGrepClient` (`src/intel/ast_grep_client.{hpp,cpp}`) — optional `ast-grep` structural search & JSON/JSONL parsing with safe rewrites routed through `PreservationService::atomicSave`.
- [x] `ScipIndex` (`src/intel/scip_index.{hpp,cpp}`) — SCIP-compatible symbol, occurrence, and dependency graph store with `toSummaryJson()` ready for Phase 4 MCP tools.
- [x] `QualityTools` (`src/quality/quality_tools.{hpp,cpp}`) — ASan/UBSan/TSan/MSan report parser, GoogleTest JSON parser, Google Benchmark JSON regression detector, and `Tracy` capture command builder.
- [x] `QualityIntelPanel` (`src/ui/quality_intel_panel.{hpp,cpp}`) wired into `IdePanels` and [src/main.cpp](src/main.cpp).
- [x] CTest verification (`tests/phase3_tests.cpp`, **19/19 checks passing**; combined **86/86** checks passing across Phases 1–3).

### Phase 4 Status (Complete)

- [x] `ModelRouter` (`src/ai/model_router.{hpp,cpp}`) — OpenAI-compatible, Anthropic-compatible, Gemini, `Ollama`, and `llama.cpp` server providers with task-capability routing, `preferLocal` override, and JSON persistence.
- [x] `McpRouter` (`src/ai/mcp_router.{hpp,cpp}`) — JSON-RPC 2.0 MCP dispatcher registering 5 built-in read-only IDE tools backed by `ScipIndex`, `CMakeProjectProvider`, and `WorkspaceManager`.
- [x] `AcpSessionManager` (`src/ai/acp_session.{hpp,cpp}`) — newline-delimited JSON-RPC 2.0 ACP framing, isolated agent workspace bindings, and human approval gate queue.
- [x] `AiAgentPanel` (`src/ui/ai_agent_panel.{hpp,cpp}`) wired into `IdePanels` and [src/main.cpp](src/main.cpp).
- [x] CTest verification (`tests/phase4_tests.cpp`, **14/14 checks passing**; combined **100/100** checks passing across Phases 1–4).

### Phase 5 Status (Complete)

- [x] `PluginRegistry` (`src/ext/plugin_registry.{hpp,cpp}`) — command palette & lifecycle hook seam ready for future Lua 5.4 plugins.
- [x] Extra `ProjectProvider` backends (`src/build/extra_providers.{hpp,cpp}`) — `MesonProjectProvider`, `BazelProjectProvider`, and `Buck2ProjectProvider` + `detectProjectBuildSystems()`.
- [x] `ExtrasToolkit` (`src/extras/extras_toolkit.{hpp,cpp}`) — clean-room Dash offline docset reader (zero GPL Zeal), Doxygen/Sphinx/WinDbg/`libFuzzer`/`AFL++` external CLI builders, and `Semgrep` JSON output parser.
- [x] `ExtrasPanel` (`src/ui/extras_panel.{hpp,cpp}`) wired into `IdePanels` and [src/main.cpp](src/main.cpp).
- [x] CTest verification (`tests/phase5_tests.cpp`, **15/15 checks passing**; combined **115/115** checks passing across Phases 1–5).

All planned roadmap phases (**Phase 0 → Phase 5**) are implemented and verified locally under pure **Apache-2.0**. Install optional external tools (`clangd`, `clang-format`, `clang-tidy`, `lldb-dap`, `jj`, `diffmantic`, `difftastic`, `ast-grep`, `tracy-capture`, `semgrep`) as needed to activate their live CLI integrations.
