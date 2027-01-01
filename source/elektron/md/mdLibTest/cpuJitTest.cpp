#include "mdLib/mdmc.h"
#include "mdLib/mdrom.h"
#include "mc68k/cpuState.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <vector>

// Runs random programs on two CPUs, one with generated code and one without, and compares registers, flags, memory and
// cycles after each run.

namespace md
{
	struct CpuJitTestAccess
	{
		static CpuJit* jit(Microcontroller& _c) { return _c.m_cpuJit.get(); }
		static void interpretOnly(Microcontroller& _c)
		{
			_c.m_cpuJit.reset();
			_c.m_run.jit = nullptr;
		}
		struct Result
		{
			uint64_t elapsed = 0;
			uint64_t instructions = 0;
			uint32_t last = 0;
			uint64_t clock = 0;
			bool leftRamOnly = false;

			bool operator == (const Result& _r) const
			{
				return elapsed == _r.elapsed && instructions == _r.instructions && last == _r.last && clock == _r.clock
					&& leftRamOnly == _r.leftRamOnly;
			}
		};
		static Result run(Microcontroller& _c, const uint64_t _limit)
		{
			Result r;
			_c.beginRun();
			r.last = _c.execRun(_limit, r.clock, r.elapsed, r.instructions);
			r.leftRamOnly = _c.runOnlyLeftRam();
			_c.endRun(r.last);
			_c.settleSim();
			return r;
		}
	};
}

namespace
{
	using Access = md::CpuJitTestAccess;

	constexpr uint32_t g_code = 0x210000;
	constexpr uint32_t g_data = 0x210200;
	constexpr uint32_t g_dataSize = 0x800;
	constexpr uint32_t g_vectors = 0x200000;
	constexpr uint32_t g_handler = 0x200800;
	constexpr uint32_t g_sram = 0x1000000;
	constexpr uint32_t g_ramEnd = 0x300000;
	constexpr uint16_t g_idle = 0x60fe;

	class Program
	{
	public:
		explicit Program(std::mt19937& _random) : m_random(_random) {}

		uint32_t pick(const uint32_t _count) { return m_random() % _count; }

		// An instruction with fields as the firmware has them, though most of all combinations are possible
		void add()
		{
			const auto kind = pick(40);
			const auto dn = pick(8);
			switch(kind)
			{
			case 0:
			case 1:
			case 2:
			case 3:
			case 4:
			case 5:
			case 6:
				{
					static constexpr uint32_t sizes[] = {1, 3, 2, 2, 2};
					const auto size = sizes[pick(5)];
					const auto source = ea(true, size == 1, true);
					auto destination = ea(false, true, true);
					if(size != 1 && !pick(6))
						destination = {1, pick(7), {}};
					op(size << 12 | destination.reg << 9 | destination.mode << 6 | source.mode << 3 | source.reg,
						size == 2 ? 4 : size == 3 ? 2 : 1, &source, &destination);
				}
				break;
			case 7:
			case 8:
			case 9:
			case 10:
			case 11:
				{
					static constexpr uint32_t families[] = {0x8, 0x9, 0xb, 0xc, 0xd};
					const auto family = families[pick(5)];
					const auto e = ea(true, false, true);
					op(family << 12 | dn << 9 | 0x80 | e.mode << 3 | e.reg, 4, &e);
				}
				break;
			case 12:
			case 13:
				{
					static constexpr uint32_t families[] = {0x8, 0x9, 0xb, 0xc, 0xd};
					const auto family = families[pick(5)];
					const auto e = ea(false, true, family == 0xb || family == 0x9 || family == 0xd);
					op(family << 12 | dn << 9 | 0x180 | e.mode << 3 | e.reg, 4, &e);
				}
				break;
			case 14:
			case 15:
				{
					static constexpr uint32_t families[] = {0x9, 0xb, 0xd};
					const auto e = ea(true, false, true);
					op(families[pick(3)] << 12 | pick(7) << 9 | 0x1c0 | e.mode << 3 | e.reg, 4, &e);
				}
				break;
			case 16:
			case 17:
				{
					const auto e = ea(false, false, true);
					op(0x5080 | dn << 9 | pick(2) << 8 | e.mode << 3 | e.reg, 4, &e);
				}
				break;
			case 18:
				{
					static constexpr uint32_t codes[] = {0x0080, 0x0280, 0x0480, 0x0680, 0x0a80, 0x0c80};
					m_words.push_back(static_cast<uint16_t>(codes[pick(6)] | dn));
					data(4);
				}
				break;
			case 19:
				m_words.push_back(static_cast<uint16_t>(0x7000 | dn << 9 | pick(256)));
				break;
			case 20:
			case 21:
			case 22:
				m_words.push_back(static_cast<uint16_t>(0xe080 | dn << 9 | pick(2) << 8 | pick(4) << 3 | pick(2) << 5
					| pick(8)));
				break;
			case 23:
			case 24:
				{
					static constexpr uint16_t codes[] = {0x4080, 0x4480, 0x4680, 0x4840, 0x4880, 0x48c0, 0x49c0};
					m_words.push_back(static_cast<uint16_t>(codes[pick(7)] | dn));
				}
				break;
			case 25:
			case 26:
				{
					const auto size = pick(3);
					const auto e = ea(false, true, true);
					op((pick(2) ? 0x4200 : 0x4a00) | size << 6 | e.mode << 3 | e.reg, 1u << size, &e);
				}
				break;
			case 27:
				{
					const auto e = ea(false, true, true);
					m_words.push_back(static_cast<uint16_t>(0x0100 | dn << 9 | pick(4) << 6 | e.mode << 3 | e.reg));
					append(e, 1);
				}
				break;
			case 28:
				{
					const auto e = ea(false, true, true);
					m_words.push_back(static_cast<uint16_t>(0x0800 | pick(4) << 6 | e.mode << 3 | e.reg));
					m_words.push_back(static_cast<uint16_t>(pick(64)));
					append(e, 1);
				}
				break;
			case 29:
				m_words.push_back(static_cast<uint16_t>(0x50c0 | pick(16) << 8 | dn));
				break;
			case 30:
				{
					const auto e = control();
					static constexpr uint32_t codes[] = {0x41c0, 0x41c0, 0x4840};
					const auto which = pick(3);
					op(codes[which] | (which < 2 ? pick(7) << 9 : 0) | e.mode << 3 | e.reg, 4, &e);
				}
				break;
			case 31:
				{
					// few registers of the ones that point somewhere, for the program is to go on
					const bool load = pick(2) != 0;
					const auto registers = load ? m_random() & 0xff : m_random() & 0xffff;
					Operand e = {pick(2) ? 2u : 5u, pick(8), {}};
					m_words.push_back(static_cast<uint16_t>((load ? 0x4cc0 : 0x48c0) | e.mode << 3 | e.reg));
					m_words.push_back(static_cast<uint16_t>(registers));
					append(e, 4);
				}
				break;
			case 32:
				{
					const auto e = ea(true, true, true);
					op(0xc0c0 | dn << 9 | pick(2) << 8 | e.mode << 3 | e.reg, 2, &e);
				}
				break;
			case 33:
				{
					const auto e = ea(false, true, true);
					m_words.push_back(static_cast<uint16_t>(0x4c00 | e.mode << 3 | e.reg));
					m_words.push_back(static_cast<uint16_t>(pick(8) << 12 | pick(2) << 11 | (pick(20) ? 0 : 0x400)));
					append(e, 4);
				}
				break;
			case 34:
				m_words.push_back(static_cast<uint16_t>((pick(2) ? 0x4e50 : 0x4e58) | pick(7)));
				if(!(m_words.back() & 8))
					m_words.push_back(static_cast<uint16_t>(-static_cast<int>(pick(8) * 4)));
				break;
			case 35:
				m_words.push_back(pick(8) ? 0x4e71 : static_cast<uint16_t>(m_random()));
				break;
			default:
				branch();
				break;
			}
			m_starts.push_back(m_words.size());
		}

		std::vector<uint16_t> finish()
		{
			m_words.push_back(g_idle);
			for(const auto& b : m_branches)
			{
				// to an instruction, or to the program's end
				const auto target = m_starts[pick(static_cast<uint32_t>(m_starts.size()))];
				const auto offset = static_cast<int>(target * 2) - static_cast<int>(b.at * 2 + 2);
				if(b.absolute)
				{
					m_words[b.at + 1] = static_cast<uint16_t>(g_code >> 16);
					m_words[b.at + 2] = static_cast<uint16_t>(g_code + target * 2);
				}
				else if(b.word)
				{
					m_words[b.at + 1] = static_cast<uint16_t>(offset);
				}
				else if(offset && offset >= -126 && offset <= 126)
				{
					m_words[b.at] = static_cast<uint16_t>(m_words[b.at] | (offset & 0xff));
				}
				else
				{
					m_words[b.at] = 0x4e71;
				}
			}
			return m_words;
		}

	private:
		struct Operand
		{
			uint32_t mode;
			uint32_t reg;
			std::vector<uint16_t> words;
		};
		struct Branch
		{
			size_t at;
			bool word;
			bool absolute;
		};

		void branch()
		{
			const auto at = m_words.size();
			switch(pick(8))
			{
			case 0:
				m_words.push_back(0x4eb9);	// JSR
				m_words.push_back(0);
				m_words.push_back(0);
				m_branches.push_back({at, false, true});
				break;
			case 1:
				m_words.push_back(0x4e75);	// RTS
				break;
			case 2:
				m_words.push_back(static_cast<uint16_t>((pick(2) ? 0x4e90 : 0x4ed0) | pick(8)));	// JSR, JMP (An)
				break;
			case 3:
			case 4:
				m_words.push_back(static_cast<uint16_t>(0x6000 | pick(16) << 8));
				m_words.push_back(0);
				m_branches.push_back({at, true, false});
				break;
			default:
				m_words.push_back(static_cast<uint16_t>(0x6000 | (2 + pick(14)) << 8));
				m_branches.push_back({at, false, false});
				break;
			}
		}
		Operand ea(const bool _source, const bool _noAddressReg, const bool _dataReg)
		{
			for(;;)
			{
				Operand e = {pick(8), pick(8), {}};
				if(!pick(3))
					e.mode = 0;
				if(e.mode == 0 && !_dataReg)
					continue;
				if(e.mode == 1 && _noAddressReg)
					continue;
				if(e.mode == 7)
				{
					e.reg = pick(_source ? 5 : 2);
					// a word address is not in RAM
					if(e.reg == 0)
						e.reg = 1;
				}
				return e;
			}
		}
		Operand control()
		{
			static constexpr uint32_t modes[] = {2, 5, 6, 7};
			Operand e = {modes[pick(4)], pick(8), {}};
			if(e.mode == 7)
				e.reg = 1 + pick(3);
			return e;
		}
		void data(const uint32_t _size)
		{
			if(_size == 4)
				m_words.push_back(pick(2) ? 0 : static_cast<uint16_t>(m_random()));
			m_words.push_back(static_cast<uint16_t>(m_random()));
		}
		void append(const Operand& _e, const uint32_t _size)
		{
			const auto index = [this]
			{
				// brief, rarely full extension words; D0-D3 hold small numbers more often than others
				auto word = (pick(4) << 12) | (pick(2) << 11) | (pick(3) << 9) | (m_random() & 0xfe);
				if(!pick(30))
					word |= 0x100;
				m_words.push_back(static_cast<uint16_t>(word));
			};
			if(_e.mode == 5)
			{
				m_words.push_back(static_cast<uint16_t>(static_cast<int>(pick(256)) - 128));
			}
			else if(_e.mode == 6)
			{
				index();
			}
			else if(_e.mode == 7)
			{
				switch(_e.reg)
				{
				case 1:
					{
						uint32_t address = g_data + pick(g_dataSize);
						if(!pick(6))
							address = g_sram + pick(0x100);
						else if(!pick(20))
							address = 0x100000 + pick(0x100);	// patch RAM: ends a run
						if(pick(8))
							address &= ~1u;
						m_words.push_back(static_cast<uint16_t>(address >> 16));
						m_words.push_back(static_cast<uint16_t>(address));
					}
					break;
				case 2:	m_words.push_back(static_cast<uint16_t>(pick(0x400) & ~1u)); break;
				case 3:	index(); break;
				default: data(_size); break;
				}
			}
		}
		void op(const uint32_t _code, const uint32_t _size, const Operand* _first, const Operand* _second = nullptr)
		{
			m_words.push_back(static_cast<uint16_t>(_code));
			append(*_first, _size);
			if(_second)
				append(*_second, _size);
		}

		std::mt19937& m_random;
		std::vector<uint16_t> m_words;
		std::vector<size_t> m_starts{0};
		std::vector<Branch> m_branches;
	};

	void write(md::Microcontroller& _c, const uint32_t _address, const uint32_t _value) { _c.write32(_address, _value); }

	const char* difference(md::Microcontroller& _a, md::Microcontroller& _b)
	{
		const auto& a = *_a.getCpuState();
		const auto& b = *_b.getCpuState();
		for(uint32_t i = 0; i < 16; ++i)
		{
			if(a.dar[i] != b.dar[i])
				return i < 8 ? "data register" : "address register";
		}
		if(a.pc != b.pc)									return "PC";
		if(a.ppc != b.ppc)									return "previous PC";
		if(a.ir != b.ir)									return "instruction register";
		if((a.n_flag ^ b.n_flag) & 0x80)					return "N";
		if(!a.not_z_flag != !b.not_z_flag)					return "Z";
		if((a.v_flag ^ b.v_flag) & 0x80)					return "V";
		if((a.c_flag ^ b.c_flag) & 0x100)					return "C";
		if((a.x_flag ^ b.x_flag) & 0x100)					return "X";
		if(a.s_flag != b.s_flag || a.int_mask != b.int_mask || a.stopped != b.stopped)
			return "SR";
		if(_a.getCycles() != _b.getCycles())				return "clock";
		return nullptr;
	}
}

int main(const int _argc, char** _argv)
{
	if(!md::CpuJit::isSupported())
	{
		std::printf("no generated code on this CPU\n");
		return 0;
	}
	const uint32_t programs = _argc > 1 ? static_cast<uint32_t>(std::atoi(_argv[1])) : 20000;
	const uint32_t cap = _argc > 3 ? static_cast<uint32_t>(std::atoi(_argv[3])) : 0;	// to find where it differs
	const uint32_t first = _argc > 2 ? static_cast<uint32_t>(std::atoi(_argv[2])) : 1;

	const md::Rom rom(std::vector<uint8_t>(md::g_romSize, 0), "generated-empty-test-image");
	std::unique_ptr<md::Microcontroller> a;
	std::unique_ptr<md::Microcontroller> b;
	const auto create = [&]
	{
		a = std::make_unique<md::Microcontroller>(rom, md::MachineModel::Monomachine);
		b = std::make_unique<md::Microcontroller>(rom, md::MachineModel::Monomachine);
		Access::interpretOnly(*b);
		if(Access::jit(*a))
			Access::jit(*a)->setThreshold(0);
		// Nothing is there, but a program may write to it or read from it
		for(auto* c : {a.get(), b.get()})
		{
			for(auto* port : {&c->getHdi08Dsp1(), &c->getHdi08Dsp2()})
			{
				port->setWriteTxCallback([](uint32_t) {});
				port->setWriteIrqCallback([](uint8_t) {});
				port->setInitHdi08Callback([] {});
				port->setRxEmptyCallback([](bool) {});
			}
		}
	};
	create();
	if(!Access::jit(*a))
	{
		std::printf("generated code is not available\n");
		return 1;
	}

	// The NOP and RTS land on opposite sides of a reverse-index page.
	// Invalidate through a different alias, then rebuild and invalidate from
	// the preceding page. The two addresses share the same physical RAM.
	{
		auto& jit = *Access::jit(*a);
		constexpr uint32_t pc = g_code + 1022;
		constexpr uint32_t alias = 0x20000000 + (pc - g_vectors);
		for(const auto offset : {2u, 0u})
		{
			a->write16(pc, 0x4e71);
			a->write16(pc + 2, 0x4e75);
			if(!jit.state() || !md_cpu_jit_miss(jit.state(), a->getCpuState(), pc))
			{
				std::printf("could not compile page-boundary block\n");
				return 1;
			}
			const auto before = jit.statistics().invalidated;
			a->write16(alias + offset, 0x7001);
			if(jit.statistics().invalidated != before + 1)
			{
				std::printf("alias write missed page-boundary block\n");
				return 1;
			}
		}
	}

	uint64_t instructions = 0;
	uint64_t blocks = 0;
	uint64_t invalidated = 0;
	uint32_t skipped = 0;
	uint64_t failed = 0;
	const auto addStatistics = [&]
	{
		blocks += Access::jit(*a)->statistics().blocks;
		failed += Access::jit(*a)->statistics().failed;
		invalidated += Access::jit(*a)->statistics().invalidated;
	};

	for(uint32_t seed = first; seed < first + programs; ++seed)
	{
		std::mt19937 random(seed);
		Program program(random);
		const auto length = 4 + program.pick(40);
		for(uint32_t i = 0; i < length; ++i)
			program.add();
		const auto words = program.finish();

		std::array<uint32_t, 16> registers{};
		for(uint32_t i = 0; i < 8; ++i)
		{
			static constexpr uint32_t special[] = {0, 1, 0x7fffffff, 0x80000000, 0xffffffff, 0x8000, 0x80, 31, 32, 33};
			registers[i] = i < 4 && program.pick(3) ? program.pick(64) : program.pick(3) ? static_cast<uint32_t>(random())
				: special[program.pick(10)];
		}
		for(uint32_t i = 8; i < 16; ++i)
		{
			registers[i] = g_data + 0x80 + (program.pick(g_dataSize - 0x100) & ~1u);
			if(!program.pick(8))
				registers[i] = g_sram + 0x80 + (program.pick(0x100) & ~1u);
			else if(i != 15 && !program.pick(12))
				registers[i] = g_code + (program.pick(static_cast<uint32_t>(words.size() * 2)) & ~1u);	// changes code
			else if(i != 15 && !program.pick(12))
				registers[i] = 0x20000000 + g_data - 0x200000 + (program.pick(0x200) & ~1u);	// an alias
			else if(i != 15 && !program.pick(20))
				registers[i] = g_ramEnd - 0x10 + program.pick(0x20);
		}
		const auto fill = static_cast<uint32_t>(random());

		const auto prepare = [&](md::Microcontroller* const c)
		{
			for(uint32_t i = 0; i < 64; ++i)
				write(*c, g_vectors + i * 4, g_handler);
			write(*c, g_handler, g_idle << 16);
			for(uint32_t i = 0; i < g_dataSize + 0x200; i += 4)
			{
				// Something to return to on the stack
				write(*c, g_code + i, (i * 7 + fill) % 5 ? fill * (i + 1) : g_code + ((fill >> 3) % 8) * 2);
			}
			for(uint32_t i = 0; i < 0x400; i += 4)
				write(*c, g_sram + i, fill ^ (i * 0x01010101));
			for(uint32_t i = 0x200; i > 0; i -= 4)
				write(*c, g_ramEnd - i, fill ^ (i * 0x01010101));
			for(size_t i = 0; i < words.size(); ++i)
				c->write16(g_code + static_cast<uint32_t>(i * 2), words[i]);
			auto& cpu = *c->getCpuState();
			m68k_set_reg(&cpu, M68K_REG_SR, 0x2700 | (fill & 0x1f));
			m68k_set_reg(&cpu, M68K_REG_VBR, g_vectors);
			cpu.stopped = 0;
			for(uint32_t i = 0; i < 16; ++i)
				cpu.dar[i] = registers[i];
			c->setPC(g_code);
		};
		prepare(a.get());
		prepare(b.get());

		// The CPU faults on an odd PC, the interpreter reads some code there. What it reads is of no interest
		uint64_t executed = 0;
		const auto hadOddPc = [&]
		{
			prepare(b.get());
			for(uint64_t i = 0; i < executed; ++i)
			{
				if(b->getPC() & 1)
					return true;
				Access::run(*b, 1);
			}
			return false;
		};

		for(uint32_t run = 0; run < (cap ? 1 : 40); ++run)
		{
			const auto limit = cap ? cap : 1 + (program.pick(4) ? program.pick(300) : program.pick(8));
			const auto resultA = Access::run(*a, limit);
			const auto resultB = Access::run(*b, limit);
			executed += resultB.instructions;
			const char* what = resultA == resultB ? difference(*a, *b) : "cycles";
			for(uint32_t i = 0; !what && i < g_dataSize + 0x200; i += 4)
			{
				if((i >= 0x400 && run % 8) || run + 1 < 2)
					break;
				if(a->read32(g_code + i) != b->read32(g_code + i))
					what = "memory";
			}
			for(uint32_t i = 0; !what && i < 0x400 && run == 39; i += 4)
			{
				if(a->read32(g_sram + i) != b->read32(g_sram + i))
					what = "internal memory";
			}
			if(what)
			{
				const auto cpuB = *b->getCpuState();
				if(hadOddPc())
				{
					addStatistics();
					create();
					++skipped;
					break;
				}
				std::printf("program %u, run %u, limit %u: %s differs\n", seed, run, limit, what);
				std::printf("elapsed %u %u instructions %u %u last %u %u pc %x %x\n",
					static_cast<uint32_t>(resultA.elapsed), static_cast<uint32_t>(resultB.elapsed),
					static_cast<uint32_t>(resultA.instructions), static_cast<uint32_t>(resultB.instructions),
					resultA.last, resultB.last, a->getPC(), cpuB.pc);
				const auto& ca = *a->getCpuState();
				const auto& cb = cpuB;
				for(uint32_t i = 0; i < 16; ++i)
					std::printf("%c%u %08x %08x%s\n", i < 8 ? 'D' : 'A', i & 7, ca.dar[i], cb.dar[i],
						ca.dar[i] == cb.dar[i] ? "" : " <-");
				std::printf("NZVC X  %x %x %x %x %x / %x %x %x %x %x\n", ca.n_flag, ca.not_z_flag, ca.v_flag, ca.c_flag,
					ca.x_flag, cb.n_flag, cb.not_z_flag, cb.v_flag, cb.c_flag, cb.x_flag);
				for(uint32_t pc = g_code; pc < g_code + words.size() * 2;)
				{
					char text[128];
					auto size = m68k_disassemble(text, pc, M68K_CPU_TYPE_68020);
					if(size < 2)
						size = 2;
					std::printf("%06x %04x %s\n", pc, b->read16(pc), text);
					pc += size;
				}
				return 1;
			}
			if(b->getCpuState()->ir == g_idle)
				break;
		}
		instructions += executed;
	}

	addStatistics();
	std::printf("%u programs, %u skipped, %llu instructions. Generated %llu blocks, %llu changed\n", programs, skipped,
		static_cast<unsigned long long>(instructions), static_cast<unsigned long long>(blocks),
		static_cast<unsigned long long>(invalidated));
	if(failed || !blocks)
	{
		std::printf("%llu blocks failed\n", static_cast<unsigned long long>(failed));
		return 1;
	}
	return 0;
}
