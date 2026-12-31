#include "mdPluginProcessor.h"

#include "mdLib/mddevice.h"
#include "mdLib/mdhardware.h"
#include "mdLib/mdplusdrive.h"
#include "mdLib/mdromloader.h"
#include "mdLib/mdstate.h"

#include "baseLib/binarystream.h"
#include "juce_audio_utils/juce_audio_utils.h"
#include "synthLib/romLoader.h"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// New plug-in instances start with the memory the user saved for them, a project always replaces it.
namespace
{
	using Bytes = std::vector<uint8_t>;

	void require(const bool _condition, const std::string& _message)
	{
		if(!_condition)
			throw std::runtime_error(_message);
	}

	class Instance
	{
	public:
		Instance(const md::MachineModel _model, const juce::File& _home)
			: processor(_model, config(_home), false), audioProcessor(processor), audio(2, blockSize)
		{
		}

		~Instance()
		{
			if(prepared)
				audioProcessor.releaseResources();
		}

		static mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig config(const juce::File& _home)
		{
			mdJucePlugin::AudioPluginAudioProcessor::EphemeralConfig result;
			result.deviceHomePath = _home == juce::File() ? std::string() : _home.getFullPathName().toStdString();
			return result;
		}

		void process(const double _seconds)
		{
			if(!prepared)
				audioProcessor.prepareToPlay(48000.0, blockSize);
			prepared = true;
			for(int block = 0; block < static_cast<int>(_seconds * 48000.0 / blockSize); ++block)
			{
				audio.clear();
				audioProcessor.processBlock(audio, midi);
				midi.clear();
			}
		}

		// First run on an empty data folder: the machine formats its flash, then reboots.
		void initializeFactoryFlash()
		{
			for(uint32_t second = 0; second < 40; ++second)
			{
				process(1.0);
				if(processor.serviceFactoryInitialization())
					return;
			}
			throw std::runtime_error("the machine did not finish its first-run initialization");
		}

		template<typename F> auto device(const F& _func)
		{
			return processor.getPlugin().withDeviceLocked([&](synthLib::Device* const _device)
			{
				auto* const device = dynamic_cast<md::Device*>(_device);
				require(device != nullptr, "processor did not own a local device");
				return _func(*device);
			});
		}

		Bytes patchRam() { return device([](md::Device& _d) { return _d.getHardware().copyPatchRam(); }); }
		Bytes flash() { return device([](md::Device& _d) { return _d.getHardware().copyFlashData(); }); }
		Bytes plusDrive() { return device([](md::Device& _d) { return _d.getHardware().copyPlusDriveData(); }); }

		static constexpr int blockSize = 128;
		mdJucePlugin::AudioPluginAudioProcessor processor;
		juce::AudioProcessor& audioProcessor;
		juce::AudioBuffer<float> audio;
		juce::MidiBuffer midi;
		bool prepared = false;
	};

	// The device state as a host project carries it.
	void loadProject(Instance& _instance, const Bytes& _deviceState)
	{
		Bytes framed{1, synthLib::StateTypeGlobal};
		framed.insert(framed.end(), _deviceState.begin(), _deviceState.end());
		baseLib::BinaryStream chunks;
		{
			baseLib::ChunkWriter midi(chunks, "MIDI", 1);
			chunks.write(framed);
		}
		Bytes customData;
		chunks.toVector(customData);
		baseLib::BinaryStream outer;
		outer.write(std::string("DSP56300"));
		outer.write<uint32_t>(2);
		outer.write(customData);
		Bytes project;
		outer.toVector(project);
		_instance.audioProcessor.setStateInformation(project.data(), static_cast<int>(project.size()));
	}

	void verify(const md::MachineModel _model)
	{
		const bool machinedrum = _model == md::MachineModel::Machinedrum;
		const std::string name = machinedrum ? "MD: " : "MM: ";
		const juce::TemporaryFile folder("mdStartupMemoryTest");
		const auto home = folder.getFile();
		require(home.createDirectory().wasOk(), "could not create a data folder");
		struct Cleanup
		{
			juce::File folder;
			~Cleanup() { folder.deleteRecursively(); }
		} cleanup{home};
		const auto memories = home.getChildFile("nvram").getChildFile(machinedrum ? "md-startup" : "mm-startup");
		const auto file = memories.getChildFile("Techno.state");
		const auto unnamed = memories.getSiblingFile(memories.getFileName() + "-v1.state");
		juce::String error;

		auto first = std::make_unique<Instance>(_model, home);
		require(first->processor.supportsStartupMemory() && first->processor.getStartupMemories().isEmpty()
			&& first->processor.getSelectedStartupMemory().isEmpty(),
			name + "a new data folder already had a startup memory");
		require(!first->processor.saveStartupMemory("Techno", error) && error.isNotEmpty() && !file.existsAsFile(),
			name + "the memory of a machine that is still starting was saved");
		if(machinedrum)
			first->initializeFactoryFlash();
		first->process(16.0);
		const auto factoryFlash = first->flash();
		const auto factoryRam = first->patchRam();
		require(first->processor.saveStartupMemory("Empty", error), name + "save failed: " + error.toStdString());
		for(const auto* const bad : {"", " Techno", "a/b", "a:b"})
			require(!first->processor.saveStartupMemory(bad, error) && error.isNotEmpty(),
				name + "a name that is no file name was accepted");

		// Edit the working kit, and on the MD connect a +Drive. The MM has no kit without its
		// factory image, so its memory is edited directly.
		if(machinedrum)
		{
			for(int cc = 16; cc < 24; ++cc)
				first->midi.addEvent(juce::MidiMessage::controllerEvent(1, cc, 100 - cc), cc);
			first->process(1.0);
		}
		else
		{
			auto ram = factoryRam;
			ram[ram.size() / 3] ^= 0x35;
			require(first->device([&](md::Device& _d) { return _d.getHardware().getUC().replacePatchRam(ram); }),
				"could not edit the Monomachine memory");
		}
		if(machinedrum)
			require(first->device([](md::Device& _d)
				{ return _d.installPlusDrive(md::PlusDrive().copyStorage(), false); }),
				"could not connect a +Drive");
		const auto editedRam = first->patchRam();
		require(editedRam != factoryRam, name + "the edit did not reach the machine's memory");
		const auto drive = first->plusDrive();
		require(first->processor.saveStartupMemory("Techno", error), name + "save failed: " + error.toStdString());
		Bytes project;
		require(first->device([&](md::Device& _d) { return _d.getState(project, synthLib::StateTypeGlobal); }),
			name + "could not capture a project");
		first.reset();

		{
			Instance next(_model, home);
			require(next.processor.getSelectedStartupMemory() == "Techno" && next.patchRam() == editedRam,
				name + "a new instance did not start with the saved memory");
			require(next.plusDrive() == drive, name + "a new instance did not get the saved +Drive");
			next.process(16.0);
			require(next.patchRam() != factoryRam, name + "the firmware went back to factory memory");
			require(next.processor.getStartupMemories() == juce::StringArray("Empty", "Techno"),
				name + "the saved memories were not listed");
			require(next.processor.selectStartupMemory("Empty", error), name + "could not select a memory");
			require(!next.processor.selectStartupMemory("Missing", error) && error.isNotEmpty()
				&& next.processor.getSelectedStartupMemory() == "Empty", name + "a missing memory was selected");
		}

		// Selecting changes what the next instance starts with, and only that.
		{
			Instance other(_model, home);
			require(other.patchRam() == factoryRam, name + "the selected memory was not used");
			require(other.processor.selectStartupMemory({}, error), name + "could not select factory memory");
			Instance factory(_model, home);
			require(factory.patchRam() != editedRam && factory.processor.getStartupMemories().size() == 2,
				name + "factory memory was not used, or it deleted the saved ones");
			require(factory.processor.selectStartupMemory("Techno", error), name + "could not select a memory");
		}

		// On a new data folder the Machinedrum formats its flash first, and then starts with the selected memory,
		// unless a project was loaded in between.
		if(machinedrum)
		{
			const juce::TemporaryFile newFolder("mdStartupMemoryTest");
			const Cleanup newCleanup{newFolder.getFile()};
			const auto newHome = newFolder.getFile();
			const auto copyMemories = [&]
			{
				const auto target = newHome.getChildFile("nvram");
				require(newHome.deleteRecursively() && target.createDirectory().wasOk()
					&& memories.copyDirectoryTo(target.getChildFile(memories.getFileName())),
					"could not copy the startup memories");
				Instance chooser(_model, newHome);
				require(chooser.processor.selectStartupMemory("Techno", error), "could not select a memory");
			};
			copyMemories();
			{
				Instance fresh(_model, newHome);
				fresh.initializeFactoryFlash();
				require(fresh.patchRam() == editedRam && fresh.plusDrive() == drive,
					"the startup memory was not used after the first-run initialization");
			}
			// The project is the edited memory, the startup memory another.
			copyMemories();
			{
				Instance hosted(_model, newHome);
				require(hosted.processor.selectStartupMemory("Empty", error), "could not select a memory");
			}
			{
				Instance hosted(_model, newHome);
				loadProject(hosted, project);
				for(int second = 0; second < 60; ++second)
				{
					hosted.process(1.0);
					(void)hosted.processor.serviceProjectStateRestore();
					if(hosted.device([](md::Device& _d) { return !_d.isProjectStateRestorePending()
						&& !_d.getHardware().isFactoryFlashInitializationExpected(); }))
						break;
				}
				const auto current = hosted.patchRam();
				size_t fromProject = 0, fromMemory = 0;
				for(size_t i = 0; i < current.size(); ++i)
				{
					fromProject += current[i] != editedRam[i];
					fromMemory += current[i] != factoryRam[i];
				}
				require(hosted.plusDrive() == drive && fromProject < fromMemory,
					"the startup memory replaced a project loaded during the first-run initialization");
			}
		}

		// A project replaces it completely. Projects without sample flash were saved over factory flash.
		{
			auto otherRam = editedRam;
			otherRam[otherRam.size() / 2] ^= 0x5a;
			Bytes patchOnly;
			require(md::encodeState(patchOnly, otherRam, _model, synthLib::StateTypeGlobal),
				name + "could not encode a patch-only project");
			Instance hosted(_model, home);
			loadProject(hosted, patchOnly);
			require(hosted.patchRam() == otherRam, name + "the startup memory survived a project load");
			require(hosted.plusDrive().empty() && (!machinedrum || hosted.flash() == factoryFlash),
				name + "a project without flash or +Drive took them from the startup memory");
		}

		// A file that cannot be used leaves factory memory running, and nothing deletes it.
		require(file.replaceWithData("damaged", 7), name + "could not damage the file");
		{
			Instance damaged(_model, home);
			require(damaged.device([](md::Device& _d) { return _d.isValid() && _d.hardwareEpoch() == 0; })
				&& damaged.patchRam() != editedRam && file.getSize() == 7,
				name + "a damaged startup memory was not ignored");
			require(damaged.processor.deleteStartupMemory("Techno", error) && !file.exists()
				&& damaged.processor.getSelectedStartupMemory().isEmpty()
				&& damaged.processor.getStartupMemories() == juce::StringArray("Empty"),
				name + "the startup memory was not deleted");
		}
		{
			Instance factory(_model, home);
			require(factory.patchRam() != editedRam, name + "a deleted startup memory was still used");
			loadProject(factory, project);
			require(factory.patchRam() == editedRam, name + "an ordinary project no longer loads");
		}

		// The memory of the first version keeps working until something else is selected.
		{
			require(memories.getChildFile("Empty.state").copyFileTo(unnamed) && memories.deleteRecursively()
				&& memories.getSiblingFile(memories.getFileName() + "-selected.txt").deleteFile(),
				name + "could not set up the first version's file");
			Instance upgraded(_model, home);
			require(upgraded.processor.getSelectedStartupMemory() == "Saved memory"
				&& upgraded.processor.getStartupMemories() == juce::StringArray("Saved memory")
				&& upgraded.patchRam() == factoryRam, name + "the first version's memory was not used");
			require(upgraded.processor.deleteStartupMemory("Saved memory", error) && !unnamed.exists()
				&& upgraded.processor.getStartupMemories().isEmpty(), name + "it was not deleted");
		}

		// The standalone app ignores the choice made for new plug-ins, and loads a saved memory while it runs.
		{
			{
				Instance plugin(_model, home);
				loadProject(plugin, project);
				plugin.process(16.0);
				require(plugin.processor.saveStartupMemory("Live", error), name + "save failed: " + error.toStdString());
			}
			juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Standalone);
			Instance app(_model, home);
			juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Undefined);
			require(app.processor.isStandalone() && app.processor.getStartupMemories() == juce::StringArray("Live"),
				name + "the standalone app does not list the saved memories");
			require(app.patchRam() != editedRam, name + "the standalone app started with the plug-ins' memory");
			app.process(16.0);
			require(app.processor.saveStartupMemory("App", error), name + "save failed: " + error.toStdString());
			require(app.processor.getSelectedStartupMemory() == "Live",
				name + "saving in the standalone app changed what new plug-ins start with");
			require(!app.processor.loadStartupMemory("Missing", error) && error.isNotEmpty(),
				name + "a missing memory was loaded");
			const auto mode = app.processor.getRamRecordingMode();
			require(app.processor.loadStartupMemory("Live", error), name + "load failed: " + error.toStdString());
			for(int second = 0; second < 40; ++second)
			{
				app.process(1.0);
				(void)app.processor.serviceProjectStateRestore();
				if(app.device([](md::Device& _d) { return !_d.isProjectStateRestorePending(); }))
					break;
			}
			const auto reference = Instance(_model, home).patchRam();
			const auto current = app.patchRam();
			size_t differences = 0;
			for(size_t i = 0; i < current.size(); ++i)
				differences += current[i] != reference[i];
			require(differences < current.size() / 100, name + "the running machine did not get the saved memory");
			require(app.processor.getRamRecordingMode() == mode, name + "loading a memory changed the RAM recording mode");
		}

		// "Save All" in the plug-in: the machine that runs gets it back, new instances start as before.
		{
			const auto live = std::make_unique<Instance>(_model, home);
			loadProject(*live, project);
			Bytes factoryProject;
			{
				require(live->processor.selectStartupMemory({}, error), name + "could not select factory memory");
				Instance other(_model, home);
				other.process(16.0);
				require(other.device([&](md::Device& _d) { return _d.getState(factoryProject, synthLib::StateTypeGlobal); }),
					name + "could not capture a project");
				require(live->processor.selectStartupMemory("Live", error), name + "could not select a memory");
			}
			auto& plugin = *live;
			plugin.process(16.0);
			const auto selected = plugin.processor.getSelectedStartupMemory();
			plugin.processor.setSampleNames("33 1234 KICK\n");
			require(plugin.processor.saveStartupMemory("Set", error, false), name + "save failed: " + error.toStdString());
			require(plugin.processor.getSelectedStartupMemory() == selected,
				name + "Save All changed what new instances start with");
			const auto saved = plugin.patchRam();
			plugin.processor.setSampleNames("33 99 SNAR\n");
			loadProject(plugin, factoryProject);
			plugin.process(4.0);
			require(plugin.patchRam() != saved, name + "the other project was not loaded");
			require(plugin.processor.loadStartupMemory("Set", error), name + "load failed: " + error.toStdString());
			for(int second = 0; second < 40; ++second)
			{
				plugin.process(1.0);
				(void)plugin.processor.serviceProjectStateRestore();
				if(plugin.device([](md::Device& _d) { return !_d.isProjectStateRestorePending(); }))
					break;
			}
			const auto current = plugin.patchRam();
			size_t differences = 0;
			for(size_t i = 0; i < current.size(); ++i)
				differences += current[i] != saved[i];
			require(differences < current.size() / 100, name + "the plug-in did not get the saved memory back");
			require(plugin.processor.getSampleNames() == "33 1234 KICK\n", name + "the sample names were not saved");
			require(plugin.processor.deleteStartupMemory("Set", error)
				&& home.findChildFiles(juce::File::findFiles, true, "Set.*").isEmpty(), name + "it was not deleted");
		}

		Instance isolated(_model, {});
		require(!isolated.processor.supportsStartupMemory(),
			name + "an instance without a data folder offered a startup memory");
		std::cout << "mdStartupMemoryTest: " << name << "PASS\n";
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
		std::cout << "mdStartupMemoryTest: SKIP (MD/MM firmware not supplied)\n";
		return 77;
	}
	catch(const std::exception& error)
	{
		std::cerr << "mdStartupMemoryTest: " << error.what() << '\n';
		return 1;
	}
}
