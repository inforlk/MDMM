#pragma once

#include "mdpanel.h"
#include "mdrambridge.h"
#include "mdsysexfile.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <initializer_list>

namespace md
{
	// The Monomachine takes dumps only while one of its receive windows waits for them, and drops them without a word
	// otherwise. This presses the keys that lead there from any screen, tells when the machine really waits, reads how
	// many messages it took, and goes back to the main screen. The Machinedrum takes dumps on any screen and needs none
	// of it. Addresses are for OS 1.32B. Not thread safe, the caller holds the device lock.
	class ReceiveScreen
	{
	public:
		enum class State : uint8_t
		{
			Idle,
			Opening,
			Waiting,	// the machine takes dumps of the kind asked for
			Closing,
			Failed
		};

		explicit ReceiveScreen(const MachineModel _model) : m_layout(RamBridge::layoutFor(_model)), m_model(_model)
		{
		}

		bool supports(const uint64_t _firmware) const
		{
			return m_model == MachineModel::Monomachine && _firmware == m_layout.firmware;
		}

		// Another machine has taken the place of the one so far, or a new import starts.
		void restart()
		{
			m_state = State::Idle;
			m_keys.clear();
			m_wait = m_accepted = m_refused = 0;
			m_counting = false;
		}

		void open(const MidiSysexMessageKind _kind)
		{
			if(m_state == State::Waiting)
				count();
			m_digiPro = _kind == MidiSysexMessageKind::DigiPro;
			m_attempts = 0;
			m_state = State::Opening;
			leave();
		}

		void close()
		{
			if(m_state == State::Waiting)
				count();
			m_state = State::Closing;
			leave();
		}

		State state() const { return m_state; }
		uint32_t accepted() const { return m_accepted; }
		uint32_t refused() const { return m_refused; }

		// Once per block. _send(command, argument) delivers a packet.
		template<typename Send>
		void advance(RamBridgeMemory& _mem, const uint32_t _frames, Send&& _send)
		{
			if(m_state != State::Opening && m_state != State::Closing)
				return;
			m_wait -= std::min(m_wait, _frames);
			if(m_wait)
				return;
			if(!m_keys.empty())
			{
				const auto key = m_keys.front();
				m_keys.pop_front();
				_send(key.row, key.mask);
				m_wait = key.frames;
				return;
			}
			if(m_counting)
				readCount(_mem);
			else if(m_step == Step::Leave)
				leaveStep(_mem);
			else
				openStep(_mem);
		}

	private:
		enum class Step : uint8_t
		{
			Leave,
			Slots,		// the window with the eight global slots
			Pages,		// the pages of one of them
			Mode,
			Position,
			Check
		};

		struct Key
		{
			uint8_t row;
			uint8_t mask;
			uint32_t frames;	// until the next one
		};

		void count()
		{
			m_counting = true;
			m_steadyFrames = 0;
			m_lastCount = ~0u;
		}

		// The machine may still be busy with the last message.
		void readCount(RamBridgeMemory& _mem)
		{
			const auto accepted = read32(_mem, m_countDigiPro ? g_digiProCount : g_count);
			const auto refused = m_countDigiPro ? 0 : read32(_mem, g_errors);
			m_wait = g_lookFrames;
			m_steadyFrames = accepted + refused == m_lastCount ? m_steadyFrames + g_lookFrames : 0;
			m_lastCount = accepted + refused;
			if(m_steadyFrames < g_steadyFrames)
				return;
			m_accepted += accepted;
			m_refused += refused;
			m_counting = false;
		}

		void leave()
		{
			m_keys.clear();
			m_step = Step::Leave;
			m_tries = 0;
			m_busyFrames = 0;
		}

		void leaveStep(RamBridgeMemory& _mem)
		{
			// Leaving the DigiPRO window writes the waveforms to the flash memory, which takes a while.
			if(m_tries && read32(_mem, g_receiving) && m_busyFrames < g_storeFrames)
			{
				m_busyFrames += g_lookFrames;
				m_wait = g_lookFrames;
				return;
			}
			if(read32(_mem, m_layout.screen) != m_layout.mainScreen)
			{
				if(++m_tries > g_maxExits)
					m_state = State::Failed;
				else
					press({PanelControl::Exit});
				return;
			}
			if(m_state == State::Closing)
			{
				m_state = State::Idle;
				return;
			}
			const auto function = *panelPacket(m_model, PanelControl::Function);
			const auto kit = *panelPacket(m_model, PanelControl::Kit);
			const auto both = static_cast<uint8_t>(function.row == kit.row ? function.mask | kit.mask : kit.mask);
			const auto released = static_cast<uint8_t>(function.row == kit.row ? function.mask : 0);
			m_keys.push_back({function.row, function.mask, g_pressFrames});
			m_keys.push_back({kit.row, both, g_pressFrames});
			m_keys.push_back({kit.row, released, g_pressFrames});
			m_keys.push_back({function.row, 0, g_settleFrames});
			m_step = Step::Slots;
		}

		void openStep(RamBridgeMemory& _mem)
		{
			// What the arrows and ENTER do depends on the window, so each is checked before the next keys.
			const auto screen = read32(_mem, m_layout.screen);
			if(screen != (m_step == Step::Slots ? g_slotsScreen : g_pagesScreen))
				return retry();
			switch(m_step)
			{
			case Step::Slots:
				press({PanelControl::Enter});
				m_step = Step::Pages;
				break;
			case Step::Pages:
				// FILE, then SYSEX RECV or DIGIPRO MGR. The lists stop at their ends and remember their rows.
				press({PanelControl::Up, PanelControl::Up, PanelControl::Up, PanelControl::Down, PanelControl::Down,
					PanelControl::Right, PanelControl::Up, PanelControl::Up, PanelControl::Down});
				if(m_digiPro)
					press({PanelControl::Down});
				press({PanelControl::Enter});
				m_step = Step::Mode;
				m_tries = 0;
				break;
			case Step::Mode:
				// ORIG, or RECEIVE: the first of the list. Another one may erase waveforms, so ENTER waits for this.
				if(read32(_mem, m_digiPro ? g_digiProMode : g_mode))
					return up(g_maxModes);
				press({m_digiPro ? PanelControl::Right : PanelControl::Enter});
				m_step = m_digiPro ? Step::Position : Step::Check;
				m_tries = 0;
				break;
			case Step::Position:
				if(read32(_mem, g_digiProPosition))
					return up(g_maxPositions);
				press({PanelControl::Enter});
				m_step = Step::Check;
				break;
			default:
				if(!read32(_mem, g_receiving) || (read32(_mem, g_receivingDumps) != 0) == m_digiPro)
					return retry();
				m_countDigiPro = m_digiPro;
				m_state = State::Waiting;
				break;
			}
		}

		void up(const uint32_t _max)
		{
			if(++m_tries > _max)
				retry();
			else
				press({PanelControl::Up});
		}

		void retry()
		{
			if(++m_attempts > 1)
				m_state = State::Failed;
			else
				leave();
		}

		void press(const std::initializer_list<PanelControl> _controls)
		{
			for(const auto control : _controls)
			{
				const auto packet = *panelPacket(m_model, control);
				m_keys.push_back({packet.row, packet.mask, g_pressFrames});
				m_keys.push_back({packet.row, 0, g_settleFrames});
			}
		}

		static uint32_t read32(RamBridgeMemory& _mem, const uint32_t _addr)
		{
			uint32_t value = 0;
			for(uint32_t i = 0; i < 4; ++i)
				value = (value << 8) | _mem.read8(_addr + i);
			return value;
		}

		// Values of RamBridgeLayout::screen.
		static constexpr uint32_t g_slotsScreen = 0x2c2ee8;
		static constexpr uint32_t g_pagesScreen = 0x2c3a98;
		static constexpr uint32_t g_receiving = 0x268030;		// either window waits, or stores what it got
		static constexpr uint32_t g_receivingDumps = 0x26a3c0;	// SYSEX RECEIVE waits
		static constexpr uint32_t g_mode = 0x26a3b8;
		static constexpr uint32_t g_count = 0x26a3c4;
		static constexpr uint32_t g_errors = 0x26a3c8;
		static constexpr uint32_t g_digiProPosition = 0x26a494;
		static constexpr uint32_t g_digiProCount = 0x26a4b4;
		static constexpr uint32_t g_digiProMode = 0x26a4d0;

		static constexpr uint32_t g_pressFrames = 1024;
		static constexpr uint32_t g_settleFrames = 4096;
		static constexpr uint32_t g_lookFrames = 4410;			// 0.1 s
		static constexpr uint32_t g_steadyFrames = 22050;
		static constexpr uint32_t g_storeFrames = 44100 * 90;
		static constexpr uint32_t g_maxExits = 12;
		static constexpr uint32_t g_maxModes = 4;
		static constexpr uint32_t g_maxPositions = 130;

		const RamBridgeLayout& m_layout;
		const MachineModel m_model;
		State m_state = State::Idle;
		Step m_step = Step::Leave;
		std::deque<Key> m_keys;
		bool m_digiPro = false;
		bool m_countDigiPro = false;
		bool m_counting = false;
		uint32_t m_wait = 0;
		uint32_t m_tries = 0;
		uint32_t m_attempts = 0;
		uint32_t m_busyFrames = 0;
		uint32_t m_steadyFrames = 0;
		uint32_t m_lastCount = 0;
		uint32_t m_accepted = 0;
		uint32_t m_refused = 0;
	};
}
