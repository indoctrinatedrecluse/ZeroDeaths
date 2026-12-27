# ZeroDeaths Roadmap & Status

This file tracks milestone progress, pinned component versions, verification details, platform notes, and upcoming work. For the high-level project overview, stack, and architecture, see [README.md](README.md).

---

## Phased Roadmap

| Phase | Milestone | Status | Key Deliverables |
| --- | --- | --- | --- |
| **Phase 0** | **Repo Foundation & License Ledger** | Complete | CMake + vcpkg build skeleton; `nealmick/ned` (`ned_embed`) submodule; proprietary `LICENSE` + `NOTICE`, `THIRD_PARTY_NOTICES.md`, `THIRD_PARTY_LICENSES.md`. |
| **Phase 1** | **Usable C/C++ IDE Core** | Complete | `ProjectProvider` + CMake Presets/File API + Ninja + `compile_commands.json` sync; `clangd` bridge; `lldb-dap` DAP client; persistent ConPTY/pipe session manager; atomic save + WAL preservation. |
| **Phase 2** | **Colocated `jj` + Git Studio & AST Review** | Complete | Colocated `jj` + Git workspace manager; parallel isolated workspaces + undo log; LCS diff & 3-way merge conflict resolution; `diffmantic` JSON AST diff + `difftastic` CLI runners. |
| **Phase 3** | **Code Intelligence, Profiling & Testing** | Complete | `ast-grep` structural search/rewrite (atomic save); `SCIP` symbol index; `Tracy` capture args; ASan/UBSan/TSan/MSan report parser; GoogleTest / Google Benchmark JSON parsers. |
| **Phase 4** | **AI Agents (ACP/MCP) & Local Inference** | Complete | `ModelRouter`, `McpRouter`, `AcpSessionManager`, and the companion Rust `zd-ai` sidecar built on official `agent-client-protocol`, `rmcp`, and `genai` SDKs. |
| **Phase 5** | **Extensions, Extra Builds, Fuzzing & Docs** | Complete | `PluginRegistry` + optional Lua 5.4 host seam; `Meson`/`Bazel`/`Buck2` `ProjectProvider`s; clean-room Dash docset reader; Doxygen/Sphinx/WinDbg/`libFuzzer`/`AFL++`/`Semgrep` integration. |
| **v0.1.0** | **Licensing, Polyglot Pack, Updater & Installer** | Complete | Licensor API client + DPAPI Registry persistence + 60-day trial + tier badges; 26-language pack; GitHub Releases auto-updater; native Win32 GUI setup installer; tag-push release workflow; proprietary LICENSE & third-party ledger. |

---

## Completed Milestones & Details

### Phase 0 — Foundation & License Ledger
- Licensed **ZeroDeaths** as proprietary software — **All Rights Reserved** ([LICENSE](LICENSE), [NOTICE](NOTICE), [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)).
- Added [`nealmick/ned`](https://github.com/nealmick/ned) at `third_party/ned` (pinned at `2d3e9b53`) with all 23 nested submodules.
- Defaulted `-DZD_ENABLE_TERMINAL=OFF` in [CMakeLists.txt](CMakeLists.txt) and [CMakePresets.json](CMakePresets.json) to exclude Ned's nested `ImGui-Terminal` (`1a6733b`, BUSL-1.1 non-commercial until 2030-04-27) from proprietary/commercial distributions.
- Verified Windows x64 static build with Visual Studio 2026 (v18.12.1), Ninja, and bundled `vcpkg`.

### Phase 1 — IDE Core
- `zerodeaths_core` static library (zero ImGui/OpenGL dependencies) with CTest suite (`tests/phase1_tests.cpp`, **35/35 checks passing**).
- `CMakeProjectProvider` (`src/build/cmake_project_provider.{hpp,cpp}`): `CMakePresets.json` inheritance/macro expansion + sanitizer detection, CMake File API v1 query/reply (`codemodel-v2`), `compile_commands.json` sync, and MSVC/Clang/GCC/linker diagnostic parsing.
- `PreservationService` (`src/preservation/preservation_service.{hpp,cpp}`): transactional atomic saves (`write-temp -> fsync -> shadow backup -> atomic rename`), WAL snapshots, restore, and pruning.
- `SessionManager` (`src/process/session_manager.{hpp,cpp}`): native ConPTY + async redirected pipes, shell profile discovery, lifetime decoupled from UI.
- `DapClient` (`src/debug/dap_client.{hpp,cpp}`): `Content-Length` framed stdio DAP client (`initialize`, `launch`, `setBreakpoints`, `configurationDone`, `continue`, `pause`, `stepOver`, `stepInto`, `stepOut`, `threads`, `stackTrace`, `scopes`, `variables`, `evaluate`, `disconnect`).
- `clangd_bridge` (`src/lsp/clangd_bridge.{hpp,cpp}`): toolchain discovery (14 tools), `.clangd` generation, and `clang-format` / `clang-tidy` arg builders + diagnostic parser.

### Phase 2 — VCS Studio & Diff/Merge
- `WorkspaceManager` (`src/vcs/workspace_manager.{hpp,cpp}`): colocated `jj` + Git detection, `jj git init --colocate`, parallel isolated workspaces (`Primary` / `Feature` / `Bugfix` / `Agent`), `commitOrDescribe()`, `newChange()`, `discardFile()`, operation-log undo, and Git worktree fallback.
- `DiffEngine` (`src/diff/diff_engine.{hpp,cpp}`): LCS line diff, Git/`diff3` conflict parsing & atomic resolution via `PreservationService`, `diffmantic` v0.20.0 `-f json` (`actions` schema) AST diff + summary tallying, and `difftastic` CLI runner.
- Verified via `tests/phase2_tests.cpp` (**32/32 checks passing**, including live Git repo/worktree create & remove).

### Phase 3 — Code Intelligence, Profiling & Testing
- `AstGrepClient` (`src/intel/ast_grep_client.{hpp,cpp}`): `ast-grep` search/JSON parsing and atomic rewrite application.
- `ScipIndex` (`src/intel/scip_index.{hpp,cpp}`): SCIP-compatible symbol/occurrence/dependency store with `toSummaryJson()`.
- `QualityTools` (`src/quality/quality_tools.{hpp,cpp}`): ASan/UBSan/TSan/MSan report parser, `parseCtestOutput()`, GoogleTest JSON parser, Google Benchmark JSON regression detector, and `Tracy` capture command builder.
- Verified via `tests/phase3_tests.cpp` (**19/19 checks passing**).

### Phase 4 — AI Subsystem & `zd-ai` Sidecar
- `ModelRouter` (`src/ai/model_router.{hpp,cpp}`): OpenAI-compat, Anthropic-compat, Gemini, Ollama, and `llama.cpp` server providers with task routing and JSON persistence.
- `AiHttpClient` (`src/ai/http_client.{hpp,cpp}`): async `libcurl` transport + `extractResponseText()` for OpenAI/Ollama/`llama.cpp`, Anthropic, and Gemini payloads.
- `McpRouter` (`src/ai/mcp_router.{hpp,cpp}`): JSON-RPC 2.0 dispatcher with 5 built-in read-only IDE tools.
- `AcpSessionManager` (`src/ai/acp_session.{hpp,cpp}`): async NDJSON stdio transport (`stderr` strictly separated from `stdout`), isolated workspace bindings, and approval gate queue.
- Companion Rust sidecar ([`sidecar/zd-ai/`](sidecar/zd-ai/)):
  - `agent-client-protocol` `5.10.0` (Apache-2.0)
  - `rmcp` `3.17.0` (Apache-2.0, `chrono` excluded per `RUSTSEC-2026-0543`)
  - `genai` `0.2.0-rc.2` (MIT OR Apache-2.0)
  - Exposes ACP v1 stdio agent with multi-turn history, LLM-initiated tool calling (`list_files`, `read_file`, `search_text`, `vcs_status`, approval-gated atomic `write_file`), streaming fallback (`exec_chat_stream`), slash commands (`/help`, `/status`, `/files`, `/read`, `/search`), and standalone `--mcp-stdio [root]` MCP server mode.
  - Verified via `cargo test` (**4/4 passing, 0 warnings**), `scripts/verify-live-acp.ps1`, and `scripts/verify-live-mcp.ps1`.
- Verified via `tests/phase4_tests.cpp`.

### Phase 5 — Extensions, Extra Builds & Extras
- `PluginRegistry` (`src/ext/plugin_registry.{hpp,cpp}`) and optional `LuaPluginHost` (`src/ext/lua_plugin_host.{hpp,cpp}`) behind `-DZD_ENABLE_LUA=OFF`.
- `MesonProjectProvider`, `BazelProjectProvider`, and `Buck2ProjectProvider` (`src/build/extra_providers.{hpp,cpp}`).
- `ExtrasToolkit` (`src/extras/extras_toolkit.{hpp,cpp}`): clean-room Dash docset reader, Doxygen/Sphinx/WinDbg/`libFuzzer`/`AFL++` args, and `Semgrep` JSON parser.
- Verified via `tests/phase5_tests.cpp` (**15/15 checks passing**).

---

## Consolidated IDE Shell & Daily-Driver Features

- **Frameless Skull & Bones Shell** ([`src/ui/ide_shell.cpp`](src/ui/ide_shell.cpp)): custom Win32 frameless title bar (with Min/Max/Close & Aero Snap), target picker pill, Activity Rail, drag-resizable collapsible Sidebar & Bottom Drawer, Status Bar, Toast Notifications, Command Palette, About Modal, and Zero Deaths Settings Modal.
- **Zero-patch Ned branding** ([`cmake/brand_ned.cmake`](cmake/brand_ned.cmake)): build-time branded/enhanced copies of `workbench.cpp`, `welcome.cpp`, and `gutter_view.cpp` keep `third_party/ned` completely unmodified on disk.
- **Editor Gutter Debugging**: crimson enabled dots, crimson+gold conditional dots, hollow disabled rings, left-click toggle, right-click `Edit Breakpoint` condition modal, gold paused execution arrow, and thread-safe auto-jump on DAP `stopped`.
- **Keyboard Shortcuts**:
  - `Ctrl+Shift+P` Command Palette | ``Ctrl+` `` Toggle Bottom Drawer / Terminal | `Ctrl+Shift+B` Build
  - `F5` Debug (BP) / Continue | `Ctrl+F5` Run (no debugger) | `Shift+F5` Stop Debugging
  - `F9` Toggle Breakpoint at Caret | `F10` / `F11` / `Shift+F11` Step Over / Into / Out
- **Persistence**: `.zerodeaths/state.json` (`src/core/ide_state.{hpp,cpp}`) persists layout/splitter sizes, active tabs, preset, target ID, breakpoints, watch expressions, `formatOnSave`, `showToasts`, `debugStopOnEntry`, `preferLocalAi`, and `ModelRouter` JSON.
- **ANSI Terminal**: `AnsiParser` (`src/process/ansi_parser.{hpp,cpp}`) renders 16-color + 24-bit RGB SGR codes and strips non-SGR CSI/OSC sequences.
- **Unified Diagnostics**: Bottom `Problems` tab and status bar `E:/W:` counts merge `[build]`, `[clangd]`, and `[tidy]` diagnostics with click-to-jump.
- **VCS & Quality UI**: Commit / `jj describe` / `New Change` / Revert (with pre-revert WAL backup), interactive 3-way merge buttons (`Accept Ours / Theirs / Base / Both`), structured CTest pass/fail explorer with auto-parsed sanitizer output, `clang-format` (atomic save + reload), `clang-tidy`, `ast-grep` atomic rewrite, and AST Diff summary bar.

- **Pulse, Foundry & Resolve (`sidecar/zd-resolve/`):**
  - **Pulse** (`src/events/event_hub.{hpp,cpp}`): unified event envelope, dedup w/ severity escalation, causal root-cause grouping (auto-linking CMake configure errors, build/compiler diagnostics, `clang-tidy` findings, and Resolve conflicts via `parentEventId` + `activeIncidentId()` / `resolveByCodePrefix()`), explicit actions (`inspect_extensions`, `inspect_toolchain`, `retry_configure`), and persistent `.zerodeaths/events.jsonl` journal.
  - **Foundry** (`src/toolchains/inventory.{hpp,cpp}`, `src/extensions/extension_manager.{hpp,cpp}`, `src/extensions/wasm_extension_host.{hpp,cpp}`): capability-based MSVC/Clang/GCC/Windows SDK/`vcpkg`/`conan` inventory, manifest-driven extension lifecycle, and optional Extism (BSD-3-Clause) WASM plugin host seam (`-DZD_ENABLE_EXTISM=OFF` by default; `.wasm` discovery + magic-header validation active even when disabled).
  - **Resolve** (`sidecar/zd-resolve/`, `src/resolver/operation_coordinator.{hpp,cpp}`): Rust sidecar combining `petgraph` `0.8.3` (Tarjan SCC cycle detection & DAG activation ordering) with `resolvo` `0.13.3` (CDCL SAT solver highlighting implicated extension/SDK/compiler nodes and edges on mutual incompatibilities), target/file ownership collision analysis, interactive ImGui visual conflict graph w/ tooltips, native bounded resource leases, and stderr-only `tracing` + optional OpenTelemetry (`ZD_OTEL=1`) instrumentation (shared with `zd-ai`).
- **TUI Terminal, Unified Palette, Git Studio, Search/Multiline & C/C++ Tools:**
  - **VT/xterm TUI Terminal** (`src/process/terminal_screen.{hpp,cpp}`, `SessionManager::resize`/`screenSnapshot`): alternate-screen cell grid (`ESC[?1049h/l`), UTF-8 box-drawing, 16/256/24-bit SGR, inverse/bold/underline, `ResizePseudoConsole` sync, shell profile dropdown, `ir` TUI quick launchers (`pmon`, `nettop`, `fm`, `gitv`, `sysinfo`, `edit`, `hexview`), and full VT/xterm keypress encoding (`Ctrl+C/S/Q/Z/Y/X/F/G/V`, `Ctrl`/`Shift` arrows, `Home`/`End`, `PgUp`/`PgDn`, `Tab`/`Shift+Tab`, `F1`–`F12`, `DECCKM`) while yielding global IDE shortcuts.
  - **Unified Command Palette** (`Ctrl+Shift+P`): fuzzy search across IDE commands, Build/Debug, C/C++, Git Studio, TUI `ir` tools, views, snippets, plugins, and workspace files with keyboard navigation (`Up`/`Down`/`Enter`/`Esc`) and shortcut hints.
  - **Full Git Studio**: `Changes` (stage/unstage/stage-all/diff/revert/commit/`jj describe`/`jj new`/`jj squash`), `Graph` (color-coded `ImDrawList` parent DAG lanes + click commit for full diff), `Branches` (list/create/checkout + stash push/pop), async `Fetch`/`Pull`/`Push`, `Spaces`, and `Undo`.
  - **Workspace Search & Replace + Multiline Edit Pad** (`src/search/workspace_search.{hpp,cpp}`, `Ctrl+Shift+F`): plain/case/whole-word/regex/multiline search, glob filters, atomic WAL-backed replace per file or across workspace, and indent/dedent/comment/sort-unique/wrap transforms.
  - **C/C++ Productivity & Right-Click Explorer** (`src/cpp/cpp_tools.{hpp,cpp}`): single-file compile & run (standard or ASan+UBSan), single-file `lldb-dap` debug, Header/Source switcher (`Alt+O`), `-S -O2` assembly & `-E` preprocessor previews, symbol outline, `#include` list, atomic `.hpp`/`.cpp` class pair creation, and right-click context menu on Explorer rows (with toggle back to Ned's tree).
- **Snippet Manager Extension & GUI Polish:**
  - **Snippet Manager** (`zd.editor.snippets`, `src/extensions/snippet_manager.{hpp,cpp}`, `extensions/zd.snippets/manifest.json`): 26 built-in snippets across C++, C, CMake, Rust, and general templates + WAL-backed user snippets (`.zerodeaths/snippets.json`), registered with Foundry (`ExtensionManager`), coordinated via Resolve `OperationCoordinator` exclusive-write leases, reporting lifecycle/insert events to Pulse (`EventHub`), and exposed through the Snippet Manager modal, Explorer, C/C++ tab, Extensions panel, and Command Palette.
  - **Window, Layout & Highlighting Fixes**: Windows `WIN32_EXECUTABLE` + `/ENTRY:mainCRTStartup` (no background console window), launch maximized by default, `-Run`/`-run` launch working directory fixed to repo root, foreground draw-list splitters with 10px hit bands and grip pills (capped to ±30% + dynamic viewport fit), non-overlapping header/titlebar badges, wrapping/full-width Explorer controls with hidden horizontal scroll, and guaranteed post-build staging of Tree-sitter `queries/*.scm` next to `ZeroDeaths.exe`.
- **Extension Ecosystem — Batch 1 (all wired to Foundry + Resolve + Coordinator Leases + Pulse):**
  - **Tasks Runner** (`zd.tasks.runner`, `src/extensions/task_runner.{hpp,cpp}`, `extensions/zd.tasks/manifest.json`): built-in + WAL-backed custom tasks (`.zerodeaths/tasks.json`), `process.task.<id>` lease guard, Command Palette quick-run.
  - **Bookmarks & Breakpoint Presets** (`zd.editor.bookmarks`, `src/extensions/bookmark_manager.{hpp,cpp}`, `extensions/zd.bookmarks/manifest.json`): pin/toggle/jump `file:line` bookmarks (`.zerodeaths/bookmarks.json`) and one-click promotion to debugger breakpoints.
  - **TODO / FIXME / HACK Explorer** (`zd.ui.todos`, `src/extensions/todo_scanner.{hpp,cpp}`, `extensions/zd.todos/manifest.json`): async background workspace scanner under `SharedRead` lease with tag filtering and click-to-jump.
  - **Theme & Accent Studio** (`zd.ui.themes`, `src/extensions/theme_studio.{hpp,cpp}`, `extensions/zd.themes/manifest.json`): 6 curated presets + custom live color/rounding editor persisted to `.zerodeaths/theme.json`.
  - **Keybind & Shortcut Remapper** (`zd.ui.keybinds`, `src/extensions/keybind_manager.{hpp,cpp}`, `extensions/zd.keybinds/manifest.json`): editable shortcut map (`.zerodeaths/keybinds.json`) with duplicate chord conflict detection and Pulse warnings.
- **Extension Ecosystem — Batch 2 (all wired to Foundry + Resolve + Coordinator Leases + Pulse):**
  - **Header / Include Guard Manager** (`zd.cpp.includes`, `src/extensions/include_manager.{hpp,cpp}`, `extensions/zd.includes/manifest.json`): async `#include` cycle & missing guard scan under `cpp.headers` lease + atomic `#pragma once` fix.
  - **Environment & Profile Switcher** (`zd.env.profiles`, `src/extensions/env_profiles.{hpp,cpp}`, `extensions/zd.env/manifest.json`): built-in + custom env profiles (`.zerodeaths/env_profiles.json`) under `env.active` lease.
  - **License & SPDX Header Checker** (`zd.quality.license`, `src/extensions/license_checker.{hpp,cpp}`, `extensions/zd.license/manifest.json`): async SPDX compliance scan + one-click atomic proprietary header prepend.
  - **Hex & Binary Inspector** (`zd.ui.hexview`, `src/extensions/hex_viewer.{hpp,cpp}`, `extensions/zd.hexview/manifest.json`): paged 2KB hex/ASCII binary viewer + printable string extractor.
  - **Scratchpad & Quick Notes** (`zd.ui.scratchpad`, `src/extensions/scratchpad.{hpp,cpp}`, `extensions/zd.scratchpad/manifest.json`): persistent multi-note workspace pad (`.zerodeaths/scratchpad.json`) saved atomically via WAL.
- **Extension Ecosystem — Batch 3 (all wired to Foundry + Resolve + Coordinator Leases + Pulse):**
  - **Breadcrumbs & Symbol Bar** (`zd.ui.breadcrumbs`, `src/extensions/breadcrumbs.{hpp,cpp}`, `extensions/zd.breadcrumbs/manifest.json`): active file path trail + enclosing C/C++ symbol (`deferred: true` on `zd.lsp.clangd`).
  - **Regex & Format Tester Lab** (`zd.ui.regexlab`, `src/extensions/regex_lab.{hpp,cpp}`, `extensions/zd.regexlab/manifest.json`): live `std::regex` match/group inspector, replace preview, and Pulse syntax warnings.
  - **Session & Layout Presets** (`zd.ui.layouts`, `src/extensions/layout_presets.{hpp,cpp}`, `extensions/zd.layouts/manifest.json`): 5 built-in layouts + custom presets (`.zerodeaths/layouts.json`) under `ui.layout.store` lease.
  - **Git Blame & File Timeline** (`zd.ui.timeline`, `src/extensions/file_timeline.{hpp,cpp}`, `extensions/zd.timeline/manifest.json`): async per-file `git log` timeline opening diffs directly (`deferred: true` on `zd.vcs.jj`).
  - **Package Bridge (vcpkg + Conan)** (`zd.pkg.deps`, `src/extensions/package_bridge.{hpp,cpp}`, `extensions/zd.pkg/manifest.json`): parses `vcpkg.json` and `conanfile.txt`/`conanfile.py` manifests as a Foundry `Sdk` extension.
- **Extension Ecosystem — Batch 4 (completes the full 20-extension catalog):**
  - **Test Framework Adapter** (`zd.test.adapters`, `src/extensions/test_adapters.{hpp,cpp}`, `extensions/zd.test_adapters/manifest.json`): async GTest / Catch2 / doctest discovery under `test.discovery` `SharedRead` lease with click-to-jump.
  - **Macro & Compiler Explorer Bridge** (`zd.cpp.explorer`, `src/extensions/compiler_explorer.{hpp,cpp}`, `extensions/zd.explorer/manifest.json`): `-S` Assembly, `-E` Preprocessed, and `-emit-llvm -S` LLVM IR previews under `cpp.scratch_compile` lease.
  - **Crash Dump & Core Analyzer** (`zd.debug.crashdump`, `src/extensions/crashdump_analyzer.{hpp,cpp}`, `extensions/zd.crashdump/manifest.json`): MDMP/ELF header inspection, WinDbg/LLDB command builders, and faulting frame parser.
  - **Doxygen / Docstring Generator** (`zd.docs.doxygen`, `src/extensions/doc_generator.{hpp,cpp}`, `extensions/zd.docs/manifest.json`): generates `@brief`/`@param`/`@return` blocks from active signatures + Doxygen warning parser.
  - **Live Memory & Perf Telemetry** (`zd.ui.telemetry`, `src/extensions/telemetry_strip.{hpp,cpp}`, `extensions/zd.telemetry/manifest.json`): rolling frame-time sparkline, FPS stats, process working-set memory (`K32GetProcessMemoryInfo`), and Pulse frame-spike warnings.
- **Extension Ecosystem — Batch 5 (advanced diagnostics & workflow suite):**
  - **Binary Size & Symbol Map Analyzer** (`zd.cpp.bloat`, `src/extensions/binary_size_analyzer.{hpp,cpp}`, `extensions/zd.bloat/manifest.json`): parses `llvm-nm --size-sort` dumps, flags oversized symbols (`> 64 KB`), and emits Pulse warnings.
  - **Clang-Format Style Designer** (`zd.code.format_studio`, `src/extensions/format_studio.{hpp,cpp}`, `extensions/zd.format_studio/manifest.json`): live `.clang-format` YAML builder with WAL-backed atomic save under `code.format.config` lease.
  - **CMake Target & Link Inspector** (`zd.build.graph`, `src/extensions/cmake_graph.{hpp,cpp}`, `extensions/zd.cmake_graph/manifest.json`): parses `CMakeLists.txt` targets, link edges, and subdirectories (`deferred: true` on `zd.build.cmake`).
  - **Clipboard Ring & Paste History** (`zd.ui.clipboard_ring`, `src/extensions/clipboard_ring.{hpp,cpp}`, `extensions/zd.clipboard_ring/manifest.json`): deduplicated 30-slot clipboard history with pinning and search.
  - **Project Health & Audit Dashboard** (`zd.ui.health_audit`, `src/extensions/project_health.{hpp,cpp}`, `extensions/zd.health_audit/manifest.json`): aggregates Foundry/Resolve, Pulse, build, toolchain, TODO, include guard, and SPDX signals into a 0–100 A–F score.
- **Sample External Plugins & Extensions Panel Polish:**
  - Added valid WebAssembly v1 sample plugin [`plugins/hello_zd.wasm`](plugins/hello_zd.wasm) (custom `zd.meta` section) and Lua 5.4 sample plugin [`plugins/hello_zd.lua`](plugins/hello_zd.lua) ([`plugins/README.md`](plugins/README.md)), discovered automatically alongside the built-in extensions.
  - Upgraded the Foundry & Resolve sidebar with live text & kind filters (`All` / `UI` / `Tool` / `Anlz` / `Core`), hidden-scroll extension list, wrapping `Open` buttons, Lua plugin status, and a compact `Active Deps/Conflicts Only` Conflict Graph mode with crowd-aware labels.
  - Live `zd-resolve.exe` (`petgraph` + `resolvo`) verified directly against all 26 on-disk `extensions/*/manifest.json` files (`plan-26`, `valid: true`, 0 conflicts, 0 cycles).
- **Documentation Browser, Keyboard Shortcuts & Git Studio Navigation Polish:**
  - **Searchable Documentation Browser** (`zd.docs.browser`, `src/extensions/docs_browser.{hpp,cpp}`, `extensions/zd.docs_browser/manifest.json`, `F1`): 21 built-in C++20 STL / Concurrency / CMake / VCS / IDE / TUI reference cards plus workspace Markdown indexing (`README.md`, `ROADMAP.md`, `NOTICE`, `THIRD_PARTY_NOTICES.md`, `plugins/README.md`) under `SharedRead` lease, category pills, example copy, open-in-editor, Help menu, Foundry panel, and Unified Palette integration.
  - **Keyboard Shortcuts Modal (`zd.ui.keybinds`, `Ctrl+Shift+K`)**: expanded to 27 bindings (adding `Ctrl+P`, `F1`, `Ctrl+Shift+K`, `Ctrl+S`, `Esc`, `Ctrl+Shift+L`, `Ctrl+Shift+H`, and unbound extension actions), centered searchable/filterable 4-column table, conflict row highlighting, inline `Edit`/`Save`/`X`/`Clr`, and `Copy Markdown` cheatsheet export.
  - **Git Studio Full-Text Wrapping Buttons**: replaced cramped `BeginTabBar` tabs with full-text wrapping button pills (`Changes (N)`, `Graph`, `Branches (N)`, `Spaces (N)`, `Undo`, `Actions (N)`), wrapping action toolbars, and hidden horizontal scroll on the Graph list.
  - **GitHub Actions Workflow Runs Visualizer** (`zd.vcs.actions`, `src/extensions/actions_studio.{hpp,cpp}`, `extensions/zd.actions/manifest.json`): powered by `gh` CLI detected via Foundry's `ToolchainInventory` (`findTool("gh")`) with optional user-prompted silent install (`winget install --id GitHub.cli -e --silent ...` under `ExclusiveWrite` lease `sdk.tool.gh`), async run/job/step fetching, color-coded status dots, per-job step progress bars, expandable step lists, `Stop / Cancel`, `Rerun Failed`, `Rerun All`, `Logs` / `Job Logs` terminal views, and `Web` links.
- **Extension Ecosystem — Batch 6 (10 Real, Dynamic Functional & Visual/UI Extensions):**
  - **Functional (5):**
    - **Pull Requests & Review Studio** (`zd.vcs.prs`, `src/extensions/pr_studio.{hpp,cpp}`, `extensions/zd.prs/manifest.json`): live `gh pr list`/`checkout`/`diff`/`comment`/`merge` with CI check rollups.
    - **GitHub Issues & Triage Tracker** (`zd.vcs.issues`, `src/extensions/issues_tracker.{hpp,cpp}`, `extensions/zd.issues/manifest.json`): live `gh issue list`/`create`/`close`/`reopen`/`comment`, label filters, and branch-slug copy.
    - **Binary PE/ELF & Symbol Inspector** (`zd.debug.symbols`, `src/extensions/symbol_inspector.{hpp,cpp}`, `extensions/zd.symbols/manifest.json`): pure C++20 PE/ELF header, section, and import DLL parser + optional `llvm-nm --demangle`.
    - **Build Time & Benchmark Regression Tracker** (`zd.cpp.perf_diff`, `src/extensions/bench_tracker.{hpp,cpp}`, `extensions/zd.bench_tracker/manifest.json`): records build durations, imports Google Benchmark JSON, tracks regression deltas w/ sparklines (WAL `.zerodeaths/bench_history.json`).
    - **HTTP / REST API Client Lab** (`zd.net.rest`, `src/extensions/rest_client.{hpp,cpp}`, `extensions/zd.rest/manifest.json`): real `libcurl` HTTP client (`GET`/`POST`/`PUT`/`PATCH`/`DELETE`), latency, JSON pretty-printer, and WAL saved collection (`.zerodeaths/rest_collection.json`).
  - **Visual / UI (5):**
    - **Live Code & Diagnostics Minimap** (`zd.ui.minimap`, `src/extensions/code_minimap.{hpp,cpp}`, `extensions/zd.minimap/manifest.json`): dynamic line-density & token minimap overlaying real breakpoints and compiler/clangd diagnostics with click-to-jump.
    - **Repo Churn & Contributor Heatmap** (`zd.ui.git_heatmap`, `src/extensions/git_heatmap.{hpp,cpp}`, `extensions/zd.heatmap/manifest.json`): async `git log --numstat` churn hotspots, contributor table, and 12-week commit calendar rendered with `ImDrawList`.
    - **Header / Module Dependency Matrix** (`zd.ui.dep_matrix`, `src/extensions/dep_matrix.{hpp,cpp}`, `extensions/zd.dep_matrix/manifest.json`): real `#include "..."` N×N adjacency matrix highlighting cyclic include pairs in crimson.
    - **Structured Log & JSONL Stream Viewer** (`zd.ui.log_viewer`, `src/extensions/log_viewer.{hpp,cpp}`, `extensions/zd.log_viewer/manifest.json`): loads `.log`/`.jsonl` & Pulse journal with level detection, text filter, and color-coded table.
    - **Workspace Disk, LOC & Process HUD** (`zd.ui.perf_hud`, `src/extensions/workspace_hud.{hpp,cpp}`, `extensions/zd.workspace_hud/manifest.json`): real disk/LOC breakdown by language, top dirs/largest files, and live Windows host RAM & process working-set gauges.
- **Pulse Notifications UX & Codebase Bugfix Run:**
  - **Individual Dismiss & Clear All**: added thread-safe `EventHub::dismiss(id)` (automatically promoting orphaned child events so linked consequences never vanish) and `EventHub::clearAcknowledged()`, persisted immediately to `.zerodeaths/events.jsonl`.
  - **Click-to-Redirect Routing**: clicking any notification row or `Go` button acknowledges it and redirects straight to `file:line`, the originating extension modal (all 38 extensions mapped), Git Studio → Actions, Problems, Explorer, Toolchains, AI Studio, or Terminal/Jobs with destination tooltips.
  - **Polish & Bugfixes**: clickable toasts (dismiss + open Pulse), `Esc` closes top active modal, Pulse search box + wrapping filter pills + `Resolved` toggle, right-side action buttons pinned so they never clip, `ImGui` `beginHiddenScroll`/`endHiddenScroll` safety fix in Dependency Matrix, interactive commit-count tooltips in Git Heatmap, and full lease-guarded execution paths for `DocGenerator`, `BinarySizeAnalyzer`, `ProjectHealthAudit`, `CodeMinimap`, and `TelemetryStrip`.
- **AI Chat Suite, Encrypted Vault & Subscription CLI Wrappers (`zd.ai.chat`, `zd.ai.antigravity`, `zd.ai.qoder`, `zd.ai.copilot`):**
  - **Left-Pane Bubbly Chat UI**: rounded user/assistant bubbles, minimizable pinned **Reasoning** bubble (`<think>...</think>`), minimized-by-default collapsible **tool/command/write** bubbles (click writes to open diff), minimized **Run Summary** (writes & commands only), `@ Context` attachment menu, rounded typing area & send button.
  - **Encrypted API Keys & Endpoints Vault** (`src/ai/secret_vault.{hpp,cpp}`, `View -> AI API Keys & Endpoints Vault...`): Windows DPAPI-encrypted keys in `HKCU\Software\ZeroDeaths\Secrets` (survive reinstalls/updates), per-key `Reveal`/`Hide` toggle, custom endpoint URL overrides for Gemini (Google AI Studio), DeepSeek, OpenAI & compatible, OpenRouter & compatible, Claude, Ollama, and llama.cpp, plus live **`Test Connection`** querying real models marked `[live]` in the model picker.
  - **Subscription CLI Wrappers** (`src/extensions/ai_chat_suite.{hpp,cpp}`): real CLI probing & `--version` validation (rejects unconfigured shims), manual `.exe` browser picker, silent install button, manual sign-in guide & terminal launcher, persistent **ToS disclaimer acknowledgment**, and dynamic transition to the full ACP chat interface once validated (`YOLO` for AI Chat, `Turbo` for Antigravity, `Auto` for Qoder/Copilot).
  - **Workspace-Scoped Chat History** (`src/ai/chat_history.{hpp,cpp}`): atomic persistence at `%LOCALAPPDATA%\ZeroDeaths\.AIChat\<workspace_slug>\<chat_id>.json`, `+ New` auto-archives current chat, `History (N)` modal (view/re-open/delete), auto-reopen latest chat per workspace, strict oldest-half truncation (`80` msgs / `120K` chars), and strict prompt context budget (`16K` chars).
- **Industry-Grade Editor Diff Canvas (`Split` / `Inline` + Multi-File AI Review):**
  - Extended `zd::diff::DiffEngine` (`src/diff/diff_engine.{hpp,cpp}`) with `computeIntraLineHighlights()`, `computeSplitRows()`, `computeStats()`, and `parseUnifiedDiffText()` (reusing existing LCS hunks, 3-way merge, `diffmantic` AST diff, and `difftastic` stack).
  - Full-canvas center Diff Viewer (`renderEditorDiffCanvas()` in `src/ui/ide_shell.cpp`) with **`Split`** (side-by-side) and **`Inline`** (unified) toggles, intra-line word highlight spans, `Prev Hunk` / `Next Hunk` jumps, left multi-file rail (`All Files` total scrollable review OR single file), `+N/-M` badges, `Open File` jump, and `Esc` close.
  - Integrated seamlessly with **AI Chat Suite** (clicking any `write` bubble opens its diff on canvas; **`Review`** button on the Run Summary generates a total scrollable multi-file diff on canvas), **Git Studio**, **Bottom Diff** (`Open in Canvas`), and **PR Studio** (`Open in Diff Canvas`).

---

## Release Packaging, CI & Cross-Platform Readiness

- **v0.1.0 Licensing, Polyglot Pack, Auto-Updater & Installer:**
  - **Proprietary License & Third-Party Ledger** ([LICENSE](LICENSE)): All Rights Reserved © 2026 Abhishek Mitra (`indoctrinatedrecluse`, `abmitra1999@gmail.com`) with complete third-party acknowledgements. `Help → About` includes author links and a minimizable license/notices section.
  - **Licensor API & Tier Gating** (`src/licensing/license_manager.{hpp,cpp}`): connects to Licensor (`zero-deaths`), records SHA-256 HWID, skips password check for `ADM-` keys while verifying username+password+HWID for `USER-`/`DEV-`, persists encrypted DPAPI state in `HKCU\Software\ZeroDeaths\License` (surviving reinstall/uninstall), falls back to a persistent 60-day trial, and gates paid UI extensions/studios dynamically without reload (leaving language support, snippets, terminal/TUI, core editor/build/debug/VCS, docs, keybinds, Foundry/Resolve, and Pulse always free). Stylized `TRIAL` → `USER` → `DEV` → `ADMIN` badges appear in the Title Bar and `Help → License`.
  - **Polyglot Language & Toolchain Pack** (`zd.languages.pack`, `src/extensions/language_pack.{hpp,cpp}`, `extensions/zd.languages/manifest.json`): 26 common and uncommon languages with compiler/runtime probing, LSP mappings, and starter snippets — free in Trial.
  - **AI Tool-Loop Safeguard & Live Auto-Save**: bumped `MAX_TOOL_ROUNDS` to `16` with a wrap-up notice in `sidecar/zd-ai`, synced live ACP streaming/tool events directly into the bubbly `activeChatDoc_` UI, and wired `aiAutoSave_` on AI `write_file` completions.
  - **Theme-Consistent Auto-Updater** (`src/updater/auto_updater.{hpp,cpp}`): checks GitHub Releases once on launch and via `Help → Check for Updates`, renders Markdown release notes with `x → y` version comparison, live `libcurl` download progress meter, silent update handoff, and temp cleanup.
  - **Native Win32 GUI Installer** (`installer/zd_installer.cpp`, `installer/zd_installer.rc`): obsidian/crimson setup with Zero Deaths skull icon and zero console window, custom/auto-detected install directory, Desktop/Start Menu/Pin to Taskbar (unchecked by default)/Launch checkboxes, Control Panel uninstall entry preserving `License` and `Secrets`, and `/SILENT`, `/UPDATE`, `/UNINSTALL`, `/CLEANUP` flags.
- **Release Workflow:** `.github/workflows/release-package.yml` triggers on `v*` tag push (and `workflow_dispatch`), building Release binaries, `ZeroDeaths-Setup-win-x64.exe`, portable ZIP, and `SHA256SUMS.txt`.
- **Local Packaging:** `cmake/packaging.cmake` (CPack) and `.\scripts\package-release.ps1 -Config release` generate local archives + SHA-256 checksums in `dist/` (gitignored).
- **CI Workflows:**
  - `.github/workflows/ci.yml`: Windows x64 configure, build, and CTest on push/PR (`ZD_ENABLE_TERMINAL=OFF`).
- **POSIX Backend Readiness:** `DapClient` and `DiffEngine` include guarded `#else` POSIX `fork`/`execvp`/pipe implementations alongside the Windows backends (untested on Linux/macOS host yet).
- **Lua 5.4 Plugin Seam:** `-DZD_ENABLE_LUA=OFF` by default; discovers `*.lua` scripts cleanly when disabled and exposes `zd.log`, `zd.register_command`, and `zd.on` when enabled.

---

## Verification Scripts & Installed Tool Matrix

```powershell
.\scripts\build.ps1 -Test              # Build Debug & run all 12 CTest suites
.\scripts\verify-live-tools.ps1        # Verify 13 external tool checks
.\scripts\verify-live-dap.ps1          # Live end-to-end lldb-dap session (CodeView/PDB)
.\scripts\verify-live-acp.ps1          # Live ACP v1 stdio handshake with zd-ai.exe
.\scripts\verify-live-mcp.ps1          # Live rmcp 3.17.0 MCP stdio server check
.\scripts\package-release.ps1 -DryRun  # Preview local CPack archive creation
```

- **Windows `lldb-dap` Note:** LLVM `23.1.7`'s `liblldb.dll` delay-loads `python3.dll`. `DapClient::launchAdapter` automatically locates `%LOCALAPPDATA%\Python\pythoncore-*` (or `%ProgramFiles%\Python*`) and prepends it to the child process `PATH` if `python3.dll` is not already on `PATH`. Default Windows CodeView/PDB (`clang++ -g`) debugs cleanly with zero linker warnings; `-gdwarf-4` also works with COFF long-section linker warnings.
- **Verified Local CLI Tools:** LLVM `23.1.7` (`clangd`, `clang-format`, `clang-tidy`, `lldb-dap`, `clang++`), `jj` `v0.48.0`, `difft` `v0.72.0`, `diffm` `v0.20.0`, `ast-grep` `v0.51.4`, `tracy-capture` `0.15.1`, `semgrep` `1.190.0`.

---

## Pre-Release / Upcoming Feature Backlog

- **Completed post-`v0.2.0` hardening pass:**
  - Config-matched Rust sidecar staging (`release` for Release, `debug` fallback warning) in `CMakeLists.txt`.
  - Cargo registry/target caching (`actions/cache@v4`) in `.github/workflows/release-package.yml` plus dedicated `rust-sidecars` test job in `.github/workflows/ci.yml`.
  - Auto-Updater integrity checks (`src/updater/auto_updater.{hpp,cpp}`): fetches release `SHA256SUMS.txt`, computes Windows CNG `BCrypt` SHA-256, and verifies Authenticode signature (`WinVerifyTrust` + pinned publisher thumbprint).
  - Crash Handler & redacted Diagnostics Bundle (`src/core/crash_reporter.{hpp,cpp}`): Windows SEH minidump / POSIX signal handlers and `Help -> Export Diagnostics Bundle...` (redacting API keys, passwords, tokens, and license keys).
  - Explorer file ops (`Rename`, `Duplicate`, `Delete` with WAL snapshot + lease guard) in `renderFileContextMenu` / `renderFileOpModal`.
  - Debugger sidebar Watch expressions, condition tooltips, and `View Disasm (-S -O2)` shortcut.
  - AI workflows: `McpRouter::registerIntelligenceTools` (live merged diagnostics, CTest results, workspace summary), ACP `session/cancel` (`Cancel Turn` button), and one-click `Isolate` Agent worktree creation via `WorkspaceManager`.
  - New `zerodeaths_hardening_suite_tests` (`22/22` CTest passing, `5/5` `zd-ai` and `5/5` `zd-resolve` cargo tests passing).
  - Ned canvas LSP & AI Ghost-Text Completion (`src/ai/ghost_completer.{hpp,cpp}`, `src/ui/ide_shell_lsp_ghost.cpp`, zero patches to `third_party/ned`):
    - Real `F12` Go to Definition, `Shift+F12` Find All References, `Ctrl+I` Symbol Hover Info, and Restart Language Server wired directly to Ned's `workbench_.lspClient`.
    - `F2` workspace-wide whole-word Symbol Rename modal with match preview, `OperationCoordinator` lease, WAL atomic saves, and caret-preserving reload.
    - `Alt+\` inline Ghost-Text Completion routed via `ModelRouter::selectForTask(InlineCompletion)` + `SecretVault`, rendered at Ned's exact caret coordinates (`Tab` accept, `Esc` dismiss, auto-clears on caret move).
    - New `zerodeaths_lsp_ghost_tests` (`23/23` CTest passing).
  - Modularization, DPI audit, plugin host tests & cross-platform CI:
    - Extracted `1,256` lines into `src/ui/ide_shell_pulse_palette.cpp` (`renderSidebarExtensions`, `closeTopModal`, `pulseRedirectLabel`, `redirectPulseEvent`, `renderBottomNotifications`, `renderCommandPaletteModal`); `ide_shell.cpp` reduced from `10,491` → `9,235` lines.
    - Added `shell_internal::clampModalSize(...)` and clamped `28` modals to viewport dimensions (prevents overflow at 1280×720 and `1.42x–1.85x` UI scale); verified `beginHiddenScroll`/`endHiddenScroll` balanced (`42/42`).
    - Added `tests/plugin_host_tests.cpp` covering `PluginRegistry`, `LuaPluginHost` discovery/opt-in seam, and `WasmExtensionHost` header validation/discovery (`24/24` CTest passing).
    - Added `linux-build-check` job (`ubuntu-latest`, `continue-on-error: true` during initial validation) to `.github/workflows/ci.yml` and documented the Azure Trusted Signing / OV-EV swap path in `scripts/sign-binaries.ps1`.
  - Live Lua Plugin Host enabled by default (`ZD_ENABLE_LUA=ON`):
    - Added `"lua"` (`5.5.0`, MIT) to `vcpkg.json` and `liblua5.4-dev` to Linux CI; updated `THIRD_PARTY_NOTICES.md`.
    - Fixed `static LuaHostContext` bug in `src/ext/lua_plugin_host.{hpp,cpp}` (per-instance `hostCtx_`, `reset()`, and `zd.version()`).
    - Auto-loads discovered `.lua` plugins on workspace open, fires `onProjectOpen` / `onBuildComplete` hooks, and adds `Reload` + `Lua Logs` in Foundry & Resolve.
    - Verified live Lua execution (`zd.log`, `zd.version`, `zd.register_command`, `zd.on`, syntax error reporting, reset) in `zerodeaths_plugin_host_tests` (`24/24` CTest passing).
    - Updated `scripts/build.ps1` with a `vcpkg.json` SHA-256 stamp so manifest updates auto-reinstall dependencies.
- **Flagship `v0.4.0` Features (on `master`):**
  - **Autonomous Agent Worktree Mission Runner (`zd.ai.missions`):**
    - `extensions/zd.missions/manifest.json`, `src/extensions/mission_runner.{hpp,cpp}`, `src/ui/ide_shell_missions.cpp`, `tests/mission_runner_tests.cpp`.
    - Closed-loop isolated `jj`/Git worktree → AI Edit (`<<<FILE:...>>>` / JSON fallback) → `cmake --build` → `ctest` → Self-Heal rounds with cooperative cancel, safe path enforcement, multi-file Diff Canvas review, atomic WAL apply to primary, worktree discard, and persistent `.zerodeaths/missions.json` audit log.
  - **Interactive Architecture & Runtime Map (`zd.ui.arch_map`):**
    - `extensions/zd.arch_map/manifest.json`, `src/extensions/architecture_map.{hpp,cpp}`, `src/ui/ide_shell_arch_map.cpp`, `tests/arch_map_tests.cpp`.
    - Full `ImDrawList` spatial canvas inside the main editor cavity with 4 live lenses (`Architecture`, `Call & Symbol`, `Blast-Radius / Churn`, `Live Debug / Trace`), wheel zoom, drag pan, draggable pinned nodes, glowing bezier + crimson cyclic edges, BFS neighborhood highlight, heat halos, overview minimap, SVG/Mermaid export (WAL-saved), and right-click cross-links into **Mission Runner**, **Diff Canvas**, and `file:line`.
  - **49** total registered extensions verified via `zd-resolve.exe` (`valid=True`, `0` conflicts, `0` cycles) and **`27/27`** CTest suites passing.
  - **Power Tools Extension Batch (on `master`):**
    - **Interactive Memory & Register Inspector (`zd.debug.mem_regs`):** `extensions/zd.mem_regs/manifest.json`, `src/extensions/mem_regs_inspector.{hpp,cpp}` — live DAP `memory read`/`register read` evaluation + offline dump paste, byte-diff highlighting, register delta diff, little-endian scalar decoder (`u8/u16/u32/i32/u64/f32/f64`), and WAL-saved pinned watches under `OperationCoordinator` lease.
    - **Fault Timeline & Self-Heal Fixer (`zd.quality.fault_timeline`):** `extensions/zd.fault_timeline/manifest.json`, `src/extensions/fault_timeline.{hpp,cpp}` — ASan/UBSan/TSan/MSan/SEH/LLDB crash classifier, signature deduplication with occurrence counts, click-to-jump `file:line`, and one-click **`Launch Fix Mission`** straight into `zd.ai.missions`.
    - **C++ Header Optimizer & PCH/Unity Studio (`zd.cpp.build_opt`):** `extensions/zd.build_opt/manifest.json`, `src/extensions/build_optimizer.{hpp,cpp}` — workspace include fan-in analyzer under `SharedRead` lease, heavy public header warnings, Unity build target advisor (`>= 3` TUs/dir), clipboard snippet, and atomic WAL write to `cmake/zd_pch.cmake`.
    - **Multi-Step Automation Pipelines (`zd.tasks.pipelines`):** `extensions/zd.pipelines/manifest.json`, `src/extensions/pipeline_runner.{hpp,cpp}` — sequential task runner with built-in release/sanitizer/lint presets, step add/reorder/delete, `stopOnError`, cooperative cancel, per-step exit code/duration/output tail, and WAL persistence (`.zerodeaths/pipelines.json`).
    - Unified UI modals in `src/ui/ide_shell_power_tools.cpp` (DPI-clamped via `shell_internal::clampModalSize`), registered in Foundry (`ExtensionManager`), Resolve (`zd-resolve`), `OperationCoordinator`, Pulse (`EventHub` + click-to-redirect), `View` menu, `closeTopModal`, and Unified Command Palette (`Ctrl+Shift+P`), verified via `tests/power_tools_tests.cpp`.
  - **Six-Pack Extension Batch (`v0.4.0`):**
    - **Functional:** `zd.db.sqlite_browser` (SQLite3 header + `sqlite3 -json` query + CSV WAL), `zd.net.socket_monitor` (live TCP/UDP sockets + PIDs + dev ports + JSON WAL), `zd.vcs.diff_history` (file/repo git log + A/B Diff Canvas + `.patch` WAL).
    - **UI:** `zd.ui.shader_preview` (GLSL/HLSL analyzer + procedural preview + preset WAL), `zd.ui.struct_layout` (exact byte offsets + 64B cache-line grid + optimal reorder), `zd.ui.profiler_flame` (Chrome Trace/`-ftime-trace`/CSV flamegraph + hotspots + CSV WAL).
    - Unified modals in `src/ui/ide_shell_six_pack.cpp`, verified via `tests/six_pack_tests.cpp`.
  - **`v0.4.0` Release Totals:** **55** registered extensions verified via `zd-resolve.exe` (`valid=True`, `0` conflicts, `0` cycles) and **`28/28`** CTest suites passing.
- **Hotfix `v0.4.1` (2026-12-27):**
  - Post-release audit hardening (workspace trust gating, safe process capture, updater/licensing validation, path containment, UI modal fixes), proprietary license unification, POSIX process/session backend with Ubuntu CI test fixes, struct layout offset fix, and release workflow publishing fix.
- **Hotfix `v0.4.2` (2026-12-27):**
  - Structured logging via **spdlog** (`1.17.0`) + **{fmt}** (`12.2.0`), per-session JSONL session log with bootstrap diagnostics, issue-only notification centre routing with click-to-redirect metadata, startup extension load summary, and diagnostics for extension/toolchain/Resolve/Lua/WASM failures; hardened extension manager, Resolve sidecar, lease coordinator, toolchain inventory, and Log Viewer.
- **Release `v0.5.0` (2026-12-27):**
  - **Functional/Analyzer:** `zd.cpp.static_analysis` (clang-tidy/cppcheck runs, `file:line` redirects, export-fixes YAML fix preview + atomic apply), `zd.test.coverage` (lcov/gcov/llvm-cov parsing, line/branch heatmaps, uncovered functions, unified-diff coverage, normalized JSON export), `zd.cpp.abi_guard` (exported symbol diff, struct layout/vtable checks, baseline JSON round-trip, markdown report), `zd.cpp.preprocessor` (real macro expansion, expression evaluator, traces, active `#ifdef` analysis, config matrix, compiler `-E` capture), `zd.cpp.fuzz_lab` (LibFuzzer/AFL harness scaffolding, corpus inspect/import, run/stop, crash dedupe with Pulse `open_fault_timeline` deep links).
  - **UI/Workflow:** `zd.ui.merge_resolver` (per-hunk ours/theirs/both/base resolution with preview and WAL saves, git/jj conflicted-file scan and confirmed `git add`/`jj resolve --mark`), `zd.ui.build_matrix` (compiler × config × sanitizer preset matrix orchestrating CMake, dry-run preview, per-cell durations/errors/output tails, JSON export), `zd.quality.triage` (redacted environment/toolchain/session-log/Pulse/crash bundle with manifest).
  - Registered in Foundry manifests (`extensions/zd.*/manifest.json` + builtin `registerBuiltinManifests()`), Resolve plan, `OperationCoordinator` leases, Pulse notifications with deep-link redirects, `View` menu, Unified Command Palette, and DPI-clamped modals in `src/ui/ide_shell_batch7.cpp`; verified via `tests/batch7_extensions_tests.cpp` (`71/71` checks, `29/29` CTest suites passing in debug; release build verified).
- **`v0.5.0` Release Totals:** **63** registered extensions and **`29/29`** CTest suites passing (debug); release build and tests verified.
- Remaining items requiring external provisioning / manual visual review:
  - Upgrade self-signed cert to OV/EV or Azure Trusted Signing when ready to eliminate SmartScreen warnings.
  - Complete live visual/DPI check across physical monitors (1280×720, 1440×900, 100%/125%/150% DPI) and keep `linux-build-check` green on Ubuntu CI (POSIX process/session backend now implemented).
  - Optionally install Extism native SDK if enabling `-DZD_ENABLE_EXTISM=ON`.
