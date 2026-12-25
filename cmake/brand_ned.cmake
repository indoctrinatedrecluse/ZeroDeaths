# Copyright 2026 ZeroDeaths Contributors
# SPDX-License-Identifier: Apache-2.0
# Generates Zero Deaths-branded copies of Ned's workbench.cpp and welcome.cpp
# inside the build directory so third_party/ned remains completely unmodified.

if(NOT DEFINED NED_ROOT OR NOT DEFINED OUT_DIR)
  message(FATAL_ERROR "brand_ned.cmake requires NED_ROOT and OUT_DIR")
endif()

file(MAKE_DIRECTORY "${OUT_DIR}")

# 1. Brand workbench.cpp
file(READ "${NED_ROOT}/workbench.cpp" _wb)
string(REPLACE "\"Ned Text Editor\"" "\"Zero Deaths\"" _wb "${_wb}")
string(REPLACE "\"TextEditor\"" "\"Zero Deaths\"" _wb "${_wb}")
string(REPLACE "\"NedEditorDock\"" "\"ZeroDeathsEditorDock\"" _wb "${_wb}")
file(WRITE "${OUT_DIR}/workbench.cpp" "${_wb}")

# 2. Brand util/welcome.cpp (fallback if ever toggled on)
file(READ "${NED_ROOT}/util/welcome.cpp" _wl)
string(REPLACE "\"../files/" "\"${NED_ROOT}/files/" _wl "${_wl}")
string(REPLACE "\"../lib/" "\"${NED_ROOT}/lib/" _wl "${_wl}")
string(REPLACE "\"Welcome to NED\"" "\"Welcome to Zero Deaths\"" _wl "${_wl}")
string(REPLACE "\"ned.png\"" "\"zerodeaths.png\"" _wl "${_wl}")
string(REPLACE "resources/icons/ned.png" "resources/icons/zerodeaths.png" _wl "${_wl}")
string(REPLACE "\"github.com/nealmick/ned\"" "\"Zero Deaths (Apache-2.0) — built on Ned (MIT)\"" _wl "${_wl}")
string(REPLACE "system(\"open https://github.com/nealmick/ned\");" "(void)0;" _wl "${_wl}")
string(REPLACE "system(\"start https://github.com/nealmick/ned\");" "(void)0;" _wl "${_wl}")
string(REPLACE "system(\"xdg-open https://github.com/nealmick/ned\");" "(void)0;" _wl "${_wl}")
string(REPLACE "Failed to load ned.png logo" "Failed to load zerodeaths.png logo" _wl "${_wl}")
file(WRITE "${OUT_DIR}/welcome.cpp" "${_wl}")
