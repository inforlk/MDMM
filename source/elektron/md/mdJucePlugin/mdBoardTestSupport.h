#pragma once

#include "mdController.h"
#include "mdPluginProcessor.h"

#include "mdLib/mddevice.h"
#include "mdLib/mdhardware.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <stdexcept>
#include <string>

// A machine on the real firmware for the tests of the views that cover the panel.
namespace mdJucePlugin::boardTest
{
	inline constexpr int g_blockSize = 512;

	inline void require(const bool _condition, const std::string& _message)
	{
		if(!_condition)
			throw std::runtime_error(_message);
	}

	// An own data folder, so no user storage is loaded or written.
	struct DataFolder
	{
		DataFolder() { require(folder.createDirectory().wasOk(), "could not create a data folder"); }
		~DataFolder() { folder.deleteRecursively(); }

		mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config() const
		{
			mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig result;
			result.deviceHomePath = folder.getFullPathName().toStdString();
			return result;
		}

		const juce::File folder = juce::File::createTempFile("mdBoardTest");
	};

	class Machine
	{
	public:
		explicit Machine(const md::MachineModel _model)
			: m_processor(_model, m_folder.config(), false), m_audio(2, g_blockSize)
		{
			m_processor.setForceSoftwareRendererForSession(true);
			static_cast<juce::AudioProcessor&>(m_processor).prepareToPlay(48000.0, g_blockSize);
		}

		~Machine()
		{
			static_cast<juce::AudioProcessor&>(m_processor).releaseResources();
		}

		mdJucePlugin::AudioPluginAudioProcessor& processor() { return m_processor; }

		void process(const int _blocks)
		{
			for(int i = 0; i < _blocks; ++i)
			{
				m_audio.clear();
				static_cast<juce::AudioProcessor&>(m_processor).processBlock(m_audio, m_midi);
				m_midi.clear();
			}
		}

		// With the next block.
		void note(const int _channel, const int _note, const bool _on = true)
		{
			m_midi.addEvent(_on ? juce::MidiMessage::noteOn(_channel, _note, juce::uint8(120))
				: juce::MidiMessage::noteOff(_channel, _note), 0);
		}

		void seconds(const double _seconds) { process(static_cast<int>(_seconds * 48000.0 / g_blockSize)); }

		template<typename F> auto withDevice(F&& _f)
		{
			return m_processor.getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
			{
				auto* const device = dynamic_cast<md::Device*>(_device);
				require(device != nullptr, "processor has no MD/MM device");
				return _f(*device);
			});
		}

		md::RamKitView readKit()
		{
			return withDevice([&](md::Device& _device)
			{
				md::RamKitView kit;
				md::MicrocontrollerRamBridgeMemory memory(_device.getHardware().getUC());
				_device.getRamBridge()->readKit(memory, kit);
				return kit;
			});
		}

		md::RamPatternView readPattern(const int _pattern)
		{
			return withDevice([&](md::Device& _device)
			{
				md::RamPatternView view;
				md::MicrocontrollerRamBridgeMemory memory(_device.getHardware().getUC());
				const auto& bridge = *_device.getRamBridge();
				bridge.readPattern(memory, _pattern, view);
				// As the bridge publishes it: with the working kit and the tempo.
				bridge.readKit(memory, view.kit);
				view.tempo = bridge.readTempo(memory);
				return view;
			});
		}

		int readMutes()
		{
			return withDevice([&](md::Device& _device)
			{
				md::MicrocontrollerRamBridgeMemory memory(_device.getHardware().getUC());
				return static_cast<int>(_device.getRamBridge()->readMutes(memory));
			});
		}

		void boot()
		{
			for(int waited = 0;; waited += 20)
			{
				require(waited < 60 * 48000 / g_blockSize, "firmware did not become ready");
				process(20);
				// A Machinedrum without its factory data formats its flash first and starts again.
				(void)m_processor.serviceFactoryInitialization();
				if(withDevice([](md::Device& _device)
					{
						return _device.getHardware().isFirmwareMidiReady() && _device.getRamBridge()->isAvailable()
							&& !_device.getHardware().isFactoryFlashInitializationExpected();
					}))
					break;
			}
		}

		// What the controller's timer does in the plugin; a test without a message loop runs it itself.
		void serviceController()
		{
			dynamic_cast<mdJucePlugin::Controller&>(m_processor.getController()).processPendingMidiMessages();
		}

		// Kit edits go out as the plugin's parameters, which wait for the firmware's global and kit settings.
		void synchronize()
		{
			auto& controller = dynamic_cast<mdJucePlugin::Controller&>(m_processor.getController());
			for(int waited = 0; !controller.isAutomationSynchronized(); ++waited)
			{
				require(waited < 12000, "plugin did not synchronize with the firmware");
				process(1);
				if(waited % 8 == 0)
					controller.processPendingMidiMessages();
			}
		}

	private:
		const DataFolder m_folder;
		mdJucePlugin::AudioPluginAudioProcessor m_processor;
		juce::AudioBuffer<float> m_audio;
		juce::MidiBuffer m_midi;
	};
}
