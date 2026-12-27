cmake_minimum_required(VERSION 3.21)

project(ZeroDeaths
  VERSION 0.5.0
  DESCRIPTION "ZeroDeaths C/C++ IDE built on Ned, Tree-sitter, clangd, lldb-dap, CMake + Ninja, and colocated jj + Git"
  LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ZeroDeaths feature toggles
option(ZD_ENABLE_TERMINAL "Enable Ned embedded terminal (BUSL-1.1 non-commercial; OFF for proprietary/commercial builds)" OFF)
option(ZD_ENABLE_GIT      "Enable libgit2 integration via Ned" ON)
option(ZD_ENABLE_LSP      "Enable LSP client (clangd) via Ned" ON)
option(ZD_ENABLE_SHADERS  "Enable Ned CRT/postprocess shaders" OFF)
option(ZD_ENABLE_LUA      "Enable Lua 5.4/5.5 plugin host" ON)
option(ZD_ENABLE_EXTISM   "Enable optional Extism WASM plugin host (BSD-3-Clause)" OFF)

# Mirror toggles onto Ned before add_subdirectory
set(NED_ENABLE_TERMINAL ${ZD_ENABLE_TERMINAL} CACHE BOOL "" FORCE)
set(NED_ENABLE_GIT      ${ZD_ENABLE_GIT}      CACHE BOOL "" FORCE)
set(NED_ENABLE_LSP      ${ZD_ENABLE_LSP}      CACHE BOOL "" FORCE)
set(NED_ENABLE_SHADERS  ${ZD_ENABLE_SHADERS}  CACHE BOOL "" FORCE)
set(NED_BUILD_TESTS     OFF                   CACHE BOOL "" FORCE)

set(NED_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ned")
if(NOT EXISTS "${NED_ROOT}/CMakeLists.txt")
  message(FATAL_ERROR
    "Ned submodule not found at ${NED_ROOT}. Run:\n"
    "  git submodule update --init --recursive --depth 1")
endif()

# Platform definitions matching Ned's expectations
if(APPLE)
  add_compile_definitions(PLATFORM_MACOS)
elseif(WIN32)
  add_compile_definitions(
    PLATFORM_WINDOWS
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0601
  )
  if(MSVC)
    if(VCPKG_TARGET_TRIPLET MATCHES "static")
      set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)
    endif()
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS UTF_CPP_CPLUSPLUS=202002L)
    add_compile_options(/Zc:__cplusplus /utf-8 /MP /bigobj)
  endif()
  # Silence libgit2 optional Unix package probes on Windows (libgit2 uses WinHTTP + SSPI + builtin regex)
  set(CMAKE_DISABLE_FIND_PACKAGE_PkgConfig ON CACHE BOOL "" FORCE)
  set(CMAKE_DISABLE_FIND_PACKAGE_OpenSSL   ON CACHE BOOL "" FORCE)
  set(CMAKE_DISABLE_FIND_PACKAGE_PCRE      ON CACHE BOOL "" FORCE)
  set(CMAKE_DISABLE_FIND_PACKAGE_GSSAPI    ON CACHE BOOL "" FORCE)
  set(USE_HTTPS "winhttp" CACHE STRING "" FORCE)
  set(USE_AUTH_NEGOTIATE "sspi" CACHE STRING "" FORCE)
  set(USE_REGEX "builtin" CACHE STRING "" FORCE)
elseif(UNIX)
  add_compile_definitions(PLATFORM_LINUX _GNU_SOURCE _DEFAULT_SOURCE)
  set(CMAKE_DISABLE_FIND_PACKAGE_GSSAPI ON CACHE BOOL "" FORCE)
  set(USE_AUTH_NEGOTIATE "OFF" CACHE STRING "" FORCE)
endif()

# Pull Ned as an embedded subdirectory (no forks or patches to upstream Ned)
add_subdirectory("${NED_ROOT}" "${CMAKE_BINARY_DIR}/third_party/ned")

# Build-time Zero Deaths UI branding on copied TUs (keeps third_party/ned clean on disk)
set(ZD_BRANDED_DIR "${CMAKE_BINARY_DIR}/zd_branded")
set(OUT_DIR "${ZD_BRANDED_DIR}")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/brand_ned.cmake")
if(TARGET ned_embed)
  get_target_property(_ned_embed_srcs ned_embed SOURCES)
  list(FILTER _ned_embed_srcs EXCLUDE REGEX "(^|/)workbench\\.cpp$")
  list(FILTER _ned_embed_srcs EXCLUDE REGEX "(^|/)editor/views/gutter_view\\.cpp$")
  list(APPEND _ned_embed_srcs
    "${ZD_BRANDED_DIR}/workbench.cpp"
    "${ZD_BRANDED_DIR}/gutter_view.cpp"
  )
  set_target_properties(ned_embed PROPERTIES SOURCES "${_ned_embed_srcs}")
  target_include_directories(ned_embed PRIVATE "${NED_ROOT}")
endif()
if(TARGET ned_util)
  get_target_property(_ned_util_srcs ned_util SOURCES)
  list(FILTER _ned_util_srcs EXCLUDE REGEX "(^|/)util/welcome\\.cpp$")
  list(APPEND _ned_util_srcs "${ZD_BRANDED_DIR}/welcome.cpp")
  set_target_properties(ned_util PROPERTIES SOURCES "${_ned_util_srcs}")
  target_include_directories(ned_util PRIVATE "${NED_ROOT}/util")
endif()

# Upstream Ned's CMakeLists.txt calls add_compile_options(/std:c++20) unconditionally
# on MSVC, which breaks C11 targets (error D8016: '/std:c11' and '/std:c++20').
# Scope /std:c++20 strictly to C++ without modifying the submodule.
if(MSVC)
  function(_zd_scope_cxx20_flag dir)
    get_property(_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_t IN LISTS _targets)
      get_target_property(_opts "${_t}" COMPILE_OPTIONS)
      if(_opts)
        list(TRANSFORM _opts REPLACE "^/std:c\\+\\+20$" "$<$<COMPILE_LANGUAGE:CXX>:/std:c++20>")
        set_target_properties("${_t}" PROPERTIES COMPILE_OPTIONS "${_opts}")
      endif()
    endforeach()
    get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    foreach(_sd IN LISTS _subdirs)
      _zd_scope_cxx20_flag("${_sd}")
    endforeach()
  endfunction()
  _zd_scope_cxx20_flag("${NED_ROOT}")
endif()

# Reuse Ned's pinned docking-branch ImGui checkout so both share one ABI
set(ZD_IMGUI_DIR "${NED_ROOT}/lib/imgui")
if(NOT EXISTS "${ZD_IMGUI_DIR}/imgui.h")
  message(FATAL_ERROR
    "Dear ImGui submodule not found at ${ZD_IMGUI_DIR}. Run:\n"
    "  git -C third_party/ned submodule update --init --recursive --depth 1")
endif()

# Ned's embedded mode expects ${CMAKE_SOURCE_DIR}/imgui; attach the exact
# pinned Ned ImGui include dirs to Ned's targets without duplicating sources.
if(TARGET imgui_terminal_widget)
  target_include_directories(imgui_terminal_widget PRIVATE
    "${ZD_IMGUI_DIR}"
    "${ZD_IMGUI_DIR}/backends"
  )
endif()
target_include_directories(ned_util PUBLIC
  "${ZD_IMGUI_DIR}"
  "${ZD_IMGUI_DIR}/backends"
)
target_include_directories(ned_embed PUBLIC
  "${ZD_IMGUI_DIR}"
  "${ZD_IMGUI_DIR}/backends"
)

# ZeroDeaths core services (no ImGui/OpenGL dependency — unit-testable via CTest)
add_library(zerodeaths_core STATIC
  src/ai/acp_session.cpp
  src/ai/chat_history.cpp
  src/ai/ghost_completer.cpp
  src/ai/http_client.cpp
  src/ai/mcp_router.cpp
  src/ai/model_router.cpp
  src/ai/secret_vault.cpp
  src/build/cmake_project_provider.cpp
  src/build/extra_providers.cpp
  src/core/crash_reporter.cpp
  src/core/ide_state.cpp
  src/cpp/cpp_tools.cpp
  src/debug/dap_client.cpp
  src/diff/diff_engine.cpp
  src/docs/doc_preview.cpp
  src/events/event_hub.cpp
  src/ext/lua_plugin_host.cpp
  src/ext/plugin_registry.cpp
  src/extensions/abi_guard.cpp
  src/extensions/actions_studio.cpp
  src/extensions/ai_chat_suite.cpp
  src/extensions/architecture_map.cpp
  src/extensions/bench_tracker.cpp
  src/extensions/binary_size_analyzer.cpp
  src/extensions/bookmark_manager.cpp
  src/extensions/breadcrumbs.cpp
  src/extensions/build_matrix.cpp
  src/extensions/build_optimizer.cpp
  src/extensions/clipboard_ring.cpp
  src/extensions/cmake_graph.cpp
  src/extensions/code_minimap.cpp
  src/extensions/compiler_explorer.cpp
  src/extensions/coverage.cpp
  src/extensions/crashdump_analyzer.cpp
  src/extensions/dep_matrix.cpp
  src/extensions/diff_history.cpp
  src/extensions/doc_generator.cpp
  src/extensions/docs_browser.cpp
  src/extensions/env_profiles.cpp
  src/extensions/extension_manager.cpp
  src/extensions/fault_timeline.cpp
  src/extensions/file_timeline.cpp
  src/extensions/format_studio.cpp
  src/extensions/fuzz_lab.cpp
  src/extensions/git_heatmap.cpp
  src/extensions/hex_viewer.cpp
  src/extensions/include_manager.cpp
  src/extensions/issues_tracker.cpp
  src/extensions/keybind_manager.cpp
  src/extensions/language_pack.cpp
  src/extensions/layout_presets.cpp
  src/extensions/license_checker.cpp
  src/extensions/log_viewer.cpp
  src/extensions/mem_regs_inspector.cpp
  src/extensions/merge_resolver.cpp
  src/extensions/mission_runner.cpp
  src/extensions/package_bridge.cpp
  src/extensions/pipeline_runner.cpp
  src/extensions/preprocessor.cpp
  src/extensions/pr_studio.cpp
  src/extensions/profiler_flame.cpp
  src/extensions/project_health.cpp
  src/extensions/regex_lab.cpp
  src/extensions/rest_client.cpp
  src/extensions/scratchpad.cpp
  src/extensions/shader_preview.cpp
  src/extensions/snippet_manager.cpp
  src/extensions/socket_monitor.cpp
  src/extensions/sqlite_browser.cpp
  src/extensions/static_analysis.cpp
  src/extensions/struct_layout.cpp
  src/extensions/symbol_inspector.cpp
  src/extensions/task_runner.cpp
  src/extensions/telemetry_strip.cpp
  src/extensions/test_adapters.cpp
  src/extensions/theme_studio.cpp
  src/extensions/todo_scanner.cpp
  src/extensions/triage.cpp
  src/extensions/wasm_extension_host.cpp
  src/extensions/workspace_hud.cpp
  src/extras/extras_toolkit.cpp
  src/intel/ast_grep_client.cpp
  src/intel/scip_index.cpp
  src/licensing/license_manager.cpp
  src/logging/logger.cpp
  src/lsp/clangd_bridge.cpp
  src/preservation/preservation_service.cpp
  src/process/ansi_parser.cpp
  src/process/session_manager.cpp
  src/process/terminal_screen.cpp
  src/quality/quality_tools.cpp
  src/resolver/operation_coordinator.cpp
  src/search/workspace_search.cpp
  src/toolchains/inventory.cpp
  src/updater/auto_updater.cpp
  src/vcs/workspace_manager.cpp
)
target_include_directories(zerodeaths_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${NED_ROOT}/lib" # json.hpp (nlohmann/json, MIT)
)
target_compile_definitions(zerodeaths_core PUBLIC
  ZD_APP_VERSION="${PROJECT_VERSION}"
  ZD_APP_VERSION_SHORT="v${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}"
)
find_package(CURL REQUIRED)
find_package(spdlog CONFIG REQUIRED)
target_link_libraries(zerodeaths_core PUBLIC
  CURL::libcurl
  spdlog::spdlog
)
if(WIN32 AND VCPKG_TARGET_TRIPLET MATCHES "static")
  target_compile_definitions(zerodeaths_core PUBLIC CURL_STATICLIB)
endif()
if(WIN32)
  target_link_libraries(zerodeaths_core PUBLIC crypt32 advapi32 bcrypt wintrust)
endif()
if(ZD_ENABLE_LUA)
  find_package(Lua REQUIRED)
  target_compile_definitions(zerodeaths_core PUBLIC ZD_ENABLE_LUA=1)
  target_include_directories(zerodeaths_core PRIVATE ${LUA_INCLUDE_DIR})
  target_link_libraries(zerodeaths_core PUBLIC ${LUA_LIBRARIES})
endif()
if(ZD_ENABLE_EXTISM)
  find_package(extism-cpp REQUIRED)
  target_compile_definitions(zerodeaths_core PUBLIC ZD_ENABLE_EXTISM=1)
  target_link_libraries(zerodeaths_core PUBLIC extism-cpp)
endif()

# Windows application icon (custom skull emblem) + VERSIONINFO
set(ZD_WINDOWS_RESOURCES)
if(WIN32)
  set(ZD_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/zerodeaths.ico")
  file(TO_CMAKE_PATH "${ZD_ICON_PATH}" ZD_ICON_PATH)
  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/windows/zerodeaths.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/zerodeaths.rc"
    @ONLY
  )
  set(ZD_WINDOWS_RESOURCES "${CMAKE_CURRENT_BINARY_DIR}/zerodeaths.rc")
endif()

# Host executable
add_executable(ZeroDeaths
  src/main.cpp
  src/ui/ai_agent_panel.cpp
  src/ui/extras_panel.cpp
  src/ui/ide_panels.cpp
  src/ui/ide_shell.cpp
  src/ui/ide_shell_arch_map.cpp
  src/ui/ide_shell_batch7.cpp
  src/ui/ide_shell_diff_canvas.cpp
  src/ui/ide_shell_licensing_updater.cpp
  src/ui/ide_shell_live_preview.cpp
  src/ui/ide_shell_lsp_ghost.cpp
  src/ui/ide_shell_missions.cpp
  src/ui/ide_shell_power_tools.cpp
  src/ui/ide_shell_pulse_palette.cpp
  src/ui/ide_shell_six_pack.cpp
  src/ui/quality_intel_panel.cpp
  src/ui/skull_icons.cpp
  src/ui/theme.cpp
  src/ui/vcs_studio_panel.cpp
  src/ui/welcome_screen.cpp
  ${ZD_WINDOWS_RESOURCES}
  "${ZD_IMGUI_DIR}/imgui.cpp"
  "${ZD_IMGUI_DIR}/imgui_draw.cpp"
  "${ZD_IMGUI_DIR}/imgui_tables.cpp"
  "${ZD_IMGUI_DIR}/imgui_widgets.cpp"
  "${ZD_IMGUI_DIR}/backends/imgui_impl_glfw.cpp"
  "${ZD_IMGUI_DIR}/backends/imgui_impl_opengl3.cpp"
  "${ZD_IMGUI_DIR}/misc/freetype/imgui_freetype.cpp"
)

target_include_directories(ZeroDeaths PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${NED_ROOT}/lib" # stb_image.h (implementation lives in welcome.cpp)
  "${ZD_IMGUI_DIR}"
  "${ZD_IMGUI_DIR}/backends"
)

add_custom_command(TARGET ZeroDeaths POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ZeroDeaths>/resources/icons"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/zerodeaths.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/zerodeaths-512.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/zerodeaths-32.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/zerodeaths-16.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/zerodeaths.ico"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/terminal.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/terminal-hover.svg"
    "$<TARGET_FILE_DIR:ZeroDeaths>/resources/icons"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/zerodeaths.png"
    "$<TARGET_FILE_DIR:ZeroDeaths>/resources/icons/ned.png"
  COMMENT "Staging Zero Deaths skull icons next to ZeroDeaths.exe"
)

# Ensure Tree-sitter syntax highlighting queries are always staged next to ZeroDeaths.exe
if(EXISTS "${NED_ROOT}/editor/services/highlight/queries")
  add_custom_command(TARGET ZeroDeaths POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${NED_ROOT}/editor/services/highlight/queries"
      "$<TARGET_FILE_DIR:ZeroDeaths>/queries"
    COMMENT "Staging Tree-sitter highlight queries next to ZeroDeaths.exe"
  )
endif()

# Optional staging of the Rust ACP/genai companion sidecar (sidecar/zd-ai) if already built
if(WIN32)
  set(_zd_ai_bin_name "zd-ai.exe")
else()
  set(_zd_ai_bin_name "zd-ai")
endif()
set(_zd_ai_sidecar_rel "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/release/${_zd_ai_bin_name}")
set(_zd_ai_sidecar_dbg "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/debug/${_zd_ai_bin_name}")
# Stage the matching-configuration Rust sidecar; never fall back to a debug binary in Release builds.
set(_zd_prefer_dbg OFF)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(_zd_prefer_dbg ON)
endif()

if(_zd_prefer_dbg)
  if(EXISTS "${_zd_ai_sidecar_dbg}")
    add_custom_command(TARGET ZeroDeaths POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_zd_ai_sidecar_dbg}" "$<TARGET_FILE_DIR:ZeroDeaths>/${_zd_ai_bin_name}"
      COMMENT "Staging zd-ai (debug) sidecar next to ZeroDeaths.exe"
    )
  elseif(EXISTS "${_zd_ai_sidecar_rel}")
    message(WARNING "ZeroDeaths: zd-ai debug binary not found; staging release sidecar for Debug build.")
    add_custom_command(TARGET ZeroDeaths POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_zd_ai_sidecar_rel}" "$<TARGET_FILE_DIR:ZeroDeaths>/${_zd_ai_bin_name}"
      COMMENT "Staging zd-ai (release for debug build) sidecar next to ZeroDeaths.exe"
    )
  else()
    message(WARNING "ZeroDeaths: zd-ai sidecar not built; ACP/AI features will be unavailable until cargo build runs.")
  endif()
elseif(EXISTS "${_zd_ai_sidecar_rel}")
  add_custom_command(TARGET ZeroDeaths POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_zd_ai_sidecar_rel}" "$<TARGET_FILE_DIR:ZeroDeaths>/${_zd_ai_bin_name}"
    COMMENT "Staging zd-ai (release) sidecar next to ZeroDeaths.exe"
  )
else()
  message(WARNING "ZeroDeaths: zd-ai release sidecar not found; not staging a mismatched debug binary.")
endif()

# Optional staging of the Rust petgraph conflict-resolution sidecar (sidecar/zd-resolve)
if(WIN32)
  set(_zd_res_bin_name "zd-resolve.exe")
else()
  set(_zd_res_bin_name "zd-resolve")
endif()
set(_zd_res_sidecar_rel "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/release/${_zd_res_bin_name}")
set(_zd_res_sidecar_dbg "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/debug/${_zd_res_bin_name}")
if(_zd_prefer_dbg)
  if(EXISTS "${_zd_res_sidecar_dbg}")
    add_custom_command(TARGET ZeroDeaths POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_zd_res_sidecar_dbg}" "$<TARGET_FILE_DIR:ZeroDeaths>/${_zd_res_bin_name}"
      COMMENT "Staging zd-resolve (debug) sidecar next to ZeroDeaths.exe"
    )
  elseif(EXISTS "${_zd_res_sidecar_rel}")
    message(WARNING "ZeroDeaths: zd-resolve debug binary not found; staging release sidecar for Debug build.")
    add_custom_command(TARGET ZeroDeaths POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_zd_res_sidecar_rel}" "$<TARGET_FILE_DIR:ZeroDeaths>/${_zd_res_bin_name}"
      COMMENT "Staging zd-resolve (release for debug build) sidecar next to ZeroDeaths.exe"
    )
  else()
    message(WARNING "ZeroDeaths: zd-resolve sidecar not built; conflict analysis will be unavailable until cargo build runs.")
  endif()
elseif(EXISTS "${_zd_res_sidecar_rel}")
  add_custom_command(TARGET ZeroDeaths POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_zd_res_sidecar_rel}" "$<TARGET_FILE_DIR:ZeroDeaths>/${_zd_res_bin_name}"
    COMMENT "Staging zd-resolve (release) sidecar next to ZeroDeaths.exe"
  )
else()
  message(WARNING "ZeroDeaths: zd-resolve release sidecar not found; not staging a mismatched debug binary.")
endif()

target_link_libraries(ZeroDeaths PRIVATE
  zerodeaths_core
  ned_embed
)

option(ZD_BUILD_TESTS "Build ZeroDeaths unit tests" ON)
if(ZD_BUILD_TESTS)
  enable_testing()
  add_executable(zerodeaths_phase1_tests tests/phase1_tests.cpp)
  target_link_libraries(zerodeaths_phase1_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_phase1_tests COMMAND zerodeaths_phase1_tests)

  add_executable(zerodeaths_phase2_tests tests/phase2_tests.cpp)
  target_link_libraries(zerodeaths_phase2_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_phase2_tests COMMAND zerodeaths_phase2_tests)

  add_executable(zerodeaths_phase3_tests tests/phase3_tests.cpp)
  target_link_libraries(zerodeaths_phase3_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_phase3_tests COMMAND zerodeaths_phase3_tests)

  add_executable(zerodeaths_phase4_tests tests/phase4_tests.cpp)
  target_link_libraries(zerodeaths_phase4_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_phase4_tests COMMAND zerodeaths_phase4_tests)

  add_executable(zerodeaths_phase5_tests tests/phase5_tests.cpp)
  target_link_libraries(zerodeaths_phase5_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_phase5_tests COMMAND zerodeaths_phase5_tests)

  add_executable(zerodeaths_hardening_tests tests/hardening_tests.cpp)
  target_link_libraries(zerodeaths_hardening_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_hardening_tests COMMAND zerodeaths_hardening_tests)

  add_executable(zerodeaths_debug_tests tests/debug_tests.cpp)
  target_link_libraries(zerodeaths_debug_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_debug_tests COMMAND zerodeaths_debug_tests)

  add_executable(zerodeaths_milestone_tests tests/milestone_tests.cpp)
  target_link_libraries(zerodeaths_milestone_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_milestone_tests COMMAND zerodeaths_milestone_tests)

  add_executable(zerodeaths_workflow_tests tests/workflow_tests.cpp)
  target_link_libraries(zerodeaths_workflow_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_workflow_tests COMMAND zerodeaths_workflow_tests)

  add_executable(zerodeaths_bundle_a_tests tests/bundle_a_tests.cpp)
  target_link_libraries(zerodeaths_bundle_a_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_bundle_a_tests COMMAND zerodeaths_bundle_a_tests)

  add_executable(zerodeaths_pulse_foundry_tests tests/pulse_foundry_tests.cpp)
  target_link_libraries(zerodeaths_pulse_foundry_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_pulse_foundry_tests COMMAND zerodeaths_pulse_foundry_tests)

  add_executable(zerodeaths_ide_features_tests tests/ide_features_tests.cpp)
  target_link_libraries(zerodeaths_ide_features_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_ide_features_tests COMMAND zerodeaths_ide_features_tests)

  add_executable(zerodeaths_batch1_extensions_tests tests/batch1_extensions_tests.cpp)
  target_link_libraries(zerodeaths_batch1_extensions_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_batch1_extensions_tests COMMAND zerodeaths_batch1_extensions_tests)

  add_executable(zerodeaths_batch2_extensions_tests tests/batch2_extensions_tests.cpp)
  target_link_libraries(zerodeaths_batch2_extensions_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_batch2_extensions_tests COMMAND zerodeaths_batch2_extensions_tests)

  add_executable(zerodeaths_batch3_extensions_tests tests/batch3_extensions_tests.cpp)
  target_link_libraries(zerodeaths_batch3_extensions_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_batch3_extensions_tests COMMAND zerodeaths_batch3_extensions_tests)

  add_executable(zerodeaths_batch4_extensions_tests tests/batch4_extensions_tests.cpp)
  target_link_libraries(zerodeaths_batch4_extensions_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_batch4_extensions_tests COMMAND zerodeaths_batch4_extensions_tests)

  add_executable(zerodeaths_batch5_extensions_tests tests/batch5_extensions_tests.cpp)
  target_link_libraries(zerodeaths_batch5_extensions_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_batch5_extensions_tests COMMAND zerodeaths_batch5_extensions_tests)

  add_executable(zerodeaths_batch6_extensions_tests tests/batch6_extensions_tests.cpp)
  target_link_libraries(zerodeaths_batch6_extensions_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_batch6_extensions_tests COMMAND zerodeaths_batch6_extensions_tests)

  add_executable(zerodeaths_ai_chat_suite_tests tests/ai_chat_suite_tests.cpp)
  target_link_libraries(zerodeaths_ai_chat_suite_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_ai_chat_suite_tests COMMAND zerodeaths_ai_chat_suite_tests)

  add_executable(zerodeaths_licensing_updater_tests tests/licensing_updater_tests.cpp)
  target_link_libraries(zerodeaths_licensing_updater_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_licensing_updater_tests COMMAND zerodeaths_licensing_updater_tests)

  add_executable(zerodeaths_doc_preview_tests tests/doc_preview_tests.cpp)
  target_link_libraries(zerodeaths_doc_preview_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_doc_preview_tests COMMAND zerodeaths_doc_preview_tests)

  add_executable(zerodeaths_hardening_suite_tests tests/hardening_suite_tests.cpp)
  target_link_libraries(zerodeaths_hardening_suite_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_hardening_suite_tests COMMAND zerodeaths_hardening_suite_tests)

  add_executable(zerodeaths_lsp_ghost_tests tests/lsp_ghost_tests.cpp)
  target_link_libraries(zerodeaths_lsp_ghost_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_lsp_ghost_tests COMMAND zerodeaths_lsp_ghost_tests)

  add_executable(zerodeaths_plugin_host_tests tests/plugin_host_tests.cpp)
  target_link_libraries(zerodeaths_plugin_host_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_plugin_host_tests COMMAND zerodeaths_plugin_host_tests)

  add_executable(zerodeaths_mission_runner_tests tests/mission_runner_tests.cpp)
  target_link_libraries(zerodeaths_mission_runner_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_mission_runner_tests COMMAND zerodeaths_mission_runner_tests)

  add_executable(zerodeaths_arch_map_tests tests/arch_map_tests.cpp)
  target_link_libraries(zerodeaths_arch_map_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_arch_map_tests COMMAND zerodeaths_arch_map_tests)

  add_executable(zerodeaths_power_tools_tests tests/power_tools_tests.cpp)
  target_link_libraries(zerodeaths_power_tools_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_power_tools_tests COMMAND zerodeaths_power_tools_tests)

  add_executable(zerodeaths_six_pack_tests tests/six_pack_tests.cpp)
  target_link_libraries(zerodeaths_six_pack_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_six_pack_tests COMMAND zerodeaths_six_pack_tests)

  add_executable(zerodeaths_batch7_extensions_tests tests/batch7_extensions_tests.cpp)
  target_link_libraries(zerodeaths_batch7_extensions_tests PRIVATE zerodeaths_core)
  add_test(NAME zerodeaths_batch7_extensions_tests COMMAND zerodeaths_batch7_extensions_tests)
endif()

target_compile_definitions(ZeroDeaths PRIVATE
  IMGUI_USER_CONFIG="ned_imgui_config.h"
)

if(WIN32)
  # Suppress background console window on launch (keep standard main() entrypoint)
  set_target_properties(ZeroDeaths PROPERTIES WIN32_EXECUTABLE TRUE)
  if(MSVC)
    target_link_options(ZeroDeaths PRIVATE "/ENTRY:mainCRTStartup")
  endif()
  target_link_libraries(ZeroDeaths PRIVATE
    winhttp
    secur32
    crypt32
    rpcrt4
    ws2_32
    advapi32
    shell32
    ole32
    oleaut32
    user32
    comdlg32
    gdi32
    imm32
    winmm
    iphlpapi
    normaliz
    bcrypt
  )
  # Stage vcpkg fontconfig data next to ZeroDeaths.exe when terminal is enabled
  if(ZD_ENABLE_TERMINAL AND VCPKG_TARGET_TRIPLET)
    set(_zd_fc "${CMAKE_BINARY_DIR}/vcpkg_installed/${VCPKG_TARGET_TRIPLET}/etc/fonts")
    if(EXISTS "${_zd_fc}")
      add_custom_command(TARGET ZeroDeaths POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${_zd_fc}"
          "$<TARGET_FILE_DIR:ZeroDeaths>/fontconfig"
        COMMENT "Staging fontconfig data next to ZeroDeaths.exe"
      )
    endif()
  endif()
endif()

# Theme-consistent native Windows installer (WIN32_EXECUTABLE, Zero Deaths icon, zero console)
if(WIN32)
  add_executable(ZeroDeaths-Setup-win-x64 WIN32
    installer/zd_installer.cpp
    installer/zd_installer.rc
  )
  target_compile_features(ZeroDeaths-Setup-win-x64 PRIVATE cxx_std_20)
  target_compile_definitions(ZeroDeaths-Setup-win-x64 PRIVATE ZD_APP_VERSION="${PROJECT_VERSION}")
  target_link_libraries(ZeroDeaths-Setup-win-x64 PRIVATE comctl32 shell32 ole32 advapi32)
endif()

# Local install & CPack packaging rules (does NOT publish or tag anything)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/packaging.cmake")
