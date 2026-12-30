#include "mdBoardButton.h"

#include "mdBoardStyle.h"

#include "juceRmlUi/rmlElemCanvas.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "RmlUi/Core/ElementDocument.h"

namespace mdJucePlugin
{
	using namespace board;

	BoardButton::BoardButton(Rml::Element& _body, const std::string& _id, std::string _label, const float _x,
		const float _width, std::function<void()> _press)
		: m_label(std::move(_label))
		, m_width(_width)
		, m_press(std::move(_press))
	{
		auto button = _body.GetOwnerDocument()->CreateElement("div");
		button->SetId(_id);
		button->SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Absolute);
		button->SetProperty(Rml::PropertyId::Left, Rml::Property(_x, Rml::Unit::DP));
		button->SetProperty(Rml::PropertyId::Top, Rml::Property(7.0f, Rml::Unit::DP));
		button->SetProperty(Rml::PropertyId::Width, Rml::Property(_width, Rml::Unit::DP));
		button->SetProperty(Rml::PropertyId::Height, Rml::Property(g_height, Rml::Unit::DP));
		button->SetProperty(Rml::PropertyId::ZIndex, Rml::Property(99.0f, Rml::Unit::NUMBER));
		button->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		m_element = _body.AppendChild(std::move(button));
		m_canvas = juceRmlUi::ElemCanvas::create(m_element);
		m_canvas->setClearEveryFrame(true);
		m_canvas->setRepaintGraphicsCallback([this](const juce::Image&, juce::Graphics& _g) { paint(_g); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mousedown, [this](Rml::Event& _e)
		{
			if(juceRmlUi::helper::getMouseButton(_e) != juceRmlUi::MouseButton::Left
				|| juceRmlUi::helper::isContextMenu(_e))
				return;
			_e.StopPropagation();
			m_hot = false;
			if(m_press)
				m_press();
		});
		const auto hot = [this](const bool _hot)
		{
			m_hot = _hot;
			m_canvas->repaint();
		};
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mouseover, [hot](Rml::Event&) { hot(true); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mouseout, [hot](Rml::Event&) { hot(false); });
	}

	void BoardButton::show(const bool _show)
	{
		if(_show == m_shown)
			return;
		m_shown = _show;
		m_hot = false;
		if(_show)
			m_element->RemoveProperty(Rml::PropertyId::Display);
		else
			m_element->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		m_canvas->repaint();
	}

	void BoardButton::paint(juce::Graphics& _g) const
	{
		const auto size = m_canvas->GetBox().GetSize(Rml::BoxArea::Content);
		if(size.x <= 0)
			return;
		juce::Graphics::ScopedSaveState state(_g);
		_g.addTransform(juce::AffineTransform::scale(size.x / m_width));
		const juce::Rectangle<float> r(0.0f, 0.0f, m_width, g_height);
		_g.setColour(rgb(m_hot ? g_tabOn : g_button));
		_g.fillRoundedRectangle(r, 4.0f);
		text(_g, m_label, r, 12.5f, rgb(g_bright), juce::Justification::centred);
	}
}
