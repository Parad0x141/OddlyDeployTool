// Style.hpp : the palette and the metrics of the interface.
//
// The colours are the ones the Oddly page declares in its :root
// block, so the tool and the site read as the same product: a near
// black ground, warm amber for whatever the user is meant to
// notice, green for the one action that writes to disk, red for
// what went wrong. Every value below has a line of CSS behind it,
// written next to it.

#pragma once

#include "imgui.h"

namespace OddlyDeployTool
{

	// The palette, in the order the page declares it. Named rather
	// than inlined so a colour changes in one place, and so the
	// correspondence with the site stays readable
	namespace Palette
	{
		constexpr ImVec4 Background0 = { 0.039f, 0.043f, 0.063f, 1.00f }; // #0a0b10
		constexpr ImVec4 Background1 = { 0.078f, 0.094f, 0.141f, 1.00f }; // #141824
		constexpr ImVec4 Text        = { 0.914f, 0.918f, 0.949f, 1.00f }; // #e9eaf2
		constexpr ImVec4 Muted       = { 0.588f, 0.596f, 0.678f, 1.00f }; // #9698ad
		constexpr ImVec4 Amber       = { 0.910f, 0.639f, 0.239f, 1.00f }; // #e8a33d
		constexpr ImVec4 AmberSoft   = { 0.910f, 0.639f, 0.239f, 0.35f };
		constexpr ImVec4 Green       = { 0.247f, 0.682f, 0.478f, 1.00f }; // #3fae7a
		constexpr ImVec4 Red         = { 1.000f, 0.420f, 0.420f, 1.00f }; // #ff6b6b
		constexpr ImVec4 Stroke      = { 1.000f, 1.000f, 1.000f, 0.10f };

		// The glass buttons of the page, resolved to flat colours:
		// white at 5.5 percent and at 9 percent over the ground,
		// which is what the page's rgba() backgrounds average to
		constexpr ImVec4 Glass     = { 0.129f, 0.144f, 0.188f, 1.00f };
		constexpr ImVec4 GlassHigh = { 0.161f, 0.176f, 0.218f, 1.00f };

		// The same button once the amber border has bled into it,
		// which is how the page shows a button under the pointer
		constexpr ImVec4 GlassWarm = { 0.251f, 0.232f, 0.221f, 1.00f };

		// The play button: green at 30 percent over the ground, the
		// average of the gradient the page paints it with
		constexpr ImVec4 Primary        = { 0.129f, 0.271f, 0.242f, 1.00f };
		constexpr ImVec4 PrimaryHovered = { 0.149f, 0.341f, 0.283f, 1.00f };
		constexpr ImVec4 PrimaryActive  = { 0.171f, 0.417f, 0.326f, 1.00f };
	}


	// The whole look in one call, made once after the context
	// exists and before the first frame.
	//
	// dpiScale comes from the monitor the window sits on: 1.0 on a
	// 100 percent screen, 1.25 on this machine's. Fonts and spacing
	// are scaled by two different calls and never by both of them,
	// because ScaleAllSizes leaves the font alone and FontScaleDpi
	// leaves the padding alone. Setting FontScaleDpi here also
	// decides which default font gets rasterised: at 13 pixels
	// ImGui picks its bitmap font, and past that threshold it
	// picks the scalable one, which is what keeps the text sharp
	inline void ApplyOddlyStyle(float dpiScale)
	{
		ImGuiStyle& style = ImGui::GetStyle();
		ImVec4* colors = style.Colors;

		colors[ImGuiCol_WindowBg]       = Palette::Background1;
		colors[ImGuiCol_ChildBg]        = Palette::Background0;
		colors[ImGuiCol_PopupBg]        = { 0.086f, 0.102f, 0.153f, 0.97f };
		colors[ImGuiCol_Border]         = Palette::Stroke;
		colors[ImGuiCol_BorderShadow]   = { 0.00f, 0.00f, 0.00f, 0.00f };

		colors[ImGuiCol_Text]           = Palette::Text;
		colors[ImGuiCol_TextDisabled]   = Palette::Muted;
		colors[ImGuiCol_TextSelectedBg] = Palette::AmberSoft;

		colors[ImGuiCol_TitleBg]        = Palette::Background0;
		colors[ImGuiCol_TitleBgActive]  = { 0.108f, 0.125f, 0.176f, 1.00f };
		colors[ImGuiCol_TitleBgCollapsed] = Palette::Background0;

		colors[ImGuiCol_FrameBg]        = Palette::Background0;
		colors[ImGuiCol_FrameBgHovered] = Palette::GlassHigh;
		colors[ImGuiCol_FrameBgActive]  = Palette::GlassWarm;

		colors[ImGuiCol_Button]         = Palette::Glass;
		colors[ImGuiCol_ButtonHovered]  = Palette::GlassWarm;
		colors[ImGuiCol_ButtonActive]   = { 0.270f, 0.233f, 0.197f, 1.00f };

		colors[ImGuiCol_Header]         = { 0.228f, 0.192f, 0.159f, 1.00f };
		colors[ImGuiCol_HeaderHovered]  = { 0.270f, 0.233f, 0.197f, 1.00f };
		colors[ImGuiCol_HeaderActive]   = { 0.330f, 0.260f, 0.190f, 1.00f };

		colors[ImGuiCol_CheckMark]      = Palette::Amber;
		colors[ImGuiCol_SliderGrab]     = Palette::Amber;
		colors[ImGuiCol_SliderGrabActive] = Palette::Amber;

		colors[ImGuiCol_Separator]      = Palette::Stroke;
		colors[ImGuiCol_SeparatorHovered] = { 0.910f, 0.639f, 0.239f, 0.50f };
		colors[ImGuiCol_SeparatorActive]  = Palette::Amber;

		colors[ImGuiCol_ScrollbarBg]    = Palette::Background0;
		colors[ImGuiCol_ScrollbarGrab]  = { 0.30f, 0.31f, 0.36f, 1.00f };
		colors[ImGuiCol_ScrollbarGrabHovered] = { 0.40f, 0.41f, 0.47f, 1.00f };
		colors[ImGuiCol_ScrollbarGrabActive]  = Palette::Amber;

		colors[ImGuiCol_ResizeGrip]     = { 0.910f, 0.639f, 0.239f, 0.25f };
		colors[ImGuiCol_ResizeGripHovered] = { 0.910f, 0.639f, 0.239f, 0.55f };
		colors[ImGuiCol_ResizeGripActive]  = { 0.910f, 0.639f, 0.239f, 0.85f };

		colors[ImGuiCol_Tab]            = Palette::Glass;
		colors[ImGuiCol_TabHovered]     = Palette::GlassWarm;
		colors[ImGuiCol_TabSelected]      = { 0.228f, 0.192f, 0.159f, 1.00f };

		colors[ImGuiCol_PlotHistogram]  = Palette::Amber;
		colors[ImGuiCol_DragDropTarget] = Palette::Amber;
		colors[ImGuiCol_NavCursor]      = Palette::Amber;

		// The dimmed sheet behind a modal. The tooltips are painted
		// with ImGuiCol_PopupBg, which ImGui shares between popups,
		// menus and tooltips
		colors[ImGuiCol_ModalWindowDimBg] = { 0.024f, 0.026f, 0.038f, 0.62f };

		// The metrics of the page: an 11 pixel radius on the
		// buttons, room around the text, and a rhythm of about 16
		// pixels between the sections. All of it unscaled for now,
		// ScaleAllSizes below multiplies it by the DPI
		style.WindowPadding    = ImVec2(16.0f, 14.0f);
		style.FramePadding     = ImVec2(13.0f, 8.0f);
		style.ItemSpacing      = ImVec2(12.0f, 9.0f);
		style.ItemInnerSpacing = ImVec2(9.0f, 6.0f);
		style.SelectableTextAlign = ImVec2(0.0f, 0.5f);

		style.WindowRounding   = 0.0f;
		style.ChildRounding    = 8.0f;
		style.FrameRounding    = 11.0f;
		style.PopupRounding    = 11.0f;
		style.ScrollbarRounding = 999.0f;
		style.GrabRounding     = 11.0f;

		style.WindowBorderSize = 0.0f;
		style.ChildBorderSize  = 1.0f;
		style.FrameBorderSize  = 1.0f;

		style.ScaleAllSizes(dpiScale);
		style.FontScaleDpi = dpiScale;
	}

} // namespace OddlyDeployTool
