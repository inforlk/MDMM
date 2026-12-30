#pragma once

#include "mdpanel.h"
#include "mdrambridge.h"

#include <algorithm>
#include <cstdint>

namespace md
{
	// A machine that starts takes no keys while its boot screens show: it reads them and forgets them, for several
	// seconds. Whoever presses Play right after loading the plug-in or a project gets nothing. This keeps such a press
	// back and gives it to the machine once its main screen is up. Every other key goes straight through, because the
	// firmware does look at some of them when it starts. Not thread safe, the caller holds the device lock.
	class BootPlay
	{
	public:
		explicit BootPlay(const MachineModel _model) : m_layout(RamBridge::layoutFor(_model)),
			m_play(panelPacket(_model, PanelControl::Play)), m_stop(panelPacket(_model, PanelControl::Stop))
		{
		}

		// The argument to send for this packet.
		uint8_t filter(const uint8_t _command, const uint8_t _argument)
		{
			if(!m_play || _command != m_play->row)
				return _argument;
			if(m_ready)
				return m_row = _argument;
			if(m_stop && _command == m_stop->row && (_argument & m_stop->mask))
				m_wanted = false;
			else if(_argument & m_play->mask)
				m_wanted = true;
			return m_row = _argument & static_cast<uint8_t>(~m_play->mask);
		}

		// Another machine has taken the place of the one so far.
		void restart()
		{
			m_ready = false;
			m_frames = m_screenFrames = m_releaseFrames = 0;
		}

		// Once per block. _send(command, argument) delivers a packet.
		template<typename Send>
		void advance(RamBridgeMemory& _mem, const uint64_t _firmware, const bool _booted, const uint32_t _frames,
			Send&& _send)
		{
			if(m_ready)
			{
				if(!m_releaseFrames)
					return;
				m_releaseFrames -= std::min(m_releaseFrames, _frames);
				if(!m_releaseFrames)
					_send(m_play->row, m_row);
				return;
			}
			m_frames += _frames;
			const bool screen = _booted && _firmware == m_layout.firmware && read32(_mem, m_layout.screen)
				== m_layout.mainScreen;
			// The value also shows for an instant while the firmware sets its screens up.
			m_screenFrames = screen ? m_screenFrames + _frames : 0;
			if(m_screenFrames < g_settleFrames && _firmware == m_layout.firmware && m_frames < g_giveUpFrames)
				return;
			m_ready = true;
			if(!m_wanted)
				return;
			m_wanted = false;
			m_releaseFrames = g_pressFrames;
			_send(m_play->row, static_cast<uint8_t>(m_row | m_play->mask));
		}

		bool ready() const { return m_ready; }

	private:
		static uint32_t read32(RamBridgeMemory& _mem, const uint32_t _addr)
		{
			uint32_t value = 0;
			for(uint32_t i = 0; i < 4; ++i)
				value = (value << 8) | _mem.read8(_addr + i);
			return value;
		}

		static constexpr uint32_t g_settleFrames = 4410;		// 0.1 s
		static constexpr uint32_t g_pressFrames = 4410;
		static constexpr uint32_t g_giveUpFrames = 44100 * 40;	// a menu the machine started into, or a fault

		const RamBridgeLayout& m_layout;
		const std::optional<PanelPacket> m_play;
		const std::optional<PanelPacket> m_stop;
		bool m_ready = false;
		bool m_wanted = false;
		uint8_t m_row = 0;				// what the machine was last told of Play's row
		uint32_t m_frames = 0;
		uint32_t m_screenFrames = 0;
		uint32_t m_releaseFrames = 0;
	};
}
