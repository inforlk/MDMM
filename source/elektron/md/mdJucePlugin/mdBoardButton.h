#pragma once

#include <functional>
#include <string>

namespace Rml
{
	class Element;
}

namespace mdJucePlugin
{
	// A key in the strip of port names along the panel's top, with its name printed above, that opens one of the views
	// that cover the panel. The skin's sheets draw it.
	class BoardButton
	{
	public:
		// _centre in dp.
		BoardButton(Rml::Element& _body, const std::string& _id, const std::string& _label, float _centre,
			std::function<void()> _press);

		void show(bool _show);
		Rml::Element* element() const { return m_element; }

	private:
		const std::function<void()> m_press;
		Rml::Element* m_element = nullptr;
		bool m_shown = false;
	};
}
