# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
# Local install & CPack configuration for Zero Deaths C/C++ IDE.
# Flat root layout so both the portable ZIP and self-extracting installer work
# identically with ZeroDeaths.exe locating icons, queries, extensions, plugins,
# sidecars, and LICENSE right beside it.

include(GNUInstallDirs)

# Install main executable at root (.) so shortcuts, portable zip, and SFX installer all match.
install(TARGETS ZeroDeaths
  RUNTIME DESTINATION "."
)

if(WIN32)
  set(_zd_pkg_ai_name "zd-ai.exe")
else()
  set(_zd_pkg_ai_name "zd-ai")
endif()
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/debug/${_zd_pkg_ai_name}")
    install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/debug/${_zd_pkg_ai_name}"
      DESTINATION "."
    )
  elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/release/${_zd_pkg_ai_name}")
    install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/release/${_zd_pkg_ai_name}"
      DESTINATION "."
    )
  endif()
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/release/${_zd_pkg_ai_name}")
  install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/release/${_zd_pkg_ai_name}"
    DESTINATION "."
  )
endif()

if(WIN32)
  set(_zd_pkg_res_name "zd-resolve.exe")
else()
  set(_zd_pkg_res_name "zd-resolve")
endif()
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/debug/${_zd_pkg_res_name}")
    install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/debug/${_zd_pkg_res_name}"
      DESTINATION "."
    )
  elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/release/${_zd_pkg_res_name}")
    install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/release/${_zd_pkg_res_name}"
      DESTINATION "."
    )
  endif()
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/release/${_zd_pkg_res_name}")
  install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/release/${_zd_pkg_res_name}"
    DESTINATION "."
  )
endif()

# Tree-sitter syntax highlighting queries
if(EXISTS "${NED_ROOT}/editor/services/highlight/queries")
  install(DIRECTORY "${NED_ROOT}/editor/services/highlight/queries/"
    DESTINATION "queries"
  )
endif()

# Ned runtime assets (config, fonts, icons) needed by Settings::looksLikeResourceRoot()
if(EXISTS "${NED_ROOT}/resources/config")
  install(DIRECTORY "${NED_ROOT}/resources/config/"
    DESTINATION "resources/config"
  )
endif()
if(EXISTS "${NED_ROOT}/resources/fonts")
  install(DIRECTORY "${NED_ROOT}/resources/fonts/"
    DESTINATION "resources/fonts"
    PATTERN "Emoji.ttf" EXCLUDE
    PATTERN "NotoColorEmoji-Regular.ttf" EXCLUDE
  )
endif()
if(EXISTS "${NED_ROOT}/resources/icons")
  install(DIRECTORY "${NED_ROOT}/resources/icons/"
    DESTINATION "resources/icons"
    FILES_MATCHING PATTERN "*.svg"
  )
endif()

# Built-in extension manifests
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extensions")
  install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/extensions/"
    DESTINATION "extensions"
  )
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/plugins/"
    DESTINATION "plugins"
  )
endif()

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/"
  DESTINATION "resources/icons"
)

install(FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
  "${CMAKE_CURRENT_SOURCE_DIR}/NOTICE"
  "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
  "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_LICENSES.md"
  "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
  "${CMAKE_CURRENT_SOURCE_DIR}/ROADMAP.md"
  "${CMAKE_CURRENT_SOURCE_DIR}/CHANGELOG.md"
  DESTINATION "."
)

set(CPACK_PACKAGE_NAME "ZeroDeaths")
set(CPACK_PACKAGE_VENDOR "Abhishek Mitra (indoctrinatedrecluse)")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Zero Deaths C/C++ IDE")
set(CPACK_PACKAGE_VERSION_MAJOR ${PROJECT_VERSION_MAJOR})
set(CPACK_PACKAGE_VERSION_MINOR ${PROJECT_VERSION_MINOR})
set(CPACK_PACKAGE_VERSION_PATCH ${PROJECT_VERSION_PATCH})
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
set(CPACK_PACKAGE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/dist")

if(WIN32)
  set(CPACK_GENERATOR "ZIP")
  set(CPACK_SYSTEM_NAME "win-x64")
elseif(APPLE)
  set(CPACK_GENERATOR "TGZ")
  set(CPACK_SYSTEM_NAME "macos")
else()
  set(CPACK_GENERATOR "TGZ")
  set(CPACK_SYSTEM_NAME "linux-x64")
endif()

include(CPack)
