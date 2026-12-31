#pragma once

#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/Element.h"

#include <juce_graphics/juce_graphics.h>

#include <algorithm>
#include <cstdint>
#include <string>

// What the views that the panel's buttons open (the pattern board, the mixer) are drawn with.
namespace mdJucePlugin::board
{
	inline juce::Colour rgb(const uint32_t _rgb, const float _alpha = 1.0f)
	{
		return juce::Colour(0xff000000 | _rgb).withAlpha(_alpha);
	}

	inline juce::String utf8(const std::string& _s)
	{
		return juce::String::fromUTF8(_s.c_str());
	}

	inline void text(juce::Graphics& _g, const std::string& _text, const juce::Rectangle<float> _area, const float _size,
		const juce::Colour _colour, const juce::Justification _just = juce::Justification::centredLeft,
		const bool _bold = false)
	{
		_g.setColour(_colour);
		_g.setFont(juce::Font(_size, _bold ? juce::Font::bold : juce::Font::plain));
		_g.drawText(utf8(_text), _area, _just, true);
	}

	// A size the skin gave the body, in dp: its own property where it is in dp, else its laid-out size.
	inline float bodyDp(Rml::Element& _body, const Rml::PropertyId _id)
	{
		if(const auto* p = _body.GetLocalProperty(_id); p && p->unit == Rml::Unit::DP)
			return p->Get<float>(_body.GetCoreInstance());
		const auto* context = _body.GetContext();
		const auto ratio = context ? context->GetDensityIndependentPixelRatio() : 1.0f;
		const auto size = _body.GetBox().GetSize(Rml::BoxArea::Content);
		return (_id == Rml::PropertyId::Width ? size.x : size.y) / std::max(ratio, 0.01f);
	}

	// The mockups' palette.
	inline constexpr uint32_t g_bar = 0x212429;
	inline constexpr uint32_t g_strip = 0x1b1e22;	// under the bar
	inline constexpr uint32_t g_timeline = 0x111315;
	inline constexpr uint32_t g_rowHead = 0x191b1f;	// a track's names and buttons
	inline constexpr uint32_t g_currentRow = 0x23262b;
	// Grounds: trig rows lightest, lanes a step darker under them, each in two shades that alternate every four steps;
	// a lane's ground runs on under its slider.
	inline constexpr uint32_t g_rowA = 0x282b31;
	inline constexpr uint32_t g_rowB = 0x222529;
	inline constexpr uint32_t g_laneA = 0x1e2024;
	inline constexpr uint32_t g_laneB = 0x18191d;
	inline constexpr uint32_t g_laneGround = 0x16171a;
	inline constexpr uint32_t g_column = 0x16181b;
	inline constexpr uint32_t g_edge = 0x0b0c0e;
	inline constexpr uint32_t g_laneEdge = 0x0f1012;	// between a track's row and its lanes, and between lanes
	inline constexpr uint32_t g_button = 0x2d3137;
	inline constexpr uint32_t g_well = 0x17191c;
	inline constexpr uint32_t g_tabOn = 0x34383f;
	inline constexpr uint32_t g_bright = 0xe4e7eb;
	inline constexpr uint32_t g_text = 0xd9dde2;
	inline constexpr uint32_t g_soft = 0xc3c9d1;
	inline constexpr uint32_t g_label = 0x9aa2ad;
	inline constexpr uint32_t g_caption = 0x848c97;
	inline constexpr uint32_t g_dim = 0x6b727c;
	inline constexpr uint32_t g_faint = 0x5b626c;
	inline constexpr uint32_t g_off = 0x4a5059;
	inline constexpr uint32_t g_grey = 0x8d949e;
	inline constexpr uint32_t g_full = 0xd9776e;
	inline constexpr uint32_t g_sliderWell = 0x25282d;
	inline constexpr uint32_t g_sliderWellHot = 0x2b2e34;
	inline constexpr uint32_t g_sliderFill = 0x3d424a;
	inline constexpr uint32_t g_sliderFillHot = 0x484e57;
	inline constexpr uint32_t g_white = 0xf1f3f5;
	inline constexpr uint32_t g_menu = 0x23262b;
	inline constexpr uint32_t g_menuEdge = 0x30343b;
	inline constexpr uint32_t g_menuHover = 0x2a2e34;
	inline constexpr uint32_t g_toggleOn = 0x3a3f47;
	inline constexpr uint32_t g_scrollTrack = 0x1f2226;
	inline constexpr uint32_t g_muteOn = 0xd0a23e;
	inline constexpr uint32_t g_soloOn = 0x5d9fd8;
	inline constexpr uint32_t g_onText = 0x16181b;
	inline constexpr uint32_t g_launchOn = 0x63c46e;	// the machine plays the pattern
	inline constexpr uint32_t g_offScale = 0xe0914a;	// a note outside the chosen scale
	inline constexpr uint32_t g_patternCell = 0x1c1f23;
}
