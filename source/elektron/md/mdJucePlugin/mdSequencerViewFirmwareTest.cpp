// The pattern board in the real editor on the real firmware: open it, then click, double-click, drag and scroll in it
// through RmlUi, and check what lands in the emulated machine's RAM: trigs, locks on one track and on several, and kit
// values, which go through the plugin's parameters; the patterns: another one shown, edited and lengthened while the
// machine plays its own, then launched. Built once per product, as each links its own skin:
// mdSequencerViewFirmwareTest reads GEARMULATOR_MD_FIRMWARE_BIN, mmSequencerViewFirmwareTest
// GEARMULATOR_MM_FIRMWARE_BIN. With GEARMULATOR_SEQUENCER_SNAPSHOT_DIR set, the board is also painted to
// <dir>/board_<md|mm>.png.
#include "mdController.h"
#include "mdEditor.h"
#include "mdPanelDefaults.h"
#include "mdPluginEditorState.h"
#include "mdPluginProcessor.h"
#include "mdSequencerView.h"
#include "mdBoardTestSupport.h"

#include "juceUiLib/messageBox.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlElemCanvas.h"
#include "juceRmlUi/rmlInterfaces.h"

#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/ElementDocument.h"

#include "mdLib/mddevice.h"
#include "mdLib/mdhardware.h"
#include "mdLib/mdpanel.h"
#include "synthLib/romLoader.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace mdJucePlugin
{
	struct SequencerViewTestAccess
	{
		static SequencerView& view(Editor& _editor)
		{
			if(!_editor.m_sequencerView)
				throw std::runtime_error("editor did not create its pattern board");
			return *_editor.m_sequencerView;
		}
		static std::shared_ptr<md::RamBridge> bridge(const Editor& _editor) { return _editor.getRamBridge(); }
		static void serviceBoardTracks(Editor& _editor) { _editor.serviceBoardTracks(); }
		static const SequencerModel& model(const SequencerView& _view) { return _view.m_model; }
		static Rml::Element& board(SequencerView& _view) { return *_view.m_board; }
		static juceRmlUi::ElemCanvas& canvas(SequencerView& _view) { return *_view.m_canvas; }
		static Rml::Element& openButton(SequencerView& _view) { return *_view.m_openButton->element(); }
		static void tick(SequencerView& _view, const std::shared_ptr<md::RamBridge>& _bridge, const double _now)
		{
			_view.tick(_bridge, _now);
		}
		static int peakLight(const SequencerView& _view, const int _track)
		{
			return _view.m_meters[static_cast<size_t>(_track)].peakLight;
		}
		static void paintInto(SequencerView& _view, juce::Image& _image, juce::Graphics& _g)
		{
			_view.paint(_image, _g);
			// The lights over it, unless something is open over both.
			for(int t = 0; t < _view.m_model.tracks() && _view.m_overlaysShown; ++t)
				SequencerView::paintLights(_g, _view.m_model.meterRect(t), &_view.m_meters[static_cast<size_t>(t)]);
		}
	};
}

namespace
{
	using mdJucePlugin::SequencerModel;
	using mdJucePlugin::SequencerViewTestAccess;
	using namespace mdJucePlugin::boardTest;

	class Board
	{
	public:
		Board(Machine& _machine, mdJucePlugin::Editor& _editor, Rml::Context& _context)
			: m_machine(_machine), m_editor(_editor), m_context(_context)
			, m_view(SequencerViewTestAccess::view(_editor))
		{
		}

		const SequencerModel& model() const { return SequencerViewTestAccess::model(m_view); }
		mdJucePlugin::SequencerView& view() { return m_view; }

		// What the editor's presentation timer does, with the machine running in between.
		void settle(const int _ticks = 8)
		{
			for(int i = 0; i < _ticks; ++i)
			{
				m_machine.process(2);
				m_machine.serviceController();
				m_now += 16.0;
				SequencerViewTestAccess::tick(m_view, SequencerViewTestAccess::bridge(m_editor), m_now);
				m_context.Update();
			}
		}

		Rml::Vector2f point(const float _x, const float _y)
		{
			auto& canvas = SequencerViewTestAccess::canvas(m_view);
			const auto offset = canvas.GetAbsoluteOffset(Rml::BoxArea::Content);
			const auto size = canvas.GetBox().GetSize(Rml::BoxArea::Content);
			return {offset.x + _x / model().width() * size.x, offset.y + _y / model().height() * size.y};
		}

		Rml::Vector2f centre(const SequencerModel::Rect& _r) { return point(_r.x + _r.w / 2, _r.y + _r.h / 2); }

		void down(const Rml::Vector2f _p, const int _modifiers = 0)
		{
			m_context.ProcessMouseMove(static_cast<int>(_p.x), static_cast<int>(_p.y), _modifiers);
			m_context.ProcessMouseButtonDown(0, _modifiers);
		}

		void up(const int _modifiers = 0) { m_context.ProcessMouseButtonUp(0, _modifiers); }

		void move(const Rml::Vector2f _p) { m_context.ProcessMouseMove(static_cast<int>(_p.x), static_cast<int>(_p.y), 0); }

		void wheel(const Rml::Vector2f _p, const float _units)
		{
			move(_p);
			m_context.ProcessMouseWheel(Rml::Vector2f(0.0f, _units), 0);
		}

		// Two clicks at one place within half a second are a double click to RmlUi, so a test that clicks twice in
		// one place means it, and clicks elsewhere in between otherwise.
		void click(const Rml::Vector2f _p, const int _modifiers = 0)
		{
			down(_p, _modifiers);
			up(_modifiers);
		}

		void key(const Rml::Input::KeyIdentifier _key, const int _modifiers)
		{
			m_context.ProcessKeyDown(_key, _modifiers);
			m_context.ProcessKeyUp(_key, _modifiers);
		}

		void doubleClick(const Rml::Vector2f _p)
		{
			click(_p);
			click(_p);
		}

		// With the right button, which RmlUi knows as 1.
		void rightDrag(const Rml::Vector2f _from, const Rml::Vector2f _to)
		{
			move(_from);
			m_context.ProcessMouseButtonDown(1, 0);
			constexpr int moves = 24;
			for(int i = 1; i <= moves; ++i)
			{
				const auto t = static_cast<float>(i) / moves;
				move({_from.x + (_to.x - _from.x) * t, _from.y + (_to.y - _from.y) * t});
			}
			m_context.ProcessMouseButtonUp(1, 0);
		}

		void rightClick(const Rml::Vector2f _p) { rightDrag(_p, _p); }

		void drag(const Rml::Vector2f _from, const Rml::Vector2f _to, const int _modifiers = 0)
		{
			down(_from, _modifiers);
			constexpr int moves = 24;
			for(int i = 1; i <= moves; ++i)
			{
				const auto t = static_cast<float>(i) / moves;
				m_context.ProcessMouseMove(static_cast<int>(_from.x + (_to.x - _from.x) * t),
					static_cast<int>(_from.y + (_to.y - _from.y) * t), _modifiers);
			}
			up(_modifiers);
		}

	private:
		Machine& m_machine;
		mdJucePlugin::Editor& m_editor;
		Rml::Context& m_context;
		mdJucePlugin::SequencerView& m_view;
		double m_now = 0.0;
	};

	const md::RamLockRow* findRow(const md::RamPatternView& _view, const int _track, const int _param)
	{
		for(int r = 0; r < _view.rowCount; ++r)
			if(_view.rows[static_cast<size_t>(r)].track == _track && _view.rows[static_cast<size_t>(r)].param == _param)
				return &_view.rows[static_cast<size_t>(r)];
		return nullptr;
	}

	bool trig(const md::RamPatternView& _view, const int _track, const int _step)
	{
		return (_view.trigs[static_cast<size_t>(_track)] >> _step & 1) != 0;
	}

	void run(const md::MachineModel _model, const std::string& _name)
	{
		const bool mm = _model == md::MachineModel::Monomachine;
		Machine machine(_model);
		machine.boot();
		machine.seconds(mm ? 12.0 : 15.0);
		machine.synchronize();

		auto& editorState = static_cast<mdJucePlugin::PluginEditorState&>(
			machine.processor().getOrCreateEditorState());
		auto* const editor = dynamic_cast<mdJucePlugin::Editor*>(editorState.getEditor());
		require(editor != nullptr, "processor did not create the editor");
		auto* const component = editor->getRmlComponent();
		require(component && component->getContext() && component->getDocument(), "editor has no document");
		juceRmlUi::RmlInterfaces::ScopedAccess access(*component);
		auto& context = *component->getContext();
		context.Update();

		// The menu entry is enabled on this firmware; the board opens over the panel, at its size.
		require(editor->isSequencerViewAvailable(), "board not available on the supported firmware");
		auto* const body = component->getDocument();
		const auto ratio = context.GetDensityIndependentPixelRatio();
		const auto panelSize = body->GetBox().GetSize(Rml::BoxArea::Content);
		editor->setSequencerViewOpen(true);
		require(editor->isSequencerViewOpen(), "board did not open");
		Board board(machine, *editor, context);
		board.settle(12);
		const auto boardSize = SequencerViewTestAccess::board(board.view()).GetBox().GetSize(Rml::BoxArea::Content);
		require(body->GetBox().GetSize(Rml::BoxArea::Content) == panelSize, "opening the board resized the body");
		require(std::abs(boardSize.x - panelSize.x) < 1.0f && std::abs(boardSize.y - panelSize.y) < 1.0f,
			"board does not cover the panel");

		const auto& model = board.model();
		require(model.hasView(), "board shows no pattern");
		const auto pattern = model.view().pattern;
		std::cout << "  " << SequencerModel::patternName(pattern) << ", " << model.steps() << " steps, kit \""
			<< model.kitName() << "\", track 1 " << model.trackName(0) << '\n';
		require(model.trackName(0).rfind("Track", 0) != 0, "track 1's machine is not named");

		// With GEARMULATOR_SEQUENCER_SNAPSHOT_DIR set, the board is painted to <dir>/board_<md|mm><_suffix>.png at 2x.
		const auto snapshot = [&](const std::string& _suffix)
		{
			const auto* dir = std::getenv("GEARMULATOR_SEQUENCER_SNAPSHOT_DIR");
			if(!dir || !*dir)
				return;
			auto& canvas = SequencerViewTestAccess::canvas(board.view());
			const auto size = canvas.GetBox().GetSize(Rml::BoxArea::Content);
			juce::Image image(juce::Image::ARGB, static_cast<int>(size.x * 2), static_cast<int>(size.y * 2), true);
			{
				juce::Graphics g(image);
				g.addTransform(juce::AffineTransform::scale(2.0f));
				SequencerViewTestAccess::paintInto(board.view(), image, g);
			}
			const auto file = juce::File(dir).getChildFile("board_" + std::string(mm ? "mm" : "md") + _suffix + ".png");
			file.deleteFile();
			juce::FileOutputStream out(file);
			require(out.openedOk() && juce::PNGImageFormat().writeImageToStream(image, out), "snapshot not written");
			std::cout << "  snapshot " << file.getFullPathName() << '\n';
		};

		// One click puts a trig and a right click takes it away, on the first track after track 1 with four free steps
		// in a row.
		int track = -1, run = -1;
		for(int tr = 1; tr < model.tracks() && run < 0; ++tr)
			for(int s = 0; s + 3 < model.steps() && run < 0; ++s)
				if(!model.trig(tr, s) && !model.trig(tr, s + 1) && !model.trig(tr, s + 2) && !model.trig(tr, s + 3))
				{
					track = tr;
					run = s;
				}
		require(run >= 0, "no track has four free steps in a row");
		const auto cell = [&](const int _track, const int _step) { return board.centre(model.cell(_track, _step)); };
		const auto rowPoint = [&](const int _track, const float _x)
		{
			return board.point(_x, model.rowTop(_track) + model.rowHeight() / 2);
		};
		const auto four = 0xfull << run;
		const auto trigsOf = [&](const int _track)
		{
			return machine.readPattern(pattern).trigs[static_cast<size_t>(_track)];
		};
		const auto trigsBefore = trigsOf(track);
		board.click(cell(track, run));
		board.settle();
		require(trig(machine.readPattern(pattern), track, run) && model.trig(track, run) && model.track() == track,
			"a click added no trig");
		board.rightClick(cell(track, run));
		board.settle();
		require(!trig(machine.readPattern(pattern), track, run) && !model.trig(track, run),
			"a right click did not remove it");
		// A drag over empty steps puts one on each, quick as it is, and a right drag takes them all away; each is one
		// step to undo.
		board.drag(cell(track, run), cell(track, run + 3));
		board.settle();
		require(trigsOf(track) == (trigsBefore | four), "a drag did not put the four trigs");
		board.rightDrag(cell(track, run), cell(track, run + 3));
		board.settle();
		require(trigsOf(track) == trigsBefore, "a right drag did not take the four trigs away");
		board.key(Rml::Input::KI_Z, Rml::Input::KM_META);
		board.settle();
		require(trigsOf(track) == (trigsBefore | four), "undo did not bring the four trigs back at once");
		board.key(Rml::Input::KI_Z, Rml::Input::KM_META);
		board.settle();
		require(trigsOf(track) == trigsBefore, "undo did not take the four trigs away at once");
		// The second click of a double click leaves the trig the first one put.
		board.doubleClick(cell(track, run));
		board.settle();
		require(model.trig(track, run), "a double click on an empty step left no trig");
		board.drag(cell(track, run + 1), cell(track, run + 3));
		board.settle();
		{
			const auto view = machine.readPattern(pattern);
			for(int s = run; s <= run + 3; ++s)
				require(trig(view, track, s), "no trig on step " + std::to_string(s + 1));
			if(mm)
			{
				// A new MM trig takes the note of the trig before it on its track.
				const auto& notes = view.notes[static_cast<size_t>(track)];
				const auto note = notes[static_cast<size_t>(run)];
				require(note != 0xff && notes[static_cast<size_t>(run + 1)] == note, "MM note of a new trig");
				std::cout << "  new trigs on track " << track + 1 << " carry note " << static_cast<int>(note) << '\n';
			}
		}

		std::cout << "  click, drag, right click and right drag put and take away trigs\n";

		// With shift a drag along the track sweeps all four into the selection.
		board.drag(cell(track, run), cell(track, run + 3), Rml::Input::KM_SHIFT);
		board.settle(2);
		require(model.pickedSteps(track) == std::vector<int>{run, run + 1, run + 2, run + 3}
			&& model.linked() == std::vector<int>{track}, "sweep did not select the four trigs");

		// The "+" after the locked parameters opens every parameter; volume's lane shows under the steps.
		const auto volume = mm ? 13 : 17;
		const auto menuItem = [&](const int _param) -> SequencerModel::MenuItem
		{
			for(const auto& c : model.menuColumns())
				for(const auto& item : c.items)
					if(item.param == _param)
						return item;
			throw std::runtime_error("menu has no parameter " + std::to_string(_param));
		};
		board.click(board.centre(model.laneMenuButton()));
		board.settle(2);
		require(model.menuOpen(), "the button did not open the menu");
		board.click(board.point(3.0f, 3.0f));
		board.settle(2);
		require(!model.menuOpen(), "a click outside did not close the menu");
		board.click(board.centre(model.laneMenuButton()));
		board.settle(2);
		board.move(board.centre(menuItem(volume).row));
		board.settle(2);
		snapshot("_menu");
		board.click(board.centre(menuItem(volume).row));
		board.settle(2);
		require(!model.menuOpen() && model.param() == volume, "the menu did not show volume's lane");
		// The groups of sliders of the MM take turns.
		const auto slider = [&](const int _param)
		{
			for(int p = 0; p < model.groupPages() && model.sliderRect(_param).empty(); ++p)
			{
				board.click(board.centre(model.groupPageRect(p)));
				board.settle(1);
			}
			const auto r = model.sliderRect(_param);
			require(!r.empty(), "no slider for the parameter");
			return board.centre(r);
		};

		// Dragging the volume slider moves all four selected trigs by the same amount.
		const auto base = model.base(track, volume);
		require(base >= 0, "no kit volume");
		const auto dir = base > 100 ? -1 : 1;
		const auto locks = [&](const int _track, const int _step)
		{
			const auto* row = findRow(machine.readPattern(pattern), _track, volume);
			return row ? static_cast<int>(row->values[static_cast<size_t>(_step)]) : 0xff;
		};
		const auto sliderDrag = [&](const int _param, const int _units)
		{
			// Across, the slider's width is the whole range.
			const auto from = slider(_param);
			const auto dp = model.sliderRect(_param).w / SequencerModel::g_maxValue * static_cast<float>(_units);
			board.drag(from, {from.x + std::round(dp * ratio), from.y});
			board.settle();
		};
		const auto lockedNow = [&]
		{
			std::vector<int> v;
			for(int s = run; s <= run + 3; ++s)
				v.push_back(locks(track, s));
			return v;
		};
		const auto beforeDrag = lockedNow();
		require(!model.editsKit(), "with trigs selected the sliders edit the kit");
		sliderDrag(volume, 10 * dir);
		const auto vb = base + 10 * dir;
		for(int s = run; s <= run + 3; ++s)
			require(std::abs(locks(track, s) - vb) <= 1, "slider drag: step " + std::to_string(s + 1) + " locked to "
				+ std::to_string(locks(track, s)) + ", not " + std::to_string(vb));
		std::cout << "  slider drag locked four trigs to " << locks(track, run) << " (kit " << base << ")\n";

		// Undo puts the four locks back as they were before the drag and redo as it left them; so do the keys.
		const auto afterDrag = lockedNow();
		require(model.canUndo() && !model.canRedo(), "the drag is not one step to undo");
		board.click(board.centre(model.undoButton()));
		board.settle();
		require(lockedNow() == beforeDrag, "undo did not put the locks back");
		board.click(board.centre(model.redoButton()));
		board.settle();
		require(lockedNow() == afterDrag, "redo did not lock them again");
		board.key(Rml::Input::KI_Z, Rml::Input::KM_META);
		board.settle();
		require(lockedNow() == beforeDrag, "Cmd+Z did not undo");
		board.key(Rml::Input::KI_Z, Rml::Input::KM_META | Rml::Input::KM_SHIFT);
		board.settle();
		require(lockedNow() == afterDrag, "Cmd+Shift+Z did not redo");
		// A trig taken away and brought back by undo keeps its lock.
		board.doubleClick(cell(track, run));
		board.settle();
		require(!trig(machine.readPattern(pattern), track, run), "a double click did not take the trig away");
		board.click(board.centre(model.undoButton()));
		board.settle();
		require(trig(machine.readPattern(pattern), track, run) && locks(track, run) == afterDrag[0],
			"undo did not bring the trig back with its lock");
		std::cout << "  undo and redo, by button and key, put the locks back and on again; a trig comes back locked\n";

		// Copy and paste: the four locked trigs, pasted at four empty steps, locks and all. Then, that undone, a drag
		// moves them there instead, and undo brings them back.
		int free = -1;
		for(int s = 0; s + 3 < model.steps() && free < 0; ++s)
		{
			auto empty = s > run + 3 || s + 3 < run;
			for(int k = 0; k < 4; ++k)
				empty = empty && !trig(machine.readPattern(pattern), track, s + k);
			if(empty)
				free = s;
		}
		require(free >= 0, "no four empty steps to paste to");
		const auto pickFour = [&]
		{
			board.click(rowPoint(track, 50.0f));	// or two clicks on one trig may be a double click
			board.click(cell(track, run));
			board.click(cell(track, run + 3), Rml::Input::KM_SHIFT);
			board.settle(2);
			require(model.pickedSteps(track).size() == 4 && model.picked().size() == 4, "a shift click did not pick the four trigs but "
				+ std::to_string(model.picked().size()));
		};
		const auto landedAt = [&](const int _at)
		{
			const auto view = machine.readPattern(pattern);
			for(int k = 0; k < 4; ++k)
				if(!trig(view, track, _at + k) || locks(track, _at + k) != afterDrag[static_cast<size_t>(k)])
					return false;
			return true;
		};
		const auto goneFrom = [&](const int _at)
		{
			const auto view = machine.readPattern(pattern);
			for(int k = 0; k < 4; ++k)
				if(trig(view, track, _at + k))
					return false;
			return true;
		};
		pickFour();
		board.key(Rml::Input::KI_C, Rml::Input::KM_META);
		board.move(cell(track, free));
		board.settle(2);
		board.key(Rml::Input::KI_V, Rml::Input::KM_META);
		board.settle();
		require(landedAt(free) && landedAt(run), "the paste did not land with its locks");
		require(model.picked().size() == 4 && model.picked().front().step == free, "the pasted trigs are not picked");
		board.key(Rml::Input::KI_Z, Rml::Input::KM_META);
		board.settle();
		require(goneFrom(free) && landedAt(run), "undo did not take the paste away");
		pickFour();
		board.drag(cell(track, run), cell(track, free));
		board.settle();
		require(landedAt(free) && goneFrom(run), "the drag did not move the trigs with their locks");
		board.key(Rml::Input::KI_Z, Rml::Input::KM_META);
		board.settle();
		require(landedAt(run) && goneFrom(free), "undo did not move them back");
		// With alt the drag copies them.
		pickFour();
		board.drag(cell(track, run), cell(track, free), Rml::Input::KM_ALT);
		board.settle();
		require(landedAt(free) && landedAt(run), "an alt drag did not copy the trigs");
		board.key(Rml::Input::KI_Z, Rml::Input::KM_META);
		board.settle();
		std::cout << "  copy, paste and a drag move four trigs with their locks to step " << free + 1 << "; undo puts them back\n";

		// The buttons do the same: copy and clear the selected trigs, then paste them back at the first one's step.
		pickFour();
		const auto button = [&](const SequencerModel::Rect& _r)
		{
			board.click(board.centre(_r));
			board.settle();
		};
		const auto full = trigsOf(track);
		button(model.copyButton());
		button(model.clearButton());
		require(goneFrom(run), "the button did not clear the selected trigs");
		if(model.scope() == SequencerModel::Scope::Pattern)
			button(model.scopeButton());
		// With none selected they work on the track: a copy, a step later and back, cleared and pasted.
		const auto whole = trigsOf(track);
		const auto finalStep = model.steps() - 1;
		require(model.scope() == SequencerModel::Scope::Track, "the buttons are not for the track");
		button(model.laterButton());
		const auto mask = finalStep == 63 ? ~0ull : (1ull << model.steps()) - 1;
		require(trigsOf(track) == (((whole << 1) | (whole >> finalStep & 1)) & mask), "the track did not move a step later");
		button(model.earlierButton());
		require(trigsOf(track) == whole, "the track did not move back");
		// Moving a track with no trigs is no step to undo.
		for(int k = 0; k < 3 && trigsOf(track) != full; ++k)
			button(model.undoButton());
		require(landedAt(run) && trigsOf(track) == full, "undo did not bring the cleared trigs back");
		board.click(rowPoint(track, 50.0f));
		board.settle(2);
		button(model.copyButton());
		button(model.clearButton());
		require(trigsOf(track) == 0, "the button did not clear the track");
		button(model.pasteButton());
		require(trigsOf(track) == full && landedAt(run), "the paste did not bring the track back with its locks");
		std::cout << "  the buttons copy, clear, paste and move trigs and tracks\n";

		// Marks, in their rows under the steps. A drag across slide's row sets four steps; undo takes them away. On the
		// MD, swing's switch plays the pattern's steps for every track.
		const auto slideRow = mm ? 0 : 1;
		require(model.markFlag(slideRow) == md::RamFlag::Slide, "slide's row");
		const auto slides = [&]
		{
			const auto v = machine.readPattern(pattern);
			return mm ? v.mmTrigs[static_cast<size_t>(md::RamMmTrig::Slide)][static_cast<size_t>(track)]
				: md::effectiveFlags(v, md::RamFlag::Slide, track);
		};
		const auto slidesBefore = slides();
		int s0 = 0;
		while(s0 + 3 < model.steps() && (slidesBefore >> s0 & 0xf) != 0)
			++s0;
		require(s0 + 3 < model.steps(), "no four steps without slide");
		board.drag(board.centre(model.markCell(slideRow, s0)), board.centre(model.markCell(slideRow, s0 + 3)));
		board.settle();
		const auto fourSlides = 0xfull << s0;
		require(slides() == (slidesBefore | fourSlides) && model.mark(track, s0 + 3, md::RamFlag::Slide),
			"the drag did not set slide on four steps");
		snapshot("_marks");
		board.key(Rml::Input::KI_Z, Rml::Input::KM_META);
		board.settle();
		require(slides() == slidesBefore, "undo did not take the slides away");
		if(!mm)
		{
			const auto allOn = [&] { return (machine.readPattern(pattern).flagsAllOn >> 2 & 1) != 0; };
			const auto was = allOn();
			board.click(board.centre(model.markAllRect(2)));
			board.settle();
			require(allOn() != was && model.markAll(md::RamFlag::Swing) != was, "swing's switch did not change");
			board.click(board.centre(model.markAllRect(2)));
			board.settle();
			require(allOn() == was, "swing's switch did not change back");
		}
		std::cout << "  marks: a drag set slide on steps " << s0 + 1 << " to " << s0 + 4 << " and undo cleared them\n";

		// In the lane, a drag on one picked trig moves it alone.
		const auto laneX = [&](const int _step) { return model.stepX(_step) + model.stepWidth() / 2; };
		const auto laneY = [&](const int _value) { return model.laneValueY(_value); };
		board.click(cell(track, run + 1));
		board.settle(2);
		require(model.picked() == std::vector<SequencerModel::Trig>{{track, run + 1}}, "click did not pick one trig");
		board.drag(board.point(laneX(run + 1), laneY(locks(track, run + 1))), board.point(laneX(run + 1), laneY(30)));
		board.settle();
		const auto inner = model.laneTravel() * ratio;
		const auto tolerance = static_cast<int>(std::ceil(SequencerModel::g_maxValue / inner)) + 1;
		const auto v1 = locks(track, run + 1);
		require(std::abs(v1 - 30) <= tolerance, "lane drag locked " + std::to_string(v1) + ", not 30");
		require(locks(track, run) == locks(track, run + 2) && locks(track, run + 2) == locks(track, run + 3)
			&& std::abs(locks(track, run) - vb) <= 1, "lane drag moved other trigs");
		std::cout << "  lane drag locked one trig to " << v1 << '\n';

		// Across the bars of trigs that are not selected it draws: each goes to the pointer's height as it passes, and
		// that is one step to undo. A right click on a bar clears its lock.
		{
			const auto beforeDraw = lockedNow();
			board.click(rowPoint(track, 50.0f));
			board.settle(2);
			board.drag(board.point(laneX(run), laneY(20)), board.point(laneX(run + 3), laneY(110)));
			board.settle();
			const auto drawn = lockedNow();
			for(int k = 0; k < 4; ++k)
				require(std::abs(drawn[static_cast<size_t>(k)] - (20 + 30 * k)) <= 17 && (k == 0
					|| drawn[static_cast<size_t>(k)] > drawn[static_cast<size_t>(k - 1)]),
					"drawing locked step " + std::to_string(run + k + 1) + " to " + std::to_string(drawn[static_cast<size_t>(k)]));
			snapshot("_drawn");
			board.rightClick(board.point(laneX(run + 2), laneY(10)));
			board.settle();
			require(locks(track, run + 2) == 0xff && locks(track, run + 1) == drawn[1],
				"a right click did not clear one bar's lock");
			board.key(Rml::Input::KI_Z, Rml::Input::KM_META);
			board.key(Rml::Input::KI_Z, Rml::Input::KM_META);
			board.settle();
			require(lockedNow() == beforeDraw, "undo did not put the drawn locks back");
			// As quick as the pointer may be, no bar from where it started is left out.
			board.click(rowPoint(track, 50.0f));	// or this press makes a double click with the last drag's
			board.down(board.point(laneX(run), laneY(20)));
			board.move(board.point(laneX(run + 3), laneY(110)));
			board.up();
			board.settle();
			const auto quick = lockedNow();
			for(int k = 0; k < 4; ++k)
				require(std::abs(quick[static_cast<size_t>(k)] - (20 + 30 * k)) <= 3, "a quick drag drew "
					+ std::to_string(quick[static_cast<size_t>(k)]) + " on step " + std::to_string(run + k + 1));
			board.key(Rml::Input::KI_Z, Rml::Input::KM_META);
			board.settle();
			require(lockedNow() == beforeDraw, "undo did not put the quickly drawn locks back");
			board.click(cell(track, run + 1));
			board.settle(2);
			std::cout << "  drawing over four bars locked " << drawn[0] << ", " << drawn[1] << ", " << drawn[2] << ", "
				<< drawn[3] << '\n';
		}

		// Shift-click picks from there to the last; the slider then moves all three, keeping their spread.
		board.click(cell(track, run + 3), Rml::Input::KeyModifier::KM_SHIFT);
		board.settle(2);
		require(model.pickedSteps(track) == std::vector<int>{run + 1, run + 2, run + 3}, "shift-click range");
		const auto before = locks(track, run + 2);
		sliderDrag(volume, -5);
		require(std::abs(locks(track, run + 1) - (v1 - 5)) <= 1 && std::abs(locks(track, run + 2) - (before - 5)) <= 1
			&& locks(track, run + 3) == locks(track, run + 2) && std::abs(locks(track, run) - vb) <= 1,
			"slider drag on a range");

		// Three trigs picked and locked, with the pointer over one segment.
		board.move(board.point(laneX(run + 2), laneY(locks(track, run + 2))));
		board.settle(1);
		require(model.hover().kind == SequencerModel::HitKind::Lane && model.hover().step == run + 2,
			"no hover on the lane segment");
		snapshot("");

		// A double click in the lane on a picked trig clears the lock on all of them; on the slider, on the picked.
		board.doubleClick(board.point(laneX(run + 2), laneY(locks(track, run + 2))));
		board.settle();
		require(locks(track, run + 1) == 0xff && locks(track, run + 2) == 0xff && locks(track, run + 3) == 0xff
			&& locks(track, run) != 0xff, "lane double click did not clear the picked trigs' locks");
		board.click(cell(track, run));
		board.settle(2);
		require(model.picked() == std::vector<SequencerModel::Trig>{{track, run}}, "click did not pick the first trig");
		board.doubleClick(slider(volume));
		board.settle();
		require(locks(track, run) == 0xff, "slider double click did not clear the lock");

		// With no trig selected, or with the switch on the kit, a slider turns the kit's value, through the plugin's
		// parameter, as on the machine.
		require(!model.picked().empty(), "the trig is not selected any more");
		board.click(board.centre(model.kitSwitch()));
		board.settle(2);
		require(model.editsKit() && !model.picked().empty(), "the switch did not go to the kit");
		const auto kitBefore = static_cast<int>(machine.readKit().params[static_cast<size_t>(track)][volume]);
		require(kitBefore == base, "kit volume in RAM is not the board's");
		sliderDrag(volume, 6 * dir);
		board.settle(20);
		const auto kitAfter = static_cast<int>(machine.readKit().params[static_cast<size_t>(track)][volume]);
		require(std::abs(kitAfter - (base + 6 * dir)) <= 1, "slider drag set the kit volume to " + std::to_string(kitAfter)
			+ ", not " + std::to_string(base + 6 * dir));
		require(model.base(track, volume) == kitAfter && locks(track, run) == 0xff, "kit edit left a lock or a stale view");
		std::cout << "  kit volume " << kitBefore << " -> " << kitAfter << '\n';
		board.click(board.centre(model.trigsSwitch()));
		board.settle(2);
		require(!model.editsKit(), "the switch did not go back to the trigs");
		board.click(rowPoint(track, 50.0f));
		board.settle(2);
		require(model.picked().empty() && model.editsKit() && model.track() == track, "a click on the name kept the trigs");

		// The level is a slider too; a double click on one gives the kit the value the machine starts with.
		{
			const auto level = [&] { return static_cast<int>(machine.readKit().levels[static_cast<size_t>(track)]); };
			const auto was = level();
			const auto by = was > 90 ? -20 : 20;
			sliderDrag(model.levelParam(), by);
			board.settle(20);
			require(std::abs(level() - (was + by)) <= 1 && model.base(track, model.levelParam()) == level(),
				"the level went to " + std::to_string(level()) + ", not " + std::to_string(was + by));
			board.doubleClick(slider(model.levelParam()));
			board.settle(20);
			require(level() == mdJucePlugin::panelDefaults::level(_model), "a double click did not give the default level");
			std::cout << "  level " << was << " -> " << was + by << " -> " << level() << " by a double click\n";
		}

		// With the machine's MIDI channel off neither a mute nor a kit value gets there. The board says so and offers
		// to turn it on, once however long the drag; after that both work.
		{
			genericUI::MessageBox::setHeadless(true);
			auto& controller = dynamic_cast<mdJucePlugin::Controller&>(machine.processor().getController());
			const auto offers = []
			{
				std::vector<genericUI::MessageBox::Dialog> open;
				for(const auto& dialog : genericUI::MessageBox::getDialogs())
					if(dialog.open)
						open.push_back(dialog);
				return open;
			};
			machine.withDevice([](md::Device& _device)
			{
				md::MicrocontrollerRamBridgeMemory memory(_device.getHardware().getUC());
				_device.getRamBridge()->writeBaseChannel(memory, 0x7f);
			});
			controller.loadGlobal(0);
			controller.requestAutomationState();
			for(int k = 0; k < 100 && controller.getAutomationBaseChannel() < 16; ++k)
				board.settle();
			require(controller.getAutomationBaseChannel() == 0x7f && machine.processor().isMidiChannelOff(),
				"the machine's channel did not turn off: " + std::to_string(controller.getAutomationBaseChannel()) + " " + std::to_string(machine.processor().isMidiChannelOff()));
			sliderDrag(volume, -5 * dir);
			require(offers().size() == 1, "the slider offered the channel " + std::to_string(offers().size()) + " times");
			require(machine.readKit().params[static_cast<size_t>(track)][volume] == kitAfter, "a kit value got through");
			require(genericUI::MessageBox::answer(offers().front().id, genericUI::MessageBox::Result::Yes), "no answer");
			for(int k = 0; k < 100 && controller.getAutomationBaseChannel() > 15; ++k)
				board.settle();
			require(controller.getAutomationBaseChannel() == 0 && !machine.processor().isMidiChannelOff(),
				"the machine's channel did not turn on");
			board.settle(40);
			require(std::abs(machine.readKit().params[static_cast<size_t>(track)][volume] - (kitAfter - 5 * dir)) <= 1,
				"the slider's value did not follow");
			board.click(board.centre(model.muteRect(track)));
			board.settle(20);
			require(machine.readMutes() == 1 << track && offers().empty(), "no mute with the channel on");
			board.click(board.centre(model.muteRect(track)));
			board.settle(20);
			require(machine.readMutes() == 0, "no unmute with the channel on");
			sliderDrag(volume, 5 * dir);
			board.settle(20);
			std::cout << "  channel off: offered, turned on, slider and mute work\n";
		}

		// Two tracks picked by name: the slider turns both kits.
		// The other track needs a free step for a trig of its own below.
		int other = -1;
		for(int t = 1; t < model.tracks() && other < 0; ++t)
			for(int s = 0; s < model.steps() && other < 0 && t != track; ++s)
				if(!model.trig(t, s))
					other = t;
		require(other >= 0, "no other track has a free step");
		board.click(rowPoint(track, 50.0f));
		board.click(rowPoint(other, 50.0f), Rml::Input::KeyModifier::KM_META);
		board.settle(2);
		require(model.linked() == std::vector<int>{std::min(track, other), std::max(track, other)}, "two tracks by name");
		const auto kitA = model.base(track, volume), kitB = model.base(other, volume);
		const auto both = std::max(kitA, kitB) > 110 ? -1 : 1;
		sliderDrag(volume, 8 * both);
		board.settle(20);
		const auto kit = machine.readKit();
		require(std::abs(kit.params[static_cast<size_t>(track)][volume] - (kitA + 8 * both)) <= 1
			&& std::abs(kit.params[static_cast<size_t>(other)][volume] - (kitB + 8 * both)) <= 1,
			"linked slider did not turn both kits");
		std::cout << "  linked kit volumes " << kitA << ", " << kitB << " -> "
			<< static_cast<int>(kit.params[static_cast<size_t>(track)][volume]) << ", "
			<< static_cast<int>(kit.params[static_cast<size_t>(other)][volume]) << '\n';

		// Trigs picked on both tracks: one drag locks both.
		int otherStep = -1;
		for(int s = 0; s < model.steps() && otherStep < 0; ++s)
			if(!model.trig(other, s))
				otherStep = s;
		require(otherStep >= 0, "no free step on the other track");
		board.click(cell(other, otherStep));
		board.settle();
		require(model.trig(other, otherStep), "no trig added on the other track");
		board.click(cell(track, run));
		board.click(cell(other, otherStep), Rml::Input::KeyModifier::KM_META);
		board.settle(2);
		require(model.picked().size() == 2, "two trigs on two tracks not picked");
		const auto startA = model.value(track, run, volume), startB = model.value(other, otherStep, volume);
		sliderDrag(volume, -7 * both);
		require(std::abs(locks(track, run) - (startA - 7 * both)) <= 1
			&& std::abs(locks(other, otherStep) - (startB - 7 * both)) <= 1, "linked slider did not lock both trigs");
		std::cout << "  linked locks " << locks(track, run) << ", " << locks(other, otherStep) << '\n';

		// The current track and the lanes' parameters go to the processor as they change and are saved with the project; a
		// project that is loaded brings its own back.
		board.click(rowPoint(track, 50.0f));
		board.settle(2);
		SequencerViewTestAccess::serviceBoardTracks(*editor);
		const auto saved = board.view().saveTracks();
		require(!saved.empty() && machine.processor().getBoardTracks() == saved, "the processor has not the board's view");
		{
			juce::MemoryBlock state;
			static_cast<juce::AudioProcessor&>(machine.processor()).getStateInformation(state);
			const std::string bytes(static_cast<const char*>(state.getData()), state.getSize());
			require(bytes.find("SEQV") != std::string::npos && bytes.find(saved) != std::string::npos,
				"the project does not hold the board's view");
		}
		machine.processor().restoreBoardTracks("t " + std::to_string(other) + "\np " + std::to_string(other) + " 3\n");
		SequencerViewTestAccess::serviceBoardTracks(*editor);
		require(model.track() == other && model.param() == 3, "a loaded project's view did not reach the board");
		// What 1.0.4 and earlier wrote: tracks folded or open, which there are none of now.
		machine.processor().restoreBoardTracks(std::to_string(track) + " 1 " + std::to_string(volume) + " -\n");
		SequencerViewTestAccess::serviceBoardTracks(*editor);
		require(model.track() == 0, "an old project's view is not the board's as it starts");
		board.click(rowPoint(other, 50.0f));
		board.settle(2);
		SequencerViewTestAccess::serviceBoardTracks(*editor);
		require(machine.processor().getBoardTracks() == board.view().saveTracks() && model.track() == other,
			"another track did not reach the processor");
		std::cout << "  board view saved and restored\n";

		// Mute and solo reach the machine as its own mutes: a solo mutes every other track, and ending it puts back
		// what was muted.
		const auto all = (1 << model.tracks()) - 1;
		require(machine.readMutes() == 0, "a track is muted already");
		board.click(board.centre(model.muteRect(other)));
		board.settle(20);
		require(machine.readMutes() == 1 << other && model.muted(other) && model.silent(other),
			"mute did not reach the machine");
		board.click(board.centre(model.soloRect(track)));
		board.settle(20);
		require(machine.readMutes() == (all & ~(1 << track)) && model.soloed(track), "solo did not mute the rest");
		snapshot("_solo");
		board.click(board.centre(model.soloRect(track)));
		board.settle(20);
		require(machine.readMutes() == 1 << other && model.muted(other) && !model.soloed(track),
			"ending the solo did not put the mutes back");
		board.click(board.centre(model.muteRect(other)));
		board.settle(20);
		require(machine.readMutes() == 0 && !model.silent(other) && !model.mutesPending(),
			"unmute did not reach the machine");
		std::cout << "  mute and solo on the machine\n";

		if(mm)
		{
			// The notes lane: a note dragged up two semitones moves on the machine; a click off the notes puts a trig
			// with that note on an empty step, and a right click on a note takes it away. The wheel moves the notes.
			board.click(rowPoint(track, 50.0f));
			board.settle(4);
			int s0 = -1, empty = -1;
			for(int s = 0; s < model.endStep(); ++s)
			{
				if(s0 < 0 && model.note(track, s) >= 0 && !model.noteRect(s).empty())
					s0 = s;
				if(!model.trig(track, s))
					empty = s;
			}
			require(s0 >= 0 && empty >= 0, "no note on the track, or no empty step");
			const auto n0 = model.note(track, s0);
			const auto noteOf = [&](const int _step)
			{
				return static_cast<int>(machine.readPattern(pattern).notes[static_cast<size_t>(track)][static_cast<size_t>(_step)]);
			};
			const auto from = board.centre(model.noteRect(s0));
			board.drag(from, {from.x, from.y - 2.0f * model.semitone() * ratio});
			board.settle(4);
			require(noteOf(s0) == n0 + 2 && model.note(track, s0) == n0 + 2,
				"note drag set the note to " + std::to_string(noteOf(s0)) + ", not " + std::to_string(n0 + 2));
			const auto target = n0 - 1;
			board.click(board.point(model.stepX(empty) + model.stepWidth() / 2, model.noteY(target) + model.semitone() / 2));
			board.settle(4);
			require(trig(machine.readPattern(pattern), track, empty) && noteOf(empty) == target,
				"a click in the notes lane did not add the note");
			snapshot("_notes");
			const auto low = model.noteLow();
			board.wheel(board.centre(model.noteRect(empty)), -1.0f);
			board.settle(2);
			require(model.noteLow() > low, "the wheel did not move the notes");
			board.wheel(board.centre(model.noteRect(empty)), 1.0f);
			board.settle(2);
			require(model.noteLow() == low, "the wheel did not move the notes back");
			board.rightClick(board.centre(model.noteRect(empty)));
			board.settle(4);
			require(!trig(machine.readPattern(pattern), track, empty), "a right click on a note did not take it away");
			std::cout << "  note " << SequencerModel::noteName(n0) << " dragged to "
				<< SequencerModel::noteName(n0 + 2) << ", added and removed on step " << empty + 1 << '\n';

			// A scale: the one a semitone below the note, major, has it not. Chosen, it changes no note; "Fit to
			// scale" does, and the buttons move the track's notes. Each is one step to undo.
			const auto press = [&](const SequencerModel::Rect& _r)
			{
				board.click(board.centre(_r));
				board.settle(4);
			};
			const auto root = (n0 + 1) % 12;
			press(model.scaleButton());
			require(model.scalesOpen(), "the scales did not open");
			press(model.scaleRootRect(root));
			press(model.scaleCellRect(1));
			board.click(board.point(model.width() - 4.0f, model.height() - 4.0f));
			board.settle(4);
			require(!model.scalesOpen() && model.scale() == 1 && model.scaleRoot() == root, "the scale was not chosen");
			press(model.scaleLockButton());
			require(model.scaleLock() && noteOf(s0) == n0 + 2, "the lock did not go on, or changed a note");
			snapshot("_scale");
			press(model.fitScaleButton());
			require(noteOf(s0) == n0 + 1 && model.note(track, s0) == n0 + 1, "the note did not go to the scale");
			press(model.noteShiftButton(12));
			require(noteOf(s0) == n0 + 13, "the note did not go up an octave");
			press(model.noteShiftButton(1));
			require(noteOf(s0) == n0 + 15, "the note did not go up a step of the scale");
			const auto at = board.centre(model.noteRect(s0));
			board.drag(at, {at.x, at.y - 1.0f * model.semitone() * ratio});
			board.settle(4);
			require(noteOf(s0) == n0 + 15, "a drag left the scale");
			press(model.undoButton());
			press(model.undoButton());
			press(model.undoButton());
			require(noteOf(s0) == n0 + 2, "undo did not bring the note back");
			press(model.scaleButton());
			press(model.scaleCellRect(0));
			board.click(board.point(model.width() - 4.0f, model.height() - 4.0f));
			board.settle(4);
			std::cout << "  scale " << SequencerModel::noteName(root) << " major: fitted, moved and undone\n";
		}

		// Patterns. A bank's letter shows its sixteen; a click on one shows it and the board stops following the
		// machine's. Edits and the length go to the pattern shown, while the machine plays its own undisturbed; a
		// pattern's launch triangle makes the machine play it, at its own pattern's end.
		const auto playState = [&] { return SequencerViewTestAccess::bridge(*editor)->latestPlay(); };
		require(model.shownPattern() == pattern && model.following(), "the board does not follow the machine");
		const auto shown = (pattern + 25) % SequencerModel::g_patterns;
		const auto showBankOf = [&](const int _pattern)
		{
			board.click(board.centre(model.bankRect(_pattern / SequencerModel::g_patternColumns)));
			board.settle(2);
			require(!model.patternCell(_pattern).empty(), "a bank's letter did not show its patterns");
		};
		const auto nameOf = [&](const int _pattern)
		{
			const auto r = model.patternCell(_pattern);
			return board.point(r.right() - 6.0f, r.y + r.h / 2);
		};
		const auto launchOf = [&](const int _pattern)
		{
			const auto r = model.patternCell(_pattern);
			return board.point(r.x + SequencerModel::g_patternLaunch / 2, r.y + r.h / 2);
		};
		showBankOf(shown);
		require(model.shownPattern() == pattern && model.following(), "another bank changed the pattern shown");
		board.click(nameOf(shown));
		board.settle(4);
		require(model.shownPattern() == shown && !model.following() && model.view().pattern == shown,
			"a click in the patterns did not show " + SequencerModel::patternName(shown));
		require(playState().pattern == pattern, "showing a pattern changed the machine's");
		const auto machineBefore = machine.readPattern(pattern);

		// A trig on the pattern shown, and its length eight steps longer, or shorter from 64.
		int freeTrack = -1, freeStep = -1;
		for(int t = 0; t < model.tracks() && freeStep < 0; ++t)
			for(int s = 0; s < model.endStep() && freeStep < 0; ++s)
				if(!model.trig(t, s))
				{
					freeTrack = t;
					freeStep = s;
				}
		require(freeStep >= 0, "no free step on " + SequencerModel::patternName(shown));
		board.click(cell(freeTrack, freeStep));
		board.settle(4);
		require(trig(machine.readPattern(shown), freeTrack, freeStep) && model.trig(freeTrack, freeStep),
			"no trig on the pattern shown");
		const auto shownLength = model.steps();
		const auto newLength = shownLength > 56 ? shownLength - 8 : shownLength + 8;
		const auto lengthAt = board.centre(model.lengthBox());
		board.drag(lengthAt, {lengthAt.x, lengthAt.y - static_cast<float>(newLength - shownLength)
			* SequencerModel::g_lengthDrag * ratio});
		board.settle(4);
		require(machine.readPattern(shown).length == newLength && model.steps() == newLength, "the length box set "
			+ std::to_string(machine.readPattern(shown).length) + " steps, not " + std::to_string(newLength));
		const auto machineAfter = machine.readPattern(pattern);
		require(machineAfter.trigs == machineBefore.trigs && machineAfter.length == machineBefore.length
			&& machineAfter.rowCount == machineBefore.rowCount,
			"an edit to the pattern shown reached the machine's");
		std::cout << "  " << SequencerModel::patternName(shown) << " shown: a trig on track " << freeTrack + 1
			<< " step " << freeStep + 1 << ", length " << shownLength << " -> " << newLength << '\n';

		// Playing: the machine plays its pattern while the board shows the other, with no playhead on it; an edit
		// lands there all the same.
		board.down(board.centre(model.playButton()));
		board.settle(3);
		board.up();
		board.settle(30);
		require(model.playing() && model.playStep() < 0 && playState().pattern == pattern
			&& model.shownPattern() == shown, "playing, the board left the pattern shown or put a playhead on it");
		require(!model.followsMachine(), "the board follows a pattern it does not show");
		board.rightClick(cell(freeTrack, freeStep));
		board.settle(4);
		require(!trig(machine.readPattern(shown), freeTrack, freeStep) && playState().pattern == pattern,
			"an edit while playing did not land, or moved the machine");

		// The launch triangle cues it; the machine takes it at its pattern's end, and the board follows again.
		board.click(launchOf(shown));
		board.settle(2);
		require(model.cued() == shown, "the launch triangle did not cue the pattern");
		snapshot("_cued");
		int lastStep = -1;
		for(int waited = 0; playState().pattern != shown; ++waited)
		{
			require(waited < 1500, "the machine did not take the launched pattern");
			lastStep = playState().step;
			board.settle(1);
		}
		board.settle(4);
		require(model.following() && model.cued() < 0 && model.playStep() >= 0 && model.followsMachine(),
			"the board does not follow the launched pattern");
		std::cout << "  launched " << SequencerModel::patternName(shown) << " while "
			<< SequencerModel::patternName(pattern) << " played; it started after step " << lastStep + 1 << '\n';
		snapshot("_launched");

		// Showing the first pattern again, then back to the machine's with the light that says it does not follow.
		showBankOf(pattern);
		board.click(nameOf(pattern));
		board.settle(4);
		require(model.shownPattern() == pattern && !model.following(), "the first pattern not shown again");
		board.click(board.centre(model.followButton()));
		board.settle(4);
		require(model.shownPattern() == shown && model.following() && model.view().pattern == shown,
			"the button did not go back to the machine's pattern");
		board.down(board.centre(model.playButton()));
		board.settle(3);
		board.up();
		board.settle(60);
		require(!model.playing(), "the play button did not stop");

		// Stopped, the machine takes a launched pattern at once, and the board goes with it.
		showBankOf(pattern);
		board.click(launchOf(pattern));
		board.settle(10);
		require(playState().pattern == pattern, "a launch while stopped did not choose "
			+ SequencerModel::patternName(pattern));
		require(model.following() && model.view().pattern == pattern && model.cued() < 0,
			"not back on the first pattern");
		std::cout << "  " << SequencerModel::patternName(pattern) << " launched again while stopped, and followed\n";

		// The play button plays and stops; the playhead follows.
		require(model.playStep() < 0, "playhead shown while stopped");
		board.down(board.centre(model.playButton()));
		board.settle(3);
		board.up();
		board.settle(30);
		const auto playing = model.playStep();
		snapshot("_playing");
		int lit = 0;
		for(int t = 0; t < model.tracks(); ++t)
			lit += SequencerViewTestAccess::peakLight(board.view(), t) >= 0;
		require(lit > 0, "no track's meter lights while playing");
		board.settle(20);
		require(playing >= 0 && model.playStep() >= 0 && model.playStep() != playing,
			"play button: playhead does not follow the sequencer");
		std::cout << "  playhead moved from step " << playing + 1 << " to " << model.playStep() + 1 << '\n';

		board.down(board.centre(model.playButton()));
		board.settle(3);
		board.up();
		board.settle(60);
		require(model.playStep() < 0, "play button did not stop the sequencer");

		// The top bar: a click takes the next speed; a drag up or down sets swing, accent and the tempo.
		{
			const auto dragBy = [&](const SequencerModel::Rect& _r, const float _up)
			{
				board.drag(board.centre(_r), board.point(_r.x + _r.w / 2, _r.y + _r.h / 2 - _up));
				board.settle(4);
			};
			const auto start = machine.readPattern(pattern);
			board.click(board.centre(model.speedBox()));
			board.settle(2);
			require(machine.readPattern(pattern).tempoMultiplier == (start.tempoMultiplier + 1) % model.speeds()
				&& model.speed() == (start.tempoMultiplier + 1) % model.speeds(), "a click did not take the next speed");
			for(int k = 1; k < model.speeds(); ++k)
			{
				board.click(board.centre(model.speedBox()));
				board.settle(2);
			}
			require(machine.readPattern(pattern).tempoMultiplier == start.tempoMultiplier, "the speeds did not come round");

			const auto swingBy = start.swing <= 75 ? 5 : -5;
			dragBy(model.swingBox(), static_cast<float>(swingBy) * SequencerModel::g_lengthDrag);
			require(machine.readPattern(pattern).swing == start.swing + swingBy && model.swing() == start.swing + swingBy,
				"the drag did not set swing");
			dragBy(model.swingBox(), static_cast<float>(-swingBy) * SequencerModel::g_lengthDrag);
			require(machine.readPattern(pattern).swing == start.swing, "swing did not go back");

			if(!mm)
			{
				const auto level = model.accent();
				const auto accentBy = level <= 12 ? 3 : -3;
				dragBy(model.accentBox(), static_cast<float>(accentBy) * SequencerModel::g_lengthDrag);
				require(machine.readPattern(pattern).accentAmount == md::RamBridge::mdAccentValue(level + accentBy)
					&& model.accent() == level + accentBy, "the drag did not set accent");
				dragBy(model.accentBox(), static_cast<float>(-accentBy) * SequencerModel::g_lengthDrag);
				require(model.accent() == level, "accent did not go back");
			}

			require(start.tempo > 0 && model.tempo() == start.tempo, "no tempo read");
			dragBy(model.tempoBox(), 2 * SequencerModel::g_lengthDrag);
			const auto faster = machine.readPattern(pattern).tempo;
			require(std::abs(faster - (start.tempo + 48)) <= 1 && model.tempo() == faster,
				"the drag did not set the tempo two bpm up");
			dragBy(model.tempoBox(), -2 * SequencerModel::g_lengthDrag);
			require(std::abs(machine.readPattern(pattern).tempo - start.tempo) <= 1, "the tempo did not go back");
			std::cout << "  speed came round, swing " << int(start.swing) << "% and back, tempo " << start.tempo / 24.0 << " to "
				<< faster / 24.0 << " bpm and back\n";
		}

		// The machines: the arrow after a track's name opens them; one chosen goes on the track, and back.
		{
			const auto t = 0;
			const auto own = model.machineId(t);
			board.click(board.centre(model.machineArrow(t)));
			board.settle(1);
			require(model.machinesTrack() == t, "the arrow did not open the machines");
			const auto cells = model.machineCells();
			const auto at = std::find_if(cells.begin(), cells.end(), [&](const SequencerModel::MachineCell& _c)
			{
				return _c.id == own;
			});
			require(at != cells.end(), "the track's machine is not among the machines");
			const auto other = std::find_if(cells.begin(), cells.end(), [&](const SequencerModel::MachineCell& _c)
			{
				return _c.family == at->family && _c.id != own;
			});
			require(other != cells.end(), "no other machine in the family");
			snapshot("_machines");
			const auto chosen = *other;
			board.click(board.centre(chosen.rect));
			const auto waitFor = [&](const int _id)
			{
				for(int k = 0; k < 40 && machine.readPattern(pattern).kit.machines[static_cast<size_t>(t)] != _id; ++k)
					board.settle(2);
				board.settle(2);
				return machine.readPattern(pattern).kit.machines[static_cast<size_t>(t)] == _id;
			};
			require(model.machinesTrack() < 0 && waitFor(chosen.id), "the machine was not put on the track");
			require(model.trackName(t) == chosen.family + '-' + chosen.name, "the track's name did not follow its machine");
			board.click(board.centre(model.machineArrow(t)));
			board.settle(1);
			const auto back = model.machineCells();
			board.click(board.centre(std::find_if(back.begin(), back.end(), [&](const SequencerModel::MachineCell& _c)
			{
				return _c.id == own;
			})->rect));
			require(waitFor(own), "the track's machine did not come back");
			std::cout << "  track 1: " << chosen.family << '-' << chosen.name << " (" << chosen.label
				<< ") put on and taken off again\n";
		}

		// The panel button goes back to the panel.
		board.click(board.centre(SequencerModel::viewTab(SequencerModel::ViewTab::Panel)));
		context.Update();
		require(!editor->isSequencerViewOpen(), "panel button did not close the board");
		require(body->GetBox().GetSize(Rml::BoxArea::Content) == panelSize, "closing the board resized the body");
		// The panel's button comes back to the board.
		board.settle(2);
		auto& back = SequencerViewTestAccess::openButton(board.view());
		require(back.IsVisible(), "the panel has no button to the board");
		board.click(back.GetAbsoluteOffset(Rml::BoxArea::Border) + back.GetBox().GetSize(Rml::BoxArea::Border) / 2.0f);
		context.Update();
		require(editor->isSequencerViewOpen() && !back.IsVisible(), "the panel's button did not open the board");
		board.click(board.centre(SequencerModel::viewTab(SequencerModel::ViewTab::Panel)));
		context.Update();
		require(!editor->isSequencerViewOpen() && back.IsVisible(), "panel button did not close the board again");
		// The mixer's tab goes on to the mixer.
		editor->setSequencerViewOpen(true);
		board.settle(2);
		board.click(board.centre(SequencerModel::viewTab(SequencerModel::ViewTab::Mixer)));
		context.Update();
		require(!editor->isSequencerViewOpen() && editor->isMixerViewOpen(), "the mixer's tab did not open it");
		std::cout << "  the tabs and the panel's button switch between the views\n";
		std::cout << _name << ": PASS\n";
	}
}

int main()
{
#if defined(MD_SEQUENCER_TEST_MM)
	constexpr auto model = md::MachineModel::Monomachine;
	constexpr auto env = "GEARMULATOR_MM_FIRMWARE_BIN";
	constexpr auto name = "Monomachine";
	constexpr auto test = "mmSequencerViewFirmwareTest";
#else
	constexpr auto model = md::MachineModel::Machinedrum;
	constexpr auto env = "GEARMULATOR_MD_FIRMWARE_BIN";
	constexpr auto name = "Machinedrum";
	constexpr auto test = "mdSequencerViewFirmwareTest";
#endif
	const auto* path = std::getenv(env);
	if(!path || !*path)
	{
		std::cout << test << ": SKIP (" << env << " not set)\n";
		return 77;
	}
	juce::ScopedJuceInitialiser_GUI gui;
	try
	{
		synthLib::RomLoader::addSearchPath(juce::File(path).getParentDirectory().getFullPathName().toStdString());
		std::cout << name << ":\n";
		run(model, name);
		return 0;
	}
	catch(const std::exception& _e)
	{
		std::cerr << test << ": " << _e.what() << '\n';
		return 1;
	}
}
