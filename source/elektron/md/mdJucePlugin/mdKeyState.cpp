#include "mdKeyState.h"

#include "juce_gui_basics/juce_gui_basics.h"

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace mdJucePlugin
{
	bool isKeyDown(const int _juceKeyCode)
	{
#if JUCE_WINDOWS
		if(const auto key = windowsVirtualKey(_juceKeyCode))
			return (GetAsyncKeyState(*key) & 0x8000) != 0;
#endif
		return juce::KeyPress::isKeyCurrentlyDown(_juceKeyCode);
	}
}
