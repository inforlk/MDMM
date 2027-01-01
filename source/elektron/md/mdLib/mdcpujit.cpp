#include "mdcpujit.h"

#include "dsp56kBase/buildconfig.h"

#include "mc68k/cpuState.h"

#if defined(HAVE_X86_64)
#	define MD_CPU_JIT 1
#else
#	define MD_CPU_JIT 0
#endif

#include <algorithm>
#include <cstddef>
#include <cstring>

#if MD_CPU_JIT
#include "asmjit/core/jitallocator.h"
#include "asmjit/x86.h"
#endif

namespace md
{
	// By the upper half of the address: where RAM is, as if it began at address 0, and its lines likewise
	struct CpuJit::Page
	{
		uint8_t* data;
		const uint8_t* lines;
	};

	struct CpuJit::Block
	{
		// A jump of another block that leads here, and where it went before
		struct Link
		{
			void* location;
			void* unlinked;
		};

		uint32_t pc = 0;
		uint32_t ram = 0;
		uint32_t begin = 0;		// offsets into that RAM
		uint32_t end = 0;
		void* entry = nullptr;	// null: the interpreter has to run the first instruction
		std::vector<Link> links;
	};

#if MD_CPU_JIT
	using namespace asmjit;

	namespace
	{
		constexpr size_t g_codeSize = 8 * 1024 * 1024;
		constexpr size_t g_hotSize = 3 * 1024 * 1024;	// the rest is for what is seldom executed
		constexpr size_t g_maxBlockCode = 32 * 1024;
		constexpr uint32_t g_maxInstructions = 32;
		constexpr uint32_t g_maxInstructionSize = 10;
		constexpr uint32_t g_heatCount = 8192;
		constexpr uint32_t g_noPc = 1;	// no instruction starts at an odd address

		// Flags are kept as the interpreter does: N and V in bit 7, X and C in bit 8, Z inverted as any value that is not 0
		enum Flags : uint32_t
		{
			FlagX = 1, FlagN = 2, FlagZ = 4, FlagV = 8, FlagC = 16,
			FlagsNone = 0, FlagsNZVC = FlagN | FlagZ | FlagV | FlagC, FlagsAll = FlagsNZVC | FlagX
		};

		int32_t signExtend(const uint32_t _value, const uint32_t _size)
		{
			return _size == 1 ? static_cast<int8_t>(_value) : _size == 2 ? static_cast<int16_t>(_value)
				: static_cast<int32_t>(_value);
		}

		// Registers of generated code
		const auto g_cpu = x86::rbx;
		const auto g_pages = x86::rbp;
		const auto g_elapsed = x86::r12;
		const auto g_limit = x86::r13;
		const auto g_instructions = x86::r14;
		const auto g_state = x86::r15;
		// The operands of the instruction. They are still there when a conditional branch follows it
		const auto g_src = x86::r10d;
		const auto g_dst = x86::edx;
		const auto g_res = x86::r11d;
		// The address of a memory operand, then the host address as the sum of both
		const auto g_address = x86::eax;
		const auto g_base = x86::rcx;

		const x86::Gp g_savedRegs[] = {x86::rbx, x86::rbp, x86::rsi, x86::rdi, x86::r12, x86::r13, x86::r14, x86::r15};

		enum class EaMode : uint8_t { None, D, A, Indirect, PostIncrement, PreDecrement, Displacement, Index, PcIndex,
			Absolute, Immediate };

		struct Ea
		{
			EaMode mode = EaMode::None;
			uint8_t reg = 0;
			uint8_t index = 0;		// D0-D7, A0-A7
			bool indexLong = false;
			uint8_t scale = 0;
			uint32_t value = 0;		// displacement, address or data

			bool isMemory() const { return mode >= EaMode::Indirect && mode <= EaMode::Absolute; }
			bool changesReg() const { return mode == EaMode::PostIncrement || mode == EaMode::PreDecrement; }
			bool usesAddressReg(const uint32_t _reg) const
			{
				if(mode >= EaMode::A && mode <= EaMode::Index && reg == _reg)
					return true;
				return (mode == EaMode::Index || mode == EaMode::PcIndex) && index == _reg + 8;
			}
		};

		enum class Kind : uint8_t { Move, MoveA, Add, Sub, Cmp, And, Or, Eor, AddX, SubX, Neg, NegX, Not, Clr, Tst, Lea,
			Pea, Swap, ExtW, ExtL, ExtB, Asl, Asr, Lsl, Lsr, Mul16, Mul32, BitTest, BitChange, BitClear, BitSet, Scc, Bcc,
			Bra, Bsr, Jmp, Jsr, Rts, Link, Unlk, MovemLoad, MovemStore, Nop };

		struct Op
		{
			uint32_t pc = 0;
			uint32_t next = 0;
			uint16_t code = 0;
			Kind kind = Kind::Nop;
			uint8_t size = 4;
			uint8_t condition = 0;
			bool isSigned = false;
			bool ends = false;			// nothing behind it belongs to the block
			Ea src, dst;
			uint32_t target = 0;		// of a branch
			uint32_t cycles = 0;
			uint32_t cyclesTaken = 0;	// of a conditional branch
			uint32_t registers = 0;		// MOVEM
			uint32_t sets = FlagsNone;
			uint32_t uses = FlagsNone;
			uint32_t live = FlagsNone;

			// It may leave the block before it has done anything, or for another block
			bool leaves() const
			{
				return ends || kind == Kind::Bcc || kind == Kind::MovemLoad || kind == Kind::MovemStore
					|| kind == Kind::Pea || kind == Kind::Link || kind == Kind::Unlk
					|| (kind != Kind::Lea && (src.isMemory() || dst.isMemory()));
			}
		};
	}

	// Executable memory. Generated code is written through one view and run through another where the system wants that.
	class CpuJit::Memory
	{
	public:
		Memory()
		{
			if(m_allocator.alloc(&m_rx, &m_rw, g_codeSize) != kErrorOk)
				m_rx = m_rw = nullptr;
		}
		~Memory()
		{
			if(m_rx)
				m_allocator.release(m_rx);
		}

		size_t left() const { return m_rx ? std::min(g_hotSize - m_used[0], g_codeSize - m_used[1]) : 0; }
		void clear() { m_used = m_kept; }
		void keep() { m_kept = m_used; }

		// The sections go to different places, so that code which is executed often is close together
		void* add(CodeHolder& _code)
		{
			if(!m_rx)
				return nullptr;
			// There may be another one with addresses of far jumps. It is not needed, all jumps are inside our memory
			const auto& sections = _code.sections();
			const auto count = std::min(static_cast<uint32_t>(sections.size()), static_cast<uint32_t>(m_used.size()));
			if(count > 1)
				sections[1]->setOffset(m_used[1] - m_used[0]);
			auto* const entry = static_cast<uint8_t*>(m_rx) + m_used[0];
			if(_code.resolveUnresolvedLinks() != kErrorOk
				|| _code.relocateToBase(reinterpret_cast<uint64_t>(entry)) != kErrorOk)
				return nullptr;
			for(uint32_t i = 0; i < count; ++i)
			{
				if(sections[i]->bufferSize() > left())
					return nullptr;
			}
			for(uint32_t i = 0; i < count; ++i)
			{
				std::memcpy(static_cast<uint8_t*>(m_rw) + m_used[i], sections[i]->data(), sections[i]->bufferSize());
				const size_t alignment = i ? 64 : 16;
				m_used[i] += (sections[i]->bufferSize() + alignment - 1) & ~(alignment - 1);
			}
			return entry;
		}

		// Returns the previous value
		void* exchangePointer(void* _location, void* _value)
		{
			auto* const rw = static_cast<uint8_t*>(m_rw) + (static_cast<uint8_t*>(_location) - static_cast<uint8_t*>(m_rx));
			void* previous;
			std::memcpy(&previous, rw, sizeof(previous));
			std::memcpy(rw, &_value, sizeof(_value));
			return previous;
		}

		const JitAllocator& allocator() const { return m_allocator; }
		void* exit = nullptr;

	private:
		JitAllocator m_allocator;
		void* m_rx = nullptr;
		void* m_rw = nullptr;
		std::array<size_t, 2> m_used{0, g_hotSize};
		std::array<size_t, 2> m_kept{0, g_hotSize};
	};

	// Reads the instructions of a block. Knows only what the firmware uses; an instruction that is not known ends the
	// block and is left to the interpreter.
	class Decoder
	{
	public:
		using IsRam = bool (*)(const void* _context, uint32_t _address, uint32_t _size);

		Decoder(const uint32_t _pc, const uint8_t* _code, const uint32_t _size, const uint8_t* _cycles)
			: m_pc(_pc), m_code(_code), m_size(_size), m_cycles(_cycles)
		{
			while(m_ops.size() < g_maxInstructions)
			{
				Op op;
				op.pc = m_pc;
				m_valid = true;
				if(!decode(op) || !m_valid)
				{
					m_pc = op.pc;
					m_unknown = true;
					break;
				}
				op.next = m_pc;
				m_ops.push_back(op);
				if(op.ends)
					break;
			}
		}

		std::vector<Op>& ops() { return m_ops; }
		uint32_t pc() const { return m_pc; }
		// The next instruction is one for the interpreter
		bool endsOnUnknown() const { return m_unknown; }

	private:
		uint32_t fetch16()
		{
			if(m_size - m_read < 2 || m_read > m_size)
			{
				m_valid = false;
				return 0;
			}
			const auto value = static_cast<uint32_t>(m_code[m_read] << 8 | m_code[m_read + 1]);
			m_read += 2;
			m_pc += 2;
			return value;
		}
		uint32_t fetch32()
		{
			const auto high = fetch16() << 16;
			return high | fetch16();
		}

		bool decodeIndex(Ea& _ea)
		{
			const auto extension = fetch16();
			if(extension & 0x100)
				return false;
			_ea.index = static_cast<uint8_t>(extension >> 12);
			_ea.indexLong = (extension & 0x800) != 0;
			_ea.scale = static_cast<uint8_t>((extension >> 9) & 3);
			_ea.value += static_cast<uint32_t>(signExtend(extension, 1));
			return true;
		}

		bool decodeEa(Ea& _ea, const uint32_t _mode, const uint32_t _reg, const uint32_t _size)
		{
			_ea.reg = static_cast<uint8_t>(_reg);
			switch(_mode)
			{
			case 0:	_ea.mode = EaMode::D;				return true;
			case 1:	_ea.mode = EaMode::A;				return _size != 1;
			case 2:	_ea.mode = EaMode::Indirect;		return true;
			case 3:	_ea.mode = EaMode::PostIncrement;	return true;
			case 4:	_ea.mode = EaMode::PreDecrement;	return true;
			case 5:
				_ea.mode = EaMode::Displacement;
				_ea.value = static_cast<uint32_t>(signExtend(fetch16(), 2));
				return true;
			case 6:
				_ea.mode = EaMode::Index;
				return decodeIndex(_ea);
			default:
				break;
			}
			const auto pc = m_pc;
			switch(_reg)
			{
			case 0:
				_ea.mode = EaMode::Absolute;
				_ea.value = static_cast<uint32_t>(signExtend(fetch16(), 2));
				return true;
			case 1:
				_ea.mode = EaMode::Absolute;
				_ea.value = fetch32();
				return true;
			case 2:
				_ea.mode = EaMode::Absolute;
				_ea.value = pc + static_cast<uint32_t>(signExtend(fetch16(), 2));
				return true;
			case 3:
				_ea.mode = EaMode::PcIndex;
				_ea.value = pc;
				return decodeIndex(_ea);
			case 4:
				_ea.mode = EaMode::Immediate;
				_ea.value = _size == 4 ? fetch32() : fetch16() & (_size == 1 ? 0xffu : 0xffffu);
				return true;
			default:
				return false;
			}
		}

		static bool isAlterable(const uint32_t _mode, const uint32_t _reg) { return _mode < 7 || _reg < 2; }
		static bool isControl(const Ea& _ea)
		{
			return _ea.isMemory() && !_ea.changesReg();
		}

		bool decode(Op& _op)
		{
			const auto code = fetch16();
			_op.code = static_cast<uint16_t>(code);
			_op.cycles = m_cycles[code];
			const auto mode = (code >> 3) & 7;
			const auto reg = code & 7;
			const auto reg9 = (code >> 9) & 7;
			const auto size = (code >> 6) & 3;

			switch(code >> 12)
			{
			case 0x0:	return decodeImmediate(_op, mode, reg, reg9, size);
			case 0x1:
			case 0x2:
			case 0x3:
				{
					_op.size = (code >> 12) == 1 ? 1 : (code >> 12) == 2 ? 4 : 2;
					const auto dstMode = (code >> 6) & 7;
					if(!isAlterable(dstMode, reg9) || !decodeEa(_op.src, mode, reg, _op.size))
						return false;
					if(!decodeEa(_op.dst, dstMode, reg9, _op.size) || conflicts(_op))
						return false;
					_op.kind = dstMode == 1 ? Kind::MoveA : Kind::Move;
					_op.sets = dstMode == 1 ? FlagsNone : FlagsNZVC;
					return true;
				}
			case 0x4:	return decodeMisc(_op, mode, reg, reg9, size);
			case 0x5:
				if(size == 3)
				{
					if(mode != 0)
						return false;
					_op.kind = Kind::Scc;
					_op.dst.mode = EaMode::D;
					_op.dst.reg = static_cast<uint8_t>(reg);
					_op.condition = static_cast<uint8_t>((code >> 8) & 0xf);
					_op.uses = FlagsNZVC;
					return true;
				}
				if(size != 2 || !isAlterable(mode, reg))
					return false;
				return alu(_op, (code & 0x100) ? Kind::Sub : Kind::Add, immediate(((reg9 - 1) & 7) + 1), mode, reg);
			case 0x6:	return decodeBranch(_op);
			case 0x7:
				if(code & 0x100)
					return false;
				_op.kind = Kind::Move;
				_op.src = immediate(static_cast<uint32_t>(signExtend(code, 1)));
				_op.dst.mode = EaMode::D;
				_op.dst.reg = static_cast<uint8_t>(reg9);
				_op.sets = FlagsNZVC;
				return true;
			case 0x8:	return decodeAlu(_op, Kind::Or, mode, reg, reg9);
			case 0x9:	return decodeAlu(_op, Kind::Sub, mode, reg, reg9);
			case 0xb:	return decodeAlu(_op, Kind::Cmp, mode, reg, reg9);
			case 0xc:	return decodeAlu(_op, Kind::And, mode, reg, reg9);
			case 0xd:	return decodeAlu(_op, Kind::Add, mode, reg, reg9);
			case 0xe:
				{
					if(size != 2 || (code & 0x10))
						return false;
					const bool left = (code & 0x100) != 0;
					_op.kind = (code & 8) ? (left ? Kind::Lsl : Kind::Lsr) : (left ? Kind::Asl : Kind::Asr);
					if(code & 0x20)
					{
						_op.src.mode = EaMode::D;
						_op.src.reg = static_cast<uint8_t>(reg9);
						_op.uses = FlagX;	// a shift by 0 leaves it alone
					}
					else
					{
						_op.src = immediate(((reg9 - 1) & 7) + 1);
					}
					_op.dst.mode = EaMode::D;
					_op.dst.reg = static_cast<uint8_t>(reg);
					_op.sets = FlagsAll;
					return true;
				}
			default:
				return false;
			}
		}

		static Ea immediate(const uint32_t _value)
		{
			Ea ea;
			ea.mode = EaMode::Immediate;
			ea.value = _value;
			return ea;
		}

		// The one operand changes an address register that the other one uses
		static bool conflicts(const Op& _op)
		{
			return (_op.src.changesReg() && _op.dst.usesAddressReg(_op.src.reg))
				|| (_op.dst.changesReg() && _op.src.changesReg() && _op.src.reg == _op.dst.reg);
		}

		bool alu(Op& _op, const Kind _kind, const Ea& _src, const uint32_t _dstMode, const uint32_t _dstReg)
		{
			_op.kind = _kind;
			_op.src = _src;
			if(!decodeEa(_op.dst, _dstMode, _dstReg, 4) || conflicts(_op))
				return false;
			if(_kind == Kind::Cmp)
				_op.sets = FlagsNZVC;
			else if(_dstMode == 1)
				_op.sets = FlagsNone;
			else
				_op.sets = _kind == Kind::Add || _kind == Kind::Sub ? FlagsAll : FlagsNZVC;
			return true;
		}

		bool decodeAlu(Op& _op, const Kind _kind, const uint32_t _mode, const uint32_t _reg, const uint32_t _reg9)
		{
			const auto operation = (_op.code >> 6) & 7;
			const bool arithmetic = _kind == Kind::Add || _kind == Kind::Sub;
			Ea src;
			switch(operation)
			{
			case 2:
				if(!arithmetic && _kind != Kind::Cmp && _mode == 1)
					return false;
				return decodeEa(src, _mode, _reg, 4) && alu(_op, _kind, src, 0, _reg9);
			case 3:
			case 7:
				if(_kind == Kind::And)
				{
					_op.kind = Kind::Mul16;
					_op.isSigned = operation == 7;
					_op.size = 2;
					_op.dst.mode = EaMode::D;
					_op.dst.reg = static_cast<uint8_t>(_reg9);
					_op.sets = FlagsNZVC;
					return _mode != 1 && decodeEa(_op.src, _mode, _reg, 2);
				}
				if(_kind == Kind::Or || operation == 3)
					return false;
				return decodeEa(src, _mode, _reg, 4) && alu(_op, _kind, src, 1, _reg9);
			case 6:
				src.mode = EaMode::D;
				src.reg = static_cast<uint8_t>(_reg9);
				if(_kind == Kind::Cmp)
					return _mode != 1 && isAlterable(_mode, _reg) && alu(_op, Kind::Eor, src, _mode, _reg);
				if(_mode == 0 && arithmetic)
				{
					// here Dy is the source
					src.reg = static_cast<uint8_t>(_reg);
					if(!alu(_op, _kind == Kind::Add ? Kind::AddX : Kind::SubX, src, 0, _reg9))
						return false;
					_op.sets = FlagsAll & ~FlagZ;
					_op.uses = FlagX | FlagZ;
					return true;
				}
				return _mode >= 2 && isAlterable(_mode, _reg) && alu(_op, _kind, src, _mode, _reg);
			default:
				return false;
			}
		}

		bool decodeImmediate(Op& _op, const uint32_t _mode, const uint32_t _reg, const uint32_t _reg9, const uint32_t _size)
		{
			const auto code = _op.code;
			if((code & 0x100) || (code & 0xff00) == 0x0800)
			{
				if(_mode == 1)
					return false;
				static constexpr Kind kinds[] = {Kind::BitTest, Kind::BitChange, Kind::BitClear, Kind::BitSet};
				_op.kind = kinds[_size];
				if(code & 0x100)
				{
					_op.src.mode = EaMode::D;
					_op.src.reg = static_cast<uint8_t>(_reg9);
				}
				else
				{
					_op.src = immediate(fetch16() & 0xff);
				}
				if(_mode == 7 && _reg >= (_op.kind == Kind::BitTest ? 4 : 2))
					return false;
				_op.size = _mode == 0 ? 4 : 1;
				_op.sets = FlagZ;
				return decodeEa(_op.dst, _mode, _reg, _op.size);
			}
			if(_size != 2 || _mode != 0)
				return false;
			static constexpr Kind kinds[] = {Kind::Or, Kind::And, Kind::Sub, Kind::Add, Kind::Nop, Kind::Eor, Kind::Cmp,
				Kind::Nop};
			if(kinds[_reg9] == Kind::Nop)
				return false;
			const auto value = fetch32();
			return alu(_op, kinds[_reg9], immediate(value), 0, _reg);
		}

		bool decodeMisc(Op& _op, const uint32_t _mode, const uint32_t _reg, const uint32_t _reg9, const uint32_t _size)
		{
			const auto code = _op.code;
			const auto onData = [&](const Kind _kind, const uint32_t _sets)
			{
				_op.kind = _kind;
				_op.dst.mode = EaMode::D;
				_op.dst.reg = static_cast<uint8_t>(_reg);
				_op.sets = _sets;
				return true;
			};

			if((code & 0x1c0) == 0x1c0 && _mode != 0)
			{
				_op.kind = Kind::Lea;
				_op.dst.mode = EaMode::A;
				_op.dst.reg = static_cast<uint8_t>(_reg9);
				return decodeEa(_op.src, _mode, _reg, 4) && isControl(_op.src);
			}

			switch(code & 0xfff8)
			{
			case 0x4080:
				_op.uses = FlagX | FlagZ;
				return onData(Kind::NegX, FlagsAll & ~FlagZ);
			case 0x4480:	return onData(Kind::Neg, FlagsAll);
			case 0x4680:	return onData(Kind::Not, FlagsNZVC);
			case 0x4840:	return onData(Kind::Swap, FlagsNZVC);
			case 0x4880:	return onData(Kind::ExtW, FlagsNZVC);
			case 0x48c0:	return onData(Kind::ExtL, FlagsNZVC);
			case 0x49c0:	return onData(Kind::ExtB, FlagsNZVC);
			case 0x4e50:
			case 0x4e58:
				_op.kind = (code & 8) ? Kind::Unlk : Kind::Link;
				_op.dst.mode = EaMode::A;
				_op.dst.reg = static_cast<uint8_t>(_reg);
				if(_op.kind == Kind::Link)
					_op.src = immediate(static_cast<uint32_t>(signExtend(fetch16(), 2)));
				return _reg != 7;
			default:
				break;
			}

			switch(code & 0xff00)
			{
			case 0x4200:
			case 0x4a00:
				if(_size == 3)
					return false;
				_op.size = static_cast<uint8_t>(1 << _size);
				_op.sets = FlagsNZVC;
				if((code & 0xff00) == 0x4200)
				{
					_op.kind = Kind::Clr;
					return _mode != 1 && isAlterable(_mode, _reg) && decodeEa(_op.dst, _mode, _reg, _op.size);
				}
				_op.kind = Kind::Tst;
				return _mode != 1 && isAlterable(_mode, _reg) && decodeEa(_op.src, _mode, _reg, _op.size);
			default:
				break;
			}

			switch(code & 0xffc0)
			{
			case 0x4840:
				_op.kind = Kind::Pea;
				return decodeEa(_op.src, _mode, _reg, 4) && isControl(_op.src);
			case 0x48c0:
			case 0x4cc0:
				_op.kind = (code & 0x400) ? Kind::MovemLoad : Kind::MovemStore;
				_op.registers = fetch16();
				for(uint32_t i = 0; i < 16; ++i)
					_op.cycles += (_op.registers >> i) & 1;
				return _op.registers && (_mode == 2 || _mode == 5) && decodeEa(_op.src, _mode, _reg, 4);
			case 0x4c00:
				{
					const auto extension = fetch16();
					// the product's upper half is not available on this CPU
					if(extension & 0x8400)
						return false;
					_op.kind = Kind::Mul32;
					_op.isSigned = (extension & 0x800) != 0;
					_op.dst.mode = EaMode::D;
					_op.dst.reg = static_cast<uint8_t>(extension >> 12);
					_op.sets = FlagsNZVC;
					return _mode != 1 && _mode < 6 && decodeEa(_op.src, _mode, _reg, 4);
				}
			case 0x4e80:
			case 0x4ec0:
				_op.kind = (code & 0x40) ? Kind::Jmp : Kind::Jsr;
				_op.ends = true;
				if(!decodeEa(_op.src, _mode, _reg, 4) || !isControl(_op.src))
					return false;
				return _op.src.mode != EaMode::Absolute || _op.src.value != _op.pc;
			default:
				break;
			}

			if(code == 0x4e71)
				return true;
			if(code != 0x4e75)
				return false;
			_op.kind = Kind::Rts;
			_op.ends = true;
			return true;
		}

		bool decodeBranch(Op& _op)
		{
			const auto code = _op.code;
			const auto from = m_pc;
			if((code & 0xff) == 0xff)
				return false;
			const auto offset = (code & 0xff) ? signExtend(code, 1) : signExtend(fetch16(), 2);
			_op.target = from + static_cast<uint32_t>(offset);
			_op.condition = static_cast<uint8_t>((code >> 8) & 0xf);
			if(_op.target & 1)
				return false;
			if(_op.condition < 2)
			{
				_op.kind = _op.condition ? Kind::Bsr : Kind::Bra;
				_op.ends = true;
				// The idle loop is not for us
				return _op.condition || _op.target != _op.pc;
			}
			_op.kind = Kind::Bcc;
			_op.uses = FlagsNZVC;
			// as m68ki_cf_bcc does
			_op.cyclesTaken = _op.cycles - (offset < 0 ? 1 : 0);
			if(offset >= 0)
				_op.cycles -= 2;
			return true;
		}

		uint32_t m_pc;
		const uint8_t* const m_code;
		const uint32_t m_size;
		const uint8_t* const m_cycles;
		uint32_t m_read = 0;
		bool m_valid = true;
		bool m_unknown = false;
		std::vector<Op> m_ops;
	};

	class CpuJit::Compiler
	{
	public:
		Compiler(CodeHolder& _code, const std::vector<Page>& _pages, void* const _exit)
			: m(&_code), m_pages(_pages), m_exit(_exit), m_dynamic(m.newLabel())
		{
			m_error = _code.newSection(&m_cold, ".cold", SIZE_MAX, SectionFlags::kExecutable, 64);
		}

		Error compile(Decoder& _decoder)
		{
			auto& ops = _decoder.ops();
			const auto begin = ops.front().pc;

			// Flags that nothing reads before they are set again are not computed. Whatever may leave the block
			// needs them all.
			auto live = static_cast<uint32_t>(FlagsAll);
			for(auto op = ops.rbegin(); op != ops.rend(); ++op)
			{
				op->live = live;
				live = op->leaves() ? static_cast<uint32_t>(FlagsAll) : (live & ~op->sets) | op->uses;
			}

			// The block runs if all of its instructions start before the limit
			uint32_t before = 0;
			for(size_t i = 0; i + 1 < ops.size(); ++i)
				before += ops[i].cycles;
			const auto limit = m.newLabel();
			if(before)
			{
				m.lea(x86::rax, x86::ptr(g_elapsed, static_cast<int32_t>(before)));
				m.cmp(x86::rax, g_limit);
			}
			else
			{
				m.cmp(g_elapsed, g_limit);
			}
			m.jae(limit);

			for(const auto& op : ops)
			{
				m_leave = m.newLabel();
				m_leaveUsed = false;
				m_pendingCount = 0;
				emit(op);
				if(m_leaveUsed)
					m_leaves.push_back({m_leave, op.pc, m_elapsed, m_count});
				m_elapsed += op.cycles;
				++m_count;
				if(op.kind != Kind::Bcc && !op.ends && !setsHostOperands(op))
					m_compare = Compare::None;
			}

			if(!ops.back().ends)
			{
				settle(m_elapsed, m_count, ops.back(), ops.back().cycles);
				if(_decoder.endsOnUnknown())
					leaveTo(_decoder.pc(), MD_CPU_JIT_INTERPRET);
				else
					jumpTo(_decoder.pc());
			}

			// indexed for jumpTo adds to m_unlinked only
			for(const auto& taken : m_taken)
			{
				m.bind(taken.label);
				settle(taken.elapsed, taken.count, *taken.op, taken.op->cyclesTaken);
				jumpTo(taken.op->target);
			}
			if(m_error != kErrorOk)
				return m_error;
			m.section(m_cold);
			const auto interpret = m.newLabel();
			for(const auto& leave : m_leaves)
			{
				m.bind(leave.label);
				if(leave.count)
				{
					m.add(g_elapsed, leave.elapsed);
					m.add(g_instructions, leave.count);
				}
				m.mov(x86::eax, leave.pc);
				if(&leave != &m_leaves.back())
					m.jmp(interpret);
			}
			if(!m_leaves.empty())
			{
				m.bind(interpret);
				m.mov(cpu32(&m68ki_cpu_core::pc), x86::eax);
				m.mov(state32(offsetof(md_cpu_jit, reason)), MD_CPU_JIT_INTERPRET);
				m.jmp(reinterpret_cast<uint64_t>(m_exit));
			}
			m.bind(limit);
			leaveTo(begin, MD_CPU_JIT_LIMIT);
			for(const auto& unlinked : m_unlinked)
			{
				m.bind(unlinked.stub);
				m.lea(x86::rax, x86::ptr(unlinked.location));
				m.mov(state64(offsetof(md_cpu_jit, link)), x86::rax);
				leaveTo(unlinked.pc, MD_CPU_JIT_UNLINKED);
			}
			if(m_dynamicUsed)
			{
				m.bind(m_dynamic);
				m.mov(cpu32(&m68ki_cpu_core::pc), x86::eax);
				m.mov(state64(offsetof(md_cpu_jit, link)), 0);
				m.mov(state32(offsetof(md_cpu_jit, reason)), MD_CPU_JIT_UNLINKED);
				m.jmp(reinterpret_cast<uint64_t>(m_exit));
			}
			// Away from the code, because linking writes to it
			m.align(AlignMode::kZero, 64);
			for(const auto& unlinked : m_unlinked)
			{
				m.bind(unlinked.location);
				m.embedLabel(unlinked.stub, 8);
			}
			return m_error;
		}

		// How a run gets into generated code and out of it
		static void emitEnter(x86::Assembler& _a)
		{
			for(const auto& reg : g_savedRegs)
				_a.push(reg);
#ifdef _WIN32
			_a.mov(g_state, x86::rcx);
			_a.mov(g_cpu, x86::rdx);
			_a.mov(x86::rax, x86::r8);
#else
			_a.mov(g_state, x86::rdi);
			_a.mov(g_cpu, x86::rsi);
			_a.mov(x86::rax, x86::rdx);
#endif
			_a.mov(g_pages, state64(offsetof(md_cpu_jit, pages)));
			_a.mov(g_elapsed, state64(offsetof(md_cpu_jit, elapsed)));
			_a.mov(g_limit, state64(offsetof(md_cpu_jit, limit)));
			_a.mov(g_instructions, state64(offsetof(md_cpu_jit, instructions)));
			_a.jmp(x86::rax);
		}
		static void emitExit(x86::Assembler& _a)
		{
			_a.mov(state64(offsetof(md_cpu_jit, elapsed)), g_elapsed);
			_a.mov(state64(offsetof(md_cpu_jit, instructions)), g_instructions);
			for(auto i = std::size(g_savedRegs); i > 0; --i)
				_a.pop(g_savedRegs[i - 1]);
			_a.ret();
		}

		// Plain RAM that generated code can access
		static bool isRam(const std::vector<Page>& _pages, const uint32_t _address, const uint32_t _size)
		{
			return _pages[_address >> 16].data && (_address & 0xffff) <= 0x10000 - _size;
		}

	private:
		// What g_src, g_dst and g_res hold from the previous instruction
		enum class Compare : uint8_t { None, Operands, Result8, Result16, Result32 };

		static x86::Mem state64(const size_t _offset) { return x86::qword_ptr(g_state, static_cast<int32_t>(_offset)); }
		static x86::Mem state32(const size_t _offset) { return x86::dword_ptr(g_state, static_cast<int32_t>(_offset)); }

		template<typename T> static int32_t offsetOf(T m68ki_cpu_core::* const _member)
		{
			static const mc68k::CpuState cpu{};
			const auto& core = static_cast<const m68ki_cpu_core&>(cpu);
			return static_cast<int32_t>(reinterpret_cast<const uint8_t*>(&(core.*_member))
				- reinterpret_cast<const uint8_t*>(&core));
		}
		static x86::Mem cpu32(uint m68ki_cpu_core::* const _member) { return x86::dword_ptr(g_cpu, offsetOf(_member)); }
		// D0-D7, A0-A7
		static x86::Mem reg32(const uint32_t _reg)
		{
			return x86::dword_ptr(g_cpu, offsetOf(&m68ki_cpu_core::dar) + static_cast<int32_t>(_reg * 4));
		}
		static x86::Mem regSized(const uint32_t _reg, const uint32_t _size)
		{
			auto mem = reg32(_reg);
			mem.setSize(_size);
			return mem;
		}

		static bool setsHostOperands(const Op& _op) { return (_op.sets & FlagsNZVC) == FlagsNZVC; }

		// ------------------------------------------------------------------ leaving

		void settle(const uint32_t _elapsed, const uint32_t _count, const Op& _last, const uint32_t _lastCycles)
		{
			m.add(g_elapsed, _elapsed);
			m.add(g_instructions, _count);
			m.mov(state32(offsetof(md_cpu_jit, last_ir)), _last.code);
			m.mov(state32(offsetof(md_cpu_jit, last_cycles)), _lastCycles);
		}
		void leaveTo(const uint32_t _pc, const uint32_t _reason)
		{
			m.mov(cpu32(&m68ki_cpu_core::pc), _pc);
			m.mov(state32(offsetof(md_cpu_jit, reason)), _reason);
			m.jmp(reinterpret_cast<uint64_t>(m_exit));
		}
		void jumpTo(const uint32_t _pc)
		{
			m_unlinked.push_back({m.newLabel(), m.newLabel(), _pc});
			m.jmp(x86::qword_ptr(m_unlinked.back().location));
		}
		// To the address in eax
		void jumpDynamic()
		{
			m_dynamicUsed = true;
			static_assert(sizeof(md_cpu_jit_lookup) == 16);
			m.mov(x86::ecx, x86::eax);
			m.shr(x86::ecx, 1);
			m.and_(x86::ecx, MD_CPU_JIT_LOOKUP_COUNT - 1);
			m.shl(x86::ecx, 4);
			m.add(x86::rcx, g_state);
			constexpr auto lookup = static_cast<int32_t>(offsetof(md_cpu_jit, lookup));
			m.cmp(x86::dword_ptr(x86::rcx, lookup + static_cast<int32_t>(offsetof(md_cpu_jit_lookup, pc))), x86::eax);
			m.jne(m_dynamic);
			m.mov(x86::rcx, x86::qword_ptr(x86::rcx, lookup + static_cast<int32_t>(offsetof(md_cpu_jit_lookup, entry))));
			m.test(x86::rcx, x86::rcx);
			m.jz(m_dynamic);
			m.jmp(x86::rcx);
		}
		const Label& leave()
		{
			m_leaveUsed = true;
			return m_leave;
		}

		// ------------------------------------------------------------------ operands

		void changeLater(const uint32_t _reg, const int32_t _delta) { m_pending[m_pendingCount++] = {_reg, _delta}; }
		// Once nothing can keep the instruction from executing anymore
		void changeNow()
		{
			for(uint32_t i = 0; i < m_pendingCount; ++i)
				m.add(reg32(8 + m_pending[i].reg), m_pending[i].delta);
			m_pendingCount = 0;
		}

		// Address of a memory operand. No host flags are needed at this point
		void address(const x86::Gpd& _to, const Ea& _ea, const uint32_t _size)
		{
			const auto step = static_cast<int32_t>(_size == 1 && _ea.reg == 7 ? 2 : _size);
			switch(_ea.mode)
			{
			case EaMode::Indirect:
				m.mov(_to, reg32(8 + _ea.reg));
				break;
			case EaMode::PostIncrement:
				m.mov(_to, reg32(8 + _ea.reg));
				changeLater(_ea.reg, step);
				break;
			case EaMode::PreDecrement:
				m.mov(_to, reg32(8 + _ea.reg));
				m.sub(_to, step);
				changeLater(_ea.reg, -step);
				break;
			case EaMode::Displacement:
				m.mov(_to, reg32(8 + _ea.reg));
				if(_ea.value)
					m.add(_to, static_cast<int32_t>(_ea.value));
				break;
			case EaMode::Index:
			case EaMode::PcIndex:
				if(_ea.indexLong)
					m.mov(_to, reg32(_ea.index));
				else
					m.movsx(_to, regSized(_ea.index, 2));
				if(_ea.scale)
					m.shl(_to, _ea.scale);
				if(_ea.mode == EaMode::Index)
					m.add(_to, reg32(8 + _ea.reg));
				if(_ea.value)
					m.add(_to, static_cast<int32_t>(_ea.value));
				break;
			case EaMode::Absolute:
				m.mov(_to, _ea.value);
				break;
			default:
				m_error = kErrorInvalidState;
				break;
			}
		}

		// Turns the address in g_address into the host's, or leaves the block if it is not in plain RAM. A write leaves
		// it as well if it might change code that has been translated.
		x86::Mem checked(const uint32_t _size, const bool _write)
		{
			m.mov(x86::ecx, g_address);
			m.shr(x86::ecx, 12);
			m.and_(x86::ecx, 0xffff0);
			static_assert(sizeof(Page) == 16);
			if(_write)
				m.mov(x86::r8, x86::qword_ptr(g_pages, x86::rcx, 0, offsetof(Page, lines)));
			m.mov(g_base, x86::qword_ptr(g_pages, x86::rcx, 0, offsetof(Page, data)));
			m.test(g_base, g_base);
			m.jz(leave());
			if(_size > 1)
			{
				m.movzx(x86::r9d, x86::ax);
				m.cmp(x86::r9d, 0x10000 - _size);
				m.ja(leave());
			}
			if(_write)
			{
				m.mov(x86::r9d, g_address);
				m.shr(x86::r9d, g_lineShift);
				m.cmp(x86::byte_ptr(x86::r8, x86::r9), 0);
				m.jne(leave());
				for(uint32_t offset = 0; offset + 4 < _size;)
				{
					offset = std::min(offset + (1u << g_lineShift), _size - 1);
					m.lea(x86::r9d, x86::ptr(x86::rax, static_cast<int32_t>(offset)));
					m.shr(x86::r9d, g_lineShift);
					m.cmp(x86::byte_ptr(x86::r8, x86::r9), 0);
					m.jne(leave());
				}
			}
			return x86::ptr(g_base, x86::rax);
		}

		x86::Mem memory(const Ea& _ea, const uint32_t _size, const bool _write)
		{
			if(_ea.mode == EaMode::Absolute)
			{
				if(!isRam(m_pages, _ea.value, _size))
				{
					m.jmp(leave());
					return x86::ptr(g_base);
				}
				const auto& page = m_pages[_ea.value >> 16];
				if(_write)
				{
					m.mov(x86::r8, reinterpret_cast<uint64_t>(page.lines + (_ea.value >> g_lineShift)));
					m.cmp(x86::byte_ptr(x86::r8), 0);
					m.jne(leave());
				}
				m.mov(g_base, reinterpret_cast<uint64_t>(page.data + _ea.value));
				return x86::ptr(g_base);
			}
			address(g_address, _ea, _size);
			return checked(_size, _write);
		}

		void load(const x86::Gpd& _to, x86::Mem _from, const uint32_t _size, const bool _signed = false)
		{
			_from.setSize(_size);
			if(_size == 4)
			{
				m.mov(_to, _from);
				m.bswap(_to);
			}
			else if(_size == 2)
			{
				m.movzx(_to, _from);
				m.rol(_to.r16(), 8);
				if(_signed)
					m.movsx(_to, _to.r16());
			}
			else
			{
				m.movzx(_to, _from);
			}
		}
		// Changes r8
		void store(x86::Mem _to, const x86::Gpd& _from, const uint32_t _size)
		{
			_to.setSize(_size);
			if(_size == 1)
			{
				m.mov(_to, _from.r8());
				return;
			}
			m.mov(x86::r8d, _from);
			if(_size == 2)
			{
				m.rol(x86::r8w, 8);
				m.mov(_to, x86::r8w);
			}
			else
			{
				m.bswap(x86::r8d);
				m.mov(_to, x86::r8d);
			}
		}

		// Zero extended unless _signed, which is for words
		void read(const x86::Gpd& _to, const Ea& _ea, const uint32_t _size, const bool _signed = false)
		{
			switch(_ea.mode)
			{
			case EaMode::D:
			case EaMode::A:
				{
					const auto reg = _ea.reg + (_ea.mode == EaMode::A ? 8u : 0u);
					if(_size == 4)
						m.mov(_to, reg32(reg));
					else if(_signed)
						m.movsx(_to, regSized(reg, _size));
					else
						m.movzx(_to, regSized(reg, _size));
				}
				break;
			case EaMode::Immediate:
				m.mov(_to, _signed ? static_cast<uint32_t>(signExtend(_ea.value, _size)) : _ea.value);
				break;
			default:
				load(_to, memory(_ea, _size, false), _size, _signed);
				break;
			}
		}

		// ------------------------------------------------------------------ flags

		void setFlag(uint m68ki_cpu_core::* const _flag, const x86::Gpd& _value) { m.mov(cpu32(_flag), _value); }

		void setNZ(const uint32_t _live, const uint32_t _size)
		{
			if(_live & FlagZ)
				setFlag(&m68ki_cpu_core::not_z_flag, g_res);
			if(_live & FlagN)
			{
				if(_size == 1)
				{
					setFlag(&m68ki_cpu_core::n_flag, g_res);
				}
				else
				{
					m.mov(x86::r8d, g_res);
					m.shr(x86::r8d, _size == 2 ? 8 : 24);
					setFlag(&m68ki_cpu_core::n_flag, x86::r8d);
				}
			}
		}
		void clearVC(const uint32_t _live)
		{
			if(_live & FlagV)
				m.mov(cpu32(&m68ki_cpu_core::v_flag), 0);
			if(_live & FlagC)
				m.mov(cpu32(&m68ki_cpu_core::c_flag), 0);
		}
		// Of a result in g_res that is zero extended
		void setLogicFlags(const uint32_t _live, const uint32_t _size)
		{
			setNZ(_live, _size);
			clearVC(_live);
			m_compare = _size == 1 ? Compare::Result8 : _size == 2 ? Compare::Result16 : Compare::Result32;
		}
		// g_res = g_dst + or - g_src
		void arithmetic(const Kind _kind, const uint32_t _live)
		{
			if(_live & (FlagC | FlagX))
				m.xor_(x86::r8d, x86::r8d);
			if(_live & FlagV)
				m.xor_(x86::r9d, x86::r9d);
			const bool extended = _kind == Kind::AddX || _kind == Kind::SubX;
			m.mov(g_res, g_dst);
			if(extended)
				m.bt(cpu32(&m68ki_cpu_core::x_flag), 8);
			switch(_kind)
			{
			case Kind::Add:		m.add(g_res, g_src); break;
			case Kind::AddX:	m.adc(g_res, g_src); break;
			case Kind::SubX:	m.sbb(g_res, g_src); break;
			default:			m.sub(g_res, g_src); break;
			}
			if(_live & (FlagC | FlagX))
				m.setc(x86::r8b);
			if(_live & FlagV)
				m.seto(x86::r9b);
			if(_live & (FlagC | FlagX))
				m.shl(x86::r8d, 8);
			if(_live & FlagC)
				setFlag(&m68ki_cpu_core::c_flag, x86::r8d);
			if((_live & FlagX) && _kind != Kind::Cmp)
				setFlag(&m68ki_cpu_core::x_flag, x86::r8d);
			if(_live & FlagV)
			{
				m.shl(x86::r9d, 7);
				setFlag(&m68ki_cpu_core::v_flag, x86::r9d);
			}
			if(extended)
			{
				// Z is only ever cleared
				if(_live & FlagZ)
					m.or_(cpu32(&m68ki_cpu_core::not_z_flag), g_res);
				setNZ(_live & ~FlagZ, 4);
				m_compare = Compare::None;
			}
			else
			{
				setNZ(_live, 4);
				m_compare = _kind == Kind::Add ? Compare::None : Compare::Operands;
			}
		}

		// Jumps if the condition holds
		void jumpIf(const uint32_t _condition, const Label& _to)
		{
			if(m_compare != Compare::None)
			{
				switch(m_compare)
				{
				case Compare::Operands:	m.cmp(g_dst, g_src); break;
				case Compare::Result8:	m.test(g_res.r8(), g_res.r8()); break;
				case Compare::Result16:	m.test(g_res.r16(), g_res.r16()); break;
				default:				m.test(g_res, g_res); break;
				}
				static constexpr x86::CondCode codes[] = {x86::CondCode::kO, x86::CondCode::kO, x86::CondCode::kA,
					x86::CondCode::kBE, x86::CondCode::kAE, x86::CondCode::kB, x86::CondCode::kNE, x86::CondCode::kE,
					x86::CondCode::kNO, x86::CondCode::kO, x86::CondCode::kNS, x86::CondCode::kS, x86::CondCode::kGE,
					x86::CondCode::kL, x86::CondCode::kG, x86::CondCode::kLE};
				m.j(codes[_condition], _to);
				return;
			}

			const auto carry = [this] { m.test(cpu32(&m68ki_cpu_core::c_flag), 0x100); };
			const auto notZero = [this] { m.cmp(cpu32(&m68ki_cpu_core::not_z_flag), 0); };
			const auto less = [this]
			{
				m.mov(x86::r8d, cpu32(&m68ki_cpu_core::n_flag));
				m.xor_(x86::r8d, cpu32(&m68ki_cpu_core::v_flag));
				m.test(x86::r8d, 0x80);
			};
			switch(_condition)
			{
			case 0x2:	// HI
				{
					const auto no = m.newLabel();
					carry();
					m.jnz(no);
					notZero();
					m.jne(_to);
					m.bind(no);
				}
				break;
			case 0x3:	carry(); m.jnz(_to); notZero(); m.je(_to); break;	// LS
			case 0x4:	carry(); m.jz(_to); break;							// CC
			case 0x5:	carry(); m.jnz(_to); break;							// CS
			case 0x6:	notZero(); m.jne(_to); break;						// NE
			case 0x7:	notZero(); m.je(_to); break;						// EQ
			case 0x8:	m.test(cpu32(&m68ki_cpu_core::v_flag), 0x80); m.jz(_to); break;		// VC
			case 0x9:	m.test(cpu32(&m68ki_cpu_core::v_flag), 0x80); m.jnz(_to); break;	// VS
			case 0xa:	m.test(cpu32(&m68ki_cpu_core::n_flag), 0x80); m.jz(_to); break;		// PL
			case 0xb:	m.test(cpu32(&m68ki_cpu_core::n_flag), 0x80); m.jnz(_to); break;	// MI
			case 0xc:	less(); m.jz(_to); break;							// GE
			case 0xd:	less(); m.jnz(_to); break;							// LT
			case 0xe:	// GT
				{
					const auto no = m.newLabel();
					less();
					m.jnz(no);
					notZero();
					m.jne(_to);
					m.bind(no);
				}
				break;
			default:	less(); m.jnz(_to); notZero(); m.je(_to); break;	// LE
			}
		}

		// ------------------------------------------------------------------ instructions

		void push(const x86::Gpd& _value)
		{
			m.mov(g_address, reg32(15));
			m.sub(g_address, 4);
			store(checked(4, true), _value, 4);
			m.mov(reg32(15), g_address);
		}

		void emit(const Op& _op)
		{
			switch(_op.kind)
			{
			case Kind::Move:	emitMove(_op); break;
			case Kind::MoveA:
				read(g_src, _op.src, _op.size, _op.size == 2);
				changeNow();
				m.mov(reg32(8 + _op.dst.reg), g_src);
				break;
			case Kind::Add:
			case Kind::Sub:
			case Kind::Cmp:
			case Kind::And:
			case Kind::Or:
			case Kind::Eor:
			case Kind::AddX:
			case Kind::SubX:	emitAlu(_op); break;
			case Kind::Neg:
			case Kind::NegX:
				m.xor_(g_dst, g_dst);
				m.mov(g_src, reg32(_op.dst.reg));
				arithmetic(_op.kind == Kind::Neg ? Kind::Sub : Kind::SubX, _op.live);
				m.mov(reg32(_op.dst.reg), g_res);
				break;
			case Kind::Not:
				m.mov(g_res, reg32(_op.dst.reg));
				m.not_(g_res);
				m.mov(reg32(_op.dst.reg), g_res);
				setLogicFlags(_op.live, 4);
				break;
			case Kind::Clr:
				if(_op.dst.mode == EaMode::D)
				{
					m.mov(regSized(_op.dst.reg, _op.size), 0);
				}
				else
				{
					auto mem = memory(_op.dst, _op.size, true);
					mem.setSize(_op.size);
					m.mov(mem, 0);
					changeNow();
				}
				m.xor_(g_res, g_res);
				if(_op.live & FlagN)
					m.mov(cpu32(&m68ki_cpu_core::n_flag), 0);
				if(_op.live & FlagZ)
					m.mov(cpu32(&m68ki_cpu_core::not_z_flag), 0);
				clearVC(_op.live);
				m_compare = Compare::Result32;
				break;
			case Kind::Tst:
				read(g_res, _op.src, _op.size);
				changeNow();
				setLogicFlags(_op.live, _op.size);
				break;
			case Kind::Lea:
				if(_op.src.mode == EaMode::Absolute)
				{
					m.mov(reg32(8 + _op.dst.reg), _op.src.value);
					break;
				}
				address(g_address, _op.src, 4);
				m.mov(reg32(8 + _op.dst.reg), g_address);
				break;
			case Kind::Pea:
				address(g_src, _op.src, 4);
				push(g_src);
				break;
			case Kind::Swap:
				m.mov(g_res, reg32(_op.dst.reg));
				m.rol(g_res, 16);
				m.mov(reg32(_op.dst.reg), g_res);
				setLogicFlags(_op.live, 4);
				break;
			case Kind::ExtW:
				m.movsx(g_res, regSized(_op.dst.reg, 1));
				m.movzx(g_res, g_res.r16());
				m.mov(regSized(_op.dst.reg, 2), g_res.r16());
				setLogicFlags(_op.live, 2);
				break;
			case Kind::ExtL:
			case Kind::ExtB:
				m.movsx(g_res, regSized(_op.dst.reg, _op.kind == Kind::ExtL ? 2 : 1));
				m.mov(reg32(_op.dst.reg), g_res);
				setLogicFlags(_op.live, 4);
				break;
			case Kind::Asl:
			case Kind::Asr:
			case Kind::Lsl:
			case Kind::Lsr:		emitShift(_op); break;
			case Kind::Mul16:
				read(g_src, _op.src, 2, _op.isSigned);
				changeNow();
				if(_op.isSigned)
					m.movsx(g_res, regSized(_op.dst.reg, 2));
				else
					m.movzx(g_res, regSized(_op.dst.reg, 2));
				m.imul(g_res, g_src);
				m.mov(reg32(_op.dst.reg), g_res);
				setLogicFlags(_op.live, 4);
				break;
			case Kind::Mul32:
				read(g_src, _op.src, 4);
				changeNow();
				m.xor_(x86::r9d, x86::r9d);
				if(_op.isSigned)
				{
					m.mov(g_res, reg32(_op.dst.reg));
					m.imul(g_res, g_src);
				}
				else
				{
					m.mov(x86::eax, reg32(_op.dst.reg));
					m.mul(g_src);
					m.mov(g_res, x86::eax);
				}
				m.seto(x86::r9b);
				m.shl(x86::r9d, 7);
				m.mov(reg32(_op.dst.reg), g_res);
				setNZ(_op.live, 4);
				if(_op.live & FlagV)
					setFlag(&m68ki_cpu_core::v_flag, x86::r9d);
				if(_op.live & FlagC)
					m.mov(cpu32(&m68ki_cpu_core::c_flag), 0);
				m_compare = Compare::None;
				break;
			case Kind::BitTest:
			case Kind::BitChange:
			case Kind::BitClear:
			case Kind::BitSet:	emitBit(_op); break;
			case Kind::Scc:
				{
					const auto done = m.newLabel();
					m.mov(x86::ecx, 0xff);
					if(_op.condition > 1)
						jumpIf(_op.condition, done);
					if(_op.condition)
						m.xor_(x86::ecx, x86::ecx);
					m.bind(done);
					m.mov(regSized(_op.dst.reg, 1), x86::cl);
				}
				break;
			case Kind::Bcc:
				m_taken.push_back({m.newLabel(), &_op, m_elapsed + _op.cyclesTaken, m_count + 1});
				jumpIf(_op.condition, m_taken.back().label);
				break;
			case Kind::Bra:
				end(_op);
				jumpTo(_op.target);
				break;
			case Kind::Bsr:
				m.mov(g_src, _op.next);
				push(g_src);
				end(_op);
				jumpTo(_op.target);
				break;
			case Kind::Jmp:
			case Kind::Jsr:
				if(_op.src.mode != EaMode::Absolute)
				{
					address(g_dst, _op.src, 4);
					if(_op.kind == Kind::Jmp)
					{
						// The interpreter has a special case for a jump to itself
						m.cmp(g_dst, _op.pc);
						m.je(leave());
					}
				}
				if(_op.kind == Kind::Jsr)
				{
					m.mov(g_src, _op.next);
					push(g_src);
				}
				end(_op);
				if(_op.src.mode == EaMode::Absolute)
				{
					jumpTo(_op.src.value);
					break;
				}
				m.mov(x86::eax, g_dst);
				jumpDynamic();
				break;
			case Kind::Rts:
				m.mov(g_address, reg32(15));
				load(g_src, checked(4, false), 4);
				m.add(reg32(15), 4);
				end(_op);
				m.mov(x86::eax, g_src);
				jumpDynamic();
				break;
			case Kind::Link:
				m.mov(g_src, reg32(8 + _op.dst.reg));
				push(g_src);
				m.mov(reg32(8 + _op.dst.reg), g_address);
				if(_op.src.value)
					m.add(reg32(15), static_cast<int32_t>(_op.src.value));
				break;
			case Kind::Unlk:
				m.mov(g_address, reg32(8 + _op.dst.reg));
				load(g_src, checked(4, false), 4);
				m.add(g_address, 4);
				m.mov(reg32(15), g_address);
				m.mov(reg32(8 + _op.dst.reg), g_src);
				break;
			case Kind::MovemLoad:
			case Kind::MovemStore:	emitMovem(_op); break;
			case Kind::Nop:
				break;
			}
		}

		void end(const Op& _op) { settle(m_elapsed + _op.cycles, m_count + 1, _op, _op.cycles); }

		void emitMove(const Op& _op)
		{
			if(_op.dst.mode == EaMode::D && _op.src.mode == EaMode::Immediate && _op.size == 4)
			{
				const auto value = _op.src.value;
				m.mov(reg32(_op.dst.reg), value);
				if(_op.live & FlagZ)
					m.mov(cpu32(&m68ki_cpu_core::not_z_flag), value);
				if(_op.live & FlagN)
					m.mov(cpu32(&m68ki_cpu_core::n_flag), value >> 24);
				clearVC(_op.live);
				m_compare = Compare::None;
				return;
			}
			read(g_res, _op.src, _op.size);
			if(_op.dst.mode == EaMode::D)
			{
				if(_op.size == 4)
					m.mov(reg32(_op.dst.reg), g_res);
				else if(_op.size == 2)
					m.mov(regSized(_op.dst.reg, 2), g_res.r16());
				else
					m.mov(regSized(_op.dst.reg, 1), g_res.r8());
			}
			else
			{
				store(memory(_op.dst, _op.size, true), g_res, _op.size);
			}
			changeNow();
			setLogicFlags(_op.live, _op.size);
		}

		void emitAlu(const Op& _op)
		{
			const bool isMemory = _op.dst.isMemory();
			read(g_src, _op.src, 4);
			x86::Mem mem;
			const auto dst = reg32(_op.dst.reg + (_op.dst.mode == EaMode::A ? 8 : 0));
			if(isMemory)
			{
				mem = memory(_op.dst, 4, true);
				load(g_dst, mem, 4);
			}
			else if(_op.dst.mode == EaMode::A && _op.kind != Kind::Cmp)
			{
				changeNow();
				if(_op.kind == Kind::Add)
					m.add(dst, g_src);
				else
					m.sub(dst, g_src);
				return;
			}
			else
			{
				m.mov(g_dst, dst);
			}
			changeNow();
			const auto write = [&]
			{
				if(isMemory)
					store(mem, g_res, 4);
				else
					m.mov(dst, g_res);
			};
			switch(_op.kind)
			{
			case Kind::And:
			case Kind::Or:
			case Kind::Eor:
				m.mov(g_res, g_dst);
				if(_op.kind == Kind::And)
					m.and_(g_res, g_src);
				else if(_op.kind == Kind::Or)
					m.or_(g_res, g_src);
				else
					m.xor_(g_res, g_src);
				write();
				setLogicFlags(_op.live, 4);
				break;
			default:
				arithmetic(_op.kind, _op.live);
				if(_op.kind != Kind::Cmp)
					write();
				break;
			}
		}

		void emitShift(const Op& _op)
		{
			const bool left = _op.kind == Kind::Asl || _op.kind == Kind::Lsl;
			const bool withSign = _op.kind == Kind::Asr;
			const auto value = reg32(_op.dst.reg);
			const bool carry = (_op.live & (FlagC | FlagX)) != 0;

			if(_op.src.mode == EaMode::Immediate)
			{
				const auto count = _op.src.value;
				m.mov(g_res, value);
				if(carry)
				{
					// the last bit shifted out in bit 8
					m.mov(x86::r9d, g_res);
					if(left)
						m.shr(x86::r9d, 24 - count);
					else
						m.shl(x86::r9d, 9 - count);
				}
				if(left)
					m.shl(g_res, count);
				else if(withSign)
					m.sar(g_res, count);
				else
					m.shr(g_res, count);
				if(_op.live & FlagX)
					setFlag(&m68ki_cpu_core::x_flag, x86::r9d);
			}
			else
			{
				// 0 to 63, for which 64 bits have room for the bit shifted out last
				const auto wide = g_res.r64();
				if(withSign)
					m.movsxd(wide, value);
				else
					m.mov(g_res, value);
				m.mov(x86::ecx, reg32(_op.src.reg));
				m.and_(x86::ecx, 63);
				if(left)
				{
					m.shl(wide, x86::cl);
					m.mov(x86::r9, wide);
					m.shr(x86::r9, 24);
				}
				else
				{
					m.add(wide, wide);
					if(withSign)
						m.sar(wide, x86::cl);
					else
						m.shr(wide, x86::cl);
					m.mov(x86::r9, wide);
					m.shl(x86::r9, 8);
					if(withSign)
						m.sar(wide, 1);
					else
						m.shr(wide, 1);
				}
				m.mov(g_res, g_res);
				m.and_(x86::r9d, 0x100);
				if(_op.live & FlagX)
				{
					const auto none = m.newLabel();
					m.test(x86::ecx, x86::ecx);
					m.jz(none);
					setFlag(&m68ki_cpu_core::x_flag, x86::r9d);
					m.bind(none);
				}
			}
			m.mov(value, g_res);
			setNZ(_op.live, 4);
			if(_op.live & FlagC)
				setFlag(&m68ki_cpu_core::c_flag, x86::r9d);
			if(_op.live & FlagV)
				m.mov(cpu32(&m68ki_cpu_core::v_flag), 0);
			m_compare = Compare::None;
		}

		void emitBit(const Op& _op)
		{
			const bool isMemory = _op.dst.isMemory();
			const bool changes = _op.kind != Kind::BitTest;
			const uint32_t bits = isMemory ? 7 : 31;
			x86::Mem mem;
			if(isMemory)
			{
				mem = memory(_op.dst, 1, changes);
				load(g_dst, mem, 1);
				changeNow();
			}
			else
			{
				m.mov(g_dst, reg32(_op.dst.reg));
			}
			if(_op.src.mode == EaMode::Immediate)
			{
				m.mov(g_src, 1u << (_op.src.value & bits));
			}
			else
			{
				m.mov(x86::r8d, reg32(_op.src.reg));
				m.and_(x86::r8d, bits);
				m.xor_(g_src, g_src);
				m.bts(g_src, x86::r8d);
			}
			if(_op.live & FlagZ)
			{
				m.mov(g_res, g_dst);
				m.and_(g_res, g_src);
				setFlag(&m68ki_cpu_core::not_z_flag, g_res);
			}
			m_compare = Compare::None;
			if(!changes)
				return;
			if(_op.kind == Kind::BitChange)
			{
				m.xor_(g_dst, g_src);
			}
			else
			{
				m.or_(g_dst, g_src);
				if(_op.kind == Kind::BitClear)
					m.xor_(g_dst, g_src);
			}
			if(isMemory)
				store(mem, g_dst, 1);
			else
				m.mov(reg32(_op.dst.reg), g_dst);
		}

		void emitMovem(const Op& _op)
		{
			const bool toMemory = _op.kind == Kind::MovemStore;
			uint32_t count = 0;
			for(uint32_t i = 0; i < 16; ++i)
				count += (_op.registers >> i) & 1;
			address(g_address, _op.src, 4);
			auto mem = checked(count * 4, toMemory);
			mem.setSize(4);
			for(uint32_t i = 0; i < 16; ++i)
			{
				if(!((_op.registers >> i) & 1))
					continue;
				if(toMemory)
				{
					m.mov(x86::r8d, reg32(i));
					m.bswap(x86::r8d);
					m.mov(mem, x86::r8d);
				}
				else
				{
					m.mov(x86::r8d, mem);
					m.bswap(x86::r8d);
					m.mov(reg32(i), x86::r8d);
				}
				mem.addOffset(4);
			}
		}

		struct Leave
		{
			Label label;
			uint32_t pc;
			uint32_t elapsed;
			uint32_t count;
		};
		struct Taken
		{
			Label label;
			const Op* op;
			uint32_t elapsed;
			uint32_t count;
		};
		struct Unlinked
		{
			Label location;		// holds the address the jump goes to
			Label stub;			// where it goes while the block that starts at pc is not known
			uint32_t pc;
		};
		struct Pending
		{
			uint32_t reg;
			int32_t delta;
		};

		x86::Assembler m;
		Section* m_cold = nullptr;
		const std::vector<Page>& m_pages;
		void* const m_exit;
		const Label m_dynamic;
		bool m_dynamicUsed = false;
		Label m_leave;
		bool m_leaveUsed = false;
		std::vector<Leave> m_leaves;
		std::vector<Taken> m_taken;
		std::vector<Unlinked> m_unlinked;
		std::array<Pending, 2> m_pending{};
		uint32_t m_pendingCount = 0;
		uint32_t m_elapsed = 0;
		uint32_t m_count = 0;
		Compare m_compare = Compare::None;
		Error m_error = kErrorOk;
	};

	bool CpuJit::isSupported() { return true; }

	CpuJit::CpuJit(const std::vector<Window>& _windows)
		: m_state(std::make_unique<md_cpu_jit>())
		, m_pages(0x10000)
		, m_memory(std::make_unique<Memory>())
		, m_heat(g_heatCount)
	{
		// Pointers into m_ram's vectors are kept, so it must not grow anymore once there are any
		for(const auto& window : _windows)
		{
			const auto known = std::any_of(m_ram.begin(), m_ram.end(), [&](const Ram& _ram) { return _ram.data == window.data; });
			if(known)
				continue;
			Ram ram;
			ram.data = window.data;
			ram.size = window.size;
			ram.lines.resize((window.size >> g_lineShift) + 1);
			ram.pages.resize((ram.lines.size() + Ram::LinesPerPage - 1) / Ram::LinesPerPage);
			m_ram.push_back(std::move(ram));
		}
		for(const auto& window : _windows)
		{
			const auto ram = std::find_if(m_ram.begin(), m_ram.end(), [&](const Ram& _ram) { return _ram.data == window.data; });
			for(uint32_t offset = 0; offset < window.size; offset += 0x10000)
			{
				auto& page = m_pages[(window.begin + offset) >> 16];
				page.data = window.data - window.begin;
				page.lines = ram->lines.data() - (window.begin >> g_lineShift);
			}
		}

		auto& state = *m_state;
		state = {};
		state.owner = this;
		state.pages = m_pages.data();
		const auto add = [this](void (*_emit)(x86::Assembler&)) -> void*
		{
			CodeHolder code;
			if(code.init(Environment::host()) != kErrorOk)
				return nullptr;
			x86::Assembler a(&code);
			_emit(a);
			return m_memory->add(code);
		};
		auto* const enter = add(&Compiler::emitEnter);
		m_memory->exit = add(&Compiler::emitExit);
		m_memory->keep();
		std::memcpy(&state.enter, &enter, sizeof(enter));
		flush();
		m_statistics.flushes = 0;
	}

	CpuJit::~CpuJit() = default;

	md_cpu_jit* CpuJit::state()
	{
		return m_state->enter && m_memory->exit ? m_state.get() : nullptr;
	}

	void CpuJit::flush()
	{
		++m_statistics.flushes;
		m_blocks.clear();
		m_memory->clear();
		m_state->link = nullptr;
		for(auto& lookup : m_state->lookup)
			lookup = {nullptr, g_noPc, 0};
		for(auto& ram : m_ram)
		{
			std::fill(ram.lines.begin(), ram.lines.end(), uint8_t{0});
			for(auto& page : ram.pages)
				if(page)
					for(auto& blocks : *page)
						blocks.clear();
		}
	}

	void* CpuJit::miss(m68ki_cpu_core& _cpu, const uint32_t _pc)
	{
		if(_pc & 1)
			return nullptr;
		auto& lookup = m_state->lookup[MD_CPU_JIT_LOOKUP_INDEX(_pc)];
		if(const auto it = m_blocks.find(_pc); it != m_blocks.end())
		{
			lookup = {it->second->entry, _pc, 0};
			return lookup.entry;
		}

		const auto* const data = m_pages[_pc >> 16].data;
		if(!data)
			return nullptr;
		auto& heat = m_heat[(_pc >> 1) & (g_heatCount - 1)];
		if(heat < m_threshold)
		{
			++heat;
			return nullptr;
		}
		if(m_threshold)
		{
			if(m_credit < g_blockCost)
				return nullptr;
			m_credit -= g_blockCost;
		}

		if(m_memory->left() < g_maxBlockCode)
			flush();

		const auto* const code = data + _pc;
		uint32_t ram = 0;
		while(code < m_ram[ram].data || code >= m_ram[ram].data + m_ram[ram].size)
			++ram;
		auto block = std::make_unique<Block>();
		block->pc = _pc;
		block->ram = ram;
		block->begin = static_cast<uint32_t>(code - m_ram[ram].data);

		Decoder decoder(_pc, code, m_ram[ram].size - block->begin, _cpu.cyc_instruction);
		// An instruction that is not known counts, too: another one may take its place
		block->end = std::min(m_ram[ram].size, block->begin + decoder.pc() - _pc
			+ (decoder.endsOnUnknown() ? g_maxInstructionSize : 0));
		if(!decoder.ops().empty())
		{
			CodeHolder holder;
			if(holder.init(Environment::host()) == kErrorOk)
			{
				Compiler compiler(holder, m_pages, m_memory->exit);
				if(compiler.compile(decoder) == kErrorOk)
					block->entry = m_memory->add(holder);
			}
			if(!block->entry)
				++m_statistics.failed;
			++m_statistics.blocks;
			m_statistics.instructions += decoder.ops().size();
		}

		auto& target = m_ram[ram];
		// A write of 4 bytes is only looked up by its first one
		for(auto line = (block->begin < 3 ? 0 : block->begin - 3) >> g_lineShift; line <= (block->end - 1) >> g_lineShift; ++line)
		{
			target.blocksForInsert(line).push_back(block.get());
			target.lines[line] = 1;
		}
		lookup = {block->entry, _pc, 0};
		auto* const entry = block->entry;
		m_blocks.emplace(_pc, std::move(block));
		return entry;
	}

	void CpuJit::link(void* _entry, const uint32_t _pc)
	{
		const auto it = m_blocks.find(_pc);
		if(it == m_blocks.end())
			return;
		auto* const location = m_state->link;
		it->second->links.push_back({location, m_memory->exchangePointer(location, _entry)});
	}

	void CpuJit::remove(Block& _block)
	{
		for(auto i = _block.links.rbegin(); i != _block.links.rend(); ++i)
			m_memory->exchangePointer(i->location, i->unlinked);
		auto& lookup = m_state->lookup[MD_CPU_JIT_LOOKUP_INDEX(_block.pc)];
		if(lookup.pc == _block.pc)
			lookup = {nullptr, g_noPc, 0};
		auto& ram = m_ram[_block.ram];
		for(auto line = (_block.begin < 3 ? 0 : _block.begin - 3) >> g_lineShift; line <= (_block.end - 1) >> g_lineShift; ++line)
		{
			auto& blocks = ram.blocksForLine(line);
			blocks.erase(std::find(blocks.begin(), blocks.end(), &_block));
			if(blocks.empty())
				ram.lines[line] = 0;
		}
	}

	void CpuJit::invalidate(Ram& _ram, const uint32_t _offset, const uint32_t _size)
	{
		for(auto line = _offset >> g_lineShift; line <= (_offset + _size - 1) >> g_lineShift; ++line)
		{
			if(!_ram.lines[line])
				continue;
			auto& blocks = _ram.blocksForLine(line);
			for(size_t i = 0; i < blocks.size();)
			{
				auto& block = *blocks[i];
				if(block.begin >= _offset + _size || block.end <= _offset)
				{
					++i;
					continue;
				}
				// takes it out of the list
				remove(block);
				m_blocks.erase(block.pc);
				++m_statistics.invalidated;
			}
		}
	}
#else
	class CpuJit::Memory {};

	bool CpuJit::isSupported() { return false; }
	CpuJit::CpuJit(const std::vector<Window>&) {}
	CpuJit::~CpuJit() = default;
	md_cpu_jit* CpuJit::state() { return nullptr; }
	void* CpuJit::miss(m68ki_cpu_core&, uint32_t) { return nullptr; }
	void CpuJit::link(void*, uint32_t) {}
	void CpuJit::invalidate(Ram&, uint32_t, uint32_t) {}
	void CpuJit::remove(Block&) {}
	void CpuJit::flush() {}
#endif
}

extern "C"
{
	void* md_cpu_jit_miss(md_cpu_jit* const _jit, m68ki_cpu_core* const _cpu, const uint32_t _pc)
	{
		return static_cast<md::CpuJit*>(_jit->owner)->miss(*_cpu, _pc);
	}
	void md_cpu_jit_link(md_cpu_jit* const _jit, void* const _entry, const uint32_t _pc)
	{
		static_cast<md::CpuJit*>(_jit->owner)->link(_entry, _pc);
	}
}
