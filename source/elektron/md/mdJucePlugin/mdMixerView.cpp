#include "mdMixerView.h"

#include "mdBoardStyle.h"

#include "juceRmlUi/rmlElemCanvas.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "RmlUi/Core/ElementDocument.h"

#include <cmath>

namespace mdJucePlugin
{
	using namespace board;

	namespace
	{
		constexpr float g_topBar = SequencerModel::g_topBar;
		constexpr float g_maxValue = 127.0f;
		constexpr float g_sliderHeight = 17.0f;
		constexpr float g_sliderPitch = 21.0f;
		constexpr float g_slidersTop = 94.0f;
		constexpr float g_maxSliderWidth = 150.0f;
		constexpr float g_capWidth = 26.0f;
		constexpr float g_capHeight = 22.0f;
		constexpr float g_slotWidth = 6.0f;
		constexpr float g_silentAlpha = 0.45f;
		constexpr uint32_t g_cap = 0x8d949e;
		constexpr uint32_t g_capHot = 0xa3aab4;
		constexpr uint32_t g_capTop = 0xa9b0ba;
		constexpr float g_tempoDrag = 3.0f;	// dp per bpm

		constexpr float g_lightPitch = 6.0f;
		constexpr float g_meterRange = 48.0f;		// dB below full scale
		constexpr float g_meterFall = 40.0f;		// dB per second
		constexpr float g_loud = 0.75f;				// from -12 dB
		constexpr float g_tooLoud = 0.94f;			// from -3 dB
		constexpr double g_peakMilliseconds = 1000.0;
		constexpr double g_meterMilliseconds = 30.0;	// between two looks
		constexpr uint32_t g_lightOff = 0x30343a;
		constexpr uint32_t g_lightOn = 0x5fc46b;
		constexpr uint32_t g_lightLoud = 0xe3b341;
		constexpr uint32_t g_lightTooLoud = 0xe0574f;

		juce::Rectangle<float> rect(const SequencerModel::Rect& _r)
		{
			return {_r.x, _r.y, _r.w, _r.h};
		}

		bool inside(const SequencerModel::Rect& _r, const float _x, const float _y)
		{
			return _x >= _r.x && _x < _r.x + _r.w && _y >= _r.y && _y < _r.y + _r.h;
		}

		bool isMonomachine(const SequencerView& _board)
		{
			return _board.model().model() == md::MachineModel::Monomachine;
		}
	}

	MixerView::MixerView(SequencerView& _board, Rml::Element& _body, Press _press, Close _close, Open _open,
		SetKit _setKit, SetTempo _setTempo, Default _default)
		: m_board(_board)
		, m_press(std::move(_press))
		, m_close(std::move(_close))
		, m_setKit(std::move(_setKit))
		, m_setTempo(std::move(_setTempo))
		, m_default(std::move(_default))
		, m_sliders(isMonomachine(_board) ? std::vector<Slider>{{14, "PAN"}, {28, "DEL"}}
			: std::vector<Slider>{{18, "PAN"}, {19, "DEL"}, {20, "REV"}})
		, m_level(isMonomachine(_board) ? 56 : 24)
		// Between DC IN and POWER, which leave less room than the other button has.
		, m_button(_body, "mixerButton", "Mixer", isMonomachine(_board) ? 964.5f : 989.5f, 52.0f,
			std::move(_open))
	{
		auto* doc = _body.GetOwnerDocument();
		// Over the panel, at its size, as the pattern board.
		auto view = doc->CreateElement("div");
		view->SetId("mixerView");
		view->SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Absolute);
		view->SetProperty(Rml::PropertyId::Left, Rml::Property(0.0f, Rml::Unit::DP));
		view->SetProperty(Rml::PropertyId::Top, Rml::Property(0.0f, Rml::Unit::DP));
		view->SetProperty(Rml::PropertyId::Width, Rml::Property(model().width(), Rml::Unit::DP));
		view->SetProperty(Rml::PropertyId::Height, Rml::Property(model().height(), Rml::Unit::DP));
		view->SetProperty(Rml::PropertyId::ZIndex, Rml::Property(100.0f, Rml::Unit::NUMBER));
		view->SetProperty(Rml::PropertyId::BackgroundColor, Rml::Property(Rml::Colourb(0x11, 0x13, 0x15),
			Rml::Unit::COLOUR));
		view->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		m_view = _body.AppendChild(std::move(view));

		m_canvas = juceRmlUi::ElemCanvas::create(m_view);
		m_canvas->setClearEveryFrame(true);
		m_canvas->setPixelAligned(true);
		// RmlUi sends Drag events only to an element marked draggable.
		m_canvas->SetProperty(Rml::PropertyId::Drag, Rml::Style::Drag::Drag);
		m_canvas->setRepaintGraphicsCallback([this](const juce::Image&, juce::Graphics& _g) { paint(_g); });
		const auto first = meterRect(0);
		m_trackLights = addCanvas({0.0f, first.y, model().width(), first.h}, [this](juce::Graphics& _g)
		{
			for(int t = 0; t < model().tracks(); ++t)
				paintMeter(_g, meterRect(t), &m_trackMeters[static_cast<size_t>(t)]);
		});
		auto main = mainMeterRect(0);
		main.h = mainMeterRect(1).y + mainMeterRect(1).h - main.y;
		m_mainLights = addCanvas(main, [this](juce::Graphics& _g)
		{
			for(int o = 0; o < static_cast<int>(m_mainMeters.size()); ++o)
				paintMeter(_g, mainMeterRect(o), &m_mainMeters[static_cast<size_t>(o)]);
		});
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mousedown, [this](Rml::Event& _e) { onMouseDown(_e); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Drag, [this](Rml::Event& _e) { onDrag(_e); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Dragend, [this](Rml::Event&) { onMouseUp(); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mouseup, [this](Rml::Event&) { onMouseUp(); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Dblclick, [this](Rml::Event& _e) { onDoubleClick(_e); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mousemove, [this](Rml::Event& _e) { onMouseMove(_e); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mouseout, [this](Rml::Event&)
		{
			if(m_down.kind != Kind::None)
				return;
			m_hover = {};
			repaint();
		});
	}

	MixerView::~MixerView()
	{
		if(m_open)
			m_board.follow({});
	}

	void MixerView::setOpen(const bool _open)
	{
		if(_open == m_open)
			return;
		onMouseUp();
		m_hover = {};
		m_open = _open;
		m_trackMeters = {};
		m_mainMeters = {};
		m_trackLights->repaint();
		m_mainLights->repaint();
		if(_open)
			m_view->RemoveProperty(Rml::PropertyId::Display);
		else
			m_view->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		m_board.follow(_open ? SequencerView::Followed([this] { repaint(); }) : SequencerView::Followed());
		repaint();
	}

	juceRmlUi::ElemCanvas* MixerView::addCanvas(const Rect& _area, std::function<void(juce::Graphics&)> _paint)
	{
		auto* canvas = juceRmlUi::ElemCanvas::create(m_view);
		canvas->setClearEveryFrame(true);
		canvas->setPixelAligned(true);
		canvas->SetProperty(Rml::PropertyId::PointerEvents, Rml::Style::PointerEvents::None);
		canvas->SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Absolute);
		canvas->SetProperty(Rml::PropertyId::Left, Rml::Property(_area.x, Rml::Unit::DP));
		canvas->SetProperty(Rml::PropertyId::Top, Rml::Property(_area.y, Rml::Unit::DP));
		canvas->SetProperty(Rml::PropertyId::Width, Rml::Property(_area.w, Rml::Unit::DP));
		canvas->SetProperty(Rml::PropertyId::Height, Rml::Property(_area.h, Rml::Unit::DP));
		canvas->setRepaintGraphicsCallback([canvas, _area, paint = std::move(_paint)](const juce::Image&,
			juce::Graphics& _g)
		{
			const auto size = canvas->GetBox().GetSize(Rml::BoxArea::Content);
			if(size.x <= 0)
				return;
			juce::Graphics::ScopedSaveState state(_g);
			_g.addTransform(juce::AffineTransform::translation(-_area.x, -_area.y).scaled(size.x / _area.w));
			paint(_g);
		});
		return canvas;
	}

	void MixerView::tick(const std::shared_ptr<md::RamBridge>& _bridge, const double _nowMilliseconds)
	{
		if(!m_open || !_bridge || (_nowMilliseconds >= m_metersAt && _nowMilliseconds < m_metersAt + g_meterMilliseconds))
			return;
		const auto elapsed = std::clamp(_nowMilliseconds - m_metersAt, 0.0, 200.0);
		m_metersAt = _nowMilliseconds;
		const auto levels = _bridge->meters().take();
		bool changed = false;
		for(int t = 0; t < model().tracks(); ++t)
		{
			const auto i = static_cast<size_t>(t);
			changed |= advance(m_trackMeters[i], levels.tracks[i], lights(meterRect(t)), _nowMilliseconds, elapsed);
		}
		if(changed)
			m_trackLights->repaint();
		changed = false;
		for(size_t i = 0; i < m_mainMeters.size(); ++i)
			changed |= advance(m_mainMeters[i], levels.main[i], lights(mainMeterRect(static_cast<int>(i))),
				_nowMilliseconds, elapsed);
		if(changed)
			m_mainLights->repaint();
	}

	int MixerView::lights(const Rect& _area)
	{
		return static_cast<int>(std::max(_area.w, _area.h) / g_lightPitch);
	}

	// Up at once, down slowly. Whether a light changed.
	bool MixerView::advance(Meter& _meter, const float _level, const int _lights, const double _now, const double _elapsed)
	{
		const auto now = _level > 0.0f
			? std::clamp(1.0f + 20.0f * std::log10(_level) / g_meterRange, 0.0f, 1.0f) : 0.0f;
		const auto fallen = _meter.level - g_meterFall / g_meterRange * static_cast<float>(_elapsed / 1000.0);
		_meter.level = std::max({now, fallen, 0.0f});
		if(_meter.level >= _meter.peak || _now >= _meter.peakUntil)
		{
			_meter.peak = _meter.level;
			_meter.peakUntil = _now + g_peakMilliseconds;
		}
		const auto lit = static_cast<int>(std::lround(_meter.level * static_cast<float>(_lights)));
		const auto peakLight = static_cast<int>(std::lround(_meter.peak * static_cast<float>(_lights))) - 1;
		const bool changed = lit != _meter.lit || peakLight != _meter.peakLight;
		_meter.lit = lit;
		_meter.peakLight = peakLight;
		return changed;
	}

	int MixerView::param(const Hit& _hit) const
	{
		return _hit.kind == Kind::Fader ? m_level : m_sliders[static_cast<size_t>(_hit.slider)].param;
	}

	int MixerView::value(const int _track, const int _param) const
	{
		if(!model().hasView() || _track < 0)
			return -1;
		const auto& kit = model().view().kit;
		const auto track = static_cast<size_t>(_track);
		const auto v = _param == m_level ? kit.levels[track] : kit.params[track][static_cast<size_t>(_param)];
		return v > 127 ? -1 : v;
	}

	// Geometry

	MixerView::Rect MixerView::playButton() const { return {128.0f, 10.0f, 34.0f, 24.0f}; }
	MixerView::Rect MixerView::tempoBox() const { return {170.0f, 10.0f, 86.0f, 24.0f}; }
	MixerView::Rect MixerView::panelButton() const { return {model().width() - 72.0f, 10.0f, 60.0f, 24.0f}; }

	MixerView::Rect MixerView::sliderRect(const int _track, const int _slider) const
	{
		const auto cw = columnWidth();
		const auto w = std::min(cw - 12.0f, g_maxSliderWidth);
		return {cw * static_cast<float>(_track) + (cw - w) / 2, g_slidersTop + g_sliderPitch * static_cast<float>(_slider),
			w, g_sliderHeight};
	}

	MixerView::Rect MixerView::faderRect(const int _track) const
	{
		const auto top = g_slidersTop + g_sliderPitch * static_cast<float>(m_sliders.size()) + 16.0f;
		// To the left of the middle, as the meter is at its right.
		const auto x = columnWidth() * (static_cast<float>(_track) + 0.5f) - (isMonomachine(m_board) ? 10.0f : 7.0f);
		return {x - g_slotWidth / 2, top, g_slotWidth,
			model().height() - 72.0f - top};
	}

	MixerView::Rect MixerView::meterRect(const int _track) const
	{
		const auto fader = faderRect(_track);
		const auto mm = isMonomachine(m_board);
		return {fader.x + fader.w / 2 + (mm ? 24.0f : 19.0f), fader.y, mm ? 12.0f : 8.0f, fader.h};
	}

	MixerView::Rect MixerView::mainMeterRect(const int _output) const
	{
		return {model().width() - 283.0f, 14.0f + 10.0f * static_cast<float>(_output), 192.0f, 6.0f};
	}

	MixerView::Rect MixerView::muteRect(const int _track) const
	{
		const auto w = std::min(34.0f, columnWidth() / 2 - 10.0f);
		return {columnWidth() * (static_cast<float>(_track) + 0.5f) - w - 2.0f, model().height() - 39.0f, w, 22.0f};
	}

	MixerView::Rect MixerView::soloRect(const int _track) const
	{
		auto r = muteRect(_track);
		r.x += r.w + 4.0f;
		return r;
	}

	float MixerView::faderTravel() const
	{
		return faderRect(0).h - g_capHeight;
	}

	MixerView::Hit MixerView::hitTest(const float _x, const float _y) const
	{
		if(inside(playButton(), _x, _y))
			return {Kind::Play};
		if(inside(panelButton(), _x, _y))
			return {Kind::Panel};
		if(!model().hasView())
			return {};
		if(inside(tempoBox(), _x, _y))
			return {Kind::Tempo};
		const auto track = static_cast<int>(std::floor(_x / columnWidth()));
		if(track < 0 || track >= model().tracks())
			return {};
		for(int s = 0; s < static_cast<int>(m_sliders.size()); ++s)
			if(inside(sliderRect(track, s), _x, _y))
				return {Kind::Slider, track, s};
		if(inside(muteRect(track), _x, _y))
			return {Kind::Mute, track};
		if(inside(soloRect(track), _x, _y))
			return {Kind::Solo, track};
		auto fader = faderRect(track);
		fader.x -= 20.0f;
		fader.w += 40.0f;
		if(inside(fader, _x, _y))
			return {Kind::Fader, track};
		return {};
	}

	// Painting

	void MixerView::repaint()
	{
		if(m_canvas && m_open)
			m_canvas->repaint();
	}

	void MixerView::paint(juce::Graphics& _g) const
	{
		const auto size = m_canvas->GetBox().GetSize(Rml::BoxArea::Content);
		const auto w = model().width();
		if(size.x <= 0 || w <= 0)
			return;
		juce::Graphics::ScopedSaveState state(_g);
		_g.addTransform(juce::AffineTransform::scale(size.x / w));
		_g.setColour(rgb(g_timeline));
		_g.fillRect(0.0f, 0.0f, w, model().height());
		for(int t = 0; t < model().tracks(); ++t)
			paintTrack(_g, t);
		paintTopBar(_g);
	}

	void MixerView::paintTopBar(juce::Graphics& _g) const
	{
		const auto& m = model();
		const auto w = m.width();
		_g.setColour(rgb(g_bar));
		_g.fillRect(0.0f, 0.0f, w, g_topBar);
		_g.setColour(juce::Colours::white.withAlpha(0.07f));
		_g.fillRect(0.0f, 0.0f, w, 1.0f);
		_g.setColour(rgb(g_edge));
		_g.fillRect(0.0f, g_topBar - 1.0f, w, 1.0f);
		text(_g, isMonomachine(m_board) ? "Monomachine" : "Machinedrum", {16, 0, 112, g_topBar}, 13.0f, rgb(g_bright),
			juce::Justification::centredLeft, true);

		const auto play = rect(playButton());
		_g.setColour(rgb(m_hover.kind == Kind::Play ? g_tabOn : g_button));
		_g.fillRoundedRectangle(play, 4.0f);
		_g.setColour(rgb(g_bright));
		const auto c = play.getCentre();
		if(m.playing())
			_g.fillRect(c.x - 4.5f, c.y - 4.5f, 9.0f, 9.0f);
		else
		{
			juce::Path triangle;
			triangle.addTriangle(c.x - 3.5f, c.y - 5.0f, c.x - 3.5f, c.y + 5.0f, c.x + 5.0f, c.y);
			_g.fillPath(triangle);
		}

		if(m.hasView())
		{
			// In tenths of a bpm while dragged; the machine keeps it in 24ths.
			const auto held = m_down.kind == Kind::Tempo;
			const auto hot = held || m_hover.kind == Kind::Tempo;
			const auto tenths = held ? m_sent : (m.tempo() * 10 + 12) / 24;
			_g.setColour(rgb(hot ? g_tabOn : g_well));
			_g.fillRoundedRectangle(rect(tempoBox()), 4.0f);
			text(_g, std::to_string(tenths / 10) + '.' + std::to_string(tenths % 10) + " bpm", rect(tempoBox()), 12.5f,
				rgb(hot ? g_bright : g_text), juce::Justification::centred);
			text(_g, "Kit", {272, 0, 24, g_topBar}, 12.5f, rgb(g_label));
			text(_g, m.kitName(), {296, 0, 180, g_topBar}, 12.5f, rgb(g_text));
		}
		text(_g, "MAIN", {mainMeterRect(0).x - 50.0f, 0, 42, g_topBar}, 10.5f, rgb(g_label),
			juce::Justification::centredRight);
		for(int o = 0; o < static_cast<int>(m_mainMeters.size()); ++o)
			paintMeter(_g, mainMeterRect(o), nullptr);
		text(_g, "Mixer", {w / 2 - 60, 0, 120, g_topBar}, 13.0f, rgb(g_bright), juce::Justification::centred);

		const auto panel = rect(panelButton());
		_g.setColour(rgb(m_hover.kind == Kind::Panel ? g_tabOn : g_button));
		_g.fillRoundedRectangle(panel, 4.0f);
		text(_g, "Panel", panel, 13.0f, rgb(g_bright), juce::Justification::centred);
	}

	void MixerView::paintTrack(juce::Graphics& _g, const int _track) const
	{
		const auto& m = model();
		const auto w = columnWidth();
		const auto x = w * static_cast<float>(_track);
		_g.setColour(rgb(_track % 2 ? g_rowB : g_rowA));
		_g.fillRect(x, g_topBar, w, m.height() - g_topBar);
		_g.setColour(rgb(g_edge));
		_g.fillRect(x + w - 0.5f, g_topBar, 1.0f, m.height() - g_topBar);
		if(!m.hasView())
			return;

		// A track that does not sound, by its own mute or another's solo, is dimmed.
		const auto alpha = m.silent(_track) ? g_silentAlpha : 1.0f;
		_g.setColour(rgb(m.trackColour(_track), alpha));
		_g.fillRect(x, g_topBar, w - 1.0f, 3.0f);
		// The panel's names of the MD's tracks.
		static constexpr const char* names[] = {"BD", "SD", "HT", "MT", "LT", "CP", "RS", "CB", "CH", "OH", "RC", "CC",
			"M1", "M2", "M3", "M4"};
		text(_g, isMonomachine(m_board) ? "Track " + std::to_string(_track + 1) : names[_track & 15],
			{x + 2, 53, w - 4, 18}, 13.0f, rgb(g_bright, alpha), juce::Justification::centred, true);
		const auto name = utf8(m.trackName(_track));
		auto size = 10.5f;
		while(size > 8.0f && juce::Font(size).getStringWidthFloat(name) > w - 6.0f)
			size -= 0.5f;
		text(_g, m.trackName(_track), {x + 2, 71, w - 4, 15}, size, rgb(g_label, alpha), juce::Justification::centred);

		for(int s = 0; s < static_cast<int>(m_sliders.size()); ++s)
			paintSlider(_g, _track, s, alpha);
		paintFader(_g, _track, alpha);

		const auto button = [&](const Rect& _r, const Kind _kind, const char* _label, const bool _on,
			const uint32_t _onColour)
		{
			const auto hot = m_hover == Hit{_kind, _track};
			_g.setColour(rgb(_on ? _onColour : g_button, _on && hot ? 0.85f : 1.0f));
			_g.fillRoundedRectangle(rect(_r), 3.0f);
			text(_g, _label, rect(_r), 11.5f, rgb(_on ? g_onText : hot ? g_bright : g_label), juce::Justification::centred,
				true);
		};
		button(muteRect(_track), Kind::Mute, "M", m.muted(_track), g_muteOn);
		button(soloRect(_track), Kind::Solo, "S", m.soloed(_track), g_soloOn);
	}

	// The lights that are on, or without a meter all of them, off.
	void MixerView::paintMeter(juce::Graphics& _g, const Rect& _area, const Meter* _meter) const
	{
		const auto count = lights(_area);
		const bool upright = _area.h > _area.w;
		const auto pitch = (upright ? _area.h : _area.w) / static_cast<float>(count);
		for(int i = 0; i < count; ++i)
		{
			if(_meter && i >= _meter->lit && i != _meter->peakLight)
				continue;
			const auto place = (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
			const auto from = pitch * static_cast<float>(i) + 1.0f;
			_g.setColour(rgb(!_meter ? g_lightOff : place > g_tooLoud ? g_lightTooLoud : place > g_loud ? g_lightLoud
				: g_lightOn));
			if(upright)
				_g.fillRect(_area.x, _area.y + _area.h - from - (pitch - 2.0f), _area.w, pitch - 2.0f);
			else
				_g.fillRect(_area.x + from, _area.y, pitch - 2.0f, _area.h);
		}
	}

	void MixerView::paintSlider(juce::Graphics& _g, const int _track, const int _slider, const float _alpha) const
	{
		const auto& slider = m_sliders[static_cast<size_t>(_slider)];
		const auto r = rect(sliderRect(_track, _slider));
		const Hit self{Kind::Slider, _track, _slider};
		const auto hot = m_down == self || (m_down.kind == Kind::None && m_hover == self);
		const auto bipolar = model().bipolar(slider.param);
		const auto v = value(_track, slider.param);
		{
			juce::Graphics::ScopedSaveState state(_g);
			juce::Path well;
			well.addRoundedRectangle(r, 2.5f);
			_g.reduceClipRegion(well);
			_g.setColour(rgb(hot ? g_sliderWellHot : g_sliderWell));
			_g.fillRect(r);
			const auto xOf = [&](const int _value)
			{
				return r.getX() + r.getWidth() * static_cast<float>(_value) / g_maxValue;
			};
			if(v >= 0)
			{
				const auto zero = bipolar ? xOf(64) : r.getX();
				auto from = std::min(zero, xOf(v));
				auto to = std::max(zero, xOf(v));
				// A value at the start, or at the middle, still shows as a hairline.
				if(to - from < 1.5f)
				{
					from = std::clamp(from - 0.75f, r.getX(), r.getRight() - 1.5f);
					to = from + 1.5f;
				}
				_g.setColour(rgb(hot ? g_faint : g_sliderFillHot, _alpha));
				_g.fillRect(juce::Rectangle<float>::leftTopRightBottom(from, r.getY(), to, r.getBottom()));
			}
			if(bipolar)
			{
				_g.setColour(rgb(g_faint));
				_g.fillRect(xOf(64) - 0.5f, r.getY(), 1.0f, r.getHeight());
			}
		}
		const auto inner = r.reduced(5.0f, 0.0f);
		text(_g, slider.label, inner, 9.5f, rgb(hot ? g_bright : g_label, _alpha));
		text(_g, model().valueText(slider.param, v), inner, 9.5f, rgb(hot ? g_bright : g_text, _alpha),
			juce::Justification::centredRight);
	}

	void MixerView::paintFader(juce::Graphics& _g, const int _track, const float _alpha) const
	{
		const auto slot = rect(faderRect(_track));
		const auto x = slot.getCentreX();
		const auto v = value(_track, m_level);
		const auto yOf = [&](const float _value)
		{
			return slot.getBottom() - g_capHeight / 2 - faderTravel() * _value / g_maxValue;
		};
		_g.setColour(rgb(g_off));
		for(const auto mark : {0.0f, 32.0f, 64.0f, 96.0f, g_maxValue})
			_g.fillRect(x - 22.0f, yOf(mark) - 0.5f, 8.0f, 1.0f);
		paintMeter(_g, meterRect(_track), nullptr);
		_g.setColour(rgb(g_timeline));
		_g.fillRoundedRectangle(slot, g_slotWidth / 2);
		if(v < 0)
			return;
		const auto y = yOf(static_cast<float>(v));
		_g.setColour(rgb(model().trackColour(_track), 0.8f * _alpha));
		_g.fillRoundedRectangle(slot.withTop(y), g_slotWidth / 2);

		const Hit self{Kind::Fader, _track};
		const auto hot = m_down == self || (m_down.kind == Kind::None && m_hover == self);
		const juce::Rectangle<float> cap(x - g_capWidth / 2, y - g_capHeight / 2, g_capWidth, g_capHeight);
		_g.setColour(rgb(hot ? g_capHot : g_cap));
		_g.fillRoundedRectangle(cap, 3.5f);
		_g.setColour(rgb(hot ? g_bright : g_capTop));
		_g.fillRoundedRectangle(cap.withHeight(8.0f), 3.5f);
		_g.setColour(rgb(g_edge));
		_g.drawRoundedRectangle(cap, 3.5f, 1.0f);
		_g.setColour(rgb(g_onText));
		_g.fillRect(cap.getX(), y - 1.0f, g_capWidth, 2.0f);
		text(_g, std::to_string(v), {columnWidth() * (static_cast<float>(_track) + 0.5f) - 24.0f, slot.getBottom() + 6.0f, 48.0f, 18.0f}, 12.0f,
			rgb(hot ? g_bright : g_text, _alpha), juce::Justification::centred);
	}

	// The pointer

	bool MixerView::pointer(const Rml::Event& _event, float& _x, float& _y) const
	{
		const auto mouse = juceRmlUi::helper::getMousePos(_event);
		const auto offset = m_canvas->GetAbsoluteOffset(Rml::BoxArea::Content);
		const auto size = m_canvas->GetBox().GetSize(Rml::BoxArea::Content);
		if(size.x <= 0 || size.y <= 0)
			return false;
		_x = (mouse.x - offset.x) / size.x * model().width();
		_y = (mouse.y - offset.y) / size.y * model().height();
		return true;
	}

	void MixerView::onMouseMove(const Rml::Event& _event)
	{
		// A drag keeps what it took hold of.
		float x, y;
		if(m_down.kind != Kind::None || !pointer(_event, x, y))
			return;
		const auto hit = hitTest(x, y);
		if(hit == m_hover)
			return;
		m_hover = hit;
		repaint();
	}

	void MixerView::onMouseDown(Rml::Event& _event)
	{
		onMouseUp();
		if(juceRmlUi::helper::getMouseButton(_event) != juceRmlUi::MouseButton::Left
			|| juceRmlUi::helper::isContextMenu(_event))
			return;
		float x, y;
		if(!pointer(_event, x, y))
			return;
		// The event goes on: RmlUi starts no drag on one that was stopped.
		const auto hit = hitTest(x, y);
		switch(hit.kind)
		{
		case Kind::None:
			return;
		case Kind::Panel:
			if(m_close)
				m_close();
			return;
		case Kind::Mute:
			m_board.clickMute(hit.track);
			return;
		case Kind::Solo:
			// As on the pattern board: alone, or with a key held added to the others.
			m_board.clickSolo(hit.track, juceRmlUi::helper::getKeyModCtrl(_event)
				|| juceRmlUi::helper::getKeyModCommand(_event) || juceRmlUi::helper::getKeyModShift(_event));
			return;
		case Kind::Play:
			m_transport = model().playing() ? md::PanelControl::Stop : md::PanelControl::Play;
			m_down = hit;
			if(m_press)
				m_press(m_transport, true);
			return;
		case Kind::Tempo:
			m_sent = (model().tempo() * 10 + 12) / 24;
			break;
		case Kind::Slider:
		case Kind::Fader:
			m_sent = value(hit.track, param(hit));
			if(m_sent < 0)
				return;
			break;
		}
		m_down = hit;
		m_start = static_cast<float>(m_sent);
		m_moved = 0;
		m_last = hit.kind == Kind::Slider ? x - y : -y;
		repaint();
	}

	void MixerView::onDrag(Rml::Event& _event)
	{
		float x, y;
		if((m_down.kind != Kind::Tempo && m_down.kind != Kind::Slider && m_down.kind != Kind::Fader)
			|| !pointer(_event, x, y))
			return;
		_event.StopPropagation();
		const auto shift = juceRmlUi::helper::getKeyModShift(_event);
		const auto fine = shift || juceRmlUi::helper::getKeyModCtrl(_event) || juceRmlUi::helper::getKeyModCommand(_event);
		// A slider's width and the fader's travel are the whole range.
		const auto perPixel = m_down.kind == Kind::Slider ? g_maxValue / sliderRect(0, 0).w
			: m_down.kind == Kind::Fader ? g_maxValue / faderTravel() : 10.0f / g_tempoDrag;
		const auto position = m_down.kind == Kind::Slider ? x - y : -y;
		// Added up move by move, so pressing or letting go of the fine key does not make the value jump.
		m_moved += (position - m_last) * perPixel / (!fine ? 1.0f : m_down.kind == Kind::Tempo && shift ? 10.0f : 4.0f);
		m_last = position;
		if(m_down.kind == Kind::Tempo)
		{
			// Whole bpm, and with shift tenths.
			auto tempo = static_cast<int>(std::lround(m_start + m_moved));
			if(!shift)
				tempo = static_cast<int>(m_start) + static_cast<int>(std::lround(m_moved / 10.0f)) * 10;
			tempo = std::clamp(tempo, 300, 3000);
			if(tempo == m_sent)
				return;
			m_sent = tempo;
			if(m_setTempo)
				m_setTempo((tempo * 24 + 5) / 10);
		}
		else
		{
			const auto v = std::clamp(static_cast<int>(std::lround(m_start + m_moved)), 0, 127);
			if(v == m_sent)
				return;
			m_sent = v;
			if(m_setKit)
				m_setKit(m_down.track, param(m_down), v);
		}
		repaint();
	}

	void MixerView::onMouseUp()
	{
		if(m_down.kind == Kind::None)
			return;
		if(m_down.kind == Kind::Play && m_press)
			m_press(m_transport, false);
		m_down = {};
		repaint();
	}

	void MixerView::onDoubleClick(Rml::Event& _event)
	{
		float x, y;
		if(!pointer(_event, x, y))
			return;
		const auto hit = hitTest(x, y);
		if(hit.kind != Kind::Slider && hit.kind != Kind::Fader)
			return;
		_event.StopPropagation();
		// The button coming up ends the double click, not a drag.
		m_down = {};
		if(m_setKit && m_default)
			m_setKit(hit.track, param(hit), m_default(hit.track, param(hit)));
		repaint();
	}
}
