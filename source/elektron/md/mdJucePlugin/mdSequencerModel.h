#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mdLib/mdrambridge.h"

namespace mdJucePlugin
{
	struct MachineInfo;

	// The pattern board: a plugin-native view of a pattern, the one being played unless another is chosen, drawn over
	// the hardware panel. From the top: the bar with the transport and the pattern's values; the banks and patterns;
	// the tracks as rows, all of them, each trig a one-step cell. Under them, what the current track has: its marks,
	// on the MM its notes, and a parameter's locks as bars, each under its step. In the column on the right, the
	// current track's sound. It reads and edits the pattern through md::RamBridge.
	//
	// The selection is a set of trigs on any tracks, plus tracks picked by name, and either may be empty; an edit on a
	// selected track reaches every selected track. With trigs selected a slider edits their locks, else the kit.
	//
	// Geometry is in dp from the board's top left. Free of RmlUi and JUCE, so it can be tested on its own.
	class SequencerModel
	{
	public:
		static constexpr float g_topBar = 44.0f;
		static constexpr float g_strip = 30.0f;	// the banks and patterns
		static constexpr float g_ruler = 20.0f;
		static constexpr float g_gutter = 190.0f;	// left of the steps: a track's names, buttons and meter
		static constexpr float g_column = 300.0f;	// the current track's sound, at the right
		static constexpr float g_bottom = 6.0f;
		static constexpr float g_mdRow = 19.5f;
		static constexpr float g_mmRow = 28.0f;
		static constexpr int g_stepsPerPage = 32;
		static constexpr float g_tools = 25.0f;	// the row of buttons under the tracks
		static constexpr float g_markRow = 13.0f;	// one mark's row
		static constexpr float g_areaGap = 3.0f;	// between the marks, the notes and the lane
		static constexpr float g_notesHeight = 190.0f;
		static constexpr int g_noteSpan = 25;	// the notes lane shows at least this many notes
		static constexpr int g_noteSpanMax = 40;	// and at most this many: the wheel shows the rest
		static constexpr float g_laneHead = 11.0f;	// over a lane's highest bar, for its value
		static constexpr float g_roomyStep = 15.0f;	// lanes print their locks' values from this step width on
		static constexpr float g_sliderWidth = 135.0f;
		static constexpr float g_sliderGap = 4.0f;	// between a group's two columns of sliders
		static constexpr int g_slidersPerRow = 2;
		static constexpr uint8_t g_maxValue = 127;
		static constexpr int g_groupSize = 8;

		// The menu that chooses the lane's parameter: a column per parameter group.
		static constexpr float g_menuPad = 6.0f;
		static constexpr float g_menuTitle = 24.0f;
		static constexpr float g_menuColumn = 176.0f;
		static constexpr float g_menuGap = 4.0f;
		static constexpr float g_menuRow = 20.0f;
		static constexpr int g_menuColumnsPerRow = 4;

		// The patterns, A01 to H16: eight banks of sixteen.
		static constexpr int g_patterns = 128;
		static constexpr int g_patternColumns = 16;
		static constexpr float g_patternCellHeight = 22.0f;	// also the machines' cells
		static constexpr float g_patternGap = 2.0f;
		static constexpr float g_patternLaunch = 13.0f;	// a cell's triangle, at its left
		static constexpr float g_lengthDrag = 4.0f;	// a step of length, dragging up or down

		// The three views, one at a time: their tabs, in the same place on each.
		enum class ViewTab { Panel, Pattern, Mixer, Samples };	// Samples: MD only

		struct Rect
		{
			float x = 0, y = 0, w = 0, h = 0;
			bool contains(const float _x, const float _y) const { return _x >= x && _x < x + w && _y >= y && _y < y + h; }
			bool empty() const { return w <= 0 || h <= 0; }
			float bottom() const { return y + h; }
			float right() const { return x + w; }
		};

		enum class HitKind
		{
			None,
			PlayButton,
			PanelButton,	// the views' tabs
			MixerButton,
			SamplesButton,
			UndoButton,
			RedoButton,
			Bank,		// a bank's letter (param): shows its patterns
			PatternCell,	// a pattern's name, to show it
			PatternLaunch,	// its triangle, to play it
			Follow,		// follows the machine: its pattern, and the steps it plays
			StepPage,	// steps 1 to 32 or 33 to 64 (param)
			Length,		// the pattern's length: a drag sets it
			Speed,		// the pattern's speed: a click takes the next
			Swing,		// its swing amount: a drag sets it
			Accent,		// MD: its accent amount: a drag sets it
			Tempo,		// the machine's tempo: a drag sets it
			Name,		// a track's names
			Machine,	// the arrow after them, or the machine's name over the sliders: opens the machines
			Mute,
			Solo,
			Cell,		// a step in a track's row, with or without a trig
			Chip,		// a locked parameter's name (param): shows its lane
			LaneMenu,	// the button after them: opens the menu of every parameter
			Scope,		// what the buttons beside it work on: the selected trigs, the track or the pattern
			Copy,
			Paste,
			Clear,
			Earlier,	// moves it a step to the left
			Later,
			Mark,		// a step in a mark's row (param: md::RamFlag)
			MarkAll,	// MD: a mark's switch to the pattern-wide mask, which plays for every track
			Note,		// a step in the notes lane, at a note (param), with or without the trig's note there
			Lane,		// a trig's bar in the lane
			KitSwitch,	// the sliders edit the kit
			TrigsSwitch,	// the sliders edit the selected trigs
			GroupPage,	// MM: which groups of sliders show (param)
			Slider,
			MenuOutside,	// anywhere outside what is open over the board: closes it
			MenuInside,		// in it, on nothing in particular
			MenuToggle,		// in the menu: a parameter's row
			MachineCell,	// in the machines: one (param: its id), to put on the track
			ScaleButton,	// MM, beside the notes: opens the scales
			ScaleLock,	// keeps the notes in the scale
			NoteShift,	// moves the selected notes, or the track's: 12 or -12 semitones, or one step up or down (param)
			FitScale,	// moves those outside the scale to its nearest note
			ScaleRoot,	// in the scales: the note they start from (param)
			ScaleCell	// a scale (param)
		};

		struct Hit
		{
			HitKind kind = HitKind::None;
			int track = -1;
			int step = -1;
			int param = -1;
			int pattern = -1;	// PatternCell, PatternLaunch

			bool operator==(const Hit& _o) const
			{
				return kind == _o.kind && track == _o.track && step == _o.step && param == _o.param
					&& pattern == _o.pattern;
			}
			bool operator!=(const Hit& _o) const { return !(*this == _o); }
		};

		struct Trig
		{
			int track = -1;
			int step = -1;

			bool operator==(const Trig& _o) const { return track == _o.track && step == _o.step; }
			bool operator<(const Trig& _o) const { return track != _o.track ? track < _o.track : step < _o.step; }
		};

		// A rectangle being swept, in dp.
		struct Band
		{
			float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		};

		struct Group
		{
			std::string name;
			int first = 0;
		};

		// A slider's state: over the track's selected trigs, or with none the kit's value.
		struct SliderState
		{
			bool selected = false;	// the track has selected trigs
			bool locked = false;	// some of them have a lock
			int lo = -1;
			int hi = -1;
		};

		// One track's share of an edit: its selected trigs' locks, from where they were, or else its kit value.
		struct PlanRow
		{
			int track = -1;
			std::vector<int> steps;
			std::vector<int> start;
			int kit = -1;	// the kit's value, where the edit is the kit's
		};

		struct MenuItem
		{
			int param = -1;
			Rect row;
		};

		struct MenuColumn
		{
			int group = -1;
			MenuItem heading;	// param -1
			std::vector<MenuItem> items;
		};

		SequencerModel(md::MachineModel _model, float _width, float _height);

		md::MachineModel model() const { return m_model; }
		int tracks() const { return m_tracks; }
		float width() const { return m_width; }
		float height() const { return m_height; }

		void setView(const md::RamPatternView& _view);
		const md::RamPatternView& view() const { return m_view; }
		bool hasView() const { return m_view.pattern >= 0; }
		void setStep(int _step, bool _playing);
		int playStep() const;	// on the pattern shown, while the machine plays it
		bool playing() const { return m_playing; }

		// Patterns. The board shows the machine's pattern and follows it as it changes, until another is chosen;
		// choosing the machine's own again, or the machine coming to the one shown, follows it again. A pattern
		// launched is sent to the machine, which takes it at once while stopped and at the playing pattern's end while
		// playing; until then it is cued.
		void setMachinePattern(int _pattern);
		int machinePattern() const { return m_machinePattern; }
		int shownPattern() const { return m_follow ? m_machinePattern : m_shownPattern; }	// -1 until known
		bool following() const { return m_follow; }
		void showPattern(int _pattern);
		int watchedPattern() const;	// for md::RamBridge::watchPattern
		bool wants(const md::RamPatternView& _view) const { return _view.pattern == shownPattern(); }
		void cue(int _pattern);
		void clearCue() { m_cued = -1; }
		int cued() const { return m_cued; }
		// The patterns of one bank show at a time: the shown pattern's, until another bank is clicked.
		int bank() const { return m_bank; }
		void showBank(int _bank);
		Rect bankRect(int _bank) const;
		Rect patternCell(int _pattern) const;	// empty for another bank's
		Rect followButton() const { return {130.0f, g_topBar + g_strip + 2.0f, 54.0f, 16.0f}; }
		// The board shows the machine's pattern, and the page of steps it plays.
		bool followsMachine() const { return m_follow && m_followPage; }
		void toggleFollow();
		Rect lengthBox() const { return {243.0f, 10.0f, 62.0f, 24.0f}; }
		// The pattern's speed, swing and (MD) accent; before the length, the machine's tempo.
		Rect speedBox() const { return {310.0f, 10.0f, 36.0f, 24.0f}; }
		Rect swingBox() const { return {351.0f, 10.0f, 72.0f, 24.0f}; }
		Rect accentBox() const;	// empty on the MM, which has no accent
		Rect tempoBox() const { return {160.0f, 10.0f, 78.0f, 24.0f}; }
		int speed() const { return hasView() ? m_view.tempoMultiplier : 0; }
		int speeds() const { return hasNotes() ? 2 : 4; }
		static const char* speedName(int _speed);	// 1x, 2x, 3/4x, 3/2x
		int swing() const { return hasView() ? m_view.swing : 50; }	// percent
		int accent() const;	// MD: 0-15, as the panel shows it
		int tempo() const { return hasView() ? m_view.tempo : 0; }	// bpm x 24
		md::RamEdit speedEdit(int _speed) const;
		md::RamEdit swingEdit(int _percent) const;	// kept to 50-80
		md::RamEdit accentEdit(int _level) const;	// kept to 0-15

		// The machines: opened from a track's arrow, every machine the firmware has, one to put on the track. The
		// MD's drums stand by instrument (rows) and family (columns); its other machines, and the MM's, by family.
		struct MachineCell
		{
			int id = 0;
			std::string family;	// as in "TRX"
			std::string name;	// the rest, as in "XT"
			std::string label;	// what the cell says, as in "Tom"
			Rect rect;
		};
		struct MachineHeading
		{
			std::string text;	// a row's name, as in "Bass drum", or a column's, as in "TRX"
			std::string detail;	// after a column's name, as in "analog"
			Rect rect;
			bool column = false;
		};
		void openMachines(int _track);
		void closeMachines() { m_machinesTrack = -1; }
		int machinesTrack() const { return m_machinesTrack; }
		Rect machinesRect() const;
		std::vector<MachineCell> machineCells() const;
		std::vector<MachineHeading> machineHeadings() const;
		Rect machineArrow(int _track) const;	// after the track's names
		int machineId(int _track) const;	// -1 unknown
		Rect machineTitle() const;	// the current track's, over its sliders

		// Pattern content.
		int steps() const;	// the pattern's length, 1 to 64
		bool trig(int _track, int _step) const;
		bool locked(int _track, int _step) const;
		bool hasLocks(int _track, int _param) const;
		std::vector<uint8_t> lockedParams(int _track) const;
		std::optional<uint8_t> lock(int _track, int _step, int _param) const;
		int lockedSteps(int _track, int _param) const;	// how many
		int base(int _track, int _param) const;	// the kit's value, or -1; levelParam() is the track's level
		int levelParam() const { return hasNotes() ? 56 : 24; }
		int value(int _track, int _step, int _param) const;	// the lock, else the kit's value, or -1
		int lockCount() const { return m_view.rowCount; }
		int lockLimit() const { return m_layout.lockRows; }

		// Names. Synthesis parameters take the knob names of the track's machine, and a machine's unused knobs none.
		std::string trackName(int _track) const;	// the machine, as in "TRX-BD", or "Track 1"
		std::string panelName(int _track) const;	// as the panel has it: "BD", or "T1" on the MM

		// Notes, on the MM: each trig plays one, and an open track shows them in its notes lane, a piano roll.
		bool hasNotes() const { return m_model == md::MachineModel::Monomachine; }
		int note(int _track, int _step) const;	// the trig's note, or -1
		static std::string noteName(int _note);	// as Live names them: 60 is C3

		// A scale for the notes lane, the project's: it marks the scale's rows and, locked, every note placed or
		// dragged there goes to the nearest one of it. Notes already in the pattern stay until moved.
		struct Scale
		{
			const char* name;
			uint16_t notes;	// a bit per semitone above the root
		};
		static const std::vector<Scale>& scales();	// the first is none
		int scale() const { return m_scale; }
		int scaleRoot() const { return m_scaleRoot; }
		bool scaleLock() const { return m_scale > 0 && m_scaleLock; }
		void setScale(int _scale);
		void setScaleRoot(int _root);
		void toggleScaleLock();
		std::string scaleText() const;	// "C Minor"
		bool inScale(int _note) const;	// also without a scale
		int snapNote(int _note) const;	// the scale's nearest, the lower of two; the note itself without a lock
		// The selected trigs' notes, or with none selected all of the track's, moved together: by an octave, or by a
		// semitone, or with the lock by a step of the scale. Nothing moves if one would leave the range.
		std::vector<md::RamEdit> noteShiftEdits(int _shift);
		std::vector<md::RamEdit> fitScaleEdits() const;
		void openScales() { m_scales = hasNotes() && hasView(); m_menu = false; }
		void closeScales() { m_scales = false; }
		bool scalesOpen() const { return m_scales; }
		Rect scalesRect() const;
		Rect scaleRootRect(int _root) const;
		Rect scaleCellRect(int _scale) const;
		Rect scaleButton() const { return {10.0f, notesTop() + 18.0f, 112.0f, 18.0f}; }
		Rect scaleLockButton() const { return {10.0f, notesTop() + 40.0f, 112.0f, 17.0f}; }
		Rect noteShiftButton(int _shift) const;
		Rect fitScaleButton() const { return {10.0f, notesTop() + 105.0f, 112.0f, 18.0f}; }

		// Mutes and solos. Mutes are the machine's own, global and kept by it; solo is the board's, done with them:
		// while any track is soloed every other one is muted on the machine too, and the mutes set here are kept to
		// be put back. When the machine's mutes change some other way (its panel), they are taken as they are.
		bool muted(int _track) const;	// its mute is on
		bool soloed(int _track) const;
		bool silent(int _track) const;	// muted on the machine, by its own mute or by another's solo
		uint16_t wantedMutes() const;	// what the machine's mutes are to be
		bool mutesPending() const { return m_mutesPending; }	// they are not yet
		void clickMute(int _track);
		// Solo is exclusive, as in Live: a click solos the track alone, or ends its solo; _add adds or drops it.
		void clickSolo(int _track, bool _add);
		void settleMutes();	// the machine did not take them: take its own
		std::string kitName() const;
		std::string label(int _track, int _param) const;
		bool bipolar(int _param) const { return bipolar(m_model, _param); }	// shown from -64 to 63, with 64 as zero
		std::string valueText(int _param, int _value) const { return valueText(m_model, _param, _value); }
		std::string rangeText(int _param, int _lo, int _hi) const;
		uint32_t trackColour(int _track) const;	// 0xrrggbb, by machine family
		std::vector<Group> groups() const;
		std::vector<int> slots(int _track, int _group) const;	// the group's parameters the track's machine has

		// Selection.
		const std::vector<Trig>& picked() const { return m_picked; }
		const std::vector<int>& pickedTracks() const { return m_pickedTracks; }	// picked by name
		bool isPicked(int _track, int _step) const;
		std::vector<int> pickedSteps(int _track) const;
		std::vector<int> linked() const;	// the selected tracks: by name and by their trigs
		bool isLinked(int _track) const;
		std::vector<int> targets(int _track) const;	// the tracks an edit on this one reaches
		std::vector<int> linkRows(int _track, int _param) const;	// of those, the ones whose parameter has its name
		// The trigs a lane edit on this one moves: the selected trigs whose parameter has its name, if it is selected.
		std::vector<Trig> lanePairs(int _track, int _step, int _param) const;
		const std::optional<Trig>& anchor() const { return m_anchor; }
		void clearSelection();
		// A click on a track's name makes it the current one, with nothing else selected; _add picks or drops it with
		// the current one.
		void clickName(int _track, bool _add);
		// A click on a step: on a trig, picks it alone; _add picks or drops it; _range picks the rectangle from the
		// anchor. On an empty step, clears the selection unless _add.
		void clickCell(int _track, int _step, bool _add, bool _range);
		// Sweeping a rectangle: picks _base plus every trig whose cell it touches; _keepTracks keeps the named tracks.
		void sweep(const Band& _band, const std::vector<Trig>& _base, bool _keepTracks);
		void endSweep();	// the cursor goes to the selection's top left
		const std::optional<Band>& band() const { return m_band; }

		// The current track, whose sound, marks, notes and lane show; and the lane's parameter, each track's own.
		int track() const { return m_track; }
		void setTrack(int _track);
		int param() const;
		void setParam(int _param);
		// What is kept with the project: the current track, the lanes' parameters and the solos.
		std::string saveTracks() const;
		void loadTracks(const std::string& _text);
		uint32_t tracksRevision() const { return m_tracksRevision; }	// changes whenever any of that does

		// Steps show 32 at a time.
		int stepPages() const { return steps() > g_stepsPerPage ? 2 : 1; }
		int stepPage() const { return m_stepPage; }
		void showStepPage(int _page);
		int firstStep() const { return m_stepPage * g_stepsPerPage; }
		int endStep() const;	// one past the last that shows
		bool visible(const int _step) const { return _step >= firstStep() && _step < endStep(); }
		Rect stepPageRect(int _page) const;

		// The locked parameters of the current track, each a button that shows its lane; the lane's own is among
		// them without a lock too. What does not fit is in the menu, which has every parameter.
		struct Chip
		{
			int param = -1;
			std::string text;
			Rect rect;
		};
		std::vector<Chip> chips() const;
		Rect laneMenuButton() const;
		void openMenu();
		void closeMenu() { m_menu = false; }
		bool menuOpen() const { return m_menu; }
		std::string menuTitle() const;
		Rect menuRect() const;
		std::vector<MenuColumn> menuColumns() const;

		// Pointer: what it is over, or what a drag holds.
		void setHover(const Hit& _hit) { m_hover = _hit; }
		const Hit& hover() const { return m_hover; }

		// Undo and redo. Each gesture's edits make one step, kept as the trig, note and locks of every step it touched
		// and every kit value it moved, before and after it: undoing puts back the "before", so a trig taken away comes
		// back with its locks, and redoing the "after". Only while the board shows the step's pattern.
		struct KitSet
		{
			int track = -1;
			int param = -1;
			int value = 0;
		};
		struct Restore
		{
			std::vector<md::RamEdit> edits;	// in order
			std::vector<KitSet> kits;
		};
		void recordEdit(const md::RamEdit& _edit);	// as it is sent
		void recordKit(int _track, int _param, int _value);
		void endChange();	// the gesture is over
		bool canUndo() const;
		bool canRedo() const;
		Restore undo();
		Restore redo();

		// What a step holds: its trig, the trig's note and its locks.
		struct StepState
		{
			bool trig = false;
			int note = -1;	// MM
			std::vector<std::pair<uint8_t, uint8_t>> locks;	// parameter and value, by parameter
			uint8_t marks = 0;	// bit by md::RamFlag: the track's own accent, slide and swing, trig or not

			bool operator==(const StepState& _o) const
			{
				return trig == _o.trig && note == _o.note && locks == _o.locks && marks == _o.marks;
			}
		};
		StepState stepState(int _track, int _step) const;

		// What the buttons and keys work on: the selected trigs, or with none the current track or the whole pattern.
		enum class Scope { Trigs, Track, Pattern };
		Scope scope() const { return !m_picked.empty() ? Scope::Trigs : m_wholePattern ? Scope::Pattern : Scope::Track; }
		std::string scopeName() const;
		void toggleScope();	// drops the selected trigs; else the track or the pattern
		Rect scopeButton() const;
		Rect copyButton() const { return toolButton(0); }
		Rect pasteButton() const { return toolButton(1); }
		Rect clearButton() const { return toolButton(2); }
		Rect earlierButton() const { return toolButton(3); }
		Rect laterButton() const { return toolButton(4); }

		// Copy, paste and moving. A copy keeps each trig with its note, marks and locks. Selected trigs are kept from
		// the selection's top left; a paste puts that corner at the cursor, the cell last clicked or after the copy
		// the beat that follows it, and moves the cursor on past what it pasted, whole beats at a time, so pasting
		// again carries on. What lands joins the selection once the machine has it. A track or a pattern takes the
		// place of the current track's or the shown pattern's. A paste or move that needs more lock rows than the
		// machine has is refused whole: nullopt.
		bool copy();
		bool copySelection();
		bool hasClipboard() const { return m_clipboardScope.has_value(); }
		bool pastesTrigs() const { return m_clipboardScope == Scope::Trigs; }	// at the cursor
		const std::optional<Trig>& cursor() const { return m_cursor; }
		void setCursor(int _track, int _step);
		std::optional<std::vector<md::RamEdit>> pasteEdits();
		std::vector<md::RamEdit> clearEdits();	// the scope's trigs taken away
		std::optional<std::vector<md::RamEdit>> shiftEdits(int _steps);	// a track or a pattern comes round
		// The selection moved by whole tracks and steps, kept inside the pattern; with _copy, a copy, the originals
		// left where they are.
		void clampMove(int& _tracks, int& _steps) const;
		std::optional<std::vector<md::RamEdit>> moveEdits(int _tracks, int _steps, bool _copy);
		// While a drag moves the selection: where it would land, for the board to show.
		struct MovePreview
		{
			int tracks = 0;
			int steps = 0;
			bool copy = false;
		};
		void setMovePreview(const std::optional<MovePreview>& _preview) { m_movePreview = _preview; }
		const std::optional<MovePreview>& movePreview() const { return m_movePreview; }

		// Values and edits.
		bool editsKit() const { return m_editKit || m_picked.empty(); }	// the sliders do
		void setEditKit(const bool _kit) { m_editKit = _kit; }
		SliderState sliderState(int _track, int _param) const;
		std::vector<PlanRow> sliderPlan(int _track, int _param) const;
		std::vector<PlanRow> lanePlan(int _track, int _step, int _param) const;
		std::vector<Trig> sliderUnlocks(int _track, int _param) const;

		// Geometry.
		float timelineWidth() const { return m_width - g_column; }
		float stepsWidth() const { return timelineWidth() - 2.0f - g_gutter; }
		float stepsRight() const { return g_gutter + stepsWidth(); }
		float stepWidth() const;
		float stepX(int _step) const;
		int stepAt(float _x) const;	// kept to the steps that show
		float rowsTop() const { return g_topBar + g_strip + g_ruler; }
		float rowHeight() const { return hasNotes() ? g_mmRow : g_mdRow; }
		float rowsBottom() const { return rowTop(m_tracks); }
		float rowTop(const int _track) const { return rowsTop() + rowHeight() * static_cast<float>(_track); }
		Rect cell(int _track, int _step) const;
		Rect trigRect(int _track, int _step) const;
		Rect muteRect(int _track) const;
		Rect soloRect(int _track) const;
		Rect meterRect(int _track) const;
		float toolsTop() const { return rowsBottom(); }

		// Marks: a row of steps for each of accent (MD), slide and swing. On the MD each plays from the track's own
		// steps, or with its switch on from the pattern's, the same for every track.
		int markRows() const { return hasNotes() ? 2 : 3; }
		md::RamFlag markFlag(int _row) const { return static_cast<md::RamFlag>(hasNotes() ? _row + 1 : _row); }
		float marksTop() const { return toolsTop() + g_tools; }
		Rect markCell(int _row, int _step) const;
		Rect markAllRect(int _row) const;	// MD: the switch
		bool mark(int _track, int _step, md::RamFlag _flag) const;	// as it plays
		bool markAll(md::RamFlag _flag) const;	// MD: the pattern's steps play for every track
		md::RamEdit markEdit(int _track, int _step, md::RamFlag _flag, bool _on) const;	// the steps that play
		md::RamEdit markAllEdit(md::RamFlag _flag, bool _on) const;

		// The MM's notes lane: the current track's, from noteLow() at its bottom to noteHigh() at its top.
		float notesTop() const { return marksTop() + g_markRow * static_cast<float>(markRows()) + g_areaGap; }
		float notesHeight() const { return hasNotes() ? g_notesHeight : 0.0f; }
		int noteLow() const { return m_noteLow; }
		int noteHigh() const { return m_noteLow + m_noteSpan - 1; }
		void scrollNotes(int _notes);
		float semitone() const { return g_notesHeight / static_cast<float>(m_noteSpan); }
		float noteY(int _note) const;	// the top of the note's row
		int noteAt(float _y) const;
		Rect noteRect(int _step) const;	// the trig's note; empty without one

		// The lane: a bar per trig of the current track, at the value it plays.
		float laneTop() const { return notesTop() + (hasNotes() ? g_notesHeight + g_areaGap : 0.0f); }
		float laneHeight() const { return m_height - g_bottom - laneTop(); }
		float laneTravel() const { return laneHeight() - g_laneHead; }	// from the lowest value to the highest
		float laneValueY(int _value) const;
		int laneValueAt(float _y) const;

		// The column: the machine, what the sliders edit, the level, and the groups of sliders. The MM's do not all
		// fit: they take turns.
		float columnX() const { return timelineWidth() + 12.0f; }
		float columnWidth() const { return 2 * g_sliderWidth + g_sliderGap; }
		Rect kitSwitch() const;
		Rect trigsSwitch() const;
		int groupPages() const { return hasNotes() ? 2 : 1; }
		int groupPage() const { return m_groupPage; }
		void showGroupPage(int _page);
		std::string groupPageName(int _page) const;
		Rect groupPageRect(int _page) const;
		std::vector<int> shownGroups() const;
		Rect groupTitle(int _group) const;	// empty for a group that does not show
		Rect sliderRect(int _param) const;	// empty for one that does not show, or the machine does not have

		Rect playButton() const { return {122.0f, 10.0f, 32.0f, 24.0f}; }
		int viewTabCount() const { return hasNotes() ? 3 : 4; }
		Rect viewTabs() const { return {hasNotes() ? 570.0f : 518.0f, 10.0f, 68.0f * static_cast<float>(viewTabCount()), 24.0f}; }
		Rect viewTab(ViewTab _tab) const;
		Rect undoButton() const { return {timelineWidth() + 10.0f, 10.0f, 30.0f, 24.0f}; }
		Rect redoButton() const { return {timelineWidth() + 44.0f, 10.0f, 30.0f, 24.0f}; }
		Rect midiButton() const { return {timelineWidth() + 84.0f, 10.0f, 50.0f, 24.0f}; }	// dragged out of the window
		Hit hitTest(float _x, float _y) const;

		// Edits for the bridge.
		md::RamEdit trigEdit(int _track, int _step, bool _on) const;
		// The step's note: a trig's, or a new trig's with it.
		md::RamEdit noteEdit(int _track, int _step, int _note) const;
		// A lock goes on a step with a trig only, as on the machine.
		std::optional<md::RamEdit> lockEdit(int _track, int _step, int _param, int _value) const;
		std::optional<md::RamEdit> unlockEdit(int _track, int _step, int _param) const;
		md::RamEdit lengthEdit(int _length) const;	// for the pattern shown, kept to what the machine takes

		static std::string paramName(md::MachineModel _model, int _param);
		static bool bipolar(md::MachineModel _model, int _param);
		static std::string valueText(md::MachineModel _model, int _param, int _value);
		static std::string patternName(int _pattern);

	private:
		const MachineInfo* machine(int _track) const;
		std::vector<MenuColumn> menuLayout(Rect& _rect) const;
		Hit topBarHit(float _x, float _y) const;
		Hit stripHit(float _x, float _y) const;
		Hit columnHit(float _x, float _y) const;
		Hit rowHit(float _x, float _y) const;
		Hit toolsHit(float _x, float _y) const;
		Rect toolButton(int _index) const;
		void layoutNotes(bool _anew);
		void followStep();
		uint8_t noteFor(int _track, int _step) const;
		uint16_t trackMask() const { return static_cast<uint16_t>((1u << m_tracks) - 1); }
		void adoptMutes();

		struct StepChange
		{
			int track = -1;
			int step = -1;
			StepState before;
			StepState after;
		};
		struct KitChange
		{
			int track = -1;
			int param = -1;
			int before = -1;
			int after = -1;
		};
		struct Change
		{
			int pattern = -1;
			std::vector<StepChange> steps;
			std::vector<KitChange> kits;
		};
		static constexpr size_t g_undoDepth = 100;
		Restore restore(const Change& _change, bool _undo) const;
		struct Placed
		{
			int track = 0;
			int step = 0;
			StepState state;
		};
		// Edits that put each step's state where it says and take away the trigs on _clear (unless placed over);
		// _swingStays, with the steps' own swing left as it is.
		std::optional<std::vector<md::RamEdit>> placeEdits(const std::vector<Placed>& _place,
			const std::vector<Trig>& _clear, bool _swingStays = false) const;
		std::vector<Trig> scopeTrigs() const;
		std::vector<Trig> noteTrigs() const;	// what noteShiftEdits and fitScaleEdits move
		int nearestInScale(int _note) const;
		Hit scalesHit(float _x, float _y) const;

		const md::MachineModel m_model;
		const md::RamBridgeLayout& m_layout;
		const int m_tracks;
		const float m_width;
		const float m_height;
		md::RamPatternView m_view;
		int m_step = -1;
		bool m_playing = false;
		int m_machinePattern = -1;
		int m_shownPattern = -1;
		bool m_follow = true;
		int m_cued = -1;
		int m_bank = 0;
		bool m_followPage = true;
		int m_stepPage = 0;
		int m_machinesTrack = -1;
		std::vector<MachineCell> machineLayout(Rect& _rect, std::vector<MachineHeading>* _headings = nullptr) const;
		Hit machinesHit(float _x, float _y) const;

		std::vector<Trig> m_picked;	// sorted
		std::vector<int> m_pickedTracks;	// sorted
		std::optional<Trig> m_anchor;
		std::optional<Band> m_band;

		int m_track = 0;
		std::array<int, 16> m_params;	// the lanes', -1 until chosen
		uint32_t m_tracksRevision = 0;
		bool m_menu = false;
		bool m_editKit = false;
		bool m_wholePattern = false;
		int m_groupPage = 0;
		Hit m_hover;
		uint16_t m_userMutes = 0;
		uint16_t m_solos = 0;
		bool m_mutesPending = false;
		std::optional<Change> m_change;	// the gesture's, so far
		std::vector<Change> m_undo;
		std::vector<Change> m_redo;
		std::vector<Placed> m_clipboard;	// trigs from the copy's top left; a track's as track 0
		std::optional<Scope> m_clipboardScope;
		std::optional<Trig> m_cursor;
		std::vector<Trig> m_pendingPick;	// pasted or moved, to join the selection once they are trigs
		std::optional<MovePreview> m_movePreview;

		int m_noteLow = 40;
		int m_noteSpan = g_noteSpan;
		bool m_notesScrolled = false;
		int m_scale = 0;
		int m_scaleRoot = 0;
		bool m_scaleLock = false;
		bool m_scales = false;	// open
	};
}
