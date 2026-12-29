#include "mdLib/mdosfile.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

// Makes OS files from random data (no firmware needed) and turns them into flash images

namespace
{
	using Bytes = std::vector<uint8_t>;
	using md::MachineModel;

	int g_failed = 0;

	void check(const bool _ok, const char* _what)
	{
		if(_ok)
			return;
		std::printf("FAILED: %s\n", _what);
		++g_failed;
	}

	class Packer
	{
	public:
		void literal(const uint8_t _byte)
		{
			bit(1);
			m_out.push_back(_byte);
		}
		void match(const uint32_t _offset, uint32_t _length)
		{
			bit(0);
			if(_offset == m_offset)
			{
				number(2);
			}
			else
			{
				number(((_offset - 1) >> 8) + 3);
				m_out.push_back(static_cast<uint8_t>(_offset - 1));
				m_offset = _offset;
			}
			_length -= _offset > 0xd00 ? 2 : 1;
			if(_length < 4)
			{
				bit(_length >> 1);
				bit(_length & 1);
			}
			else
			{
				bit(0);
				bit(0);
				number(_length - 2);
			}
		}
		Bytes finish()
		{
			bit(0);
			number(0x1000002);
			m_out.push_back(0xff);
			return m_out;
		}

	private:
		void bit(const uint32_t _bit)
		{
			if(m_bit == 8)
			{
				m_bit = 0;
				m_at = m_out.size();
				m_out.push_back(0);
			}
			m_out[m_at] = static_cast<uint8_t>(m_out[m_at] | _bit << (7 - m_bit++));
		}
		void number(const uint32_t _value)
		{
			auto top = 31;
			while(!(_value >> top))
				--top;
			for(auto i = top - 1; i >= 0; --i)
			{
				bit((_value >> i) & 1);
				bit(i == 0);
			}
		}

		Bytes m_out;
		size_t m_at = 0;
		uint32_t m_bit = 8;
		uint32_t m_offset = 1;
	};

	// Data and how it can be packed
	void makeData(Bytes& _data, Bytes& _packed, const size_t _size, std::mt19937& _random)
	{
		Packer packer;
		while(_data.size() < _size)
		{
			if(_data.size() > 16 && _random() % 3 == 0)
			{
				static constexpr uint32_t limits[] = {4, 0xd00, 0xd02, 0x8000};
				const auto limit = std::min<uint32_t>(limits[_random() % 4], static_cast<uint32_t>(_data.size()));
				const auto offset = 1 + _random() % limit;
				const auto length = 3 + _random() % (_random() % 8 ? 12 : 600);
				packer.match(offset, length);
				for(uint32_t i = 0; i < length; ++i)
					_data.push_back(_data[_data.size() - offset]);
			}
			else
			{
				_data.push_back(static_cast<uint8_t>(_random()));
				packer.literal(_data.back());
			}
		}
		_packed = packer.finish();
	}

	void append(Bytes& _file, const MachineModel _model, const uint8_t _type, const Bytes& _payload)
	{
		const Bytes header = {0xf0, 0x00, 0x20, 0x3c, static_cast<uint8_t>(_model == MachineModel::Monomachine ? 3 : 2),
			0x00, _type};
		_file.insert(_file.end(), header.begin(), header.end());
		_file.insert(_file.end(), _payload.begin(), _payload.end());
		_file.push_back(0xf7);
	}

	Bytes makeFile(const Bytes& _flash, const MachineModel _model)
	{
		Bytes file;
		for(size_t begin = 0; begin < _flash.size(); begin += 64)
		{
			const auto address = static_cast<uint32_t>(0x4000 + begin);
			uint32_t sum = address + (address >> 8) + (address >> 16);
			Bytes payload(8);
			for(size_t i = 0; i < 6; ++i)
				payload[2 + i] = (address >> (20 - i * 4)) & 0xf;
			for(size_t i = begin; i < std::min(begin + 64, _flash.size()); i += 2)
			{
				const auto low = i + 1 < _flash.size() ? _flash[i + 1] : 0;
				const auto word = static_cast<uint32_t>(_flash[i]) << 8 | low;
				sum += _flash[i] + low;
				payload.push_back(static_cast<uint8_t>(word >> 14));
				payload.push_back((word >> 7) & 0x7f);
				payload.push_back(word & 0x7f);
			}
			payload[0] = (sum >> 4) & 0xf;
			payload[1] = sum & 0xf;
			append(file, _model, 0x7e, payload);
		}
		append(file, _model, 0x7e, {});
		append(file, _model, 0x7f, {0, 0, 0, 0, 0, 0});
		return file;
	}

	void testUnpack()
	{
		for(uint32_t seed = 1; seed <= 300; ++seed)
		{
			std::mt19937 random(seed);
			Bytes data, packed;
			makeData(data, packed, 1 + random() % 20000, random);
			check(md::osFile::unpack(packed.data(), packed.size(), 0x100000) == data, "unpacked data differs");
			check(md::osFile::unpack(packed.data(), packed.size() - 1 - random() % packed.size(), 0x100000).empty(),
				"cut data was accepted");
			check(md::osFile::unpack(packed.data(), packed.size(), data.size() - 1).empty(), "size limit was ignored");
			// Whatever comes out, it must not read or write anything else
			for(uint32_t i = 0; i < 8; ++i)
				packed[random() % packed.size()] = static_cast<uint8_t>(random());
			md::osFile::unpack(packed.data(), packed.size(), 0x100000);
		}
	}

	void testFlashImage(const MachineModel _model, const MachineModel _other, const size_t _loader, const size_t _loaderSize)
	{
		std::mt19937 random(7);
		Bytes os, packed;
		makeData(os, packed, 0x60000, random);
		Bytes flash(8);
		uint32_t sum = 0;
		for(const auto byte : packed)
			sum += byte;
		for(uint32_t i = 0; i < 4; ++i)
		{
			flash[i] = static_cast<uint8_t>(packed.size() >> (24 - i * 8));
			flash[4 + i] = static_cast<uint8_t>(sum >> (24 - i * 8));
		}
		flash.insert(flash.end(), packed.begin(), packed.end());
		for(uint32_t i = 0; i < 1000; ++i)
			flash.push_back(static_cast<uint8_t>(random()));
		if(flash.size() & 1)
			flash.push_back(0);

		const auto file = makeFile(flash, _model);
		const auto image = md::osFile::toFlashImage(file, _model);
		check(image.size() == md::g_romSize, "size of the flash image");
		if(image.size() == md::g_romSize)
		{
			check(std::equal(flash.begin(), flash.end(), image.begin() + 0x4000), "contents of the file");
			check(std::equal(image.begin(), image.begin() + static_cast<std::ptrdiff_t>(_loaderSize),
				os.begin() + static_cast<std::ptrdiff_t>(_loader)), "boot loader");
		}
		check(md::osFile::toFlashImage(file, _other).empty(), "file of the other machine was accepted");
		check(md::osFile::toFlashImage({}, _model).empty(), "empty file was accepted");
		check(md::osFile::toFlashImage(Bytes(file.begin(), file.end() - 1), _model).empty(), "cut file was accepted");
		for(uint32_t i = 0; i < 50; ++i)
		{
			auto damaged = file;
			// inside a message's data
			const auto message = random() % (flash.size() / 64) * 112;
			damaged[message + 16 + random() % 90] ^= 1;
			check(md::osFile::toFlashImage(damaged, _model).empty(), "damaged file was accepted");
		}
	}
}

int main()
{
	testUnpack();
	testFlashImage(MachineModel::Machinedrum, MachineModel::Monomachine, 0x481d0, 0x39c0);
	testFlashImage(MachineModel::Monomachine, MachineModel::Machinedrum, 0x5374c, 0x3d40);
	std::printf(g_failed ? "%d checks failed\n" : "OS file: PASS\n", g_failed);
	return g_failed ? 1 : 0;
}
