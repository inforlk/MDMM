#include "mdPluginProcessor.h"

#include "mdLib/mddevice.h"
#include "mdLib/mdhardware.h"
#include "mdLib/mdpanel.h"
#include "mdLib/mdrambridge.h"

#include "juce_audio_utils/juce_audio_utils.h"
#include "synthLib/romLoader.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

// The menu's tempo sync switches the machine between its own tempo and the host's, and the project keeps it.
namespace
{
	constexpr int g_blockSize = 128;

	void require(const bool _condition, const std::string& _message)
	{
		if(!_condition)
			throw std::runtime_error(_message);
	}

	struct PlayHead final : juce::AudioPlayHead
	{
		juce::Optional<PositionInfo> getPosition() const override
		{
			PositionInfo info;
			info.setBpm(bpm);
			info.setPpqPosition(ppq);
			info.setIsPlaying(playing);
			return info;
		}

		double bpm = 180.0;
		double ppq = 0.0;
		bool playing = true;
	};

	struct Instance
	{
		Instance(const md::MachineModel _model, const juce::File& _home, const bool _hasPlayHead = true)
			: processor(_model, config(_home), false), audioProcessor(processor), audio(2, g_blockSize)
		{
			if(_hasPlayHead)
				audioProcessor.setPlayHead(&playHead);
			audioProcessor.prepareToPlay(48000.0, g_blockSize);
		}

		~Instance() { audioProcessor.releaseResources(); }

		static mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config(const juce::File& _home)
		{
			mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig result;
			result.deviceHomePath = _home.getFullPathName().toStdString();
			return result;
		}

		void process(const double _seconds)
		{
			for(int block = 0; block < static_cast<int>(_seconds * 48000.0 / g_blockSize); ++block)
			{
				audio.clear();
				if(midiClockBpm > 0.0)
				{
					// 24 clocks to a beat, as a MIDI input delivers them to the standalone app.
					for(; clockPosition < g_blockSize; clockPosition += 48000.0 * 60.0 / 24.0 / midiClockBpm)
						midi.addEvent(juce::MidiMessage::midiClock(), static_cast<int>(clockPosition));
					clockPosition -= g_blockSize;
				}
				audioProcessor.processBlock(audio, midi);
				midi.clear();
				if(playHead.playing)
					playHead.ppq += playHead.bpm / 60.0 * g_blockSize / 48000.0;
			}
		}

		template<typename F> auto bridge(const F& _func)
		{
			return processor.getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
			{
				auto* const device = dynamic_cast<md::Device*>(_device);
				require(device != nullptr, "processor did not own a local device");
				md::MicrocontrollerRamBridgeMemory memory(device->getHardware().getUC());
				return _func(*device->getRamBridge(), memory);
			});
		}

		void play()
		{
			for(const bool down : {true, false})
			{
				processor.getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
				{
					const auto packet = md::panelPacket(processor.getModel(), md::PanelControl::Play);
					require(packet && dynamic_cast<md::Device*>(_device)->getHardware().trySendPanelEvent(
						packet->row, down ? packet->mask : uint8_t{0}), "the machine did not take the key");
				});
				process(0.1);
			}
		}

		// The tempo the steps pass at, four to a beat.
		double playedBpm()
		{
			const auto clock = [this]
			{
				return bridge([](auto& _b, auto& _m) { return _m.read8(_b.layout().liveClock); });
			};
			int steps = 0;
			auto last = clock();
			for(int i = 0; i < 125; ++i)
			{
				process(0.032);	// whole blocks, 4 s in all
				const auto now = clock();
				steps += static_cast<uint8_t>(now - last);
				last = now;
			}
			return steps / 4.0 / 4.0 * 60.0;
		}

		mdJucePlugin::AudioPluginAudioProcessor processor;
		juce::AudioProcessor& audioProcessor;
		PlayHead playHead;
		juce::AudioBuffer<float> audio;
		juce::MidiBuffer midi;
		double midiClockBpm = 0.0;
		double clockPosition = 0.0;
	};

	// The menu's choice whether the host's play starts the machine
	void verifyHostStart(const md::MachineModel _model, const juce::File& _home, const std::string& _name)
	{
		// The factory settings of the Monomachine do not follow a MIDI start
		const bool follows = _model == md::MachineModel::Machinedrum;
		Instance machine(_model, _home);
		auto& processor = machine.processor;
		machine.playHead.playing = false;
		machine.process(20.0);
		require(processor.startsWithHost(), _name + "a new instance does not start with the host");
		const auto expect = [&](const bool _runs, const std::string& _what)
		{
			const auto bpm = machine.playedBpm();
			std::cout << "  " << _name << _what << ": " << (bpm > 0.0 ? "runs\n" : "stands still\n");
			require((bpm > 0.0) == _runs, _name + _what);
		};
		const auto host = [&](const bool _plays)
		{
			machine.playHead.playing = _plays;
			machine.playHead.ppq = 0.0;
			machine.process(0.5);
		};
		processor.setStartsWithHost(false);
		host(true);
		expect(false, "host plays, start off");
		float peak = 0.0f;
		for(int i = 0; i < 40; ++i)
		{
			machine.process(0.05);
			peak = std::max(peak, machine.audio.getMagnitude(0, g_blockSize));
		}
		require(peak < 0.001f, _name + "the machine is not silent with start off");
		machine.midi.addEvent(juce::MidiMessage::noteOn(1, 36, uint8_t{100}), 0);	// first MD track; any key of the MM
		for(int i = 0; i < 100; ++i)
		{
			machine.process(0.003);
			peak = std::max(peak, machine.audio.getMagnitude(0, g_blockSize));
		}
		machine.midi.addEvent(juce::MidiMessage::noteOff(1, 36), 0);
		std::cout << "  " << _name << "note while the pattern stands still: peak " << peak << '\n';
		require(peak > 0.01f, _name + "a note from the host is not heard with start off");
		expect(false, "after the note, start off");
		processor.setStartsWithHost(true);
		machine.process(0.5);
		expect(follows, "start on while the host plays");
		processor.setStartsWithHost(false);
		machine.process(0.5);
		expect(false, "start off again while the host plays");
		machine.play();
		expect(true, "own PLAY key, start off");
		host(false);
		expect(true, "host stops, start off");
		require(processor.setTempoExternal(true), _name + "could not select external");
		host(true);
		const auto bpm = machine.playedBpm();
		std::cout << "  " << _name << "external tempo, host at 180, start off: " << bpm << " bpm\n";
		require(std::fabs(bpm - 180.0) < 8.0, _name + "the tempo does not follow the host with start off");

		juce::MemoryBlock state;
		machine.audioProcessor.getStateInformation(state);
		processor.setStartsWithHost(true);
		machine.audioProcessor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
		require(!processor.startsWithHost(), _name + "the project did not keep whether to start with the host");
	}

	void verify(const md::MachineModel _model)
	{
		const bool machinedrum = _model == md::MachineModel::Machinedrum;
		const std::string name = machinedrum ? "MD: " : "MM: ";
		const juce::TemporaryFile folder("mdTempoSyncTest");
		const auto home = folder.getFile();
		require(home.createDirectory().wasOk(), "could not create a data folder");
		struct Cleanup
		{
			juce::File folder;
			~Cleanup() { folder.deleteRecursively(); }
		} cleanup{home};

		Instance machine(_model, home);
		auto& processor = machine.processor;
		require(!processor.isTempoExternal() && !processor.setTempoExternal(true),
			name + "the setting of a machine that is still starting was used");
		if(machinedrum)
		{
			// First run on an empty data folder: the machine formats its flash, then reboots.
			bool done = false;
			for(int second = 0; second < 40 && !done; ++second)
			{
				machine.process(1.0);
				done = processor.serviceFactoryInitialization();
			}
			require(done, "the machine did not finish its first-run initialization");
		}
		for(int second = 0; second < 40 && !processor.isTempoExternal(); ++second)
			machine.process(1.0);
		machine.process(15.0);	// the panel ignores keys while the boot screens show
		require(processor.isTempoExternal() == false, name + "the machine does not start on its own tempo");

		const auto expect = [&](const double _bpm, const std::string& _what)
		{
			const auto bpm = machine.playedBpm();
			std::cout << "  " << name << _what << ": " << bpm << " bpm\n";
			require(std::fabs(bpm - _bpm) < 8.0, name + _what);
		};
		const double own = machine.bridge([](auto& _b, auto& _m) { return _b.readTempo(_m); }) / 24.0;
		machine.play();
		expect(own, "internal, own tempo");
		require(processor.setTempoExternal(true), name + "could not select external");
		machine.process(1.0);
		require(processor.isTempoExternal() == true, name + "external was not kept");
		expect(180.0, "external, host at 180");
		machine.playHead.bpm = 90.0;
		machine.process(0.5);
		expect(90.0, "external, host at 90");

		juce::MemoryBlock state;
		machine.audioProcessor.getStateInformation(state);
		require(processor.setTempoExternal(false), name + "could not select internal");
		machine.process(1.0);
		machine.playHead.bpm = 180.0;
		require(processor.isTempoExternal() == false, name + "internal was not kept");
		expect(90.0, "internal again, at the last tempo");

		machine.audioProcessor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
		bool restored = false;
		for(int second = 0; second < 40 && !restored; ++second)
		{
			machine.process(1.0);
			restored = processor.isTempoExternal() == true;
		}
		require(restored, name + "the project did not keep the setting");

		// The standalone app has no host position: a MIDI clock sets the tempo.
		Instance app(_model, home, false);
		app.process(16.0);
		app.audioProcessor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
		for(int second = 0; second < 40 && app.processor.isTempoExternal() != true; ++second)
			app.process(1.0);
		app.process(15.0);
		app.midi.addEvent(juce::MidiMessage::midiStart(), 0);
		app.midiClockBpm = 150.0;
		if(!machinedrum)
			app.play();	// its factory settings do not follow a MIDI start
		app.process(1.0);
		const auto bpm = app.playedBpm();
		std::cout << "  " << name << "external, MIDI clock at 150: " << bpm << " bpm\n";
		require(std::fabs(bpm - 150.0) < 8.0, name + "a MIDI clock did not set the tempo");
		verifyHostStart(_model, home, name);
		std::cout << "mdTempoSyncTest: " << name << "PASS\n";
	}

	bool addFirmware(const char* const _variable)
	{
		const auto* const path = std::getenv(_variable);
		if(!path || !*path)
			return false;
		synthLib::RomLoader::addSearchPath(
			juce::File(path).getParentDirectory().getFullPathName().toStdString());
		return true;
	}
}

int main()
{
	juce::ScopedJuceInitialiser_GUI juce;
	try
	{
		const bool md = addFirmware("GEARMULATOR_MD_FIRMWARE_BIN");
		const bool mm = addFirmware("GEARMULATOR_MM_FIRMWARE_BIN");
		if(md)
			verify(md::MachineModel::Machinedrum);
		if(mm)
			verify(md::MachineModel::Monomachine);
		if(md || mm)
			return 0;
		std::cout << "mdTempoSyncTest: SKIP (MD/MM firmware not supplied)\n";
		return 77;
	}
	catch(const std::exception& error)
	{
		std::cerr << "mdTempoSyncTest: " << error.what() << '\n';
		return 1;
	}
}
