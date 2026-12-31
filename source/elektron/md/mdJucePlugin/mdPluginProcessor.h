#pragma once

#include "jucePluginEditorLib/pluginProcessor.h"
#include "mdComputerKeyboard.h"
#include "mdLcdInteractionModel.h"
#include "mdPanelMidiService.h"
#include "mdSamplePreview.h"
#include "mdLib/mdsamplebank.h"
#include "mdLib/mdtypes.h"
#include "synthLib/performanceReport.h"

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <mutex>
#include <vector>

namespace md
{
	class Device;
}

namespace mdJucePlugin
{
	class StandalonePlusDrivePersistence;

	class AudioPluginAudioProcessor : public jucePluginEditorLib::Processor,
		private juce::Timer
	{
	public:
		struct EphemeralConfig final
		{
			// Tests may explicitly isolate the emulated machine from persistent
			// factory/storage caches. A disengaged value preserves normal discovery;
			// an engaged empty value disables the device home path entirely.
			std::optional<std::string> deviceHomePath;
			// Tests may route the standalone +Drive checkpoint into an isolated
			// directory, which also enables standalone persistence outside the
			// Standalone wrapper. Production leaves this empty.
			juce::File standalonePlusDriveFile;
			// Where a project that fails to load is kept. Ephemeral instances without one keep none.
			std::optional<std::string> rescueFolder;
			// What wantsTrackOutputs is for the others
			bool trackOutputs = false;
		};

	    AudioPluginAudioProcessor();
		explicit AudioPluginAudioProcessor(md::MachineModel _model);
		AudioPluginAudioProcessor(md::MachineModel _model, bool _allowMcpServer);
		AudioPluginAudioProcessor(md::MachineModel _model, EphemeralConfig,
			bool _allowMcpServer = false);
		AudioPluginAudioProcessor(md::MachineModel _model,
			std::vector<uint8_t> _initialPatchRam, bool _allowMcpServer = true);
	    ~AudioPluginAudioProcessor() override;

		md::MachineModel getModel() const { return m_model; }

		// A stereo output for each track besides the machine's own outputs. Hosts learn what outputs a plug-in has
		// when they load it, so what is set here is for the instances loaded from then on.
		bool hasTrackOutputs() const { return getBusCount(false) > 3; }
		bool wantsTrackOutputs() { return getConfig().getBoolValue("trackOutputs", false); }
		void setWantsTrackOutputs(bool _wanted);
		static md::MachineModel getCompiledProductModel();
		static bool hasEmbeddedProductResource(std::string_view _filename);
		juce::File getInstalledFactoryStorageImage() const;
		juce::File getStorageRecoveryImage() const;
		bool loadStorageImage(const juce::File& _source, juce::String& _result);
		bool importPlusDriveImage(const juce::File& _source, juce::String& _result);
		bool exportPlusDriveImage(const juce::File& _target, juce::String& _result);
		bool resetPlusDrive(juce::String& _result);
		bool rebootMachinedrum(juce::String& _result);
		bool isPlusDriveConnected();
		juce::String getPlusDrivePersistenceStatus();

		// The memories new plug-in instances can start with, instead of factory memory. One is
		// written only when the user asks for it, and a project that the host loads always replaces
		// it. The standalone app resumes where it was closed, so there they are loaded into the running machine instead.
		bool supportsStartupMemory() const;
		bool isStandalone() const { return wrapperType == juce::AudioProcessor::wrapperType_Standalone; }
		// Replaces the memory of the running machine, as loading a project does.
		bool loadStartupMemory(const juce::String& _name, juce::String& _error);
		const juce::File& getStartupMemoryFolder() const { return m_startupMemoryFolder; }
		juce::StringArray getStartupMemories() const;
		juce::String getSelectedStartupMemory() const;	// empty: factory memory
		bool selectStartupMemory(const juce::String& _name, juce::String& _error);
		// _select: new plug-in instances start with it from now on.
		bool saveStartupMemory(const juce::String& _name, juce::String& _error, bool _select = true);
		bool deleteStartupMemory(const juce::String& _name, juce::String& _error);

		// A library of kits kept as files, shared by all projects. Loading one replaces the machine's current kit,
		// stored and live, as a pattern change would otherwise bring the old one back.
		bool isKitLibraryReady();	// the machine runs the firmware whose kit format is known, and is not busy
		const juce::File& getKitFolder() const { return m_kitFolder; }
		juce::StringArray getKits() const;
		// Gives the control under an LCD target its default value. False where that is not known.
		bool resetLcdControl(const lcdInteraction::State& _state, const md::FrontPanel& _panel, unsigned _target);
		// What a turn of the control under an LCD target changes, as the board names and shows it. Not set where the
		// machine's memory does not tell.
		struct ControlValue
		{
			int track = 0;
			int parameter = 0;	// tells one control from another
			int value = 0;
			bool atEnd = false;	// a turn may leave it as it is
			std::string name;
			std::string text;
		};
		static constexpr int g_tempoParameter = -1;
		std::optional<ControlValue> readLcdControl(const lcdInteraction::State& _state, const md::FrontPanel& _panel,
			unsigned _target);
		// The tempo the machine runs at, bpm x 24; 0 while it is not known.
		int getMachineTempo();
		// The machine id on each track. False while the machine starts or is busy, or for an OS without known addresses.
		bool readTrackMachines(std::array<uint16_t, 16>& _machines);
		std::string getSampleNames() const;	// a line for each: slot, words, name
		void setSampleNames(const std::string& _text);
		juce::String getCurrentKitName();
		bool saveKit(const juce::String& _name, juce::String& _error);
		bool loadKit(const juce::String& _name, juce::String& _error);
		bool deleteKit(const juce::String& _name, juce::String& _error);
		bool canUndoKitLoad() const;
		bool undoKitLoad(juce::String& _error);

		// Patterns kept as files too, each with the kit it plays with. One loads into the machine's current pattern and
		// current kit, and the undo brings both back.
		juce::StringArray getPatterns() const;
		const juce::File& getPatternFolder() const { return m_patternFolder; }
		juce::String getCurrentPatternName();	// "A01"
		// The current pattern and its kit, as savePattern() keeps them. Empty while the machine starts or is busy.
		std::vector<uint8_t> readPatternAndKit();
		bool savePattern(const juce::String& _name, const std::vector<uint8_t>& _patternAndKit, juce::String& _error) const;
		bool loadPattern(const juce::String& _name, juce::String& _error);
		bool deletePattern(const juce::String& _name, juce::String& _error);
		bool canUndoPatternLoad() const;

		// The machine's own TEMPO IN setting, part of its global settings and so of the project. Not set while the
		// machine is starting, busy or runs a firmware whose memory is not known.
		std::optional<bool> isTempoExternal();
		bool setTempoExternal(bool _external);

		// Whether the machine starts and stops with the host. Without it the host can play notes on it while its own
		// pattern stays silent. Part of the project, on by default.
		bool startsWithHost() { return getPlugin().isMidiTransportEnabled(); }
		void setStartsWithHost(const bool _starts) { getPlugin().setMidiTransportEnabled(_starts); }

		// The machine's MIDI BASE CHANNEL, also in its global settings. With it off the machine takes no notes and no
		// CCs, so neither automation nor the pattern board's mutes and sound controls reach it. False while the
		// machine cannot tell.
		bool isMidiChannelOff();
		bool turnMidiChannelOn();
		// The kit, the global settings in use and their channel, 0x7f for none, as the machine's own dump says it.
		struct MidiSettings { uint8_t kit; uint8_t global; uint8_t channel; };
		std::optional<MidiSettings> readMidiSettings();
		bool serviceFactoryInitialization();
		bool serviceFormattedPlusDriveReboot();
		bool serviceProjectStateRestore();
		std::string getProjectStateRestoreError();
		void setPerformanceDiagnosticsEnabled(bool _enabled);
		bool performanceDiagnosticsActive() const;
		std::string performanceDiagnosticsStatus() const;
		juce::File performanceDiagnosticsFolder() const;
		juce::File performanceDiagnosticsFile() const { return m_performanceReportFile; }
		void setRamRecordingMode(md::RamRecordingMode _mode);
		md::RamRecordingMode getRamRecordingMode() const
		{
			return static_cast<md::RamRecordingMode>(
				m_ramRecordingMode.load(std::memory_order_relaxed));
		}
		bool isRamRecordingModeAvailable();

	    jucePluginEditorLib::PluginEditorState* createEditorState() override;
	    synthLib::Device* createDevice() override;
	    synthLib::Device* newDevice(const synthLib::DeviceCreateParams& _params) override;
		void getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const override;

	    pluginLib::Controller* createController() override;
		void saveChunkData(baseLib::BinaryStream& _stream) override;
		void loadChunkData(baseLib::ChunkReader& _reader) override;
		bool loadCustomData(const std::vector<uint8_t>& _sourceBuffer) override;

		// Bindings that drive the front panel from this instance's MIDI input.
		panelMidi::Service& getPanelMidi() { return *m_panelMidi; }
		// The computer keys the user learned for this machine. Message thread only.
		computerKeyboard::Map& getComputerKeyboard() { return *m_computerKeyboard; }
		bool consumeMidiInput(const synthLib::SMidiEvent& _ev) override;

		// Panel row state shared by the editor (mouse) and panel MIDI. Message
		// thread only.
		md::PanelRowMixer& getPanelRows() { return m_panelRows; }
		// Sends one panel packet to the emulated machine. False if not accepted.
		bool sendPanelEvent(uint8_t _command, uint8_t _argument);

		// The pattern board's view, saved with the project: which tracks are open and what each shows, as
		// SequencerModel::saveTracks writes it. The board hands it in as it changes; a project that is loaded brings
		// its own (or none) and moves boardTracksLoads(), which tells the board to take it.
		std::string getBoardTracks() const;
		void setBoardTracks(std::string _text);
		void restoreBoardTracks(std::string _text);
		uint32_t boardTracksLoads() const { return m_boardTracksLoads.load(std::memory_order_acquire); }

		// Saving never overwrites a project that did not load. While no machine is running (no
		// firmware, for example) the project that was handed in is saved back unchanged, and one that
		// fails to load is first written to a rescue file, named in the error message.
		void getStateInformation(juce::MemoryBlock& _destData) override;
		void setStateInformation(const void* _data, int _sizeInBytes) override;
		// The Machinedrum's samples, with the names the machine keeps or, without a +Drive, the ones given here. False
		// while the machine starts or is busy, or for an OS without known addresses.
		bool readSampleBank(md::SampleBank& _bank);
		// The audio of one of its slots, empty if the machine does not give it.
		std::vector<int16_t> readSampleAudio(int _slot, uint32_t _words);
		// The name of a sample sent to the machine. It holds as long as the slot has that length, and is saved with the
		// project.
		void setSampleName(int _slot, uint32_t _words, const std::string& _name);
		SamplePreview& getSamplePreview() { return m_samplePreview; }
		void addToOutput(juce::AudioBuffer<float>& _buffer) override;

		// The rescue file written for the last project that failed to load, or empty.
		std::string getRescuedProjectPath() const;

	private:
		void applyStartupMemory(md::Device& _device) const;
		juce::File getStartupMemoryFile(const juce::String& _name) const;
		// The names of the memory's samples, which the machine itself does not keep, are in a file next to it.
		juce::File getStartupMemoryNamesFile(const juce::String& _name) const;
		// Calls _func(bridge, memory) under the device lock. False if the machine is not ready for it.
		template<typename F> bool withPatchMemory(const F& _func);
		static BusesProperties createBusesProperties(md::MachineModel _model, bool _trackOutputs);
		static bool readTrackOutputsWanted(md::MachineModel _model);
		bool isBusesLayoutSupported(const BusesLayout& _layout) const override;
		AudioPluginAudioProcessor(md::MachineModel _model,
			std::vector<uint8_t> _initialPatchRam, bool _allowMcpServer,
			bool _ephemeralConfig,
			std::optional<std::string> _deviceHomePath = std::nullopt,
			juce::File _standalonePlusDriveFile = {},
			std::optional<std::string> _rescueFolder = std::nullopt,
			std::optional<bool> _trackOutputs = std::nullopt);
		// Prepare a cold reboot of the live Machinedrum from its own project state,
		// optionally with a replacement +Drive, then commit it only if nothing
		// changed meanwhile.
		bool rebootWithPlusDrive(const std::vector<uint8_t>* _replacement,
			const juce::String& _operation, juce::String& _result);
		void initializeStandalonePlusDrivePersistence();
		// Cold-reboot when a +Drive was installed after the firmware had booted.
		void rebootForPlusDrive();
		bool capturePlusDrivePersistenceSnapshot(bool _includeData,
			uint64_t& _epoch, uint64_t& _generation, bool& _dirty,
			std::vector<uint8_t>& _data);
		void acknowledgePlusDrivePersistence(uint64_t _epoch, uint64_t _generation);
		bool serviceDeferredStateRestore();
		bool serviceStateRestoreFailure();
		void recordStandaloneStartupDiagnostics();
		void reportProjectStateRestoreFailure(const std::string& _error);
		// Writes the project handed in by setStateInformation to a rescue file, once per failed restore.
		bool rescueUnloadedState(uint64_t _generation, std::string& _path);
		void timerCallback() override;

		std::unique_ptr<synthLib::PerformanceReport> m_performanceReport;
		juce::File m_performanceReportFile;
		bool m_performanceFolderError = false;
		const md::MachineModel m_model;
		const std::vector<uint8_t> m_initialPatchRam;
		const std::optional<std::string> m_deviceHomePath;
		const juce::File m_standalonePlusDriveFile;
		std::mutex m_storageLoadMutex;
		std::unique_ptr<StandalonePlusDrivePersistence> m_standalonePlusDrive;
		uint64_t m_reportedRestoreFailureGeneration = 0;
		const std::optional<std::string> m_rescueFolder;
		// Not set when this instance has no data folder to keep startup memories in.
		const juce::File m_startupMemoryFolder;
		const juce::File m_kitFolder;
		const juce::File m_patternFolder;
		struct ReplacedKit
		{
			int slot = 0;
			std::vector<uint8_t> stored;
			std::vector<uint8_t> live;	// with its unsaved edits
			int pattern = -1;	// what a pattern load replaced
			std::vector<uint8_t> patternBytes;
		};
		mutable std::mutex m_replacedKitMutex;
		std::optional<ReplacedKit> m_replacedKit;	// what the last kit or pattern load replaced
		// Reads or writes a file of the kit and pattern libraries.
		bool writeLibraryFile(const juce::File& _file, const char* _header, const std::vector<uint8_t>& _record,
			juce::String& _error) const;
		// _pattern: empty for a kit alone.
		bool loadIntoMachine(const std::vector<uint8_t>& _pattern, const std::vector<uint8_t>& _kit, juce::String& _error);
		mutable std::mutex m_incomingStateMutex;
		std::vector<uint8_t> m_incomingState;			// the last project handed to setStateInformation
		std::optional<uint64_t> m_rescuedGeneration;	// restore generation the rescue file belongs to
		std::string m_rescuedProjectPath;
		juce::File m_startupDiagnosticsFile;
		double m_startupDiagnosticsStartMilliseconds = 0.0;
		bool m_startupDiagnosticsEnabled = false;
		std::atomic<uint8_t> m_ramRecordingMode{
			static_cast<uint8_t>(md::RamRecordingMode::Original)};
		bool m_ramRecordingModeChunkSeen = false;
		md::PanelRowMixer m_panelRows;
		mutable std::mutex m_boardTracksMutex;
		std::string m_boardTracks;
		std::atomic<uint32_t> m_boardTracksLoads{0};
		struct SampleLabel
		{
			uint32_t words = 0;
			std::string name;
		};
		mutable std::mutex m_sampleNamesMutex;
		std::map<int, SampleLabel> m_sampleNames;
		SamplePreview m_samplePreview;
		std::unique_ptr<panelMidi::Service> m_panelMidi;
		std::unique_ptr<computerKeyboard::Map> m_computerKeyboard;
		JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioPluginAudioProcessor)
	};
}
