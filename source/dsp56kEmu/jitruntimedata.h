#pragma once

#include <array>
#include <cstdint>

#include "registers.h"
#include "types.h"

namespace dsp56k
{
	constexpr TWord g_pcInvalid = 0xffffffff;

	struct JitRuntimeData
	{
		TWord m_pMemWriteAddress = g_pcInvalid;
		TWord m_pMemWriteValue = 0;

		// The CCR bits E, U and N of an accumulator without scaling, by its bits 55 to 46
		static constexpr uint32_t EunBits = 10;
		std::array<uint8_t, 1u << EunBits> m_eunFlags = createEunFlags();

	private:
		static std::array<uint8_t, 1u << EunBits> createEunFlags()
		{
			std::array<uint8_t, 1u << EunBits> flags{};

			for(uint32_t i = 0; i < flags.size(); ++i)
			{
				const auto extension = i >> 1;									// bits 55 to 47

				if(extension != 0 && extension != 0x1ff)
					flags[i] |= CCR_E;
				if(((i >> 1) & 1) == (i & 1))									// bits 47 and 46
					flags[i] |= CCR_U;
				if(i >> (EunBits - 1))
					flags[i] |= CCR_N;
			}
			return flags;
		}
	};
}
