<div align="center">

<img src="resources/icons/zerodeaths.png" alt="Zero Deaths Logo" width="112" height="112" />

# Zero Deaths

**A native C++20 / Dear ImGui C/C++ Systems IDE — zero compromises, zero crashes.**

Built on **Ned**, **Tree-sitter**, **`clangd`**, **`lldb-dap`**, **CMake + Ninja**, **colocated Jujutsu (`jj`) + Git**, and **out-of-process Rust sidecars (`zd-ai` & `zd-resolve`)**.

<p>
  <a href="https://github.com/indoctrinatedrecluse/ZeroDeaths/releases/latest"><img src="https://img.shields.io/github/v/release/indoctrinatedrecluse/ZeroDeaths?style=for-the-badge&color=d43344&label=RELEASE" alt="Latest Release" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-Proprietary_©_2026-8e1c2a?style=for-the-badge" alt="License" /></a>
  <img src="https://img.shields.io/badge/Platform-Windows_x64-1b212d?style=for-the-badge&logo=windows&logoColor=eae4d7" alt="Windows x64" />
  <a href="https://github.com/indoctrinatedrecluse/ZeroDeaths/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/indoctrinatedrecluse/ZeroDeaths/ci.yml?style=for-the-badge&label=CI" alt="CI Status" /></a>
</p>

<p>
  <a href="https://github.com/nealmick/ned"><img src="https://img.shields.io/badge/Core-Ned-d43344?style=flat-square" alt="Ned" /></a>
  <a href="https://github.com/ocornut/imgui"><img src="https://img.shields.io/badge/UI-Dear_ImGui-1b212d?style=flat-square" alt="Dear ImGui" /></a>
  <a href="https://github.com/tree-sitter/tree-sitter"><img src="https://img.shields.io/badge/Parsing-Tree--sitter-2b8a3e?style=flat-square" alt="Tree-sitter" /></a>
  <a href="https://clangd.llvm.org/"><img src="https://img.shields.io/badge/LSP-clangd_%2F_LLVM-364fc7?style=flat-square" alt="clangd" /></a>
  <a href="https://lldb.llvm.org/"><img src="https://img.shields.io/badge/DAP-lldb--dap-5f3dc4?style=flat-square" alt="lldb-dap" /></a>
  <a href="https://github.com/ninja-build/ninja"><img src="https://img.shields.io/badge/Build-CMake_%2B_Ninja-0ca678?style=flat-square" alt="CMake + Ninja" /></a>
  <a href="https://github.com/jj-vcs/jj"><img src="https://img.shields.io/badge/VCS-Jujutsu_%2B_Git-e67700?style=flat-square" alt="jj + Git" /></a>
  <a href="https://github.com/agentclientprotocol/rust-sdk"><img src="https://img.shields.io/badge/Agent_Protocol-ACP_v1-c2255c?style=flat-square" alt="ACP" /></a>
  <a href="https://modelcontextprotocol.io/"><img src="https://img.shields.io/badge/Tools-MCP_(rmcp)-0b7285?style=flat-square" alt="MCP" /></a>
  <a href="https://github.com/prefix-dev/resolvo"><img src="https://img.shields.io/badge/Solver-resolvo_%2B_petgraph-862e9c?style=flat-square" alt="resolvo + petgraph" /></a>
  <a href="https://github.com/jeremychone/rust-genai"><img src="https://img.shields.io/badge/LLM-rust--genai-f08c00?style=flat-square" alt="genai" /></a>
</p>

[Getting Started](#getting-started) • [Architecture](#high-level-architecture) • [Tech Stack](#technology-stack--subsystems) • [Licensing & Attribution](#upstream-attribution--license-compliance-matrix) • [Roadmap](ROADMAP.md)

</div>

---

## Getting Started

### Build from Source (Windows x64)

```powershell
# 1. Clone with pinned Ned submodules
git clone --recursive https://github.com/indoctrinatedrecluse/ZeroDeaths.git
cd ZeroDeaths
git submodule update --init --recursive --depth 1

# 2. Build the companion Rust sidecars (optional but recommended for live AI & Resolve)
cargo build --release --manifest-path sidecar/zd-ai/Cargo.toml
cargo build --release --manifest-path sidecar/zd-resolve/Cargo.toml

# 3. Configure, build, test, and launch Zero Deaths
.\scripts\build.ps1 -Config release -Test -Run
```

> Cygwin / bash users can also run `./scripts/build.sh -test -run`.

### Optional External CLI Tools

Zero Deaths auto-detects these on `PATH` (via **Foundry's Toolchain Inventory**) and unlocks live integrations when installed:
- **LLVM / Clang:** `clangd`, `clang-format`, `clang-tidy`, `lldb-dap`, `clang++`
- **VCS & Diff:** `jj` (Jujutsu), `git`, `gh` (GitHub CLI — prompted silent install supported), `diffmantic`, `difftastic`
- **Intel & Profiling:** `ast-grep`, `tracy-capture`, `semgrep`
- **Local AI:** `ollama` or `llama.cpp` server (plus optional subscription CLIs: `agy`, `qoder`, `copilot`)

### One-Command Install (Windows)

Installs the **latest GitHub Release** automatically, verifies its **SHA-256 checksum** against `SHA256SUMS.txt`, preserves any existing install directory, encrypted license, and API key vault on updates, and creates clean shortcuts with no console window.

**PowerShell:**
```powershell
irm https://raw.githubusercontent.com/indoctrinatedrecluse/ZeroDeaths/master/scripts/install.ps1 | iex
```

**Command Prompt (`curl.exe`):**
```cmd
curl -fsSL https://raw.githubusercontent.com/indoctrinatedrecluse/ZeroDeaths/master/scripts/install.ps1 -o "%TEMP%\zd-install.ps1" && powershell -NoProfile -ExecutionPolicy Bypass -File "%TEMP%\zd-install.ps1"
```

**Portable / Custom Options:**
```powershell
# Portable ZIP extracted to a folder (no registry uninstall entry)
curl -fsSL https://raw.githubusercontent.com/indoctrinatedrecluse/ZeroDeaths/master/scripts/install.ps1 -o "$env:TEMP\zd-install.ps1"
powershell -NoProfile -ExecutionPolicy Bypass -File "$env:TEMP\zd-install.ps1" -Portable -InstallDir "C:\Tools\ZeroDeaths"

# Or grab install.ps1 directly from the latest release assets
irm https://github.com/indoctrinatedrecluse/ZeroDeaths/releases/latest/download/install.ps1 | iex
```

---

## Core Highlights & Philosophy

1. **One Editor Engine:** Embeds [**Ned**](https://github.com/nealmick/ned) (`ned_embed`) as the sole text/buffer/rendering engine. Upstream `third_party/ned` stays completely unmodified on disk; branding, editor gutter breakpoints, and tab-close safety hooks are injected at build time via `cmake/brand_ned.cmake`.
2. **C++20 Host + Out-of-Process Sidecars:** Rust and CLI engines (**`zd-ai`**, **`zd-resolve`**, Jujutsu, `diffmantic`, `difftastic`, `ast-grep`, `clangd`, `lldb-dap`) run asynchronously over standard protocols (**LSP, DAP, ACP, MCP, JSON/CLI**) — isolating crashes, avoiding C++↔Rust FFI fragility, and cleanly separating third-party licenses.
3. **Never Block the ImGui Frame:** Parsing, LSP/DAP/ACP I/O, VCS queries, builds, diffs, scanning, and update checks run on background workers pushing results to the UI thread via bounded queues.
4. **Pulse + Foundry + Resolve Architecture:**
   - **Pulse (`EventHub`):** IDE-wide structured event bus with deduplication, causal root-cause grouping, dismiss/clear controls, persistent JSONL history, and click-to-redirect routing.
   - **Foundry (`ExtensionManager` + `ToolchainInventory`):** Capability-based compiler/SDK/runtime inventory, manifest-driven extension catalog, and optional **Extism** WASM / **Lua 5.4** plugin seams.
   - **Resolve (`sidecar/zd-resolve/`):** Rust conflict-analysis engine combining **`petgraph`** (Tarjan SCC cycles & DAG ordering) with **`resolvo`** (CDCL SAT solver) and bounded `OperationCoordinator` resource leases.
5. **Licensing, Vault & Auto-Updates:**
   - **Licensor** client with SHA-256 HWID locking, DPAPI-encrypted Registry persistence (surviving uninstalls/reinstalls/updates), persistent trial fallback, and stylized tier badges (**Trial → USER → DEV → ADMIN**). Core IDE, terminal/TUI, **all language support & snippets**, docs, keybinds, Foundry/Resolve, and Pulse are always unlocked in Trial.
   - **DPAPI Secrets Vault** for AI API keys & custom endpoint overrides, plus a **theme-consistent GitHub Releases Auto-Updater** and **standalone self-extracting Windows installer**.
6. **Daily-Driver Craft:**
   - Frameless obsidian/crimson/bone shell with unified fuzzy **Command Palette** (`Ctrl+Shift+P`), **context-aware right-click menus** (Editor + Explorer) with format-gated single-file run/debug, **side-by-side live Markdown & Redmine Textile preview** with optional synced scrolling, **Split/Inline Editor Diff Canvas**, **workspace auto-restore** + **unsaved-changes safety prompts** on exit and tab close.

---

## High-Level Architecture

```mermaid
flowchart TB
    UI["Zero Deaths Host Shell (C++20 + Dear ImGui)"]
    NED["Ned Core via ned_embed (CoW Rope + Tree-sitter + EditorApi)"]
    PULSE["Pulse EventHub (Diagnostics, Incidents, Journal, Redirects)"]
    FOUNDRY["Foundry (Extensions, Toolchain Inventory, Language Pack)"]
    PRES["Preservation & Diff (Atomic Save, WAL, Split/Inline Canvas)"]
    LIC["Licensing & Auto-Updater (Licensor + DPAPI + GitHub Releases)"]

    UI --> NED
    UI --> PULSE
    UI --> FOUNDRY
    UI --> LIC
    NED --> PRES

    subgraph OUT["Out-of-Process Async Services & Sidecars"]
        RES["zd-resolve Sidecar (Rust: petgraph + resolvo)"]
        AI["zd-ai Sidecar (Rust: ACP v1 + rmcp MCP + genai)"]
        LSP["LSP: clangd (+ clang-tidy / clang-format)"]
        INTEL["Intel: ast-grep + SCIP Index + optional semgrep CLI"]
        DAP["DAP: lldb-dap (+ WinDbg dump/symbol bridge)"]
        VCS["Git Studio: jj (colocated Git) + libgit2 + gh Actions/PRs/Issues"]
        DIFF["AST Diff: diffmantic (JSON) + difftastic"]
        BUILD["ProjectProvider: CMake (Presets + File API) + Ninja + Meson/Bazel/Buck2"]
        TERM["Persistent ConPTY / VT TUI Session Manager"]
        DOCS["Docs: Live MD/Textile Preview + Dash Docsets + Doxygen/Sphinx"]
    end

    FOUNDRY --> RES
    RES --> PULSE
    NED --> LSP
    NED --> INTEL
    UI --> DAP
    UI --> VCS
    PRES --> DIFF
    UI --> BUILD
    UI --> TERM
    UI --> AI
    UI --> DOCS

    BUILD -- "compile_commands.json" --> LSP
    BUILD -- "targets & flags" --> DAP
    VCS -- "isolated workspace" --> AI
    INTEL -- "symbol context" --> AI
    VCS -- "diffs & undo log" --> PRES
```

---

## Technology Stack & Subsystems

### 1. Editor Core, Rendering & Previews
[![Ned](https://img.shields.io/badge/nealmick%2Fned-MIT-d43344?style=flat-square)](https://github.com/nealmick/ned)
[![Dear ImGui](https://img.shields.io/badge/ocornut%2Fimgui-MIT-1b212d?style=flat-square)](https://github.com/ocornut/imgui)
[![Tree-sitter](https://img.shields.io/badge/tree--sitter-MIT-2b8a3e?style=flat-square)](https://github.com/tree-sitter/tree-sitter)
- Embeds [**`nealmick/ned`**](https://github.com/nealmick/ned) (`ned_embed`) for CoW rope storage, Tree-sitter syntax highlighting, multi-cursor editing, and `libgit2` gutters.
- [**`tree-sitter/tree-sitter`**](https://github.com/tree-sitter/tree-sitter) handles fast fault-tolerant local syntax; **`clangd`** handles semantic truth.
- Built-in side-by-side **Live Markdown & Redmine Textile Preview** powered by Ned's live unsaved buffer (`EditorApi::text()`).

### 2. Preservation, Diff Canvas & Review Layer
[![diffmantic](https://img.shields.io/badge/HarshK97%2Fdiffmantic-MIT-862e9c?style=flat-square)](https://github.com/HarshK97/diffmantic)
[![difftastic](https://img.shields.io/badge/Wilfred%2Fdifftastic-MIT-0b7285?style=flat-square)](https://github.com/Wilfred/difftastic)
- `PreservationService`: atomic saves (`write-temp -> fsync -> shadow backup -> atomic rename`) and WAL snapshots.
- Full-canvas **Split & Inline Diff Viewer** with intra-line word highlights, hunk navigation, multi-file rail, and AI Run Summary **`Review`**.
- Interactive 3-way conflict resolution plus AST/syntax diff modes via [**`diffmantic`**](https://github.com/HarshK97/diffmantic) and [**`difftastic`**](https://github.com/Wilfred/difftastic).

### 3. Git & Workspace Studio (Colocated Jujutsu + Git)
[![Jujutsu](https://img.shields.io/badge/jj--vcs%2Fjj-Apache--2.0-e67700?style=flat-square)](https://github.com/jj-vcs/jj)
[![libgit2](https://img.shields.io/badge/libgit2-GPL--2.0_LE-495057?style=flat-square)](https://github.com/libgit2/libgit2)
[![gitoxide](https://img.shields.io/badge/gitoxide-MIT_%2F_Apache--2.0-f08c00?style=flat-square)](https://github.com/GitoxideLabs/gitoxide)
- Colocated [**`jj`**](https://github.com/jj-vcs/jj) + Git workspaces (`Primary`, `Feature`, `Bugfix`, `Agent`), DAG commit graph, branches/stashes, undo log, **GitHub Actions workflow runs visualizer**, **PR Studio**, **Issues Tracker**, and **Repo Churn Heatmap**.

### 4. C/C++ Intelligence, Semantic Search & Polyglot Languages
[![LLVM / clangd](https://img.shields.io/badge/LLVM_%2F_clangd-Apache--2.0_LLVM-364fc7?style=flat-square)](https://github.com/llvm/llvm-project/tree/main/clang-tools-extra/clangd)
[![ast-grep](https://img.shields.io/badge/ast--grep-MIT-2b8a3e?style=flat-square)](https://github.com/ast-grep/ast-grep)
[![SCIP](https://img.shields.io/badge/sourcegraph%2Fscip-Apache--2.0-1864ab?style=flat-square)](https://github.com/sourcegraph/scip)
[![Semgrep](https://img.shields.io/badge/semgrep-LGPL--2.1_CLI-5c940d?style=flat-square)](https://github.com/semgrep/semgrep)
- Full [**`clangd`**](https://clangd.llvm.org/) + `clang-format` + `clang-tidy` workflow synced from `compile_commands.json`.
- [**`ast-grep`**](https://github.com/ast-grep/ast-grep) structural search & atomic rewrite, [**`SCIP`**](https://github.com/sourcegraph/scip) symbol indexing, header/include cycle analyzer, binary bloat/PE/ELF inspector, and a free **Polyglot Language Pack** with compiler/runtime/LSP probing.

### 5. Build Engineering & Project Model
[![Ninja](https://img.shields.io/badge/ninja-Apache--2.0-0ca678?style=flat-square)](https://github.com/ninja-build/ninja)
[![Meson](https://img.shields.io/badge/meson-Apache--2.0-1971c2?style=flat-square)](https://github.com/mesonbuild/meson)
[![Bazel](https://img.shields.io/badge/bazel-Apache--2.0-2f9e44?style=flat-square)](https://github.com/bazelbuild/bazel)
[![Buck2](https://img.shields.io/badge/buck2-MIT_%2F_Apache--2.0-343a40?style=flat-square)](https://github.com/facebook/buck2)
[![sccache](https://img.shields.io/badge/sccache-Apache--2.0-e67700?style=flat-square)](https://github.com/mozilla/sccache)
[![mold](https://img.shields.io/badge/mold-MIT-495057?style=flat-square)](https://github.com/rui314/mold)
- Unified `ProjectProvider` abstraction led by **CMake (`CMakePresets.json` + File API v1) + Ninja**, alongside **Meson**, **Bazel**, and **Buck2** providers, compiler caching (**`sccache`** / **`ccache`**), and **CMake Target Graph** inspection.

### 6. Debugging, Profiling & Runtime Inspection
[![lldb-dap](https://img.shields.io/badge/lldb--dap-Apache--2.0_LLVM-5f3dc4?style=flat-square)](https://github.com/llvm/llvm-project/tree/main/lldb)
[![Tracy](https://img.shields.io/badge/wolfpld%2Ftracy-BSD--3--Clause-d6336c?style=flat-square)](https://github.com/wolfpld/tracy)
[![Remotery](https://img.shields.io/badge/Remotery-Apache--2.0-495057?style=flat-square)](https://github.com/Celtoys/Remotery)
[![WinDbg](https://img.shields.io/badge/WinDbg-Windows_Bridge-1b212d?style=flat-square)](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/)
- Native stdio **`lldb-dap`** client with gutter breakpoints (enabled, disabled, conditional), call stacks, threads, variables/watch, debug console REPL, crash dump analysis, and [**`Tracy`**](https://github.com/wolfpld/tracy) capture integration.

### 7. Testing, Fuzzing & Benchmarking
[![GoogleTest](https://img.shields.io/badge/GoogleTest-BSD--3--Clause-1864ab?style=flat-square)](https://github.com/google/googletest)
[![Catch2](https://img.shields.io/badge/Catch2-BSL--1.0-0b7285?style=flat-square)](https://github.com/catchorg/Catch2)
[![doctest](https://img.shields.io/badge/doctest-MIT-2b8a3e?style=flat-square)](https://github.com/doctest/doctest)
[![Google Benchmark](https://img.shields.io/badge/Benchmark-Apache--2.0-364fc7?style=flat-square)](https://github.com/google/benchmark)
[![libFuzzer](https://img.shields.io/badge/libFuzzer-Apache--2.0_LLVM-862e9c?style=flat-square)](https://llvm.org/docs/LibFuzzer.html)
[![AFL++](https://img.shields.io/badge/AFL%2B%2B-AGPL--3.0_CLI-c92a2a?style=flat-square)](https://github.com/AFLplusplus/AFLplusplus)
- Integrated CTest explorer, GoogleTest/Catch2/doctest adapters, ASan/UBSan/TSan/MSan report parser, Google Benchmark regression tracking, and `libFuzzer`/`AFL++` workflows.

### 8. Persistent Terminal, AI Sidecar & Conflict Resolution
[![ACP SDK](https://img.shields.io/badge/agent--client--protocol-Apache--2.0-c2255c?style=flat-square)](https://github.com/agentclientprotocol/rust-sdk)
[![rmcp](https://img.shields.io/badge/rmcp_(MCP)-Apache--2.0-0b7285?style=flat-square)](https://github.com/modelcontextprotocol/rust-sdk)
[![genai](https://img.shields.io/badge/rust--genai-MIT_%2F_Apache--2.0-f08c00?style=flat-square)](https://github.com/jeremychone/rust-genai)
[![Ollama](https://img.shields.io/badge/Ollama-MIT-343a40?style=flat-square)](https://github.com/ollama/ollama)
[![llama.cpp](https://img.shields.io/badge/llama.cpp-MIT-495057?style=flat-square)](https://github.com/ggml-org/llama.cpp)
[![petgraph](https://img.shields.io/badge/petgraph-MIT_%2F_Apache--2.0-5f3dc4?style=flat-square)](https://github.com/petgraph/petgraph)
[![resolvo](https://img.shields.io/badge/resolvo-BSD--3--Clause-862e9c?style=flat-square)](https://github.com/prefix-dev/resolvo)
[![Extism](https://img.shields.io/badge/Extism-BSD--3--Clause_(opt)-0ca678?style=flat-square)](https://github.com/extism/extism)
[![OpenTelemetry](https://img.shields.io/badge/tracing_%2B_OTel-Apache--2.0-1971c2?style=flat-square)](https://github.com/open-telemetry/opentelemetry-rust)
- **ConPTY / VT/xterm Terminal:** persistent channels decoupled from UI tabs, alternate-screen TUI mode, ANSI 256/24-bit color, and shell profiles (PowerShell, CMD, Git Bash, WSL).
- **Bubbly Left-Pane AI Chat Suite:** `zd-ai` (ACP v1 + `rmcp` + `genai`), pinned reasoning bubbles, minimized tool/command/write cards, run summary + **`Review`** diff button, auto-save on AI writes, lenient tool-loop safeguard ceiling, DPAPI API Key Vault with live model discovery, workspace-scoped chat history, and optional subscription CLI wrappers (`agy`, `qoder`, `copilot`).
- **Conflict Resolution Engine:** `zd-resolve` combines **`petgraph`** cycle detection/DAG sorting with **`resolvo`** SAT solving and visual conflict graph rendering.

### 9. Documentation & Knowledge Systems
[![Doxygen](https://img.shields.io/badge/doxygen-GPL--2.0_CLI-495057?style=flat-square)](https://github.com/doxygen/doxygen)
[![Sphinx](https://img.shields.io/badge/sphinx-BSD--2--Clause-1864ab?style=flat-square)](https://github.com/sphinx-doc/sphinx)
- Built-in **Searchable Docs Browser** (`F1`), **Side-by-Side Live Markdown & Redmine Textile Preview**, clean-room **Dash docset** reader, and external **Doxygen** / **Sphinx** CLI integrations.

### 10. Logging, Notifications & Diagnostics
[![spdlog](https://img.shields.io/badge/gabime%2Fspdlog-MIT-1b212d?style=flat-square)](https://github.com/gabime/spdlog)
[![{fmt}](https://img.shields.io/badge/fmtlib%2Ffmt-MIT-2b8a3e?style=flat-square)](https://github.com/fmtlib/fmt)
- **spdlog**-backed per-session JSONL logging (`src/logging/logger.{hpp,cpp}`) truncates on IDE startup, flushes every structured record, and never lets a logging failure interrupt editing.
- **Pulse EventHub** routes every structured IDE/extension event to that log, while **Warning/Error/Critical** and missing-resource diagnostics are forwarded to the notification centre with `source`, `code`, `resourceFile`/`resourceLine`, and `actions` so clicking a notification jumps straight to the affected editor line or tool panel. Success/Info notes remain log-only.
- Built-in **Structured Log & JSONL Stream Viewer** opens the active session log from the notification toolbar, and diagnostics bundles include the latest session log excerpt with secrets redacted.

---

## Upstream Attribution & License Compliance Matrix

**Zero Deaths** itself is proprietary software — **All Rights Reserved © 2026 Abhishek Mitra (`indoctrinatedrecluse`)**. Written permission (`abmitra1999@gmail.com`) is required to modify, redistribute, or sell Zero Deaths. See [LICENSE](LICENSE), [NOTICE](NOTICE), [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), and [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) for complete terms and upstream acknowledgements.

### Permissive (Direct Dependency or Bundled Sidecar)

| Repository | License | Integration Mode |
| --- | --- | --- |
| [`nealmick/ned`](https://github.com/nealmick/ned) | MIT | Embedded C++20 core (`ned_embed`) |
| [`tree-sitter/tree-sitter`](https://github.com/tree-sitter/tree-sitter) | MIT | Embedded via Ned |
| [`ocornut/imgui`](https://github.com/ocornut/imgui) | MIT | Embedded via Ned (docking branch) |
| [`agentclientprotocol/rust-sdk`](https://github.com/agentclientprotocol/rust-sdk) | Apache-2.0 | Embedded in `zd-ai` sidecar |
| [`modelcontextprotocol/rust-sdk`](https://github.com/modelcontextprotocol/rust-sdk) | Apache-2.0 | Embedded in `zd-ai` sidecar |
| [`jeremychone/rust-genai`](https://github.com/jeremychone/rust-genai) | MIT / Apache-2.0 | Embedded in `zd-ai` sidecar |
| [`petgraph/petgraph`](https://github.com/petgraph/petgraph) | MIT / Apache-2.0 | Embedded in `zd-resolve` sidecar |
| [`prefix-dev/resolvo`](https://github.com/prefix-dev/resolvo) | BSD-3-Clause | Embedded in `zd-resolve` sidecar |
| [`tokio-rs/tracing`](https://github.com/tokio-rs/tracing) & [`opentelemetry-rust`](https://github.com/open-telemetry/opentelemetry-rust) | MIT / Apache-2.0 | Sidecar instrumentation |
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
| [`extism/extism`](https://github.com/extism/extism) | BSD-3-Clause | Optional WASM plugin host seam |
| [`gabime/spdlog`](https://github.com/gabime/spdlog) | MIT | Per-session structured logging backend |
| [`fmtlib/fmt`](https://github.com/fmtlib/fmt) | MIT | Formatting dependency of spdlog |

### Weak Copyleft / External CLI / Reference-Only

| Repository | License | Rule |
| --- | --- | --- |
| [`libgit2/libgit2`](https://github.com/libgit2/libgit2) | GPL-2.0 with Linking Exception | Safe to link unmodified; modifications remain GPL-2.0. |
| [`semgrep/semgrep`](https://github.com/semgrep/semgrep) | LGPL-2.1 (CE) | Optional external CLI only. |
| [`doxygen/doxygen`](https://github.com/doxygen/doxygen) | GPL-2.0 | External CLI only. |
| [`ccache/ccache`](https://github.com/ccache/ccache) | GPL-3.0+ | External CLI only; prefer `sccache`. |
| [`AFLplusplus/AFLplusplus`](https://github.com/AFLplusplus/AFLplusplus) | AGPL-3.0-or-later | External Linux/WSL CLI only. |
| [`zealdocs/zeal`](https://github.com/zealdocs/zeal) | GPL-3.0 | Never linked or copied; Dash docsets read cleanly. |
| [`gitbutlerapp/gitbutler`](https://github.com/gitbutlerapp/gitbutler) | FSL-1.1-MIT | UX/workflow inspiration only; no code reuse. |
| `ImGui-Terminal` (nested in Ned) | BUSL-1.1 | **Disabled (`ZD_ENABLE_TERMINAL=OFF`)**; replaced by native ConPTY/PTY `SessionManager`. |

---

## Repository Layout

```text
ZeroDeaths/
├── src/
│   ├── ai/             # ModelRouter, AiHttpClient, McpRouter, AcpSessionManager, SecretVault, ChatHistoryStore
│   ├── build/          # ProjectProvider backends (CMake+Ninja, Meson, Bazel, Buck2)
│   ├── core/           # IdeWorkspaceState (.zerodeaths/state.json) & GlobalSessionState
│   ├── cpp/            # C/C++ header/source switcher, outline, class generator, single-file runner
│   ├── debug/          # DAP stdio client (lldb-dap)
│   ├── diff/           # LCS diff, Split/Inline Canvas engine, 3-way merge, diffmantic/difftastic
│   ├── docs/           # Markdown & Redmine Textile live preview parser
│   ├── events/         # Pulse EventHub (causal grouping, dismiss/clear, JSONL journal)
│   ├── logging/        # spdlog-backed per-session JSONL logging & bootstrap logger
│   ├── ext/            # PluginRegistry & optional Lua 5.4 host seam
│   ├── extensions/     # Foundry ExtensionManager & built-in IDE studio/utility extensions
│   ├── extras/         # Dash docset reader, Doxygen/Sphinx/WinDbg/fuzz/Semgrep helpers
│   ├── intel/          # ast-grep client & SCIP symbol graph model
│   ├── licensing/      # Licensor client, CNG SHA-256 HWID, DPAPI Registry store, tier gating
│   ├── lsp/            # Toolchain discovery, .clangd sync, clang-format/clang-tidy helpers
│   ├── preservation/   # Atomic saves & append-only WAL snapshot history
│   ├── process/        # Persistent ConPTY/pipe SessionManager, ANSI & VT/xterm TUI screen
│   ├── quality/        # Sanitizer, CTest, GTest, GBench, and Tracy helpers
│   ├── resolver/       # OperationCoordinator bounded resource leases
│   ├── search/         # Workspace regex/multiline search & atomic replace
│   ├── toolchains/     # Capability-based compiler/SDK/runtime inventory
│   ├── ui/             # Frameless skull-and-bones IdeShell, icons, theme, diff canvas & live preview
│   ├── updater/        # GitHub Releases auto-updater with live download progress
│   ├── vcs/            # Colocated Jujutsu (jj) + Git workspace manager
│   └── main.cpp        # Host entrypoint, Ned embedding, restore & exit safety hooks
├── extensions/         # Built-in extension manifests (manifest.json)
├── plugins/            # Sample Lua 5.4 & WebAssembly plugins
├── sidecar/
│   ├── zd-ai/          # Rust AI sidecar (agent-client-protocol, rmcp, genai)
│   └── zd-resolve/     # Rust conflict resolution sidecar (petgraph, resolvo)
├── installer/          # Standalone self-extracting Win32 GUI installer (ZDSETUP1)
├── cmake/              # Zero-patch Ned branding & flat-layout packaging rules
├── resources/          # Zero Deaths skull icon set & Windows VERSIONINFO template
├── scripts/            # build.ps1, build.sh, pack-installer.ps1, install.ps1 & verification scripts
├── tests/              # CTest unit suites
├── third_party/ned/    # Pinned upstream Ned submodule (kept unmodified)
├── .github/workflows/  # CI build/test & tag-push release packaging workflows
├── README.md           # Evergreen overview, Getting Started, stack & architecture
├── ROADMAP.md          # Phase status, version pins, shortcuts & upcoming work
└── CHANGELOG.md        # Release changelog
```

---

<div align="center">

Authored by **Abhishek Mitra** ([`@indoctrinatedrecluse`](https://github.com/indoctrinatedrecluse)) • [Portfolio](https://portfolio-flutter-78bcf.web.app/) • `abmitra1999@gmail.com`

See [ROADMAP.md](ROADMAP.md) for milestone status, verification commands, shortcuts, and upcoming features.

</div>
