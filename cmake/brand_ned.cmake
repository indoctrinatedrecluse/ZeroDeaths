# Copyright 2026 ZeroDeaths Contributors
# SPDX-License-Identifier: Apache-2.0
# Generates Zero Deaths-branded copies of Ned's workbench.cpp and welcome.cpp
# inside the build directory so third_party/ned remains completely unmodified.

if(NOT DEFINED NED_ROOT OR NOT DEFINED OUT_DIR)
  message(FATAL_ERROR "brand_ned.cmake requires NED_ROOT and OUT_DIR")
endif()

file(MAKE_DIRECTORY "${OUT_DIR}")

# 1. Brand workbench.cpp:
#    - Replace UI titles & dock IDs
#    - Suppress Ned's duplicate Windows title bar (Zero Deaths owns the frameless chrome)
#    - Route ##ned_root into the exact center pane rect from zdGetCenterEditorRect()
file(READ "${NED_ROOT}/workbench.cpp" _wb)
string(REPLACE "\"Ned Text Editor\"" "\"Zero Deaths\"" _wb "${_wb}")
string(REPLACE "\"TextEditor\"" "\"Zero Deaths\"" _wb "${_wb}")
string(REPLACE "\"NedEditorDock\"" "\"ZeroDeathsEditorDock\"" _wb "${_wb}")

string(REPLACE
  "if (mode_ == WorkbenchHostMode::Fullscreen)\n\t\tdrawWindowsTitlebar();"
  "if (false)\n\t\tdrawWindowsTitlebar();"
  _wb "${_wb}")
string(REPLACE
  "if (mode_ == WorkbenchHostMode::Fullscreen)\r\n\t\tdrawWindowsTitlebar();"
  "if (false)\r\n\t\tdrawWindowsTitlebar();"
  _wb "${_wb}")

set(_zd_old_root "	// Fullscreen: fill the OS window below the native title bar.
	const float top = macOSTitlebarInset();
	ImGui::SetNextWindowPos(ImVec2(0.0f, top));
	ImGui::SetNextWindowSize(
		ImVec2(ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y - top));")
set(_zd_old_root_crlf "	// Fullscreen: fill the OS window below the native title bar.\r\n	const float top = macOSTitlebarInset();\r\n	ImGui::SetNextWindowPos(ImVec2(0.0f, top));\r\n	ImGui::SetNextWindowSize(\r\n		ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y - top));")
set(_zd_new_root "	// Framed seamlessly inside Zero Deaths' unified IDE shell center cavity.
	extern void zdGetCenterEditorRect(float *x, float *y, float *w, float *h);
	float zdX = 0.0f, zdY = 0.0f, zdW = ImGui::GetIO().DisplaySize.x, zdH = ImGui::GetIO().DisplaySize.y;
	zdGetCenterEditorRect(&zdX, &zdY, &zdW, &zdH);
	ImGui::SetNextWindowPos(ImVec2(zdX, zdY));
	ImGui::SetNextWindowSize(ImVec2(zdW, zdH));")
string(REPLACE "${_zd_old_root}" "${_zd_new_root}" _wb "${_wb}")
string(REPLACE
  "ImGui::SetNextWindowPos(ImVec2(0.0f, top));"
  "extern void zdGetCenterEditorRect(float *x, float *y, float *w, float *h); float zdX=0,zdY=top,zdW=ImGui::GetIO().DisplaySize.x,zdH=ImGui::GetIO().DisplaySize.y-top; zdGetCenterEditorRect(&zdX,&zdY,&zdW,&zdH); ImGui::SetNextWindowPos(ImVec2(zdX, zdY));"
  _wb "${_wb}")
string(REPLACE
  "ImVec2(ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y - top));"
  "ImVec2(zdW, zdH));"
  _wb "${_wb}")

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
