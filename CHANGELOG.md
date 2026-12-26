# Changelog — Zero Deaths C/C++ IDE

All notable changes to **Zero Deaths** are documented in this file.
Format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and Semantic Versioning.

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
