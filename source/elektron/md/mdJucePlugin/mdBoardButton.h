#pragma once

#include <functional>
#include <string>

namespace juce
{
	class Graphics;
}

namespace Rml
{
	class Element;
}

namespace juceRmlUi
{
	class ElemCanvas;
}

namespace mdJucePlugin
{
	// A button in the strip of port names along the panel's top, drawn as the boards' own buttons are, that opens one
	// of the views that cover the panel. Any skin's document takes it.
	class BoardButton
	{
	public:
		static constexpr float g_width = 60.0f;
		static constexpr float g_height = 22.0f;

		// _x: its left edge in dp.
		BoardButton(Rml::Element& _body, const std::string& _id, std::string _label, float _x,
			std::function<void()> _press);

		void show(bool _show);
		Rml::Element* element() const { return m_element; }

	private:
		void paint(juce::Graphics& _g) const;

		const std::string m_label;
		const std::function<void()> m_press;
		Rml::Element* m_element = nullptr;
		juceRmlUi::ElemCanvas* m_canvas = nullptr;
		bool m_shown = false;
		bool m_hot = false;
	};
}
