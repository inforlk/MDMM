#include "mdPluginProcessor.h"

#include "mdLib/mddevice.h"
#include "mdLib/mdhardware.h"
#include "mdLib/mdmc.h"
#include "mdLib/mdpanel.h"
#include "mdLib/mdrambridge.h"

#include "juce_audio_utils/juce_audio_utils.h"
#include "synthLib/romLoader.h"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

// Play pressed while the machine shows its boot screens is played when they end, once, unless Stop follows it.
namespace
{
	constexpr int g_blockSize = 256;

	void require(const bool _condition, const std::string& _message)
	{
		if(!_condition)
			throw std::runtime_error(_message);
	}

	void verify(const md::MachineModel _model)
	{
		const std::string name = _model == md::MachineModel::Machinedrum ? "MD: " : "MM: ";
		const juce::TemporaryFile folder("mdBootPlayFirmwareTest");
		const auto home = folder.getFile();
		require(home.createDirectory().wasOk(), "could not create a data folder");
		struct Cleanup
		{
			juce::File folder;
			~Cleanup() { folder.deleteRecursively(); }
		} cleanup{home};

		mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config;
		config.deviceHomePath = home.getFullPathName().toStdString();
		mdJucePlugin::AudioPluginAudioProcessor processor(_model, config, false);
		juce::AudioProcessor& audioProcessor = processor;
		juce::AudioBuffer<float> audio(2, g_blockSize);
		juce::MidiBuffer midi;
		audioProcessor.prepareToPlay(48000.0, g_blockSize);

		const auto process = [&](const double _seconds)
		{
			for(int block = 0; block < static_cast<int>(_seconds * 48000.0 / g_blockSize); ++block)
			{
				audio.clear();
				midi.clear();
				audioProcessor.processBlock(audio, midi);
			}
		};
		const auto press = [&](const md::PanelControl _control)
		{
			const auto packet = md::panelPacket(_model, _control);
			require(packet && processor.sendPanelEvent(packet->row, packet->mask), name + "the key was refused");
			process(0.1);
			require(processor.sendPanelEvent(packet->row, 0), name + "the key's release was refused");
		};
		const auto playing = [&]
		{
			const auto clock = [&]
			{
				return processor.getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
				{
					auto& device = *dynamic_cast<md::Device*>(_device);
					md::MicrocontrollerRamBridgeMemory memory(device.getHardware().getUC());
					return memory.read8(device.getRamBridge()->layout().liveClock);
				});
			};
			const auto before = clock();
			process(0.7);
			return clock() != before;
		};

		if(_model == md::MachineModel::Machinedrum)
		{
			// First run on an empty data folder: the machine formats its flash, then reboots.
			bool done = false;
			for(int second = 0; second < 40 && !done; ++second)
			{
				process(1.0);
				done = processor.serviceFactoryInitialization();
			}
			require(done, name + "the machine did not finish its first-run initialization");
		}
		process(20.0);
		juce::MemoryBlock state;
		audioProcessor.getStateInformation(state);

		const auto reload = [&]
		{
			const auto epoch = [&]
			{
				return processor.getPlugin().withDeviceLocked([](synthLib::Device* const _device)
				{
					return dynamic_cast<md::Device*>(_device)->hardwareEpoch();
				});
			};
			const auto before = epoch();
			audioProcessor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
			for(int i = 0; i < 600 && epoch() == before; ++i)
			{
				process(0.05);
				(void)processor.serviceProjectStateRestore();
			}
			require(epoch() != before, name + "the project was not loaded");
			process(2.0);
			require(!playing(), name + "the machine plays by itself");
		};

		reload();
		press(md::PanelControl::Play);
		process(12.0);
		require(playing(), name + "a Play pressed while the machine starts was lost");

		reload();
		press(md::PanelControl::Play);
		press(md::PanelControl::Play);
		process(12.0);
		require(playing(), name + "two impatient presses did not make the machine play");

		reload();
		press(md::PanelControl::Play);
		press(md::PanelControl::Stop);
		process(12.0);
		require(!playing(), name + "Stop did not take the Play back");

		press(md::PanelControl::Play);
		require(playing(), name + "Play does not work on a machine that has started");
		press(md::PanelControl::Stop);
		process(0.2);
		require(!playing(), name + "Stop does not work on a machine that has started");
		audioProcessor.releaseResources();
		std::cout << "mdBootPlayFirmwareTest: " << name << "PASS\n";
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
		std::cout << "mdBootPlayFirmwareTest: SKIP (MD/MM firmware not supplied)\n";
		return 77;
	}
	catch(const std::exception& error)
	{
		std::cerr << "mdBootPlayFirmwareTest: " << error.what() << '\n';
		return 1;
	}
}
