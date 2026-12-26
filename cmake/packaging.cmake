# Copyright 2026 ZeroDeaths Contributors
# SPDX-License-Identifier: Apache-2.0
# Local install & CPack configuration for Zero Deaths C/C++ IDE.
# NOTE: Configuring or running CPack only builds local archives inside dist/.
# It does NOT tag, upload, or publish any release.

include(GNUInstallDirs)

install(TARGETS ZeroDeaths
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(WIN32)
  set(_zd_pkg_ai_name "zd-ai.exe")
else()
  set(_zd_pkg_ai_name "zd-ai")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/release/${_zd_pkg_ai_name}")
  install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/release/${_zd_pkg_ai_name}"
    DESTINATION ${CMAKE_INSTALL_BINDIR}
  )
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/debug/${_zd_pkg_ai_name}")
  install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-ai/target/debug/${_zd_pkg_ai_name}"
    DESTINATION ${CMAKE_INSTALL_BINDIR}
  )
endif()

if(WIN32)
  set(_zd_pkg_res_name "zd-resolve.exe")
else()
  set(_zd_pkg_res_name "zd-resolve")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/release/${_zd_pkg_res_name}")
  install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/release/${_zd_pkg_res_name}"
    DESTINATION ${CMAKE_INSTALL_BINDIR}
  )
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/debug/${_zd_pkg_res_name}")
  install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/sidecar/zd-resolve/target/debug/${_zd_pkg_res_name}"
    DESTINATION ${CMAKE_INSTALL_BINDIR}
  )
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/plugins/"
    DESTINATION "${CMAKE_INSTALL_BINDIR}/plugins"
  )
endif()

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/"
  DESTINATION "${CMAKE_INSTALL_BINDIR}/resources/icons"
)

install(FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
  "${CMAKE_CURRENT_SOURCE_DIR}/NOTICE"
  "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
  "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_LICENSES.md"
  "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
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
