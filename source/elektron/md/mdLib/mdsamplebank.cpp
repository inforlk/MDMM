#include "mdsamplebank.h"

#include <algorithm>
#include <cmath>

namespace md
{
	namespace
	{
		// OS 1.63, main RAM. A slot is four big-endian 32-bit words: start, length, loop start and speed. ROM-01
		// to 32, 16 places for the RAM machines, ROM-33 to 48.
		constexpr uint32_t g_slotTable = 0x29ee60;
		constexpr uint32_t g_slotBytes = 16;
		constexpr uint32_t g_firstPart = 32;
		constexpr uint32_t g_ramPlaces = 16;
		constexpr double g_unitySpeed = 0x40000;	// 44.1 kHz
		// What each of the four RAM machines can record: a quarter of what the samples leave free.
		constexpr uint32_t g_recordWords = 0x29f260;
		constexpr uint32_t g_recorders = 4;
		constexpr uint32_t g_maxWords = 0x200000;	// more than the memory holds
		// The +Drive's sample bank in use: per slot a name and the sum of its bytes.
		constexpr uint32_t g_driveNames = 0x2b7036;

		// The flash. A sample begins a sector with a header: 0x18, slot, bits, then period and length with the low word
		// first. What does not fit goes on in the next sectors that begin with 0x1a and the slot, round the area's end.
		constexpr size_t g_sector = 0x10000;
		constexpr size_t g_samplesBegin = 0x2c0000;
		constexpr size_t g_samplesEnd = 0x7a0000;
		constexpr uint8_t g_firstSector = 0x18;
		constexpr uint8_t g_nextSector = 0x1a;
		constexpr size_t g_firstHeader = 24;
		constexpr size_t g_nextHeader = 4;

		constexpr size_t g_packetWords = 40;	// 120 bytes of data, three to a 16-bit word

		uint32_t read32(RamBridgeMemory& _mem, const uint32_t _addr)
		{
			uint32_t value = 0;
			for(uint32_t i = 0; i < 4; ++i)
				value = (value << 8) | _mem.read8(_addr + i);
			return value;
		}

		std::string readName(RamBridgeMemory& _mem, const uint32_t _addr)
		{
			std::string name;
			uint8_t sum = 0;
			for(uint32_t i = 0; i < SampleBank::NameLength; ++i)
			{
				const auto c = _mem.read8(_addr + i);
				sum = static_cast<uint8_t>(sum + c);
				if(c >= 0x20 && c < 0x7f)
					name += static_cast<char>(c);
			}
			if(sum != _mem.read8(_addr + SampleBank::NameLength))
				return {};
			while(!name.empty() && name.back() == ' ')
				name.pop_back();
			return name;
		}
	}

	bool readSampleBank(RamBridgeMemory& _mem, const bool _plusDrive, SampleBank& _bank)
	{
		SampleBank bank;
		bank.freeWords = read32(_mem, g_recordWords) * g_recorders;
		for(uint32_t i = 0; i < SampleBank::Slots; ++i)
		{
			auto& slot = bank.slots[i];
			const auto addr = g_slotTable + (i < g_firstPart ? i : i + g_ramPlaces) * g_slotBytes;
			slot.words = read32(_mem, addr + 4);
			if(!slot.words)
				continue;
			if(slot.words > g_maxWords)
				return false;
			slot.rate = SampleBank::MaxRate * read32(_mem, addr + 12) / g_unitySpeed;
			if(_plusDrive)
				slot.name = readName(_mem, g_driveNames + i * static_cast<uint32_t>(SampleBank::NameLength + 1));
		}
		if(bank.freeWords > g_maxWords || (!bank.freeWords && !bank.usedWords()))
			return false;
		_bank = std::move(bank);
		return true;
	}

	std::vector<int16_t> readSampleAudio(const std::vector<uint8_t>& _flash, const int _slot, const uint32_t _words)
	{
		if(_flash.size() < g_samplesEnd || _slot < 0 || _slot >= SampleBank::Slots || !_words || _words > g_maxWords)
			return {};
		const auto word = [&](const size_t _at) { return static_cast<uint32_t>(_flash[_at] << 8 | _flash[_at + 1]); };
		constexpr auto sectors = (g_samplesEnd - g_samplesBegin) / g_sector;
		for(size_t first = 0; first < sectors; ++first)
		{
			const auto begin = g_samplesBegin + first * g_sector;
			if(_flash[begin] != g_firstSector || _flash[begin + 1] != _slot)
				continue;
			// A looped sample plays to the end of its loop only.
			const auto stored = word(begin + 8) | word(begin + 10) << 16;
			if(stored < _words)
				continue;
			std::vector<int16_t> samples;
			samples.reserve(_words);
			for(size_t i = 0; i < sectors && samples.size() < _words; ++i)
			{
				const auto sector = g_samplesBegin + (first + i) % sectors * g_sector;
				if(i && (_flash[sector] != g_nextSector || _flash[sector + 1] != _slot))
					continue;
				for(auto at = sector + (i ? g_nextHeader : g_firstHeader); at < sector + g_sector && samples.size() < _words; at += 2)
					samples.push_back(static_cast<int16_t>(word(at)));
			}
			if(samples.size() == _words)
				return samples;
		}
		return {};
	}

	std::string sampleName(const std::string& _text)
	{
		std::string name;
		for(const auto c : _text)
		{
			if(name.size() >= SampleBank::NameLength)
				break;
			if(c >= 'a' && c <= 'z')
				name += static_cast<char>(c - 'a' + 'A');
			else if((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '#')
				name += c;
		}
		return name;
	}

	std::vector<uint8_t> encodeSampleDump(const int _slot, const std::string& _name,
		const std::vector<int16_t>& _samples, const double _rate)
	{
		constexpr uint32_t maxValue = 0x1fffff;	// three 7-bit bytes
		const auto period = _rate > 0 ? std::round(1e9 / _rate) : 0.0;
		if(_slot < 0 || _slot >= SampleBank::Slots || _samples.empty() || _samples.size() > maxValue || period < 1.0
			|| period > maxValue)
			return {};

		const auto slot = static_cast<uint8_t>(_slot);
		const auto words = static_cast<uint32_t>(_samples.size());
		std::vector<uint8_t> bytes{0xf0, 0x7e, 0, 1, slot, 0, 16};
		const auto value = [&](uint32_t _v)
		{
			for(int i = 0; i < 3; ++i, _v >>= 7)
				bytes.push_back(_v & 0x7f);
		};
		value(static_cast<uint32_t>(period));
		value(words);
		value(0);
		value(words - 1);
		bytes.insert(bytes.end(), {0x7f, 0xf7});	// no loop

		bytes.insert(bytes.end(), {0xf0, 0x00, 0x20, 0x3c, 0x02, 0x00, 0x73, slot});
		auto name = sampleName(_name);
		name.resize(SampleBank::NameLength, ' ');
		bytes.insert(bytes.end(), name.begin(), name.end());
		bytes.push_back(0xf7);

		for(size_t first = 0, packet = 0; first < words; first += g_packetWords, ++packet)
		{
			const auto start = bytes.size();
			bytes.insert(bytes.end(), {0xf0, 0x7e, 0, 2, static_cast<uint8_t>(packet & 0x7f)});
			for(size_t i = first; i < first + g_packetWords; ++i)
			{
				// Unsigned, at the top of 21 bits.
				const auto v = i < words ? static_cast<uint32_t>(static_cast<uint16_t>(_samples[i]) ^ 0x8000u) << 5 : 0u;
				bytes.push_back((v >> 14) & 0x7f);
				bytes.push_back((v >> 7) & 0x7f);
				bytes.push_back(v & 0x7f);
			}
			uint8_t checksum = 0;
			for(auto i = start + 1; i < bytes.size(); ++i)
				checksum ^= bytes[i];
			bytes.insert(bytes.end(), {checksum, 0xf7});
		}
		return bytes;
	}
}
