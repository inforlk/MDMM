#include "mdAutomationTestSupport.h"
#include "mdLcdInteractionModel.h"
#include "mdMachineTable.h"
#include "mdPanelDefaults.h"

#include "mdLib/mdhardware.h"
#include "mdLib/mdmidiprotocol.h"
#include "mdLib/mdpanel.h"
#include "mdLib/mdrambridge.h"
#include "synthLib/romLoader.h"

#include <chrono>
#include <iostream>
#include <optional>
#include <string>
#include <thread>

// Every control on the LCD that the mouse turns goes back to the machine's own default, and the defaults table is
// what the firmware gives a machine.
namespace
{
	using namespace mdAutomationTest;
	namespace lcd = mdJucePlugin::lcdInteraction;
	using md::PanelControl;
	using md::PanelEncoder;

	class Machine
	{
	public:
		explicit Machine(const md::MachineModel _model) : harness(_model) {}

		bool seconds(const double _seconds)
		{
			harness.process(static_cast<int>(_seconds * 48000 / BlockSize));
			return harness.processor.serviceFactoryInitialization();
		}

		void boot()
		{
			harness.prepare();
			// a machine without its factory data formats its flash first and starts again
			for(int second = 0; second < 20; ++second)
			{
				if(seconds(1))
					second = 0;
			}
			require(harness.synchronize(), "firmware synchronization timed out");
		}

		void press(const PanelControl _control, const bool _withFunction = false)
		{
			const auto packet = md::panelPacket(harness.model, _control);
			const auto function = md::panelPacket(harness.model, PanelControl::Function);
			require(packet && function, "missing panel mapping");
			md::PanelRowState rows;
			const auto send = [&](const md::PanelPacket& _packet)
			{
				require(harness.processor.sendPanelEvent(_packet.row, _packet.mask), "the panel took no key");
				seconds(0.06);
			};
			if(_withFunction)
				send(rows.press(*function));
			send(rows.press(*packet));
			send(rows.release(*packet));
			if(_withFunction)
				send(rows.release(*function));
			seconds(0.3);
		}

		void turn(const PanelEncoder _encoder, const int _steps)
		{
			const auto command = md::panelEncoderCommand(harness.model, _encoder);
			require(command.has_value(), "missing encoder mapping");
			for(int step = 0; step < std::abs(_steps); ++step)
			{
				require(harness.processor.sendPanelEvent(*command, _steps > 0 ? 0x01 : 0xff), "the panel took no turn");
				harness.process(12);
			}
			seconds(0.1);
		}

		template<typename F> auto device(const F& _func)
		{
			return harness.processor.getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
			{
				auto* const local = dynamic_cast<md::Device*>(_device);
				require(local != nullptr, "processor did not own a local device");
				md::MicrocontrollerRamBridgeMemory memory(local->getHardware().getUC());
				return _func(*local, memory);
			});
		}

		md::FrontPanel panel()
		{
			return device([](md::Device& _device, auto&) { return _device.getHardware().getFrontPanelSnapshot(); });
		}

		md::RamKitView kit()
		{
			return device([](md::Device& _device, auto& _memory)
			{
				md::RamKitView view;
				_device.getRamBridge()->readKit(_memory, view);
				return view;
			});
		}

		int byte(const uint32_t _offset)
		{
			return device([&](md::Device& _device, auto& _memory) -> int
			{
				return _memory.read8(_device.getRamBridge()->layout().workingKit + _offset);
			});
		}

		int track()
		{
			return device([](md::Device& _device, auto& _memory) { return _device.getRamBridge()->currentTrack(_memory); });
		}

		lcd::State state(const std::string& _where)
		{
			const auto result = lcd::classify(panel(), harness.model);
			require(result.has_value(), _where + ": the LCD offers no controls");
			return *result;
		}

		void reset(const unsigned _target, const std::string& _where)
		{
			require(harness.processor.resetLcdControl(state(_where), panel(), _target), _where + ": no reset");
			seconds(0.3);
		}

		template<typename T> void sysex(const T& _body)
		{
			synthLib::SMidiEvent event(synthLib::MidiEventSource::Editor);
			event.sysex.push_back(0xf0);
			event.sysex.insert(event.sysex.end(), _body.begin(), _body.end());
			event.sysex.push_back(0xf7);
			harness.processor.getPlugin().addMidiEvent(event);
		}

		Harness harness;
		int labels = 0;
	};

	bool lit(const lcd::State& _state, const unsigned _target) { return (_state.activeEncoderMask >> _target & 1) != 0; }

	PanelEncoder knob(const unsigned _index)
	{
		return static_cast<PanelEncoder>(static_cast<unsigned>(PanelEncoder::DataEntryA) + _index);
	}

	// Turns a knob until its value differs from the default, resets it and compares.
	template<typename F> void verifyKnob(Machine& _machine, const unsigned _target, const PanelEncoder _encoder,
		const int _default, const F& _read, const std::string& _where)
	{
		for(const int steps : {5, -5})
		{
			if(_read() == _default)
				_machine.turn(_encoder, steps);
		}
		require(_read() != _default, _where + ": the knob did not move the value");
		// What the label over the knob says.
		if(const auto told = _machine.harness.processor.readLcdControl(_machine.state(_where), _machine.panel(), _target))
		{
			require(told->value == _read() && !told->name.empty() && !told->text.empty(), _where + ": the label says "
				+ told->name + " " + told->text);
			++_machine.labels;
		}
		_machine.reset(_target, _where);
		require(_read() == _default, _where + ": " + std::to_string(_read()) + " instead of "
			+ std::to_string(_default));
	}

	void verifyPages(Machine& _machine)
	{
		const bool machinedrum = _machine.harness.model == md::MachineModel::Machinedrum;
		const auto track = machinedrum ? 2 : 3;
		if(machinedrum)
			_machine.turn(PanelEncoder::SoundSelection, track);
		else
			_machine.press(PanelControl::Track4);
		require(_machine.track() == track, "wrong edited track " + std::to_string(_machine.track()));

		const auto next = machinedrum ? PanelControl::SynthesisEffectsRouting : PanelControl::DataPageForward;
		int verified = 0;
		for(int count = 0; count < (machinedrum ? 3 : 7); ++count, _machine.press(next))
		{
			const auto page = lcd::dataPage(_machine.panel(), _machine.harness.model);
			require(page.has_value(), "no data page");
			for(unsigned k = 0; k < 8; ++k)
			{
				const auto parameter = static_cast<int>(*page * 8 + k);
				const auto where = "page " + std::to_string(*page + 1) + " knob " + std::to_string(k + 1);
				if(!lit(_machine.state(where), k))
					continue;
				const auto kit = _machine.kit();
				// Hosts and locks number them alike; an LFO's page knob moves what its destination knob shows.
				verifyKnob(_machine, k, knob(k), mdJucePlugin::panelDefaults::parameter(_machine.harness.model,
					kit.machines[static_cast<size_t>(track)], parameter), [&]
					{
						return static_cast<int>(_machine.kit().params[static_cast<size_t>(track)][static_cast<size_t>(parameter)]);
					}, where);
				++verified;
			}
		}
		require(verified >= (machinedrum ? 20 : 45), "only " + std::to_string(verified) + " knobs verified");

		require(lit(_machine.state("level"), lcd::g_levelTarget), "the level is no target");
		verifyKnob(_machine, lcd::g_levelTarget, PanelEncoder::Level,
			mdJucePlugin::panelDefaults::level(_machine.harness.model),
			[&] { return _machine.byte((machinedrum ? 0x19a : 0x0b) + static_cast<uint32_t>(track)); }, "level");
		std::cout << "  " << verified << " knobs and the level\n";
	}

	void verifyTempo(Machine& _machine)
	{
		const auto model = _machine.harness.model;
		_machine.press(PanelControl::Tempo);
		require(lit(_machine.state("tempo window"), lcd::g_tempoTarget), "the tempo window is no target");
		const auto before = _machine.harness.processor.getMachineTempo();
		_machine.turn(model == md::MachineModel::Monomachine ? PanelEncoder::Level : PanelEncoder::SoundSelection, 7);
		require(_machine.harness.processor.getMachineTempo() == before + 7 * 24, "a step is not one bpm");
		_machine.reset(lcd::g_tempoTarget, "tempo");
		require(_machine.harness.processor.getMachineTempo() == mdJucePlugin::panelDefaults::g_tempo, "tempo not reset");
		require(lit(_machine.state("tempo window"), lcd::g_tempoTarget), "the tempo window closed");
		_machine.press(PanelControl::Exit);
		const auto after = lcd::classify(_machine.panel(), model);
		require(!after || !lit(*after, lcd::g_tempoTarget), "the tempo window did not close");
	}

	void verifyMasterEffects(Machine& _machine)
	{
		struct Window
		{
			lcd::SurfaceKind surface;
			uint32_t offset;
			const std::array<uint8_t, 8>& values;
			bool seen = false;
		};
		const auto track = static_cast<uint32_t>(_machine.track());
		Window windows[] =
		{
			{lcd::SurfaceKind::Lfo, 0x1ea + 36 * track, mdJucePlugin::panelDefaults::g_mdLfo},
			{lcd::SurfaceKind::MasterFxEcho, 0x432, mdJucePlugin::panelDefaults::g_mdEcho},
			{lcd::SurfaceKind::MasterFxReverb, 0x42a, mdJucePlugin::panelDefaults::g_mdReverb},
			{lcd::SurfaceKind::MasterFxEq, 0x43a, mdJucePlugin::panelDefaults::g_mdEq},
			{lcd::SurfaceKind::MasterFxDynamics, 0x442, mdJucePlugin::panelDefaults::g_mdDynamics},
		};
		const auto verifyWindow = [&]
		{
			const auto state = lcd::classify(_machine.panel(), _machine.harness.model);
			for(auto& window : windows)
			{
				if(!state || window.seen || state->surface != window.surface)
					continue;
				window.seen = true;
				for(unsigned k = 0; k < 8; ++k)
				{
					const auto where = "window " + std::to_string(static_cast<int>(window.surface)) + " knob "
						+ std::to_string(k + 1);
					const bool routing = window.surface == lcd::SurfaceKind::Lfo && k >= 5;
					const auto expected = window.surface == lcd::SurfaceKind::Lfo && k == 0
						? static_cast<int>(track) : window.values[k];
					verifyKnob(_machine, k, knob(k), expected, [&]
					{
						return routing ? static_cast<int>(_machine.kit().params[track][16 + k])
							: _machine.byte(window.offset + k);
					}, where);
				}
			}
		};
		_machine.press(PanelControl::SynthesisEffectsRouting, true);
		verifyWindow();
		_machine.press(PanelControl::Exit);
		// The master effects are the kit menu's last item; the arrows go from one to the next.
		for(const auto key : {PanelControl::Kit, PanelControl::Down, PanelControl::Right, PanelControl::Enter})
			_machine.press(key);
		verifyWindow();
		for(const auto key : {PanelControl::Right, PanelControl::Right, PanelControl::Right, PanelControl::Down,
			PanelControl::Down, PanelControl::Down, PanelControl::SynthesisEffectsRouting,
			PanelControl::SynthesisEffectsRouting, PanelControl::SynthesisEffectsRouting})
		{
			_machine.press(key);
			verifyWindow();
		}
		_machine.press(PanelControl::Exit);
		_machine.press(PanelControl::Exit);
		for(const auto& window : windows)
			require(window.seen, "window " + std::to_string(static_cast<int>(window.surface)) + " was not found");
		std::cout << "  LFO and master effects windows\n";
	}

	void verifyTable(Machine& _machine)
	{
		const auto model = _machine.harness.model;
		int machines = 0;
		for(int id = 0; id < 256; ++id)
		{
			if(!mdJucePlugin::findMachine(model, static_cast<uint16_t>(id)))
				continue;
			_machine.sysex(md::midiProtocol::assignMachine(model, 0, id, true));
			_machine.seconds(0.08);
			const auto kit = _machine.kit();
			if(kit.machines[0] != id)
				_machine.seconds(0.4);
			const auto now = _machine.kit();
			require(now.machines[0] == id, "machine " + std::to_string(id) + " was not assigned");
			const auto first = model == md::MachineModel::Machinedrum && id == mdJucePlugin::panelDefaults::g_mdCtr8p ? 8 : 0;
			for(int p = first; p < (model == md::MachineModel::Monomachine ? 56 : 24); ++p)
			{
				const auto expected = mdJucePlugin::panelDefaults::parameter(model, static_cast<uint16_t>(id), p);
				require(now.params[0][static_cast<size_t>(p)] == expected, "machine " + std::to_string(id) + " parameter "
					+ std::to_string(p) + ": " + std::to_string(now.params[0][static_cast<size_t>(p)]) + " instead of "
					+ std::to_string(expected));
			}
			++machines;
		}
		std::cout << "  defaults of " << machines << " machines\n";
	}

	// The controller looks at the machine every five seconds. That must not show: on a request for the global settings
	// the machine writes on its display and clears a line of the window that is open.
	void verifyQuietPolling(Machine& _machine)
	{
		using Clock = std::chrono::steady_clock;
		const auto model = _machine.harness.model;
		const auto run = [&](const int _seconds, const auto& _check)
		{
			for(const auto end = Clock::now() + std::chrono::seconds(_seconds); Clock::now() < end;)
			{
				_machine.seconds(0.05);
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
				if(!_check())
					return false;
			}
			return true;
		};
		if(model == md::MachineModel::Monomachine)
		{
			// GLOBAL > FILE > SYSEX RECEIVE
			_machine.press(PanelControl::Kit, true);
			for(const auto control : {PanelControl::Enter, PanelControl::Down, PanelControl::Down, PanelControl::Right,
				PanelControl::Down, PanelControl::Enter, PanelControl::Right})
				_machine.press(control);
		}
		else
			_machine.press(PanelControl::Exit);
		_machine.seconds(3.0);
		const auto before = _machine.panel();
		const auto same = [&]
		{
			const auto now = _machine.panel();
			for(uint32_t y = 0; y < md::FrontPanel::g_lcdHeight; ++y)
				for(uint32_t x = 0; x < md::FrontPanel::g_lcdWidth; ++x)
					if(now.getLcdPixel(x, y) != before.getLcdPixel(x, y))
						return false;
			return true;
		};
		require(run(11, same), "the display changed on its own");

		// The channel set on the machine is still followed.
		_machine.device([](md::Device& _device, auto& _memory)
		{
			_device.getRamBridge()->writeBaseChannel(_memory, 5);
			return true;
		});
		auto& controller = _machine.harness.controller;
		(void)run(6, [&] { return controller.getAutomationBaseChannel() != 5; });
		require(controller.getAutomationBaseChannel() == 5 && controller.isAutomationSynchronized(),
			"the machine's channel was not followed");
		std::cout << "  looking at the machine does not show\n";
	}

	bool verifyModel(const md::MachineModel _model)
	{
		Machine machine(_model);
		if(!machine.harness.hasLocalFirmware())
			return allowMissingFirmware("mdPanelResetFirmwareTest", _model);
		machine.boot();
		verifyPages(machine);
		verifyTempo(machine);
		if(_model == md::MachineModel::Machinedrum)
			verifyMasterEffects(machine);
		// All but CTR-8P's knobs, the MD LFO window's first five and the echo's time.
		std::cout << "  " << machine.labels << " labels\n";
		require(machine.labels >= (_model == md::MachineModel::Machinedrum ? 50 : 45), "labels missing");
		verifyTable(machine);
		verifyQuietPolling(machine);
		std::cout << "mdPanelResetFirmwareTest: " << modelName(_model) << " PASS\n";
		return true;
	}
}

int main(const int _argc, const char* const* _argv)
{
	juce::ScopedJuceInitialiser_GUI juce;
	try
	{
		for(const auto* const variable : {"GEARMULATOR_MD_FIRMWARE_BIN", "GEARMULATOR_MM_FIRMWARE_BIN"})
		{
			if(const auto* const path = std::getenv(variable); path && *path)
				synthLib::RomLoader::addSearchPath(
					juce::File(path).getParentDirectory().getFullPathName().toStdString());
		}
		const auto only = _argc > 1 ? std::string(_argv[1]) : std::string();
		const auto md = only != "--mm" && verifyModel(md::MachineModel::Machinedrum);
		const auto mm = only != "--md" && verifyModel(md::MachineModel::Monomachine);
		return md || mm ? 0 : mdAutomationTest::SkipReturnCode;
	}
	catch(const std::exception& error)
	{
		std::cerr << "mdPanelResetFirmwareTest: " << error.what() << '\n';
		return 1;
	}
}
