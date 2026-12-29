#include "mdcpurun.h"

#include "mc68k/Musashi/m68kcpu.h"
#include "mc68k/Musashi/m68kops.h"

#define MD_IDLE_SELF_BRANCH 0x60fe

void md_cpu_execute_run(m68ki_cpu_core* const m68ki_cpu, md_cpu_run* const run)
{
	uint64_t elapsed = 0;
	uint64_t instructions = 0;
	uint32_t cycles;

	do
	{
		run->elapsed = elapsed;

		if(CPU_INT_LEVEL > FLAG_INT_MASK || (m68ki_cpu->nmi_pending | CPU_STOPPED | RESET_CYCLES))
		{
			/* an interrupt to take or no instruction to execute */
			cycles = (uint32_t)m68k_execute_one(m68ki_cpu);
		}
		else
		{
			/* m68k_execute_one without what is known not to happen */
			SET_CYCLES(1);
			m68ki_cpu->m68ki_initial_cycles = 1;
			REG_PPC = REG_PC;
			REG_IR = m68ki_read_imm_16(m68ki_cpu);
			m68ki_instruction_jump_table[REG_IR](m68ki_cpu);
			USE_CYCLES(CYC_INSTRUCTION[REG_IR]);
			REG_PPC = REG_PC;
			cycles = (uint32_t)(m68ki_cpu->m68ki_initial_cycles - GET_CYCLES());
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
