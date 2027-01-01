#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct m68ki_cpu_core_;

/*	What generated code and md_cpu_execute_run share. Generated code runs whole blocks of ColdFire instructions that touch
	nothing but registers and plain RAM. It returns before any instruction that it cannot run itself, with the CPU in the
	state in which the interpreter would start that instruction.
*/
enum
{
	MD_CPU_JIT_LIMIT,		/* the next block might start an instruction at or after the limit */
	MD_CPU_JIT_INTERPRET,	/* the next instruction needs the interpreter */
	MD_CPU_JIT_UNLINKED		/* no code is known for the next instruction yet */
};

typedef struct md_cpu_jit_lookup_
{
	void* entry;	/* null: known not to be worth generating code for */
	uint32_t pc;
	uint32_t pad;
} md_cpu_jit_lookup;

#define MD_CPU_JIT_LOOKUP_COUNT 4096
#define MD_CPU_JIT_LOOKUP_INDEX(PC) (((PC) >> 1) & (MD_CPU_JIT_LOOKUP_COUNT - 1))

typedef struct md_cpu_jit_
{
	uint64_t elapsed;
	uint64_t limit;
	uint64_t instructions;
	void* link;				/* MD_CPU_JIT_UNLINKED: the jump that could go to the next block directly, or null */
	uint32_t last_ir;		/* the last instruction executed and its cycles */
	uint32_t last_cycles;
	void (*enter)(struct md_cpu_jit_* jit, struct m68ki_cpu_core_* cpu, void* entry);
	const void* pages;
	void* owner;
	md_cpu_jit_lookup lookup[MD_CPU_JIT_LOOKUP_COUNT];
	uint32_t reason;
} md_cpu_jit;

/*	No code is known for the instruction at pc, where a block starts. Returns code for it if it has been reached often
	enough to be worth generating.
*/
void* md_cpu_jit_miss(md_cpu_jit* jit, struct m68ki_cpu_core_* cpu, uint32_t pc);
/*	Makes the jump the generated code has just left by lead directly to the block at pc. */
void md_cpu_jit_link(md_cpu_jit* jit, void* entry, uint32_t pc);

#ifdef __cplusplus
}

#include <array>
#include <cstddef>
#include <memory>
#include <unordered_map>
#include <vector>

namespace md
{
	// Generates x86-64 code for the ColdFire instructions the firmware runs most. The interpreter executes everything
	// else, in particular each access outside plain RAM, so an access has the same effects at the same time in both.
	class CpuJit
	{
	public:
		// A window of plain RAM. Windows on the same memory are aliases of each other.
		struct Window
		{
			uint32_t begin = 0;
			uint8_t* data = nullptr;
			uint32_t size = 0;
		};

		static bool isSupported();

		explicit CpuJit(const std::vector<Window>& _windows);
		~CpuJit();
		CpuJit(const CpuJit&) = delete;
		CpuJit& operator = (const CpuJit&) = delete;

		md_cpu_jit* state();

		// To be called after RAM has been written by anything but generated code
		void onWrite(const uint8_t* _data, const uint32_t _size)
		{
			for(auto& ram : m_ram)
			{
				const auto offset = reinterpret_cast<uintptr_t>(_data) - reinterpret_cast<uintptr_t>(ram.data);
				if(offset >= ram.size)
					continue;
				const auto remaining = ram.size - static_cast<uint32_t>(offset);
				const auto size = _size < remaining ? _size : remaining;
				if(size && (size > (1u << g_lineShift) || ram.lines[offset >> g_lineShift]
					|| ram.lines[(offset + size - 1) >> g_lineShift]))
					invalidate(ram, static_cast<uint32_t>(offset), size);
				return;
			}
		}

		struct Statistics
		{
			uint64_t blocks = 0;
			uint64_t instructions = 0;
			uint64_t invalidated = 0;
			uint64_t flushes = 0;
			uint64_t failed = 0;	// blocks that no code could be generated for
		};
		const Statistics& statistics() const { return m_statistics; }

		// To be called with the cycles the CPU has run. Generating code is paid for with them, so when the firmware enters
		// hundreds of new blocks at once, the work is spread over time instead of ending up in one audio block. The
		// interpreter runs the blocks that have to wait.
		void addCredit(const uint64_t _cycles)
		{
			m_credit = _cycles < g_maxCredit - m_credit ? m_credit + static_cast<uint32_t>(_cycles) : g_maxCredit;
		}

		// How often a block has to be reached before code is generated for it. 0 generates it at once, credit or not
		void setThreshold(const uint32_t _threshold) { m_threshold = _threshold; }

		static constexpr uint32_t g_lineShift = 4;
		static constexpr uint32_t g_blockCost = 4000;	// cycles, a tenth of a millisecond
		static constexpr uint32_t g_maxCredit = 40 * g_blockCost;

	private:
		friend void* ::md_cpu_jit_miss(md_cpu_jit*, m68ki_cpu_core_*, uint32_t);
		friend void ::md_cpu_jit_link(md_cpu_jit*, void*, uint32_t);

		struct Page;
		struct Block;
		struct Ram
		{
			uint8_t* data = nullptr;
			uint32_t size = 0;
			std::vector<uint8_t> lines;		// not zero: a write to the line may change translated code
			// Only translated regions need reverse links. Keep pages across flushes
			// so recompiling the same code can reuse their vector capacities.
			static constexpr size_t LinesPerPage = 64;
			using BlockList = std::vector<Block*>;
			using BlockPage = std::array<BlockList, LinesPerPage>;
			std::vector<std::unique_ptr<BlockPage>> pages;

			BlockList& blocksForInsert(const size_t _line)
			{
				auto& page = pages[_line / LinesPerPage];
				if(!page)
					page = std::make_unique<BlockPage>();
				return (*page)[_line % LinesPerPage];
			}

			// Only for lines which already have translated code.
			BlockList& blocksForLine(const size_t _line)
			{
				return (*pages[_line / LinesPerPage])[_line % LinesPerPage];
			}
		};
		class Memory;
		class Compiler;

		void* miss(m68ki_cpu_core_& _cpu, uint32_t _pc);
		void link(void* _entry, uint32_t _pc);
		void invalidate(Ram& _ram, uint32_t _offset, uint32_t _size);
		void remove(Block& _block);
		void flush();

		std::unique_ptr<md_cpu_jit> m_state;
		std::vector<Ram> m_ram;
		std::vector<Page> m_pages;
		std::unordered_map<uint32_t, std::unique_ptr<Block>> m_blocks;	// by address of the first instruction
		std::unique_ptr<Memory> m_memory;
		std::vector<uint8_t> m_heat;
		uint32_t m_threshold = 32;
		uint32_t m_credit = g_maxCredit;
		Statistics m_statistics;
	};
}
#endif
