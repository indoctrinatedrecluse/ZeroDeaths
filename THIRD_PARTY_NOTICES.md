# Third-Party Notices

ZeroDeaths is proprietary software (**All Rights Reserved**, see [LICENSE](LICENSE)). Third-party dependencies listed below remain under their respective open-source licenses.

This file tracks upstream repositories embedded, linked, invoked as external tools, or consulted as architectural references. As dependencies are pinned to specific commits/releases, their exact version tags and full license texts must be recorded here and preserved in distributions.

---

## 1. Embedded / Linked Dependencies (Phase 0)

| Component | Repository | Pinned Commit | License | Notes |
| --- | --- | --- | --- | --- |
| **Ned** | <https://github.com/nealmick/ned> | `2d3e9b53` | MIT | Embedded editor core via `ned_embed` submodule (`third_party/ned`). Retain copyright and MIT permission notice (`third_party/ned/LICENSE`). |
| **Dear ImGui** | <https://github.com/ocornut/imgui> | `ca49eff` | MIT | Docking branch, reused directly from `third_party/ned/lib/imgui`. |
| **ImGui-Terminal** | <https://github.com/nealmick/ImGui-Terminal> | `1a6733b` | **BUSL-1.1** (non-commercial until 2030-04-27 → Apache-2.0) | **License alert:** Not OSI open source until 2030-04-27. Non-commercial use only without a commercial license from Neal Mick. Disable via `-DZD_ENABLE_TERMINAL=OFF` on proprietary/commercial distributions unless a commercial license is obtained (planned replacement: native ConPTY/PTY session manager in Phase 1). |
| **lsp-framework** | <https://github.com/leon-bckl/lsp-framework> | `ded23a93` | MIT | LSP protocol layer via Ned (`third_party/ned/lib/lsp-framework`). |
| **nativefiledialog** | <https://github.com/mlabbe/nativefiledialog> | `67345b80` | Zlib | Native OS file dialogs via Ned (`third_party/ned/lib/nativefiledialog`). |
| **nlohmann/json** | <https://github.com/nlohmann/json> | (via Ned) | MIT | Single-header JSON library reused from `third_party/ned/lib/json.hpp`. |
| **Tree-sitter** | <https://github.com/tree-sitter/tree-sitter> | `c085a772` | MIT | Incremental parser + 18 language grammars integrated via Ned (`third_party/ned/lib/treesitter/`). |
| **libgit2** | <https://github.com/libgit2/libgit2> | `9d5f1bac` | GPL-2.0 with Linking Exception | Safe to link unmodified. Any modifications made to `libgit2` itself must remain under GPL-2.0. |
| **Lua** | <https://www.lua.org> | `5.5.0` (vcpkg) / `5.4.x` (POSIX) | MIT | Embedded plugin scripting runtime enabled via `ZD_ENABLE_LUA=ON` (`src/ext/lua_plugin_host.{hpp,cpp}`). |
| **spdlog** | <https://github.com/gabime/spdlog> | `1.17.0` (vcpkg) | MIT | Resilient per-session JSONL logging backend (`src/logging/logger.{hpp,cpp}`), wrapped by `zd::events::EventHub`. |
| **{fmt}** | <https://github.com/fmtlib/fmt> | `12.2.0` (vcpkg) | MIT | Formatting dependency of spdlog (`spdlog[fmt]`). |

> Transitive `vcpkg` manifest dependencies (`glfw3`, `glew`, `curl`, `freetype`, `fontconfig`, `opengl`, `lua`, `spdlog`, `fmt`, plus `zlib`, `libpng`, `bzip2`, `brotli`, `expat`, `dirent`) carry their own licenses under `build/<preset>/vcpkg_installed/<triplet>/share/*/copyright`.

---

## 2. Planned External Toolchains & Sidecars (Out-of-Process)

| Component | Repository | License | Integration Mode |
| --- | --- | --- | --- |
| **LLVM (`clangd`, Clang Tools, `lldb-dap`, `libFuzzer`)** | <https://github.com/llvm/llvm-project> | Apache-2.0 WITH LLVM-exception | External / bundled CLI binaries |
| **Ninja** | <https://github.com/ninja-build/ninja> | Apache-2.0 | External / bundled build runner |
| **CMake** | <https://gitlab.kitware.com/cmake/cmake> | BSD-3-Clause | External installed dependency |
| **Jujutsu (`jj`)** | <https://github.com/jj-vcs/jj> | Apache-2.0 | Out-of-process VCS sidecar (colocated with Git) |
| **gitoxide** | <https://github.com/GitoxideLabs/gitoxide> | MIT / Apache-2.0 | Optional out-of-process Git sidecar |
| **diffmantic** | <https://github.com/HarshK97/diffmantic> | MIT | External CLI (JSON AST diff) |
| **difftastic** | <https://github.com/Wilfred/difftastic> | MIT | External CLI (syntax diff) |
| **ast-grep** | <https://github.com/ast-grep/ast-grep> | MIT | External CLI (structural search/rewrite) |
| **SCIP** | <https://github.com/sourcegraph/scip> | Apache-2.0 | Symbol index protocol / schema |
| **ACP (`rust-sdk` / spec)** | <https://github.com/agentclientprotocol/rust-sdk> | Apache-2.0 | Agent Client Protocol |
| **llama.cpp** | <https://github.com/ggml-org/llama.cpp> | MIT | Local inference server |
| **Ollama** | <https://github.com/ollama/ollama> | MIT | External local inference API |
| **Tracy** | <https://github.com/wolfpld/tracy> | BSD-3-Clause | Frame profiler / capture integration |
| **Remotery** | <https://github.com/Celtoys/Remotery> | Apache-2.0 | Optional telemetry adapter |
| **sccache** | <https://github.com/mozilla/sccache> | Apache-2.0 | External / bundled compiler cache |
| **mold** | <https://github.com/rui314/mold> | MIT (v2.0+) | External Linux linker |
| **GoogleTest** | <https://github.com/google/googletest> | BSD-3-Clause | Unit test runner adapter |
| **Catch2** | <https://github.com/catchorg/Catch2> | BSL-1.0 | Unit test runner adapter |
| **doctest** | <https://github.com/doctest/doctest> | MIT | Unit test runner adapter |
| **Google Benchmark** | <https://github.com/google/benchmark> | Apache-2.0 | Microbenchmark runner adapter |
| **Sphinx** | <https://github.com/sphinx-doc/sphinx> | BSD-2-Clause | External doc generator CLI |

---

## 3. User-Installed Copyleft / Weak Copyleft Tools (Never Statically Linked)

| Component | Repository | License | Policy |
| --- | --- | --- | --- |
| **Doxygen** | <https://github.com/doxygen/doxygen> | GPL-2.0 | External CLI invocation only |
| **ccache** | <https://github.com/ccache/ccache> | GPL-3.0+ | External CLI invocation only (prefer `sccache`) |
| **AFL++** | <https://github.com/AFLplusplus/AFLplusplus> | AGPL-3.0-or-later / Apache-2.0 | User-installed CLI on Linux/WSL only |
| **Semgrep (CE engine)** | <https://github.com/semgrep/semgrep> | LGPL-2.1 | Optional external CLI invocation only |

---

## 4. Reference / Inspiration Only (No Code Copied)

- **GitButler** (<https://github.com/gitbutlerapp/gitbutler>) — `FSL-1.1-MIT` (UX inspiration only; no source code copied).
- **Zeal** (<https://github.com/zealdocs/zeal>) — `GPL-3.0` (never linked or copied; Dash docset format supported independently).
- **DevDocs** (<https://github.com/freeCodeCamp/devdocs>) — `MPL-2.0`.
- **Zee** (<https://github.com/zee-editor/zee>) — `Apache-2.0`.
- **zgui-editor** (<https://github.com/zortax/zgui-editor>) — `Apache-2.0`.
- **Windows Terminal** (<https://github.com/microsoft/terminal>) — `MIT`.
- **WezTerm** (<https://github.com/wez/wezterm>) — `MIT`.
- **code-assistant** (<https://github.com/stippi/code-assistant>) — `MIT`.
- **tact** (<https://github.com/rust-infra/tact>) — `MIT`.
- **zode** (<https://github.com/ZSeven-W/zode>) — `MIT`.
- **OSS-Fuzz** (<https://github.com/google/oss-fuzz>) — `Apache-2.0`.
- **Luce** (<https://github.com/luce-editor/luce>) — License unverified; audit before any code reuse.
- **WinDbg** — Microsoft proprietary terms; external user-installed tool only.
