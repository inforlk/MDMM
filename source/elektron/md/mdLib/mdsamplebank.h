#pragma once

#include "mdrambridge.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace md
{
	// The sample memory of a Machinedrum UW on OS 1.63: 48 slots, one per ROM machine. The firmware keeps a table of
	// them in main RAM while it runs. Names are kept by the machine only on a +Drive, otherwise it forgets them.
	struct SampleSlot
	{
		uint32_t words = 0;		// 16-bit samples, 0 for an empty slot
		double rate = 0;		// Hz
		std::string name;		// empty if the machine has none
	};

	struct SampleBank
	{
		static constexpr int Slots = 48;
		static constexpr size_t NameLength = 4;
		static constexpr double MaxRate = 44100.0;

		std::array<SampleSlot, Slots> slots;
		uint32_t freeWords = 0;

		uint32_t usedWords() const
		{
			uint32_t used = 0;
			for(const auto& slot : slots)
				used += slot.words;
			return used;
		}
	};

	// Emulation thread, or with the device lock held, and only on the firmware the RAM bridge is mapped on. False while
	// the machine has not loaded its samples yet. _plusDrive: one is connected, so the names are kept.
	bool readSampleBank(RamBridgeMemory& _mem, bool _plusDrive, SampleBank& _bank);

	// The audio of a slot that readSampleBank() found _words in, as the machine keeps it in its flash. Empty if the
	// flash does not hold it, as for the samples of a +Drive.
	std::vector<int16_t> readSampleAudio(const std::vector<uint8_t>& _flash, int _slot, uint32_t _words);

	// A name as the machine takes it: capitals, digits and a few signs, NameLength characters at most.
	std::string sampleName(const std::string& _text);

	// A sample as the MIDI Sample Dump Standard messages that write it to a slot, its name included. Empty if the slot,
	// the rate or the length is out of range.
	std::vector<uint8_t> encodeSampleDump(int _slot, const std::string& _name, const std::vector<int16_t>& _samples,
		double _rate);
}
