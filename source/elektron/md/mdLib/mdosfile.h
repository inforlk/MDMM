#pragma once

#include <cstdint>
#include <vector>

#include "mdtypes.h"

namespace md
{
	// The operating system file (.syx) that the manufacturer offers for the hardware. It carries what the flash holds
	// from 0x4000 on, and the packed OS inside carries the boot loader for the 16 KiB in front of that. So the file
	// has all that the machine needs to start. What a complete flash image has beyond the OS is not in it.
	namespace osFile
	{
		constexpr size_t g_minSize = 256 * 1024;
		constexpr size_t g_maxSize = 4 * 1024 * 1024;

		// Flash image of g_romSize bytes, or empty if the file is not the supported OS of that machine
		std::vector<uint8_t> toFlashImage(const std::vector<uint8_t>& _syx, MachineModel _model);

		// NRV2B, 8 bit variant. Empty if the data is damaged or longer than _maxSize
		std::vector<uint8_t> unpack(const uint8_t* _data, size_t _size, size_t _maxSize);
	}
}
