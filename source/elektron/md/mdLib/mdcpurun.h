#pragma once

#include <stdint.h>

#include "mdcpujit.h"

#ifdef __cplusplus
extern "C" {
#endif

struct m68ki_cpu_core_;

/*	A run of ColdFire instructions, for what m68k_execute_run of the CPU core is for as well. The host's counters are
	not kept up to date by every instruction here: a host callback that needs them adds what has elapsed itself.
*/
typedef struct md_cpu_run_
{
	/* The cycles after which no further instruction starts. A host callback sets it to 0 to end the run after the
	   instruction that called it */
	uint64_t limit;
	/* While an instruction executes: the cycles of the instructions before it. Then: those of the whole run */
	uint64_t elapsed;
	uint64_t instructions;
	uint32_t last_cycles;	/* of the last instruction */
	uint32_t ended_on_idle;	/* the last instruction was the idle loop's self-branch, BRA.B -2 */
	md_cpu_jit* jit;		/* runs what it can in place of the interpreter, may be null */
} md_cpu_run;

void md_cpu_execute_run(struct m68ki_cpu_core_* m68ki_cpu, md_cpu_run* run);

#ifdef __cplusplus
}
#endif
