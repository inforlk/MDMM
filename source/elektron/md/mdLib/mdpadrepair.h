#pragma once

#include "mdrambridge.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace md
{
	// The Machinedrum's window for incoming samples takes the 16 trigger keys for itself. When a dump was requested
	// before, which the plug-in does as it starts, OS 1.63 does not give them back once the window closes: the keys, and
	// the host's notes that play through them, stay silent until the machine starts again. This remembers what the keys
	// do on the main screen and puts it back after a transfer. Not thread safe, the caller holds the device lock.
	class PadRepair
	{
	public:
		explicit PadRepair(const MachineModel _model) : m_layout(RamBridge::layoutFor(_model)),
			m_supported(_model == MachineModel::Machinedrum)
		{
		}

		// Another machine has taken the place of the one so far.
		void restart()
		{
			m_known = false;
			m_frames = m_screenFrames = m_watchFrames = 0;
		}

		// Once per block. _recording() tells if the machine is in grid recording, where the keys rightly do other things.
		template<typename Recording>
		void advance(RamBridgeMemory& _mem, const uint64_t _firmware, const bool _booted, const bool _transferring,
			const uint32_t _frames, Recording&& _recording)
		{
			if(!m_supported || !_booted || _firmware != m_layout.firmware)
				return;
			if(_transferring)
			{
				m_watchFrames = m_known ? g_watchFrames : 0;
				m_screenFrames = 0;
				return;
			}
			m_watchFrames -= std::min(m_watchFrames, _frames);
			m_frames += _frames;
			if(m_frames < g_lookFrames)
				return;
			const auto frames = std::exchange(m_frames, 0);
			const bool screen = read32(_mem, m_layout.screen) == m_layout.mainScreen;
			m_screenFrames = screen ? m_screenFrames + frames : 0;
			if(m_screenFrames < g_settleFrames)
				return;
			if(!m_watchFrames)
			{
				for(const auto table : g_tables)
					if(playsNotes(_mem, table))
					{
						for(uint32_t i = 0; i < m_keys.size(); ++i)
							m_keys[i] = _mem.read8(table + i);
						m_known = true;
						break;
					}
				return;
			}
			if((playsNotes(_mem, g_tables[0]) && playsNotes(_mem, g_tables[1])) || _recording())
				return;
			for(const auto table : g_tables)
				if(!playsNotes(_mem, table))
					for(uint32_t i = 0; i < m_keys.size(); ++i)
						_mem.write8(table + i, m_keys[i]);
			// The window comes back once the samples are stored, which takes longer the more there are.
			m_watchFrames = g_watchFrames;
		}

	private:
		// A key's entry is 16 bytes: a MIDI message, and who gets it.
		static bool playsNotes(RamBridgeMemory& _mem, const uint32_t _table)
		{
			return (_mem.read8(_table) & 0xf0) == 0x90;
		}

		static uint32_t read32(RamBridgeMemory& _mem, const uint32_t _addr)
		{
			uint32_t value = 0;
			for(uint32_t i = 0; i < 4; ++i)
				value = (value << 8) | _mem.read8(_addr + i);
			return value;
		}

		// The firmware keeps two, one for the screen in use and one for a window over it.
		static constexpr std::array<uint32_t, 2> g_tables{0x27fb68, 0x280248};
		static constexpr uint32_t g_lookFrames = 4410;		// 0.1 s
		static constexpr uint32_t g_watchFrames = 44100 * 30;
		static constexpr uint32_t g_settleFrames = 13230;	// 0.3 s

		const RamBridgeLayout& m_layout;
		const bool m_supported;
		std::array<uint8_t, 256> m_keys{};
		bool m_known = false;
		uint32_t m_frames = 0;
		uint32_t m_screenFrames = 0;
		uint32_t m_watchFrames = 0;		// after a transfer
	};
}
