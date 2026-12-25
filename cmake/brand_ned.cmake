# Copyright 2026 ZeroDeaths Contributors
# SPDX-License-Identifier: Apache-2.0
# Generates Zero Deaths-branded copies of Ned's workbench.cpp, welcome.cpp,
# and gutter_view.cpp inside the build directory so third_party/ned remains
# completely unmodified on disk.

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

# 3. Enhance editor/views/gutter_view.cpp with Zero Deaths breakpoint dots & click-to-toggle
file(READ "${NED_ROOT}/editor/views/gutter_view.cpp" _gv)
string(REPLACE "\r\n" "\n" _gv "${_gv}")
string(REPLACE "#include \"gutter_view.h\"" "#include \"${NED_ROOT}/editor/views/gutter_view.h\"" _gv "${_gv}")
string(REPLACE "#include \"diagnostic_style.h\"" "#include \"${NED_ROOT}/editor/views/diagnostic_style.h\"" _gv "${_gv}")
string(REPLACE "#include \"hover_tooltip.h\"" "#include \"${NED_ROOT}/editor/views/hover_tooltip.h\"" _gv "${_gv}")
string(REPLACE "#include \"view_layout.h\"" "#include \"${NED_ROOT}/editor/views/view_layout.h\"" _gv "${_gv}")
string(REPLACE "#include \"../" "#include \"${NED_ROOT}/editor/" _gv "${_gv}")

set(_zd_bp_decl "extern int zdIsBreakpointAtLine(const std::string &path, int line1);
extern void zdToggleBreakpointAtLine(const std::string &path, int line1);
extern void zdEditBreakpointCondition(const std::string &path, int line1);
extern int zdIsExecutionLine(const std::string &path, int line1);
static constexpr float kZdBpColWidth = 14.0f;

void GutterView::renderLineNumbers() const")
string(REPLACE "void GutterView::renderLineNumbers() const" "${_zd_bp_decl}" _gv "${_gv}")

set(_zd_bp_draw_old "		const float colW = diagnosticColumnWidth();
		const int sev = i < static_cast<int>(severityByLine.size())
							? severityByLine[static_cast<size_t>(i)]
							: 0;
		if (colW > 0.0f && sev > 0)
		{
			const ImU32 mark = DiagnosticSeverityMark(sev);
			const float markW = std::max(3.0f, colW * 0.45f);
			const float mx = lineNumbersPos.x + (colW - markW) * 0.5f;
			const float gy0 = yPos + 2.0f;
			const float gy1 = yPos + layout->lineHeight - 2.0f;
			draw_list->AddRectFilled(ImVec2(mx, gy0), ImVec2(mx + markW, gy1), mark);
		}")
set(_zd_bp_draw_new "		// Zero Deaths breakpoint gutter dot + click-to-toggle
		if (!state->path.empty())
		{
			const ImVec2 mouse = ImGui::GetIO().MousePos;
			const bool inRow = mouse.x >= lineNumbersPos.x &&
							   mouse.x <= lineNumbersPos.x + kZdBpColWidth + 4.0f &&
							   mouse.y >= yPos && mouse.y < yPos + layout->lineHeight;
			const ImVec2 center(lineNumbersPos.x + kZdBpColWidth * 0.5f,
								yPos + layout->lineHeight * 0.5f);
			const float radius = std::min(4.6f, layout->lineHeight * 0.28f);
			const int bpState = zdIsBreakpointAtLine(state->path, i + 1);
			if (bpState == 1)
			{
				draw_list->AddCircleFilled(center, radius, IM_COL32(215, 52, 68, 255));
			}
			else if (bpState == 3)
			{
				draw_list->AddCircleFilled(center, radius, IM_COL32(215, 52, 68, 255));
				draw_list->AddCircleFilled(center, radius * 0.42f, IM_COL32(248, 204, 86, 255));
			}
			else if (bpState == 2)
			{
				draw_list->AddCircle(center, radius, IM_COL32(195, 70, 82, 220), 12, 1.5f);
			}
			else if (inRow && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup))
			{
				draw_list->AddCircleFilled(center, radius * 0.85f, IM_COL32(215, 52, 68, 90));
			}
			if (inRow && ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			{
				zdToggleBreakpointAtLine(state->path, i + 1);
			}
			if (inRow && bpState > 0 && ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
			{
				zdEditBreakpointCondition(state->path, i + 1);
			}
			if (inRow && bpState > 0 && ImGui::IsWindowHovered())
			{
				ImGui::SetTooltip(bpState == 3
					? \"Conditional breakpoint (L-click remove, R-click edit)\"
					: (bpState == 1
						? \"Breakpoint (L-click remove, R-click condition)\"
						: \"Disabled breakpoint (L-click remove, R-click edit)\"));
			}
			// Paused debugger execution pointer (gold right-pointing arrow + subtle highlight)
			if (zdIsExecutionLine(state->path, i + 1) != 0)
			{
				const float ay = center.y;
				const float ax = lineNumbersPos.x + 1.0f;
				draw_list->AddTriangleFilled(
					ImVec2(ax, ay - 5.0f),
					ImVec2(ax + 8.5f, ay),
					ImVec2(ax, ay + 5.0f),
					IM_COL32(248, 204, 86, 255));
				draw_list->AddRectFilled(
					ImVec2(lineNumbersPos.x, yPos),
					ImVec2(lineNumbersPos.x + lineNumberWidth, yPos + layout->lineHeight),
					IM_COL32(248, 204, 86, 28));
			}
		}

		const float colW = diagnosticColumnWidth();
		const int sev = i < static_cast<int>(severityByLine.size())
							? severityByLine[static_cast<size_t>(i)]
							: 0;
		if (colW > 0.0f && sev > 0)
		{
			const ImU32 mark = DiagnosticSeverityMark(sev);
			const float markW = std::max(3.0f, colW * 0.45f);
			const float mx = lineNumbersPos.x + kZdBpColWidth + (colW - markW) * 0.5f;
			const float gy0 = yPos + 2.0f;
			const float gy1 = yPos + layout->lineHeight - 2.0f;
			draw_list->AddRectFilled(ImVec2(mx, gy0), ImVec2(mx + markW, gy1), mark);
		}")
string(REPLACE "${_zd_bp_draw_old}" "${_zd_bp_draw_new}" _gv "${_gv}")

string(REPLACE
  "return diagnosticColumnWidth() + text_width + 2.0f + 10.0f;"
  "return kZdBpColWidth + diagnosticColumnWidth() + text_width + 2.0f + 10.0f;"
  _gv "${_gv}")
file(WRITE "${OUT_DIR}/gutter_view.cpp" "${_gv}")
