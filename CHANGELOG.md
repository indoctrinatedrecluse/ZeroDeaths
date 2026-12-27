# Changelog — Zero Deaths C/C++ IDE

All notable changes to **Zero Deaths** are documented in this file.
Format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and Semantic Versioning.

## [0.5.0] - 2026-12-27

### Added
- Added the **Batch 7** extension suite, registered through Foundry, Resolve, `OperationCoordinator` leases, Pulse notifications/deep links, the `View` menu, and the Unified Command Palette:
  - `zd.cpp.static_analysis` — Clang-Tidy/cppcheck Studio with `file:line` redirects, export-fixes YAML diff preview, and atomic fix application.
  - `zd.test.coverage` — Coverage Runner & Diff Coverage for lcov/gcov/llvm-cov with line/branch heatmaps, uncovered functions, and JSON export.
  - `zd.cpp.abi_guard` — ABI & Public API Compatibility Checker with symbol diff, struct layout checks, baseline JSON, and markdown reports.
  - `zd.cpp.preprocessor` — Preprocessor & Macro Expansion Explorer with expression evaluation, traces, config matrix, and compiler `-E` output.
  - `zd.cpp.fuzz_lab` — LibFuzzer/AFL harness scaffolding, corpus manager, run control, and crash dedupe routed to Pulse/Fault Timeline.
  - `zd.ui.merge_resolver` — Three-Way Merge Conflict Center with per-hunk choices, preview, WAL saves, VCS conflict scan, and confirmed resolve marking.
  - `zd.ui.build_matrix` — Build & Toolchain Matrix Dashboard with dry-run previews, per-cell status/durations/output tails, and JSON export.
  - `zd.quality.triage` — One-click redacted Diagnostic Bundle & Triage covering environment, toolchains, session log tail, Pulse issues, and crash reports.
- Added `tests/batch7_extensions_tests.cpp` (`71/71` checks) covering lifecycle registration, parsers/backends, lease release, WAL round-trips, Pulse routing, and Resolve conflict-free planning.

### Changed
- Registered all 8 Batch 7 extensions in Foundry manifests/builtin registration, the Resolve conflict plan, `OperationCoordinator` lease coordination, Pulse notifications/deep-link redirects, the `View` menu, and the Unified Command Palette; total registered extensions grew from **55 → 63** and CTest expanded to **29/29** suites.
- Bumped all version strings cleanly to **`0.5.0`** (`CMakeLists.txt`, `src/core/version.hpp` including the `v0.5` short-version fallback, `vcpkg.json`, `installer/zd_installer.{cpp,rc}`, `scripts/pack-installer.ps1`, `.github/workflows/release-package.yml`).

## [0.4.2] - 2026-12-27

### Added
- Added **spdlog** (`1.17.0`, MIT via vcpkg) and **{fmt}** (`12.2.0`, MIT via vcpkg) as the structured logging backend, with full attributions in `THIRD_PARTY_NOTICES.md`, `THIRD_PARTY_LICENSES.md`, and `README.md`.
- Added `zd::logging::SessionLog` and process bootstrap logging (`src/logging/logger.{hpp,cpp}`), backed by spdlog file sinks and JSONL formatting, wired into `zd::events::EventHub` and startup diagnostics.
- Added startup diagnostics publishing for extension load issues, toolchain/compiler detection gaps, Resolve plan conflicts, and Lua/WASM plugin load failures into the notification centre with click-to-redirect actions.
- Added the one-time extension load summary notification (`"N extensions loaded"` with disabled/blocked counts) on IDE startup.

### Changed
- Reworked Pulse session logging to flow through spdlog with flush-on-write, resilient error handling, and full redirect metadata (`resourceFile`, `resourceLine`, `actions`, `acknowledged`, `resolved`) per record; session log failures raise a clickable `SESSION_LOG_OPEN_FAILED` warning instead of failing silently.
- Notification centre now keeps only Warning/Error/Critical issues and forced summaries; Info/Success notes are written only to the per-session log, while issue notifications remain click-to-redirect into the affected editor line, file, or tool panel (including logging diagnostics to the Log Viewer).
- Hardened extension management, sidecar conflict analysis (`sidecar/zd-resolve`), resolver lease coordination, toolchain inventory parsing, Lua/WASM plugin hosting, and the Log Viewer for malformed manifests, invalid JSON, bounded numeric parsing, and safe resource ownership.
- Bumped all version strings cleanly to **`0.4.2`** (`CMakeLists.txt`, `src/core/version.hpp`, `vcpkg.json`, `installer/zd_installer.{cpp,rc}`, `scripts/pack-installer.ps1`, `.github/workflows/release-package.yml`).

### Fixed
- Fixed logging and notification routing gaps so warnings, errors, missing compilers/toolchains, extension failures, and Resolve conflicts are surfaced immediately while routine notes stay in the per-session log.
- Fixed extension manager diagnostics and conflict reporting edge cases, and added regression coverage across `pulse_foundry_tests`, `plugin_host_tests`, extension suites, and related tests.

## [0.4.1] - 2026-12-27

### Added
- Opt-in per-workspace trust prompt gating Lua plugin loading, automation pipelines, and environment profiles, with persisted trust decisions per workspace.

### Fixed
- Hardened security and stability across the audit surface: fail-closed updater SHA-256/Authenticode verification, HTTPS-only redirects with auth-header stripping, licensing clock-rollback protection, shell-free process capture, canonical path/symlink containment, bounded numeric parsing, modal input gating, read-only preview buffers, minimap/scratchpad/PR diff state, and CRLF hunk revert.
- Fixed C/C++ struct layout analyzer field offset accumulation so `totalSize`, padding totals, and optimal reorder savings are accurate.
- Implemented POSIX process capture and terminal session backend, fixed mission-runner absolute path validation, and made CI tests environment-aware for Ubuntu CI.
- Fixed the release publishing job to checkout the repository so `CHANGELOG.md` is available for the GitHub Release body.
- Fixed release artifact verification to accept the project's self-signed code-signing certificate only when its signature is intact, valid, and matches the pinned thumbprint derived from the workflow PFX.

### Changed
- Unified all product-owned source, script, plugin, sidecar, and documentation license headers/banners to **Proprietary — All Rights Reserved** (`Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse)`); third-party open-source/copyleft acknowledgements remain under their own licenses.
- Bumped all version strings cleanly to **`0.4.1`** (`CMakeLists.txt`, `src/core/version.hpp`, `vcpkg.json`, `installer/zd_installer.{cpp,rc}`, `scripts/pack-installer.ps1`, `.github/workflows/release-package.yml`).

## [0.4.0] - 2026-12-27

### Added
- **Flagship Autonomous & Spatial Extensions**:
  - **Autonomous Agent Worktree Mission Runner (`zd.ai.missions`)**: isolated `jj`/Git worktree → AI edit (`<<<FILE:...>>>` / JSON fallback) → `cmake --build` → `ctest` → self-heal rounds with cooperative cancel, safe path enforcement, multi-file Diff Canvas review, atomic WAL apply, worktree discard, and persistent `.zerodeaths/missions.json` audit log.
  - **Interactive Architecture & Runtime Map (`zd.ui.arch_map`)**: full `ImDrawList` spatial canvas inside the main editor cavity with 4 lenses (`Architecture`, `Call & Symbol`, `Blast-Radius / Churn`, `Live Debug / Trace`), zoom/pan, draggable nodes, crimson cycle edges, BFS neighborhood highlight, heat halos, overview minimap, SVG/Mermaid WAL export, and right-click cross-links into Mission Runner, Diff Canvas, and `file:line`.
- **Power Tools Extension Batch (4 Extensions)**:
  - **Interactive Memory & Register Inspector (`zd.debug.mem_regs`)**: live DAP `memory read`/`register read` evaluation + offline dump paste, byte-diff & register-delta highlighting, little-endian scalar decoder (`u8/u16/u32/i32/u64/f32/f64`), and WAL-saved pinned watches.
  - **Fault Timeline & Self-Heal Fixer (`zd.quality.fault_timeline`)**: ASan/UBSan/TSan/MSan/SEH/LLDB crash log classifier, signature deduplication, click-to-jump `file:line`, and one-click **`Launch Fix Mission`** straight into `zd.ai.missions`.
  - **C++ Header Optimizer & PCH/Unity Studio (`zd.cpp.build_opt`)**: workspace include fan-in scanner under `SharedRead` lease, heavy public header warnings, Unity build group advisor (`>= 3` TUs/dir), clipboard snippet, and atomic WAL write to `cmake/zd_pch.cmake`.
  - **Multi-Step Automation Pipelines (`zd.tasks.pipelines`)**: sequential task runner with 3 built-in presets, add/reorder/delete step builder, `stopOnError`, cooperative cancel, per-step exit code/duration/output tail, and WAL persistence.
- **Six-Pack Extension Batch (3 Functional + 3 UI Extensions)**:
  - **SQLite & Local Database Browser (`zd.db.sqlite_browser`)**: pure C++ 100-byte SQLite3 header parser, schema & SQL query execution via `sqlite3 -readonly -json`, tabular grid, and atomic WAL CSV export.
  - **Local Network, Port & Socket Monitor (`zd.net.socket_monitor`)**: live TCP/UDP socket enumeration with PID-to-process resolution, dev-server port highlighting, listening/dev-port filters, and atomic WAL JSON snapshot export.
  - **Git/JJ File History & Commit Diff (`zd.vcs.diff_history`)**: file/repo commit log browser, A/B commit selector, unified patch preview, direct open in inline **Diff Canvas**, and atomic WAL `.patch` export.
  - **Shader Lab (`zd.ui.shader_preview`)**: GLSL/HLSL uniform, input/output, and entry-point extractor, syntax & optional `glslangValidator`/`dxc` validation, animated procedural uniform preview, and atomic WAL preset export.
  - **C/C++ Struct Padding & Memory Layout Visualizer (`zd.ui.struct_layout`)**: natural & `#pragma pack(N)` offset calculator, interactive 64B cache-line byte grid with padding tooltips, and optimal field reordering snippet.
  - **Trace & Flamegraph Viewer (`zd.ui.profiler_flame`)**: Chrome Trace JSON, Clang `-ftime-trace`, and CSV span parser with interactive `ImDrawList` flamegraph, hover self/total time tooltips, hotspot table, and atomic WAL CSV export.

### Changed
- Bumped all version strings cleanly to **`0.4.0`** (`CMakeLists.txt`, `src/core/version.hpp`, `vcpkg.json`, `installer/zd_installer.{cpp,rc}`, `scripts/pack-installer.ps1`, `.github/workflows/release-package.yml`).
- Total registered extensions grew from **43 → 55**, all verified live via `zd-resolve.exe` (`valid=True`, `0` conflicts, `0` cycles).
- Expanded CTest suite to **28/28** passing suites (added `zerodeaths_mission_runner_tests`, `zerodeaths_arch_map_tests`, `zerodeaths_power_tools_tests`, and `zerodeaths_six_pack_tests`).

## [0.3.0] - 2026-12-26

### Added
- **Live Lua Plugin Host Enabled by Default (`ZD_ENABLE_LUA=ON`)**:
  - Added `lua` (`5.5.0`, MIT via `vcpkg`) and `liblua5.4-dev` (Ubuntu CI) with full MIT attribution in `THIRD_PARTY_NOTICES.md`.
  - Auto-loads discovered `.lua` plugins on workspace open, emits `onProjectOpen` & `onBuildComplete` lifecycle hooks, reports load failures to Pulse (`LUA_LOAD_ERROR`), and exposes **`Reload`** + **`Lua Logs`** in Foundry & Resolve.
  - Fixed per-instance `LuaHostContext` ownership (replaces static context), added `zd.version()` and `reset()`, and added live execution unit tests (`tests/plugin_host_tests.cpp`).
- **Ned Canvas LSP & Inline AI Ghost-Text Completion (`src/ai/ghost_completer.{hpp,cpp}`, `src/ui/ide_shell_lsp_ghost.cpp`)**:
  - Wired real **`F12`** Go to Definition, **`Shift+F12`** Find All References, **`Ctrl+I`** Symbol Hover Info, and Restart Language Server directly to Ned's `workbench_.lspClient` (zero patches to `third_party/ned`).
  - Added **`F2`** workspace-wide whole-word Symbol Rename modal with match preview, `OperationCoordinator` exclusive-write lease, atomic WAL saves, and caret-preserving reload.
  - Added **`Alt+\`** debounced inline AI Ghost-Text Completion routed through `ModelRouter::selectForTask(InlineCompletion)` + `SecretVault` API keys/endpoints, rendered at Ned's exact caret coordinates (`Tab` accept, `Esc` dismiss, auto-clears on caret move).
- **Auto-Updater Integrity & Crash Diagnostics**:
  - `AutoUpdater` now fetches release `SHA256SUMS.txt`, computes Windows CNG `BCrypt` SHA-256 digests, and verifies Windows Authenticode signatures (`WinVerifyTrust` + pinned publisher thumbprint), rejecting tampered/corrupted downloads.
  - Added `CrashReporter` (`src/core/crash_reporter.{hpp,cpp}`): Windows SEH minidump / POSIX signal handlers and **`Help -> Export Diagnostics Bundle...`** (redacting API keys, tokens, passwords, and license keys).
- **Workflow, Explorer & Debugger Ergonomics**:
  - Added Explorer right-click **`Rename...`**, **`Duplicate`** (atomic WAL save), and **`Delete...`** (pre-delete WAL backup + lease guard).
  - Added inline **Watch Expressions**, conditional breakpoint tooltips, and **`View Disasm (-S -O2)`** in the Debug sidebar.
  - Added `McpRouter::registerIntelligenceTools` (live merged diagnostics, CTest results, workspace summary), ACP `session/cancel` (**`Cancel Turn`** button), and one-click **`Isolate`** Agent worktree launcher.
- **Single-Source Version Macro (`src/core/version.hpp`) & Hardened CI**:
  - Centralized `ZD_APP_VERSION` / `ZD_APP_VERSION_SHORT` from CMake `PROJECT_VERSION` across updater, licensing, crash reporter, MCP/ACP, Lua `zd.version()`, title bar, status bar, and About modal.
  - Added `vcpkg-overlay-ports/fontconfig/` (4 verified mirrors for `fontconfig-2.17.1.tar.xz`), `actions/cache@v4` for both `vcpkg` and Cargo, `rust-sidecars` CI job, and strict Linux CI build (`linux-build-check` with `USE_AUTH_NEGOTIATE=OFF`).
  - Added `vcpkg.json` SHA-256 auto-reinstall stamp in `scripts/build.ps1` and config-matched Rust sidecar staging in `CMakeLists.txt`.

### Changed
- Extracted `1,256` lines from `src/ui/ide_shell.cpp` into `src/ui/ide_shell_pulse_palette.cpp` (`10,491 → 9,235` lines).
- Clamped **28 modals** via `shell_internal::clampModalSize(...)` to prevent overflow on 1280×720 and `1.42x–1.85x` UI scale.
- Updated stale `Apache-2.0` labels in `THIRD_PARTY_NOTICES.md` and `ide_panels.cpp` to reflect the proprietary `LICENSE`.
- Added `-SkipSmokeLaunch` PE header verification + Authenticode check in `scripts/verify-dist.ps1` for headless CI runners.
- Added `zerodeaths_hardening_suite_tests`, `zerodeaths_lsp_ghost_tests`, and `zerodeaths_plugin_host_tests` (**24/24** CTest suites passing).

## [0.2.0] - 2026-12-26

### Added
- **Side-by-Side Live Markdown & Redmine Textile Preview (`src/docs/doc_preview.{hpp,cpp}`, `src/ui/ide_shell_live_preview.cpp`)**:
  - Real-time 50/50 split preview driven by Ned's live unsaved buffer (`EditorApi::text()`) with word-wrapping inline spans, scaled headings, bordered tables, code cards, blockquotes, clickable links, task checkboxes, and synced scroll toggle.
  - Format-gated strictly to `.md`/`.markdown`/`.mdx` (Markdown) and `.textile` (Redmine Textile).
- **Context-Aware Right-Click Menus & Format-Gated Run**:
  - Added full right-click context menu directly inside the **Editor canvas** (alongside Explorer rows) with `Undo`/`Redo`/`Cut`/`Copy`/`Paste`/`Select All`, `Go to Definition (F12)`, `Find References (Shift+F12)`, `Rename Symbol (F2)`, `Quick Fix (Ctrl+.)`, `Bookmark Current Line`, `Open in Hex Viewer`, `Format`, `Lint`, `View Git Diff`, `Open Terminal Here`, `Copy Path`, and `Reveal in File Explorer`.
  - Single-file **Run / Debug** actions appear **only** for C/C++ and installed supported runnable formats (hidden for unsupported files).
- **Workspace Context Auto-Restore & Unsaved-Changes Safety**:
  - Added `GlobalSessionState` (`%LOCALAPPDATA%\ZeroDeaths\session.json`) to auto-reopen the last workspace, active file, open tabs, caret position, UI/font scale, and live preview pane.
  - Added **Save / Discard / Cancel** safety prompts on **IDE Exit** (window close, title-bar X, `File -> Exit`) and **closing modified tabs** (via build-time `cmake/brand_ned.cmake` hook, keeping `third_party/ned` pristine). AI auto-saved edits matching disk do not trigger warnings.
- **Individual Diff Hunk Accept / Reject & `zd-ai` Reasoning Streaming**:
  - Split/Inline Diff Canvas now supports per-hunk **`Accept Hunk`** and **`Reject Hunk`** (atomic WAL-backed revert under bounded `OperationCoordinator` lease).
  - `zd-ai` now streams `ChatStreamEvent::ReasoningChunk` into the pinned minimizable **Reasoning** bubble.
- **UI Scaling, Packaging Completeness & Windows One-Command Install**:
  - Added live **UI & Font Scale** slider (`1.00x - 1.85x`) in Settings, persisted globally; enlarged default font/button/tab/titlebar/rail sizing while slightly reducing the Pulse notification icon.
  - Bundled missing Ned runtime assets (`resources/config/`, `resources/fonts/` sans redundant 48 MB emoji fallbacks, `resources/icons/*.svg`) and fixed `exeDir`-first resolution for `zd-ai.exe`, `zd-resolve.exe`, `extensions/`, `plugins/`, and `LICENSE`.
  - Added `scripts/install.ps1` one-command Windows installer (`irm | iex` / `curl.exe`, SHA-256 verification, update-aware `/UPDATE` mode, `-Portable` option), wired into `pack-installer.ps1` and the release workflow.
  - Added optional **"Open with Zero Deaths"** Explorer context-menu integration (HKCU, zero admin) to the standalone SFX installer and clarified the Win11 Pin-to-Taskbar note.
  - Added Authenticode self-signed code-signing scripts (`scripts/setup-codesign.ps1`, `scripts/sign-binaries.ps1`), public cert (`resources/signing/indoctrinatedrecluse.cer`), Authenticode-aware `ZDSETUP1` SFX footer detection, `scripts/verify-dist.ps1`, and CI signing for **both** the portable ZIP binaries and the final Setup EXE.
  - Stylized `README.md` with Getting Started first, one-command install instructions, and clickable tech-tag badges.

### Changed
- Split ~1,055 lines out of `src/ui/ide_shell.cpp` into focused translation units (`ide_shell_diff_canvas.cpp`, `ide_shell_licensing_updater.cpp`, `ide_shell_live_preview.cpp`, `ide_shell_internal.hpp`) for faster incremental builds.
- Fixed untitled-tab close sentinel handling and Redmine Textile trailing punctuation trimming on links.
- Added MSVC `/bigobj` flag for Debug builds of `ide_shell.cpp` (`C1128`).

## [0.1.0] - 2026-12-26

### Added
- **Licensing & Extension Gating (`src/licensing/license_manager.{hpp,cpp}`)**:
  - Full integration with **Licensor** (`https://licensor-h5zdysrkqa-uc.a.run.app`, product `zero-deaths`).
  - Stable SHA-256 hardware fingerprint (**HWID**) node-locking via Windows CNG + `MachineGuid`.
  - Tier rules: **`ADM-`** (username + HWID, no password required), **`DEV-`** / **`USER-`** (username + password + HWID verified), and persistent **60-day Trial** fallback.
  - DPAPI-encrypted Windows Registry persistence (`HKCU\Software\ZeroDeaths\License`) surviving uninstalls, reinstalls, and updates.
  - Stylized tier badges (**Trial → USER → DEV → ADMIN**) in both the title bar and `Help -> License`.
  - Dynamic runtime gating of UI studios & paid extensions while keeping core editor, build, debug, VCS core, terminal/TUI, **all language support & snippets**, docs, keybinds, Foundry/Resolve, and Pulse unlocked in Trial.
- **Proprietary License & About Refresh**:
  - Updated `LICENSE` to All Rights Reserved © 2026 **Abhishek Mitra (`indoctrinatedrecluse`)** (`abmitra1999@gmail.com`) with full third-party open-source acknowledgements.
  - Updated `Help -> About` with author, GitHub (`https://github.com/indoctrinatedrecluse/`), portfolio (`https://portfolio-flutter-78bcf.web.app/`), and a minimizable License & Third-Party Notices section.
- **Polyglot Language Pack (`zd.languages.pack`)**:
  - Added 26 common and uncommon languages (C, C++, Rust, Zig, Nim, Go, Python, JS, TS, C#, Java, Kotlin, Swift, Lua, Ruby, PHP, Haskell, OCaml, Elixir, Erlang, Julia, Dart, Assembly, GLSL/HLSL, SQL, PowerShell/Shell) with compiler/runtime probing, starter snippets, Command Palette actions, and Foundry/Resolve registration — 100% free in Trial.
- **Theme-Consistent Auto-Updater (`src/updater/auto_updater.{hpp,cpp}`)**:
  - Checks GitHub Releases once on launch and manually via `Help -> Check for Updates`.
  - Renders Markdown release notes, shows version transition (`x -> y`), live `libcurl` download progress meter, silent update launch auto-detecting existing install dir, and temp file cleanup.
- **Theme-Consistent Windows Installer & Portable Build**:
  - Native Win32 GUI installer (`installer/zd_installer.cpp`) with Zero Deaths icon, zero visible console window, custom install directory (auto-detected on update), Desktop shortcut, Start Menu shortcut, Pin to Taskbar (unchecked by default), Launch after install, and proper Control Panel uninstall registration (preserving license & API key vault registry entries).
  - Tag-push GitHub Release workflow (`.github/workflows/release-package.yml` triggered on `v*` tags).
- **AI Chat Suite, Diff Canvas & Studio Extensions**:
  - Left-pane bubbly AI Chat, Antigravity ACP client (`Turbo` mode), Qoder & Copilot CLI wrappers, DPAPI encrypted API Keys Vault, workspace-scoped chat history with oldest-half truncation, auto-save on AI file edits, and lenient loop step safeguard ceiling.
  - Full editor-canvas **`Split` / `Inline` Diff Review** with intra-line highlights and AI Run Summary **`Review`** total diff.
  - **43** total extensions registered cleanly across **Foundry**, **Resolve** (`petgraph` + `resolvo`), **`OperationCoordinator`** leases, and **Pulse** (individual dismiss, Clear Acked/All, smart click-to-redirect).
