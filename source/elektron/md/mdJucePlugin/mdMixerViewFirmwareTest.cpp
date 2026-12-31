// The mixer in the real editor on the real firmware: open it with the panel's button, then drag, double-click and click
// in it through RmlUi, and check what the emulated machine's kit and mutes become. Built once per product, as each
// links its own skin. With GEARMULATOR_MIXER_SNAPSHOT_DIR set, the mixer is also painted to <dir>/mixer_<md|mm>.png.
#include "mdBoardTestSupport.h"
#include "mdEditor.h"
#include "mdMixerView.h"
#include "mdPanelDefaults.h"
#include "mdPluginEditorState.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlElemCanvas.h"
#include "juceRmlUi/rmlInterfaces.h"

#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/ElementDocument.h"

#include "synthLib/romLoader.h"

#include <cstdlib>
#include <iostream>

namespace mdJucePlugin
{
	struct MixerViewTestAccess
	{
		using Rect = SequencerModel::Rect;

		static MixerView& view(Editor& _editor) { return *_editor.m_mixerView; }
		static void tick(Editor& _editor, const double _now)
		{
			const auto bridge = _editor.getRamBridge();
			_editor.m_sequencerView->tick(bridge, _now);
			_editor.m_mixerView->tick(bridge, _now);
			_editor.m_mixerView->showButton(!_editor.isMixerViewOpen() && !_editor.isSequencerViewOpen()
				&& bridge && bridge->isAvailable());
		}
		static const SequencerModel& model(const MixerView& _view) { return _view.model(); }
		static Rml::Element& element(const MixerView& _view) { return *_view.m_view; }
		static Rml::Element& button(const MixerView& _view) { return *_view.m_button.element(); }
		static juceRmlUi::ElemCanvas& canvas(const MixerView& _view) { return *_view.m_canvas; }
		static void paint(const MixerView& _view, juce::Graphics& _g)
		{
			_view.paint(_g);
			for(int t = 0; t < _view.model().tracks(); ++t)
				_view.paintMeter(_g, _view.meterRect(t), &_view.m_trackMeters[static_cast<size_t>(t)]);
			for(int o = 0; o < static_cast<int>(_view.m_mainMeters.size()); ++o)
				_view.paintMeter(_g, _view.mainMeterRect(o), &_view.m_mainMeters[static_cast<size_t>(o)]);
		}
		static int peakLight(const MixerView& _view, const int _t)
		{
			return _view.m_trackMeters[static_cast<size_t>(_t)].peakLight;
		}
		static int mainPeakLight(const MixerView& _view) { return _view.m_mainMeters[0].peakLight; }
		static Rect play(const MixerView& _view) { return _view.playButton(); }
		static Rect tempo(const MixerView& _view) { return _view.tempoBox(); }
		static Rect tab(const MixerView& _view, const SequencerModel::ViewTab _tab) { return _view.model().viewTab(_tab); }
		static Rect slider(const MixerView& _view, const int _t, const int _s) { return _view.sliderRect(_t, _s); }
		static Rect fader(const MixerView& _view, const int _t) { return _view.faderRect(_t); }
		static Rect mute(const MixerView& _view, const int _t) { return _view.muteRect(_t); }
		static Rect solo(const MixerView& _view, const int _t) { return _view.soloRect(_t); }
		static float travel(const MixerView& _view) { return _view.faderTravel(); }
	};
}

namespace
{
	using namespace mdJucePlugin::boardTest;
	using Access = mdJucePlugin::MixerViewTestAccess;

	void run(const md::MachineModel _model, const std::string& _name)
	{
		const bool mm = _model == md::MachineModel::Monomachine;
		Machine machine(_model);
		machine.boot();
		machine.seconds(mm ? 12.0 : 15.0);
		machine.synchronize();

		auto& editorState = static_cast<mdJucePlugin::PluginEditorState&>(machine.processor().getOrCreateEditorState());
		auto* const editor = dynamic_cast<mdJucePlugin::Editor*>(editorState.getEditor());
		require(editor != nullptr, "processor did not create the editor");
		auto* const component = editor->getRmlComponent();
		require(component && component->getContext() && component->getDocument(), "editor has no document");
		juceRmlUi::RmlInterfaces::ScopedAccess access(*component);
		auto& context = *component->getContext();
		context.Update();

		auto& view = Access::view(*editor);
		const auto& model = Access::model(view);
		double now = 0;
		const auto settle = [&](const int _ticks = 12)
		{
			for(int i = 0; i < _ticks; ++i)
			{
				machine.process(2);
				machine.serviceController();
				Access::tick(*editor, now += 16.0);
				context.Update();
			}
		};
		const auto mouse = [&](const Rml::Vector2f _p, const int _modifiers = 0)
		{
			context.ProcessMouseMove(static_cast<int>(_p.x), static_cast<int>(_p.y), _modifiers);
		};
		const auto click = [&](const Rml::Vector2f _p, const int _modifiers = 0)
		{
			mouse(_p, _modifiers);
			context.ProcessMouseButtonDown(0, _modifiers);
			context.ProcessMouseButtonUp(0, _modifiers);
		};
		const auto point = [&](const float _x, const float _y)
		{
			auto& canvas = Access::canvas(view);
			const auto offset = canvas.GetAbsoluteOffset(Rml::BoxArea::Content);
			const auto size = canvas.GetBox().GetSize(Rml::BoxArea::Content);
			return Rml::Vector2f{offset.x + _x / model.width() * size.x, offset.y + _y / model.height() * size.y};
		};
		const auto centre = [&](const Access::Rect& _r) { return point(_r.x + _r.w / 2, _r.y + _r.h / 2); };
		bool odd = false;
		const auto drag = [&](const Access::Rect& _from, const float _dx, const float _dy, const int _modifiers = 0)
		{
			// Never where the last one began, or RmlUi takes the two presses for a double click.
			odd = !odd;
			const auto x = _from.x + _from.w / 2 + (odd ? 8.0f : -8.0f);
			const auto y = _from.y + _from.h / 2;
			mouse(point(x, y), _modifiers);
			context.ProcessMouseButtonDown(0, _modifiers);
			for(int i = 1; i <= 16; ++i)
				mouse(point(x + _dx * static_cast<float>(i) / 16, y + _dy * static_cast<float>(i) / 16), _modifiers);
			context.ProcessMouseButtonUp(0, _modifiers);
			settle();
		};

		// The button between DC IN and POWER opens it, over the panel at its size.
		settle(2);
		auto& button = Access::button(view);
		require(button.IsVisible(), "the panel has no button to the mixer");
		click(button.GetAbsoluteOffset(Rml::BoxArea::Border) + button.GetBox().GetSize(Rml::BoxArea::Border) / 2.0f);
		settle();
		require(editor->isMixerViewOpen() && !button.IsVisible(), "the panel's button did not open the mixer");
		const auto panelSize = component->getDocument()->GetBox().GetSize(Rml::BoxArea::Content);
		const auto size = Access::element(view).GetBox().GetSize(Rml::BoxArea::Content);
		require(std::abs(size.x - panelSize.x) < 1.0f && std::abs(size.y - panelSize.y) < 1.0f,
			"the mixer does not cover the panel");
		require(model.hasView(), "the mixer shows no kit");

		const int track = 2;
		const auto level = [&] { return static_cast<int>(machine.readKit().levels[track]); };
		const auto param = [&](const int _param)
		{
			return static_cast<int>(machine.readKit().params[track][static_cast<size_t>(_param)]);
		};
		for(int t = 0; t < model.tracks(); ++t)
			require(machine.readKit().levels[static_cast<size_t>(t)] <= 127, "a level out of range");

		// The fader's travel is the whole range; with Ctrl a quarter of it.
		const auto unit = Access::travel(view) / 127.0f;
		const auto fader = Access::fader(view, track);
		drag(fader, 0, 400);
		require(level() == 0, "fader down: " + std::to_string(level()));
		drag(fader, 0, -80 * unit);
		require(std::abs(level() - 80) <= 1, "fader up by 80: " + std::to_string(level()));
		const auto before = level();
		drag(fader, 0, -40 * unit, Rml::Input::KM_CTRL);
		require(std::abs(level() - before - 10) <= 1, "fine fader: " + std::to_string(before) + " to "
			+ std::to_string(level()));
		require(model.view().kit.levels[track] == level(), "the mixer does not show the machine's level");

		const std::vector<int> params = mm ? std::vector<int>{14, 28} : std::vector<int>{18, 19, 20};
		for(size_t s = 0; s < params.size(); ++s)
		{
			const auto slider = Access::slider(view, track, static_cast<int>(s));
			drag(slider, -400, 0);
			require(param(params[s]) == 0, "slider to its start");
			drag(slider, slider.w * 100 / 127, 0);
			require(std::abs(param(params[s]) - 100) <= 2, "slider to 100: " + std::to_string(param(params[s])));
			click(centre(slider));
			click(centre(slider));
			settle();
			const auto standard = mdJucePlugin::panelDefaults::parameter(_model, machine.readKit().machines[track], params[s]);
			require(param(params[s]) == standard, "double click on a slider gave " + std::to_string(param(params[s])));
		}
		click(centre(fader));
		click(centre(fader));
		settle();
		require(level() == mdJucePlugin::panelDefaults::level(_model), "double click on the fader gave "
			+ std::to_string(level()));
		std::cout << "  fader, sliders, fine and default values reach the kit\n";

		// Mute and solo, the machine's own mutes; another track's solo is replaced, or joined with Ctrl.
		const auto all = (1 << model.tracks()) - 1;
		click(centre(Access::mute(view, track)));
		settle();
		require(machine.readMutes() == 1 << track && model.muted(track), "mute");
		click(centre(Access::solo(view, 0)));
		settle();
		require(machine.readMutes() == (all & ~1), "solo");
		click(centre(Access::solo(view, 1)), Rml::Input::KM_CTRL);
		settle();
		require(machine.readMutes() == (all & ~3), "second solo");

		if(const auto* dir = std::getenv("GEARMULATOR_MIXER_SNAPSHOT_DIR"); dir && *dir)
		{
			const auto canvas = Access::canvas(view).GetBox().GetSize(Rml::BoxArea::Content);
			juce::Image image(juce::Image::ARGB, static_cast<int>(canvas.x * 2), static_cast<int>(canvas.y * 2), true);
			{
				juce::Graphics g(image);
				g.addTransform(juce::AffineTransform::scale(2.0f));
				Access::paint(view, g);
			}
			const auto file = juce::File(dir).getChildFile(mm ? "mixer_mm.png" : "mixer_md.png");
			file.deleteFile();
			juce::FileOutputStream out(file);
			require(out.openedOk() && juce::PNGImageFormat().writeImageToStream(image, out), "snapshot not written");
		}

		// The pattern board shows the same mutes and solos.
		editor->setSequencerViewOpen(true);
		settle();
		require(!editor->isMixerViewOpen() && model.soloed(0) && model.soloed(1) && model.muted(track),
			"the pattern board lost the mixer's mutes");
		editor->setMixerViewOpen(true);
		settle();
		require(!editor->isSequencerViewOpen() && editor->isMixerViewOpen(), "two views are open");
		click(centre(Access::solo(view, 0)), Rml::Input::KM_CTRL);
		settle();
		click(centre(Access::solo(view, 1)), Rml::Input::KM_CTRL);
		settle();
		require(machine.readMutes() == 1 << track, "ending the solos did not bring the mutes back");
		click(centre(Access::mute(view, track)));
		settle();
		require(machine.readMutes() == 0, "unmute");
		std::cout << "  mute and solo, shared with the pattern board\n";

		// The meters: a note lights its own track's and the main one, by as much as is heard, and none with the fader
		// down. The machine's channels: the MD plays its tracks from note 36 on the base channel, the MM one per track.
		const auto bridge = machine.withDevice([](md::Device& _device) { return _device.getRamBridge(); });
		const auto play = [&](const int _track)
		{
			machine.seconds(4.0);
			(void)bridge->meters().take();
			machine.note(mm ? _track + 1 : 1, mm ? 60 : 36 + _track);
			machine.process(24);
			auto levels = bridge->meters().take();
			machine.note(mm ? _track + 1 : 1, mm ? 60 : 36 + _track, false);
			return levels;
		};
		const auto highest = [](const md::Meters::Levels& _levels) { return std::max(_levels.main[0], _levels.main[1]); };
		for(int t = 0; t < model.tracks(); ++t)
		{
			const auto levels = play(t);
			const auto own = levels.tracks[static_cast<size_t>(t)];
			std::cout << "  track " << t + 1 << " meter " << own << " main " << highest(levels) << '\n';
			require(own > 0.002f && own < highest(levels) * 1.6f && own > highest(levels) * 0.6f,
				"the meter does not follow the sound of track " + std::to_string(t + 1));
			for(int other = 0; other < model.tracks(); ++other)
				require(other == t || levels.tracks[static_cast<size_t>(other)] < own * 0.02f,
					"track " + std::to_string(t + 1) + " lights another's meter");
		}
		machine.seconds(3.0);
		machine.note(mm ? track + 1 : 1, mm ? 60 : 36 + track);
		settle(20);
		require(Access::peakLight(view, track) > 5 && Access::mainPeakLight(view) > 0, "no lights: " + std::to_string(Access::peakLight(view, track))
			+ " " + std::to_string(Access::mainPeakLight(view)));
		const auto snapshot = [&]
		{
			const auto* dir = std::getenv("GEARMULATOR_MIXER_SNAPSHOT_DIR");
			if(!dir || !*dir)
				return;
			for(int t = 0; t < model.tracks(); t += 2)
				machine.note(mm ? t + 1 : 1, mm ? 48 + t * 3 : 36 + t);
			settle(12);
			const auto canvas = Access::canvas(view).GetBox().GetSize(Rml::BoxArea::Content);
			juce::Image image(juce::Image::ARGB, static_cast<int>(canvas.x * 2), static_cast<int>(canvas.y * 2), true);
			{
				juce::Graphics g(image);
				g.addTransform(juce::AffineTransform::scale(2.0f));
				Access::paint(view, g);
			}
			const auto file = juce::File(dir).getChildFile(mm ? "meters_mm.png" : "meters_md.png");
			file.deleteFile();
			juce::FileOutputStream out(file);
			require(out.openedOk() && juce::PNGImageFormat().writeImageToStream(image, out), "snapshot not written");
		};
		snapshot();
		machine.note(mm ? track + 1 : 1, mm ? 60 : 36 + track, false);
		drag(fader, 0, 400);
		require(play(track).tracks[static_cast<size_t>(track)] == 0.0f, "a meter with the fader down");
		std::cout << "  meters follow each track\n";

		// Tempo, play and stop.
		drag(Access::tempo(view), 0, 30);
		const auto tempo = model.tempo();
		drag(Access::tempo(view), 0, -30);
		require(model.tempo() == tempo + 10 * 24, "tempo: " + std::to_string(tempo) + " to " + std::to_string(model.tempo()));
		const auto press = [&]
		{
			mouse(centre(Access::play(view)));
			context.ProcessMouseButtonDown(0, 0);
			settle(6);
			context.ProcessMouseButtonUp(0, 0);
			settle(60);
		};
		press();
		require(model.playing(), "play");
		press();
		require(!model.playing(), "stop");

		using Tab = mdJucePlugin::SequencerModel::ViewTab;
		click(centre(Access::tab(view, Tab::Pattern)));
		settle();
		require(!editor->isMixerViewOpen() && editor->isSequencerViewOpen(), "the Pattern tab did not open the board");
		editor->setMixerViewOpen(true);
		settle();
		click(centre(Access::tab(view, Tab::Panel)));
		settle();
		require(!editor->isMixerViewOpen() && button.IsVisible(), "the mixer's button did not show the panel again");
		std::cout << "  tempo, play and the way back\n" << _name << ": PASS\n";
	}
}

int main()
{
#if defined(MD_SEQUENCER_TEST_MM)
	constexpr auto model = md::MachineModel::Monomachine;
	constexpr auto env = "GEARMULATOR_MM_FIRMWARE_BIN";
	constexpr auto name = "Monomachine";
	constexpr auto test = "mmMixerViewFirmwareTest";
#else
	constexpr auto model = md::MachineModel::Machinedrum;
	constexpr auto env = "GEARMULATOR_MD_FIRMWARE_BIN";
	constexpr auto name = "Machinedrum";
	constexpr auto test = "mdMixerViewFirmwareTest";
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
