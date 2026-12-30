#include "mdBoardButton.h"

#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "RmlUi/Core/ElementDocument.h"

namespace mdJucePlugin
{
	namespace
	{
		constexpr float g_width = 60.0f;
	}

	BoardButton::BoardButton(Rml::Element& _body, const std::string& _id, const std::string& _label, const float _centre,
		std::function<void()> _press)
		: m_press(std::move(_press))
	{
		auto* doc = _body.GetOwnerDocument();
		auto button = doc->CreateElement("div");
		button->SetId(_id);
		button->SetClassNames("elektronBoardButton");
		button->SetProperty(Rml::PropertyId::Left, Rml::Property(_centre - g_width / 2, Rml::Unit::DP));
		button->SetProperty(Rml::PropertyId::ZIndex, Rml::Property(99.0f, Rml::Unit::NUMBER));
		button->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		m_element = _body.AppendChild(std::move(button));

		// Each machine's sheet has a class of its own for the port names.
		auto* label = m_element->AppendChild(doc->CreateElement("div"));
		label->SetClassNames("jucePos juceLabel mdPortLabel mmPortLabel elektronBoardLabel");
		label->SetInnerRML(_label);
		m_element->AppendChild(doc->CreateElement("div"))->SetClassNames("elektronButton elektronBoardKey");

		juceRmlUi::EventListener::Add(m_element, Rml::EventId::Mousedown, [this](Rml::Event& _e)
		{
			if(juceRmlUi::helper::getMouseButton(_e) != juceRmlUi::MouseButton::Left
				|| juceRmlUi::helper::isContextMenu(_e))
				return;
			_e.StopPropagation();
			if(m_press)
				m_press();
		});
	}

	void BoardButton::show(const bool _show)
	{
		if(_show == m_shown)
			return;
		m_shown = _show;
		if(_show)
			m_element->RemoveProperty(Rml::PropertyId::Display);
		else
			m_element->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
	}
}
