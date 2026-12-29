#include "mdosfile.h"

#include "mdmemorymap.h"

#include <algorithm>

namespace md::osFile
{
	namespace
	{
		constexpr uint32_t g_osAddress = 0x4000;
		constexpr size_t g_packedHeaderSize = 8;		// packed size, sum of the packed bytes
		constexpr size_t g_maxUnpackedSize = 0x100000;	// it goes to main RAM

		constexpr uint32_t g_waveSlotSize = 0x2000;
		constexpr uint8_t g_freeSlot = 0x7a;

		// Where the unpacked OS keeps the boot loader, which it writes to flash if another version is there
		struct BootLoader
		{
			uint32_t offset;
			uint32_t size;
			uint16_t version;		// in the last word of the 16 KiB, 0xffff: none
		};

		BootLoader bootLoader(const MachineModel _model)
		{
			return _model == MachineModel::Monomachine
				? BootLoader{0x5374c, 0x3d40, 0xffff}
				: BootLoader{0x481d0, 0x39c0, 0x224b};
		}

		uint32_t readU32(const uint8_t* _data)
		{
			return static_cast<uint32_t>(_data[0]) << 24 | static_cast<uint32_t>(_data[1]) << 16
				| static_cast<uint32_t>(_data[2]) << 8 | _data[3];
		}

		// One message: header, sum of the data (2 nibbles), address (6 nibbles), 16 bit words in 3 x 7 bits each
		bool addMessage(std::vector<uint8_t>& _flash, size_t& _end, const uint8_t* _data, const size_t _size)
		{
			constexpr size_t dataBegin = 8;
			if(_size <= dataBegin || (_size - dataBegin) % 3)
				return false;
			for(size_t i = 0; i < dataBegin; ++i)
			{
				if(_data[i] > 0xf)
					return false;
			}
			uint32_t address = 0;
			for(size_t i = 2; i < dataBegin; ++i)
				address = address << 4 | _data[i];
			const auto count = (_size - dataBegin) / 3 * 2;
			// They come in order and leave no gaps
			if(address != _end || address + count > _flash.size())
				return false;

			uint32_t sum = (address >> 16) + (address >> 8) + address;
			for(size_t i = 0; i < count; i += 2)
			{
				const auto* const word = _data + dataBegin + i / 2 * 3;
				if(word[0] > 3)
					return false;
				const auto value = static_cast<uint32_t>(word[0]) << 14 | static_cast<uint32_t>(word[1]) << 7 | word[2];
				_flash[address + i] = static_cast<uint8_t>(value >> 8);
				_flash[address + i + 1] = static_cast<uint8_t>(value);
				sum += (value >> 8) + (value & 0xff);
			}
			_end = address + count;
			return (sum & 0xff) == (static_cast<uint32_t>(_data[0]) << 4 | _data[1]);
		}
	}

	std::vector<uint8_t> unpack(const uint8_t* const _data, const size_t _size, const size_t _maxSize)
	{
		std::vector<uint8_t> out;
		size_t in = 0;
		uint32_t bits = 0;
		uint32_t bitCount = 0;
		bool damaged = false;

		const auto byte = [&]() -> uint32_t
		{
			if(in < _size)
				return _data[in++];
			damaged = true;
			return 0;
		};
		const auto bit = [&]() -> uint32_t
		{
			if(!bitCount)
			{
				bits = byte();
				bitCount = 8;
			}
			return (bits >> --bitCount) & 1;
		};
		// Two bits per digit, the second one ends the number. Returns too large a value for damaged data
		const auto number = [&]
		{
			uint32_t value = 1;
			do
				value = value * 2 + bit();
			while(!bit() && value < 0x2000000 && !damaged);
			return value;
		};

		uint32_t offset = 1;
		while(!damaged)
		{
			while(bit())
			{
				if(damaged || out.size() >= _maxSize)
					return {};
				out.push_back(static_cast<uint8_t>(byte()));
			}
			if(const auto high = number(); high != 2)
			{
				const auto value = (high - 3) * 256 + byte();
				if(value == 0xffffffff)
					return damaged || in != _size ? std::vector<uint8_t>{} : out;
				offset = value + 1;
			}
			uint32_t length = bit();
			length = length * 2 + bit();
			if(!length)
				length = number() + 2;
			length += offset > 0xd00 ? 2 : 1;
			if(offset > out.size() || length > _maxSize - out.size())
				return {};
			// It may overlap with what it adds
			for(uint32_t i = 0; i < length; ++i)
				out.push_back(out[out.size() - offset]);
		}
		return {};
	}

	std::vector<uint8_t> toFlashImage(const std::vector<uint8_t>& _syx, const MachineModel _model)
	{
		constexpr uint8_t data = 0x7e;
		constexpr uint8_t end = 0x7f;
		const std::vector<uint8_t> header = {0xf0, 0x00, 0x20, 0x3c,
			static_cast<uint8_t>(_model == MachineModel::Monomachine ? 0x03 : 0x02), 0x00};

		std::vector<uint8_t> flash(g_romSize, 0xff);
		size_t flashEnd = g_osAddress;
		bool complete = false;

		for(auto it = _syx.begin(); it != _syx.end() && !complete;)
		{
			const auto messageEnd = std::find(it, _syx.end(), uint8_t{0xf7});
			if(messageEnd == _syx.end() || static_cast<size_t>(messageEnd - it) <= header.size()
				|| !std::equal(header.begin(), header.end(), it))
				return {};
			const auto type = *(it + static_cast<std::ptrdiff_t>(header.size()));
			const auto* const payload = &*it + header.size() + 1;
			const auto size = static_cast<size_t>(messageEnd - it) - header.size() - 1;
			if(type == end)
				complete = true;
			else if(type != data || (size && !addMessage(flash, flashEnd, payload, size)))
				return {};
			it = messageEnd + 1;
		}
		if(!complete || flashEnd < g_osAddress + g_packedHeaderSize)
			return {};

		const auto packedSize = readU32(&flash[g_osAddress]);
		if(packedSize > flashEnd - g_osAddress - g_packedHeaderSize)
			return {};
		const auto os = unpack(&flash[g_osAddress + g_packedHeaderSize], packedSize, g_maxUnpackedSize);
		const auto loader = bootLoader(_model);
		if(os.size() < loader.offset + loader.size)
			return {};
		std::copy_n(os.begin() + loader.offset, loader.size, flash.begin());
		flash[g_osAddress - 2] = static_cast<uint8_t>(loader.version >> 8);
		flash[g_osAddress - 1] = static_cast<uint8_t>(loader.version);
		if(_model == MachineModel::Monomachine)
		{
			// Unlike the Machinedrum, it does not mark the user's waveform slots as free by itself
			for(auto slot = memorymap::g_mmUserFlash.begin; slot < memorymap::g_mmUserFlash.end; slot += g_waveSlotSize)
				flash[memorymap::g_flashFull.offset(slot)] = g_freeSlot;
		}
		return flash;
	}
}
