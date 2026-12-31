#include "mdSequencerModel.h"

#include "mdMachineTable.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace mdJucePlugin
{
	namespace
	{
		constexpr const char* g_mdParams[] =
		{
			"Synth A", "Synth B", "Synth C", "Synth D", "Synth E", "Synth F", "Synth G", "Synth H",
			"Amp mod depth", "Amp mod rate", "EQ frequency", "EQ gain", "Filter base", "Filter width", "Filter Q",
			"Sample rate",
			"Distortion", "Volume", "Pan", "Delay send", "Reverb send", "LFO speed", "LFO depth", "LFO mix"
		};

		constexpr const char* g_mmParams[] =
		{
			"Synth A", "Synth B", "Synth C", "Synth D", "Synth E", "Synth F", "Synth G", "Synth H",
			"Amp attack", "Amp hold", "Amp decay", "Amp release", "Amp distortion", "Amp volume", "Amp pan", "Portamento",
			"Filter base", "Filter width", "Highpass Q", "Lowpass Q", "Filter attack", "Filter decay", "Base offset",
			"Width offset",
			"EQ frequency", "EQ gain", "Sample rate", "Delay time", "Delay send", "Delay feedback", "Delay base",
			"Delay width"
		};

		constexpr const char* g_mmLfoParams[] =
		{
			"page", "target", "trigger", "waveform", "multiplier", "speed", "interlace", "depth"
		};

		constexpr uint8_t g_defaultNote = 0x30;
		constexpr uint8_t g_none = 0xff;

		template<typename T> bool contains(const std::vector<T>& _v, const T& _x)
		{
			return std::find(_v.begin(), _v.end(), _x) != _v.end();
		}

		template<typename T> void tidy(std::vector<T>& _v)
		{
			std::sort(_v.begin(), _v.end());
			_v.erase(std::unique(_v.begin(), _v.end()), _v.end());
		}
	}

	SequencerModel::SequencerModel(const md::MachineModel _model, const float _width, const float _height)
		: m_model(_model)
		, m_layout(md::RamBridge::layoutFor(_model))
		, m_tracks(md::RamBridge::layoutFor(_model).tracks)
		, m_width(_width)
		, m_height(_height)
	{
		for(auto& notes : m_view.notes)
			notes.fill(g_none);
		m_params.fill(-1);
	}

	void SequencerModel::setView(const md::RamPatternView& _view)
	{
		const bool other = _view.pattern != m_view.pattern;
		m_view = _view;
		if(other)
		{
			m_pendingPick.clear();
			m_cursor.reset();
			m_picked.clear();
			m_anchor.reset();
			m_band.reset();
			m_editKit = false;
		}
		else
		{
			// Trigs removed since, here or on the machine, leave the selection.
			m_picked.erase(std::remove_if(m_picked.begin(), m_picked.end(),
				[this](const Trig& _t) { return !trig(_t.track, _t.step) || _t.step >= steps(); }), m_picked.end());
			if(m_anchor && (!trig(m_anchor->track, m_anchor->step) || m_anchor->step >= steps()))
				m_anchor.reset();
			// What a paste or move put down joins the selection once the machine has it.
			for(auto it = m_pendingPick.begin(); it != m_pendingPick.end();)
			{
				if(!trig(it->track, it->step))
				{
					++it;
					continue;
				}
				if(!isPicked(it->track, it->step))
					m_picked.push_back(*it);
				it = m_pendingPick.erase(it);
			}
			tidy(m_picked);
		}
		if(m_mutesPending && m_view.mutes == wantedMutes())
			m_mutesPending = false;
		if(!m_mutesPending)
			adoptMutes();
		m_stepPage = std::min(m_stepPage, stepPages() - 1);
		followStep();
		layoutNotes(other);
	}

	// Notes

	int SequencerModel::note(const int _track, const int _step) const
	{
		if(!hasNotes() || _track < 0 || _track >= static_cast<int>(m_view.notes.size()) || !trig(_track, _step))
			return -1;
		const auto n = m_view.notes[static_cast<size_t>(_track)][static_cast<size_t>(_step)];
		return n == g_none ? -1 : n;
	}

	std::string SequencerModel::noteName(const int _note)
	{
		static constexpr const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
		if(_note < 0 || _note > 127)
			return {};
		return names[_note % 12] + std::to_string(_note / 12 - 2);
	}

	const std::vector<SequencerModel::Scale>& SequencerModel::scales()
	{
		static const std::vector<Scale> all{{"No scale", 0xfff}, {"Major", 0xab5}, {"Minor", 0x5ad},
			{"Harmonic minor", 0x9ad}, {"Melodic minor", 0xaad}, {"Dorian", 0x6ad}, {"Phrygian", 0x5ab},
			{"Lydian", 0xad5}, {"Mixolydian", 0x6b5}, {"Locrian", 0x56b}, {"Major pentatonic", 0x295},
			{"Minor pentatonic", 0x4a9}, {"Blues", 0x4e9}, {"Phrygian dominant", 0x5b3}, {"Hungarian minor", 0x9cd},
			{"Whole tone", 0x555}};
		return all;
	}

	void SequencerModel::setScale(const int _scale)
	{
		if(_scale < 0 || _scale >= static_cast<int>(scales().size()) || _scale == m_scale)
			return;
		m_scale = _scale;
		++m_tracksRevision;
	}

	void SequencerModel::setScaleRoot(const int _root)
	{
		if(_root < 0 || _root >= 12 || _root == m_scaleRoot)
			return;
		m_scaleRoot = _root;
		++m_tracksRevision;
	}

	void SequencerModel::toggleScaleLock()
	{
		if(m_scale == 0)
			return;
		m_scaleLock = !m_scaleLock;
		++m_tracksRevision;
	}

	std::string SequencerModel::scaleText() const
	{
		const std::string name = scales()[static_cast<size_t>(m_scale)].name;
		if(m_scale == 0)
			return name;
		const auto root = noteName(m_scaleRoot);
		return root.substr(0, root.find('-')) + ' ' + name;
	}

	bool SequencerModel::inScale(const int _note) const
	{
		return (scales()[static_cast<size_t>(m_scale)].notes >> ((_note - m_scaleRoot + 12) % 12) & 1) != 0;
	}

	int SequencerModel::nearestInScale(const int _note) const
	{
		for(int d = 0; d < 12; ++d)
		{
			if(_note - d >= 0 && inScale(_note - d))
				return _note - d;
			if(_note + d <= 127 && inScale(_note + d))
				return _note + d;
		}
		return _note;
	}

	int SequencerModel::snapNote(const int _note) const
	{
		return scaleLock() ? nearestInScale(_note) : _note;
	}

	std::vector<SequencerModel::Trig> SequencerModel::noteTrigs() const
	{
		auto out = m_picked;
		if(out.empty())
			for(int s = 0; s < steps(); ++s)
				out.push_back({m_track, s});
		out.erase(std::remove_if(out.begin(), out.end(), [this](const Trig& _t)
			{ return note(_t.track, _t.step) < 0; }), out.end());
		return out;
	}

	std::vector<md::RamEdit> SequencerModel::noteShiftEdits(const int _shift)
	{
		std::vector<md::RamEdit> out;
		for(const auto& t : noteTrigs())
		{
			auto n = note(t.track, t.step) + _shift;
			if(scaleLock() && std::abs(_shift) < 12)
				while(n >= 0 && n <= 127 && !inScale(n))
					n += _shift;
			if(n < 0 || n > 127)
				return {};
			out.push_back(noteEdit(t.track, t.step, n));
		}
		m_notesScrolled = false;	// the lane goes along
		return out;
	}

	std::vector<md::RamEdit> SequencerModel::fitScaleEdits() const
	{
		std::vector<md::RamEdit> out;
		for(const auto& t : noteTrigs())
			if(const auto n = note(t.track, t.step); !inScale(n))
				out.push_back(noteEdit(t.track, t.step, nearestInScale(n)));
		return out;
	}

	SequencerModel::Rect SequencerModel::noteShiftButton(const int _shift) const
	{
		return {_shift < 0 ? 70.0f : 97.0f, notesTop() + (std::abs(_shift) == 12 ? 61.0f : 83.0f), 25.0f, 18.0f};
	}

	// The scales open over the tracks, so that the notes lane shows what they do.
	SequencerModel::Rect SequencerModel::scalesRect() const
	{
		constexpr auto height = g_menuPad * 2 + g_menuTitle + 30.0f + 8 * (g_patternCellHeight + g_patternGap);
		return {10.0f, scaleButton().y - 4.0f - height, 320.0f, height};
	}

	SequencerModel::Rect SequencerModel::scaleRootRect(const int _root) const
	{
		const auto r = scalesRect();
		const auto w = (r.w - 2 * g_menuPad + g_patternGap) / 12;
		return {r.x + g_menuPad + w * static_cast<float>(_root), r.y + g_menuPad + g_menuTitle, w - g_patternGap,
			g_patternCellHeight};
	}

	SequencerModel::Rect SequencerModel::scaleCellRect(const int _scale) const
	{
		const auto r = scalesRect();
		const auto w = (r.w - 2 * g_menuPad + g_patternGap) / 2;
		return {r.x + g_menuPad + w * static_cast<float>(_scale / 8), r.y + g_menuPad + g_menuTitle + 30.0f
			+ static_cast<float>(_scale % 8) * (g_patternCellHeight + g_patternGap), w - g_patternGap, g_patternCellHeight};
	}

	SequencerModel::Hit SequencerModel::scalesHit(const float _x, const float _y) const
	{
		Hit hit;
		hit.kind = scalesRect().contains(_x, _y) ? HitKind::MenuInside : HitKind::MenuOutside;
		for(int i = 0; i < 12; ++i)
			if(scaleRootRect(i).contains(_x, _y))
				hit = {HitKind::ScaleRoot, -1, -1, i};
		for(int i = 0; i < static_cast<int>(scales().size()); ++i)
			if(scaleCellRect(i).contains(_x, _y))
				hit = {HitKind::ScaleCell, -1, -1, i};
		return hit;
	}

	// Mutes and solos

	bool SequencerModel::muted(const int _track) const
	{
		return _track >= 0 && _track < m_tracks && (m_userMutes >> _track & 1) != 0;
	}

	bool SequencerModel::soloed(const int _track) const
	{
		return _track >= 0 && _track < m_tracks && (m_solos >> _track & 1) != 0;
	}

	bool SequencerModel::silent(const int _track) const
	{
		return _track >= 0 && _track < m_tracks && (m_view.mutes >> _track & 1) != 0;
	}

	uint16_t SequencerModel::wantedMutes() const
	{
		return static_cast<uint16_t>((m_userMutes | (m_solos ? static_cast<uint16_t>(~m_solos) : 0)) & trackMask());
	}

	void SequencerModel::clickMute(const int _track)
	{
		if(_track < 0 || _track >= m_tracks)
			return;
		m_userMutes = static_cast<uint16_t>(m_userMutes ^ 1u << _track);
		m_mutesPending = wantedMutes() != m_view.mutes;
		++m_tracksRevision;
	}

	void SequencerModel::clickSolo(const int _track, const bool _add)
	{
		if(_track < 0 || _track >= m_tracks)
			return;
		const auto bit = static_cast<uint16_t>(1u << _track);
		if(_add)
			m_solos = static_cast<uint16_t>(m_solos ^ bit);
		else
			m_solos = m_solos == bit ? uint16_t{0} : bit;
		m_mutesPending = wantedMutes() != m_view.mutes;
		++m_tracksRevision;
	}

	void SequencerModel::settleMutes()
	{
		m_mutesPending = false;
		adoptMutes();
	}

	void SequencerModel::adoptMutes()
	{
		if(!hasView() || m_view.mutes == wantedMutes())
			return;
		m_solos = 0;
		m_userMutes = static_cast<uint16_t>(m_view.mutes & trackMask());
		++m_tracksRevision;
	}

	int SequencerModel::steps() const
	{
		if(m_view.length == 0)
			return 16;
		return std::clamp(static_cast<int>(m_view.length), 1, m_layout.steps);
	}

	bool SequencerModel::trig(const int _track, const int _step) const
	{
		if(_track < 0 || _track >= m_tracks || _step < 0 || _step >= 64)
			return false;
		return (m_view.trigs[static_cast<size_t>(_track)] >> _step & 1) != 0;
	}

	bool SequencerModel::locked(const int _track, const int _step) const
	{
		if(_step < 0 || _step >= 64)
			return false;
		for(int r = 0; r < m_view.rowCount; ++r)
		{
			const auto& row = m_view.rows[static_cast<size_t>(r)];
			if(row.track == _track && row.values[static_cast<size_t>(_step)] != g_none)
				return true;
		}
		return false;
	}

	bool SequencerModel::hasLocks(const int _track, const int _param) const
	{
		for(int r = 0; r < m_view.rowCount; ++r)
		{
			const auto& row = m_view.rows[static_cast<size_t>(r)];
			if(row.track == _track && row.param == _param)
				for(int s = 0; s < steps(); ++s)
					if(row.values[static_cast<size_t>(s)] != g_none)
						return true;
		}
		return false;
	}

	std::vector<uint8_t> SequencerModel::lockedParams(const int _track) const
	{
		std::vector<uint8_t> out;
		for(int r = 0; r < m_view.rowCount; ++r)
		{
			const auto& row = m_view.rows[static_cast<size_t>(r)];
			if(row.track == _track && hasLocks(_track, row.param))
				out.push_back(row.param);
		}
		tidy(out);
		return out;
	}

	std::optional<uint8_t> SequencerModel::lock(const int _track, const int _step, const int _param) const
	{
		if(_step < 0 || _step >= 64)
			return {};
		for(int r = 0; r < m_view.rowCount; ++r)
		{
			const auto& row = m_view.rows[static_cast<size_t>(r)];
			if(row.track == _track && row.param == _param && row.values[static_cast<size_t>(_step)] != g_none)
				return row.values[static_cast<size_t>(_step)];
		}
		return {};
	}

	int SequencerModel::lockedSteps(const int _track, const int _param) const
	{
		int count = 0;
		for(int s = 0; s < steps(); ++s)
			count += lock(_track, s, _param) ? 1 : 0;
		return count;
	}

	int SequencerModel::base(const int _track, const int _param) const
	{
		if(!hasView() || _track < 0 || _track >= m_tracks || _param < 0 || _param >= 64)
			return -1;
		const auto v = _param == levelParam() ? m_view.kit.levels[static_cast<size_t>(_track)]
			: m_view.kit.params[static_cast<size_t>(_track)][static_cast<size_t>(_param)];
		return v == g_none ? -1 : v;
	}

	int SequencerModel::value(const int _track, const int _step, const int _param) const
	{
		if(const auto l = lock(_track, _step, _param))
			return *l;
		return base(_track, _param);
	}

	const MachineInfo* SequencerModel::machine(const int _track) const
	{
		if(!hasView() || _track < 0 || _track >= m_tracks)
			return nullptr;
		return findMachine(m_model, m_view.kit.machines[static_cast<size_t>(_track)]);
	}

	std::string SequencerModel::trackName(const int _track) const
	{
		if(const auto* m = machine(_track))
			return m->name;
		return "Track " + std::to_string(_track + 1);
	}

	std::string SequencerModel::panelName(const int _track) const
	{
		static constexpr const char* names[] = {"BD", "SD", "HT", "MT", "LT", "CP", "RS", "CB", "CH", "OH", "RC", "CC",
			"M1", "M2", "M3", "M4"};
		if(_track < 0 || _track >= m_tracks)
			return {};
		return hasNotes() ? "T" + std::to_string(_track + 1) : names[_track];
	}

	std::string SequencerModel::kitName() const
	{
		return hasView() ? std::string(m_view.kit.name.data()) : std::string{};
	}

	std::string SequencerModel::label(const int _track, const int _param) const
	{
		if(_param == levelParam())
			return "Level";
		if(_param < 0 || _param >= m_layout.lockParams)
			return {};
		if(_param < g_groupSize)
		{
			if(const auto* m = machine(_track))
				return m->knobs[static_cast<size_t>(_param)] ? m->knobs[static_cast<size_t>(_param)] : "";
		}
		return paramName(m_model, _param);
	}

	bool SequencerModel::bipolar(const md::MachineModel _model, const int _param)
	{
		if(_model == md::MachineModel::Monomachine)
			return _param == 14 || _param == 25;	// amp pan, EQ gain
		return _param == 11 || _param == 18;	// EQ gain, pan
	}

	std::string SequencerModel::valueText(const md::MachineModel _model, const int _param, const int _value)
	{
		if(_value < 0)
			return "\xe2\x80\x93";	// en dash
		const auto v = bipolar(_model, _param) ? _value - 64 : _value;
		return v < 0 ? "\xe2\x88\x92" + std::to_string(-v) : std::to_string(v);	// minus sign
	}

	std::string SequencerModel::rangeText(const int _param, const int _lo, const int _hi) const
	{
		if(_lo == _hi)
			return valueText(_param, _lo);
		return valueText(_param, _lo) + "\xe2\x80\x93" + valueText(_param, _hi);
	}

	uint32_t SequencerModel::trackColour(const int _track) const
	{
		const auto* m = machine(_track);
		if(!m)
			return 0xc9ced6;
		const std::string name(m->name);
		const auto family = name.substr(0, name.find('-'));
		struct Family
		{
			const char* name;
			uint32_t colour;
		};
		constexpr Family families[] =
		{
			{"TRX", 0xe39a4c}, {"EFM", 0x4fb5a3}, {"E12", 0xd77a98}, {"PI", 0x9dc46b}, {"ROM", 0xb48ee0},
			{"RAM", 0x6f9be0}, {"SWAVE", 0x6f9be0}, {"SID", 0xb48ee0}, {"DPRO", 0xe0c25a}, {"FM+", 0x4fb5a3},
			{"VO", 0xd77a98}, {"FX", 0x9dc46b}
		};
		for(const auto& f : families)
			if(family == f.name)
				return f.colour;
		return 0xc9ced6;
	}

	std::vector<SequencerModel::Group> SequencerModel::groups() const
	{
		if(m_model == md::MachineModel::Machinedrum)
			return {{"Synth", 0}, {"Effects", 8}, {"Routing", 16}};
		return {{"Synth", 0}, {"Amp", 8}, {"Filter", 16}, {"Effects", 24}, {"LFO 1", 32}, {"LFO 2", 40}, {"LFO 3", 48}};
	}

	std::vector<int> SequencerModel::slots(const int _track, const int _group) const
	{
		const auto gs = groups();
		std::vector<int> out;
		if(_group < 0 || _group >= static_cast<int>(gs.size()))
			return out;
		for(int i = 0; i < g_groupSize; ++i)
		{
			const auto p = gs[static_cast<size_t>(_group)].first + i;
			if(!label(_track, p).empty())
				out.push_back(p);
		}
		return out;
	}

	// Selection

	bool SequencerModel::isPicked(const int _track, const int _step) const
	{
		return std::binary_search(m_picked.begin(), m_picked.end(), Trig{_track, _step});
	}

	std::vector<int> SequencerModel::pickedSteps(const int _track) const
	{
		std::vector<int> out;
		for(const auto& t : m_picked)
			if(t.track == _track)
				out.push_back(t.step);
		return out;
	}

	std::vector<int> SequencerModel::linked() const
	{
		auto out = m_pickedTracks;
		for(const auto& t : m_picked)
			out.push_back(t.track);
		tidy(out);
		return out;
	}

	bool SequencerModel::isLinked(const int _track) const
	{
		return contains(m_pickedTracks, _track)
			|| std::any_of(m_picked.begin(), m_picked.end(), [&](const Trig& _t) { return _t.track == _track; });
	}

	std::vector<int> SequencerModel::targets(const int _track) const
	{
		auto l = linked();
		return contains(l, _track) ? l : std::vector<int>{_track};
	}

	std::vector<int> SequencerModel::linkRows(const int _track, const int _param) const
	{
		const auto name = label(_track, _param);
		std::vector<int> out;
		for(const auto t : targets(_track))
			if(label(t, _param) == name)
				out.push_back(t);
		return out;
	}

	std::vector<SequencerModel::Trig> SequencerModel::lanePairs(const int _track, const int _step, const int _param) const
	{
		if(!isPicked(_track, _step))
			return {{_track, _step}};
		const auto name = label(_track, _param);
		std::vector<Trig> out;
		for(const auto& t : m_picked)
			if(label(t.track, _param) == name)
				out.push_back(t);
		return out;
	}

	void SequencerModel::clearSelection()
	{
		m_pendingPick.clear();
		m_picked.clear();
		m_pickedTracks.clear();
		m_anchor.reset();
		m_editKit = false;
	}

	void SequencerModel::clickName(const int _track, const bool _add)
	{
		if(_track < 0 || _track >= m_tracks)
			return;
		const auto l = linked();
		if(_add)
		{
			// The first one added joins the current track.
			if(l.empty() && _track != m_track)
				m_pickedTracks = {m_track};
			if(contains(l, _track))
			{
				m_pickedTracks.erase(std::remove(m_pickedTracks.begin(), m_pickedTracks.end(), _track),
					m_pickedTracks.end());
				m_picked.erase(std::remove_if(m_picked.begin(), m_picked.end(),
					[&](const Trig& _t) { return _t.track == _track; }), m_picked.end());
				if(m_anchor && m_anchor->track == _track)
					m_anchor.reset();
			}
			else
			{
				m_pickedTracks.push_back(_track);
				tidy(m_pickedTracks);
			}
		}
		else
		{
			clearSelection();
			setTrack(_track);
		}
	}

	void SequencerModel::clickCell(const int _track, const int _step, const bool _add, const bool _range)
	{
		m_pendingPick.clear();
		m_editKit = false;
		setTrack(_track);
		if(!_add && !_range)
			setCursor(_track, _step);
		if(!trig(_track, _step))
		{
			if(!_add)
				clearSelection();
			return;
		}
		const Trig t{_track, _step};
		if(_add)
		{
			if(isPicked(_track, _step))
				m_picked.erase(std::find(m_picked.begin(), m_picked.end(), t));
			else
			{
				m_picked.push_back(t);
				tidy(m_picked);
			}
			m_anchor = t;
		}
		else if(_range && m_anchor)
		{
			m_picked.clear();
			const auto ta = std::min(m_anchor->track, _track), tb = std::max(m_anchor->track, _track);
			const auto sa = std::min(m_anchor->step, _step), sb = std::max(m_anchor->step, _step);
			for(int tr = ta; tr <= tb; ++tr)
				for(int s = sa; s <= sb; ++s)
					if(trig(tr, s))
						m_picked.push_back({tr, s});
			m_pickedTracks.clear();
		}
		else
		{
			m_picked = {t};
			m_pickedTracks.clear();
			m_anchor = t;
		}
	}

	void SequencerModel::endSweep()
	{
		m_band.reset();
		m_editKit = false;
		if(m_picked.empty())
			return;
		m_cursor = m_picked.front();
		if(!isLinked(m_track))
			setTrack(m_cursor->track);
	}

	void SequencerModel::sweep(const Band& _band, const std::vector<Trig>& _base, const bool _keepTracks)
	{
		m_pendingPick.clear();
		const auto ya = std::min(_band.y0, _band.y1), yb = std::max(_band.y0, _band.y1);
		const auto sw = stepWidth();
		const auto stepOf = [&](const float _x)
		{
			return firstStep() + static_cast<int>(std::floor((_x - g_gutter) / sw));
		};
		const auto sa = std::max(firstStep(), stepOf(std::min(_band.x0, _band.x1)));
		const auto sb = std::min(endStep() - 1, stepOf(std::max(_band.x0, _band.x1)));
		auto picked = _base;
		for(int t = 0; t < m_tracks; ++t)
		{
			const auto top = rowTop(t);
			if(top + rowHeight() <= ya || top >= yb)
				continue;
			for(int s = sa; s <= sb; ++s)
				if(trig(t, s))
					picked.push_back({t, s});
		}
		// In the notes lane, the notes it touches.
		for(int s = sa; s <= sb; ++s)
			if(const auto r = noteRect(s); !r.empty() && r.y < yb && r.bottom() > ya)
				picked.push_back({m_track, s});
		tidy(picked);
		m_picked = std::move(picked);
		if(!_keepTracks)
			m_pickedTracks.clear();
		m_band = _band;
	}

	// The current track, and what is kept with the project

	void SequencerModel::setTrack(const int _track)
	{
		if(_track < 0 || _track >= m_tracks || _track == m_track)
			return;
		m_track = _track;
		++m_tracksRevision;
		layoutNotes(true);
	}

	int SequencerModel::param() const
	{
		// The one chosen, while the track's machine has it; else its first locked one, or its first knob.
		const auto chosen = m_params[static_cast<size_t>(m_track)];
		if(chosen >= 0 && !label(m_track, chosen).empty())
			return chosen;
		for(const auto p : lockedParams(m_track))
			if(!label(m_track, p).empty())
				return p;
		for(int g = 0; g < static_cast<int>(groups().size()); ++g)
			if(const auto ps = slots(m_track, g); !ps.empty())
				return ps.front();
		return 0;
	}

	void SequencerModel::setParam(const int _param)
	{
		if(_param < 0 || _param >= m_layout.lockParams || label(m_track, _param).empty()
			|| m_params[static_cast<size_t>(m_track)] == _param)
			return;
		m_params[static_cast<size_t>(m_track)] = _param;
		++m_tracksRevision;
	}

	std::string SequencerModel::saveTracks() const
	{
		// "t track", and "p track parameter" for each lane chosen.
		std::string out;
		if(m_track > 0)
			out += "t " + std::to_string(m_track) + '\n';
		for(int t = 0; t < m_tracks; ++t)
			if(const auto p = m_params[static_cast<size_t>(t)]; p >= 0)
				out += "p " + std::to_string(t) + ' ' + std::to_string(p) + '\n';
		// While tracks are soloed, the mutes set here are only here: "s solos mutes", as track masks.
		if(m_solos)
			out += "s " + std::to_string(m_solos) + ' ' + std::to_string(m_userMutes) + '\n';
		// The notes' scale: "n root scale lock".
		if(m_scale > 0 || m_scaleRoot > 0 || m_scaleLock)
			out += "n " + std::to_string(m_scaleRoot) + ' ' + std::to_string(m_scale) + (m_scaleLock ? " 1\n" : " 0\n");
		return out;
	}

	void SequencerModel::loadTracks(const std::string& _text)
	{
		// Other lines are of the versions that opened tracks one by one, and say nothing here.
		m_track = 0;
		m_params.fill(-1);
		m_solos = 0;
		m_scale = m_scaleRoot = 0;
		m_scaleLock = m_scales = false;
		std::stringstream lines(_text);
		std::string line;
		while(std::getline(lines, line))
		{
			std::stringstream ss(line);
			char kind = 0;
			unsigned a = 0, b = 0;
			ss >> kind >> a;
			if(ss.fail())
				continue;
			if(kind == 't' && a < static_cast<unsigned>(m_tracks))
				m_track = static_cast<int>(a);
			ss >> b;
			if(ss.fail())
				continue;
			if(kind == 'p' && a < static_cast<unsigned>(m_tracks) && b < static_cast<unsigned>(m_layout.lockParams))
				m_params[a] = static_cast<int>(b);
			else if(kind == 'n' && a < 12 && b < scales().size())
			{
				unsigned lock = 0;
				ss >> lock;
				m_scaleRoot = static_cast<int>(a);
				m_scale = static_cast<int>(b);
				m_scaleLock = lock == 1;
			}
			else if(kind == 's')
			{
				m_solos = static_cast<uint16_t>(a & trackMask());
				m_userMutes = static_cast<uint16_t>(b & trackMask());
			}
		}
		m_menu = false;
		m_mutesPending = hasView() && wantedMutes() != m_view.mutes;
		++m_tracksRevision;
		layoutNotes(true);
	}

	// Pages of steps

	int SequencerModel::endStep() const
	{
		return std::min(firstStep() + g_stepsPerPage, steps());
	}

	void SequencerModel::showStepPage(const int _page)
	{
		if(_page < 0 || _page >= stepPages())
			return;
		m_stepPage = _page;
		// Chosen while it plays, it stays.
		if(playStep() >= 0)
			m_followPage = false;
	}

	SequencerModel::Rect SequencerModel::stepPageRect(const int _page) const
	{
		return {12.0f + 49.0f * static_cast<float>(_page), g_topBar + g_strip + 3.0f, 46.0f, 14.0f};
	}

	void SequencerModel::setStep(const int _step, const bool _playing)
	{
		m_step = _step;
		m_playing = _playing;
		followStep();
	}

	void SequencerModel::followStep()
	{
		if(const auto step = playStep(); m_followPage && step >= 0)
			m_stepPage = std::clamp(step / g_stepsPerPage, 0, stepPages() - 1);
	}

	void SequencerModel::toggleFollow()
	{
		if(followsMachine())
		{
			m_followPage = false;
			return;
		}
		m_followPage = true;
		if(m_machinePattern >= 0)
			showPattern(m_machinePattern);
		followStep();
	}

	// The lane's parameter

	std::vector<SequencerModel::Chip> SequencerModel::chips() const
	{
		std::vector<Chip> out;
		if(!hasView())
			return out;
		auto params = lockedParams(m_track);
		const auto current = param();
		params.erase(std::remove_if(params.begin(), params.end(), [&](const uint8_t _p)
		{
			return label(m_track, _p).empty() || _p == current;
		}), params.end());
		params.insert(params.begin(), static_cast<uint8_t>(current));
		// The current one always; the others while there is room, in their own order.
		const auto end = scopeButton().x - 30.0f;
		const auto chip = [&](const int _param)
		{
			Chip c;
			c.param = _param;
			c.text = label(m_track, _param);
			if(const auto n = lockedSteps(m_track, _param))
				c.text += "  " + std::to_string(n);
			c.rect = {0, toolsTop() + 4.0f, static_cast<float>(c.text.size()) * 5.2f + 16.0f, g_tools - 8.0f};
			return c;
		};
		auto x = g_gutter;
		for(const auto p : params)
		{
			auto c = chip(p);
			if(x + c.rect.w > end)
				break;
			x += c.rect.w + 5.0f;
			out.push_back(std::move(c));
		}
		std::sort(out.begin(), out.end(), [](const Chip& _a, const Chip& _b) { return _a.param < _b.param; });
		x = g_gutter;
		for(auto& c : out)
		{
			c.rect.x = x;
			x += c.rect.w + 5.0f;
		}
		return out;
	}

	SequencerModel::Rect SequencerModel::laneMenuButton() const
	{
		const auto all = chips();
		return {all.empty() ? g_gutter : all.back().rect.right() + 5.0f, toolsTop() + 4.0f, 20.0f, g_tools - 8.0f};
	}

	void SequencerModel::openMenu()
	{
		m_menu = hasView();
		m_machinesTrack = -1;
	}

	std::string SequencerModel::menuTitle() const
	{
		return panelName(m_track) + "  " + trackName(m_track);
	}

	std::vector<SequencerModel::MenuColumn> SequencerModel::menuLayout(Rect& _rect) const
	{
		_rect = {};
		std::vector<MenuColumn> out;
		if(!m_menu)
			return out;
		const auto gs = groups();
		const auto count = static_cast<int>(gs.size());
		const auto perRow = std::min(count, g_menuColumnsPerRow);
		const auto rows = (count + perRow - 1) / perRow;

		// The tallest column of each row of columns sets its height.
		std::vector<float> rowHeights(static_cast<size_t>(rows), g_menuRow);
		for(int g = 0; g < count; ++g)
		{
			auto& h = rowHeights[static_cast<size_t>(g / perRow)];
			h = std::max(h, g_menuRow * static_cast<float>(1 + slots(m_track, g).size()));
		}
		float height = 2 * g_menuPad + g_menuTitle + g_menuGap * static_cast<float>(rows - 1);
		for(const auto h : rowHeights)
			height += h;
		const auto width = 2 * g_menuPad + g_menuColumn * static_cast<float>(perRow) + g_menuGap * static_cast<float>(perRow - 1);
		// Over the button that opens it.
		const auto left = g_gutter;
		const auto top = std::max(g_topBar + 6.0f, toolsTop() - 2.0f - height);
		_rect = {left, top, width, height};

		auto y = top + g_menuPad + g_menuTitle;
		for(int row = 0; row < rows; ++row)
		{
			for(int c = 0; c < perRow; ++c)
			{
				const auto g = row * perRow + c;
				if(g >= count)
					break;
				MenuColumn column;
				column.group = g;
				const auto x = left + g_menuPad + static_cast<float>(c) * (g_menuColumn + g_menuGap);
				column.heading.row = {x, y, g_menuColumn, g_menuRow};
				auto iy = y + g_menuRow;
				for(const auto p : slots(m_track, g))
				{
					MenuItem item;
					item.param = p;
					item.row = {x, iy, g_menuColumn, g_menuRow};
					column.items.push_back(item);
					iy += g_menuRow;
				}
				out.push_back(std::move(column));
			}
			y += rowHeights[static_cast<size_t>(row)] + g_menuGap;
		}
		return out;
	}

	SequencerModel::Rect SequencerModel::menuRect() const
	{
		Rect r;
		(void)menuLayout(r);
		return r;
	}

	std::vector<SequencerModel::MenuColumn> SequencerModel::menuColumns() const
	{
		Rect r;
		return menuLayout(r);
	}

	// Values

	SequencerModel::SliderState SequencerModel::sliderState(const int _track, const int _param) const
	{
		SliderState st;
		const auto kit = base(_track, _param);
		const auto picked = editsKit() || _param == levelParam() ? std::vector<int>{} : pickedSteps(_track);
		if(!picked.empty())
		{
			st.selected = true;
			int lo = 1000, hi = -1;
			for(const auto s : picked)
			{
				const auto l = lock(_track, s, _param);
				const auto v = l ? static_cast<int>(*l) : kit;
				if(l)
					st.locked = true;
				if(v < 0)
					continue;
				lo = std::min(lo, v);
				hi = std::max(hi, v);
			}
			if(hi >= 0)
			{
				st.lo = lo;
				st.hi = hi;
			}
			return st;
		}
		st.lo = st.hi = kit;
		return st;
	}

	std::vector<SequencerModel::PlanRow> SequencerModel::sliderPlan(const int _track, const int _param) const
	{
		std::vector<PlanRow> out;
		for(const auto t : linkRows(_track, _param))
		{
			PlanRow row;
			row.track = t;
			if(!editsKit() && _param != levelParam())
				row.steps = pickedSteps(t);
			if(row.steps.empty())
			{
				row.kit = base(t, _param);
				if(row.kit < 0)
					continue;
			}
			for(const auto s : row.steps)
			{
				const auto v = value(t, s, _param);
				row.start.push_back(v < 0 ? 64 : v);
			}
			out.push_back(std::move(row));
		}
		return out;
	}

	std::vector<SequencerModel::PlanRow> SequencerModel::lanePlan(const int _track, const int _step, const int _param) const
	{
		std::vector<PlanRow> out;
		for(const auto& t : lanePairs(_track, _step, _param))
		{
			if(out.empty() || out.back().track != t.track)
				out.push_back({t.track, {}, {}, -1});
			const auto v = value(t.track, t.step, _param);
			out.back().steps.push_back(t.step);
			out.back().start.push_back(v < 0 ? 64 : v);
		}
		return out;
	}

	std::vector<SequencerModel::Trig> SequencerModel::sliderUnlocks(const int _track, const int _param) const
	{
		std::vector<Trig> out;
		if(editsKit())
			return out;
		for(const auto t : linkRows(_track, _param))
			for(const auto s : pickedSteps(t))
				if(lock(t, s, _param))
					out.push_back({t, s});
		return out;
	}

	// Geometry

	float SequencerModel::stepWidth() const
	{
		return stepsWidth() / static_cast<float>(std::min(steps(), g_stepsPerPage));
	}

	float SequencerModel::stepX(const int _step) const
	{
		return g_gutter + static_cast<float>(_step - firstStep()) * stepWidth();
	}

	int SequencerModel::stepAt(const float _x) const
	{
		return std::clamp(firstStep() + static_cast<int>(std::floor((_x - g_gutter) / stepWidth())), firstStep(),
			endStep() - 1);
	}

	SequencerModel::Rect SequencerModel::cell(const int _track, const int _step) const
	{
		return {stepX(_step), rowTop(_track), stepWidth(), rowHeight()};
	}

	SequencerModel::Rect SequencerModel::trigRect(const int _track, const int _step) const
	{
		return {stepX(_step) + 1.2f, rowTop(_track) + 1.5f, std::max(1.0f, stepWidth() - 3.0f), rowHeight() - 4.0f};
	}

	SequencerModel::Rect SequencerModel::muteRect(const int _track) const
	{
		return {106.0f, rowTop(_track) + (rowHeight() - 15.0f) / 2, 16.0f, 14.0f};
	}

	SequencerModel::Rect SequencerModel::soloRect(const int _track) const
	{
		auto r = muteRect(_track);
		r.x += 18.0f;
		return r;
	}

	SequencerModel::Rect SequencerModel::meterRect(const int _track) const
	{
		return {145.0f, rowTop(_track) + (rowHeight() - 8.0f) / 2, 40.0f, 7.0f};
	}

	SequencerModel::Rect SequencerModel::toolButton(const int _index) const
	{
		// Copy, Paste and Clear, and the two arrows, up to the steps' end.
		constexpr float widths[] = {37.0f, 37.0f, 37.0f, 19.0f, 19.0f};
		auto x = stepsRight() - 5 * 3.0f;
		for(const auto w : widths)
			x -= w;
		for(int i = 0; i < _index; ++i)
			x += widths[i] + 3.0f;
		return {x + 3.0f, toolsTop() + 4.0f, widths[_index], g_tools - 8.0f};
	}

	SequencerModel::Rect SequencerModel::scopeButton() const
	{
		return {copyButton().x - 65.0f, toolsTop() + 4.0f, 60.0f, g_tools - 8.0f};
	}

	SequencerModel::Rect SequencerModel::markCell(const int _row, const int _step) const
	{
		return {stepX(_step) + 1.0f, marksTop() + g_markRow * static_cast<float>(_row) + 1.5f,
			std::max(1.0f, stepWidth() - 3.0f), g_markRow - 3.0f};
	}

	SequencerModel::Rect SequencerModel::markAllRect(const int _row) const
	{
		if(hasNotes())
			return {};
		return {148.0f, marksTop() + g_markRow * static_cast<float>(_row) + 1.0f, 34.0f, g_markRow - 2.0f};
	}

	bool SequencerModel::mark(const int _track, const int _step, const md::RamFlag _flag) const
	{
		if(!hasView() || _step < 0 || _step >= 64 || _track < 0 || _track >= m_tracks)
			return false;
		const auto bit = 1ull << _step;
		if(hasNotes())
		{
			const auto block = _flag == md::RamFlag::Slide ? md::RamMmTrig::Slide : md::RamMmTrig::Swing;
			if(_flag == md::RamFlag::Accent)
				return false;
			return (m_view.mmTrigs[static_cast<size_t>(block)][static_cast<size_t>(_track)] & bit) != 0;
		}
		return (md::effectiveFlags(m_view, _flag, _track) & bit) != 0;
	}

	bool SequencerModel::markAll(const md::RamFlag _flag) const
	{
		return hasView() && !hasNotes() && (m_view.flagsAllOn >> static_cast<int>(_flag) & 1) != 0;
	}

	md::RamEdit SequencerModel::markEdit(const int _track, const int _step, const md::RamFlag _flag, const bool _on) const
	{
		md::RamEdit e;
		e.pattern = static_cast<uint8_t>(m_view.pattern);
		e.step = static_cast<uint8_t>(_step);
		e.on = _on;
		if(hasNotes())
		{
			e.kind = md::RamEdit::Kind::MmTrig;
			e.track = static_cast<uint8_t>(_track);
			e.param = static_cast<uint8_t>(_flag == md::RamFlag::Slide ? md::RamMmTrig::Slide : md::RamMmTrig::Swing);
			return e;
		}
		e.kind = md::RamEdit::Kind::Flag;
		e.param = static_cast<uint8_t>(_flag);
		e.track = _track < 0 || markAll(_flag) ? md::RamEdit::g_allTracks : static_cast<uint8_t>(_track);
		return e;
	}

	md::RamEdit SequencerModel::markAllEdit(const md::RamFlag _flag, const bool _on) const
	{
		md::RamEdit e;
		e.kind = md::RamEdit::Kind::FlagAll;
		e.pattern = static_cast<uint8_t>(m_view.pattern);
		e.param = static_cast<uint8_t>(_flag);
		e.on = _on;
		return e;
	}

	void SequencerModel::layoutNotes(const bool _anew)
	{
		if(!hasNotes())
			return;
		// The notes and two more each way, in the middle. Kept as it is while the notes stay inside, so that nothing
		// moves under a drag.
		int lo = 128, hi = -1;
		for(int s = 0; s < steps(); ++s)
		{
			if(const auto n = note(m_track, s); n >= 0)
			{
				lo = std::min(lo, n);
				hi = std::max(hi, n);
			}
		}
		if(hi < 0)
			lo = hi = g_defaultNote;
		if(_anew)
			m_notesScrolled = false;
		else if(m_notesScrolled || (lo >= noteLow() && hi <= noteHigh()))
			return;
		const auto span = std::clamp(hi - lo + 5, g_noteSpan, g_noteSpanMax);
		m_noteSpan = span;
		m_noteLow = std::clamp((lo + hi - span + 1) / 2, 0, 128 - span);
	}

	void SequencerModel::scrollNotes(const int _notes)
	{
		m_notesScrolled = true;
		m_noteLow = std::clamp(m_noteLow + _notes, 0, 128 - m_noteSpan);
	}

	float SequencerModel::noteY(const int _note) const
	{
		return notesTop() + static_cast<float>(noteHigh() - _note) * semitone();
	}

	int SequencerModel::noteAt(const float _y) const
	{
		return std::clamp(noteHigh() - static_cast<int>(std::floor((_y - notesTop()) / semitone())), noteLow(),
			noteHigh());
	}

	SequencerModel::Rect SequencerModel::noteRect(const int _step) const
	{
		const auto n = note(m_track, _step);
		if(n < noteLow() || n > noteHigh() || n < 0 || !visible(_step))
			return {};
		return {stepX(_step) + 1.0f, noteY(n) + 0.5f, std::max(1.0f, stepWidth() - 2.0f), semitone() - 1.0f};
	}

	float SequencerModel::laneValueY(const int _value) const
	{
		return laneTop() + laneHeight() - static_cast<float>(_value) / g_maxValue * laneTravel();
	}

	int SequencerModel::laneValueAt(const float _y) const
	{
		const auto v = (laneTop() + laneHeight() - _y) / laneTravel() * g_maxValue;
		return std::clamp(static_cast<int>(std::lround(v)), 0, static_cast<int>(g_maxValue));
	}

	// The column

	SequencerModel::Rect SequencerModel::machineTitle() const
	{
		return {columnX(), g_topBar + g_strip + 6.0f, 146.0f, 24.0f};
	}

	SequencerModel::Rect SequencerModel::kitSwitch() const
	{
		return {columnX() + columnWidth() - 126.0f, g_topBar + g_strip + 7.0f, 44.0f, 21.0f};
	}

	SequencerModel::Rect SequencerModel::trigsSwitch() const
	{
		const auto kit = kitSwitch();
		return {kit.right(), kit.y, 82.0f, kit.h};
	}

	void SequencerModel::showGroupPage(const int _page)
	{
		m_groupPage = std::clamp(_page, 0, groupPages() - 1);
	}

	std::string SequencerModel::groupPageName(const int _page) const
	{
		return _page == 0 ? "Synth \xc2\xb7 Amp \xc2\xb7 Filter" : "Effects \xc2\xb7 LFO 1\xe2\x80\x93" "3";
	}

	SequencerModel::Rect SequencerModel::groupPageRect(const int _page) const
	{
		if(groupPages() < 2)
			return {};
		return {columnX() + static_cast<float>(_page) * (g_sliderWidth + g_sliderGap), g_topBar + g_strip + 64.0f,
			g_sliderWidth, 19.0f};
	}

	std::vector<int> SequencerModel::shownGroups() const
	{
		if(!hasNotes())
			return {0, 1, 2};
		return m_groupPage == 0 ? std::vector<int>{0, 1, 2} : std::vector<int>{3, 4, 5, 6};
	}

	namespace
	{
		constexpr float g_groupTitle = 18.0f;
		constexpr float g_groupSpace = 6.0f;

		// Where the groups start, and from one row of sliders to the next, so that they fill the column.
		struct GroupLayout
		{
			float top = 0;
			float pitch = 0;
			float height() const { return g_groupTitle + 4 * pitch + g_groupSpace; }
		};

		GroupLayout groupLayout(const SequencerModel& _model)
		{
			GroupLayout l;
			l.top = SequencerModel::g_topBar + SequencerModel::g_strip + (_model.groupPages() > 1 ? 88.0f : 62.0f);
			const auto count = static_cast<float>(_model.shownGroups().size());
			const auto room = _model.height() - l.top - 2.0f;
			l.pitch = std::min(27.0f, (room / count - g_groupTitle - g_groupSpace) / 4);
			return l;
		}
	}

	SequencerModel::Rect SequencerModel::groupTitle(const int _group) const
	{
		const auto shown = shownGroups();
		const auto it = std::find(shown.begin(), shown.end(), _group);
		if(it == shown.end())
			return {};
		const auto l = groupLayout(*this);
		return {columnX(), l.top + static_cast<float>(it - shown.begin()) * l.height(), columnWidth(), g_groupTitle};
	}

	SequencerModel::Rect SequencerModel::sliderRect(const int _param) const
	{
		if(_param == levelParam())
			return {columnX(), g_topBar + g_strip + 35.0f, columnWidth(), 22.0f};
		if(_param < 0 || label(m_track, _param).empty())
			return {};
		const auto title = groupTitle(_param / g_groupSize);
		if(title.empty())
			return {};
		const auto pitch = groupLayout(*this).pitch;
		const auto i = _param % g_groupSize;
		return {title.x + static_cast<float>(i % g_slidersPerRow) * (g_sliderWidth + g_sliderGap),
			title.bottom() + static_cast<float>(i / g_slidersPerRow) * pitch, g_sliderWidth, std::min(22.0f, pitch - 3.0f)};
	}

	SequencerModel::Rect SequencerModel::viewTab(const ViewTab _tab) const
	{
		const auto all = viewTabs();
		const auto w = all.w / static_cast<float>(viewTabCount());
		// In the order of the panel's keys: SAMPLES, where there is one, before MIXER.
		auto place = static_cast<int>(_tab);
		if(viewTabCount() > static_cast<int>(ViewTab::Samples))
			place = _tab == ViewTab::Mixer ? 3 : _tab == ViewTab::Samples ? 2 : place;
		return {all.x + static_cast<float>(place) * w + 1.0f, all.y + 1.0f, w - 2.0f, all.h - 2.0f};
	}

	SequencerModel::Hit SequencerModel::hitTest(const float _x, const float _y) const
	{
		Hit hit;
		if(m_menu)
		{
			Rect r;
			const auto columns = menuLayout(r);
			if(!r.contains(_x, _y))
			{
				hit.kind = HitKind::MenuOutside;
				return hit;
			}
			hit.kind = HitKind::MenuInside;
			hit.track = m_track;
			// A column's heading only names it.
			for(const auto& c : columns)
			{
				for(const auto& item : c.items)
				{
					if(!item.row.contains(_x, _y))
						continue;
					hit.kind = HitKind::MenuToggle;
					hit.param = item.param;
					return hit;
				}
			}
			return hit;
		}
		if(m_machinesTrack >= 0)
			return machinesHit(_x, _y);
		if(m_scales)
			return scalesHit(_x, _y);
		if(_y < g_topBar)
			return topBarHit(_x, _y);
		if(_y < g_topBar + g_strip)
			return stripHit(_x, _y);
		if(_y >= m_height || !hasView())
			return hit;
		if(_x >= timelineWidth())
			return columnHit(_x, _y);
		if(_y < rowsTop())
		{
			if(followButton().contains(_x, _y))
				hit.kind = HitKind::Follow;
			for(int p = 0; p < stepPages() && stepPages() > 1; ++p)
			{
				if(!stepPageRect(p).contains(_x, _y))
					continue;
				hit.kind = HitKind::StepPage;
				hit.param = p;
			}
			return hit;
		}
		return _y < rowsBottom() ? rowHit(_x, _y) : toolsHit(_x, _y);
	}

	SequencerModel::Hit SequencerModel::topBarHit(const float _x, const float _y) const
	{
		const auto on = [&](const Rect& _r) { return _r.contains(_x, _y); };
		Hit hit;
		if(on(playButton()))
			hit.kind = HitKind::PlayButton;
		else if(on(viewTab(ViewTab::Panel)))
			hit.kind = HitKind::PanelButton;
		else if(on(viewTab(ViewTab::Mixer)))
			hit.kind = HitKind::MixerButton;
		else if(viewTabCount() > static_cast<int>(ViewTab::Samples) && on(viewTab(ViewTab::Samples)))
			hit.kind = HitKind::SamplesButton;
		else if(on(undoButton()))
			hit.kind = HitKind::UndoButton;
		else if(on(redoButton()))
			hit.kind = HitKind::RedoButton;
		else if(!hasView())
			return hit;
		else if(on(lengthBox()))
			hit.kind = HitKind::Length;
		else if(on(speedBox()))
			hit.kind = HitKind::Speed;
		else if(on(swingBox()))
			hit.kind = HitKind::Swing;
		else if(on(accentBox()))
			hit.kind = HitKind::Accent;
		else if(on(tempoBox()))
			hit.kind = HitKind::Tempo;
		return hit;
	}

	SequencerModel::Hit SequencerModel::stripHit(const float _x, const float _y) const
	{
		Hit hit;
		for(int b = 0; b < g_patterns / g_patternColumns; ++b)
		{
			if(!bankRect(b).contains(_x, _y))
				continue;
			hit.kind = HitKind::Bank;
			hit.param = b;
			return hit;
		}
		for(int p = m_bank * g_patternColumns; p < (m_bank + 1) * g_patternColumns; ++p)
		{
			const auto c = patternCell(p);
			if(!c.contains(_x, _y))
				continue;
			hit.kind = _x < c.x + g_patternLaunch ? HitKind::PatternLaunch : HitKind::PatternCell;
			hit.pattern = p;
			return hit;
		}
		return hit;
	}

	SequencerModel::Hit SequencerModel::columnHit(const float _x, const float _y) const
	{
		Hit hit;
		hit.track = m_track;
		if(machineTitle().contains(_x, _y))
			hit.kind = HitKind::Machine;
		else if(kitSwitch().contains(_x, _y))
			hit.kind = HitKind::KitSwitch;
		else if(trigsSwitch().contains(_x, _y))
			hit.kind = HitKind::TrigsSwitch;
		else if(sliderRect(levelParam()).contains(_x, _y))
		{
			hit.kind = HitKind::Slider;
			hit.param = levelParam();
		}
		if(hit.kind != HitKind::None)
			return hit;
		for(int p = 0; p < groupPages(); ++p)
		{
			if(!groupPageRect(p).contains(_x, _y))
				continue;
			hit.kind = HitKind::GroupPage;
			hit.param = p;
			return hit;
		}
		for(const auto g : shownGroups())
		{
			for(const auto p : slots(m_track, g))
			{
				if(!sliderRect(p).contains(_x, _y))
					continue;
				hit.kind = HitKind::Slider;
				hit.param = p;
				return hit;
			}
		}
		return {};
	}

	SequencerModel::Hit SequencerModel::rowHit(const float _x, const float _y) const
	{
		Hit hit;
		hit.track = std::clamp(static_cast<int>((_y - rowsTop()) / rowHeight()), 0, m_tracks - 1);
		if(_x >= g_gutter && _x < stepX(endStep()))
		{
			hit.kind = HitKind::Cell;
			hit.step = stepAt(_x);
		}
		else if(_x >= g_gutter)
			return {};
		else if(muteRect(hit.track).contains(_x, _y))
			hit.kind = HitKind::Mute;
		else if(soloRect(hit.track).contains(_x, _y))
			hit.kind = HitKind::Solo;
		else if(machineArrow(hit.track).contains(_x, _y))
			hit.kind = HitKind::Machine;
		else
			hit.kind = HitKind::Name;
		return hit;
	}

	SequencerModel::Hit SequencerModel::toolsHit(const float _x, const float _y) const
	{
		// The buttons under the tracks, the marks, the notes and the lane: the current track's.
		Hit hit;
		hit.track = m_track;
		const auto inSteps = _x >= g_gutter && _x < stepX(endStep());
		if(_y < marksTop())
		{
			const std::pair<Rect, HitKind> buttons[] = {{scopeButton(), HitKind::Scope}, {copyButton(), HitKind::Copy},
				{pasteButton(), HitKind::Paste}, {clearButton(), HitKind::Clear}, {earlierButton(), HitKind::Earlier},
				{laterButton(), HitKind::Later}, {laneMenuButton(), HitKind::LaneMenu}};
			for(const auto& b : buttons)
				if(b.first.contains(_x, _y))
					hit.kind = b.second;
			for(const auto& c : chips())
			{
				if(!c.rect.contains(_x, _y))
					continue;
				hit.kind = HitKind::Chip;
				hit.param = c.param;
			}
			return hit.kind == HitKind::None ? Hit{} : hit;
		}
		if(_y < marksTop() + g_markRow * static_cast<float>(markRows()))
		{
			const auto row = std::clamp(static_cast<int>((_y - marksTop()) / g_markRow), 0, markRows() - 1);
			hit.param = static_cast<int>(markFlag(row));
			if(inSteps)
			{
				hit.kind = HitKind::Mark;
				hit.step = stepAt(_x);
				return hit;
			}
			if(!markAllRect(row).contains(_x, _y))
				return {};
			hit.kind = HitKind::MarkAll;
			return hit;
		}
		if(hasNotes() && !inSteps)
		{
			if(scaleButton().contains(_x, _y))
				hit.kind = HitKind::ScaleButton;
			else if(scaleLockButton().contains(_x, _y))
				hit.kind = HitKind::ScaleLock;
			else if(fitScaleButton().contains(_x, _y))
				hit.kind = HitKind::FitScale;
			for(const auto shift : {12, -12, 1, -1})
			{
				if(!noteShiftButton(shift).contains(_x, _y))
					continue;
				hit.kind = HitKind::NoteShift;
				hit.param = shift;
			}
			return hit.kind == HitKind::None ? Hit{} : hit;
		}
		if(!inSteps)
			return {};
		hit.step = stepAt(_x);
		if(hasNotes() && _y >= notesTop() && _y < notesTop() + notesHeight())
		{
			hit.kind = HitKind::Note;
			// Off the step's own note, the row that a click would take.
			hit.param = noteAt(_y);
			if(hit.param != note(m_track, hit.step))
				hit.param = snapNote(hit.param);
			return hit;
		}
		if(_y < laneTop() || !trig(m_track, hit.step))
			return {};
		hit.kind = HitKind::Lane;
		hit.param = param();
		return hit;
	}

	// Undo

	SequencerModel::StepState SequencerModel::stepState(const int _track, const int _step) const
	{
		StepState s;
		if(_step < 0 || _step >= 64)
			return s;
		// Track -1: the MD's pattern-wide marks.
		const auto bit = 1ull << _step;
		for(int f = 0; f < 3; ++f)
		{
			const auto flag = static_cast<md::RamFlag>(f);
			bool on;
			if(_track < 0)
				on = (m_view.flagsAll[static_cast<size_t>(f)] & bit) != 0;
			else if(hasNotes())
				on = flag != md::RamFlag::Accent && (m_view.mmTrigs[static_cast<size_t>(flag == md::RamFlag::Slide
					? md::RamMmTrig::Slide : md::RamMmTrig::Swing)][static_cast<size_t>(_track)] & bit) != 0;
			else
				on = (m_view.flags[static_cast<size_t>(f)][static_cast<size_t>(_track)] & bit) != 0;
			if(on)
				s.marks |= static_cast<uint8_t>(1 << f);
		}
		if(_track < 0)
			return s;
		s.trig = trig(_track, _step);
		if(s.trig && hasNotes())
			s.note = note(_track, _step);
		for(int r = 0; r < m_view.rowCount; ++r)
		{
			const auto& row = m_view.rows[static_cast<size_t>(r)];
			const auto v = row.values[static_cast<size_t>(_step)];
			if(row.track == _track && v != g_none)
				s.locks.emplace_back(row.param, v);
		}
		std::sort(s.locks.begin(), s.locks.end());
		return s;
	}

	void SequencerModel::recordEdit(const md::RamEdit& _edit)
	{
		using Kind = md::RamEdit::Kind;
		const auto mmMark = _edit.kind == Kind::MmTrig
			&& (_edit.param == static_cast<uint8_t>(md::RamMmTrig::Slide)
				|| _edit.param == static_cast<uint8_t>(md::RamMmTrig::Swing));
		if(!hasView() || _edit.pattern != m_view.pattern || (_edit.kind != Kind::Trig && _edit.kind != Kind::Lock
			&& _edit.kind != Kind::Unlock && _edit.kind != Kind::Flag && !mmMark))
			return;
		if(!m_change)
			m_change = Change{m_view.pattern, {}, {}};
		const int track = _edit.track == md::RamEdit::g_allTracks ? -1 : _edit.track;
		const int step = _edit.step;
		auto& steps = m_change->steps;
		auto it = std::find_if(steps.begin(), steps.end(), [&](const StepChange& _c)
		{
			return _c.track == track && _c.step == step;
		});
		if(it == steps.end())
		{
			// The first edit of the gesture here: what the step was, as the board last saw it.
			const auto before = stepState(track, step);
			steps.push_back({track, step, before, before});
			it = steps.end() - 1;
		}
		// What the step becomes, as the machine does it: a trig taken away takes its locks, and a lock needs a trig.
		auto& after = it->after;
		const auto param = _edit.param;
		const auto lockAt = std::find_if(after.locks.begin(), after.locks.end(), [&](const std::pair<uint8_t, uint8_t>& _l)
		{
			return _l.first == param;
		});
		switch(_edit.kind)
		{
		case md::RamEdit::Kind::Trig:
			if(!_edit.on)
			{
				const auto marks = after.marks;
				after = {};
				after.marks = marks;
			}
			else
			{
				after.trig = true;
				if(hasNotes())
					after.note = _edit.note;
			}
			break;
		case md::RamEdit::Kind::Lock:
			if(!after.trig)
				break;
			if(lockAt != after.locks.end())
				lockAt->second = _edit.value;
			else
			{
				after.locks.emplace_back(param, _edit.value);
				std::sort(after.locks.begin(), after.locks.end());
			}
			break;
		case md::RamEdit::Kind::Unlock:
			if(lockAt != after.locks.end())
				after.locks.erase(lockAt);
			break;
		case md::RamEdit::Kind::Flag:
		case md::RamEdit::Kind::MmTrig:
		{
			auto f = static_cast<int>(_edit.param);
			if(_edit.kind == md::RamEdit::Kind::MmTrig)
				f = _edit.param == static_cast<uint8_t>(md::RamMmTrig::Slide) ? 1 : 2;
			if(_edit.on)
				after.marks |= static_cast<uint8_t>(1 << f);
			else
				after.marks &= static_cast<uint8_t>(~(1 << f));
			break;
		}
		default:
			break;
		}
	}

	void SequencerModel::recordKit(const int _track, const int _param, const int _value)
	{
		if(!hasView())
			return;
		if(!m_change)
			m_change = Change{m_view.pattern, {}, {}};
		auto& kits = m_change->kits;
		const auto it = std::find_if(kits.begin(), kits.end(), [&](const KitChange& _k)
		{
			return _k.track == _track && _k.param == _param;
		});
		if(it == kits.end())
			kits.push_back({_track, _param, base(_track, _param), _value});
		else
			it->after = _value;
	}

	void SequencerModel::endChange()
	{
		if(!m_change)
			return;
		auto change = std::move(*m_change);
		m_change.reset();
		// What the gesture left as it was is no step of its own.
		auto& steps = change.steps;
		steps.erase(std::remove_if(steps.begin(), steps.end(), [](const StepChange& _c) { return _c.before == _c.after; }),
			steps.end());
		auto& kits = change.kits;
		kits.erase(std::remove_if(kits.begin(), kits.end(), [](const KitChange& _k)
		{
			return _k.before == _k.after || _k.before < 0;
		}), kits.end());
		if(steps.empty() && kits.empty())
			return;
		m_undo.push_back(std::move(change));
		if(m_undo.size() > g_undoDepth)
			m_undo.erase(m_undo.begin());
		m_redo.clear();
	}

	bool SequencerModel::canUndo() const
	{
		return hasView() && !m_undo.empty() && m_undo.back().pattern == m_view.pattern;
	}

	bool SequencerModel::canRedo() const
	{
		return hasView() && !m_redo.empty() && m_redo.back().pattern == m_view.pattern;
	}

	SequencerModel::Restore SequencerModel::undo()
	{
		endChange();
		if(!canUndo())
			return {};
		auto change = std::move(m_undo.back());
		m_undo.pop_back();
		auto out = restore(change, true);
		m_redo.push_back(std::move(change));
		return out;
	}

	SequencerModel::Restore SequencerModel::redo()
	{
		endChange();
		if(!canRedo())
			return {};
		auto change = std::move(m_redo.back());
		m_redo.pop_back();
		auto out = restore(change, false);
		m_undo.push_back(std::move(change));
		return out;
	}

	SequencerModel::Restore SequencerModel::restore(const Change& _change, const bool _undo) const
	{
		// From the step's state after (or before) to the other, by the edits the board sends anyway. They go from the
		// state kept, not from what the board shows, which may not have caught up with the last undo yet.
		Restore out;
		for(const auto& c : _change.steps)
		{
			const auto& from = _undo ? c.after : c.before;
			const auto& to = _undo ? c.before : c.after;
			md::RamEdit edit;
			edit.pattern = static_cast<uint8_t>(_change.pattern);
			edit.track = static_cast<uint8_t>(c.track);
			edit.step = static_cast<uint8_t>(c.step);
			for(int f = 0; f < 3; ++f)
			{
				const auto on = (to.marks >> f & 1) != 0;
				if(((from.marks >> f & 1) != 0) == on)
					continue;
				auto m = markEdit(c.track, c.step, static_cast<md::RamFlag>(f), on);
				m.pattern = edit.pattern;
				if(!hasNotes())
					m.track = c.track < 0 ? md::RamEdit::g_allTracks : static_cast<uint8_t>(c.track);
				out.edits.push_back(m);
			}
			if(c.track < 0)
				continue;
			if(!to.trig)
			{
				if(from.trig)
				{
					edit.kind = md::RamEdit::Kind::Trig;
					edit.on = false;
					out.edits.push_back(edit);
				}
				continue;
			}
			if(!from.trig || from.note != to.note)
			{
				edit.kind = md::RamEdit::Kind::Trig;
				edit.on = true;
				edit.note = static_cast<uint8_t>(to.note >= 0 ? to.note : g_defaultNote);
				out.edits.push_back(edit);
			}
			const auto value = [](const StepState& _s, const uint8_t _param) -> int
			{
				for(const auto& l : _s.locks)
					if(l.first == _param)
						return l.second;
				return -1;
			};
			for(const auto& l : to.locks)
			{
				if(from.trig && value(from, l.first) == l.second)
					continue;
				edit.kind = md::RamEdit::Kind::Lock;
				edit.param = l.first;
				edit.value = l.second;
				out.edits.push_back(edit);
			}
			if(!from.trig)
				continue;
			for(const auto& l : from.locks)
			{
				if(value(to, l.first) >= 0)
					continue;
				edit.kind = md::RamEdit::Kind::Unlock;
				edit.param = l.first;
				out.edits.push_back(edit);
			}
		}
		for(const auto& k : _change.kits)
			out.kits.push_back({k.track, k.param, _undo ? k.before : k.after});
		return out;
	}

	// Copy, paste and moving

	std::optional<std::vector<md::RamEdit>> SequencerModel::placeEdits(const std::vector<Placed>& _place,
		const std::vector<Trig>& _clear, const bool _swingStays) const
	{
		constexpr uint8_t swing = 1 << static_cast<int>(md::RamFlag::Swing);
		Change change;
		change.pattern = m_view.pattern;
		const auto at = [&](const int _track, const int _step) -> StepChange&
		{
			for(auto& c : change.steps)
				if(c.track == _track && c.step == _step)
					return c;
			const auto now = stepState(_track, _step);
			change.steps.push_back({_track, _step, now, now});
			return change.steps.back();
		};
		for(const auto& c : _clear)
		{
			auto& change = at(c.track, c.step);
			change.after = {};
			if(_swingStays)
				change.after.marks = change.before.marks & swing;
		}
		for(const auto& p : _place)
		{
			if(p.track < 0 || p.track >= m_tracks || p.step < 0 || p.step >= steps() || !p.state.trig)
				continue;
			auto& to = at(p.track, p.step);
			auto& after = to.after;
			after = p.state;
			if(_swingStays)
				after.marks = static_cast<uint8_t>((after.marks & ~swing) | (to.before.marks & swing));
			if(!hasNotes())
				after.note = -1;
			else
				after.marks &= static_cast<uint8_t>(~1);
			// Locks on knobs the track's machine does not have stay behind.
			after.locks.erase(std::remove_if(after.locks.begin(), after.locks.end(),
				[&](const std::pair<uint8_t, uint8_t>& _l) { return label(p.track, _l.first).empty(); }), after.locks.end());
		}

		// A parameter locked on a track for the first time takes a lock row of its own.
		std::vector<std::pair<int, int>> rows;
		for(int r = 0; r < m_view.rowCount; ++r)
			rows.emplace_back(m_view.rows[static_cast<size_t>(r)].track, m_view.rows[static_cast<size_t>(r)].param);
		const auto used = static_cast<int>(rows.size());
		for(const auto& c : change.steps)
		{
			for(const auto& l : c.after.locks)
			{
				const std::pair<int, int> row{c.track, l.first};
				if(std::find(rows.begin(), rows.end(), row) == rows.end())
					rows.push_back(row);
			}
		}
		if(static_cast<int>(rows.size()) > used && static_cast<int>(rows.size()) > m_layout.lockRows)
			return std::nullopt;
		return restore(change, false).edits;
	}

	std::string SequencerModel::scopeName() const
	{
		switch(scope())
		{
		case Scope::Trigs:
			return std::to_string(m_picked.size()) + (m_picked.size() == 1 ? " trig" : " trigs");
		case Scope::Track:
			return "Track " + panelName(m_track);
		case Scope::Pattern:
			return "Pattern";
		}
		return {};
	}

	void SequencerModel::toggleScope()
	{
		if(scope() == Scope::Trigs)
			clearSelection();
		else
			m_wholePattern = !m_wholePattern;
	}

	std::vector<SequencerModel::Trig> SequencerModel::scopeTrigs() const
	{
		if(scope() == Scope::Trigs)
			return m_picked;
		std::vector<Trig> out;
		for(int t = 0; t < m_tracks; ++t)
			for(int s = 0; s < steps() && (m_wholePattern || t == m_track); ++s)
				if(trig(t, s))
					out.push_back({t, s});
		return out;
	}

	void SequencerModel::setCursor(const int _track, const int _step)
	{
		if(_track >= 0 && _track < m_tracks && _step >= 0 && _step < steps())
			m_cursor = Trig{_track, _step};
	}

	bool SequencerModel::copy()
	{
		if(!hasView())
			return false;
		if(scope() == Scope::Trigs)
			return copySelection();
		m_clipboard.clear();
		m_clipboardScope = scope();
		for(const auto& t : scopeTrigs())
			m_clipboard.push_back({m_wholePattern ? t.track : 0, t.step, stepState(t.track, t.step)});
		return true;
	}

	bool SequencerModel::copySelection()
	{
		if(m_picked.empty())
			return false;
		auto t0 = m_tracks, s0 = 64, s1 = 0;
		for(const auto& p : m_picked)
		{
			t0 = std::min(t0, p.track);
			s0 = std::min(s0, p.step);
			s1 = std::max(s1, p.step);
		}
		m_clipboard.clear();
		m_clipboardScope = Scope::Trigs;
		for(const auto& p : m_picked)
			m_clipboard.push_back({p.track - t0, p.step - s0, stepState(p.track, p.step)});
		const auto next = s0 + (s1 - s0 + 4) / 4 * 4;
		setCursor(t0, next < steps() ? next : s0);
		return true;
	}

	std::optional<std::vector<md::RamEdit>> SequencerModel::pasteEdits()
	{
		if(!m_clipboardScope || !hasView())
			return std::vector<md::RamEdit>{};
		if(*m_clipboardScope != Scope::Trigs)
		{
			const auto all = *m_clipboardScope == Scope::Pattern;
			std::vector<Placed> place;
			for(const auto& c : m_clipboard)
				place.push_back({all ? c.track : m_track, c.step, c.state});
			std::vector<Trig> clear;
			for(int t = 0; t < m_tracks; ++t)
				for(int s = 0; s < steps() && (all || t == m_track); ++s)
					if(trig(t, s))
						clear.push_back({t, s});
			auto edits = placeEdits(place, clear, true);
			if(edits)
				clearSelection();
			return edits;
		}
		if(!m_cursor)
			return std::vector<md::RamEdit>{};
		std::vector<Placed> place;
		std::vector<Trig> landed;
		auto width = 0;
		for(const auto& c : m_clipboard)
		{
			const Placed p{m_cursor->track + c.track, m_cursor->step + c.step, c.state};
			place.push_back(p);
			width = std::max(width, c.step + 1);
			if(p.track < m_tracks && p.step < steps())
				landed.push_back({p.track, p.step});
		}
		auto edits = placeEdits(place, {});
		if(!edits)
			return std::nullopt;
		clearSelection();
		m_pendingPick = landed;
		const auto next = m_cursor->step + (width + 3) / 4 * 4;
		if(next < steps())
			m_cursor->step = next;
		return edits;
	}

	std::vector<md::RamEdit> SequencerModel::clearEdits()
	{
		std::vector<md::RamEdit> edits;
		for(const auto& p : scopeTrigs())
			edits.push_back(trigEdit(p.track, p.step, false));
		clearSelection();
		return edits;
	}

	std::optional<std::vector<md::RamEdit>> SequencerModel::shiftEdits(const int _steps)
	{
		if(scope() == Scope::Trigs)
			return moveEdits(0, _steps, false);
		// Swing belongs to the places of the beat, not to the trigs: it stays.
		const auto trigs = scopeTrigs();
		const auto n = steps();
		std::vector<Placed> place;
		for(const auto& t : trigs)
			place.push_back({t.track, ((t.step + _steps) % n + n) % n, stepState(t.track, t.step)});
		return placeEdits(place, trigs, true);
	}

	void SequencerModel::clampMove(int& _tracks, int& _steps) const
	{
		if(m_picked.empty())
		{
			_tracks = _steps = 0;
			return;
		}
		auto t0 = m_tracks, t1 = -1, s0 = 64, s1 = -1;
		for(const auto& p : m_picked)
		{
			t0 = std::min(t0, p.track);
			t1 = std::max(t1, p.track);
			s0 = std::min(s0, p.step);
			s1 = std::max(s1, p.step);
		}
		_tracks = std::clamp(_tracks, -t0, m_tracks - 1 - t1);
		_steps = std::clamp(_steps, -s0, steps() - 1 - s1);
	}

	std::optional<std::vector<md::RamEdit>> SequencerModel::moveEdits(int _tracks, int _steps, const bool _copy)
	{
		clampMove(_tracks, _steps);
		if(_tracks == 0 && _steps == 0)
			return std::vector<md::RamEdit>{};
		std::vector<Placed> place;
		std::vector<Trig> landed;
		for(const auto& p : m_picked)
		{
			place.push_back({p.track + _tracks, p.step + _steps, stepState(p.track, p.step)});
			landed.push_back({p.track + _tracks, p.step + _steps});
		}
		auto edits = placeEdits(place, _copy ? std::vector<Trig>{} : m_picked);
		if(!edits)
			return std::nullopt;
		clearSelection();
		m_pendingPick = landed;
		m_cursor = landed.front();
		return edits;
	}

	// Patterns

	int SequencerModel::playStep() const
	{
		// Unknown, the machine's pattern is taken to be the one shown.
		if(!m_playing || (m_machinePattern >= 0 && (m_view.pattern != m_machinePattern || !m_follow)))
			return -1;
		return m_step;
	}

	void SequencerModel::setMachinePattern(const int _pattern)
	{
		if(_pattern == m_machinePattern || _pattern < 0 || _pattern >= g_patterns)
			return;
		// A cue is reached, or put aside by a pattern chosen on the machine.
		if(m_machinePattern >= 0)
			m_cued = -1;
		m_machinePattern = _pattern;
		if(_pattern == m_shownPattern)
			m_follow = true;
		if(m_follow)
		{
			m_shownPattern = _pattern;
			m_bank = _pattern / g_patternColumns;
		}
	}

	void SequencerModel::showPattern(const int _pattern)
	{
		if(_pattern < 0 || _pattern >= g_patterns)
			return;
		m_shownPattern = _pattern;
		m_follow = _pattern == m_machinePattern;
		m_bank = _pattern / g_patternColumns;
	}

	int SequencerModel::watchedPattern() const
	{
		return m_follow || m_shownPattern < 0 ? md::RamBridge::g_watchPlaying : m_shownPattern;
	}

	void SequencerModel::cue(const int _pattern)
	{
		if(_pattern < 0 || _pattern >= g_patterns)
			return;
		m_cued = _pattern == m_machinePattern ? -1 : _pattern;
	}

	void SequencerModel::showBank(const int _bank)
	{
		m_bank = std::clamp(_bank, 0, g_patterns / g_patternColumns - 1);
	}

	SequencerModel::Rect SequencerModel::bankRect(const int _bank) const
	{
		return {12.0f + 21.0f * static_cast<float>(_bank), g_topBar + 5.0f, 19.0f, 20.0f};
	}

	SequencerModel::Rect SequencerModel::patternCell(const int _pattern) const
	{
		if(_pattern < 0 || _pattern >= g_patterns || _pattern / g_patternColumns != m_bank)
			return {};
		return {g_gutter + 1.0f + 38.0f * static_cast<float>(_pattern % g_patternColumns), g_topBar + 5.0f, 36.0f, 20.0f};
	}

	SequencerModel::Rect SequencerModel::accentBox() const
	{
		if(hasNotes())
			return {};
		return {428.0f, 10.0f, 68.0f, 24.0f};
	}

	const char* SequencerModel::speedName(const int _speed)
	{
		static const char* const names[] = {"1x", "2x", "3/4x", "3/2x"};
		return _speed >= 0 && _speed < 4 ? names[_speed] : "1x";
	}

	int SequencerModel::accent() const
	{
		return hasView() ? (m_view.accentAmount * 15 + 63) / 127 : 0;
	}

	md::RamEdit SequencerModel::speedEdit(const int _speed) const
	{
		md::RamEdit edit;
		edit.kind = md::RamEdit::Kind::TempoMultiplier;
		edit.pattern = static_cast<uint8_t>(std::max(m_view.pattern, 0));
		edit.value = static_cast<uint8_t>(std::clamp(_speed, 0, speeds() - 1));
		return edit;
	}

	md::RamEdit SequencerModel::swingEdit(const int _percent) const
	{
		md::RamEdit edit;
		edit.kind = md::RamEdit::Kind::Swing;
		edit.pattern = static_cast<uint8_t>(std::max(m_view.pattern, 0));
		edit.value = static_cast<uint8_t>(std::clamp(_percent, 50, 80));
		return edit;
	}

	md::RamEdit SequencerModel::accentEdit(const int _level) const
	{
		md::RamEdit edit;
		edit.kind = md::RamEdit::Kind::AccentAmount;
		edit.pattern = static_cast<uint8_t>(std::max(m_view.pattern, 0));
		edit.value = md::RamBridge::mdAccentValue(std::clamp(_level, 0, 15));
		return edit;
	}

	void SequencerModel::openMachines(const int _track)
	{
		if(_track < 0 || _track >= m_tracks || !hasView())
			return;
		m_machinesTrack = _track;
		m_menu = false;
	}

	int SequencerModel::machineId(const int _track) const
	{
		if(!hasView() || _track < 0 || _track >= m_tracks)
			return -1;
		return m_view.kit.machines[static_cast<size_t>(_track)];
	}

	SequencerModel::Rect SequencerModel::machineArrow(const int _track) const
	{
		if(_track < 0 || _track >= m_tracks || !hasView())
			return {};
		return {92.0f, rowTop(_track) + (rowHeight() - 16.0f) / 2, 12.0f, 16.0f};
	}

	namespace
	{
		struct MachineName
		{
			int id;
			std::string label;
		};
		struct MachineGroup
		{
			const char* name;
			std::vector<MachineName> machines;
			int perRow;	// cells to a row; a number's cells are narrow
		};
		struct DrumMachine
		{
			int id;
			int row;	// in g_drumRows
			int column;	// in g_drumColumns
			const char* label;
		};

		// The MD's drums, by instrument and family; in a slot, a variant's own name.
		constexpr const char* g_drumRows[] = {"Bass drum", "Snare drum", "Tom", "Hihat", "Cymbal", "Clap", "Rim shot",
			"Cowbell", "Percussion"};
		constexpr std::pair<const char*, const char*> g_drumColumns[] = {{"TRX", "analog"}, {"EFM", "FM"},
			{"E12", "sampled"}, {"PI", "physical"}};
		const std::vector<DrumMachine>& drumMachines()
		{
			static const std::vector<DrumMachine> drums{
				{16, 0, 0, "BD"}, {28, 0, 0, "B2"}, {17, 1, 0, "SD"}, {18, 2, 0, "Tom"}, {27, 2, 0, "Congas"},
				{22, 3, 0, "Closed"}, {23, 3, 0, "Open"}, {24, 4, 0, "Cymbal"}, {19, 5, 0, "Clap"}, {20, 6, 0, "Rim"},
				{21, 7, 0, "Cowbell"}, {25, 8, 0, "Maracas"}, {26, 8, 0, "Claves"},
				{32, 0, 1, "BD"}, {33, 1, 1, "SD"}, {34, 2, 1, "Tom"}, {38, 3, 1, "Hihat"}, {39, 4, 1, "Cymbal"},
				{35, 5, 1, "Clap"}, {36, 6, 1, "Rim"}, {37, 7, 1, "Cowbell"},
				{48, 0, 2, "BD"}, {49, 1, 2, "SD"}, {59, 1, 2, "Brushed"}, {51, 2, 2, "Low"}, {50, 2, 2, "High"},
				{55, 3, 2, "Closed"}, {56, 3, 2, "Open"}, {57, 4, 2, "Ride"}, {58, 4, 2, "Crash"}, {52, 5, 2, "Clap"},
				{53, 6, 2, "Rim"}, {54, 7, 2, "Cowbell"}, {63, 8, 2, "Bongo"}, {60, 8, 2, "Tambourine"},
				{61, 8, 2, "Triangle"}, {62, 8, 2, "Shaker"},
				{64, 0, 3, "BD"}, {65, 1, 3, "SD"}, {66, 2, 3, "Tom"}, {72, 3, 3, "Hihat"}, {70, 4, 3, "Ride"},
				{71, 4, 3, "Crash"}, {69, 6, 3, "Rim"}, {68, 8, 3, "Maracas"}, {67, 8, 3, "Metallica"}};
			return drums;
		}

		std::vector<MachineName> numbered(const int _first, const int _count, const int _from = 1)
		{
			std::vector<MachineName> out;
			for(int i = 0; i < _count; ++i)
				out.push_back({_first + i, std::to_string(_from + i)});
			return out;
		}

		// The MD's other machines. Its table also has machines of later OSes (GND-SW, GND-PU, the NFX, TRX-S2,
		// INP-CA/CB) that 1.63 shows as an empty track: they are left out.
		const std::vector<MachineGroup>& mdOtherMachines()
		{
			static const std::vector<MachineGroup> groups = []
			{
				std::vector<MachineGroup> g;
				g.push_back({"Basic", {{0, "None"}, {1, "Sine"}, {2, "Noise"}, {3, "Impulse"}}, 6});
				g.push_back({"Inputs", {{80, "Gate A"}, {81, "Gate B"}, {82, "Follower A"}, {83, "Follower B"},
					{84, "Envelope A"}, {85, "Envelope B"}}, 6});
				g.push_back({"Control", {{112, "All"}, {113, "8 params"}, {120, "Echo"}, {121, "Reverb"}, {122, "EQ"},
					{123, "Dynamix"}}, 6});
				g.push_back({"MIDI", numbered(96, 16), 16});
				auto rom = numbered(128, 32);
				const auto more = numbered(176, 16, 33);
				rom.insert(rom.end(), more.begin(), more.end());
				g.push_back({"ROM", rom, 16});
				g.push_back({"RAM", {{160, "Rec 1"}, {161, "Rec 2"}, {164, "Rec 3"}, {165, "Rec 4"}, {162, "Play 1"},
					{163, "Play 2"}, {166, "Play 3"}, {167, "Play 4"}}, 4});
				return g;
			}();
			return groups;
		}

		const std::vector<MachineGroup>& mmMachines()
		{
			static const std::vector<MachineGroup> groups{
				{"Ground", {{0, "Ground"}, {1, "Sine"}, {2, "Noise"}}, 4},
				{"SID", {{3, "6581"}}, 4},
				{"Superwave", {{4, "Saw"}, {5, "Pulse"}, {14, "Ensemble"}}, 4},
				{"DigiPro", {{6, "Wave"}, {7, "Beat box"}, {32, "Double draw"}, {33, "Ensemble"}}, 4},
				{"FM+", {{8, "Static"}, {9, "Parallel"}, {10, "Dynamic"}}, 4},
				{"Voice", {{11, "VO-6"}}, 4},
				{"Effects", {{12, "Thru"}, {13, "Reverb"}, {15, "Chorus"}, {16, "Dynamix"}, {17, "Ring mod"},
					{18, "Phaser"}, {19, "Flanger"}}, 4}};
			return groups;
		}

		constexpr float g_machineLine = SequencerModel::g_patternCellHeight + SequencerModel::g_patternGap;
	}

	std::vector<SequencerModel::MachineCell> SequencerModel::machineLayout(Rect& _rect,
		std::vector<MachineHeading>* _headings) const
	{
		// Laid out from (0, 0), then moved to the menu's place.
		std::vector<MachineCell> out;
		std::vector<MachineHeading> headings;
		const auto add = [&](const int _id, const std::string& _label, const Rect& _r)
		{
			const auto* info = findMachine(m_model, static_cast<uint16_t>(_id));
			if(!info)
				return;
			const std::string name = info->name;
			const auto dash = name.find('-');
			MachineCell c;
			c.id = _id;
			c.family = dash == std::string::npos ? name : name.substr(0, dash);
			c.name = dash == std::string::npos ? std::string() : name.substr(dash + 1);
			c.label = _label;
			c.rect = _r;
			out.push_back(c);
		};
		constexpr float gap = g_patternGap;
		constexpr float cellHeight = g_patternCellHeight;

		// Groups: a name, then its machines, so many to a row, in cells that share the width.
		const auto groups = [&](const std::vector<MachineGroup>& _groups, const float _x, const float _y,
			const float _label, const float _width)
		{
			auto y = _y;
			for(const auto& g : _groups)
			{
				headings.push_back({g.name, {}, {_x, y, _label, cellHeight}, false});
				const auto cellWidth = (_width - _label - gap * static_cast<float>(g.perRow - 1))
					/ static_cast<float>(g.perRow);
				for(size_t i = 0; i < g.machines.size(); ++i)
				{
					const auto col = static_cast<int>(i) % g.perRow;
					if(i > 0 && col == 0)
						y += g_machineLine;
					add(g.machines[i].id, g.machines[i].label,
						{_x + _label + static_cast<float>(col) * (cellWidth + gap), y, cellWidth, cellHeight});
				}
				y += g_machineLine;
			}
			return y - gap;
		};

		const auto top = g_menuPad + g_menuTitle;
		float width = 0;
		float height = 0;
		if(m_model == md::MachineModel::Machinedrum)
		{
			// The drums: a row for each instrument, a column for each family, a slot's machines sharing it two to
			// a line; a single one takes the slot's width.
			constexpr float label = 76.0f;
			constexpr float cell = 56.0f;
			constexpr float column = 2 * cell + gap;
			constexpr float columnGap = 10.0f;
			constexpr float header = 18.0f;
			const auto& drums = drumMachines();
			constexpr int rows = static_cast<int>(std::size(g_drumRows));
			constexpr int columns = static_cast<int>(std::size(g_drumColumns));
			const auto x0 = g_menuPad;
			for(int c = 0; c < columns; ++c)
			{
				headings.push_back({g_drumColumns[c].first, g_drumColumns[c].second,
					{x0 + label + static_cast<float>(c) * (column + columnGap), top, column, header}, true});
			}
			auto y = top + header;
			for(int r = 0; r < rows; ++r)
			{
				int lines = 1;
				for(int c = 0; c < columns; ++c)
				{
					std::vector<const DrumMachine*> slot;
					for(const auto& d : drums)
						if(d.row == r && d.column == c)
							slot.push_back(&d);
					lines = std::max(lines, (static_cast<int>(slot.size()) + 1) / 2);
					const auto cx = x0 + label + static_cast<float>(c) * (column + columnGap);
					for(size_t i = 0; i < slot.size(); ++i)
					{
						const auto single = slot.size() == 1;
						add(slot[i]->id, slot[i]->label, {cx + (single ? 0.0f : static_cast<float>(i % 2) * (cell + gap)),
							y + static_cast<float>(i / 2) * g_machineLine, single ? column : cell, cellHeight});
					}
				}
				headings.push_back({g_drumRows[r], {}, {x0, y, label, cellHeight}, false});
				y += static_cast<float>(lines) * g_machineLine;
			}
			const auto drumsWidth = label + static_cast<float>(columns) * column + static_cast<float>(columns - 1)
				* columnGap;
			const auto drumsBottom = y - gap;

			// The rest beside the drums, or under them on a narrow board.
			constexpr float otherWidth = 470.0f;
			constexpr float blockGap = 24.0f;
			const auto beside = 2 * g_menuPad + drumsWidth + blockGap + otherWidth <= m_width - 16.0f;
			const auto ox = beside ? x0 + drumsWidth + blockGap : x0;
			const auto oy = beside ? top + header : drumsBottom + 14.0f;
			const auto otherBottom = groups(mdOtherMachines(), ox, oy, 60.0f, beside ? otherWidth : drumsWidth);
			width = 2 * g_menuPad + (beside ? drumsWidth + blockGap + otherWidth : drumsWidth);
			height = std::max(drumsBottom, otherBottom) + g_menuPad;
		}
		else
		{
			constexpr float w = 80.0f + 4 * 92.0f - g_patternGap;
			width = 2 * g_menuPad + w;
			height = groups(mmMachines(), g_menuPad, top, 80.0f, w) + g_menuPad;
		}

		// Under the track's row, kept on the board.
		const auto t = std::max(m_machinesTrack, 0);
		auto menuTop = rowTop(t) + rowHeight();
		if(menuTop + height > m_height - 8.0f)
			menuTop = std::max(g_topBar + 2.0f, rowTop(t) - height);
		if(menuTop + height > m_height - 8.0f)
			menuTop = std::max(g_topBar + 2.0f, m_height - 8.0f - height);
		_rect = {8.0f, menuTop, width, height};
		for(auto& c : out)
		{
			c.rect.x += _rect.x;
			c.rect.y += _rect.y;
		}
		for(auto& h : headings)
		{
			h.rect.x += _rect.x;
			h.rect.y += _rect.y;
		}
		if(_headings)
			*_headings = std::move(headings);
		return out;
	}

	SequencerModel::Rect SequencerModel::machinesRect() const
	{
		Rect r;
		(void)machineLayout(r);
		return r;
	}

	std::vector<SequencerModel::MachineCell> SequencerModel::machineCells() const
	{
		Rect r;
		return machineLayout(r);
	}

	std::vector<SequencerModel::MachineHeading> SequencerModel::machineHeadings() const
	{
		Rect r;
		std::vector<MachineHeading> headings;
		(void)machineLayout(r, &headings);
		return headings;
	}

	SequencerModel::Hit SequencerModel::machinesHit(const float _x, const float _y) const
	{
		Hit hit;
		Rect r;
		const auto cells = machineLayout(r);
		if(!r.contains(_x, _y))
		{
			hit.kind = HitKind::MenuOutside;
			return hit;
		}
		hit.kind = HitKind::MenuInside;
		hit.track = m_machinesTrack;
		for(const auto& c : cells)
		{
			if(!c.rect.contains(_x, _y))
				continue;
			hit.kind = HitKind::MachineCell;
			hit.param = c.id;
			break;
		}
		return hit;
	}

	// Edits

	md::RamEdit SequencerModel::trigEdit(const int _track, const int _step, const bool _on) const
	{
		md::RamEdit edit;
		edit.kind = md::RamEdit::Kind::Trig;
		edit.pattern = static_cast<uint8_t>(std::max(0, m_view.pattern));
		edit.track = static_cast<uint8_t>(_track);
		edit.step = static_cast<uint8_t>(_step);
		edit.on = _on;
		edit.note = noteFor(_track, _step);
		return edit;
	}

	md::RamEdit SequencerModel::noteEdit(const int _track, const int _step, const int _note) const
	{
		auto edit = trigEdit(_track, _step, true);
		edit.note = static_cast<uint8_t>(std::clamp(_note, 0, 127));
		return edit;
	}

	std::optional<md::RamEdit> SequencerModel::lockEdit(const int _track, const int _step, const int _param,
		const int _value) const
	{
		if(!hasView() || _param < 0 || _param >= m_layout.lockParams || _step < 0 || _step >= steps()
			|| !trig(_track, _step))
			return {};
		md::RamEdit edit;
		edit.kind = md::RamEdit::Kind::Lock;
		edit.pattern = static_cast<uint8_t>(m_view.pattern);
		edit.track = static_cast<uint8_t>(_track);
		edit.step = static_cast<uint8_t>(_step);
		edit.param = static_cast<uint8_t>(_param);
		edit.value = static_cast<uint8_t>(std::clamp(_value, 0, static_cast<int>(g_maxValue)));
		return edit;
	}

	std::optional<md::RamEdit> SequencerModel::unlockEdit(const int _track, const int _step, const int _param) const
	{
		if(!hasView() || !lock(_track, _step, _param))
			return {};
		md::RamEdit edit;
		edit.kind = md::RamEdit::Kind::Unlock;
		edit.pattern = static_cast<uint8_t>(m_view.pattern);
		edit.track = static_cast<uint8_t>(_track);
		edit.step = static_cast<uint8_t>(_step);
		edit.param = static_cast<uint8_t>(_param);
		return edit;
	}

	md::RamEdit SequencerModel::lengthEdit(const int _length) const
	{
		md::RamEdit edit;
		edit.kind = md::RamEdit::Kind::Length;
		edit.pattern = static_cast<uint8_t>(std::max(m_view.pattern, 0));
		edit.value = static_cast<uint8_t>(std::clamp(_length, md::RamBridge::g_minLength, m_layout.steps));
		return edit;
	}

	std::string SequencerModel::paramName(const md::MachineModel _model, const int _param)
	{
		if(_param < 0)
			return {};
		if(_model == md::MachineModel::Machinedrum)
			return _param < static_cast<int>(std::size(g_mdParams)) ? g_mdParams[_param] : std::string{};
		if(_param < static_cast<int>(std::size(g_mmParams)))
			return g_mmParams[_param];
		const auto lfo = (_param - static_cast<int>(std::size(g_mmParams))) / 8;
		if(lfo >= 3)
			return {};
		return "LFO " + std::to_string(lfo + 1) + " " + g_mmLfoParams[_param % 8];
	}

	std::string SequencerModel::patternName(const int _pattern)
	{
		if(_pattern < 0 || _pattern >= 128)
			return {};
		const auto number = _pattern % 16 + 1;
		return std::string(1, static_cast<char>('A' + _pattern / 16)) + (number < 10 ? "0" : "") + std::to_string(number);
	}

	uint8_t SequencerModel::noteFor(const int _track, const int _step) const
	{
		if(m_model != md::MachineModel::Monomachine || _track < 0 || _track >= static_cast<int>(m_view.notes.size()))
			return g_defaultNote;
		// The note of the track's trig before this step, wrapping round the pattern, so a new trig fits the line.
		const auto& notes = m_view.notes[static_cast<size_t>(_track)];
		const auto n = steps();
		for(int i = 1; i < n; ++i)
		{
			const auto s = (_step - i + n) % n;
			if(trig(_track, s) && notes[static_cast<size_t>(s)] != g_none)
				return static_cast<uint8_t>(snapNote(notes[static_cast<size_t>(s)]));
		}
		return static_cast<uint8_t>(snapNote(g_defaultNote));
	}
}
