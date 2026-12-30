#include "mdValueTip.h"

#include <algorithm>

#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/ElementDocument.h"

namespace mdJucePlugin
{
	namespace
	{
		// In dp, as elektron_panel.rcss has it.
		constexpr float g_width = 160.0f;
		constexpr float g_height = 18.0f;
		constexpr float g_gap = 3.0f;
	}

	ValueTip::ValueTip(Rml::Element& _body) : m_body(_body)
	{
		auto* const document = _body.GetOwnerDocument();
		auto tip = document->CreateElement("div");
		tip->SetId("valueTip");
		tip->SetClassNames("elektronValueTip");
		m_element = _body.AppendChild(std::move(tip));
		m_label = m_element->AppendChild(document->CreateElement("div"));
		m_label->SetClassNames("elektronValueTipLabel");
	}

	void ValueTip::show(Rml::Element& _knob, const std::string& _name, const std::string& _value)
	{
		const auto text = _name + " <span>" + _value + "</span>";
		if(text != m_text)
		{
			m_text = text;
			m_label->SetInnerRML(text);
		}
		if(m_knob == &_knob)
			return;
		m_knob = &_knob;
		const auto* const context = m_body.GetContext();
		const auto scale = context ? context->GetDensityIndependentPixelRatio() : 1.0f;
		const auto offset = (_knob.GetAbsoluteOffset(Rml::BoxArea::Border)
			- m_body.GetAbsoluteOffset(Rml::BoxArea::Padding)) / scale;
		const auto width = _knob.GetBox().GetSize(Rml::BoxArea::Border).x / scale;
		m_element->SetProperty(Rml::PropertyId::Left,
			Rml::Property(std::max(0.0f, offset.x + (width - g_width) / 2), Rml::Unit::DP));
		m_element->SetProperty(Rml::PropertyId::Top,
			Rml::Property(std::max(0.0f, offset.y - g_height - g_gap), Rml::Unit::DP));
		m_element->SetClass("shown", true);
	}

	void ValueTip::hide()
	{
		if(!m_knob)
			return;
		m_knob = nullptr;
		m_element->SetClass("shown", false);
	}
}
