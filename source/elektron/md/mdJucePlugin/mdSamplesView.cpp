#include "mdSamplesView.h"

#include "mdBoardStyle.h"

#include "juceRmlUi/rmlElemCanvas.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/rmlMenu.h"

#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/Elements/ElementFormControlInput.h"

#include <algorithm>
#include <cmath>

namespace mdJucePlugin
{
	using namespace board;

	namespace
	{
		constexpr float g_topBar = SequencerModel::g_topBar;
		constexpr int g_columns = 4;
		constexpr int g_rows = md::SampleBank::Slots / g_columns;
		constexpr float g_margin = 14.0f;
		constexpr float g_gap = 5.0f;
		constexpr int g_peaks = 150;
		constexpr double g_readMilliseconds = 250.0;	// between two looks at the machine's memory
		constexpr double g_storeMilliseconds = 20000.0;	// the longest the machine may take to write what it received
		constexpr uint32_t g_accent = 0xe39a4d;	// as the board's marks
		constexpr uint32_t g_waiting = 0x4a3524;	// the ground of a slot a file waits in
		constexpr double g_bytesPerMegabyte = 1000000.0;

		juce::Rectangle<float> rect(const SequencerModel::Rect& _r)
		{
			return {_r.x, _r.y, _r.w, _r.h};
		}

		std::string number(const int _slot)
		{
			const auto n = std::to_string(_slot + 1);
			return n.size() < 2 ? '0' + n : n;
		}

		std::string machineName(const int _slot) { return "ROM-" + number(_slot); }

		std::string decimals(const double _value, const int _digits)
		{
			return juce::String(_value, _digits).toStdString();
		}

		std::string size(const uint32_t _words)
		{
			const auto bytes = static_cast<double>(_words) * 2.0;
			return bytes < g_bytesPerMegabyte ? std::to_string(static_cast<int>(std::ceil(bytes / 1000.0))) + " KB"
				: decimals(bytes / g_bytesPerMegabyte, 2) + " MB";
		}

		std::vector<float> peaksOf(const std::vector<int16_t>& _samples)
		{
			std::vector<float> peaks(g_peaks, 0.0f);
			// Each bar takes at least one sample, also of a sample shorter than the picture.
			for(size_t bar = 0; bar < peaks.size() && !_samples.empty(); ++bar)
			{
				const auto begin = bar * _samples.size() / peaks.size();
				const auto end = std::max(begin + 1, (bar + 1) * _samples.size() / peaks.size());
				for(auto i = begin; i < end; ++i)
					peaks[bar] = std::max(peaks[bar], std::abs(static_cast<float>(_samples[i])) / 32768.0f);
			}
			return peaks;
		}
	}

	SamplesView::SamplesView(const SequencerModel& _model, Rml::Element& _body, Host _host,
		std::function<void()> _open)
		: m_model(_model)
		, m_host(std::move(_host))
		// Between PATTERN and MIXER.
		, m_button(_body, "samplesButton", "SAMPLES", 958.0f, std::move(_open))
	{
		auto* doc = _body.GetOwnerDocument();
		auto view = doc->CreateElement("div");
		view->SetId("samplesView");
		view->SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Absolute);
		view->SetProperty(Rml::PropertyId::Left, Rml::Property(0.0f, Rml::Unit::DP));
		view->SetProperty(Rml::PropertyId::Top, Rml::Property(0.0f, Rml::Unit::DP));
		view->SetProperty(Rml::PropertyId::Width, Rml::Property(m_model.width(), Rml::Unit::DP));
		view->SetProperty(Rml::PropertyId::Height, Rml::Property(m_model.height(), Rml::Unit::DP));
		view->SetProperty(Rml::PropertyId::ZIndex, Rml::Property(100.0f, Rml::Unit::NUMBER));
		view->SetProperty(Rml::PropertyId::BackgroundColor, Rml::Property(Rml::Colourb(0x11, 0x13, 0x15),
			Rml::Unit::COLOUR));
		view->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		m_view = _body.AppendChild(std::move(view));

		m_canvas = juceRmlUi::ElemCanvas::create(m_view);
		m_canvas->setClearEveryFrame(true);
		m_canvas->setPixelAligned(true);
		m_canvas->setRepaintGraphicsCallback([this](const juce::Image&, juce::Graphics& _g) { paint(_g); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mousedown, [this](Rml::Event& _e) { onMouseDown(_e); });
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mousemove, [this](Rml::Event& _e)
		{
			float x, y;
			if(pointer(_e, x, y))
				setHover(hitTest(x, y));
		});
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Mouseout, [this](Rml::Event&) { setHover({}); });

		// The name is typed in a field of its own over the canvas.
		auto input = doc->CreateElement("input");
		input->SetAttribute("type", "text");
		input->SetAttribute("maxlength", static_cast<int>(md::SampleBank::NameLength));
		input->SetId("sampleName");
		const auto r = nameBox();
		input->SetProperty("position", "absolute");
		input->SetProperty("display", "none");
		input->SetProperty("box-sizing", "border-box");
		input->SetProperty(Rml::PropertyId::Left, Rml::Property(r.x, Rml::Unit::DP));
		input->SetProperty(Rml::PropertyId::Top, Rml::Property(r.y, Rml::Unit::DP));
		input->SetProperty(Rml::PropertyId::Width, Rml::Property(r.w, Rml::Unit::DP));
		input->SetProperty(Rml::PropertyId::Height, Rml::Property(r.h, Rml::Unit::DP));
		input->SetProperty("padding", "5dp 10dp");
		input->SetProperty("font-size", "13dp");
		input->SetProperty("line-height", "16dp");
		input->SetProperty("color", "#e4e7eb");
		input->SetProperty("background", "#111315");
		input->SetProperty("border", "1dp #3a3f47");
		input->SetProperty("border-radius", "3dp");
		m_name = dynamic_cast<Rml::ElementFormControlInput*>(m_view->AppendChild(std::move(input)));
		if(m_name)
		{
			juceRmlUi::EventListener::Add(m_name, Rml::EventId::Change, [this](Rml::Event&) { nameChanged(); });
			juceRmlUi::EventListener::Add(m_name, Rml::EventId::Blur, [this](Rml::Event&) { showName(); });
			juceRmlUi::EventListener::Add(m_name, Rml::EventId::Keydown, [this](const Rml::Event& _e)
			{
				const auto key = juceRmlUi::helper::getKeyIdentifier(_e);
				if(key == Rml::Input::KI_RETURN || key == Rml::Input::KI_NUMPADENTER || key == Rml::Input::KI_ESCAPE)
					m_name->Blur();
			});
		}

		init(m_canvas);
		setAllowLocations(false, false);
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Dragmove, [this](const Rml::Event& _e)
		{
			float x, y;
			const auto hit = m_dropping && pointer(_e, x, y) ? hitTest(x, y) : Hit{};
			const auto slot = hit.kind == Kind::Slot ? hit.index : -1;
			if(slot != m_dropSlot)
			{
				m_dropSlot = slot;
				repaint();
			}
		});
		juceRmlUi::EventListener::Add(m_canvas, Rml::EventId::Dragout, [this](Rml::Event&)
		{
			m_dropping = false;
			m_dropSlot = -1;
			repaint();
		});
	}

	SamplesView::~SamplesView()
	{
		if(m_listening)
			m_host.stopListening();
	}

	void SamplesView::setOpen(const bool _open)
	{
		if(_open == m_open)
			return;
		m_open = _open;
		m_hover = {};
		m_dropping = false;
		m_dropSlot = -1;
		if(_open)
		{
			m_readAt = 0;
			m_stored = {};
			m_view->RemoveProperty(Rml::PropertyId::Display);
		}
		else
		{
			if(m_name)
				m_name->Blur();
			if(m_listening)
				m_host.stopListening();
			m_view->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		}
		showName();
		repaint();
	}

	void SamplesView::tick(const double _nowMilliseconds)
	{
		// A transfer runs to its end with the view closed too, for the names.
		if(m_transferring)
		{
			const auto transfer = m_host.transfer();
			if(transfer.state == Transfer::State::Running)
			{
				if(std::abs(transfer.progress - m_progress) > 0.005f)
				{
					m_progress = transfer.progress;
					repaint();
				}
			}
			else
			{
				finishTransfer(transfer);
				m_storingSince = _nowMilliseconds;
				m_readAt = 0;
			}
		}
		if(!m_open && !isSending())
			return;

		if(const auto listening = m_host.isListening(); listening != m_listening)
		{
			m_listening = listening;
			repaint();
		}

		// During a transfer the machine's memory is not read.
		if(m_transferring || (_nowMilliseconds >= m_readAt && _nowMilliseconds < m_readAt + g_readMilliseconds))
			return;
		m_readAt = _nowMilliseconds;
		md::SampleBank bank;
		const auto has = m_host.readBank(bank);
		if(has)
		{
			const auto changed = !m_hasBank || bank.freeWords != m_bank.freeWords
				|| !std::equal(bank.slots.begin(), bank.slots.end(), m_bank.slots.begin(), [](const auto& _a, const auto& _b)
					{ return _a.words == _b.words && _a.name == _b.name && _a.rate == _b.rate; });
			m_bank = std::move(bank);
			m_hasBank = true;
			if(m_selected < 0)
				select(emptySlotFrom(0));
			if(changed)
				repaint();
			readStored();
		}
		if(m_storing.empty())
			return;
		// The machine writes them once its own window closes; the slots then show them.
		const auto stored = has && std::all_of(m_storing.begin(), m_storing.end(), [this](const Sent& _s)
		{
			return slot(_s.slot).words == _s.words;
		});
		if(!stored && _nowMilliseconds < m_storingSince + g_storeMilliseconds)
			return;
		if(!stored)
			setStatus("The machine has not shown the sample yet. Check its display.", true);
		else if(!m_problem)
			setStatus(m_storing.size() == 1
				? "Done. Put the machine " + machineName(m_storing.front().slot) + " on a track to play it."
				: "Done. Put their ROM machines on tracks to play them.");
		m_storing.clear();
		m_stored = {};
		readStored();
		showName();
		repaint();
	}

	void SamplesView::finishTransfer(const Transfer& _transfer)
	{
		m_transferring = false;
		m_progress = 0;
		// The machine takes them in the order they were sent.
		const auto count = _transfer.state == Transfer::State::Done ? m_sent.size()
			: std::min(m_sent.size(), static_cast<size_t>(std::max(_transfer.stored, 0)));
		m_storing.assign(m_sent.begin(), m_sent.begin() + static_cast<std::ptrdiff_t>(count));
		m_sent.clear();
		for(const auto& s : m_storing)
		{
			m_host.setName(s.slot, s.words, s.name);
			m_pending.erase(s.slot);
		}
		if(_transfer.state == Transfer::State::Done)
			setStatus("The machine is storing " + std::string(count == 1 ? "it" : "them") + "\xe2\x80\xa6");
		else
			setStatus(_transfer.error.empty() ? "The transfer was stopped." : _transfer.error, true);
		showName();
		repaint();
	}

	void SamplesView::setStatus(std::string _text, const bool _problem)
	{
		m_status = std::move(_text);
		m_problem = _problem;
		repaint();
	}

	const SamplesView::Pending* SamplesView::pending(const int _slot) const
	{
		const auto it = m_pending.find(_slot);
		return it == m_pending.end() ? nullptr : &it->second;
	}

	int SamplesView::emptySlotFrom(const int _slot) const
	{
		for(int i = 0; i < md::SampleBank::Slots; ++i)
		{
			const auto s = (std::max(_slot, 0) + i) % md::SampleBank::Slots;
			if(!slot(s).words && !pending(s))
				return s;
		}
		return _slot < 0 ? 0 : _slot;
	}

	uint32_t SamplesView::wordsAfterSending() const
	{
		auto words = m_bank.usedWords();
		for(const auto& [s, p] : m_pending)
			words += p.words() - slot(s).words;
		return words;
	}

	bool SamplesView::canSend() const
	{
		return m_hasBank && !m_pending.empty() && !isSending() && wordsAfterSending() <= capacity();
	}

	void SamplesView::addFiles(const std::vector<std::string>& _paths, const int _slot)
	{
		if(isSending())
			return;
		std::string error;
		int added = 0;
		auto target = _slot >= 0 ? _slot : std::max(m_selected, 0);
		const auto first = target;
		for(const auto& path : _paths)
		{
			const auto file = juce::File::createFileWithoutCheckingPath(juce::String::fromUTF8(path.c_str()));
			Pending p;
			std::string problem;
			if(!loadSampleFile(file, p.file, problem))
			{
				error = file.getFileName().toStdString() + ": " + problem;
				continue;
			}
			if(added)
			{
				target = emptySlotFrom(target + 1);
				if(slot(target).words || pending(target))
				{
					error = "There are no more empty slots.";
					break;
				}
			}
			p.name = p.file.name;
			p.peaks = peaksOf(p.file.samples);
			m_pending[target] = std::move(p);
			++added;
		}
		setStatus(error, !error.empty());
		if(m_listening)
			m_host.stopListening();
		select(first);
	}

	void SamplesView::select(const int _slot)
	{
		m_selected = _slot;
		readStored();
		showName();
		repaint();
	}

	void SamplesView::readStored()
	{
		const auto words = m_selected < 0 ? 0 : slot(m_selected).words;
		if(m_stored.slot == m_selected && m_stored.words == words && (!words || !m_stored.samples.empty()))
			return;
		if(m_listening && !pending(m_selected))
			m_host.stopListening();
		m_stored = {m_selected, words, {}, {}};
		if(!words)
			return;
		// Empty while the machine still writes it: the next look tries again.
		m_stored.samples = m_host.readAudio(m_selected, words);
		if(m_stored.samples.empty())
			return;
		m_stored.peaks = peaksOf(m_stored.samples);
		repaint();
	}

	bool SamplesView::canListen() const
	{
		return !isSending() && (pending(m_selected) || !m_stored.samples.empty());
	}

	void SamplesView::moveTo(const int _slot)
	{
		if(_slot == m_selected || !pending(m_selected) || isSending())
			return;
		if(pending(_slot))
			std::swap(m_pending[_slot], m_pending[m_selected]);
		else
		{
			m_pending[_slot] = std::move(m_pending[m_selected]);
			m_pending.erase(m_selected);
		}
		select(_slot);
	}

	void SamplesView::send()
	{
		if(!canSend())
			return;
		if(m_listening)
			m_host.stopListening();
		std::vector<uint8_t> bytes;
		m_sent.clear();
		for(auto& [s, p] : m_pending)
		{
			if(p.name.empty())
				p.name = p.file.name;
			const auto dump = md::encodeSampleDump(s, p.name, p.file.samples, p.file.rate);
			bytes.insert(bytes.end(), dump.begin(), dump.end());
			m_sent.push_back({s, p.words(), p.name});
		}
		std::string error;
		if(!m_host.send(std::move(bytes), error))
		{
			m_sent.clear();
			setStatus(error, true);
			return;
		}
		m_transferring = true;
		m_progress = 0;
		setStatus({});
		showName();
	}

	void SamplesView::showName()
	{
		if(!m_name)
			return;
		const auto* p = m_open ? pending(m_selected) : nullptr;
		if(!p || isSending())
		{
			m_name->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
			return;
		}
		m_name->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::Block);
		m_settingName = true;
		m_name->SetValue(p->name);
		m_settingName = false;
	}

	void SamplesView::nameChanged()
	{
		const auto it = m_pending.find(m_selected);
		if(m_settingName || it == m_pending.end())
			return;
		it->second.name = md::sampleName(m_name->GetValue());
		repaint();
	}

	void SamplesView::openSlotMenu()
	{
		juceRmlUi::Menu menu;
		for(int s = 0; s < md::SampleBank::Slots; ++s)
		{
			const auto* p = pending(s);
			const auto& in = slot(s);
			auto text = machineName(s);
			if(p || in.words)
				text += "  " + (p ? p->name : in.name.empty() ? decimals(in.words / in.rate, 2) + " s" : in.name);
			menu.addEntry(text, true, s == m_selected, [this, s] { moveTo(s); });
		}
		const auto r = slotBox();
		const auto offset = m_canvas->GetAbsoluteOffset(Rml::BoxArea::Content);
		const auto scale = m_canvas->GetBox().GetSize(Rml::BoxArea::Content).x / m_model.width();
		// Four columns, open to the left so that they stay in the window.
		menu.runModal(m_canvas, {offset.x + (r.x - 260.0f) * scale, offset.y + (r.y + r.h + 2.0f) * scale}, g_rows);
	}

	// Geometry

	SamplesView::Rect SamplesView::slotRect(const int _slot) const
	{
		const auto w = (sideX() - 2 * g_margin - g_gap * (g_columns - 1)) / g_columns;
		const auto h = (m_model.height() - g_topBar - 2 * g_margin - g_gap * (g_rows - 1)) / g_rows;
		return {g_margin + static_cast<float>(_slot / g_rows) * (w + g_gap),
			g_topBar + g_margin + static_cast<float>(_slot % g_rows) * (h + g_gap), w, h};
	}

	SamplesView::Rect SamplesView::memoryBar() const { return {m_model.width() - 238.0f, 19.0f, 120.0f, 6.0f}; }
	SamplesView::Rect SamplesView::waveRect() const { return {sideX() + 16.0f, 88.0f, 298.0f, 92.0f}; }
	SamplesView::Rect SamplesView::slotBox() const { return {sideX() + 82.0f, 230.0f, 232.0f, 28.0f}; }
	SamplesView::Rect SamplesView::nameBox() const { return {sideX() + 82.0f, 266.0f, 232.0f, 28.0f}; }

	SamplesView::Rect SamplesView::listenButton() const
	{
		return {sideX() + 16.0f, pending(m_selected) ? 334.0f : 210.0f, 92.0f, 30.0f};
	}

	SamplesView::Rect SamplesView::sendButton() const { return {sideX() + 114.0f, 334.0f, 200.0f, 30.0f}; }
	SamplesView::Rect SamplesView::removeButton() const { return {sideX() + 254.0f, 56.0f, 60.0f, 22.0f}; }

	SamplesView::Rect SamplesView::filesBox() const
	{
		if(pending(m_selected))
			return {sideX() + 16.0f, m_model.height() - 86.0f, 298.0f, 70.0f};
		return m_selected >= 0 && slot(m_selected).words ? Rect{sideX() + 16.0f, 254.0f, 298.0f, 66.0f}
			: Rect{sideX() + 16.0f, 88.0f, 298.0f, 206.0f};
	}

	SamplesView::Hit SamplesView::hitTest(const float _x, const float _y) const
	{
		for(int i = 0; i < m_model.viewTabCount(); ++i)
			if(m_model.viewTab(static_cast<SequencerModel::ViewTab>(i)).contains(_x, _y))
				return {Kind::Tab, i};
		if(!m_hasBank)
			return {};
		for(int s = 0; s < md::SampleBank::Slots; ++s)
			if(slotRect(s).contains(_x, _y))
				return {Kind::Slot, s};
		if(filesBox().contains(_x, _y))
			return {Kind::Files};
		if((!m_pending.empty() || isSending()) && sendButton().contains(_x, _y))
			return {Kind::Send};
		if((pending(m_selected) || (m_selected >= 0 && slot(m_selected).words)) && listenButton().contains(_x, _y))
			return {Kind::Listen};
		if(!pending(m_selected))
			return {};
		if(slotBox().contains(_x, _y))
			return {Kind::SlotMenu};
		if(removeButton().contains(_x, _y))
			return {Kind::Remove};
		return {};
	}

	// Painting

	void SamplesView::repaint()
	{
		if(m_canvas && m_open)
			m_canvas->repaint();
	}

	void SamplesView::paint(juce::Graphics& _g) const
	{
		const auto area = m_canvas->GetBox().GetSize(Rml::BoxArea::Content);
		if(area.x <= 0 || m_model.width() <= 0)
			return;
		juce::Graphics::ScopedSaveState state(_g);
		_g.addTransform(juce::AffineTransform::scale(area.x / m_model.width()));
		_g.setColour(rgb(g_timeline));
		_g.fillRect(0.0f, 0.0f, m_model.width(), m_model.height());
		for(int s = 0; s < md::SampleBank::Slots; ++s)
			paintSlot(_g, s);
		paintSide(_g);
		paintTopBar(_g);
	}

	void SamplesView::paintTopBar(juce::Graphics& _g) const
	{
		const auto w = m_model.width();
		_g.setColour(rgb(g_bar));
		_g.fillRect(0.0f, 0.0f, w, g_topBar);
		_g.setColour(juce::Colours::white.withAlpha(0.07f));
		_g.fillRect(0.0f, 0.0f, w, 1.0f);
		_g.setColour(rgb(g_edge));
		_g.fillRect(0.0f, g_topBar - 1.0f, w, 1.0f);
		text(_g, "Machinedrum", {16, 0, 112, g_topBar}, 13.0f, rgb(g_bright), juce::Justification::centredLeft, true);
		SequencerView::paintViewTabs(_g, m_model, SequencerModel::ViewTab::Samples,
			m_hover.kind == Kind::Tab ? static_cast<SequencerModel::ViewTab>(m_hover.index) : SequencerModel::ViewTab::Samples);
		if(!m_hasBank)
			return;

		// The memory in use, and what the waiting files add to it.
		const auto bar = rect(memoryBar());
		const auto total = static_cast<float>(std::max(capacity(), 1u));
		const auto after = wordsAfterSending();
		const auto full = after > capacity();
		text(_g, "Memory", {bar.getX() - 60.0f, 0, 52, g_topBar}, 12.0f, rgb(g_label), juce::Justification::centredRight);
		_g.setColour(rgb(g_tabOn));
		_g.fillRoundedRectangle(bar, 3.0f);
		const auto part = [&](const uint32_t _words, const uint32_t _colour)
		{
			_g.setColour(rgb(_colour));
			_g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * std::min(1.0f, static_cast<float>(_words) / total)), 3.0f);
		};
		if(after > m_bank.usedWords())
			part(after, full ? g_full : g_accent);
		part(std::min(m_bank.usedWords(), after), g_grey);
		text(_g, decimals(after * 2.0 / g_bytesPerMegabyte, 2) + " of " + decimals(total * 2.0 / g_bytesPerMegabyte, 2)
			+ " MB", {bar.getRight() + 8.0f, 0, 100, g_topBar}, 12.0f, rgb(full ? g_full : g_text));
	}

	void SamplesView::paintSlot(juce::Graphics& _g, const int _slot) const
	{
		const auto r = rect(slotRect(_slot));
		const auto* p = pending(_slot);
		const auto& in = slot(_slot);
		const auto selected = _slot == m_selected;
		const auto drop = _slot == m_dropSlot;
		const auto hot = drop || m_hover == Hit{Kind::Slot, _slot};
		const auto used = p || in.words;
		_g.setColour(rgb(p ? g_waiting : hot ? g_menuHover : used ? g_menu : g_well));
		_g.fillRoundedRectangle(r, 3.5f);
		if(selected || drop)
		{
			_g.setColour(rgb(p || drop ? g_accent : g_grey));
			_g.drawRoundedRectangle(r.reduced(0.6f), 3.5f, 1.2f);
		}
		text(_g, number(_slot), r.withTrimmedLeft(9.0f).withWidth(22.0f), 11.0f, rgb(p ? g_accent : used ? g_label : g_faint));
		if(!used)
		{
			if(m_hasBank)
				text(_g, "Empty", r.withTrimmedLeft(33.0f), 11.0f, rgb(g_off));
			return;
		}
		const auto seconds = p ? p->file.seconds() : in.rate > 0 ? in.words / in.rate : 0.0;
		const auto name = p ? p->name : in.name.empty() ? machineName(_slot) : in.name;
		text(_g, name, r.withTrimmedLeft(33.0f), 12.0f, rgb(p || !in.name.empty() ? g_bright : g_label),
			juce::Justification::centredLeft, p != nullptr);
		text(_g, decimals(seconds, 2) + " s", r.withTrimmedRight(9.0f), 11.0f, rgb(p ? g_accent : g_caption),
			juce::Justification::centredRight);
	}

	void SamplesView::paintWave(juce::Graphics& _g, const std::vector<float>& _peaks, const uint32_t _colour) const
	{
		const auto wave = rect(waveRect());
		_g.setColour(rgb(g_edge));
		_g.fillRoundedRectangle(wave, 3.5f);
		_g.setColour(rgb(_colour));
		const auto pitch = (wave.getWidth() - 12.0f) / static_cast<float>(g_peaks);
		for(size_t i = 0; i < _peaks.size(); ++i)
		{
			const auto h = std::max(1.0f, _peaks[i] * (wave.getHeight() - 12.0f));
			_g.fillRect(wave.getX() + 6.0f + pitch * static_cast<float>(i), wave.getCentreY() - h / 2, pitch * 0.62f, h);
		}
	}

	void SamplesView::paintSide(juce::Graphics& _g) const
	{
		const auto x = sideX();
		_g.setColour(rgb(g_column));
		_g.fillRect(x, g_topBar, m_model.width() - x, m_model.height() - g_topBar);
		_g.setColour(rgb(g_edge));
		_g.fillRect(x, g_topBar, 1.0f, m_model.height() - g_topBar);
		if(!m_hasBank || m_selected < 0)
		{
			text(_g, "The machine is starting\xe2\x80\xa6", {x + 16.0f, 56, 298, 22}, 13.0f, rgb(g_label));
			return;
		}

		const auto button = [&](const Rect& _r, const Kind _kind, const std::string& _label, const bool _enabled,
			const bool _accent = false)
		{
			const auto hot = _enabled && m_hover.kind == _kind;
			_g.setColour(rgb(_accent && _enabled ? g_accent : hot ? g_tabOn : g_button, _accent && hot ? 0.88f : 1.0f));
			_g.fillRoundedRectangle(rect(_r), 3.5f);
			text(_g, _label, rect(_r), 12.5f, rgb(!_enabled ? g_faint : _accent ? g_onText : hot ? g_bright : g_text),
				juce::Justification::centred, _accent);
		};
		const auto row = [&](const char* _label, const Rect& _r)
		{
			text(_g, _label, {x + 16.0f, _r.y, 64, _r.h}, 12.0f, rgb(g_label));
		};

		const auto* p = pending(m_selected);
		const auto& in = slot(m_selected);
		text(_g, p ? "New sample for " + machineName(m_selected)
			: machineName(m_selected) + (in.words ? in.name.empty() ? "" : "  " + in.name : "  Empty"),
			{x + 16.0f, 56, 236, 22}, 15.0f, rgb(g_bright), juce::Justification::centredLeft, true);

		if(p)
		{
			if(!isSending())
				button(removeButton(), Kind::Remove, "Remove", true);
			paintWave(_g, p->peaks, g_accent);
			text(_g, p->file.fileName, {x + 16.0f, 185, 298, 18}, 12.0f, rgb(g_text));
			text(_g, p->file.format, {x + 16.0f, 202, 298, 18}, 11.0f, rgb(g_label));

			row("Slot", slotBox());
			const auto box = rect(slotBox());
			_g.setColour(rgb(g_timeline));
			_g.fillRoundedRectangle(box, 3.0f);
			_g.setColour(rgb(m_hover.kind == Kind::SlotMenu ? g_grey : g_toggleOn));
			_g.drawRoundedRectangle(box.reduced(0.5f), 3.0f, 1.0f);
			text(_g, machineName(m_selected) + (in.words ? ", replaces " + (in.name.empty() ? std::string("its sample") : in.name)
				: ""), box.reduced(11.0f, 0.0f), 13.0f, rgb(g_bright));
			juce::Path arrow;
			const auto ax = box.getRight() - 16.0f;
			const auto ay = box.getCentreY();
			arrow.addTriangle(ax - 4.0f, ay - 2.5f, ax + 4.0f, ay - 2.5f, ax, ay + 3.0f);
			_g.setColour(rgb(g_label));
			_g.fillPath(arrow);

			row("Name", nameBox());
			if(isSending())	// the field is away
				text(_g, p->name, rect(nameBox()).reduced(11.0f, 0.0f), 13.0f, rgb(g_text));
			const Rect length{x + 82.0f, 300.0f, 232.0f, 24.0f};
			row("Length", length);
			text(_g, decimals(p->file.seconds(), 2) + " s, uses " + size(p->words()), rect(length), 12.0f, rgb(g_text));

			button(listenButton(), Kind::Listen, m_listening ? "Stop" : "Listen", !isSending());
		}
		else if(in.words && in.rate > 0)
		{
			paintWave(_g, m_stored.peaks, g_label);
			if(m_stored.samples.empty())
				text(_g, "No preview of this sample", rect(waveRect()), 12.0f, rgb(g_label), juce::Justification::centred);
			text(_g, decimals(in.words / in.rate, 2) + " s, uses " + size(in.words) + ", "
				+ decimals(in.rate / 1000.0, 1) + " kHz", {x + 16.0f, 185.0f, 298, 18}, 12.0f, rgb(g_label));
			button(listenButton(), Kind::Listen, m_listening ? "Stop" : "Listen", canListen());
		}

		if(!m_pending.empty() || isSending())
		{
			const auto send = rect(sendButton());
			if(isSending())
			{
				_g.setColour(rgb(g_button));
				_g.fillRoundedRectangle(send, 3.5f);
				juce::Graphics::ScopedSaveState state(_g);
				juce::Path clip;
				clip.addRoundedRectangle(send, 3.5f);
				_g.reduceClipRegion(clip);
				_g.setColour(rgb(g_accent, 0.55f));
				_g.fillRect(send.withWidth(send.getWidth() * m_progress));
				const auto busy = !m_storing.empty() ? std::string("Storing\xe2\x80\xa6")
					: "Sending " + std::to_string(static_cast<int>(m_progress * 100.0f)) + "%";
				text(_g, m_hover.kind == Kind::Send && m_transferring ? "Cancel" : busy, send, 12.5f, rgb(g_bright),
					juce::Justification::centred, true);
			}
			else
				button(sendButton(), Kind::Send, m_pending.size() == 1 ? std::string("Send to machine")
					: "Send " + std::to_string(m_pending.size()) + " to machine", canSend(), true);
		}

		// One line of news, or what to know before sending.
		const auto full = !m_pending.empty() && wordsAfterSending() > capacity();
		const auto note = full ? "Not enough memory: " + size(wordsAfterSending() - capacity()) + " too much."
			: !m_status.empty() ? m_status : !m_pending.empty() && !isSending() ? "Sending stops the sequencer." : "";
		_g.setColour(rgb(full || (m_problem && !m_status.empty()) ? g_full : g_label));
		_g.setFont(juce::Font(12.0f));
		_g.drawFittedText(utf8(note), juce::Rectangle<float>(x + 16.0f, 372.0f, 298.0f, 50.0f).toNearestInt(),
			juce::Justification::topLeft, 3, 1.0f);

		if(isSending())
			return;
		const auto files = rect(filesBox());
		const auto hot = m_hover.kind == Kind::Files || (m_dropping && m_dropSlot < 0);
		juce::Path outline;
		outline.addRoundedRectangle(files.reduced(1.0f), 4.0f);
		if(hot)
		{
			_g.setColour(rgb(g_menuHover));
			_g.fillPath(outline);
		}
		const float dashes[] = {5.0f, 4.0f};
		juce::Path dashed;
		juce::PathStrokeType(1.2f).createDashedStroke(dashed, outline, dashes, 2);
		_g.setColour(rgb(hot ? g_accent : g_faint));
		_g.fillPath(dashed);
		const auto middle = files.getCentreY();
		text(_g, "Drop WAV, AIFF or FLAC files here", {files.getX(), middle - 19.0f, files.getWidth(), 18.0f}, 12.5f,
			rgb(hot ? g_bright : g_text), juce::Justification::centred);
		text(_g, "or click to choose them", {files.getX(), middle + 1.0f, files.getWidth(), 16.0f}, 11.5f, rgb(g_label),
			juce::Justification::centred);
	}

	// The pointer

	bool SamplesView::pointer(const Rml::Event& _event, float& _x, float& _y) const
	{
		const auto mouse = juceRmlUi::helper::getMousePos(_event);
		const auto offset = m_canvas->GetAbsoluteOffset(Rml::BoxArea::Content);
		const auto area = m_canvas->GetBox().GetSize(Rml::BoxArea::Content);
		if(area.x <= 0 || area.y <= 0)
			return false;
		_x = (mouse.x - offset.x) / area.x * m_model.width();
		_y = (mouse.y - offset.y) / area.y * m_model.height();
		return true;
	}

	void SamplesView::setHover(const Hit& _hit)
	{
		if(_hit == m_hover)
			return;
		m_hover = _hit;
		repaint();
	}

	void SamplesView::onMouseDown(Rml::Event& _event)
	{
		float x, y;
		if(juceRmlUi::helper::getMouseButton(_event) != juceRmlUi::MouseButton::Left
			|| juceRmlUi::helper::isContextMenu(_event) || !pointer(_event, x, y))
			return;
		if(m_name)
			m_name->Blur();
		const auto hit = hitTest(x, y);
		switch(hit.kind)
		{
		case Kind::None:
			return;
		case Kind::Tab:
			m_host.openView(static_cast<SequencerModel::ViewTab>(hit.index));
			return;
		case Kind::Slot:
			if(m_listening)
				m_host.stopListening();
			select(hit.index);
			return;
		case Kind::SlotMenu:
			if(!isSending())
				openSlotMenu();
			return;
		case Kind::Listen:
			if(m_listening)
				m_host.stopListening();
			else if(const auto* p = canListen() ? pending(m_selected) : nullptr)
				m_host.listen(p->file.samples, p->file.rate);
			else if(canListen())
				m_host.listen(m_stored.samples, slot(m_selected).rate);
			return;
		case Kind::Send:
			if(!isSending())
				send();
			else if(m_transferring)
				m_host.cancel();
			return;
		case Kind::Remove:
			if(isSending())
				return;
			if(m_listening)
				m_host.stopListening();
			m_pending.erase(m_selected);
			setStatus({});
			showName();
			return;
		case Kind::Files:
			if(!isSending())
				m_host.chooseFiles();
			return;
		}
	}

	bool SamplesView::canDrop(const Rml::Event& _event, const juceRmlUi::DragSource* _source)
	{
		m_dropping = m_hasBank && !isSending() && DragTarget::canDrop(_event, _source);
		return m_dropping;
	}

	bool SamplesView::canDropFiles(const Rml::Event&, const std::vector<std::string>& _files)
	{
		return std::any_of(_files.begin(), _files.end(), isSampleFile);
	}

	void SamplesView::dropFiles(const Rml::Event& _event, const juceRmlUi::FileDragData*,
		const std::vector<std::string>& _files)
	{
		float x, y;
		const auto hit = pointer(_event, x, y) ? hitTest(x, y) : Hit{};
		m_dropping = false;
		m_dropSlot = -1;
		std::vector<std::string> files;
		std::copy_if(_files.begin(), _files.end(), std::back_inserter(files), isSampleFile);
		addFiles(files, hit.kind == Kind::Slot ? hit.index : -1);
	}
}
