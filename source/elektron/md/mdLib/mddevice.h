#pragma once

#include <memory>
#include <string>
#include <utility>

#include "mdbootplay.h"
#include "mdhardware.h"
#include "mdpadrepair.h"
#include "mdrambridge.h"
#include "mdreceivescreen.h"
#include "mdsyseximport.h"
#include "mdsysexdumpexport.h"
#include "mdsysexrecorder.h"

#include "synthLib/device.h"

namespace md
{
	struct DevicePreparedStateTestAccess;

	class Device : public synthLib::Device
	{
	public:
		enum class ProjectStateRestoreStatus
		{
			Idle,
			Preparing,
			Initializing,
			Finalizing,
			Failed
		};

		class PreparationContext
		{
		public:
			PreparationContext(const PreparationContext&) = delete;
			PreparationContext& operator=(const PreparationContext&) = delete;
			~PreparationContext() = default;

		private:
			friend class Device;
			friend struct DevicePreparedStateTestAccess;

			PreparationContext(const synthLib::DeviceCreateParams& _params,
				MachineModel _model)
				: m_romData(_params.romData)
				, m_romName(_params.romName)
				, m_homePath(_params.homePath)
				, m_model(_model)
			{
			}

			// Preparation may continue after the originating Device is replaced, so this
			// context must own ROM bytes supplied in DeviceCreateParams. That adds exactly
			// params.romData.size() persistent bytes (8 MiB for an in-memory MD/MM ROM,
			// zero for the normal filesystem-discovery path). Capturing the shared context
			// itself remains O(1); changing Hardware/Rom to shared immutable storage is a
			// separate, wider memory-layout change.
			const std::vector<uint8_t> m_romData;
			const std::string m_romName;
			const std::string m_homePath;
			const MachineModel m_model;
		};

		class PreparedState
		{
		public:
			PreparedState(const PreparedState&) = delete;
			PreparedState& operator=(const PreparedState&) = delete;
			PreparedState(PreparedState&&) noexcept = default;
			PreparedState& operator=(PreparedState&&) noexcept = default;
			~PreparedState() = default;

		private:
			friend class Device;
			friend struct DevicePreparedStateTestAccess;

			PreparedState(std::shared_ptr<const PreparationContext> _context,
				std::unique_ptr<Hardware> _hardware, const bool _containsFlash,
				const bool _containsPlusDrive)
				: m_context(std::move(_context)), m_hardware(std::move(_hardware))
				, m_containsFlash(_containsFlash)
				, m_containsPlusDrive(_containsPlusDrive)
			{
			}

			std::shared_ptr<const PreparationContext> m_context;
			std::unique_ptr<Hardware> m_hardware;
			bool m_containsFlash = false;
			bool m_containsPlusDrive = false;
			bool m_committed = false;
		};

		Device(const synthLib::DeviceCreateParams& _params,
			const std::vector<uint8_t>& _initialPatchRam = {});

		float getSamplerate() const override;
		bool isValid() const override;
		bool getState(std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		StateEncoder captureState(synthLib::StateType _type) override;
		bool setState(const std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool supportsStateTransactions() const override { return true; }
		std::unique_ptr<synthLib::Device::StateTransaction> beginStateTransaction(
			std::shared_ptr<const std::vector<uint8_t>> _state,
			synthLib::StateType _type) override;
		bool finishStateTransaction(synthLib::Device::StateTransaction& _transaction) override;
		std::shared_ptr<const PreparationContext> getPreparationContext() const
		{
			return m_preparationContext;
		}
		static std::unique_ptr<PreparedState> prepareState(
			std::shared_ptr<const PreparationContext> _context,
			const std::vector<uint8_t>& _state, synthLib::StateType _type,
			const FactoryFlashSnapshot& _factoryFlash = {},
			std::string* _error = nullptr);
		// A sparse UW state cannot be validated without its matching factory
		// baseline. Keep the live Hardware authoritative while an isolated candidate
		// performs first-run initialization, then cold-boot the validated images.
		bool hasDeferredStateRestore() const
		{
			return m_restoreStatus == ProjectStateRestoreStatus::Initializing
				|| m_restoreStatus == ProjectStateRestoreStatus::Finalizing;
		}
		uint64_t deferredStateGeneration() const { return m_deferredStateGeneration; }
		std::unique_ptr<PreparedState> takeFinishedDeferredState(uint64_t& _generation);
		static std::unique_ptr<PreparedState> makeDeferredStateReboot(
			const PreparedState& _validated);
		// Requires exclusive access to this Device. A successful exchange leaves the
		// retired Hardware in _prepared so its destruction can happen after the
		// caller releases any process/control lock.
		bool commitPreparedState(PreparedState& _prepared);
		// Boots this machine from _state instead of factory memory. Only for a Device that no
		// host or audio thread uses yet. The machine is left as it was if this returns false.
		bool applyStartupState(const std::vector<uint8_t>& _state, std::string& _error);
		// The same for a machine that had to finish its first-run initialization before it could take one.
		bool commitStartupState(PreparedState& _prepared);
		bool commitDeferredStateRestore(PreparedState& _prepared, uint64_t _generation);
		bool rejectDeferredStateRestore(uint64_t _generation, std::string _error);
		ProjectStateRestoreStatus projectStateRestoreStatus() const { return m_restoreStatus; }
		const std::string& projectStateRestoreError() const { return m_restoreError; }
		bool captureFactoryFlashCachePersistence(std::string& _filename,
			FactoryFlashSnapshot& _snapshot, std::string& _error);
		static bool materializeFactoryFlashCache(FactoryFlashSnapshot& _snapshot,
			const std::shared_ptr<const PreparationContext>& _context,
			std::string& _error);
		static bool writeFactoryFlashCachePersistence(const std::string& _filename,
			const std::vector<uint8_t>& _cache, std::string& _error);
		uint32_t getChannelCountIn() override;
		uint32_t getChannelCountOut() override;
		// The synchronous scheduler needs no extra host-block MIDI reserve.
		uint32_t getDefaultLatencyBlocks() const override { return 0; }
		// The output queue's cushion delays everything the host hears (mdhostaudioqueue.h)
		uint32_t getInternalLatencyMidiToOutput() const override
		{
			return g_hostAudioOutputCushionFrames;
		}
		uint32_t getInternalLatencyInputToOutput() const override
		{
			return g_hostAudioInputSafetyFrames + g_hostAudioOutputCushionFrames;
		}
		bool setDspClockPercent(uint32_t _percent) override;
		uint32_t getDspClockPercent() const override;
		uint64_t getDspClockHz() const override;
		MachineModel getModel() const { return m_model; }
		bool supportsRamRecordingMode() const
		{
			return m_hardware && m_hardware->supportsRamRecordingMode();
		}
		void setRamRecordingMode(RamRecordingMode _mode);
		RamRecordingMode ramRecordingMode() const { return m_ramRecordingMode; }
		uint64_t hardwareEpoch() const { return m_hardwareEpoch; }
		// Install a validated +Drive image into the live machine and into any
		// project-state restore that is still pending, so the pending restore cannot
		// later replace it. Requires the owning Plugin/processor lock.
		bool installPlusDrive(const std::vector<uint8_t>& _data, bool _dirty);
		// All import lifecycle calls require the owning Plugin/processor lock.
		// Payload ownership remains in TurboMidiTransfer; dialogs carry only tickets.
		std::optional<SysexImportTicket> beginUserSysexImport();
		SysexImportStartResult startUserSysexImport(const SysexImportTicket& ticket,
			PreparedMidiSysexTransfer& transfer, bool receiveModeConfirmed);
		// The Monomachine only takes dumps in a window of its own. When this is true an import that starts without
		// receiveModeConfirmed opens it, and goes back to the main screen at the end. The panel's keys rest meanwhile.
		bool opensReceiveScreen() const { return m_receiveScreen.supports(m_hardware->firmwareFingerprint()); }
		bool cancelUserSysexImport(const SysexImportTicket& ticket, std::vector<uint8_t>& retired);
		bool resumeUserSysexImport(const SysexImportTicket& ticket, uint32_t transferId,
			size_t receiveStep, bool receiveModeConfirmed);
		bool retireUserSysexImport(const SysexImportTicket& ticket, std::vector<uint8_t>& retired);
		SysexImportProgress userSysexImportProgress() const;
		// Recording requires the same lock. _storage must already be reserved;
		// stop() hands the bytes back so they are freed outside the lock.
		bool startSysexRecording(std::vector<uint8_t>& _storage);
		bool stopSysexRecording(std::vector<uint8_t>& _bytes, MidiSysexRecordingStatus& _status);
		const MidiSysexRecordingStatus& sysexRecordingStatus() const { return m_sysexRecorder.status(); }
		// Request-driven export into the same recorder. The recording is taken with
		// stopSysexRecording() once progress reports Complete or Failed.
		bool startSysexDumpExport(SysexDumpScope _scope, bool _saveKitFirst, std::vector<uint8_t>& _storage);
		void cancelSysexDumpExport() { m_sysexDumpExport.cancel(); }
		const SysexDumpExportProgress& sysexDumpExportProgress() const { return m_sysexDumpExport.progress(); }
		void setNativeProgramChangesEnabled(bool _enabled) { m_nativeProgramChangesEnabled = _enabled; }
		bool nativeProgramChangesEnabled() const { return m_nativeProgramChangesEnabled; }
		bool isProjectStateRestorePending() const
		{
			return m_restoreStatus == ProjectStateRestoreStatus::Preparing
				|| m_restoreStatus == ProjectStateRestoreStatus::Initializing
				|| m_restoreStatus == ProjectStateRestoreStatus::Finalizing
				|| m_hardware->isProjectStateRestorePending();
		}
		// Panel interaction remains directed at the audible live machine while a
		// replacement is prepared. It is intentionally ephemeral across the reboot.
		bool sendPanelEvent(uint8_t _command, uint8_t _argument)
		{
			if(isAutoImportRunning())
				return true;
			return m_hardware->trySendPanelEvent(_command, m_bootPlay.filter(_command, _argument));
		}
		// The machine's boot screens are over, so it takes keys and samples.
		bool isBootFinished() const { return m_bootPlay.ready(); }
		PanelInputQueueStatus getPanelInputStatus() const
		{
			return m_hardware->getPanelInputStatus();
		}
		FrontPanel getFrontPanelSnapshot() const { return m_frontPanelPublisher->read(); }
		std::shared_ptr<FrontPanelPublisher> getFrontPanelPublisher() const
		{
			return m_frontPanelPublisher;
		}
		FrontPanelPublishedState getFrontPanelPublishedState() const
		{
			return m_frontPanelPublisher->readPublishedState();
		}
		size_t drainFrontPanelLedTransitions(FrontPanelLedTransition* _output,
			size_t _capacity)
		{
			return m_frontPanelPublisher->drainLedTransitions(_output, _capacity);
		}
		FrontPanelLedTransitionStatus getFrontPanelLedTransitionStatus() const
		{
			return m_frontPanelPublisher->getLedTransitionStatus();
		}
		// Direct access for the in-process editor (option B): the front-panel LCD/LED state
		// and panel-event injection. Only valid for a local (non-bridged) device instance.
		Hardware& getHardware() { return *m_hardware; }
		const Hardware& getHardware() const { return *m_hardware; }

		// Direct sequencer reads and edits in emulated RAM; serviced at the start of every processAudio block. Shared
		// like the front panel publisher, so a UI may keep it past the device.
		const std::shared_ptr<RamBridge>& getRamBridge() const { return m_ramBridge; }

	protected:
		void extraLatencyChanged() override;
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response) override;

	private:
		friend struct DevicePreparedStateTestAccess;
		bool matchesUserSysexImport(const SysexImportTicket& ticket) const;

		class StateTransactionImpl final : public synthLib::Device::StateTransaction
		{
		public:
			bool prepare() override;

		private:
			friend class Device;
			StateTransactionImpl(std::shared_ptr<const PreparationContext> _context,
				std::shared_ptr<const std::vector<uint8_t>> _state,
				synthLib::StateType _type,
				FactoryFlashSnapshot _factoryFlash, uint64_t _generation,
				std::unique_ptr<PreparedState> _displaced)
				: m_context(std::move(_context)), m_state(std::move(_state)), m_type(_type)
				, m_factoryFlash(std::move(_factoryFlash))
				, m_generation(_generation), m_displaced(std::move(_displaced))
			{
			}

			std::shared_ptr<const PreparationContext> m_context;
			std::shared_ptr<const std::vector<uint8_t>> m_state;
			synthLib::StateType m_type;
			FactoryFlashSnapshot m_factoryFlash;
			uint64_t m_generation;
			std::unique_ptr<PreparedState> m_displaced;
			std::unique_ptr<PreparedState> m_prepared;
			std::string m_error;
			// Disposed with the transaction outside the realtime device lock.
			std::vector<uint8_t> m_retiredSysex;
		};

		void clearProjectStateRestore();
		void failProjectStateRestore(std::string _error);

		const MachineModel m_model;
		const bool m_trackOutputs;
		std::shared_ptr<FrontPanelPublisher> m_frontPanelPublisher;
		std::shared_ptr<const PreparationContext> m_preparationContext;
		std::unique_ptr<Hardware> m_hardware;
		std::unique_ptr<PreparedState> m_deferredPreparedState;
		std::shared_ptr<const std::vector<uint8_t>> m_requestedState;
		// copy of the Machinedrum ROM for the encoders that captureState() returns
		std::shared_ptr<const std::vector<uint8_t>> m_romBaseline;
		uint64_t m_romBaselineFingerprint = 0;
		void updateRomBaseline(const Hardware& _hardware);
		synthLib::StateType m_requestedStateType = synthLib::StateTypeGlobal;
		ProjectStateRestoreStatus m_restoreStatus = ProjectStateRestoreStatus::Idle;
		std::string m_restoreError;
		bool m_nativeProgramChangesEnabled = true;
		RamRecordingMode m_ramRecordingMode = RamRecordingMode::Original;
		std::string m_mdFlashCacheFilename;
		uint64_t m_hardwareEpoch = 0;
		// True until the first state commit after applyStartupState().
		bool m_runsStartupState = false;
		const uint64_t m_sysexDeviceId;
		SysexImportTicket m_sysexTicket;
		MidiSysexRecorder m_sysexRecorder;
		SysexDumpExport m_sysexDumpExport;
		bool m_sysexStarted = false;
		bool m_sysexPendingCancelled = false;
		enum class AutoImport : uint8_t { Off, Opening, Sending, Closing, Done, Failed, Cancelled };
		bool isAutoImportRunning() const
		{
			return m_autoImport == AutoImport::Opening || m_autoImport == AutoImport::Sending
				|| m_autoImport == AutoImport::Closing;
		}
		void serviceAutoImport(RamBridgeMemory& _memory, uint32_t _frames);
		void resetAutoImport();
		AutoImport m_autoImport = AutoImport::Off;
		AutoImport m_autoImportEnd = AutoImport::Done;	// what it becomes once the main screen is back
		bool m_autoImportSent = false;	// the hardware has the file
		uint32_t m_autoImportMessages = 0;
		std::optional<PreparedMidiSysexTransfer> m_autoImportFile;
		std::vector<uint8_t> m_autoImportRetired;
		ReceiveScreen m_receiveScreen{m_model};
		uint64_t m_deferredStateGeneration = 0;
		std::shared_ptr<RamBridge> m_ramBridge = std::make_shared<RamBridge>(m_model);
		BootPlay m_bootPlay{m_model};
		PadRepair m_padRepair{m_model};
	};
}
