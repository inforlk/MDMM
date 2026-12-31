#include "mdSequencerView.h"

#include "mdBoardStyle.h"
#include "mdPatternMidi.h"

#include "juceRmlUi/rmlDragData.h"
#include "juceRmlUi/rmlDragSource.h"
#include "juceRmlUi/rmlElemCanvas.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"

#include <juce_graphics/juce_graphics.h>

#include <algorithm>
#include <cmath>

namespace mdJucePlugin
{
	using namespace board;

	namespace
	{
		using Model = SequencerModel;
		using HitKind = SequencerModel::HitKind;

		juce::Rectangle<float> rect(const Model::Rect& _r)
		{
			return {_r.x, _r.y, _r.w, _r.h};
		}

		enum class Align
		{
			Left,
			Centre,
			Right
		};

		// Text on a baseline, as the mockups place it.
		void textAt(juce::Graphics& _g, const std::string& _text, const float _x, const float _baseline, const float _size,
			const juce::Colour _colour, const Align _align = Align::Left)
		{
			const juce::Font font(_size);
			const auto s = utf8(_text);
			auto x = _x;
			if(_align != Align::Left)
			{
				const auto w = font.getStringWidthFloat(s);
				x -= _align == Align::Centre ? w / 2 : w;
			}
			juce::GlyphArrangement glyphs;
			glyphs.addLineOfText(font, s, x, _baseline);
			_g.setColour(_colour);
			glyphs.draw(_g);
		}

		void circle(juce::Graphics& _g, const float _x, const float _y, const float _r)
		{
			_g.fillEllipse(_x - _r, _y - _r, 2 * _r, 2 * _r);
		}

		void stroke(juce::Graphics& _g, const juce::Path& _path, const float _width)
		{
			_g.strokePath(_path, juce::PathStrokeType(_width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
		}

		// A small arrow pointing down: it opens something.
		void chevron(juce::Graphics& _g, const float _cx, const float _cy)
		{
			juce::Path p;
			p.startNewSubPath(_cx - 3.5f, _cy - 1.75f);
			p.lineTo(_cx, _cy + 1.75f);
			p.lineTo(_cx + 3.5f, _cy - 1.75f);
			stroke(_g, p, 1.5f);
		}

		// A launch triangle, pointing right, _h tall.
		void triangle(juce::Graphics& _g, const float _cx, const float _cy, const float _h)
		{
			juce::Path p;
			p.addTriangle(_cx - _h * 0.35f, _cy - _h / 2, _cx - _h * 0.35f, _cy + _h / 2, _cx + _h * 0.5f, _cy);
			_g.fillPath(p);
		}

		// Undo: an arrow back, its tail curling round below; redo is its mirror image.
		void undoIcon(juce::Graphics& _g, const float _cx, const float _cy, const bool _redo)
		{
			const auto x = [&](const float _dx) { return _redo ? _cx - _dx : _cx + _dx; };
			juce::Path p;
			p.startNewSubPath(x(-5.0f), _cy - 2.0f);
			p.lineTo(x(1.5f), _cy - 2.0f);
			p.quadraticTo(x(5.5f), _cy - 2.0f, x(5.5f), _cy + 1.5f);
			p.quadraticTo(x(5.5f), _cy + 5.0f, x(1.5f), _cy + 5.0f);
			p.lineTo(x(-1.0f), _cy + 5.0f);
			p.startNewSubPath(x(-2.0f), _cy - 5.0f);
			p.lineTo(x(-5.0f), _cy - 2.0f);
			p.lineTo(x(-2.0f), _cy + 1.0f);
			stroke(_g, p, 1.4f);
		}

		bool sameContent(const md::RamPatternView& _a, const md::RamPatternView& _b)
		{
			if(_a.pattern != _b.pattern || _a.length != _b.length || _a.trigs != _b.trigs || _a.notes != _b.notes
				|| _a.rowCount != _b.rowCount || _a.kit.name != _b.kit.name || _a.kit.machines != _b.kit.machines
				|| _a.kit.params != _b.kit.params || _a.kit.levels != _b.kit.levels || _a.mutes != _b.mutes || _a.flags != _b.flags
				|| _a.flagsAll != _b.flagsAll || _a.flagsAllOn != _b.flagsAllOn || _a.accentAmount != _b.accentAmount
				|| _a.swing != _b.swing || _a.tempoMultiplier != _b.tempoMultiplier || _a.scale != _b.scale
				|| _a.mmTrigs != _b.mmTrigs || _a.tempo != _b.tempo)
				return false;
			for(int r = 0; r < _a.rowCount; ++r)
			{
				const auto& x = _a.rows[static_cast<size_t>(r)];
				const auto& y = _b.rows[static_cast<size_t>(r)];
				if(x.track != y.track || x.param != y.param || x.values != y.values)
					return false;
			}
			return true;
		}

		// The firmware moves its clock byte only while playing; a step is at most half a second at 30 BPM.
		constexpr double g_playingTimeoutMilliseconds = 700.0;
		// RmlUi's wheel unit, in pixels.
		constexpr float g_wheelUnit = 80.0f;

		// A cued pattern's triangle blinks at this, and while stopped the cue is dropped after the timeout: the
		// machine takes a pattern at once then.
		constexpr double g_blinkMilliseconds = 300.0;
		constexpr double g_cueTimeoutMilliseconds = 1500.0;
		constexpr double g_muteTimeoutMilliseconds = 1000.0;
		constexpr double g_meterMilliseconds = 30.0;	// between two looks
		constexpr int g_meterLights = 8;
		// The second click of a double click does not take away the trig the first one put.
		constexpr double g_placedMilliseconds = 700.0;

		constexpr uint32_t g_trig = 0x6a717c;
		constexpr uint32_t g_mark = 0xa9b0ba;
	}

	// The MIDI button: out of the window, its drag becomes the system's drag of a file.
	class SequencerView::MidiDragSource : public juceRmlUi::DragSource
	{
	public:
		MidiDragSource(const SequencerView& _view, Rml::Element* _element) : DragSource(_element), m_view(_view) {}

		std::unique_ptr<juceRmlUi::DragData> createDragData() override
		{
			return std::make_unique<Data>(m_view);
		}

	private:
		struct Data : juceRmlUi::DragData
		{
			explicit Data(const SequencerView& _view) : view(_view) {}
			bool canExportAsFiles() const override { return true; }
			bool getFilesForExport(std::vector<std::string>& _files, bool& _filesAreTemporary) override
			{
				// Kept in the temporary folder, as the host may read it after the drop.
				_filesAreTemporary = false;
				const auto file = view.writeMidiFile();
				if(file.empty())
					return false;
				_files.push_back(file);
				return true;
			}
			const SequencerView& view;
		};

		const SequencerView& m_view;
	};

	SequencerView::SequencerView(const md::MachineModel _model, Rml::Element& _body, Press _press, Close _close,
		Open _open, SetKit _setKit, SetMute _setMute)
		: m_body(_body)
		, m_model(_model, bodyDp(_body, Rml::PropertyId::Width), bodyDp(_body, Rml::PropertyId::Height))
		, m_press(std::move(_press))
		, m_close(std::move(_close))
		, m_openBoard(std::move(_open))
		, m_setKit(std::move(_setKit))
		, m_setMute(std::move(_setMute))
	{
		auto* doc = m_body.GetOwnerDocument();
		if(!doc)
			return;
		// Over the panel, at its size: the panel stays laid out underneath, so closing the board shows it as it was.
		auto board = doc->CreateElement("div");
		board->SetId("sequencerBoard");
		board->SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Absolute);
		board->SetProperty(Rml::PropertyId::Left, Rml::Property(0.0f, Rml::Unit::DP));
		board->SetProperty(Rml::PropertyId::Top, Rml::Property(0.0f, Rml::Unit::DP));
		board->SetProperty(Rml::PropertyId::Width, Rml::Property(m_model.width(), Rml::Unit::DP));
		board->SetProperty(Rml::PropertyId::Height, Rml::Property(m_model.height(), Rml::Unit::DP));
		board->SetProperty(Rml::PropertyId::ZIndex, Rml::Property(100.0f, Rml::Unit::NUMBER));
		board->SetProperty(Rml::PropertyId::BackgroundColor, Rml::Property(Rml::Colourb(0x14, 0x16, 0x19),
			Rml::Unit::COLOUR));
		board->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		m_board = m_body.AppendChild(std::move(board));

		m_canvas = juceRmlUi::ElemCanvas::create(m_board);
		m_canvas->setClearEveryFrame(true);
		m_canvas->setPixelAligned(true);
		// RmlUi sends Drag events only to an element marked draggable.
		m_canvas->SetProperty(Rml::PropertyId::Drag, Rml::Style::Drag::Drag);
		m_canvas->setRepaintGraphicsCallback([this](const juce::Image& _image, juce::Graphics& _g)
		{
			paint(_image, _g);
		});
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mousedown, [this](Rml::Event& _e) { onMouseDown(_e); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Drag, [this](Rml::Event& _e) { onDrag(_e); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Dragend, [this](Rml::Event&) { onMouseUp(true); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mouseup, [this](Rml::Event&) { onMouseUp(true); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Dblclick, [this](Rml::Event& _e) { onDoubleClick(_e); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mousemove, [this](Rml::Event& _e) { onMouseMove(_e); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mousescroll, [this](Rml::Event& _e) { onScroll(_e); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mouseout, [this](Rml::Event&)
		{
			if(m_gesture == Gesture::Erase)
				onMouseUp(true);
			if(m_gesture == Gesture::None)
				setHover({});
		});
		const auto meters = m_model.meterRect(0);
		m_lights = addLightsCanvas(*m_board, meters.x, m_model.rowsTop(), meters.w,
			m_model.rowsBottom() - m_model.rowsTop(), [this](juce::Graphics& _g)
		{
			for(int t = 0; t < m_model.tracks(); ++t)
				paintLights(_g, m_model.meterRect(t), &m_meters[static_cast<size_t>(t)]);
		});
		// A button let go of off the board ends what it held too.
		juceRmlUi::EventListener::Add(doc, Rml::EventId::Mouseup, [this](Rml::Event&)
		{
			if(m_gesture == Gesture::Erase)
				onMouseUp(true);
		});
		createMidiButton();
		// Undo and redo keys reach the document, as nothing on the board takes the focus.
		juceRmlUi::EventListener::Add(doc, Rml::EventId::Keydown, [this](Rml::Event& _e) { onKeyDown(_e); });

		// The way back from the panel, after MIDI THRU; on the MM in the middle of its line and DC IN.
		m_openButton = std::make_unique<BoardButton>(m_body, "sequencerBoardButton", "PATTERN",
			_model == md::MachineModel::Machinedrum ? 901.0f : 880.0f, [this]
		{
			if(m_openBoard)
				m_openBoard();
		});
	}

	SequencerView::~SequencerView()
	{
		if(const auto bridge = m_bridge.lock())
			bridge->watchPattern(md::RamBridge::g_watchNone);
	}

	void SequencerView::setOpen(const bool _open)
	{
		if(!_open)
		{
			onMouseUp(false);
			m_model.closeMenu();
			m_model.closeMachines();
		}
		m_open = _open;
		m_meters = {};
		m_lights->repaint();
		const auto bridge = m_bridge.lock();
		if(m_openButton)
			m_openButton->show(!_open && bridge && bridge->isAvailable());
		if(m_board)
		{
			if(_open)
				m_board->RemoveProperty(Rml::PropertyId::Display);
			else
				m_board->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		}
		if(const auto bridge = m_bridge.lock())
			bridge->watchPattern(_open || m_followed ? m_model.watchedPattern() : md::RamBridge::g_watchNone);
		repaint();
	}

	void SequencerView::follow(Followed _followed)
	{
		m_followed = std::move(_followed);
		if(const auto bridge = m_bridge.lock())
			bridge->watchPattern(m_open || m_followed ? m_model.watchedPattern() : md::RamBridge::g_watchNone);
	}

	void SequencerView::clickMute(const int _track)
	{
		m_model.clickMute(_track);
		repaint();
	}

	void SequencerView::clickSolo(const int _track, const bool _add)
	{
		m_model.clickSolo(_track, _add);
		repaint();
	}

	void SequencerView::loadTracks(const std::string& _text)
	{
		onMouseUp(false);
		m_model.loadTracks(_text);
		repaint();
	}

	void SequencerView::tick(const std::shared_ptr<md::RamBridge>& _bridge, const double _nowMilliseconds)
	{
		m_bridge = _bridge;
		if(m_openButton)
			m_openButton->show(!m_open && _bridge && _bridge->isAvailable());
		if((!m_open && !m_followed) || !_bridge)
			return;

		sendPending();
		tickMeters(*_bridge, _nowMilliseconds);
		bool changed = false;
		const auto play = _bridge->latestPlay();
		const auto shown = m_model.shownPattern();
		m_model.setMachinePattern(play.pattern);
		changed |= m_model.shownPattern() != shown;
		changed |= tickPatterns(_nowMilliseconds);
		_bridge->watchPattern(m_model.watchedPattern());

		if(play.clock != m_lastClock)
		{
			m_lastClock = play.clock;
			m_lastClockChange = _nowMilliseconds;
		}
		const bool playing = _nowMilliseconds - m_lastClockChange < g_playingTimeoutMilliseconds;
		const auto before = m_model.playStep();
		const auto wasPlaying = m_model.playing();
		m_model.setStep(play.step, playing);
		changed |= m_model.playStep() != before || playing != wasPlaying;

		// Only the pattern shown: just after another is chosen the bridge still has the last one.
		if(_bridge->latestPattern(m_latest) && m_latest.block != m_lastBlock && m_model.wants(m_latest))
		{
			m_lastBlock = m_latest.block;
			if(!sameContent(m_latest, m_model.view()))
			{
				m_model.setView(m_latest);
				changed = true;
			}
		}

		// Mutes and solos reach the machine as its own mutes; what it does not take within a second, it keeps.
		if(m_model.hasView())
		{
			const auto machine = m_model.view().mutes;
			if(m_commandedMutes < 0)
				m_commandedMutes = machine;
			const auto wanted = m_model.wantedMutes();
			if(wanted != m_commandedMutes)
			{
				bool sent = true;
				for(int t = 0; t < m_model.tracks(); ++t)
					if((wanted ^ m_commandedMutes) >> t & 1)
						sent = m_setMute && m_setMute(t, (wanted >> t & 1) != 0) && sent;
				m_commandedMutes = wanted;
				m_mutesSentAt = sent ? _nowMilliseconds : -1e9;
			}
			else if(m_model.mutesPending() && _nowMilliseconds - m_mutesSentAt > g_muteTimeoutMilliseconds)
			{
				m_model.settleMutes();
				changed = true;
			}
			if(!m_model.mutesPending())
				m_commandedMutes = machine;
		}
		if(m_lockFlash && juce::Time::getMillisecondCounterHiRes() >= m_lockFlashUntil)
		{
			m_lockFlash = false;
			changed = true;
		}
		if(changed)
			repaint();
	}

	void SequencerView::repaint()
	{
		if(m_followed)
			m_followed();
		if(!m_canvas || !m_open)
			return;
		m_canvas->repaint();
		// Under what opens over the board, as it is not part of the board's canvas.
		const auto show = m_model.hasView() && !m_model.menuOpen() && m_model.machinesTrack() < 0
			&& !m_model.scalesOpen();
		if(!m_midiButton || show == m_overlaysShown)
			return;
		m_overlaysShown = show;
		for(auto* element : {m_midiButton, static_cast<Rml::Element*>(m_lights)})
		{
			if(show)
				element->RemoveProperty(Rml::PropertyId::Display);
			else
				element->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		}
	}

	void SequencerView::tickMeters(md::RamBridge& _bridge, const double _nowMilliseconds)
	{
		// The mixer looks for itself, and a look takes the levels.
		if(!m_open || (_nowMilliseconds >= m_metersAt && _nowMilliseconds < m_metersAt + g_meterMilliseconds))
			return;
		const auto elapsed = std::clamp(_nowMilliseconds - m_metersAt, 0.0, 200.0);
		m_metersAt = _nowMilliseconds;
		const auto levels = _bridge.meters().take();
		bool changed = false;
		for(size_t t = 0; t < static_cast<size_t>(m_model.tracks()); ++t)
			changed |= m_meters[t].advance(levels.tracks[t], g_meterLights, _nowMilliseconds, elapsed);
		if(changed)
			m_lights->repaint();
	}

	void SequencerView::paintLights(juce::Graphics& _g, const Model::Rect& _area, const board::MeterLights* _meter)
	{
		const auto pitch = _area.w / static_cast<float>(g_meterLights);
		for(int i = 0; i < g_meterLights; ++i)
		{
			if(_meter && !_meter->isLit(i))
				continue;
			_g.setColour(rgb(_meter ? meterColour((static_cast<float>(i) + 0.5f) / g_meterLights) : g_lightOff));
			_g.fillRect(_area.x + pitch * static_cast<float>(i), _area.y, pitch - 1.4f, _area.h);
		}
	}

	void SequencerView::createMidiButton()
	{
		const auto r = m_model.midiButton();
		auto button = m_body.GetOwnerDocument()->CreateElement("div");
		button->SetId("sequencerMidiButton");
		button->SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Absolute);
		button->SetProperty(Rml::PropertyId::Left, Rml::Property(r.x, Rml::Unit::DP));
		button->SetProperty(Rml::PropertyId::Top, Rml::Property(r.y, Rml::Unit::DP));
		button->SetProperty(Rml::PropertyId::Width, Rml::Property(r.w, Rml::Unit::DP));
		button->SetProperty(Rml::PropertyId::Height, Rml::Property(r.h, Rml::Unit::DP));
		button->SetProperty(Rml::PropertyId::ZIndex, Rml::Property(1.0f, Rml::Unit::NUMBER));
		m_midiButton = m_board->AppendChild(std::move(button));
		m_midiCanvas = juceRmlUi::ElemCanvas::create(m_midiButton);
		m_midiCanvas->setClearEveryFrame(true);
		m_midiCanvas->SetProperty(Rml::PropertyId::Drag, Rml::Style::Drag::Drag);
		m_midiCanvas->setRepaintGraphicsCallback([this](const juce::Image&, juce::Graphics& _g)
		{
			paintMidiButton(_g);
		});
		m_midiDrag = std::make_unique<MidiDragSource>(*this, m_midiCanvas);
		const auto hot = [this](const bool _hot)
		{
			m_midiHot = _hot;
			m_midiCanvas->repaint();
		};
		juceRmlUi::EventListener::Add(m_midiCanvas, Rml::EventId::Mouseover, [hot](Rml::Event&) { hot(true); });
		juceRmlUi::EventListener::Add(m_midiCanvas, Rml::EventId::Mouseout, [hot](Rml::Event&) { hot(false); });
	}

	void SequencerView::paintMidiButton(juce::Graphics& _g) const
	{
		const auto size = m_midiCanvas->GetBox().GetSize(Rml::BoxArea::Content);
		const auto button = m_model.midiButton();
		if(size.x <= 0)
			return;
		juce::Graphics::ScopedSaveState state(_g);
		_g.addTransform(juce::AffineTransform::scale(size.x / button.w));
		const juce::Rectangle<float> r(0.0f, 0.0f, button.w, button.h);
		_g.setColour(rgb(m_midiHot ? g_tabOn : g_button));
		_g.fillRoundedRectangle(r, 4.0f);
		// Two columns of dots: something to drag by.
		_g.setColour(rgb(m_midiHot ? g_bright : g_off));
		for(int i = 0; i < 6; ++i)
			_g.fillEllipse(6.0f + static_cast<float>(i % 2) * 3.5f, 7.5f + static_cast<float>(i / 2) * 3.5f, 1.8f, 1.8f);
		text(_g, "MIDI", r.withTrimmedLeft(10.0f), 12.0f, rgb(g_bright), juce::Justification::centred);
	}

	std::string SequencerView::writeMidiFile() const
	{
		PatternMidiSteps steps{};
		for(const auto& trig : m_model.picked())
			steps[static_cast<size_t>(trig.track)] |= uint64_t{1} << trig.step;
		const auto& view = m_model.view();
		const auto bytes = patternToMidi(m_model.model(), view, m_model.picked().empty() ? nullptr : &steps);
		if(bytes.empty())
			return {};
		// The host names the clip after the file.
		const auto name = juce::String(m_model.model() == md::MachineModel::Monomachine ? "MM " : "MD ")
			+ juce::String(Model::patternName(view.pattern)) + " " + juce::String(view.kit.name.data()).trim();
		const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("MDMM")
			.getChildFile(juce::File::createLegalFileName(name).trim() + ".mid");
		if(file.getParentDirectory().createDirectory().failed() || !file.replaceWithData(bytes.data(), bytes.size()))
			return {};
		return file.getFullPathName().toStdString();
	}

	void SequencerView::paint(const juce::Image&, juce::Graphics& _g)
	{
		const auto size = m_canvas->GetBox().GetSize(Rml::BoxArea::Content);
		if(size.x <= 0 || m_model.width() <= 0)
			return;

		const auto& m = m_model;
		juce::Graphics::ScopedSaveState state(_g);
		_g.addTransform(juce::AffineTransform::scale(size.x / m.width()));
		const auto tw = m.timelineWidth();
		constexpr auto under = Model::g_topBar + Model::g_strip;
		_g.setColour(rgb(g_timeline));
		_g.fillRect(0.0f, under, tw, m.height() - under);
		_g.setColour(rgb(g_column));
		_g.fillRect(tw, under, m.width() - tw, m.height() - under);
		_g.setColour(rgb(g_edge));
		_g.fillRect(tw, under, 1.0f, m.height() - under);
		paintTopBar(_g);
		paintStrip(_g);
		if(!m.hasView())
		{
			text(_g, "Waiting for the machine", {Model::g_gutter, m.rowsTop(), 300, 20}, 13.0f, rgb(g_dim));
			return;
		}
		paintRuler(_g);
		paintRows(_g);
		paintTools(_g);
		paintMarks(_g);
		if(m.hasNotes())
			paintNotes(_g);
		paintLane(_g);
		paintColumn(_g);

		// A rectangle being swept.
		if(const auto& band = m.band())
		{
			const auto r = juce::Rectangle<float>::leftTopRightBottom(std::min(band->x0, band->x1),
				std::min(band->y0, band->y1), std::max(band->x0, band->x1), std::max(band->y0, band->y1));
			_g.setColour(rgb(g_soft, 0.08f));
			_g.fillRect(r);
			_g.setColour(rgb(g_soft, 0.6f));
			_g.drawRect(r, 1.0f);
		}
		paintMenu(_g);
		paintMachines(_g);
		paintScales(_g);
	}

	void SequencerView::paintViewTabs(juce::Graphics& _g, const Model& _model, const Model::ViewTab _shown,
		const Model::ViewTab _hot)
	{
		_g.setColour(rgb(g_well));
		_g.fillRoundedRectangle(rect(_model.viewTabs()), 4.0f);
		static constexpr std::pair<Model::ViewTab, const char*> tabs[] = {{Model::ViewTab::Panel, "Panel"},
			{Model::ViewTab::Pattern, "Pattern"}, {Model::ViewTab::Mixer, "Mixer"},
			{Model::ViewTab::Samples, "Samples"}};
		for(const auto& [tab, name] : tabs)
		{
			if(static_cast<int>(tab) >= _model.viewTabCount())
				break;
			const auto r = rect(_model.viewTab(tab));
			const auto shown = tab == _shown;
			if(shown || tab == _hot)
			{
				_g.setColour(rgb(shown ? g_toggleOn : g_button));
				_g.fillRoundedRectangle(r, 3.0f);
			}
			text(_g, name, r, 12.5f, rgb(shown || tab == _hot ? g_bright : g_label), juce::Justification::centred);
		}
	}

	void SequencerView::paintTopBar(juce::Graphics& _g) const
	{
		const auto& m = m_model;
		const auto w = m.width();
		_g.setColour(rgb(g_bar));
		_g.fillRect(0.0f, 0.0f, w, Model::g_topBar);
		_g.setColour(juce::Colours::white.withAlpha(0.07f));
		_g.fillRect(0.0f, 0.0f, w, 1.0f);
		_g.setColour(rgb(g_edge));
		_g.fillRect(0.0f, Model::g_topBar - 1.0f, w, 1.0f);

		const auto mm = m.model() == md::MachineModel::Monomachine;
		text(_g, mm ? "Monomachine" : "Machinedrum", {16, 0, 112, Model::g_topBar}, 13.0f, rgb(g_bright),
			juce::Justification::centredLeft, true);

		// Play, or stop while playing.
		const auto play = rect(m.playButton());
		_g.setColour(rgb(g_button));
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

		paintValueBoxes(_g);
		const auto& hover = m.hover();
		paintViewTabs(_g, m, Model::ViewTab::Pattern, hover.kind == HitKind::PanelButton ? Model::ViewTab::Panel
			: hover.kind == HitKind::MixerButton ? Model::ViewTab::Mixer
			: hover.kind == HitKind::SamplesButton ? Model::ViewTab::Samples : Model::ViewTab::Pattern);

		// Undo and redo, dimmed with nothing to take back or do again.
		const auto historyButton = [&](const Model::Rect& _r, const bool _enabled, const bool _hot, const bool _redo)
		{
			const auto r = rect(_r);
			_g.setColour(rgb(g_button));
			_g.fillRoundedRectangle(r, 4.0f);
			_g.setColour(rgb(!_enabled ? g_off : _hot ? g_white : g_bright));
			undoIcon(_g, r.getCentreX(), r.getCentreY() - 1.5f, _redo);
		};
		historyButton(m.undoButton(), m.canUndo(), hover.kind == HitKind::UndoButton, false);
		historyButton(m.redoButton(), m.canRedo(), hover.kind == HitKind::RedoButton, true);

		// The lock budget.
		if(m.hasView())
		{
			const auto used = m.lockCount();
			const auto limit = m.lockLimit();
			textAt(_g, std::to_string(used) + " of " + std::to_string(limit) + " locks", w - 16.0f,
				Model::g_topBar / 2 + 4.0f, 11.5f,
				rgb(used >= limit || m_lockFlash ? g_full : used > limit - 8 ? g_bright : g_dim), Align::Right);
		}
	}

	void SequencerView::paintStrip(juce::Graphics& _g) const
	{
		// The banks, the patterns of the one chosen, and the kit.
		const auto& m = m_model;
		const auto& hover = m.hover();
		_g.setColour(rgb(g_strip));
		_g.fillRect(0.0f, Model::g_topBar, m.width(), Model::g_strip);
		const auto bankOf = [](const int _pattern) { return _pattern < 0 ? -1 : _pattern / Model::g_patternColumns; };
		for(int b = 0; b < Model::g_patterns / Model::g_patternColumns; ++b)
		{
			const auto r = rect(m.bankRect(b));
			const auto shown = b == m.bank();
			const auto hot = hover.kind == HitKind::Bank && hover.param == b;
			if(shown || hot)
			{
				_g.setColour(rgb(shown ? g_toggleOn : g_button));
				_g.fillRoundedRectangle(r, 3.0f);
			}
			text(_g, std::string(1, static_cast<char>('A' + b)), r, 11.5f, rgb(shown || hot ? g_bright : g_label),
				juce::Justification::centred, shown);
			// Where the machine's pattern is, and a cued one, while another bank shows.
			const auto machine = b == bankOf(m.machinePattern());
			if(!shown && (machine || b == bankOf(m.cued())))
			{
				_g.setColour(launchColour(machine ? m.machinePattern() : m.cued()));
				_g.fillRect(r.getX() + 4.0f, r.getBottom() - 2.0f, r.getWidth() - 8.0f, 1.5f);
			}
		}
		for(int i = 0; i < Model::g_patternColumns; ++i)
		{
			const auto p = m.bank() * Model::g_patternColumns + i;
			const auto c = rect(m.patternCell(p));
			const auto shown = p == m.shownPattern();
			const auto hot = (hover.kind == HitKind::PatternCell || hover.kind == HitKind::PatternLaunch)
				&& hover.pattern == p;
			_g.setColour(rgb(shown ? g_toggleOn : hot ? g_menuHover : g_menu));
			_g.fillRoundedRectangle(c, 3.0f);
			if(p == m.cued())
			{
				_g.setColour(rgb(g_soft));
				_g.drawRoundedRectangle(c.reduced(0.5f), 3.0f, 1.0f);
			}
			const auto launchHot = hot && hover.kind == HitKind::PatternLaunch;
			_g.setColour(launchHot ? rgb(g_bright) : launchColour(p));
			triangle(_g, c.getX() + Model::g_patternLaunch / 2 + 1.0f, c.getCentreY(), 7.0f);
			text(_g, Model::patternName(p).substr(1), c.withTrimmedLeft(Model::g_patternLaunch - 1.0f), 11.5f,
				rgb(shown || p == m.cued() || (hot && !launchHot) ? g_bright : g_label), juce::Justification::centred);
		}
		if(m.hasView())
			text(_g, "Kit  " + m.kitName(), {m.columnX(), Model::g_topBar, m.columnWidth(), Model::g_strip}, 12.0f,
				rgb(g_label), juce::Justification::centredRight);
	}

	void SequencerView::paintRuler(juce::Graphics& _g) const
	{
		// The pages of steps, whether the board follows the machine, and the step numbers.
		const auto& m = m_model;
		const auto& hover = m.hover();
		for(int p = 0; p < 2; ++p)
		{
			const auto r = rect(m.stepPageRect(p));
			const auto exists = p < m.stepPages();
			const auto shown = p == m.stepPage();
			const auto hot = hover.kind == HitKind::StepPage && hover.param == p;
			_g.setColour(rgb(shown ? g_toggleOn : g_strip));
			_g.fillRoundedRectangle(r, 3.0f);
			const auto last = p == 0 ? std::min(m.steps(), Model::g_stepsPerPage) : exists ? m.steps() : 64;
			text(_g, std::to_string(p * Model::g_stepsPerPage + 1) + "\xe2\x80\x93" + std::to_string(last), r, 9.5f,
				rgb(!exists ? g_off : shown || hot ? g_bright : g_label), juce::Justification::centred);
		}
		const auto follow = rect(m.followButton());
		const auto on = m.followsMachine();
		_g.setColour(rgb(on ? g_launchOn : g_off));
		_g.fillRoundedRectangle(follow.getX() + 6.0f, follow.getCentreY() - 4.0f, 8.0f, 8.0f, 2.0f);
		text(_g, "Follow", follow.withTrimmedLeft(19.0f), 10.0f, rgb(hover.kind == HitKind::Follow ? g_bright : g_label));

		const auto sw = m.stepWidth();
		for(int k = m.firstStep(); k < m.endStep(); ++k)
		{
			const auto playing = k == m.playStep();
			text(_g, std::to_string(k + 1), {m.stepX(k) - 4.0f, follow.getY(), sw + 8.0f, follow.getHeight()}, 10.0f,
				rgb(playing ? 0xffffff : k % 4 == 0 ? 0xaab1bb : g_faint), juce::Justification::centred, playing);
		}
	}

	// A step's ground, every four steps in the other shade, and lighter where the machine plays.
	uint32_t SequencerView::ground(const int _step, const uint32_t _even, const uint32_t _odd) const
	{
		const auto colour = _step / 4 % 2 == 0 ? _even : _odd;
		return _step == m_model.playStep() ? colour + 0x131518 : colour;
	}

	void SequencerView::paintRows(juce::Graphics& _g) const
	{
		const auto& m = m_model;
		const auto& hover = m.hover();
		const auto rh = m.rowHeight();
		const auto sw = m.stepWidth();
		for(int t = 0; t < m.tracks(); ++t)
		{
			const auto y = m.rowTop(t);
			const auto cy = y + (rh - 1.0f) / 2;
			const auto current = t == m.track();
			const auto lit = current || m.isLinked(t);
			const auto silent = m.silent(t);
			const auto dim = silent ? 0.45f : 1.0f;
			const auto colour = rgb(m.trackColour(t));
			const auto mine = hover.track == t && m_gesture == Gesture::None;
			const auto rowHot = mine && (hover.kind == HitKind::Name || hover.kind == HitKind::Cell
				|| hover.kind == HitKind::Mute || hover.kind == HitKind::Solo);

			_g.setColour(rgb(current ? g_currentRow : g_rowHead));
			_g.fillRect(0.0f, y, Model::g_gutter, rh - 1.0f);
			if(lit && !current)
			{
				_g.setColour(juce::Colours::white.withAlpha(0.06f));
				_g.fillRect(0.0f, y, Model::g_gutter, rh - 1.0f);
			}
			_g.setColour(colour.withMultipliedAlpha(dim));
			_g.fillRect(0.0f, y, 3.0f, rh - 1.0f);

			// The panel's name and the machine's; a long one gets smaller rather than cut.
			const auto nameColour = lit ? colour : rgb(g_bright);
			text(_g, m.panelName(t), {10.0f, y, 24.0f, rh - 1.0f}, 12.0f, nameColour.withMultipliedAlpha(dim),
				juce::Justification::centredLeft, true);
			const auto name = utf8(m.trackName(t));
			auto size = 11.0f;
			while(size > 8.0f && juce::Font(size).getStringWidthFloat(name) > 58.0f)
				size -= 0.5f;
			text(_g, m.trackName(t), {34.0f, y, 62.0f, rh - 1.0f}, size,
				(lit ? colour : rgb(mine && hover.kind == HitKind::Name ? g_bright : g_label)).withMultipliedAlpha(dim));
			const auto arrowHot = (mine && hover.kind == HitKind::Machine) || m.machinesTrack() == t;
			if(current || rowHot || arrowHot)
			{
				const auto a = m.machineArrow(t);
				_g.setColour(rgb(arrowHot ? g_bright : g_dim));
				chevron(_g, a.x + a.w / 2, cy);
			}

			const auto button = [&](const Model::Rect& _r, const char* _label, const bool _on, const uint32_t _onColour,
				const bool _hot)
			{
				_g.setColour(rgb(_on ? _onColour : g_button, _on && _hot ? 0.85f : 1.0f));
				_g.fillRoundedRectangle(rect(_r), 3.0f);
				text(_g, _label, rect(_r), 10.0f, rgb(_on ? g_onText : _hot ? g_bright : g_label),
					juce::Justification::centred);
			};
			button(m.muteRect(t), "M", m.muted(t), g_muteOn, mine && hover.kind == HitKind::Mute);
			button(m.soloRect(t), "S", m.soloed(t), g_soloOn, mine && hover.kind == HitKind::Solo);
			paintLights(_g, m.meterRect(t), nullptr);

			for(int s = m.firstStep(); s < m.endStep(); ++s)
			{
				const auto x = m.stepX(s);
				const auto hot = mine && hover.kind == HitKind::Cell && hover.step == s;
				_g.setColour(rgb(ground(s, g_rowA, g_rowB) + (hot ? 0x0c0d0e : 0)));
				_g.fillRect(x, y, sw - 0.6f, rh - 1.0f);
				if(!m.trig(t, s))
					continue;
				const auto r = rect(m.trigRect(t, s));
				const auto radius = std::min(2.5f, r.getWidth() / 2);
				const auto picked = m.isPicked(t, s);
				const auto plays = s == m.playStep() && !silent;
				if(plays)
					_g.setColour(rgb(g_white));
				else if(lit)
					_g.setColour(colour.withAlpha((picked ? 1.0f : 0.62f) * dim));
				else
					_g.setColour(rgb(hot ? g_grey : g_trig, silent ? 0.35f : 1.0f));
				_g.fillRoundedRectangle(r, radius);
				if(m.locked(t, s) && r.getWidth() > 5.0f)
				{
					_g.setColour(rgb(plays ? g_onText : g_white, dim));
					const auto inset = std::min(3.0f, r.getWidth() / 5);
					_g.fillRect(r.getX() + inset, r.getBottom() - 3.6f, r.getWidth() - 2 * inset, 1.8f);
				}
				if(m.hasNotes() && sw >= Model::g_roomyStep)
					text(_g, Model::noteName(m.note(t, s)), r.translated(0.0f, -1.0f).expanded(2.0f, 0.0f), 8.5f,
						rgb(g_onText, 0.9f), juce::Justification::centred, true);
				if(picked)
				{
					_g.setColour(rgb(g_white));
					_g.drawRoundedRectangle(r.reduced(0.6f), radius, 1.25f);
				}
			}
		}

		// Where a paste goes, once there is something to paste; and where a moved selection would land.
		if(const auto& c = m.cursor(); c && m.pastesTrigs() && m.visible(c->step) && !m.movePreview())
		{
			_g.setColour(rgb(g_soft, 0.7f));
			_g.drawRoundedRectangle(rect(m.cell(c->track, c->step)).reduced(0.8f), 2.0f, 1.0f);
		}
		if(const auto& move = m.movePreview())
		{
			for(const auto& p : m.picked())
			{
				if(!m.visible(p.step + move->steps))
					continue;
				const auto r = rect(m.trigRect(p.track + move->tracks, p.step + move->steps));
				const auto radius = std::min(2.5f, r.getWidth() / 2);
				_g.setColour(rgb(m.trackColour(p.track), 0.35f));
				_g.fillRoundedRectangle(r, radius);
				_g.setColour(rgb(m.trackColour(p.track)));
				_g.drawRoundedRectangle(r.reduced(0.6f), radius, 1.25f);
			}
		}
	}

	void SequencerView::paintTools(juce::Graphics& _g) const
	{
		// The current track's locked parameters, the one whose lane shows lit; and what copies, clears and moves.
		const auto& m = m_model;
		const auto& hover = m.hover();
		const auto colour = rgb(m.trackColour(m.track()));
		const auto top = m.toolsTop();
		_g.setColour(rgb(g_bar));
		_g.fillRect(0.0f, top, m.timelineWidth(), Model::g_tools);
		text(_g, m.panelName(m.track()) + "  locks", {10.0f, top, 120.0f, Model::g_tools}, 12.0f, colour,
			juce::Justification::centredLeft, true);
		for(const auto& c : m.chips())
		{
			const auto shown = c.param == m.param();
			const auto hot = hover.kind == HitKind::Chip && hover.param == c.param;
			const auto r = rect(c.rect);
			_g.setColour(shown ? colour : rgb(hot ? g_tabOn : g_button));
			_g.fillRoundedRectangle(r, r.getHeight() / 2);
			_g.setColour(rgb(shown ? g_onText : hot ? g_bright : g_label));
			_g.setFont(juce::Font(10.5f, shown ? juce::Font::bold : juce::Font::plain));
			_g.drawFittedText(utf8(c.text), r.reduced(5.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.8f);
		}
		const auto button = [&](const Model::Rect& _r, const HitKind _kind, const std::string& _label,
			const bool _enabled = true)
		{
			const auto hot = _enabled && hover.kind == _kind;
			_g.setColour(rgb(hot ? g_tabOn : g_button));
			_g.fillRoundedRectangle(rect(_r), 3.0f);
			text(_g, _label, rect(_r), 10.5f, rgb(!_enabled ? g_off : hot ? g_bright : g_soft),
				juce::Justification::centred);
		};
		button(m.laneMenuButton(), HitKind::LaneMenu, "+");
		const auto scope = rect(m.scopeButton());
		text(_g, m.scopeName(), scope, 10.5f, rgb(hover.kind == HitKind::Scope ? g_bright : g_label),
			juce::Justification::centredRight);
		button(m.copyButton(), HitKind::Copy, "Copy");
		button(m.pasteButton(), HitKind::Paste, "Paste", m.hasClipboard());
		button(m.clearButton(), HitKind::Clear, "Clear");
		for(const auto left : {true, false})
		{
			const auto kind = left ? HitKind::Earlier : HitKind::Later;
			const auto r = rect(left ? m.earlierButton() : m.laterButton());
			button(left ? m.earlierButton() : m.laterButton(), kind, {});
			_g.setColour(rgb(hover.kind == kind ? g_bright : g_soft));
			juce::Path p;
			const auto d = left ? -1.0f : 1.0f;
			p.addTriangle(r.getCentreX() - 2.5f * d, r.getCentreY() - 3.5f, r.getCentreX() - 2.5f * d,
				r.getCentreY() + 3.5f, r.getCentreX() + 3.0f * d, r.getCentreY());
			_g.fillPath(p);
		}
	}

	void SequencerView::paintValueBoxes(juce::Graphics& _g) const
	{
		// The pattern's speed (a click takes the next), swing and accent, and the tempo: a drag up or down sets them.
		const auto& m = m_model;
		if(!m.hasView())
			return;
		const auto& hover = m.hover();
		const auto box = [&](const Model::Rect& _r, const HitKind _kind, const std::string& _text)
		{
			if(_r.w <= 0)
				return;
			const auto hot = hover.kind == _kind || (m_gesture == Gesture::Value && m_valueKind == _kind);
			_g.setColour(rgb(hot ? g_tabOn : g_well));
			_g.fillRoundedRectangle(rect(_r), 4.0f);
			text(_g, _text, rect(_r), 12.5f, rgb(hot ? g_bright : g_text), juce::Justification::centred);
		};
		const auto dragging = [&](const HitKind _kind, const int _value)
		{
			return m_gesture == Gesture::Value && m_valueKind == _kind ? m_valueSent : _value;
		};
		box(m.lengthBox(), HitKind::Length, std::to_string(m_gesture == Gesture::Length ? m_lengthSent : m.steps())
			+ " steps");
		box(m.speedBox(), HitKind::Speed, Model::speedName(m.speed()));
		box(m.swingBox(), HitKind::Swing, "Swing " + std::to_string(dragging(HitKind::Swing, m.swing())) + "%");
		box(m.accentBox(), HitKind::Accent, "Accent " + std::to_string(dragging(HitKind::Accent, m.accent())));
		// The tempo in tenths of a bpm while dragged; the machine keeps it in 24ths.
		const auto tenths = m_gesture == Gesture::Value && m_valueKind == HitKind::Tempo ? m_valueSent
			: (m.tempo() * 10 + 12) / 24;
		if(m.tempo() > 0)
			box(m.tempoBox(), HitKind::Tempo, std::to_string(tenths / 10) + '.' + std::to_string(tenths % 10) + " bpm");
	}

	void SequencerView::paintMachines(juce::Graphics& _g) const
	{
		// Every machine, by family; the track's own lit.
		const auto& m = m_model;
		const auto t = m.machinesTrack();
		if(t < 0)
			return;
		const auto r = rect(m.machinesRect());
		juce::DropShadow(juce::Colours::black.withAlpha(0.5f), 28, {0, 10}).drawForRectangle(_g, r.toNearestInt());
		_g.setColour(rgb(g_menu));
		_g.fillRoundedRectangle(r, 6.0f);
		_g.setColour(rgb(g_menuEdge));
		_g.drawRoundedRectangle(r.reduced(0.5f), 6.0f, 1.0f);
		textAt(_g, m.panelName(t) + "  machine", r.getX() + Model::g_menuPad + 6.0f,
			r.getY() + Model::g_menuPad + 14.0f, 12.0f, rgb(g_bright));
		for(const auto& h : m.machineHeadings())
		{
			const auto area = rect(h.rect);
			if(!h.column)
			{
				textAt(_g, h.text, area.getX() + 6.0f, area.getBottom() - 6.5f, 11.0f, rgb(g_label));
				continue;
			}
			// A family over its column: its name, then what it is.
			const auto baseline = area.getBottom() - 5.0f;
			textAt(_g, h.text, area.getX() + 2.0f, baseline, 11.0f, rgb(g_text));
			const auto width = juce::Font(11.0f).getStringWidthFloat(utf8(h.text));
			textAt(_g, h.detail, area.getX() + 2.0f + width + 5.0f, baseline, 11.0f, rgb(g_label));
		}
		const auto& hover = m.hover();
		const auto current = m.machineId(t);
		for(const auto& c : m.machineCells())
		{
			const auto cell = rect(c.rect);
			const auto hot = hover.kind == HitKind::MachineCell && hover.param == c.id;
			_g.setColour(rgb(c.id == current ? g_toggleOn : hot ? g_menuHover : g_patternCell));
			_g.fillRoundedRectangle(cell, 3.0f);
			// A long name gets narrower before it gets cut.
			_g.setColour(rgb(c.id == current || hot ? g_white : g_text));
			_g.setFont(juce::Font(11.0f));
			_g.drawFittedText(utf8(c.label), cell.reduced(3.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1,
				0.8f);
		}
	}

	void SequencerView::paintMarks(juce::Graphics& _g) const
	{
		// The current track's marks: a row of steps for each, lit in light grey; on the MD, with its switch on, the
		// pattern's steps, which play for every track.
		const auto& m = m_model;
		const auto& hover = m.hover();
		static const char* const names[] = {"Accent", "Slide", "Swing"};
		for(int r = 0; r < m.markRows(); ++r)
		{
			const auto flag = m.markFlag(r);
			const auto all = m.markAll(flag);
			const auto y = m.marksTop() + Model::g_markRow * static_cast<float>(r);
			text(_g, names[static_cast<int>(flag)], {10.0f, y, 80.0f, Model::g_markRow}, 10.5f, rgb(g_label));
			if(const auto a = m.markAllRect(r); !a.empty())
			{
				const auto hot = hover.kind == HitKind::MarkAll && hover.param == static_cast<int>(flag);
				_g.setColour(rgb(all ? 0x5a616b : g_button));
				_g.fillRoundedRectangle(rect(a), 2.5f);
				text(_g, "All", rect(a), 9.0f, rgb(all ? g_white : hot ? g_bright : g_dim), juce::Justification::centred);
			}
			for(int s = m.firstStep(); s < m.endStep(); ++s)
			{
				const auto hot = hover.kind == HitKind::Mark && hover.step == s && hover.param == static_cast<int>(flag);
				_g.setColour(m.mark(m.track(), s, flag) ? rgb(g_mark, all ? 0.7f : 1.0f)
					: rgb(hot ? g_button : ground(s, 0x202328, 0x1b1d21)));
				_g.fillRoundedRectangle(rect(m.markCell(r, s)), 1.5f);
			}
		}
	}

	void SequencerView::paintLane(juce::Graphics& _g) const
	{
		// The lane: under each of the track's trigs a bar as high as the value it plays, in the track's colour where
		// the trig has a lock and in grey where it plays the kit's, which a dashed line marks across the pattern.
		const auto& m = m_model;
		const auto& hover = m.hover();
		const auto t = m.track();
		const auto p = m.param();
		const auto colour = rgb(m.trackColour(t));
		const auto top = m.laneTop();
		const auto bottom = top + m.laneHeight();
		const auto sw = m.stepWidth();
		const auto base = m.base(t, p);
		text(_g, m.label(t, p), {10.0f, top + 2.0f, 130.0f, 15.0f}, 12.0f, rgb(g_bright), juce::Justification::centredLeft,
			true);
		text(_g, "Kit  " + m.valueText(p, base), {10.0f, top + 18.0f, 130.0f, 14.0f}, 11.0f, rgb(g_label));
		text(_g, m.valueText(p, 127), {140.0f, m.laneValueY(127) - 6.0f, 42.0f, 12.0f}, 9.0f, rgb(g_dim),
			juce::Justification::centredRight);
		text(_g, m.valueText(p, 0), {140.0f, bottom - 11.0f, 42.0f, 12.0f}, 9.0f, rgb(g_dim),
			juce::Justification::centredRight);

		for(int s = m.firstStep(); s < m.endStep(); ++s)
		{
			_g.setColour(rgb(ground(s, g_laneA, g_laneB)));
			_g.fillRect(m.stepX(s), top, sw - 0.6f, m.laneHeight());
		}
		// Bipolar values grow from the middle.
		const auto zero = m.bipolar(p) ? m.laneValueY(64) : bottom;
		if(m.bipolar(p))
		{
			_g.setColour(rgb(g_off));
			_g.fillRect(Model::g_gutter, zero - 0.5f, m.stepX(m.endStep()) - Model::g_gutter, 1.0f);
		}
		for(int s = m.firstStep(); s < m.endStep(); ++s)
		{
			if(!m.trig(t, s))
				continue;
			const auto lock = m.lock(t, s, p);
			const auto v = lock ? static_cast<int>(*lock) : base;
			if(v < 0)
				continue;
			const auto picked = m.isPicked(t, s);
			const auto hot = hover.kind == HitKind::Lane && hover.step == s;
			const auto y = m.laneValueY(v);
			// A value at the start still shows as a line to take hold of.
			auto r = juce::Rectangle<float>::leftTopRightBottom(m.stepX(s) + std::min(3.0f, sw / 5), std::min(y, zero),
				m.stepX(s) + sw - std::min(3.6f, sw / 4), std::max(y, zero));
			if(r.getHeight() < 2.0f)
				r = r.withY(std::min(y - 1.0f, bottom - 2.0f)).withHeight(2.0f);
			_g.setColour(lock ? colour.withAlpha(picked || hot ? 1.0f : 0.65f) : rgb(hot || picked ? g_faint : g_off, 0.8f));
			_g.fillRoundedRectangle(r, std::min(1.5f, r.getHeight() / 2));
			if(picked && r.getHeight() > 4.0f)
			{
				_g.setColour(rgb(g_white));
				_g.drawRoundedRectangle(r.reduced(0.5f), 1.5f, 1.0f);
			}
			if((lock && sw >= Model::g_roomyStep) || hot)
				text(_g, m.valueText(p, v), {m.stepX(s) - 8.0f, std::min(y, zero) - 11.0f, sw + 16.0f, 11.0f}, 9.5f,
					rgb(lock ? g_bright : g_label), juce::Justification::centred, lock.has_value());
		}
		if(base >= 0)
		{
			const auto y = m.laneValueY(base);
			_g.setColour(rgb(g_grey, 0.7f));
			for(auto x = Model::g_gutter; x < m.stepX(m.endStep()) - 1.0f; x += 6.0f)
				_g.fillRect(x, y - 0.4f, 3.0f, 0.8f);
		}
	}

	void SequencerView::paintNotes(juce::Graphics& _g) const
	{
		// The MM's notes lane, a piano roll: a row per note, the black keys' darker; a keyboard at its start with the
		// Cs named; each trig's note across its step in the track's colour.
		constexpr float keyboard = 30.0f;
		const auto& m = m_model;
		const auto& hover = m.hover();
		const auto t = m.track();
		const auto h = m.semitone();
		const auto sw = m.stepWidth();
		const auto kx = Model::g_gutter - keyboard - 2.0f;
		text(_g, "Notes", {10.0f, m.notesTop(), 60.0f, 14.0f}, 10.5f, rgb(g_label));
		for(int n = m.noteLow(); n <= m.noteHigh(); ++n)
		{
			const auto k = n % 12;
			const auto black = k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
			const auto y = m.noteY(n);
			// With a scale its rows stand out, the root's most, and the others go dark.
			const auto in = m.inScale(n);
			const auto root = m.scale() > 0 && k == m.scaleRoot();
			_g.setColour(rgb(black ? 0x2a2d33 : 0xaab0b9, in ? 1.0f : 0.4f));
			_g.fillRect(kx, y, keyboard, h - 0.6f);
			for(int s = m.firstStep(); s < m.endStep(); ++s)
			{
				const auto hot = hover.kind == HitKind::Note && hover.step == s && hover.param == n;
				if(hot)
					_g.setColour(rgb(g_button));
				else if(m.scale() > 0)
					_g.setColour(rgb(root ? ground(s, 0x3f4552, 0x383e4a) : in ? ground(s, 0x292d35, 0x24282f)
						: ground(s, 0x141618, 0x111214)));
				else
					_g.setColour(rgb(black ? ground(s, 0x17191c, 0x141619) : ground(s, 0x212429, 0x1c1e22)));
				_g.fillRect(m.stepX(s), y, sw - 0.6f, h - 0.6f);
			}
			if(k == 0)
				text(_g, Model::noteName(n), {kx - 34.0f, y + h / 2 - 6.0f, 30.0f, 12.0f}, 9.5f, rgb(g_label),
					juce::Justification::centredRight);
		}
		const auto colour = rgb(m.trackColour(t));
		bool above = false, below = false;
		for(int s = m.firstStep(); s < m.endStep(); ++s)
		{
			const auto n = m.note(t, s);
			above |= n > m.noteHigh();
			below |= n >= 0 && n < m.noteLow();
			const auto r = m.noteRect(s);
			if(r.empty())
				continue;
			const auto picked = m.isPicked(t, s);
			const auto hot = hover.kind == HitKind::Note && hover.step == s && hover.param == n;
			// A note outside the scale is orange.
			_g.setColour((m.inScale(n) ? colour : rgb(g_offScale))
				.withAlpha((picked || hot ? 1.0f : 0.7f) * (m.silent(t) ? 0.45f : 1.0f)));
			_g.fillRoundedRectangle(rect(r), 1.5f);
			if(picked)
			{
				_g.setColour(rgb(g_white));
				_g.drawRoundedRectangle(rect(r), 1.5f, 1.0f);
			}
		}
		// Notes the wheel would bring.
		_g.setColour(colour);
		for(const auto up : {true, false})
		{
			if(!(up ? above : below))
				continue;
			juce::Path p;
			const auto y = up ? m.notesTop() + 20.0f : m.notesTop() + m.notesHeight() - 10.0f;
			const auto d = up ? 1.0f : -1.0f;
			p.addTriangle(126.0f, y + 3.0f * d, 134.0f, y + 3.0f * d, 130.0f, y - 3.0f * d);
			_g.fillPath(p);
		}
		// The note under the pointer, or the selected ones'.
		int lo = 128, hi = -1;
		for(const auto s : m.pickedSteps(t))
			if(const auto n = m.note(t, s); n >= 0)
			{
				lo = std::min(lo, n);
				hi = std::max(hi, n);
			}
		std::string label;
		if(hover.kind == HitKind::Note)
			label = Model::noteName(hover.param);
		else if(hi >= 0)
			label = lo == hi ? Model::noteName(lo) : Model::noteName(lo) + "\xe2\x80\x93" + Model::noteName(hi);
		if(!label.empty())
			text(_g, label, {50.0f, m.notesTop(), 70.0f, 14.0f}, 10.5f, rgb(g_bright));
		paintScaleButtons(_g);
	}

	void SequencerView::paintScaleButtons(juce::Graphics& _g) const
	{
		// Beside the notes: the scale, whether it holds them, and what moves the selected ones or the track's.
		const auto& m = m_model;
		const auto& hover = m.hover();
		const auto button = [&](const Model::Rect& _r, const HitKind _kind, const int _param, const std::string& _label,
			const bool _enabled)
		{
			const auto hot = _enabled && hover.kind == _kind && hover.param == _param;
			_g.setColour(rgb(hot ? g_tabOn : g_button));
			_g.fillRoundedRectangle(rect(_r), 3.0f);
			text(_g, _label, rect(_r), 10.5f, rgb(!_enabled ? g_off : hot ? g_bright : g_soft),
				juce::Justification::centred);
		};
		const auto on = m.scale() > 0;
		const auto name = rect(m.scaleButton());
		const auto hot = hover.kind == HitKind::ScaleButton || m.scalesOpen();
		_g.setColour(rgb(hot ? g_tabOn : g_button));
		_g.fillRoundedRectangle(name, 3.0f);
		_g.setColour(rgb(hot ? g_bright : on ? g_text : g_soft));
		_g.setFont(juce::Font(10.5f));
		_g.drawFittedText(utf8(on ? m.scaleText() : "Scale"), name.withTrimmedLeft(6.0f).withTrimmedRight(16.0f)
			.toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
		chevron(_g, name.getRight() - 10.0f, name.getCentreY());

		const auto lock = rect(m.scaleLockButton());
		const auto box = juce::Rectangle<float>(lock.getX() + 2.0f, lock.getCentreY() - 5.0f, 10.0f, 10.0f);
		_g.setColour(m.scaleLock() ? rgb(g_launchOn) : rgb(on ? g_button : g_well));
		_g.fillRoundedRectangle(box, 2.0f);
		text(_g, "Lock to scale", lock.withTrimmedLeft(18.0f), 10.5f,
			rgb(!on ? g_off : hover.kind == HitKind::ScaleLock || m.scaleLock() ? g_bright : g_label));

		const auto row = [&](const int _shift, const char* const _name)
		{
			const auto r = m.noteShiftButton(_shift);
			text(_g, _name, {10.0f, r.y, 58.0f, r.h}, 10.5f, rgb(g_label));
			button(m.noteShiftButton(-_shift), HitKind::NoteShift, -_shift, "\xe2\x88\x92", true);
			button(r, HitKind::NoteShift, _shift, "+", true);
		};
		row(12, "Octave");
		row(1, m.scaleLock() ? "Scale step" : "Semitone");
		button(m.fitScaleButton(), HitKind::FitScale, -1, "Fit to scale", on && !m.fitScaleEdits().empty());
	}

	void SequencerView::paintScales(juce::Graphics& _g) const
	{
		// The root notes, then the scales; the ones in use lit.
		const auto& m = m_model;
		if(!m.scalesOpen())
			return;
		const auto r = rect(m.scalesRect());
		juce::DropShadow(juce::Colours::black.withAlpha(0.5f), 28, {0, 10}).drawForRectangle(_g, r.toNearestInt());
		_g.setColour(rgb(g_menu));
		_g.fillRoundedRectangle(r, 6.0f);
		_g.setColour(rgb(g_menuEdge));
		_g.drawRoundedRectangle(r.reduced(0.5f), 6.0f, 1.0f);
		textAt(_g, "Scale", r.getX() + Model::g_menuPad + 4.0f, r.getY() + Model::g_menuPad + 14.0f, 12.0f, rgb(g_bright));
		const auto cell = [&](const Model::Rect& _r, const HitKind _kind, const int _param, const bool _current,
			const std::string& _label)
		{
			const auto hot = m.hover().kind == _kind && m.hover().param == _param;
			_g.setColour(rgb(_current ? g_toggleOn : hot ? g_menuHover : g_patternCell));
			_g.fillRoundedRectangle(rect(_r), 3.0f);
			text(_g, _label, rect(_r), 11.0f, rgb(_current || hot ? g_white : g_text), juce::Justification::centred);
		};
		static const char* const roots[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
		for(int i = 0; i < 12; ++i)
			cell(m.scaleRootRect(i), HitKind::ScaleRoot, i, i == m.scaleRoot(), roots[i]);
		for(int i = 0; i < static_cast<int>(Model::scales().size()); ++i)
			cell(m.scaleCellRect(i), HitKind::ScaleCell, i, i == m.scale(), Model::scales()[static_cast<size_t>(i)].name);
	}

	void SequencerView::paintColumn(juce::Graphics& _g) const
	{
		// The current track's sound: its machine, whether the sliders edit the kit or the selected trigs, its level
		// and its groups of sliders.
		const auto& m = m_model;
		const auto& hover = m.hover();
		const auto t = m.track();
		const auto colour = rgb(m.trackColour(t));
		const auto title = rect(m.machineTitle());
		text(_g, m.panelName(t), title, 18.0f, colour, juce::Justification::centredLeft, true);
		const auto x = title.getX() + (m.hasNotes() ? 28.0f : 33.0f);
		const auto name = utf8(m.trackName(t));
		auto size = 13.5f;
		while(size > 9.0f && juce::Font(size).getStringWidthFloat(name) > title.getRight() - x - 16.0f)
			size -= 0.5f;
		const auto titleHot = (hover.kind == HitKind::Machine && m_gesture == Gesture::None) || m.machinesTrack() == t;
		text(_g, m.trackName(t), title.withLeft(x), size, rgb(titleHot ? g_white : g_text));
		_g.setColour(rgb(titleHot ? g_bright : g_label));
		chevron(_g, x + juce::Font(size).getStringWidthFloat(name) + 10.0f, title.getCentreY());

		const auto kit = rect(m.kitSwitch());
		const auto trigs = rect(m.trigsSwitch());
		_g.setColour(rgb(g_well));
		_g.fillRoundedRectangle(kit.getUnion(trigs), 4.0f);
		const auto editsKit = m.editsKit();
		_g.setColour(editsKit ? rgb(g_toggleOn) : colour);
		_g.fillRoundedRectangle((editsKit ? kit : trigs).reduced(1.0f), 3.0f);
		const auto picked = m.picked().size();
		text(_g, "Kit", kit, 11.5f, rgb(editsKit || hover.kind == HitKind::KitSwitch ? g_bright : g_label),
			juce::Justification::centred);
		text(_g, picked == 0 ? std::string("Trigs") : std::to_string(picked) + (picked == 1 ? " trig" : " trigs"), trigs,
			11.5f, rgb(!editsKit ? g_onText : picked == 0 ? g_off : hover.kind == HitKind::TrigsSwitch ? g_bright : g_label),
			juce::Justification::centred, !editsKit);

		paintSlider(_g, m.levelParam());
		for(int p = 0; p < m.groupPages() && m.groupPages() > 1; ++p)
		{
			const auto r = rect(m.groupPageRect(p));
			const auto shown = p == m.groupPage();
			const auto hot = hover.kind == HitKind::GroupPage && hover.param == p;
			_g.setColour(rgb(shown ? g_toggleOn : g_button));
			_g.fillRoundedRectangle(r, 3.0f);
			text(_g, m.groupPageName(p), r, 11.0f, rgb(shown || hot ? g_bright : g_label), juce::Justification::centred);
		}
		const auto groups = m.groups();
		for(const auto g : m.shownGroups())
		{
			const auto r = rect(m.groupTitle(g));
			const auto& groupName = groups[static_cast<size_t>(g)].name;
			text(_g, groupName, r, 11.0f, rgb(g_label), juce::Justification::centredLeft, true);
			const auto line = juce::Font(11.0f, juce::Font::bold).getStringWidthFloat(utf8(groupName)) + 8.0f;
			_g.setColour(rgb(g_button));
			_g.fillRect(r.getX() + line, r.getCentreY(), r.getWidth() - line, 1.0f);
			for(const auto p : m.slots(t, g))
				paintSlider(_g, p);
		}
	}

	void SequencerView::paintSlider(juce::Graphics& _g, const int _param) const
	{
		// A flat well filled from its start (from its middle for bipolar values) to the value, the parameter's name at
		// its left and the value at its right. Over selected trigs it shows their values, filled from the lowest to
		// the highest where they differ, in the track's colour where one is locked.
		const auto& m = m_model;
		const auto t = m.track();
		const auto r = rect(m.sliderRect(_param));
		if(r.isEmpty())
			return;
		const auto hot = m.hover().kind == HitKind::Slider && m.hover().param == _param;
		const auto st = m.sliderState(t, _param);
		constexpr auto radius = 3.0f;
		_g.setColour(rgb(hot ? g_sliderWellHot : g_sliderWell));
		_g.fillRoundedRectangle(r, radius);
		const auto xOf = [&](const int _value)
		{
			return r.getX() + r.getWidth() * static_cast<float>(_value) / Model::g_maxValue;
		};
		if(m.bipolar(_param))
		{
			_g.setColour(rgb(g_sliderFill));
			_g.fillRect(xOf(64) - 0.5f, r.getY(), 1.0f, r.getHeight());
		}
		if(st.lo >= 0)
		{
			auto from = xOf(st.lo);
			auto to = xOf(st.hi);
			if(st.lo == st.hi)
			{
				const auto zero = m.bipolar(_param) ? xOf(64) : r.getX();
				from = std::min(zero, to);
				to = std::max(zero, to);
			}
			// A value at the start, or at the middle, still shows as a hairline.
			if(to - from < 1.5f)
			{
				from = std::clamp(from - 0.75f, r.getX(), r.getRight() - 1.5f);
				to = from + 1.5f;
			}
			juce::Graphics::ScopedSaveState state(_g);
			juce::Path well;
			well.addRoundedRectangle(r, radius);
			_g.reduceClipRegion(well);
			const auto colour = rgb(m.trackColour(t));
			_g.setColour(st.selected ? (st.locked ? colour.withAlpha(0.7f) : rgb(g_grey, 0.4f))
				: rgb(hot ? g_sliderFillHot : g_sliderFill));
			_g.fillRect(juce::Rectangle<float>::leftTopRightBottom(from, r.getY(), to, r.getBottom()));
		}
		// A dot by what the track locks somewhere, whichever the sliders edit.
		const auto inner = r.reduced(6.0f, 0.0f);
		constexpr auto size = 11.0f;
		const auto value = st.lo >= 0 ? m.rangeText(_param, st.lo, st.hi) : std::string();
		text(_g, value, inner, size, rgb(st.selected && !st.locked ? g_soft : g_bright), juce::Justification::centredRight);
		if(!st.locked && m.hasLocks(t, _param))
		{
			_g.setColour(rgb(m.trackColour(t)));
			circle(_g, r.getX() + 3.5f, r.getY() + 3.5f, 1.5f);
		}

		// The name in the room left, without its group's, which stands over it; a long one gets smaller.
		auto name = m.label(t, _param);
		const auto group = static_cast<size_t>(_param / Model::g_groupSize);
		if(const auto groups = m.groups(); _param != m.levelParam() && group < groups.size()
			&& name.rfind(groups[group].name + ' ', 0) == 0)
		{
			name = name.substr(groups[group].name.size() + 1);
			name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
		}
		const auto room = inner.getWidth() - juce::Font(size).getStringWidthFloat(utf8(value)) - 4.0f;
		auto nameSize = size;
		while(nameSize > 8.0f && juce::Font(nameSize).getStringWidthFloat(utf8(name)) > room)
			nameSize -= 0.5f;
		text(_g, name, inner.withWidth(std::max(0.0f, room)), nameSize, rgb(hot || st.locked ? g_bright : g_label));
	}

	void SequencerView::paintMenu(juce::Graphics& _g) const
	{
		// Every parameter of the track, the lane's own lit, with a dot by the locked ones.
		const auto& m = m_model;
		if(!m.menuOpen())
			return;
		const auto t = m.track();
		const auto r = rect(m.menuRect());
		juce::DropShadow(juce::Colours::black.withAlpha(0.5f), 28, {0, 10}).drawForRectangle(_g, r.toNearestInt());
		_g.setColour(rgb(g_menu));
		_g.fillRoundedRectangle(r, 6.0f);
		_g.setColour(rgb(g_menuEdge));
		_g.drawRoundedRectangle(r.reduced(0.5f), 6.0f, 1.0f);
		textAt(_g, m.menuTitle(), r.getX() + Model::g_menuPad + 6.0f, r.getY() + Model::g_menuPad + 14.0f, 12.0f,
			rgb(g_bright));
		const auto groups = m.groups();
		for(const auto& column : m.menuColumns())
		{
			const auto& h = column.heading;
			textAt(_g, groups[static_cast<size_t>(column.group)].name, h.row.x + 6.0f, h.row.y + 14.0f, 10.5f,
				rgb(g_caption));
			for(const auto& item : column.items)
			{
				const auto hot = m.hover().kind == HitKind::MenuToggle && m.hover().param == item.param;
				const auto shown = item.param == m.param();
				if(hot || shown)
				{
					_g.setColour(rgb(shown ? g_toggleOn : g_menuHover));
					_g.fillRoundedRectangle(rect(item.row), 3.0f);
				}
				if(m.hasLocks(t, item.param))
				{
					_g.setColour(rgb(m.trackColour(t)));
					circle(_g, item.row.x + 8.5f, item.row.y + item.row.h / 2, 2.5f);
				}
				text(_g, m.label(t, item.param), rect(item.row).withTrimmedLeft(17.0f), 12.0f,
					rgb(hot || shown ? g_bright : g_label));
			}
		}
	}

	// Patterns

	bool SequencerView::tickPatterns(const double _nowMilliseconds)
	{
		m_now = _nowMilliseconds;
		auto changed = false;
		// Stopped, the machine takes a pattern at once: a cue it did not take is dropped.
		if(m_model.cued() >= 0 && !m_model.playing() && _nowMilliseconds - m_cuedAt > g_cueTimeoutMilliseconds)
		{
			m_model.clearCue();
			changed = true;
		}
		const auto blink = m_model.cued() >= 0 && std::fmod(_nowMilliseconds, 2 * g_blinkMilliseconds)
			< g_blinkMilliseconds;
		changed |= blink != m_blink;
		m_blink = blink;
		return changed;
	}

	void SequencerView::launch(const int _pattern)
	{
		if(_pattern < 0 || _pattern == m_model.machinePattern())
			return;
		m_model.cue(_pattern);
		m_cuedAt = m_now;
		m_blink = true;
		if(m_selectPattern)
			m_selectPattern(_pattern);
	}

	// A pattern's triangle: green while the machine plays it, light while it is the machine's, stopped, and blinking
	// green while cued.
	juce::Colour SequencerView::launchColour(const int _pattern) const
	{
		const auto& m = m_model;
		if(_pattern == m.machinePattern())
			return rgb(m.playing() ? g_launchOn : g_soft);
		if(_pattern == m.cued())
			return rgb(m_blink ? g_launchOn : g_dim);
		return rgb(g_dim);
	}

	bool SequencerView::pointerToBoard(const Rml::Event& _event, float& _x, float& _y) const
	{
		if(!m_canvas)
			return false;
		const auto mouse = juceRmlUi::helper::getMousePos(_event);
		const auto offset = m_canvas->GetAbsoluteOffset(Rml::BoxArea::Content);
		const auto size = m_canvas->GetBox().GetSize(Rml::BoxArea::Content);
		if(size.x <= 0 || size.y <= 0)
			return false;
		_x = (mouse.x - offset.x) / size.x * m_model.width();
		_y = (mouse.y - offset.y) / size.y * m_model.height();
		return true;
	}

	void SequencerView::setHover(const Model::Hit& _hit)
	{
		if(_hit == m_model.hover())
			return;
		m_model.setHover(_hit);
		repaint();
	}

	void SequencerView::onMouseMove(const Rml::Event& _event)
	{
		float x, y;
		if(!pointerToBoard(_event, x, y))
			return;
		// RmlUi drags with the left button only: what the right one takes away follows the moves.
		if(m_gesture == Gesture::Erase)
			eraseTo(m_model.stepAt(x));
		// A drag keeps what it took hold of.
		if(m_gesture != Gesture::None)
			return;
		auto hit = m_model.hitTest(x, y);
		if(hit.kind == HitKind::MenuOutside)
			hit = {};
		setHover(hit);
	}

	void SequencerView::onScroll(Rml::Event& _event)
	{
		// The notes that show move under the wheel.
		float x, y;
		if(m_gesture != Gesture::None || !pointerToBoard(_event, x, y) || m_model.hitTest(x, y).kind != HitKind::Note)
			return;
		const auto turn = juceRmlUi::helper::getMouseWheelDelta(_event).y;
		_event.StopPropagation();
		if(turn == 0)
			return;
		m_model.scrollNotes(turn < 0 ? 2 : -2);
		m_model.setHover(m_model.hitTest(x, y));
		repaint();
	}

	void SequencerView::onRightDown(Rml::Event& _event, const Model::Hit& _hit)
	{
		// A trig, or a note, goes, and a drag along the track takes the rest it passes; a lock goes from the lane.
		// Anywhere else the button opens the plugin's menu.
		const auto trig = _hit.track >= 0 && _hit.step >= 0 && m_model.trig(_hit.track, _hit.step);
		if(trig && (_hit.kind == HitKind::Cell
			|| (_hit.kind == HitKind::Note && m_model.note(_hit.track, _hit.step) == _hit.param)))
		{
			m_gesture = Gesture::Erase;
			m_downHit = _hit;
			m_lastStep = -1;
			m_reached = 0;
			m_model.setTrack(_hit.track);
			eraseTo(_hit.step);
			_event.StopPropagation();
		}
		else if(_hit.kind == HitKind::Lane && m_model.lock(_hit.track, _hit.step, _hit.param))
		{
			m_model.setParam(_hit.param);	// the lane stays when its last lock goes
			unlock(m_model.lanePairs(_hit.track, _hit.step, _hit.param), _hit.param);
			m_model.endChange();
			_event.StopPropagation();
		}
	}

	void SequencerView::onMouseDown(Rml::Event& _event)
	{
		onMouseUp(false);
		float x, y;
		if(!pointerToBoard(_event, x, y))
			return;
		const auto hit = m_model.hitTest(x, y);
		if(juceRmlUi::helper::isContextMenu(_event))
		{
			onRightDown(_event, hit);
			return;
		}
		if(juceRmlUi::helper::getMouseButton(_event) != juceRmlUi::MouseButton::Left)
			return;
		const auto add = juceRmlUi::helper::getKeyModCtrl(_event) || juceRmlUi::helper::getKeyModCommand(_event);
		const auto range = juceRmlUi::helper::getKeyModShift(_event);
		m_downX = x;
		m_downY = y;
		m_moved = false;
		m_downHit = hit;
		m_downAdd = add;
		m_downRange = range;
		m_lastStep = -1;
		m_reached = 0;

		switch(hit.kind)
		{
		case HitKind::MenuOutside:
			m_model.closeMenu();
			m_model.closeMachines();
			m_model.closeScales();
			m_model.setHover({});
			break;
		case HitKind::MenuInside:
			break;
		case HitKind::MenuToggle:
			m_model.setParam(hit.param);
			m_model.closeMenu();
			m_model.setHover({});
			break;
		case HitKind::PlayButton:
			m_transport = m_model.playing() ? md::PanelControl::Stop : md::PanelControl::Play;
			m_gesture = Gesture::Transport;
			if(m_press)
				m_press(m_transport, true);
			break;
		case HitKind::PanelButton:
			if(m_close)
				m_close();
			return;
		case HitKind::MixerButton:
			if(m_openMixer)
				m_openMixer();
			return;
		case HitKind::SamplesButton:
			if(m_openSamples)
				m_openSamples();
			return;
		case HitKind::UndoButton:
			applyRestore(m_model.undo());
			break;
		case HitKind::RedoButton:
			applyRestore(m_model.redo());
			break;
		case HitKind::Bank:
			m_model.showBank(hit.param);
			break;
		case HitKind::PatternLaunch:
			launch(hit.pattern);
			break;
		case HitKind::PatternCell:
			m_model.showPattern(hit.pattern);
			watchShown();
			break;
		case HitKind::Follow:
			m_model.toggleFollow();
			watchShown();
			break;
		case HitKind::StepPage:
			m_model.showStepPage(hit.param);
			break;
		case HitKind::Length:
			// Up or down, a step at a time.
			m_gesture = Gesture::Length;
			m_lengthStart = m_model.steps();
			m_lengthSent = m_lengthStart;
			m_model.setHover(hit);
			break;
		case HitKind::Speed:
			send(m_model.speedEdit((m_model.speed() + 1) % m_model.speeds()));
			break;
		case HitKind::Swing:
		case HitKind::Accent:
		case HitKind::Tempo:
			m_gesture = Gesture::Value;
			m_valueKind = hit.kind;
			m_valueStart = hit.kind == HitKind::Swing ? m_model.swing() : hit.kind == HitKind::Accent ? m_model.accent()
				: (m_model.tempo() * 10 + 12) / 24;
			m_valueSent = m_valueStart;
			break;
		case HitKind::Name:
			m_model.clickName(hit.track, add || range);
			break;
		case HitKind::Machine:
			m_model.setTrack(hit.track);
			m_model.openMachines(hit.track);
			m_model.setHover({});
			break;
		case HitKind::MachineCell:
			if(m_assignMachine && hit.param != m_model.machineId(hit.track))
				m_assignMachine(hit.track, hit.param);
			m_model.closeMachines();
			m_model.setHover({});
			break;
		case HitKind::ScaleButton:
			m_model.openScales();
			m_model.setHover({});
			break;
		case HitKind::ScaleRoot:
			m_model.setScaleRoot(hit.param);
			break;
		case HitKind::ScaleCell:
			m_model.setScale(hit.param);
			break;
		case HitKind::ScaleLock:
			m_model.toggleScaleLock();
			break;
		case HitKind::NoteShift:
			submitAll(m_model.noteShiftEdits(hit.param));
			break;
		case HitKind::FitScale:
			submitAll(m_model.fitScaleEdits());
			break;
		case HitKind::Mute:
			m_model.clickMute(hit.track);
			break;
		case HitKind::Solo:
			m_model.clickSolo(hit.track, add || range);
			break;
		case HitKind::Cell:
			if(add || range)
			{
				// A click acts when the button comes up, a drag sweeps a rectangle.
				m_gesture = Gesture::Sweep;
				m_sweepBase = add ? m_model.picked() : std::vector<Model::Trig>{};
				break;
			}
			if(m_model.trig(hit.track, hit.step))
			{
				// On a trig: a drag moves it, with the rest of the selection if it is in it.
				if(!m_model.isPicked(hit.track, hit.step))
					m_model.clickCell(hit.track, hit.step, false, false);
				m_gesture = Gesture::Move;
				m_move = {};
				break;
			}
			// On an empty step: a trig, and a drag along the track puts more.
			m_model.clickCell(hit.track, hit.step, false, false);
			m_gesture = Gesture::Paint;
			m_placed = {hit.track, hit.step};
			m_placedAt = juce::Time::getMillisecondCounterHiRes();
			paintTo(hit.step);
			break;
		case HitKind::Chip:
			m_model.setParam(hit.param);
			break;
		case HitKind::LaneMenu:
			m_model.openMenu();
			m_model.setHover({});
			break;
		case HitKind::Scope:
			m_model.toggleScope();
			break;
		case HitKind::Copy:
			m_model.copy();
			break;
		case HitKind::Paste:
			submitAll(m_model.pasteEdits());
			break;
		case HitKind::Clear:
			submitAll(m_model.clearEdits());
			break;
		case HitKind::Earlier:
		case HitKind::Later:
			submitAll(m_model.shiftEdits(hit.kind == HitKind::Earlier ? -1 : 1));
			break;
		case HitKind::Mark:
			m_gesture = Gesture::Mark;
			m_markFlag = static_cast<md::RamFlag>(hit.param);
			m_markOn = !m_model.mark(hit.track, hit.step, m_markFlag);
			markTo(hit.step);
			break;
		case HitKind::MarkAll:
		{
			// The panel's ALL: not a step to undo, as it changes no step.
			const auto flag = static_cast<md::RamFlag>(hit.param);
			send(m_model.markAllEdit(flag, !m_model.markAll(flag)));
			break;
		}
		case HitKind::Note:
			if(add || range)
			{
				m_gesture = Gesture::Sweep;
				m_sweepBase = add ? m_model.picked() : std::vector<Model::Trig>{};
				break;
			}
			m_noteMoves.clear();
			if(m_model.note(hit.track, hit.step) == hit.param)
			{
				// On a note: it joins the selection now, so a drag moves it with the rest.
				m_clickOnUp = m_model.isPicked(hit.track, hit.step);
				if(!m_clickOnUp)
					m_model.clickCell(hit.track, hit.step, false, false);
				for(const auto& p : m_model.picked())
					if(const auto n = m_model.note(p.track, p.step); n >= 0)
						m_noteMoves.push_back({p, n, n});
			}
			else
			{
				// Off the notes: the step's note goes there, with a trig if it has none, and follows the drag.
				m_model.clearSelection();
				m_model.setCursor(hit.track, hit.step);
				submit(m_model.noteEdit(hit.track, hit.step, hit.param));
				m_noteMoves.push_back({{hit.track, hit.step}, hit.param, hit.param});
				m_placed = {hit.track, hit.step};
				m_placedAt = juce::Time::getMillisecondCounterHiRes();
			}
			m_gesture = Gesture::Note;
			m_model.setHover(hit);
			break;
		case HitKind::Lane:
			// A selected trig's bar moves every selected one's; another's follows the pointer, and so do those the
			// drag passes.
			m_gesture = m_model.isPicked(hit.track, hit.step) || add || range ? Gesture::Lane : Gesture::Draw;
			m_model.setParam(hit.param);
			beginEdit(hit.param, m_model.lanePlan(hit.track, hit.step, hit.param));
			m_model.setHover(hit);
			break;
		case HitKind::KitSwitch:
			m_model.setEditKit(true);
			break;
		case HitKind::TrigsSwitch:
			m_model.setEditKit(false);
			break;
		case HitKind::GroupPage:
			m_model.showGroupPage(hit.param);
			break;
		case HitKind::Slider:
			// The lane follows the slider.
			m_model.setParam(hit.param);
			m_gesture = Gesture::Slider;
			beginEdit(hit.param, m_model.sliderPlan(hit.track, hit.param));
			m_model.setHover(hit);
			break;
		case HitKind::None:
			return;
		}
		// Not stopped here: RmlUi looks for a double click only on a mousedown that went on propagating.
		repaint();
	}

	void SequencerView::watchShown()
	{
		if(const auto bridge = m_bridge.lock())
			bridge->watchPattern(m_model.watchedPattern());
	}

	void SequencerView::beginEdit(const int _param, std::vector<Model::PlanRow> _plan)
	{
		m_editParam = _param;
		m_dragLast.reset();
		m_dragValue = 0;
		m_plan = std::move(_plan);
		m_sent.clear();
		for(const auto& row : m_plan)
			m_sent.push_back(row.kit >= 0 ? std::vector<int>{row.kit} : row.start);
	}

	void SequencerView::dragEdit(const float _position, const float _start, const float _perPixel, const bool _fine)
	{
		// Added up move by move, so pressing or letting go of the fine key does not make the value jump.
		m_dragValue += (_position - m_dragLast.value_or(_start)) * _perPixel / (_fine ? 4.0f : 1.0f);
		m_dragLast = _position;
		applyEdit(static_cast<int>(std::lround(m_dragValue)));
	}

	void SequencerView::applyEdit(const int _delta)
	{
		for(size_t i = 0; i < m_plan.size(); ++i)
		{
			const auto& row = m_plan[i];
			auto& sent = m_sent[i];
			if(row.kit >= 0)
			{
				const auto v = std::clamp(row.kit + _delta, 0, static_cast<int>(Model::g_maxValue));
				if(v != sent[0] && m_setKit)
				{
					m_model.recordKit(row.track, m_editParam, v);
					m_setKit(row.track, m_editParam, v);
					sent[0] = v;
				}
				continue;
			}
			for(size_t k = 0; k < row.steps.size(); ++k)
			{
				const auto v = std::clamp(row.start[k] + _delta, 0, static_cast<int>(Model::g_maxValue));
				// A trig's first lock is sent even at its own value, so the lane shows it as locked.
				if(v == sent[k] && m_model.lock(row.track, row.steps[k], m_editParam))
					continue;
				if(const auto edit = m_model.lockEdit(row.track, row.steps[k], m_editParam, v))
				{
					submit(*edit);
					sent[k] = v;
				}
			}
		}
	}

	void SequencerView::onDrag(Rml::Event& _event)
	{
		float x, y;
		if(m_gesture == Gesture::None || !pointerToBoard(_event, x, y))
			return;
		_event.StopPropagation();
		const auto shift = juceRmlUi::helper::getKeyModShift(_event);
		const auto fine = shift || juceRmlUi::helper::getKeyModCommand(_event) || juceRmlUi::helper::getKeyModCtrl(_event);

		switch(m_gesture)
		{
		case Gesture::Sweep:
			if(!m_moved && std::hypot(x - m_downX, y - m_downY) < 4.0f)
				return;
			m_moved = true;
			m_model.sweep({m_downX, m_downY, x, y}, m_sweepBase, m_downAdd);
			repaint();
			break;
		case Gesture::Paint:
			paintTo(m_model.stepAt(x));
			break;
		case Gesture::Slider:
		{
			// The slider's width is the whole range, across or up.
			if(!m_moved && std::hypot(x - m_downX, y - m_downY) < 2.0f)
				return;
			m_moved = true;
			dragEdit(x - y, m_downX - m_downY, Model::g_maxValue / m_model.sliderRect(m_editParam).w, fine);
			break;
		}
		case Gesture::Lane:
		case Gesture::Draw:
		{
			if(!m_moved && std::hypot(x - m_downX, y - m_downY) < 2.0f)
				return;
			// From where the button went down, however far a quick drag's first move is.
			if(m_gesture == Gesture::Draw && !m_moved)
				drawTo(m_downHit.step, m_downY);
			m_moved = true;
			if(m_gesture == Gesture::Draw)
				drawTo(m_model.stepAt(x), y);
			else
				dragEdit(-y, -m_downY, Model::g_maxValue / m_model.laneTravel(), fine);
			break;
		}
		case Gesture::Note:
		{
			if(!m_moved && std::abs(m_downY - y) < 2.0f)
				return;
			m_moved = true;
			const auto delta = static_cast<int>(std::lround((m_downY - y) / m_model.semitone()));
			for(auto& move : m_noteMoves)
			{
				const auto n = m_model.snapNote(std::clamp(move.start + delta, 0, 127));
				if(n == move.sent)
					continue;
				submit(m_model.noteEdit(move.trig.track, move.trig.step, n));
				move.sent = n;
			}
			auto hot = m_downHit;
			hot.param = m_model.snapNote(std::clamp(m_downHit.param + delta, 0, 127));
			m_model.setHover(hot);
			repaint();
			break;
		}
		case Gesture::Move:
		{
			if(!m_moved && std::hypot(x - m_downX, y - m_downY) < 4.0f)
				return;
			m_moved = true;
			// Whole steps across; whole tracks to the track under the pointer. Alt copies, as in Live.
			auto steps = static_cast<int>(std::lround((x - m_downX) / m_model.stepWidth()));
			auto tracks = m_move.tracks;
			const auto over = m_model.hitTest(x, y);
			if(over.track >= 0 && y < m_model.rowsBottom() && x < m_model.timelineWidth())
				tracks = over.track - m_downHit.track;
			m_model.clampMove(tracks, steps);
			m_move = {tracks, steps, juceRmlUi::helper::getKeyModAlt(_event)};
			m_model.setMovePreview(m_move);
			repaint();
			break;
		}
		case Gesture::Mark:
			markTo(m_model.stepAt(x));
			break;
		case Gesture::Value:
		{
			// Swing a percent, accent a level, the tempo a bpm per step; shift, a tenth of a bpm.
			const auto tenths = m_valueKind == HitKind::Tempo && shift;
			const auto perStep = Model::g_lengthDrag * (fine && !tenths ? 4.0f : 1.0f);
			auto delta = static_cast<int>(std::lround((m_downY - y) / perStep));
			if(m_valueKind == HitKind::Tempo && !tenths)
				delta *= 10;
			const auto value = m_valueKind == HitKind::Swing ? std::clamp(m_valueStart + delta, 50, 80)
				: m_valueKind == HitKind::Accent ? std::clamp(m_valueStart + delta, 0, 15)
				: std::clamp(m_valueStart + delta, 300, 3000);
			if(value == m_valueSent)
				break;
			m_valueSent = value;
			if(m_valueKind == HitKind::Swing)
				send(m_model.swingEdit(value));
			else if(m_valueKind == HitKind::Accent)
				send(m_model.accentEdit(value));
			else if(m_setTempo)
				m_setTempo((value * 24 + 5) / 10);
			repaint();
			break;
		}
		case Gesture::Length:
		{
			const auto perStep = Model::g_lengthDrag * (fine ? 4.0f : 1.0f);
			const auto delta = static_cast<int>(std::lround((m_downY - y) / perStep));
			const auto edit = m_model.lengthEdit(m_lengthStart + delta);
			if(edit.value == m_lengthSent)
				break;
			submit(edit);
			m_lengthSent = edit.value;
			repaint();
			break;
		}
		case Gesture::Erase:
		case Gesture::Transport:
		case Gesture::None:
			break;
		}
	}

	void SequencerView::onMouseUp(const bool _commit)
	{
		const auto gesture = m_gesture;
		m_gesture = Gesture::None;
		if(gesture == Gesture::None)
			return;
		switch(gesture)
		{
		case Gesture::Value:
			m_valueKind = HitKind::None;
			break;
		case Gesture::Move:
			m_model.setMovePreview({});
			if(m_moved && _commit)
				submitAll(m_model.moveEdits(m_move.tracks, m_move.steps, m_move.copy));
			else if(_commit)
				m_model.clickCell(m_downHit.track, m_downHit.step, m_downAdd, m_downRange);
			break;
		case Gesture::Transport:
			if(m_press)
				m_press(m_transport, false);
			break;
		case Gesture::Sweep:
			if(m_moved)
				m_model.endSweep();
			else if(_commit)
				m_model.clickCell(m_downHit.track, m_downHit.step, m_downAdd, m_downRange);
			break;
		case Gesture::Note:
			if(!m_moved && _commit && m_clickOnUp)
				m_model.clickCell(m_downHit.track, m_downHit.step, m_downAdd, m_downRange);
			m_noteMoves.clear();
			m_clickOnUp = false;
			m_model.setHover({});
			break;
		case Gesture::Slider:
		case Gesture::Lane:
		case Gesture::Draw:
			m_plan.clear();
			m_sent.clear();
			m_model.setHover({});
			break;
		case Gesture::Length:
			m_model.setHover({});
			break;
		case Gesture::Paint:
		case Gesture::Erase:
		case Gesture::Mark:
		case Gesture::None:
			break;
		}
		// Whatever the gesture sent is one step to undo.
		m_model.endChange();
		repaint();
	}

	void SequencerView::unlock(const std::vector<Model::Trig>& _trigs, const int _param)
	{
		for(const auto& t : _trigs)
			if(const auto edit = m_model.unlockEdit(t.track, t.step, _param))
				submit(*edit);
	}

	void SequencerView::onDoubleClick(Rml::Event& _event)
	{
		float x, y;
		if(!pointerToBoard(_event, x, y))
			return;
		const auto hit = m_model.hitTest(x, y);
		switch(hit.kind)
		{
		case HitKind::Cell:
		case HitKind::Note:
			// Takes the trig away, unless the first of the two clicks put it there.
			if(!m_model.trig(hit.track, hit.step)
				|| (hit.kind == HitKind::Note && m_model.note(hit.track, hit.step) != hit.param)
				|| (m_placed == Model::Trig{hit.track, hit.step}
					&& juce::Time::getMillisecondCounterHiRes() - m_placedAt < g_placedMilliseconds))
				return;
			submit(m_model.trigEdit(hit.track, hit.step, false));
			break;
		case HitKind::Lane:
			// Clears the lock on the trigs a drag here would move.
			unlock(m_model.lanePairs(hit.track, hit.step, hit.param), hit.param);
			break;
		case HitKind::Slider:
			// Clears the lock on the selected trigs of each track the slider reaches; the kit's value goes to the
			// one the machine starts it with.
			if(m_model.editsKit() || hit.param == m_model.levelParam())
			{
				for(const auto t : m_model.linkRows(hit.track, hit.param))
				{
					if(!m_setKit || !m_default)
						break;
					const auto value = m_default(t, hit.param);
					m_model.recordKit(t, hit.param, value);
					m_setKit(t, hit.param, value);
				}
			}
			else
				unlock(m_model.sliderUnlocks(hit.track, hit.param), hit.param);
			break;
		default:
			return;
		}
		m_model.endChange();
		// The button coming up ends the double click, not a click of its own.
		m_gesture = Gesture::None;
		m_plan.clear();
		m_sent.clear();
		m_noteMoves.clear();
		m_clickOnUp = false;
		_event.StopPropagation();
	}

	void SequencerView::submit(const md::RamEdit& _edit)
	{
		m_model.recordEdit(_edit);
		send(_edit);
	}

	void SequencerView::send(const md::RamEdit& _edit)
	{
		// What does not fit in the queue waits, in order: a whole pattern is more than it holds.
		m_pending.push_back(_edit);
		sendPending();
	}

	void SequencerView::sendPending()
	{
		const auto bridge = m_bridge.lock();
		if(!bridge)
			m_pending.clear();
		while(!m_pending.empty() && bridge->submit(m_pending.front()))
			m_pending.pop_front();
	}

	// The steps from the last one a gesture reached to this one, each once, so that a quick drag leaves none out.
	std::vector<int> SequencerView::reach(const int _step)
	{
		std::vector<int> out;
		const auto from = m_lastStep < 0 ? _step : m_lastStep;
		for(int s = std::min(from, _step); s <= std::max(from, _step); ++s)
		{
			if(s < 0 || s >= m_model.steps() || (m_reached >> s & 1))
				continue;
			m_reached |= 1ull << s;
			out.push_back(s);
		}
		m_lastStep = _step;
		return out;
	}

	void SequencerView::markTo(const int _step)
	{
		for(const auto s : reach(_step))
			if(m_model.mark(m_model.track(), s, m_markFlag) != m_markOn)
				submit(m_model.markEdit(m_model.track(), s, m_markFlag, m_markOn));
		repaint();
	}

	void SequencerView::paintTo(const int _step)
	{
		for(const auto s : reach(_step))
			if(!m_model.trig(m_downHit.track, s))
				submit(m_model.trigEdit(m_downHit.track, s, true));
		repaint();
	}

	void SequencerView::eraseTo(const int _step)
	{
		for(const auto s : reach(_step))
			if(m_model.trig(m_downHit.track, s))
				submit(m_model.trigEdit(m_downHit.track, s, false));
		repaint();
	}

	void SequencerView::drawTo(const int _step, const float _y)
	{
		// Unlike the others, a step takes a value again for as long as the pointer is on it; the steps a quick drag
		// jumps over take values in between.
		const auto value = m_model.laneValueAt(_y);
		if(m_lastStep < 0 || m_lastStep == _step)
		{
			m_lastStep = _step;
			m_lastValue = value;
		}
		const auto steps = _step - m_lastStep;
		for(int k = steps == 0 ? 0 : 1; k <= std::abs(steps); ++k)
		{
			const auto v = steps == 0 ? value : m_lastValue + (value - m_lastValue) * k / std::abs(steps);
			const auto s = m_lastStep + (steps < 0 ? -k : k);
			if(const auto edit = m_model.lockEdit(m_model.track(), s, m_downHit.param, v))
				submit(*edit);
		}
		m_lastValue = value;
		m_lastStep = _step;
		repaint();
	}

	void SequencerView::submitAll(const std::optional<std::vector<md::RamEdit>>& _edits)
	{
		if(!_edits)
		{
			m_lockFlash = true;
			m_lockFlashUntil = juce::Time::getMillisecondCounterHiRes() + 1200.0;
		}
		else
		{
			for(const auto& edit : *_edits)
				submit(edit);
		}
		m_model.endChange();
		repaint();
	}

	void SequencerView::applyRestore(const Model::Restore& _restore)
	{
		for(const auto& edit : _restore.edits)
			send(edit);
		for(const auto& k : _restore.kits)
			if(m_setKit)
				m_setKit(k.track, k.param, k.value);
		repaint();
	}

	void SequencerView::onKeyDown(Rml::Event& _event)
	{
		// Cmd+Z undoes, Cmd+Shift+Z redoes (Ctrl on Windows and Linux, where Ctrl+Y redoes too). Cmd+C copies what the
		// Copy button does and Cmd+V pastes it, trigs at the step under the pointer; Cmd+X cuts the selected trigs,
		// and Delete or Backspace takes them away.
		if(!m_open || m_gesture != Gesture::None || m_model.menuOpen() || m_model.scalesOpen())
			return;
		const auto key = juceRmlUi::helper::getKeyIdentifier(_event);
		const auto command = juceRmlUi::helper::getKeyModCommand(_event) || juceRmlUi::helper::getKeyModCtrl(_event);
		if(command && (key == Rml::Input::KI_Z || key == Rml::Input::KI_Y))
		{
			const auto redo = key == Rml::Input::KI_Y || juceRmlUi::helper::getKeyModShift(_event);
			applyRestore(redo ? m_model.redo() : m_model.undo());
		}
		else if(command && key == Rml::Input::KI_C)
		{
			m_model.copy();
			repaint();
		}
		else if(command && key == Rml::Input::KI_X)
		{
			if(m_model.copySelection())
				submitAll(m_model.clearEdits());
		}
		else if(command && key == Rml::Input::KI_V)
		{
			// The next paste from the keyboard goes on from this one, until the pointer moves to another step.
			if(const auto& h = m_model.hover(); h.kind == HitKind::Cell && !(h == m_pastedAt))
			{
				m_model.setCursor(h.track, h.step);
				m_pastedAt = h;
			}
			submitAll(m_model.pasteEdits());
		}
		else if(!command && (key == Rml::Input::KI_DELETE || key == Rml::Input::KI_BACK) && !m_model.picked().empty())
			submitAll(m_model.clearEdits());
		else
			return;
		_event.StopPropagation();
	}
}
