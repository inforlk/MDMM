#include "mdMeterLights.h"

#include "juceRmlUi/rmlElemCanvas.h"

#include "RmlUi/Core/Element.h"

#include <juce_graphics/juce_graphics.h>

namespace mdJucePlugin::board
{
	juceRmlUi::ElemCanvas* addLightsCanvas(Rml::Element& _view, const float _x, const float _y, const float _width,
		const float _height, std::function<void(juce::Graphics&)> _paint)
	{
		auto* canvas = juceRmlUi::ElemCanvas::create(&_view);
		canvas->setClearEveryFrame(true);
		canvas->setPixelAligned(true);
		canvas->SetProperty(Rml::PropertyId::PointerEvents, Rml::Style::PointerEvents::None);
		canvas->SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Absolute);
		canvas->SetProperty(Rml::PropertyId::Left, Rml::Property(_x, Rml::Unit::DP));
		canvas->SetProperty(Rml::PropertyId::Top, Rml::Property(_y, Rml::Unit::DP));
		canvas->SetProperty(Rml::PropertyId::Width, Rml::Property(_width, Rml::Unit::DP));
		canvas->SetProperty(Rml::PropertyId::Height, Rml::Property(_height, Rml::Unit::DP));
		canvas->setRepaintGraphicsCallback([canvas, _x, _y, _width, paint = std::move(_paint)](const juce::Image&,
			juce::Graphics& _g)
		{
			const auto size = canvas->GetBox().GetSize(Rml::BoxArea::Content);
			if(size.x <= 0)
				return;
			juce::Graphics::ScopedSaveState state(_g);
			_g.addTransform(juce::AffineTransform::translation(-_x, -_y).scaled(size.x / _width));
			paint(_g);
		});
		return canvas;
	}
}
