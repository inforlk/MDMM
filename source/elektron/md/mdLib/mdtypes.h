#pragma once

#include <cstdint>

namespace md
{
	enum class MachineModel : uint32_t
	{
		Machinedrum,
		Monomachine
	};

	enum class RamRecordingMode : uint8_t
	{
		Original,
		CompleteTail
	};

	// DeviceCreateParams::customData is serialized by the remote-device bridge. Keep the
	// legacy zero value as Machinedrum, while tagged values make new callers explicit.
	static constexpr uint32_t g_deviceCustomDataMachinedrum = 0x4d440001; // "MD"
	static constexpr uint32_t g_deviceCustomDataMonomachine = 0x4d4d0001; // "MM"
	// Builds made during scheduler development serialized three now-retired feature
	// bits in the low byte. Ignore them when reading old bridge parameters; current
	// callers serialize only the model because there is one supported execution path.
	static constexpr uint32_t g_legacyDeviceFeatureMask = 0x0000000e;
	// The device has a stereo output per track after its six original ones
	static constexpr uint32_t g_deviceCustomDataTrackOutputs = 0x00000010;
	static constexpr uint32_t g_deviceCustomDataModelMask = ~(g_legacyDeviceFeatureMask | g_deviceCustomDataTrackOutputs);

	constexpr uint32_t deviceCustomData(const MachineModel _model, const bool _trackOutputs = false)
	{
		return (_model == MachineModel::Monomachine
			? g_deviceCustomDataMonomachine
			: g_deviceCustomDataMachinedrum) | (_trackOutputs ? g_deviceCustomDataTrackOutputs : 0);
	}

	constexpr MachineModel machineModelFromDeviceCustomData(const uint32_t _customData)
	{
		return (_customData & g_deviceCustomDataModelMask) == g_deviceCustomDataMonomachine
			? MachineModel::Monomachine
			: MachineModel::Machinedrum;
	}

	constexpr uint32_t trackCount(const MachineModel _model)
	{
		return _model == MachineModel::Monomachine ? 6 : 16;
	}

	// MD OS 1.63 and MM OS 1.32b are distributed as 8 MiB firmware images.
	static constexpr uint32_t g_romSize		= 0x800000;

	// Both emulated machines run their codec path at 44.1 kHz.
	static constexpr uint32_t g_samplerate	= 44100;
	inline constexpr uint64_t g_ucClockHz = 40'000'000;

	// FNV-1a compatibility identifiers for the canonical complete images below.
	// The SHA-1 identities are included so these values can be checked against an
	// independently catalogued digest rather than treated as unexplained constants.
	//   elektron_sps1-1uw_os1.63.bin: a872a2f3527063673d6ea6d3080c4c62ef0cadc1
	//   elektron_sfx6-60_os1.32b.bin: 11a37460a5f47fd1a4d911414288690e6e7da605
	static constexpr uint64_t g_mdOs163Fingerprint = 0x33b7c1a9e29f43fdull;
	static constexpr uint64_t g_mmOs132bFingerprint = 0xe1c1b461b6d0f21bull;
	// The same OS versions, but the image has been made from the OS file (see mdosfile.h)
	static constexpr uint64_t g_mdOs163FileFingerprint = 0x6c39773c2d95cf4eull;
	static constexpr uint64_t g_mmOs132bFileFingerprint = 0xfde40d79849b9f49ull;
}
