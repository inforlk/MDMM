#include "mdromloader.h"

#include "mdosfile.h"

#include "baseLib/filesystem.h"

namespace md
{
	Rom RomLoader::findROM()
	{
		return findROM(MachineModel::Machinedrum);
	}

	Rom RomLoader::findROM(const MachineModel _model)
	{
		for (const auto& file : findFiles(".bin", g_romSize, g_romSize))
		{
			auto rom = Rom(file);
			if(rom.isValid() && isRomForModel(rom.data(), _model))
				return rom;
		}
		// Without a complete image, the OS file does as well
		for (const auto& file : findFiles(".syx", osFile::g_minSize, osFile::g_maxSize))
		{
			std::vector<uint8_t> syx;
			if(!baseLib::filesystem::readFile(syx, file))
				continue;
			auto rom = Rom(osFile::toFlashImage(syx, _model), file);
			if(rom.isValid() && isRomForModel(rom.data(), _model))
				return rom;
		}
		return {};
	}

	uint64_t RomLoader::firmwareFingerprint(const uint64_t _imageFingerprint)
	{
		switch(_imageFingerprint)
		{
		case g_mdOs163FileFingerprint:	return g_mdOs163Fingerprint;
		case g_mmOs132bFileFingerprint:	return g_mmOs132bFingerprint;
		default:						return _imageFingerprint;
		}
	}

	bool RomLoader::isSupportedImage(const size_t _size,
		const uint64_t _fingerprint, const MachineModel _model)
	{
		if(_size != g_romSize)
			return false;
		return _model == MachineModel::Monomachine
			? firmwareFingerprint(_fingerprint) == g_mmOs132bFingerprint
			: firmwareFingerprint(_fingerprint) == g_mdOs163Fingerprint;
	}

	bool RomLoader::isRomForModel(const std::vector<uint8_t>& _data,
		const MachineModel _model)
	{
		if(_data.size() != g_romSize)
			return false;

		uint64_t fingerprint = 14695981039346656037ull;
		for(const auto byte : _data)
		{
			fingerprint ^= byte;
			fingerprint *= 1099511628211ull;
		}

		// Accept only a supported image for the requested product.
		return isSupportedImage(_data.size(), fingerprint, _model);
	}
}
