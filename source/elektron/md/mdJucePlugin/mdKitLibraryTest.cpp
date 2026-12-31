#include "mdPluginProcessor.h"

#include "mdLib/mddevice.h"
#include "mdLib/mdhardware.h"
#include "mdLib/mdmidiprotocol.h"
#include "mdLib/mdpanel.h"
#include "mdLib/mdrambridge.h"

#include "juce_audio_utils/juce_audio_utils.h"
#include "synthLib/romLoader.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// Kits saved to files load into the machine that runs, and what they replace comes back.
namespace
{
	using Bytes = std::vector<uint8_t>;
	constexpr int g_blockSize = 128;

	void require(const bool _condition, const std::string& _message)
	{
		if(!_condition)
			throw std::runtime_error(_message);
	}

	struct Instance
	{
		Instance(const md::MachineModel _model, const juce::File& _home)
			: processor(_model, config(_home), false), audioProcessor(processor), audio(2, g_blockSize)
		{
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
				audioProcessor.processBlock(audio, midi);
				midi.clear();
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

		Bytes live() { return bridge([](auto& _b, auto& _m) { return _b.readLiveKit(_m); }); }
		int slot() { return bridge([](auto& _b, auto& _m) { return _b.currentKit(_m); }); }
		Bytes stored() { return bridge([](auto& _b, auto& _m) { return _b.readStoredKit(_m, _b.currentKit(_m)); }); }

		mdJucePlugin::AudioPluginAudioProcessor processor;
		juce::AudioProcessor& audioProcessor;
		juce::AudioBuffer<float> audio;
		juce::MidiBuffer midi;
	};

	void verify(const md::MachineModel _model)
	{
		const bool machinedrum = _model == md::MachineModel::Machinedrum;
		const std::string name = machinedrum ? "MD: " : "MM: ";
		const juce::TemporaryFile folder("mdKitLibraryTest");
		const auto home = folder.getFile();
		require(home.createDirectory().wasOk(), "could not create a data folder");
		struct Cleanup
		{
			juce::File folder;
			~Cleanup() { folder.deleteRecursively(); }
		} cleanup{home};
		juce::String error;

		Instance machine(_model, home);
		auto& processor = machine.processor;
		require(!processor.isKitLibraryReady() && !processor.saveKit("Early", error) && error.isNotEmpty()
			&& processor.getKits().isEmpty(), name + "a kit was saved from a machine that is still starting");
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
		for(int second = 0; second < 40 && !processor.isKitLibraryReady(); ++second)
			machine.process(1.0);
		machine.process(4.0);
		require(processor.isKitLibraryReady(), name + "the kit library is not ready");

		const auto slot = machine.slot();
		const auto original = machine.live();
		require(processor.saveKit("Original", error), name + "save failed: " + error.toStdString());
		for(const auto* const bad : {"", " Kit", "a/b", "a:b"})
			require(!processor.saveKit(bad, error) && error.isNotEmpty(), name + "a bad name was accepted");

		// Turn some knobs without saving the kit in the machine: they are part of what is saved.
		for(int cc = 48; cc < 56; ++cc)
			machine.midi.addEvent(juce::MidiMessage::controllerEvent(1, cc, 100 - cc), cc);
		machine.process(1.0);
		const auto edited = machine.live();
		const auto storedBefore = machine.stored();
		require(edited != original, name + "the knobs did not reach the kit");
		require(processor.saveKit("Edited", error), name + "save failed: " + error.toStdString());
		require(processor.getKits() == juce::StringArray("Edited", "Original"), name + "the kits were not listed");
		require(!processor.canUndoKitLoad(), name + "something to undo before a load");

		require(processor.loadKit("Original", error), name + "load failed: " + error.toStdString());
		machine.process(1.0);
		require(machine.live() == original && machine.stored() == original && machine.slot() == slot,
			name + "the kit was not loaded");
		require(processor.canUndoKitLoad() && processor.undoKitLoad(error) && !processor.canUndoKitLoad(),
			name + "undo failed: " + error.toStdString());
		machine.process(1.0);
		require(machine.live() == edited, name + "undo did not bring the unsaved edits back");
		require(storedBefore.size() == edited.size(), name + "kit size");

		require(processor.loadKit("Original", error) && (machine.process(1.0), processor.loadKit("Edited", error)),
			name + "load failed: " + error.toStdString());
		machine.process(1.0);
		require(machine.live() == edited, name + "the edited kit was not loaded");

		// A pattern goes to another place with its kit. The machine finds the kit through the pattern.
		{
			const auto patternOf = [&](const int _pattern)
				{ return machine.bridge([&](auto& _b, auto& _m) { return _b.readPatternBytes(_m, _pattern); }); };
			const auto current = [&] { return machine.bridge([](auto& _b, auto& _m) { return _b.currentPattern(_m); }); };
			const auto select = [&](const int _pattern)
			{
				const auto message = md::midiProtocol::selectPattern(_model, _pattern);
				machine.midi.addEvent(juce::MidiMessage::createSysExMessage(message.data(), static_cast<int>(message.size())), 0);
				machine.process(2.0);
				require(current() == _pattern, name + "the pattern was not selected");
			};
			const auto kitByte = md::RamBridge::layoutFor(_model).patternKit;
			const auto withoutKit = [&](Bytes _bytes) { _bytes[kitByte] = 0; return _bytes; };
			const auto source = current();
			machine.bridge([&](auto& _b, auto& _m)
			{
				for(const auto step : {0, 3, 7, 14})
					(void)_b.setTrig(_m, source, 1, step, true);
				(void)_b.setLock(_m, source, 1, 2, 3, 77);
				return _b.setLength(_m, source, 15);
			});
			const auto sourceBytes = patternOf(source);
			const auto sourceKit = machine.live();
			require(!processor.canUndoPatternLoad() && processor.savePattern("Beat", processor.readPatternAndKit(), error)
				&& processor.getPatterns() == juce::StringArray("Beat"), name + "save failed: " + error.toStdString());

			// Give patterns 20 and 21 kits of their own, and see that the machine follows that byte.
			for(const auto pattern : {20, 21})
			{
				machine.bridge([&](auto& _b, auto& _m)
					{ return _b.replacePattern(_m, pattern, _b.readPatternBytes(_m, pattern), pattern + 10); });
				select(pattern);
				require(machine.slot() == pattern + 10, name + "the pattern does not name its kit where expected");
			}
			const auto oldPattern = patternOf(21);
			const auto oldKit = machine.live();
			const auto neighbour = patternOf(20);
			require(processor.loadPattern("Beat", error), name + "load failed: " + error.toStdString());
			machine.process(1.0);
			require(withoutKit(patternOf(21)) == withoutKit(sourceBytes) && machine.slot() == 31
				&& machine.live() == sourceKit && machine.stored() == sourceKit, name + "the pattern was not loaded");
			require(patternOf(20) == neighbour && patternOf(source) == sourceBytes, name + "another pattern changed");
			select(20);
			select(21);
			require(machine.slot() == 31 && machine.live() == sourceKit, name + "the pattern lost its kit");
			require(!processor.canUndoPatternLoad() || !processor.canUndoKitLoad(), name + "two loads to undo");
			require(processor.canUndoPatternLoad() && processor.undoKitLoad(error) && !processor.canUndoPatternLoad(),
				name + "undo failed: " + error.toStdString());
			machine.process(1.0);
			require(patternOf(21) == oldPattern && machine.live() == oldKit && machine.slot() == 31,
				name + "undo did not bring the pattern and its kit back");

			// While it plays: the step stays inside the new length.
			const auto play = md::panelPacket(_model, md::PanelControl::Play);
			const auto press = [&](const std::optional<md::PanelPacket>& _key)
			{
				require(_key && processor.sendPanelEvent(_key->row, _key->mask), name + "the key was refused");
				machine.process(0.1);
				require(processor.sendPanelEvent(_key->row, 0), name + "the key was refused");
			};
			press(play);
			machine.process(1.0);
			require(processor.loadPattern("Beat", error), name + "load failed: " + error.toStdString());
			machine.process(8.0);
			int highest = 0;
			for(int i = 0; i < 400; ++i)
			{
				machine.process(0.01);
				highest = std::max(highest, machine.bridge([](auto& _b, auto& _m)
					{ return static_cast<int>(_m.read8(_b.layout().liveStep)); }));
			}
			require(highest == 14, name + "the playing machine did not take the new length: " + std::to_string(highest));
			press(md::panelPacket(_model, md::PanelControl::Stop));
			machine.process(1.0);

			const auto beat = processor.getPatternFolder().getChildFile("Beat.pattern");
			juce::MemoryBlock data;
			require(beat.loadFileAsData(data), name + "no pattern file");
			static_cast<char*>(data.getData())[data.getSize() / 2] ^= 1;
			require(processor.getPatternFolder().getChildFile("Bad.pattern").replaceWithData(data.getData(), data.getSize())
				&& !processor.loadPattern("Bad", error) && error.isNotEmpty(), name + "a damaged pattern was loaded");
			require(processor.deletePattern("Beat", error) && !beat.exists(), name + "the pattern was not deleted");
			select(source);
			require(processor.loadKit("Edited", error), name + "load failed: " + error.toStdString());
			machine.process(1.0);
		}

		// A file that is damaged or from the other machine changes nothing.
		const auto file = processor.getKitFolder().getChildFile("Original.kit");
		juce::MemoryBlock bytes;
		require(file.loadFileAsData(bytes), name + "no kit file");
		static_cast<char*>(bytes.getData())[bytes.getSize() / 2] ^= 1;
		require(processor.getKitFolder().getChildFile("Damaged.kit").replaceWithData(bytes.getData(), bytes.getSize())
			&& processor.getKitFolder().getChildFile("Short.kit").replaceWithData("MDKIT  1", 8), "could not write");
		for(const auto* const bad : {"Damaged", "Short", "Missing"})
			require(!processor.loadKit(bad, error) && error.isNotEmpty(), name + "a bad kit file was loaded");
		machine.process(1.0);
		require(machine.live() == edited, name + "a bad kit file changed the machine");
		require(processor.deleteKit("Original", error) && !file.exists(), name + "the kit was not deleted");
		std::cout << "mdKitLibraryTest: " << name << "PASS\n";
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
		std::cout << "mdKitLibraryTest: SKIP (MD/MM firmware not supplied)\n";
		return 77;
	}
	catch(const std::exception& error)
	{
		std::cerr << "mdKitLibraryTest: " << error.what() << '\n';
		return 1;
	}
}
