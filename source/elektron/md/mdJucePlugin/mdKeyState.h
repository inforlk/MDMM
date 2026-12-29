#pragma once

#include <optional>

namespace mdJucePlugin
{
	// JUCE marks the Windows codes of the arrows, function and number pad keys with this bit. GetAsyncKeyState takes the
	// plain virtual key and reports every key passed with the bit as up. Other codes are characters: JUCE handles those.
	constexpr std::optional<int> windowsVirtualKey(const int _juceKeyCode)
	{
		constexpr int extendedKey = 0x10000;
		if((_juceKeyCode & extendedKey) == 0)
			return std::nullopt;
		return _juceKeyCode & (extendedKey - 1);
	}

	// juce::KeyPress::isKeyCurrentlyDown, also right for those keys on Windows.
	bool isKeyDown(int _juceKeyCode);
}
