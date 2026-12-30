#pragma once

#include <string>

namespace Rml
{
	class Element;
}

namespace mdJucePlugin
{
	// The label over a knob being turned, with its parameter's name and value.
	class ValueTip
	{
	public:
		explicit ValueTip(Rml::Element& _body);

		void show(Rml::Element& _knob, const std::string& _name, const std::string& _value);
		void hide();
		bool isShown() const { return m_knob != nullptr; }
		const std::string& text() const { return m_text; }

	private:
		Rml::Element& m_body;
		Rml::Element* m_element;
		Rml::Element* m_label;
		const Rml::Element* m_knob = nullptr;
		std::string m_text;
	};
}
