// mdJucePlugin::SequencerModel: the pattern board's selection across tracks, its layout, the menu that chooses the lane's
// parameter, hit testing, values and the edits it plans, and the patterns it shows, for both machines.
#include "mdSequencerModel.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
	using mdJucePlugin::SequencerModel;
	using HitKind = SequencerModel::HitKind;
	using Trig = SequencerModel::Trig;

	constexpr float g_width = 1100.0f;
	constexpr float g_height = 570.0f;

	void require(const bool _condition, const std::string& _message)
	{
		if(!_condition)
			throw std::runtime_error(_message);
	}

	md::RamPatternView makeView(const int _pattern, const uint8_t _length)
	{
		md::RamPatternView view;
		view.pattern = _pattern;
		view.length = _length;
		for(auto& notes : view.notes)
			notes.fill(0xff);
		for(auto& params : view.kit.params)
			params.fill(64);
		return view;
	}

	void addRow(md::RamPatternView& _view, const uint8_t _track, const uint8_t _param)
	{
		auto& row = _view.rows[static_cast<size_t>(_view.rowCount++)];
		row.track = _track;
		row.param = _param;
		row.values.fill(0xff);
	}

	SequencerModel::Hit centreHit(const SequencerModel& _m, const SequencerModel::Rect& _r)
	{
		return _m.hitTest(_r.x + _r.w / 2, _r.y + _r.h / 2);
	}

	void requireCells(const SequencerModel& _m, const std::string& _when)
	{
		for(int t = 0; t < _m.tracks(); ++t)
		{
			for(int s = _m.firstStep(); s < _m.endStep(); ++s)
			{
				const auto hit = centreHit(_m, _m.cell(t, s));
				require(hit.kind == HitKind::Cell && hit.track == t && hit.step == s,
					"cell hit " + std::to_string(t) + "/" + std::to_string(s) + " " + _when);
			}
		}
	}

	std::vector<Trig> trigs(std::initializer_list<Trig> _t) { return _t; }

	// Tracks 1 to 5: TRX-BD with locks on volume; three toms (TRX-XC, TRX-XT twice) with pitch locks; a hat.
	md::RamPatternView busyView()
	{
		auto view = makeView(18, 32);	// B03
		view.trigs[0] = 1ull << 0 | 1ull << 4 | 1ull << 8 | 1ull << 16;
		view.trigs[1] = 1ull << 3 | 1ull << 11;
		view.trigs[2] = 1ull << 6 | 1ull << 14;
		view.trigs[3] = 1ull << 0 | 1ull << 8;
		view.trigs[4] = 1ull << 4;
		view.kit.machines[0] = 16;	// TRX-BD
		view.kit.machines[1] = 27;	// TRX-XC
		view.kit.machines[2] = 18;	// TRX-XT
		view.kit.machines[3] = 18;	// TRX-XT
		view.kit.machines[4] = 22;	// TRX-CH: five knobs
		view.kit.machines[5] = 250;	// not a machine the table knows
		view.kit.params[0][17] = 100;
		addRow(view, 0, 17);
		view.rows[0].values[16] = 0;
		view.rows[0].values[8] = 30;
		addRow(view, 1, 0);
		view.rows[1].values[3] = 90;
		addRow(view, 4, 2);
		view.rows[2].values[4] = 90;
		return view;
	}

	void testNamesAndContent()
	{
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		require(!m.hasView() && m.steps() == 16, "no view: 16 steps");
		require(m.hitTest(200, 200).kind == HitKind::None, "no view: nothing to hit in the timeline");

		m.setView(busyView());
		require(SequencerModel::patternName(m.view().pattern) == "B03", "pattern name");
		require(m.steps() == 32, "steps follow the length");
		require(m.trig(0, 16) && !m.trig(0, 15) && m.locked(0, 16) && !m.locked(0, 0), "trigs and locks");
		require(m.trackName(0) == "TRX-BD" && m.trackName(1) == "TRX-XC" && m.trackName(5) == "Track 6", "track names");
		require(m.trackColour(0) == 0xe39a4c, "TRX colour");
		require(m.base(0, 17) == 100 && m.value(0, 16, 17) == 0 && m.value(0, 0, 17) == 100, "values");
		require(m.label(0, 17) == "Volume" && m.label(0, 0) == "Pitch" && m.label(4, 2) == "Highpass", "labels");
		require(m.label(4, 5).empty() && m.label(5, 0) == "Synth A", "a machine's unused knobs have no name");
		require(m.slots(4, 0).size() == 5 && m.slots(0, 1).size() == 8, "slots");
		require(m.lockedParams(0) == std::vector<uint8_t>{17} && m.hasLocks(1, 0) && !m.hasLocks(1, 1), "locked params");
		require(m.valueText(18, 64) == "0" && m.valueText(18, 0) == "\xe2\x88\x92" "64", "pan is bipolar");
		require(m.rangeText(17, 30, 100) == "30\xe2\x80\x93" "100", "range text");
		require(SequencerModel::paramName(md::MachineModel::Machinedrum, 17) == "Volume", "MD param 17 is volume");
	}

	void testSelection()
	{
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		auto view = busyView();
		m.setView(view);
		require(m.linked().empty() && m.picked().empty(), "nothing selected to begin with");

		// Names.
		m.clickName(2, false);
		require(m.track() == 2 && m.linked().empty(), "a click makes a track the current one");
		m.clickName(1, false);
		m.clickName(3, true);
		m.clickName(2, true);
		require(m.linked() == std::vector<int>{1, 2, 3}, "cmd-click adds tracks");
		m.clickName(3, true);
		require(m.linked() == std::vector<int>{1, 2}, "cmd-click drops one");
		m.clickName(4, false);
		require(m.linked().empty() && m.track() == 4, "a plain click goes to one track alone");

		// Trigs, on any track; a picked trig selects its track.
		m.clickCell(0, 4, false, false);
		require(m.picked() == trigs({{0, 4}}) && m.pickedTracks().empty() && m.linked() == std::vector<int>{0} && m.track() == 0,
			"click picks a trig, dropping the tracks");
		m.clickCell(0, 4, false, false);
		require(m.picked() == trigs({{0, 4}}), "a second click keeps it");
		m.clickCell(2, 6, true, false);
		require(m.picked() == trigs({{0, 4}, {2, 6}}) && m.linked() == std::vector<int>{0, 2}, "cmd-click adds across tracks");
		m.clickCell(0, 4, true, false);
		require(m.picked() == trigs({{2, 6}}), "cmd-click drops one");
		m.clickCell(0, 0, false, false);
		m.clickCell(3, 8, false, true);
		require(m.picked() == trigs({{0, 0}, {0, 4}, {0, 8}, {1, 3}, {2, 6}, {3, 0}, {3, 8}}),
			"shift-click picks the rectangle from the anchor");
		m.clickCell(1, 20, false, false);
		require(m.picked().empty() && m.linked().empty(), "a click on an empty step clears everything");
		m.clickName(1, false);
		m.clickName(2, true);
		m.clickCell(1, 20, true, false);
		require(m.linked() == std::vector<int>{1, 2}, "cmd-click on an empty step keeps the selection");

		// A band over tracks 1 to 3, steps 3 to 8, picks their trigs in it.
		const auto y0 = m.rowTop(0) + 2, y1 = m.rowTop(2) + 2;
		m.sweep({m.stepX(3) + 2, y0, m.stepX(8) + 2, y1}, {}, false);
		require(m.picked() == trigs({{0, 4}, {0, 8}, {1, 3}, {2, 6}}) && m.band() && m.pickedTracks().empty(), "sweep");
		m.clickName(4, true);
		require(m.track() == 1, "a track added is not the current one");
		m.sweep({m.stepX(16) + 2, y0, m.stepX(16) + 4, y0}, m.picked(), true);
		require(m.picked().size() == 5 && m.isPicked(0, 16) && m.pickedTracks() == std::vector<int>{4},
			"a sweep with cmd keeps the selection and the named tracks");
		m.endSweep();
		require(!m.band(), "band ends");

		// Edits reach every selected track, where the parameter has the same name.
		m.clearSelection();
		require(m.targets(1) == std::vector<int>{1}, "an unselected track edits itself");
		m.clickName(1, false);
		m.clickName(2, true);
		m.clickName(4, true);
		require(m.targets(1) == std::vector<int>{1, 2, 4} && m.targets(0) == std::vector<int>{0}, "targets");
		require(m.linkRows(1, 0) == std::vector<int>{1, 2}, "pitch: the toms, not the hat's gap");
		require(m.linkRows(1, 17) == std::vector<int>{1, 2, 4}, "volume: all three");

		// A trig taken away on the machine leaves the selection; another pattern clears the trigs, not the tracks.
		m.clickCell(0, 4, false, false);
		m.clickCell(0, 8, true, false);
		view.trigs[0] &= ~(1ull << 8);
		m.setView(view);
		require(m.picked() == trigs({{0, 4}}), "removed trig leaves the selection");
		m.clickName(3, true);
		view.pattern = 19;
		m.setView(view);
		require(m.picked().empty() && m.pickedTracks() == std::vector<int>{3}, "another pattern clears the trigs");
	}

	bool overlap(const SequencerModel::Rect& _a, const SequencerModel::Rect& _b)
	{
		return _a.x < _b.right() && _b.x < _a.right() && _a.y < _b.bottom() && _b.y < _a.bottom();
	}

	// Every part in its place, apart from the rest and inside the board, and hit where it is drawn.
	void testLayout(const md::MachineModel _model)
	{
		SequencerModel m(_model, g_width, g_height);
		auto view = busyView();
		view.length = 64;
		if(m.hasNotes())
		{
			view.kit.machines.fill(4);
			for(int t = 0; t < 6; ++t)
				for(int s = 0; s < 64; ++s)
					if(view.trigs[static_cast<size_t>(t)] >> s & 1)
						view.notes[static_cast<size_t>(t)][static_cast<size_t>(s)] = 60;
		}
		m.setView(view);
		m.setMachinePattern(18);

		std::vector<std::pair<std::string, SequencerModel::Rect>> parts;
		const auto add = [&](const std::string& _name, const SequencerModel::Rect& _r)
		{
			require(_r.empty() || (_r.x >= 0 && _r.y >= 0 && _r.right() <= g_width && _r.bottom() <= g_height),
				_name + " leaves the board");
			if(!_r.empty())
				parts.emplace_back(_name, _r);
		};
		const auto addHit = [&](const std::string& _name, const SequencerModel::Rect& _r, const HitKind _kind)
		{
			add(_name, _r);
			require(!_r.empty() && centreHit(m, _r).kind == _kind, _name + " is not hit where it is drawn");
		};
		addHit("play", m.playButton(), HitKind::PlayButton);
		addHit("tempo", m.tempoBox(), HitKind::Tempo);
		addHit("length", m.lengthBox(), HitKind::Length);
		addHit("speed", m.speedBox(), HitKind::Speed);
		addHit("swing", m.swingBox(), HitKind::Swing);
		if(!m.hasNotes())
			addHit("accent", m.accentBox(), HitKind::Accent);
		addHit("panel tab", m.viewTab(SequencerModel::ViewTab::Panel), HitKind::PanelButton);
		add("pattern tab", m.viewTab(SequencerModel::ViewTab::Pattern));
		addHit("mixer tab", m.viewTab(SequencerModel::ViewTab::Mixer), HitKind::MixerButton);
		if(!m.hasNotes())
			addHit("samples tab", m.viewTab(SequencerModel::ViewTab::Samples), HitKind::SamplesButton);
		addHit("undo", m.undoButton(), HitKind::UndoButton);
		addHit("redo", m.redoButton(), HitKind::RedoButton);
		add("midi", m.midiButton());
		for(int b = 0; b < 8; ++b)
			addHit("bank", m.bankRect(b), HitKind::Bank);
		for(int k = 0; k < SequencerModel::g_patternColumns; ++k)
			addHit("pattern", m.patternCell(16 + k), HitKind::PatternCell);
		addHit("first steps", m.stepPageRect(0), HitKind::StepPage);
		addHit("last steps", m.stepPageRect(1), HitKind::StepPage);
		addHit("follow", m.followButton(), HitKind::Follow);
		for(int t = 0; t < m.tracks(); ++t)
		{
			addHit("machine arrow", m.machineArrow(t), HitKind::Machine);
			addHit("mute", m.muteRect(t), HitKind::Mute);
			addHit("solo", m.soloRect(t), HitKind::Solo);
			add("meter", m.meterRect(t));
			require(m.hitTest(20, m.rowTop(t) + 5) == SequencerModel::Hit{HitKind::Name, t}, "a track's name");
			for(int s = m.firstStep(); s < m.endStep(); ++s)
				add("cell", m.cell(t, s));
		}
		requireCells(m, "on the first page");
		for(const auto& c : m.chips())
			addHit("chip", c.rect, HitKind::Chip);
		addHit("lane menu", m.laneMenuButton(), HitKind::LaneMenu);
		addHit("scope", m.scopeButton(), HitKind::Scope);
		addHit("copy", m.copyButton(), HitKind::Copy);
		addHit("paste", m.pasteButton(), HitKind::Paste);
		addHit("clear", m.clearButton(), HitKind::Clear);
		addHit("earlier", m.earlierButton(), HitKind::Earlier);
		addHit("later", m.laterButton(), HitKind::Later);
		for(int r = 0; r < m.markRows(); ++r)
		{
			if(!m.hasNotes())
				addHit("mark switch", m.markAllRect(r), HitKind::MarkAll);
			for(int s = 0; s < 32; ++s)
				addHit("mark", m.markCell(r, s), HitKind::Mark);
		}
		if(m.hasNotes())
			add("notes", {SequencerModel::g_gutter, m.notesTop(), m.stepsWidth(), m.notesHeight()});
		add("lane", {SequencerModel::g_gutter, m.laneTop(), m.stepsWidth(), m.laneHeight()});
		require(m.laneHeight() > 50, "the lane is too low");
		addHit("machine title", m.machineTitle(), HitKind::Machine);
		addHit("kit switch", m.kitSwitch(), HitKind::KitSwitch);
		add("trigs switch", m.trigsSwitch());
		const auto common = parts.size();
		size_t sliders = 0;
		for(int p = 0; p < m.groupPages(); ++p)
		{
			parts.resize(common);
			m.showGroupPage(p);
			if(m.groupPages() > 1)
				for(int k = 0; k < m.groupPages(); ++k)
					addHit("group page", m.groupPageRect(k), HitKind::GroupPage);
			addHit("level", m.sliderRect(m.levelParam()), HitKind::Slider);
			for(const auto g : m.shownGroups())
			{
				add("group title", m.groupTitle(g));
				for(const auto param : m.slots(m.track(), g))
				{
					const auto r = m.sliderRect(param);
					addHit("slider " + std::to_string(param), r, HitKind::Slider);
					require(centreHit(m, r).param == param && centreHit(m, r).track == m.track(), "a slider's parameter");
					++sliders;
				}
			}
			for(size_t i = 0; i < parts.size(); ++i)
				for(size_t j = i + 1; j < parts.size(); ++j)
					require(!overlap(parts[i].second, parts[j].second),
						parts[i].first + " and " + parts[j].first + " overlap");
		}
		size_t all = 0;
		for(size_t g = 0; g < m.groups().size(); ++g)
			all += m.slots(m.track(), static_cast<int>(g)).size();
		require(sliders == all, "a parameter of the track has no slider");
	}

	void testStepPages()
	{
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		auto view = busyView();
		m.setView(view);
		require(m.stepPages() == 1 && m.endStep() == 32, "32 steps on one page");
		m.showStepPage(1);
		require(m.stepPage() == 0, "no second page to show");
		view.length = 48;
		view.trigs[0] |= 1ull << 40;
		m.setView(view);
		require(m.stepPages() == 2 && m.firstStep() == 0 && m.endStep() == 32 && !m.visible(40), "a second page");
		m.showStepPage(1);
		require(m.firstStep() == 32 && m.endStep() == 48 && m.visible(40) && m.stepX(32) == SequencerModel::g_gutter
			&& centreHit(m, m.cell(0, 40)).step == 40, "the second page's steps");
		requireCells(m, "on the second page");
		require(m.stepAt(0) == 32 && m.stepAt(g_width) == 47, "a drag stays on the steps that show");

		// While the board follows, the page with the step that plays shows; a page chosen while it plays stays.
		m.setMachinePattern(18);
		require(m.followsMachine(), "following, stopped");
		m.setStep(3, true);
		require(m.stepPage() == 0, "the page that plays");
		m.showStepPage(1);
		m.setStep(4, true);
		require(!m.followsMachine() && m.stepPage() == 1, "the page chosen stays");
		m.toggleFollow();
		require(m.followsMachine() && m.stepPage() == 0, "following goes to the step that plays");
		m.setStep(33, true);
		require(m.stepPage() == 1, "and on with it");
		m.toggleFollow();
		m.setStep(2, true);
		require(!m.followsMachine() && m.stepPage() == 1, "not following");
		view.length = 16;
		m.setView(view);
		require(m.stepPage() == 0 && m.endStep() == 16, "a shorter pattern has no second page");
	}

	void testLane()
	{
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		m.setView(busyView());

		// Each track keeps its lane's parameter: its first locked one, until another is chosen.
		require(m.track() == 0 && m.param() == 17, "the lane starts on what the track locks");
		auto chips = m.chips();
		require(chips.size() == 1 && chips[0].param == 17 && chips[0].text.find("Volume") == 0, "the locked parameter");
		m.setTrack(1);
		require(m.param() == 0, "another track, its own parameter");
		m.setParam(18);
		require(m.param() == 18 && m.chips().size() == 2 && m.chips()[1].param == 18, "one without locks has a chip too");
		m.setTrack(0);
		require(m.param() == 17, "the first track kept its own");
		m.setTrack(1);
		require(m.param() == 18, "and so did the second");
		m.setTrack(0);

		const auto y = m.laneTop() + m.laneHeight() / 2;
		require(m.hitTest(m.stepX(8) + 2, y) == SequencerModel::Hit{HitKind::Lane, 0, 8, 17}, "lane hit");
		require(m.hitTest(m.stepX(9) + 2, y).kind == HitKind::None, "no trig, no bar");
		for(const auto v : {0, 64, 127})
			require(m.laneValueAt(m.laneValueY(v)) == v, "lane value round trip " + std::to_string(v));
		require(m.laneValueY(127) > m.laneTop() && m.laneValueY(0) < g_height && m.laneValueAt(0) == 127
			&& m.laneValueAt(g_height) == 0, "the lane's ends");
		require(m.hitTest(m.markCell(1, 5).x + 2, m.markCell(1, 5).y + 2) == SequencerModel::Hit{
			HitKind::Mark, 0, 5, static_cast<int>(md::RamFlag::Slide)}, "a mark's step");

		// The menu has every parameter of the track's machine, and its rows are hit where they are.
		m.setTrack(2);
		m.openMenu();
		require(m.menuOpen() && m.menuTitle().find("TRX-XT") != std::string::npos, "menu for the current track");
		const auto r = m.menuRect();
		require(r.x >= 0 && r.y >= 0 && r.right() <= g_width && r.bottom() <= g_height, "the menu fits");
		const auto columns = m.menuColumns();
		require(columns.size() == 3 && columns[0].items.size() == 7 && columns[1].items.size() == 8, "menu columns");
		const auto hit = centreHit(m, columns[0].items[1].row);
		require(hit.kind == HitKind::MenuToggle && hit.param == 1, "row hit");
		require(centreHit(m, columns[0].heading.row).kind == HitKind::MenuInside, "a heading only names its column");
		require(m.hitTest(r.x + 3, r.y + 3).kind == HitKind::MenuInside && m.hitTest(2, 2).kind == HitKind::MenuOutside,
			"inside and outside the menu");
		m.closeMenu();

		// The current track and the lanes' parameters survive a save and a load; what cannot be read is skipped, and
		// so is what 1.0.4 and earlier wrote.
		m.setParam(1);
		const auto saved = m.saveTracks();
		SequencerModel n(md::MachineModel::Machinedrum, g_width, g_height);
		n.setView(busyView());
		const auto revision = n.tracksRevision();
		n.loadTracks(saved);
		require(n.tracksRevision() != revision && n.track() == 2 && n.param() == 1 && n.saveTracks() == saved, "restored");
		n.setTrack(1);
		require(n.param() == 18, "the other track's parameter too");
		n.loadTracks("3 1 0,99,x,17 2,9\n4 1 18\nt 99\np 99 1\np 2 99\nt\np x y\nnonsense\n");
		require(n.track() == 0 && n.param() == 17, "a load skips what it cannot read");
		n.setTrack(2);
		require(n.param() >= 0 && n.param() < 24, "a parameter there is");
	}

	void testEdits()
	{
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		auto view = busyView();
		view.kit.params[1][0] = 50;
		view.kit.params[2][0] = 60;
		view.kit.params[4][17] = 90;
		m.setView(view);

		// Nothing selected: a slider is its track's kit value.
		const auto st = m.sliderState(0, 17);
		require(!st.selected && st.lo == 100 && st.hi == 100, "kit slider state");
		auto plan = m.sliderPlan(0, 17);
		require(plan.size() == 1 && plan[0].track == 0 && plan[0].kit == 100 && plan[0].steps.empty(), "kit plan");

		// Trigs picked on two toms, the third tom picked by name: locks on two, the kit value on the third. The hat
		// has no pitch.
		m.clickCell(1, 3, false, false);
		m.clickCell(2, 6, true, false);
		m.clickName(3, true);
		m.clickName(4, true);
		plan = m.sliderPlan(1, 0);
		require(plan.size() == 3, "pitch reaches the three toms");
		require(plan[0].track == 1 && plan[0].steps == std::vector<int>{3} && plan[0].start == std::vector<int>{90}
			&& plan[0].kit < 0, "a lock where a trig is picked");
		require(plan[1].track == 2 && plan[1].start == std::vector<int>{60}, "the kit's value where it has no lock");
		require(plan[2].track == 3 && plan[2].kit == 64 && plan[2].steps.empty(), "the kit where no trig is picked");
		const auto ks = m.sliderState(1, 0);
		require(ks.selected && ks.locked && ks.lo == 90 && ks.hi == 90, "slider over the picked trig");
		require(m.sliderUnlocks(1, 0) == trigs({{1, 3}}), "only locks are cleared");

		// Lanes: a picked trig moves every picked trig whose parameter has its name; another, itself.
		require(m.lanePairs(1, 3, 0) == trigs({{1, 3}, {2, 6}}), "lane pairs on a picked trig");
		require(m.lanePairs(1, 11, 0) == trigs({{1, 11}}), "a trig that is not picked moves alone");
		const auto lp = m.lanePlan(1, 3, 0);
		require(lp.size() == 2 && lp[1].track == 2 && lp[1].steps == std::vector<int>{6}, "lane plan");

		// The switch leaves the trigs selected and edits the kit; picking trigs again goes back to them.
		m.setEditKit(true);
		require(m.editsKit() && m.picked().size() == 2, "the kit, with the trigs still selected");
		plan = m.sliderPlan(1, 0);
		require(plan.size() == 3 && plan[0].kit == 50 && plan[0].steps.empty() && plan[1].kit == 60, "a kit plan");
		require(!m.sliderState(1, 0).selected && m.sliderState(1, 0).lo == 50 && m.sliderUnlocks(1, 0).empty(),
			"the kit's value on the slider");
		m.clickCell(1, 3, false, false);
		require(!m.editsKit(), "a trig picked: the sliders edit it");
		// The level is a kit value with or without trigs.
		view.kit.levels[1] = 77;
		m.setView(view);
		require(m.base(1, m.levelParam()) == 77 && m.label(1, m.levelParam()) == "Level", "the level");
		plan = m.sliderPlan(1, m.levelParam());
		require(plan.size() == 1 && plan[0].kit == 77 && plan[0].steps.empty(), "the level's plan");

		// Locks go on trigs only, and clamp; unlocks need a lock.
		require(!m.lockEdit(0, 1, 17, 50), "no lock without a trig");
		const auto lock = m.lockEdit(0, 4, 17, 200);
		require(lock && lock->kind == md::RamEdit::Kind::Lock && lock->value == 127 && lock->pattern == 18
			&& lock->param == 17, "lock edit");
		require(!m.unlockEdit(0, 4, 17) && m.unlockEdit(0, 16, 17), "unlock needs a lock");
	}

	void testUndo()
	{
		using Kind = md::RamEdit::Kind;
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		m.setView(busyView());
		require(!m.canUndo() && !m.canRedo() && m.undo().edits.empty(), "nothing to undo");
		require(centreHit(m, m.undoButton()).kind == HitKind::UndoButton
			&& centreHit(m, m.redoButton()).kind == HitKind::RedoButton, "undo and redo buttons");

		// A trig taken away comes back with its lock.
		m.recordEdit(m.trigEdit(0, 16, false));
		m.endChange();
		require(m.canUndo() && !m.canRedo(), "one step");
		const auto back = m.undo();
		require(back.edits.size() == 2 && back.edits[0].kind == Kind::Trig && back.edits[0].on && back.edits[0].step == 16
			&& back.edits[1].kind == Kind::Lock && back.edits[1].param == 17 && back.edits[1].value == 0
			&& back.edits[1].pattern == 18 && back.kits.empty(), "undo puts the trig back, and its lock");
		require(!m.canUndo() && m.canRedo(), "then it can be redone");
		const auto again = m.redo();
		require(again.edits.size() == 1 && again.edits[0].kind == Kind::Trig && !again.edits[0].on,
			"redo takes it away again");
		(void)m.undo();
		require(m.canRedo(), "undone once more");

		// A drag's edits are one step, from the first value to the last; the kit's too. A new step drops the redo.
		m.recordEdit(*m.lockEdit(0, 8, 17, 40));
		m.recordEdit(*m.lockEdit(0, 8, 17, 50));
		m.recordEdit(*m.lockEdit(0, 0, 17, 60));
		m.recordKit(0, 17, 110);
		m.recordKit(0, 17, 120);
		m.endChange();
		require(m.canUndo() && !m.canRedo(), "a new step drops what could be redone");
		const auto drag = m.undo();
		require(drag.edits.size() == 2 && drag.edits[0].kind == Kind::Lock && drag.edits[0].step == 8
			&& drag.edits[0].value == 30 && drag.edits[1].kind == Kind::Unlock && drag.edits[1].step == 0
			&& drag.edits[1].param == 17, "undo puts each lock back as it was before the drag");
		require(drag.kits.size() == 1 && drag.kits[0].track == 0 && drag.kits[0].param == 17 && drag.kits[0].value == 100,
			"and the kit's value");
		const auto redrag = m.redo();
		require(redrag.edits.size() == 2 && redrag.edits[0].value == 50 && redrag.edits[1].kind == Kind::Lock
			&& redrag.edits[1].value == 60 && redrag.kits.size() == 1 && redrag.kits[0].value == 120,
			"redo, as the drag left them");

		// What ends as it began is no step; with another pattern shown, undo waits for this one.
		m.recordEdit(*m.lockEdit(1, 3, 0, 70));
		m.recordEdit(*m.lockEdit(1, 3, 0, 90));
		m.endChange();
		auto other = busyView();
		other.pattern = 19;
		m.setView(other);
		require(!m.canUndo() && m.undo().edits.empty(), "another pattern shown: nothing to undo");
		m.setView(busyView());
		require(m.undo().edits.size() == 2, "the drag is still the last step");

		// On the MM a moved note goes back to its note.
		SequencerModel mm(md::MachineModel::Monomachine, g_width, g_height);
		auto view = makeView(0, 16);
		view.trigs[1] = 1ull << 2;
		view.notes[1][2] = 0x24;
		mm.setView(view);
		mm.recordEdit(mm.noteEdit(1, 2, 0x25));
		mm.recordEdit(mm.noteEdit(1, 2, 0x26));
		mm.endChange();
		const auto note = mm.undo();
		require(note.edits.size() == 1 && note.edits[0].kind == Kind::Trig && note.edits[0].on && note.edits[0].note == 0x24,
			"a note goes back");
		mm.recordEdit(mm.noteEdit(1, 7, 0x30));
		mm.endChange();
		const auto added = mm.undo();
		require(added.edits.size() == 1 && !added.edits[0].on && added.edits[0].step == 7, "a note added goes away");
	}

	void testClipboard()
	{
		using Kind = md::RamEdit::Kind;
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		m.setView(busyView());

		// Two trigs copied, one locked; pasted at an empty cell on another track, with the lock.
		m.clickCell(0, 4, false, false);
		m.clickCell(0, 8, true, false);
		require(m.copySelection() && m.hasClipboard(), "copy");
		m.clickCell(2, 20, false, false);
		require(m.cursor() && m.cursor()->track == 2 && m.cursor()->step == 20 && m.picked().empty(),
			"a click on an empty cell puts the cursor there");
		const auto pasted = m.pasteEdits();
		require(pasted && pasted->size() == 3 && (*pasted)[0].kind == Kind::Trig && (*pasted)[0].on
			&& (*pasted)[0].track == 2 && (*pasted)[0].step == 20 && (*pasted)[1].kind == Kind::Trig && (*pasted)[1].step == 24
			&& (*pasted)[2].kind == Kind::Lock && (*pasted)[2].step == 24 && (*pasted)[2].param == 17
			&& (*pasted)[2].value == 30, "paste: two trigs and the lock");
		require(m.cursor()->step == 28, "the cursor moves on past what was pasted, a whole beat at a time");
		auto view = busyView();
		view.trigs[2] |= 1ull << 20 | 1ull << 24;
		m.setView(view);
		require(m.picked() == std::vector<Trig>{{2, 20}, {2, 24}}, "what was pasted is picked once it lands");

		// Moving: the selection lands two steps on with its lock, the original taken away; kept inside the pattern.
		m.clickCell(0, 8, false, false);
		int tracks = 0, steps = 100;
		m.clampMove(tracks, steps);
		require(tracks == 0 && steps == 23, "a move stays inside the pattern");
		const auto moved = m.moveEdits(0, 2, false);
		require(moved && moved->size() == 3 && (*moved)[0].kind == Kind::Trig && !(*moved)[0].on && (*moved)[0].step == 8
			&& (*moved)[1].kind == Kind::Trig && (*moved)[1].on && (*moved)[1].step == 10
			&& (*moved)[2].kind == Kind::Lock && (*moved)[2].step == 10 && (*moved)[2].value == 30, "move");
		require(m.picked().empty() && m.cursor()->step == 10, "the cursor follows the move");
		// With alt, a copy: the original stays.
		m.clickCell(0, 4, false, false);
		const auto copied = m.moveEdits(1, 0, true);
		require(copied && copied->size() == 1 && (*copied)[0].track == 1 && (*copied)[0].step == 4 && (*copied)[0].on,
			"alt copies");
		// A trig moved onto another takes its place, locks and all.
		m.clickCell(0, 0, false, false);
		const auto over = m.moveEdits(0, 16, false);
		require(over && over->size() == 2 && !(*over)[0].on && (*over)[0].step == 0 && (*over)[1].kind == Kind::Unlock
			&& (*over)[1].step == 16 && (*over)[1].param == 17, "a move replaces what it lands on");

		// Delete takes the selection away.
		m.clickCell(0, 4, false, false);
		m.clickCell(0, 8, true, false);
		const auto gone = m.clearEdits();
		require(gone.size() == 2 && !gone[0].on && !gone[1].on && m.picked().empty(), "delete");

		// With every lock row used, a paste that needs a new one is refused whole.
		auto full = busyView();
		for(uint8_t t = 6; t < 16 && full.rowCount < 64; ++t)
			for(uint8_t p = 0; p < 8 && full.rowCount < 64; ++p)
				addRow(full, t, p);
		m.setView(full);
		m.clickCell(0, 8, false, false);
		m.copySelection();
		m.clickCell(2, 20, false, false);
		require(!m.pasteEdits() && m.cursor()->step == 20, "no lock row left: the paste is refused");
		m.clickCell(0, 0, false, false);
		require(m.moveEdits(0, 1, false).has_value(), "a move needing no new row goes ahead");
	}

	// With no trigs selected the buttons work on the current track, or on the whole pattern.
	void testScope()
	{
		using Kind = md::RamEdit::Kind;
		using Scope = SequencerModel::Scope;
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		const auto view = busyView();
		m.setView(view);
		// What the machine would have after the edits.
		const auto applied = [](md::RamPatternView _view, const std::vector<md::RamEdit>& _edits)
		{
			for(const auto& e : _edits)
			{
				auto& mask = _view.trigs[e.track];
				if(e.kind == Kind::Trig)
				{
					mask = e.on ? mask | 1ull << e.step : mask & ~(1ull << e.step);
					if(!e.on)
						for(int r = 0; r < _view.rowCount; ++r)
							if(_view.rows[static_cast<size_t>(r)].track == e.track)
								_view.rows[static_cast<size_t>(r)].values[e.step] = 0xff;
				}
				else if(e.kind == Kind::Lock)
				{
					int row = -1;
					for(int r = 0; r < _view.rowCount && row < 0; ++r)
						if(_view.rows[static_cast<size_t>(r)].track == e.track && _view.rows[static_cast<size_t>(r)].param == e.param)
							row = r;
					if(row < 0)
					{
						row = _view.rowCount;
						addRow(_view, e.track, e.param);
					}
					_view.rows[static_cast<size_t>(row)].values[e.step] = e.value;
				}
			}
			return _view;
		};

		require(m.scope() == Scope::Track && m.scopeName().find("BD") != std::string::npos, "the current track");
		m.toggleScope();
		require(m.scope() == Scope::Pattern, "the pattern");
		m.clickCell(0, 4, false, false);
		require(m.scope() == Scope::Trigs, "the selected trigs");
		m.toggleScope();
		require(m.picked().empty() && m.scope() != Scope::Trigs, "not them any more");
		while(m.scope() != Scope::Track)
			m.toggleScope();

		// A track copied onto another takes the place of what was there.
		m.setTrack(0);
		require(m.copy(), "copy a track");
		m.setTrack(1);
		auto edits = m.pasteEdits();
		require(edits.has_value(), "paste a track");
		auto after = applied(view, *edits);
		require(after.trigs[1] == view.trigs[0] && after.trigs[0] == view.trigs[0] && after.trigs[2] == view.trigs[2],
			"the track's trigs in the other's place");
		SequencerModel check(md::MachineModel::Machinedrum, g_width, g_height);
		check.setView(after);
		require(check.lock(1, 8, 17) == 30 && check.lock(1, 16, 17) == 0, "with their locks");

		// A step later and round; and back.
		m.setTrack(0);
		edits = m.shiftEdits(-1);
		require(edits.has_value(), "shift");
		after = applied(view, *edits);
		require(after.trigs[0] == (1ull << 31 | 1ull << 3 | 1ull << 7 | 1ull << 15) && after.trigs[1] == view.trigs[1],
			"a step earlier, the first one coming round");
		check.setView(after);
		require(check.lock(0, 7, 17) == 30 && check.lock(0, 15, 17) == 0, "the locks go with them");

		// The whole pattern: cleared, and pasted into another.
		m.toggleScope();
		require(m.copy() && m.hasClipboard(), "copy the pattern");
		after = applied(view, m.clearEdits());
		require(std::all_of(after.trigs.begin(), after.trigs.end(), [](const uint64_t _t) { return _t == 0; }), "clear");
		auto empty = makeView(40, 32);
		empty.kit = view.kit;
		empty.trigs[7] = 0xff;
		m.setMachinePattern(18);
		m.showPattern(40);
		m.setView(empty);
		edits = m.pasteEdits();
		require(edits.has_value() && std::all_of(edits->begin(), edits->end(), [](const md::RamEdit& _e)
		{
			return _e.pattern == 40;
		}), "paste into the pattern shown");
		after = applied(empty, *edits);
		require(after.trigs == view.trigs, "the pattern in the other's place");
	}

	void testMarksTravel()
	{
		using Kind = md::RamEdit::Kind;
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		auto view = busyView();
		view.flags[static_cast<size_t>(md::RamFlag::Accent)][0] |= 1ull << 4;
		m.setView(view);
		require(m.mark(0, 4, md::RamFlag::Accent) && !m.mark(0, 8, md::RamFlag::Accent), "the track's own accent");

		// A pasted trig takes its accent along; a moved one leaves none behind.
		m.clickCell(0, 4, false, false);
		m.copySelection();
		m.clickCell(2, 20, false, false);
		const auto pasted = m.pasteEdits();
		const auto has = [](const std::vector<md::RamEdit>& _edits, const int _track, const int _step, const bool _on)
		{
			return std::any_of(_edits.begin(), _edits.end(), [&](const md::RamEdit& _e)
			{
				return _e.kind == Kind::Flag && _e.track == _track && _e.step == _step && _e.on == _on
					&& _e.param == static_cast<uint8_t>(md::RamFlag::Accent);
			});
		};
		require(pasted && has(*pasted, 2, 20, true), "the paste carries the accent");
		m.clickCell(0, 4, false, false);
		const auto moved = m.moveEdits(0, 1, false);
		require(moved && has(*moved, 0, 5, true) && has(*moved, 0, 4, false), "the move carries the accent");

		// Undo of a mark set by hand takes it away again.
		m.recordEdit(m.markEdit(1, 9, md::RamFlag::Accent, true));
		m.endChange();
		const auto undo = m.undo();
		require(has(undo.edits, 1, 9, false), "undo takes the mark away");
	}

	void testTopBarAndMachines()
	{
		using Kind = md::RamEdit::Kind;
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		auto view = busyView();
		view.swing = 58;
		view.accentAmount = 127;
		view.tempo = 120 * 24;
		view.tempoMultiplier = 1;
		m.setView(view);
		require(centreHit(m, m.speedBox()).kind == HitKind::Speed && centreHit(m, m.swingBox()).kind == HitKind::Swing
			&& centreHit(m, m.accentBox()).kind == HitKind::Accent && centreHit(m, m.tempoBox()).kind == HitKind::Tempo,
			"the top bar's boxes");
		require(m.speed() == 1 && std::string(SequencerModel::speedName(m.speed())) == "2x" && m.swing() == 58
			&& m.accent() == 15 && m.tempo() == 2880, "the pattern's values");
		const auto speed = m.speedEdit(5);
		require(speed.kind == Kind::TempoMultiplier && speed.value == 3, "speed kept to the MD's four");
		require(m.swingEdit(90).value == 80 && m.swingEdit(10).value == 50 && m.swingEdit(66).kind == Kind::Swing,
			"swing kept to 50-80");
		require(m.accentEdit(15).value == 127 && m.accentEdit(8).value == md::RamBridge::mdAccentValue(8)
			&& m.accentEdit(8).kind == Kind::AccentAmount, "accent as the panel sets it");

		// The machines: from the arrow after a track's name, every family, the track's own among them.
		const auto arrow = m.machineArrow(2);
		require(centreHit(m, arrow).kind == HitKind::Machine && centreHit(m, arrow).track == 2, "the machine arrow");
		m.openMachines(2);
		require(m.machinesTrack() == 2, "the machines open");
		const auto cells = m.machineCells();
		const auto own = std::find_if(cells.begin(), cells.end(), [&](const SequencerModel::MachineCell& _c)
		{
			return _c.id == m.machineId(2);
		});
		require(cells.size() > 100 && own != cells.end() && own->family + '-' + own->name == m.trackName(2),
			"every machine, the track's own by its name");
		int roms = 0;
		for(const auto& cell : cells)
		{
			if(cell.family != "ROM")
				continue;
			++roms;
			require(std::stoi(cell.name) == roms && cell.label == std::to_string(roms), "ROM machine " + cell.name
				+ " shows as " + cell.label);
		}
		require(roms == 48, "the ROM machines are " + std::to_string(roms));
		require(m.machinesRect().right() <= g_width && m.machinesRect().bottom() <= g_height, "the machines fit");
		const auto box = m.machinesRect();
		for(size_t i = 0; i < cells.size(); ++i)
		{
			require(box.contains(cells[i].rect.x, cells[i].rect.y) && box.contains(cells[i].rect.right() - 1,
				cells[i].rect.bottom() - 1) && !cells[i].label.empty(), "each machine in the menu, named");
			for(size_t j = i + 1; j < cells.size(); ++j)
				require(!overlap(cells[i].rect, cells[j].rect) && cells[i].id != cells[j].id, "machines overlap");
		}
		const auto cellOf = [&](const int _id)
		{
			return *std::find_if(cells.begin(), cells.end(), [&](const SequencerModel::MachineCell& _c)
			{
				return _c.id == _id;
			});
		};
		// The drums by instrument: the toms in a row, TRX before E12; a single one takes its slot.
		const auto trxTom = cellOf(18);
		const auto e12Low = cellOf(51);
		const auto efmTom = cellOf(34);
		require(trxTom.label == "Tom" && e12Low.label == "Low" && trxTom.rect.y == e12Low.rect.y
			&& trxTom.rect.x < efmTom.rect.x && efmTom.rect.x < e12Low.rect.x && efmTom.rect.w > 2 * trxTom.rect.w,
			"the toms by family");
		require(cellOf(16).rect.y < trxTom.rect.y && cellOf(83).label == "Follower B", "the rows, the other machines");
		require(std::none_of(cells.begin(), cells.end(), [](const SequencerModel::MachineCell& _c)
		{
			return _c.id == 29 || _c.id == 4 || _c.id == 8 || _c.id == 86;
		}), "no machine 1.63 lacks");
		const auto headings = m.machineHeadings();
		require(std::count_if(headings.begin(), headings.end(), [](const SequencerModel::MachineHeading& _h)
		{
			return _h.column;
		}) == 4 && std::any_of(headings.begin(), headings.end(), [](const SequencerModel::MachineHeading& _h)
		{
			return _h.text == "Percussion";
		}), "the headings");
		const auto hit = centreHit(m, cells[3].rect);
		require(hit.kind == HitKind::MachineCell && hit.param == cells[3].id && hit.track == 2, "a machine's cell");
		require(m.hitTest(2, 2).kind == HitKind::MenuOutside, "outside the machines");
		m.closeMachines();
		require(m.machinesTrack() < 0, "the machines close");

		SequencerModel mm(md::MachineModel::Monomachine, g_width, g_height);
		mm.setView(busyView());
		require(mm.accentBox().w == 0 && mm.speeds() == 2 && mm.speedEdit(3).value == 1, "the MM: no accent, two speeds");
		mm.openMachines(0);
		const auto mmCells = mm.machineCells();
		require(mmCells.size() == 22 && mm.machinesRect().right() <= g_width
			&& std::any_of(mmCells.begin(), mmCells.end(), [](const SequencerModel::MachineCell& _c)
		{
			return _c.id == 32 && _c.label == "Double draw" && _c.family == "DPRO" && _c.name == "DDRW";
		}), "the MM's machines by their names");
	}

	void testMonomachine()
	{
		SequencerModel m(md::MachineModel::Monomachine, g_width, g_height);
		auto view = makeView(0, 16);
		view.trigs[1] = 1ull << 2 | 1ull << 10;
		view.notes[1][2] = 0x24;
		view.notes[1][10] = 0x2b;
		view.kit.machines[0] = 4;	// SWAVE-SAW: no knob D
		m.setView(view);

		require(m.tracks() == 6, "six tracks");
		requireCells(m, "on the MM");
		require(m.trackName(0) == "SWAVE-SAW" && m.trackName(1) == "GND-GND", "MM track names");
		require(m.label(0, 3).empty() && !m.label(0, 4).empty(), "SWAVE-SAW has no knob D");
		require(m.label(0, 13) == "Amp volume" && m.label(0, 39) == "LFO 1 depth" && m.label(0, 56) == "Level"
			&& m.label(0, 57).empty(), "MM names");

		// A new trig takes the note of the track's trig before it, wrapping round the pattern.
		require(m.trigEdit(1, 12, true).note == 0x2b, "note from the trig before");
		require(m.trigEdit(1, 5, true).note == 0x24, "note from the trig before, earlier");
		require(m.trigEdit(1, 0, true).note == 0x2b, "note wraps round the pattern");
		require(m.trigEdit(4, 3, true).note == 0x30, "default note on an empty track");

		// The current track's notes in a piano roll, all of them in it, and at least g_noteSpan rows.
		require(m.note(1, 2) == 0x24 && m.note(1, 3) == -1, "notes");
		require(SequencerModel::noteName(60) == "C3" && SequencerModel::noteName(0x25) == "C#1", "note names as Live's");
		m.setTrack(1);
		require(m.noteLow() <= 0x24 && m.noteHigh() >= 0x2b && m.noteHigh() - m.noteLow() + 1 >= SequencerModel::g_noteSpan
			&& m.semitone() * static_cast<float>(m.noteHigh() - m.noteLow() + 1) <= m.notesHeight() + 0.01f,
			"the notes lane's range");
		require(m.noteAt(m.noteY(0x2b) + 1) == 0x2b && m.noteY(m.noteHigh()) >= m.notesTop() - 0.01f, "notes by height");
		const auto low = m.noteLow();
		m.scrollNotes(3);
		require(m.noteLow() == low + 3, "the notes scroll");
		m.scrollNotes(500);
		require(m.noteHigh() == 127, "to the highest");
		m.scrollNotes(-500);
		require(m.noteLow() == 0, "and the lowest");
		m.scrollNotes(low);
		const auto nr = m.noteRect(10);
		require(!nr.empty() && nr.y >= m.noteY(0x2b) - 0.01f && nr.bottom() <= m.noteY(0x2b) + m.semitone() + 0.01f,
			"a note in its row");
		const auto nh = centreHit(m, nr);
		require(nh.kind == HitKind::Note && nh.track == 1 && nh.step == 10 && nh.param == 0x2b, "note hit");
		const auto off = m.hitTest(m.stepX(4) + 2, m.noteY(40) + 2);
		require(off.kind == HitKind::Note && off.step == 4 && off.param == 40, "a hit off the notes");
		require(m.noteEdit(1, 10, 0x30).note == 0x30 && m.noteEdit(1, 10, 0x30).on && m.noteEdit(1, 4, 200).note == 127,
			"note edits");
		m.sweep({m.stepX(1), m.noteY(0x24) + 1, m.stepX(12), m.noteY(0x24) + 3}, {}, false);
		require(m.picked() == std::vector<SequencerModel::Trig>{{1, 2}}, "a sweep in the notes lane takes its notes");
		m.endSweep();
		m.clearSelection();

		// The menu has a column per group, four to a row, and fits the board.
		m.openMenu();
		const auto r = m.menuRect();
		require(m.menuColumns().size() == 7 && r.x >= 0 && r.bottom() <= m.height(), "MM menu");
		require(m.valueText(14, 0) == "\xe2\x88\x92" "64", "amp pan is bipolar");
	}
}

namespace
{
	void testMutes()
	{
		SequencerModel m(md::MachineModel::Machinedrum, g_width, g_height);
		auto view = busyView();
		view.mutes = 1 << 3;
		m.setView(view);
		require(m.muted(3) && m.silent(3) && !m.muted(0) && m.wantedMutes() == 1 << 3 && !m.mutesPending(),
			"the machine's mutes are taken");

		m.clickMute(2);
		require(m.muted(2) && m.wantedMutes() == (1 << 3 | 1 << 2) && m.mutesPending(), "mute");
		view.mutes = 1 << 3 | 1 << 2;
		m.setView(view);
		require(!m.mutesPending(), "the machine took it");

		// Exclusive solo; a second one added.
		m.clickSolo(5, false);
		require(m.soloed(5) && m.wantedMutes() == (0xffff & ~(1 << 5)) && m.muted(2) && !m.muted(7),
			"a solo mutes the rest on the machine, and keeps the mutes set here");
		m.clickSolo(6, true);
		require(m.wantedMutes() == (0xffff & ~(1 << 5 | 1 << 6)), "a second solo");
		view.mutes = m.wantedMutes();
		m.setView(view);
		require(!m.mutesPending() && m.muted(2) && !m.muted(7) && m.silent(7), "solo taken");

		// Saved with the board's view, and brought back.
		const auto saved = m.saveTracks();
		require(saved.find("s 96 12\n") != std::string::npos, "solos saved with the mutes: " + saved);
		SequencerModel n(md::MachineModel::Machinedrum, g_width, g_height);
		n.setView(view);
		n.loadTracks(saved);
		require(n.soloed(5) && n.soloed(6) && n.muted(2) && n.muted(3) && !n.muted(7) && !n.mutesPending(),
			"solos restored");

		// Ending the solos puts the mutes back.
		m.clickSolo(5, true);
		m.clickSolo(6, true);
		require(m.wantedMutes() == (1 << 3 | 1 << 2) && m.mutesPending() && m.saveTracks().find("s ") == std::string::npos,
			"solo off");
		view.mutes = m.wantedMutes();
		m.setView(view);
		require(!m.mutesPending(), "solo off taken");

		// Mutes changed on the machine's panel are taken, and end a solo.
		m.clickSolo(0, false);
		view.mutes = m.wantedMutes();
		m.setView(view);
		view.mutes = 1;
		m.setView(view);
		require(!m.soloed(0) && m.muted(0) && !m.muted(2) && m.wantedMutes() == 1, "the panel's mutes taken");

		// What the machine does not take, it keeps.
		m.clickMute(9);
		require(m.mutesPending(), "pending");
		m.settleMutes();
		require(!m.muted(9) && !m.mutesPending(), "settled to the machine's");
	}

	// Patterns: the banks and the sixteen patterns of one; which pattern the board shows and when it follows the
	// machine's; cues; and the length edit.
	void testScales()
	{
		SequencerModel m(md::MachineModel::Monomachine, g_width, g_height);
		auto view = makeView(0, 16);
		view.trigs[0] = 1ull << 0 | 1ull << 4 | 1ull << 8;
		view.notes[0][0] = 45;	// A
		view.notes[0][4] = 46;	// A#
		view.notes[0][8] = 48;	// C
		m.setView(view);
		require(m.scale() == 0 && m.inScale(46) && m.snapNote(46) == 46 && m.fitScaleEdits().empty(), "no scale");
		m.toggleScaleLock();
		require(!m.scaleLock(), "no lock without a scale");
		m.setScale(2);
		m.setScaleRoot(9);
		require(m.scaleText() == "A Minor" && m.inScale(45) && !m.inScale(46) && m.inScale(48) && m.inScale(0),
			"A minor");
		require(m.snapNote(46) == 46, "only marked");
		const auto fit = m.fitScaleEdits();
		require(fit.size() == 1 && fit[0].step == 4 && fit[0].note == 45, "the note outside goes to the nearest");
		auto up = m.noteShiftEdits(1);
		require(up.size() == 3 && up[0].note == 46 && up[1].note == 47 && up[2].note == 49, "a semitone up");
		up = m.noteShiftEdits(12);
		require(up.size() == 3 && up[0].note == 57 && up[1].note == 58 && up[2].note == 60, "an octave up");
		m.toggleScaleLock();
		require(m.scaleLock() && m.snapNote(46) == 45 && m.snapNote(49) == 48, "locked");
		up = m.noteShiftEdits(1);
		require(up[0].note == 47 && up[1].note == 47 && up[2].note == 50, "a step of the scale up");
		require(m.trigEdit(0, 6, true).note == 45, "a new trig in the scale");
		const auto hit = m.hitTest(m.stepX(1) + 2, m.noteY(46) + 1);
		require(hit.kind == HitKind::Note && hit.param == 45, "a click goes to the scale");
		require(m.hitTest(m.stepX(4) + 2, m.noteY(46) + 1).param == 46, "a note outside can be taken");
		m.clickCell(0, 8, false, false);
		require(m.noteShiftEdits(-12).size() == 1, "only the selected one");
		view.notes[0][8] = 120;
		m.setView(view);
		require(m.noteShiftEdits(12).empty(), "none past the range");

		const auto b = m.scaleButton();
		require(m.hitTest(b.x + 2, b.y + 2).kind == HitKind::ScaleButton, "the scales' button");
		require(m.hitTest(m.noteShiftButton(-12).x + 2, m.noteShiftButton(-12).y + 2).param == -12, "octave down");
		m.openScales();
		const auto r = m.scalesRect();
		require(r.y > 0 && r.bottom() < m.notesTop() + 18.0f, "the scales leave the notes in view");
		for(int i = 0; i < static_cast<int>(SequencerModel::scales().size()); ++i)
		{
			const auto c = m.scaleCellRect(i);
			const auto h = m.hitTest(c.x + 2, c.y + 2);
			require(h.kind == HitKind::ScaleCell && h.param == i && c.right() <= r.right() && c.bottom() <= r.bottom(),
				"a scale's cell");
		}
		require(m.hitTest(m.scaleRootRect(11).x + 2, m.scaleRootRect(11).y + 2).param == 11, "a root's cell");
		require(m.hitTest(g_width - 4, g_height - 4).kind == HitKind::MenuOutside, "outside the scales");

		SequencerModel other(md::MachineModel::Monomachine, g_width, g_height);
		other.loadTracks(m.saveTracks());
		require(other.scale() == 2 && other.scaleRoot() == 9 && other.scaleLock(), "the project keeps the scale");
		other.loadTracks({});
		require(other.scale() == 0 && other.scaleRoot() == 0 && !other.scaleLock(), "a project without one has none");
	}

	void testPatterns(const md::MachineModel _model)
	{
		SequencerModel m(_model, g_width, g_height);

		// Nothing known yet: the board waits for the machine's pattern.
		require(m.shownPattern() == -1 && m.following() && m.watchedPattern() == md::RamBridge::g_watchPlaying,
			"unknown pattern");
		require(centreHit(m, m.lengthBox()).kind == HitKind::None, "no length without a view");

		m.setMachinePattern(18);
		auto view = busyView();
		require(m.wants(view) && !m.wants(makeView(5, 16)), "the board takes the machine's pattern only");
		m.setView(view);
		m.setStep(3, true);
		require(m.shownPattern() == 18 && m.following() && m.playStep() == 3 && m.playing(), "following B03");
		require(m.followsMachine() && m.bank() == 1, "its bank shows");

		// Another pattern shown: the board stops following and watches it, and offers the machine's.
		m.showPattern(5);
		require(m.shownPattern() == 5 && !m.following() && m.watchedPattern() == 5 && !m.wants(view)
			&& m.wants(makeView(5, 16)), "showing A06");
		require(m.playStep() == -1 && m.playing(), "no playhead on a pattern the machine does not play");
		require(!m.followsMachine() && m.bank() == 0, "not the machine's");
		m.setView(makeView(5, 16));
		require(m.playStep() == -1, "none with its view either");
		m.toggleFollow();
		require(m.followsMachine() && m.shownPattern() == 18, "the light goes back to the machine's pattern");
		m.showPattern(5);

		// The machine moves on: the board stays, until the machine comes to the pattern shown.
		m.setMachinePattern(19);
		require(m.shownPattern() == 5 && !m.following(), "the machine moved on");
		m.setMachinePattern(5);
		require(m.shownPattern() == 5 && m.following() && m.playStep() == 3, "the machine came to it: following");
		m.setMachinePattern(6);
		require(m.shownPattern() == 6 && m.watchedPattern() == md::RamBridge::g_watchPlaying, "following on");
		// Choosing the machine's own pattern follows it again.
		m.showPattern(7);
		m.showPattern(6);
		require(m.following(), "the machine's pattern chosen: following");

		// Cues: until the machine takes the pattern or another, and none for its own.
		m.cue(9);
		require(m.cued() == 9, "cued");
		m.setMachinePattern(9);
		require(m.cued() == -1, "the cue reached");
		m.cue(9);
		require(m.cued() == -1, "no cue for the machine's pattern");
		m.cue(10);
		m.setMachinePattern(11);
		require(m.cued() == -1, "another pattern chosen on the machine drops the cue");

		// The banks: a letter shows its sixteen patterns and no more.
		for(int b = 0; b < 8; ++b)
		{
			const auto shown = m.shownPattern();
			auto hit = centreHit(m, m.bankRect(b));
			require(hit.kind == HitKind::Bank && hit.param == b, "bank hit");
			m.showBank(b);
			require(m.bank() == b && m.shownPattern() == shown, "a bank shown");
			for(int p = 0; p < SequencerModel::g_patterns; ++p)
			{
				const auto c = m.patternCell(p);
				require(c.empty() == (p / SequencerModel::g_patternColumns != b), "only the bank's patterns");
				if(c.empty())
					continue;
				require(c.right() <= m.width(), "the patterns fit the board");
				hit = m.hitTest(c.x + SequencerModel::g_patternLaunch + 4.0f, c.y + c.h / 2);
				require(hit.kind == HitKind::PatternCell && hit.pattern == p, "cell hit " + SequencerModel::patternName(p));
				hit = m.hitTest(c.x + 3.0f, c.y + c.h / 2);
				require(hit.kind == HitKind::PatternLaunch && hit.pattern == p,
					"launch hit " + SequencerModel::patternName(p));
			}
		}
		require(SequencerModel::patternName(127) == "H16", "the last pattern's name");
		m.showPattern(40);
		require(m.shownPattern() == 40 && !m.following() && m.bank() == 2, "a pattern chosen, and its bank");

		// Length: the pattern shown, kept from 2 to the machine's 64.
		m.setMachinePattern(40);
		m.setView(makeView(40, 16));
		auto edit = m.lengthEdit(48);
		require(edit.kind == md::RamEdit::Kind::Length && edit.pattern == 40 && edit.value == 48, "length edit");
		require(m.lengthEdit(1).value == 2 && m.lengthEdit(99).value == 64, "length kept to what the machine takes");

		// A shorter pattern drops the picked trigs past its end.
		auto longer = makeView(40, 32);
		longer.trigs[0] = 1ull << 4 | 1ull << 20;
		m.setView(longer);
		m.clickCell(0, 20, false, false);
		m.clickCell(0, 4, true, false);
		require(m.picked().size() == 2, "two picked");
		longer.length = 16;
		m.setView(longer);
		require(m.picked() == trigs({{0, 4}}), "the trig past the end left the selection");
	}
}

int main()
{
	try
	{
		testMutes();
		testNamesAndContent();
		testSelection();
		testLayout(md::MachineModel::Machinedrum);
		testLayout(md::MachineModel::Monomachine);
		testStepPages();
		testLane();
		testEdits();
		testUndo();
		testClipboard();
		testScope();
		testMarksTravel();
		testTopBarAndMachines();
		testMonomachine();
		testScales();
		testPatterns(md::MachineModel::Machinedrum);
		testPatterns(md::MachineModel::Monomachine);
		std::cout << "mdSequencerModelTest: PASS\n";
		return 0;
	}
	catch(const std::exception& _e)
	{
		std::cerr << "mdSequencerModelTest: " << _e.what() << '\n';
		return 1;
	}
}
