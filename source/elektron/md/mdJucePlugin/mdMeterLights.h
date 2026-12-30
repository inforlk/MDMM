#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>

namespace juce
{
	class Graphics;
}

namespace juceRmlUi
{
	class ElemCanvas;
}

namespace Rml
{
	class Element;
}

// A level meter's row of lights, as the pattern board and the mixer show them.
namespace mdJucePlugin::board
{
	constexpr uint32_t g_lightOff = 0x30343a;

	// How many lights are lit, and the highest of late, which stays lit for a while.
	struct MeterLights
	{
		float level = 0;	// 0 to 1 along the meter
		float peak = 0;
		double peakUntil = 0;
		int lit = 0;
		int peakLight = -1;

		// Up at once, down slowly. _level is 1 at full scale, _elapsed in milliseconds. Whether a light changed.
		bool advance(const float _level, const int _lights, const double _now, const double _elapsed)
		{
			constexpr float range = 48.0f;		// dB below full scale
			constexpr float fall = 40.0f;		// dB per second
			constexpr double peakMilliseconds = 1000.0;
			const auto now = _level > 0.0f ? std::clamp(1.0f + 20.0f * std::log10(_level) / range, 0.0f, 1.0f) : 0.0f;
			const auto fallen = level - fall / range * static_cast<float>(_elapsed / 1000.0);
			level = std::max({now, fallen, 0.0f});
			if(level >= peak || _now >= peakUntil)
			{
				peak = level;
				peakUntil = _now + peakMilliseconds;
			}
			const auto wasLit = lit;
			const auto wasPeak = peakLight;
			lit = static_cast<int>(std::lround(level * static_cast<float>(_lights)));
			peakLight = static_cast<int>(std::lround(peak * static_cast<float>(_lights))) - 1;
			return lit != wasLit || peakLight != wasPeak;
		}

		bool isLit(const int _light) const { return _light < lit || _light == peakLight; }
	};

	// A lit light's colour, _place from 0 to 1 along the meter.
	inline uint32_t meterColour(const float _place)
	{
		constexpr float loud = 0.75f;		// from -12 dB
		constexpr float tooLoud = 0.94f;	// from -3 dB
		return _place > tooLoud ? 0xe0574f : _place > loud ? 0xe3b341 : 0x5fc46b;
	}

	// A canvas for the lit lights over _view's own, so that the view itself is not painted again for them. _paint
	// draws in the view's dp.
	juceRmlUi::ElemCanvas* addLightsCanvas(Rml::Element& _view, float _x, float _y, float _width, float _height,
		std::function<void(juce::Graphics&)> _paint);
}
