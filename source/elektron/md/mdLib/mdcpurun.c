#include "mdcpurun.h"

#include "mc68k/Musashi/m68kcpu.h"
#include "mc68k/Musashi/m68kops.h"

#define MD_IDLE_SELF_BRANCH 0x60fe

static inline uint32_t interpretOne(m68ki_cpu_core* const m68ki_cpu)
{
	/* m68k_execute_one without what is known not to happen */
	SET_CYCLES(1);
	m68ki_cpu->m68ki_initial_cycles = 1;
	REG_PPC = REG_PC;
	REG_IR = m68ki_read_imm_16(m68ki_cpu);
	m68ki_instruction_jump_table[REG_IR](m68ki_cpu);
	USE_CYCLES(CYC_INSTRUCTION[REG_IR]);
	REG_PPC = REG_PC;
	return (uint32_t)(m68ki_cpu->m68ki_initial_cycles - GET_CYCLES());
}

void md_cpu_execute_run(m68ki_cpu_core* const m68ki_cpu, md_cpu_run* const run)
{
	uint64_t elapsed = 0;
	uint64_t instructions = 0;
	uint32_t cycles;
	md_cpu_jit* const jit = run->jit;
	/* A block of generated code can start here. Counting every instruction would generate code for each */
	int block_start = 1;

	do
	{
		run->elapsed = elapsed;

		if(CPU_INT_LEVEL > FLAG_INT_MASK || (m68ki_cpu->nmi_pending | CPU_STOPPED | RESET_CYCLES))
		{
			/* an interrupt to take or no instruction to execute */
			cycles = (uint32_t)m68k_execute_one(m68ki_cpu);
			block_start = 1;
		}
		else
		{
			uint32_t pc;

			if(jit)
			{
				const md_cpu_jit_lookup* known = &jit->lookup[MD_CPU_JIT_LOOKUP_INDEX(REG_PC)];
				void* entry = known->pc == REG_PC ? known->entry
					: block_start ? md_cpu_jit_miss(jit, m68ki_cpu, REG_PC) : 0;

				if(entry)
				{
					const uint64_t before = instructions;

					jit->elapsed = elapsed;
					jit->instructions = instructions;
					jit->limit = run->limit;
					for(;;)
					{
						jit->enter(jit, m68ki_cpu, entry);
						if(jit->reason != MD_CPU_JIT_UNLINKED || jit->elapsed >= jit->limit)
							break;
						known = &jit->lookup[MD_CPU_JIT_LOOKUP_INDEX(REG_PC)];
						entry = known->pc == REG_PC ? known->entry : md_cpu_jit_miss(jit, m68ki_cpu, REG_PC);
						if(!entry)
							break;
						if(jit->link)
							md_cpu_jit_link(jit, entry, REG_PC);
					}
					elapsed = jit->elapsed;
					instructions = jit->instructions;
					if(instructions != before)
					{
						REG_IR = jit->last_ir;
						REG_PPC = REG_PC;
						cycles = jit->last_cycles;
						if(elapsed >= run->limit)
							break;
					}
					run->elapsed = elapsed;
				}
			}

			pc = REG_PC;
			cycles = interpretOne(m68ki_cpu);
			/* not simply the next instruction, or the one behind an instruction that generated code left to us */
			block_start = REG_PC - pc - 2 > 8 || (jit && instructions && instructions == jit->instructions);
		}

		++instructions;
		elapsed += cycles;
	}
	while(REG_IR != MD_IDLE_SELF_BRANCH && elapsed < run->limit);

	run->ended_on_idle = REG_IR == MD_IDLE_SELF_BRANCH;
	run->elapsed = elapsed;
	run->instructions = instructions;
	run->last_cycles = cycles;
}
