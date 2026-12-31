#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <optional>
#include <vector>

#include "mdBoardButton.h"
#include "mdMeterLights.h"
#include "mdSequencerModel.h"

#include "mdLib/mdpanel.h"

namespace juce
{
	class Colour;
	class Graphics;
	class Image;
}

namespace Rml
{
	class Element;
	class Event;
}

namespace juceRmlUi
{
	class ElemCanvas;
}

namespace mdJucePlugin
{
	// The pattern board. The editor adds it to any skin's document, over the hardware panel and the same size, so
	// switching between the two keeps the window as it is. It reads the pattern it shows through
	// md::RamBridge and sends lock, trig and length edits back through its queue, so they land between machine slices
	// on the audio thread. Kit values go through the plugin's parameters instead, as a knob turned on the machine
	// would, so the host's automation follows them, and the pattern the machine plays is chosen with its SET STATUS
	// message.
	class SequencerView
	{
		friend struct SequencerViewTestAccess;
		class MidiDragSource;

	public:
		// A panel key held down (_down true) or let go; the board's play button stands for Play and Stop.
		using Press = std::function<void(md::PanelControl, bool _down)>;
		using Close = std::function<void()>;
		using Open = std::function<void()>;	// from the panel's button to the board
		// A track's kit value for a lock parameter number.
		using SetKit = std::function<void(int _track, int _param, int _value)>;
		// Mutes or unmutes a track on the machine; false if it cannot yet.
		using SetMute = std::function<bool(int _track, bool _muted)>;
		// Makes the machine play a pattern.
		using SelectPattern = std::function<void(int _pattern)>;
		// Sets the machine's tempo, bpm x 24.
		using SetTempo = std::function<void(int _bpmTimes24)>;
		// Puts a machine (its kit id) on a track.
		using AssignMachine = std::function<void(int _track, int _machine)>;
		// The value a double click on a slider sets in the kit.
		using Default = std::function<int(int _track, int _param)>;

		SequencerView(md::MachineModel _model, Rml::Element& _body, Press _press, Close _close, Open _open,
			SetKit _setKit, SetMute _setMute);
		~SequencerView();

		void setSelectPattern(SelectPattern _select) { m_selectPattern = std::move(_select); }
		void setSetTempo(SetTempo _set) { m_setTempo = std::move(_set); }
		void setAssignMachine(AssignMachine _assign) { m_assignMachine = std::move(_assign); }
		void setDefault(Default _default) { m_default = std::move(_default); }
		void setOpenMixer(Open _open) { m_openMixer = std::move(_open); }
		void setOpenSamples(Open _open) { m_openSamples = std::move(_open); }

		bool isOpen() const { return m_open; }
		void setOpen(bool _open);

		// Presentation timer: the bridge, re-read under the device lock each tick, may be null. While the board is
		// closed it only shows the panel's button to it, once the bridge runs.
		void tick(const std::shared_ptr<md::RamBridge>& _bridge, double _nowMilliseconds);

		// The mixer shows the same kit, mutes and solos: while it is up, this reads the machine with the board closed
		// too and tells it of each change. An empty function ends that.
		using Followed = std::function<void()>;
		void follow(Followed _followed);
		const SequencerModel& model() const { return m_model; }
		void clickMute(int _track);
		void clickSolo(int _track, bool _add);

		// The current track and the lanes' parameters, for the plugin's state.
		std::string saveTracks() const { return m_model.saveTracks(); }
		void loadTracks(const std::string& _text);
		uint32_t tracksRevision() const { return m_model.tracksRevision(); }

		// The tabs of the panel, the board and the mixer, for whichever of the last two shows; _hot is _shown with the
		// pointer on none.
		static void paintViewTabs(juce::Graphics& _g, const SequencerModel& _model, SequencerModel::ViewTab _shown, SequencerModel::ViewTab _hot);

	private:
		void paint(const juce::Image& _image, juce::Graphics& _g);
		void paintTopBar(juce::Graphics& _g) const;
		void paintStrip(juce::Graphics& _g) const;
		void paintRuler(juce::Graphics& _g) const;
		void paintRows(juce::Graphics& _g) const;
		void paintTools(juce::Graphics& _g) const;
		void paintMarks(juce::Graphics& _g) const;
		void paintNotes(juce::Graphics& _g) const;
		void paintLane(juce::Graphics& _g) const;
		void paintColumn(juce::Graphics& _g) const;
		void paintSlider(juce::Graphics& _g, int _param) const;
		void paintMachines(juce::Graphics& _g) const;
		void paintScaleButtons(juce::Graphics& _g) const;
		void paintScales(juce::Graphics& _g) const;
		void paintValueBoxes(juce::Graphics& _g) const;
		uint32_t ground(int _step, uint32_t _even, uint32_t _odd) const;
		// What a drag passes: marks set as the first one, trigs put or taken away, locks at the pointer's height.
		std::vector<int> reach(int _step);
		void markTo(int _step);
		void paintTo(int _step);
		void eraseTo(int _step);
		void drawTo(int _step, float _y);
		void unlock(const std::vector<SequencerModel::Trig>& _trigs, int _param);
		// A track's meter: its unlit lights, or with _meter the lit ones.
		static void paintLights(juce::Graphics& _g, const SequencerModel::Rect& _area, const board::MeterLights* _meter);
		void createMidiButton();
		void paintMidiButton(juce::Graphics& _g) const;
		std::string writeMidiFile() const;	// the shown pattern or its selected trigs; the path, empty if there is none
		void paintMenu(juce::Graphics& _g) const;
		void onKeyDown(Rml::Event& _event);
		void applyRestore(const SequencerModel::Restore& _restore);
		void send(const md::RamEdit& _edit);	// as submit, but kept out of undo
		void sendPending();
		void tickMeters(md::RamBridge& _bridge, double _nowMilliseconds);
		void watchShown();
		// Edits that make one step to undo; nullopt, refused for want of lock rows, flashes the lock count.
		void submitAll(const std::optional<std::vector<md::RamEdit>>& _edits);
		juce::Colour launchColour(int _pattern) const;
		bool tickPatterns(double _nowMilliseconds);
		void launch(int _pattern);
		bool pointerToBoard(const Rml::Event& _event, float& _x, float& _y) const;
		void onMouseDown(Rml::Event& _event);
		void onRightDown(Rml::Event& _event, const SequencerModel::Hit& _hit);
		void onDrag(Rml::Event& _event);
		void onMouseUp(bool _commit);
		void onDoubleClick(Rml::Event& _event);
		void onMouseMove(const Rml::Event& _event);
		void onScroll(Rml::Event& _event);
		void setHover(const SequencerModel::Hit& _hit);
		void beginEdit(int _param, std::vector<SequencerModel::PlanRow> _plan);
		// The pointer's position and where it was pressed, in pixels along the direction that raises the value.
		void dragEdit(float _position, float _start, float _perPixel, bool _fine);
		void applyEdit(int _delta);
		void submit(const md::RamEdit& _edit);
		void repaint();

		enum class Gesture
		{
			None,
			Transport,	// the play button is held
			Sweep,		// on a step: a click, or a drag that sweeps a rectangle of trigs
			Paint,		// on an empty step: a trig there and on each step passed
			Erase,		// the right button on a trig: it goes, and so do those passed
			Lane,		// a selected trig's bar: the selected trigs' locks follow the pointer
			Draw,		// another trig's bar: the lock of each trig passed goes to the pointer
			Slider,		// a slider: the selected trigs' locks on each track it reaches, or the kit's value
			Note,		// a note: the selected notes follow the pointer, a semitone at a time
			Move,		// a selected trig: a click, or a drag that moves the selection (alt: copies it)
			Length,		// the pattern's length: up or down, a step at a time
			Mark,		// a mark's row: each step passed takes the first one's new state
			Value		// swing, accent or the tempo: up or down
		};

		Rml::Element& m_body;
		SequencerModel m_model;
		Press m_press;
		Close m_close;
		Open m_openBoard;
		SetKit m_setKit;
		SetMute m_setMute;
		SelectPattern m_selectPattern;
		SetTempo m_setTempo;
		AssignMachine m_assignMachine;
		Default m_default;
		Open m_openMixer;
		Open m_openSamples;
		SequencerModel::HitKind m_valueKind = SequencerModel::HitKind::None;	// Gesture::Value: swing, accent or tempo
		int m_valueStart = 0;
		int m_valueSent = 0;
		Rml::Element* m_board = nullptr;
		juceRmlUi::ElemCanvas* m_canvas = nullptr;
		std::unique_ptr<BoardButton> m_openButton;	// on the panel
		Rml::Element* m_midiButton = nullptr;	// on the board: an element of its own, as RmlUi drags elements
		juceRmlUi::ElemCanvas* m_midiCanvas = nullptr;
		std::unique_ptr<MidiDragSource> m_midiDrag;
		bool m_midiHot = false;
		bool m_overlaysShown = true;	// the MIDI button and the meters' lights
		// The lit lights of the tracks' meters, over the canvas, so that the board is not painted again for them.
		juceRmlUi::ElemCanvas* m_lights = nullptr;
		std::array<board::MeterLights, md::Meters::MaxTracks> m_meters;
		double m_metersAt = 0;
		std::weak_ptr<md::RamBridge> m_bridge;
		md::RamPatternView m_latest;
		bool m_open = false;
		Followed m_followed;
		uint32_t m_lastBlock = 0;
		uint8_t m_lastClock = 0;
		double m_lastClockChange = -1e9;

		Gesture m_gesture = Gesture::None;
		md::RamFlag m_markFlag = md::RamFlag::Accent;
		bool m_markOn = false;
		int m_lastStep = -1;	// the last step a drag reached
		int m_lastValue = 0;	// and the value it drew there
		uint64_t m_reached = 0;	// and every one it has
		SequencerModel::Trig m_placed;	// the trig a click put last, and when
		double m_placedAt = 0;
		SequencerModel::Hit m_pastedAt;	// the step a key pasted at
		std::deque<md::RamEdit> m_pending;	// waiting for room in the bridge's queue
		md::PanelControl m_transport = md::PanelControl::Play;
		float m_downX = 0;
		float m_downY = 0;
		bool m_moved = false;
		SequencerModel::Hit m_downHit;
		bool m_downAdd = false;
		bool m_downRange = false;
		std::vector<SequencerModel::Trig> m_sweepBase;
		std::optional<float> m_dragLast;	// a slider's or lane's drag: where the pointer was, in pixels
		float m_dragValue = 0;	// and how far the value has moved
		int m_editParam = -1;
		std::vector<SequencerModel::PlanRow> m_plan;
		std::vector<std::vector<int>> m_sent;	// per plan row: the last value sent per step, or the kit's
		struct NoteMove
		{
			SequencerModel::Trig trig;
			int start = 0;
			int sent = 0;
		};
		std::vector<NoteMove> m_noteMoves;
		SequencerModel::MovePreview m_move;
		double m_lockFlashUntil = 0;	// a paste or move refused for want of lock rows: the count shows red till then
		bool m_lockFlash = false;
		bool m_clickOnUp = false;	// a note already selected: a click without a drag picks it alone
		int m_lengthStart = 0;
		int m_lengthSent = 0;
		double m_now = 0;
		double m_cuedAt = 0;
		bool m_blink = false;	// a cued pattern's triangle, lit or not
		int m_commandedMutes = -1;	// the mutes last sent to the machine, or what it has when none are on the way
		double m_mutesSentAt = 0;
	};
}
