#pragma once

#include "mdrom.h"

#include "synthLib/romLoader.h"

namespace md
{
	class RomLoader : synthLib::RomLoader
	{
	public:
		// A complete flash image (.bin) if there is one, else one made from the OS file (.syx)
		static Rom findROM();
		static Rom findROM(MachineModel _model);
		static bool isSupportedImage(size_t _size, uint64_t _fingerprint,
			MachineModel _model);
		// Identifies the OS version, no matter which kind of file the image comes from
		static uint64_t firmwareFingerprint(uint64_t _imageFingerprint);
		static bool isRomForModel(const std::vector<uint8_t>& _data, MachineModel _model);
	};
}
