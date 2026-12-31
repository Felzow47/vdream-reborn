// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "cpu.h"

static CPU_t this;

#define Bus_Load Bus_LoadFast

#define IDLE_MAX 1024
#define IDLE_WRITES 96
#ifndef IDLE_WAIT
#define IDLE_WAIT 2000 /* cycles without looking, after some that were no idle loop */
#endif

static struct
{
	uint16_t r[8]; /* the registers when the loop started */
	uint8_t sb;
	bool recording, active;
	uint32_t length; /* instructions in the loop */
	uint32_t pos;	 /* how many of them the current turn has done */
	uint32_t writes; /* RAM words changed since the start, with what they held before */
	int32_t wait;	 /* cycles to go before looking for a loop again */
	uint8_t cycles[IDLE_MAX];
	struct
	{
		uint16_t addr, old;
	} write[IDLE_WRITES];
} s_idle;

static bool s_jumped; /* the last instruction jumped back, or jumped by loading PC */

static inline void CPU_Store(uint32_t addr, uint16_t data)
{
	if (addr >= RAM_SIZE)
	{
		g_busTouched = true;
		Bus_Store(addr, data);
		return;
	}
	if (s_idle.recording && g_bus.ram[addr] != data)
	{
		if (s_idle.writes == IDLE_WRITES)
			s_idle.recording = false;
		else
		{
			s_idle.write[s_idle.writes].addr  = (uint16_t)addr;
			s_idle.write[s_idle.writes++].old = g_bus.ram[addr];
		}
	}
	g_bus.ram[addr] = data;
}

#define Bus_Store CPU_Store

static Func_t CPU_OperationFunctions[4][16] = {
	{CPU_OpADD, CPU_OpADC, CPU_OpSUB, CPU_OpSBC, CPU_OpCMP, CPU_OpBAD, CPU_OpNEG, CPU_OpBAD, CPU_OpXOR, CPU_OpLD,
	 CPU_OpOR, CPU_OpAND, CPU_OpTST, CPU_OpSTR, CPU_OpBAD, CPU_OpSPC},
	{CPU_OpJCC, CPU_OpJCS, CPU_OpJSC, CPU_OpJSS, CPU_OpJNE, CPU_OpJE, CPU_OpJPL, CPU_OpJMI, CPU_OpJBE, CPU_OpJA,
	 CPU_OpJLE, CPU_OpJG, CPU_OpJVC, CPU_OpJVS, CPU_OpJMP, CPU_OpSPC},
	{CPU_OpBAD, CPU_OpBAD, CPU_OpBAD, CPU_OpBAD, CPU_OpBAD, CPU_OpBAD, CPU_OpBAD, CPU_OpBAD, CPU_OpBAD, CPU_OpPOP,
	 CPU_OpBAD, CPU_OpBAD, CPU_OpBAD, CPU_OpPSH, CPU_OpBAD, CPU_OpSPC},
	{CPU_OpADD, CPU_OpADC, CPU_OpSUB, CPU_OpSBC, CPU_OpCMP, CPU_OpBAD, CPU_OpNEG, CPU_OpBAD, CPU_OpXOR, CPU_OpLD,
	 CPU_OpOR, CPU_OpAND, CPU_OpTST, CPU_OpSTR, CPU_OpBAD, CPU_OpSPC}};

static Func_t SpecialFunctions[] = {CPU_OpMULU, CPU_OpCALL, CPU_OpJMPF, CPU_OpBAD,
									CPU_OpMULS, CPU_OpMISC, CPU_OpBAD,	CPU_OpBAD};

static Func_t CPU_OperandFunctions[] = {CPU_AddrBPImm6,	  CPU_AddrImm6,	 CPU_AddrUnknown, CPU_AddrIndirect,
										CPU_AddrExtended, CPU_AddrShift, CPU_AddrRotate,  CPU_AddrImm6Addr};

static Func_t CPU_OperandFunctionsEx[] = {
	CPU_AddrExRb,  CPU_AddrExImm16, CPU_AddrExImm16Addr, CPU_AddrExImm16AddrReverse,
	CPU_AddrExASR, CPU_AddrExASR,	CPU_AddrExASR,		 CPU_AddrExASR};

static uint8_t CPU_KindOf(uint32_t high);
static int32_t CPU_RunPlain(int32_t budget);
static uint8_t s_kind[0x2000];

bool CPU_Init()
{
	memset(&this, 0, sizeof(CPU_t));
	for (uint32_t i = 0; i < 0x2000; i++)
		s_kind[i] = CPU_KindOf(i);
	return (true);
}

void CPU_Cleanup()
{
}

void CPU_SaveState(SaveStateWriter write)
{
	write(&this, sizeof(CPU_t));
}

bool CPU_LoadState(SaveStateReader read)
{
	s_idle.active = s_idle.recording = false;
	return (read(&this, sizeof(CPU_t)));
}

void CPU_Reset()
{
	s_idle.active = s_idle.recording = false;
	memset(&this, 0, sizeof(CPU_t));
	this.fiqSource = FIQSRC_NONE;
	this.pc		   = Bus_Load(0xfff7);
}

bool print = false;

/* The calls through the tables, for the instructions CPU_Tick does not do itself. */
static int32_t CPU_TickOther(uint32_t type)
{
	this.cycles = 0;
	CPU_OperationFunctions[type][this.ins.op0]();
	if (this.irqPending)
		CPU_TestIRQ();
	if (this.cycles < 1)
		this.cycles = 1;
	return (this.cycles);
}

#define SR_C 0x0040u
#define SR_S 0x0080u
#define SR_N 0x0100u
#define SR_Z 0x0200u

static inline bool CPU_Condition(uint32_t op0, uint32_t sr)
{
	switch (op0 >> 1)
	{
		case 0:
			return (((sr & SR_C) != 0) == (op0 & 1));
		case 1:
			return (((sr & SR_S) != 0) == (op0 & 1));
		case 2:
			return (((sr & SR_Z) != 0) == (op0 & 1));
		case 3:
			return (((sr & SR_N) != 0) == (op0 & 1));
		case 4:
			return (((sr & (SR_Z | SR_C)) == SR_C) == (op0 & 1));
		case 5:
			return (((sr & (SR_Z | SR_S)) == 0) == (op0 & 1));
		case 6:
			return (((sr >> 8 ^ sr >> 7) & 1) == (op0 & 1));
	}
	return (true);
}

/* Jumps and arithmetic are nearly all of what runs: they are done here in one go, everything else
 * through the tables. */
int32_t CPU_Tick()
{
	uint32_t ins = CPU_FetchNext();
	uint32_t op0 = ins >> 12, opA = ins >> 9 & 7, op1 = ins >> 6 & 7, opN = ins >> 3 & 7, opB = ins & 7;
	uint32_t a, b, result, sr;
	int32_t cycles;
	bool pc = opA == 7, load = op0 != 13;

	this.ins.raw = (uint16_t)ins;
	if (op0 == 15 || op1 == 2)
		return (CPU_TickOther(op1 == 2 ? 2 : pc && op1 < 2));
	if (pc && op1 < 2)
	{
		cycles = 2;
		if (CPU_Condition(op0, this.sr.raw))
		{
			cycles = 4;
			CPU_IncCSPC(op1 ? -(int32_t)(ins & 0x3f) : (int32_t)(ins & 0x3f));
			s_jumped = op1;
		}
		if (this.irqPending)
			CPU_TestIRQ();
		return (cycles);
	}
	if (op0 == 5 || op0 == 7 || op0 == 14)
		return (CPU_TickOther(0));

	a = this.r[opA];
	b = this.opr2; /* a store does not load its operand */
	switch (op1)
	{
		case 0:
			this.aluAddr = (this.bp + (ins & 0x3f)) & 0xffff;
			if (load)
				b = Bus_Load(this.aluAddr);
			cycles = 6;
			break;
		case 1:
			b	   = ins & 0x3f;
			cycles = 2;
			break;
		case 3:
			if (opN & 4)
			{
				if (opN == 7)
					CPU_IncDS(opB, 1);
				this.aluAddr = CPU_GetDS(opB);
				if (load)
					b = Bus_Load(this.aluAddr);
				if (opN == 5 || opN == 6)
					CPU_IncDS(opB, opN == 5 ? -1 : 1);
			}
			else
			{
				if (opN == 3)
					this.r[opB]++;
				this.aluAddr = this.r[opB];
				if (load)
					b = Bus_Load(this.aluAddr);
				if (opN == 1)
					this.r[opB]--;
				else if (opN == 2)
					this.r[opB]++;
			}
			cycles = pc ? 7 : 6;
			break;
		case 4:
			switch (opN)
			{
				case 0:
					b	   = this.r[opB];
					cycles = pc ? 5 : 3;
					break;
				case 1:
					a	   = this.r[opB];
					b	   = CPU_FetchNext();
					cycles = pc ? 5 : 4;
					break;
				case 2:
					this.aluAddr = CPU_FetchNext();
					a			 = this.r[opB];
					if (load)
						b = Bus_Load(this.aluAddr);
					cycles = pc ? 8 : 7;
					break;
				case 3:
					this.aluAddr = CPU_FetchNext();
					a			 = this.r[opB];
					b			 = this.r[opA];
					cycles		 = pc ? 8 : 7;
					break;
				default:
					this.cycles = 0;
					CPU_AddrExASR();
					b	   = this.opr2;
					cycles = this.cycles;
			}
			break;
		case 5:
			this.cycles = 0;
			CPU_AddrShift();
			b	   = this.opr2;
			cycles = this.cycles;
			break;
		case 6:
			this.cycles = 0;
			CPU_AddrRotate();
			b	   = this.opr2;
			cycles = this.cycles;
			break;
		default:
			this.aluAddr = ins & 0x3f;
			b			 = Bus_Load(this.aluAddr);
			cycles		 = pc ? 6 : 5;
	}
	this.opr2 = (uint16_t)b;

	if (op0 == 13)
	{
		Bus_Store(this.aluAddr, (uint16_t)a);
		if (this.irqPending)
			CPU_TestIRQ();
		return (cycles);
	}
	if (op0 <= 4)
	{
		if (op0 >= 2)
			b = ~b & 0xffff;
		result = a + b + (op0 & 1 ? this.sr.raw >> 6 & 1 : op0 != 0);
		sr	   = (result >> 16 & 1) << 6 | ((result >> 16 ^ (a ^ b) >> 15) & 1) << 7;
		if (!pc)
			this.sr.raw = (uint16_t)((this.sr.raw & ~(SR_C | SR_S | SR_N | SR_Z)) | sr | (result >> 7 & SR_N) |
									 (result & 0xffff ? 0 : SR_Z));
	}
	else
	{
		switch (op0)
		{
			case 6:
				result = 0u - b;
				break;
			case 8:
				result = a ^ b;
				break;
			case 9:
				result = b;
				break;
			case 10:
				result = a | b;
				break;
			default:
				result = a & b;
		}
		if (!pc)
			this.sr.raw =
				(uint16_t)((this.sr.raw & ~(SR_N | SR_Z)) | (result >> 7 & SR_N) | (result & 0xffff ? 0 : SR_Z));
	}
	if (op0 != 4 && op0 != 12)
	{
		if (op1 == 4 && opN == 3)
			Bus_Store(this.aluAddr, (uint16_t)result);
		else
		{
			this.r[opA] = (uint16_t)result;
			if (pc)
				s_jumped = true;
		}
	}
	if (this.irqPending)
		CPU_TestIRQ();
	return (cycles);
}

/* ---- idle loops ----
 * Games spend much of their time going round a loop until an interrupt comes, be it four
 * instructions or a main program that finds nothing to do. When registers and RAM are back to what
 * they were at an earlier point, and nothing in between touched the hardware, the same instructions
 * will follow again until something outside the CPU happens. Those turns are then counted off with
 * the recorded cycles instead of being run, and the part of the last turn that was under way is run
 * for real at the end: same cycles, same result. */
static inline bool CPU_IrqQuiet(void)
{
	return (!this.irqPending || !this.irqEnabled || this.irqActive);
}

void CPU_LeaveIdle(void)
{
	bool irqPending = this.irqPending;
	int32_t cycles	= 0;

	s_idle.recording = false;
	if (!s_idle.active)
		return;
	s_idle.active	= false;
	this.irqPending = false;
	for (uint32_t i = 0; i < s_idle.pos; i++)
		cycles += s_idle.cycles[i];
	while (cycles > 0)
		cycles -= CPU_RunPlain(cycles);
	this.irqPending = irqPending;
	s_jumped		= false;
}

void CPU_LineEnd(void)
{
	/* Video lines and timers move on now: a loop that looked at them is over. */
	if (g_busLineRead)
		CPU_LeaveIdle();
}

static bool CPU_SameRam(void)
{
	for (uint32_t i = 0; i < s_idle.writes; i++)
	{
		uint32_t first = 0;

		while (s_idle.write[first].addr != s_idle.write[i].addr)
			first++;
		if (first == i && g_bus.ram[s_idle.write[i].addr] != s_idle.write[i].old)
			return (false);
	}
	return (true);
}

static void CPU_WatchLoop(void)
{
	if (s_idle.recording)
	{
		if (s_idle.r[7] != this.pc || s_idle.sb != this.sb || memcmp(s_idle.r, this.r, sizeof(this.r)) ||
			!CPU_SameRam())
			return;
		s_idle.recording = false;
		s_idle.active	 = CPU_IrqQuiet();
		s_idle.pos		 = 0;
		return;
	}
	memcpy(s_idle.r, this.r, sizeof(this.r));
	s_idle.sb		 = this.sb;
	s_idle.length	 = 0;
	s_idle.writes	 = 0;
	s_idle.recording = true;
	g_busTouched	 = false;
	g_busLineRead	 = false;
}

/* ---- the fast loop: see cpu_run.h ---- */
#define KINDS_OF(X, op)                                                                                               \
	X(op##_BP) X(op##_IMM6) X(op##_AT) X(op##_ATDEC) X(op##_ATINC) X(op##_INCAT) X(op##_DS) X(op##_REG) X(op##_IMM16)  \
		X(op##_AT16) X(op##_AT6) X(op##_ASR) X(op##_SHIFT)
#define CPU_KINDS(X)                                                                                                  \
	X(SLOW)                                                                                                            \
	KINDS_OF(X, ADD)                                                                                                   \
	KINDS_OF(X, ADC)                                                                                                   \
	KINDS_OF(X, SUB)                                                                                                   \
	KINDS_OF(X, SBC)                                                                                                   \
	KINDS_OF(X, CMP)                                                                                                   \
	KINDS_OF(X, NEG)                                                                                                   \
	KINDS_OF(X, XOR)                                                                                                   \
	KINDS_OF(X, LD)                                                                                                    \
	KINDS_OF(X, OR)                                                                                                    \
	KINDS_OF(X, AND)                                                                                                   \
	KINDS_OF(X, TST)                                                                                                   \
	X(STR_BP) X(STR_AT) X(STR_ATDEC) X(STR_ATINC) X(STR_INCAT) X(STR_AT16) X(STR_AT6)                                  \
	X(JCC_F) X(JCS_F) X(JSC_F) X(JSS_F) X(JNE_F) X(JE_F) X(JPL_F) X(JMI_F) X(JBE_F) X(JA_F) X(JLE_F) X(JG_F) X(JVC_F)  \
	X(JVS_F) X(JMP_F) X(JCC_B) X(JCS_B) X(JSC_B) X(JSS_B) X(JNE_B) X(JE_B) X(JPL_B) X(JMI_B) X(JBE_B) X(JA_B)          \
	X(JLE_B) X(JG_B) X(JVC_B) X(JVS_B) X(JMP_B) X(POP) X(PSH) X(CALL) X(GOTO) X(MULU) X(MULS)

#define NUMBER(name) KIND_##name,
enum
{
	CPU_KINDS(NUMBER) KIND_COUNT
};
#undef NUMBER

static uint8_t s_kind[0x2000]; /* for the 13 high bits of an instruction */

static uint8_t CPU_KindOf(uint32_t high)
{
	/* From op0 to the first of its KINDS_OF, and from op1 and opN to the place in it. */
	static const uint8_t first[16] = {KIND_ADD_BP, KIND_ADC_BP, KIND_SUB_BP, KIND_SBC_BP, KIND_CMP_BP, 0,
									  KIND_NEG_BP, 0,			KIND_XOR_BP, KIND_LD_BP,  KIND_OR_BP,  KIND_AND_BP,
									  KIND_TST_BP};
	static const uint8_t place[8][8] = {
		{0, 0, 0, 0, 0, 0, 0, 0},	  {1, 1, 1, 1, 1, 1, 1, 1}, {99, 99, 99, 99, 99, 99, 99, 99}, {2, 3, 4, 5, 6, 6, 6, 6},
		{7, 8, 9, 99, 11, 11, 11, 11}, {12, 12, 12, 12, 12, 12, 12, 12}, {99, 99, 99, 99, 99, 99, 99, 99},
		{10, 10, 10, 10, 10, 10, 10, 10}};
	uint32_t op0 = high >> 9, opA = high >> 6 & 7, op1 = high >> 3 & 7, opN = high & 7;
	uint32_t at = place[op1][opN];

	if (op0 == 15)
		return (op1 == 0 ? KIND_MULU : op1 == 1 ? KIND_CALL : op1 == 4 ? KIND_MULS : KIND_SLOW);
	if (op1 == 2)
		return (op0 == 9 ? KIND_POP : op0 == 13 ? KIND_PSH : KIND_SLOW);
	if (opA == 7 && op1 < 2)
		return ((uint8_t)((op1 ? KIND_JCC_B : KIND_JCC_F) + op0));
	if (high == 0x9f0f >> 3)
		return (KIND_GOTO);
	if (op0 == 13 && op1 == 4 && opN == 3) /* the same store, only written the other way round */
		at = 9;
	if (opA >= 6 || at == 99)
		return (KIND_SLOW);
	if (op0 == 13)
	{
		static const uint8_t stores[] = {KIND_STR_BP,	 KIND_SLOW, KIND_STR_AT,   KIND_STR_ATDEC, KIND_STR_ATINC, KIND_STR_INCAT,
										 KIND_SLOW,		 KIND_SLOW, KIND_SLOW,	   KIND_STR_AT16,  KIND_STR_AT6,   KIND_SLOW,
										 KIND_SLOW};
		return (stores[at]);
	}
	return (first[op0] ? (uint8_t)(first[op0] + at) : KIND_SLOW);
}

#define RUN_NAME CPU_RunWatched
#define WATCH 1
#include "cpu_run.h"
#define RUN_NAME CPU_RunPlain
#define WATCH 0
#include "cpu_run.h"

int32_t CPU_RunSlice(int32_t budget)
{
	int32_t total = 0;

	if (s_idle.active && !CPU_IrqQuiet())
		CPU_LeaveIdle();
	while (total < budget && !VSmile_IsHalted())
	{
		int32_t cycles;

		if (s_idle.active)
		{
			uint32_t pos = s_idle.pos;

			while (total < budget)
			{
				total += s_idle.cycles[pos];
				pos = pos + 1 < s_idle.length ? pos + 1 : 0;
			}
			s_idle.pos = pos;
			break;
		}
		if (!CPU_IrqQuiet())
		{
			total += CPU_Tick(); /* takes the interrupt */
			s_idle.recording = s_jumped = false;
		}
		else if (s_idle.wait > 0)
		{
			cycles = budget - total;
			cycles = CPU_RunPlain(cycles < s_idle.wait ? cycles : s_idle.wait);
			s_idle.wait -= cycles;
			total += cycles;
		}
		else
			total += CPU_RunWatched(budget - total);
	}
	return (total);
}

void CPU_OpADD()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = this.opr1 + this.opr2;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
		this.sr.s = ((this.result >> 16) & 1) != (((this.opr1 ^ this.opr2) >> 15) & 1);
		this.sr.c = (this.result > 0xffff);
	}
	if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
	{
		Bus_Store(this.aluAddr, this.result & 0xffff);
		return;
	}
	this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpADC()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = this.opr1 + this.opr2 + this.sr.c;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
		this.sr.s = ((this.result >> 16) & 1) != (((this.opr1 ^ this.opr2) >> 15) & 1);
		this.sr.c = (this.result > 0xffff);
	}
	if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
	{
		Bus_Store(this.aluAddr, this.result & 0xffff);
		return;
	}
	this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpSUB()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = this.opr1 + (~this.opr2 & 0xffff) + 1;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
		this.sr.s = ((this.result >> 16) & 1) != (((this.opr1 ^ ~this.opr2) >> 15) & 1);
		this.sr.c = (this.result > 0xffff);
	}
	if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
	{
		Bus_Store(this.aluAddr, this.result & 0xffff);
		return;
	}
	this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpSBC()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = this.opr1 + (~this.opr2 & 0xffff) + this.sr.c;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
		this.sr.s = ((this.result >> 16) & 1) != (((this.opr1 ^ ~this.opr2) >> 15) & 1);
		this.sr.c = (this.result > 0xffff);
	}
	if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
	{
		Bus_Store(this.aluAddr, this.result & 0xffff);
		return;
	}
	this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpCMP()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = this.opr1 + (~this.opr2 & 0xffff) + 1;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
		this.sr.s = ((this.result >> 16) & 1) != (((this.opr1 ^ ~this.opr2) >> 15) & 1);
		this.sr.c = (this.result > 0xffff);
	}
}

void CPU_OpNEG()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = -this.opr2;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
	}
	if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
	{
		Bus_Store(this.aluAddr, this.result & 0xffff);
		return;
	}
	this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpXOR()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = this.opr1 ^ this.opr2;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
	}
	if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
	{
		Bus_Store(this.aluAddr, this.result & 0xffff);
		return;
	}
	this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpLD()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = this.opr2;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
	}
	if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
	{
		Bus_Store(this.aluAddr, this.result & 0xffff);
		return;
	}
	if (this.ins.opA == 7)
		s_jumped = true;
	this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpOR()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = this.opr1 | this.opr2;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
	}
	if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
	{
		Bus_Store(this.aluAddr, this.result & 0xffff);
		return;
	}
	this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpAND()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = this.opr1 & this.opr2;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
	}
	if (this.ins.op1 == 0x4 && this.ins.opN == 0x3)
	{
		Bus_Store(this.aluAddr, this.result & 0xffff);
		return;
	}
	this.r[this.ins.opA] = this.result & 0xffff;
}

void CPU_OpTST()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	this.result = this.opr1 & this.opr2;
	if (this.ins.opA != 7)
	{
		this.sr.n = ((this.result & 0x8000) != 0);
		this.sr.z = ((this.result & 0xffff) == 0);
	}
}

void CPU_OpSTR()
{
	this.opr1 = this.r[this.ins.opA];
	CPU_OperandFunctions[this.ins.op1]();
	Bus_Store(this.aluAddr, this.opr1);
}

void CPU_OpSPC()
{
	SpecialFunctions[this.ins.op1]();
}

void CPU_OpMULU()
{
	uint16_t a		= this.r[this.ins.opA];
	uint16_t b		= this.r[this.ins.opB];
	uint32_t result = a * b;
	if (this.r[this.ins.opB] & 0x8000)
		result -= (this.r[this.ins.opA] << 16);
	this.r3 = result & 0xffff;
	this.r4 = result >> 16;
	this.cycles += 12;
}

void CPU_OpMULS()
{
	uint16_t a		= this.r[this.ins.opA];
	int16_t b		= this.r[this.ins.opB];
	uint32_t result = a * b;
	if (this.r[this.ins.opB] & 0x8000)
		result -= (this.r[this.ins.opA] << 16);
	if (this.r[this.ins.opA] & 0x8000)
		result -= (this.r[this.ins.opB] << 16);
	this.r3 = result & 0xffff;
	this.r4 = result >> 16;
	this.cycles += 12;
}

void CPU_OpCALL()
{
	uint16_t lowerPC = CPU_FetchNext();
	CPU_Push(this.pc, 0);
	CPU_Push(this.sr.raw, 0);
	CPU_SetCSPC((this.ins.imm << 16) | lowerPC);
	this.cycles += 9;
}

void CPU_OpJMPF()
{
	CPU_SetCSPC((this.ins.imm << 16) | CPU_FetchNext());
	this.cycles += 5;
}

void CPU_OpMISC()
{
	g_busTouched = true;
	switch (this.ins.imm)
	{
		case 0x00:
			this.irqEnabled = false;
			this.fiqEnabled = false;
			break;
		case 0x01:
			this.irqEnabled = true;
			this.fiqEnabled = false;
			break;
		case 0x03:
			this.irqEnabled = true;
			this.fiqEnabled = true;
			break;
		case 0x04:
			this.firMov = true;
			break;
		case 0x05:
			this.firMov = false;
			break;
		case 0x08:
			this.irqEnabled = false;
			break;
		case 0x09:
			this.irqEnabled = true;
			break;
		case 0x0c:
			this.fiqEnabled = false;
			break;
		case 0x0e:
			this.fiqEnabled = true;
			break;
		case 0x25:
			break;
	}
	this.cycles += 2;
}

void CPU_OpJCC()
{
	this.cycles += 2;
	if (!this.sr.c)
		CPU_Branch();
}

void CPU_OpJCS()
{
	this.cycles += 2;
	if (this.sr.c)
		CPU_Branch();
}

void CPU_OpJSC()
{
	this.cycles += 2;
	if (!this.sr.s)
		CPU_Branch();
}

void CPU_OpJSS()
{
	this.cycles += 2;
	if (this.sr.s)
		CPU_Branch();
}

void CPU_OpJNE()
{
	this.cycles += 2;
	if (!this.sr.z)
		CPU_Branch();
}

void CPU_OpJE()
{
	this.cycles += 2;
	if (this.sr.z)
		CPU_Branch();
}

void CPU_OpJPL()
{
	this.cycles += 2;
	if (!this.sr.n)
		CPU_Branch();
}

void CPU_OpJMI()
{
	this.cycles += 2;
	if (this.sr.n)
		CPU_Branch();
}

void CPU_OpJBE()
{
	this.cycles += 2;
	if ((!this.sr.z && !this.sr.c) || this.sr.z)
		CPU_Branch();
}

void CPU_OpJA()
{
	this.cycles += 2;
	if (!this.sr.z && this.sr.c)
		CPU_Branch();
}

void CPU_OpJLE()
{
	this.cycles += 2;
	if (this.sr.z || this.sr.s)
		CPU_Branch();
}

void CPU_OpJG()
{
	this.cycles += 2;
	if (!(this.sr.z || this.sr.s))
		CPU_Branch();
}

void CPU_OpJVC()
{
	this.cycles += 2;
	if (this.sr.n == this.sr.s)
		CPU_Branch();
}

void CPU_OpJVS()
{
	this.cycles += 2;
	if (this.sr.n != this.sr.s)
		CPU_Branch();
}

void CPU_OpJMP()
{
	this.cycles += 2;
	CPU_Branch();
}

void CPU_OpPOP()
{
	if (this.ins.raw == 0x9a98)
	{
		g_busTouched = true;
		this.sr.raw = CPU_Pop(0);
		this.pc		= CPU_Pop(0);
		if (this.fiqActive)
		{
			this.sbBanked[2] = this.sb;
			this.sb			 = this.sbBanked[this.irqActive];
			this.fiqActive	 = false;
		}
		else if (this.irqActive)
		{
			this.sbBanked[1] = this.sb;
			this.sb			 = this.sbBanked[0];
			this.irqActive	 = false;
		}
		this.irqPending = true;
		this.cycles += 8;
	}
	else
	{
		uint8_t n = this.ins.opN;
		uint8_t a = this.ins.opA;
		while (n--)
			this.r[++a] = CPU_Pop(this.ins.opB);
		this.cycles += 2 * this.ins.opN + 4;
	}
}

void CPU_OpPSH()
{
	uint8_t n = this.ins.opN;
	uint8_t a = this.ins.opA;
	while (n--)
		CPU_Push(this.r[a--], this.ins.opB);
	this.cycles += 2 * this.ins.opN + 4;
}

void CPU_OpBAD()
{
	VSmile_Fault("invalid opcode");
}

void CPU_AddrBPImm6()
{
	this.aluAddr = (this.bp + this.ins.imm) & 0xffff;
	if (this.ins.op0 != 0xd)
		this.opr2 = Bus_Load(this.aluAddr);
	this.cycles += 6;
}

void CPU_AddrImm6()
{
	this.opr2 = this.ins.imm;
	this.cycles += 2;
}

void CPU_AddrUnknown()
{
	VSmile_Fault("invalid addressing mode");
}

void CPU_AddrIndirect()
{
	switch (this.ins.opN)
	{
		case 0:
			this.aluAddr = this.r[this.ins.opB];
			if (this.ins.op0 != 0xd)
				this.opr2 = Bus_Load(this.aluAddr);
			break;
		case 1:
			this.aluAddr = this.r[this.ins.opB];
			if (this.ins.op0 != 0xd)
				this.opr2 = Bus_Load(this.aluAddr);
			this.r[this.ins.opB]--;
			break;
		case 2:
			this.aluAddr = this.r[this.ins.opB];
			if (this.ins.op0 != 0xd)
				this.opr2 = Bus_Load(this.aluAddr);
			this.r[this.ins.opB]++;
			break;
		case 3:
			this.r[this.ins.opB]++;
			this.aluAddr = this.r[this.ins.opB];
			if (this.ins.op0 != 0xd)
				this.opr2 = Bus_Load(this.aluAddr);
			break;
		case 4:
			this.aluAddr = CPU_GetDS(this.ins.opB);
			if (this.ins.op0 != 0xd)
				this.opr2 = Bus_Load(this.aluAddr);
			break;
		case 5:
			this.aluAddr = CPU_GetDS(this.ins.opB);
			if (this.ins.op0 != 0xd)
				this.opr2 = Bus_Load(this.aluAddr);
			CPU_IncDS(this.ins.opB, -1);
			break;
		case 6:
			this.aluAddr = CPU_GetDS(this.ins.opB);
			if (this.ins.op0 != 0xd)
				this.opr2 = Bus_Load(this.aluAddr);
			CPU_IncDS(this.ins.opB, 1);
			break;
		case 7:
			CPU_IncDS(this.ins.opB, 1);
			this.aluAddr = CPU_GetDS(this.ins.opB);
			if (this.ins.op0 != 0xd)
				this.opr2 = Bus_Load(this.aluAddr);
			break;
	}
	this.cycles += (this.ins.opA == 7) ? 7 : 6;
}

void CPU_AddrExtended()
{
	CPU_OperandFunctionsEx[this.ins.opN]();
}

void CPU_AddrShift()
{
	if (this.ins.opN & 4)
	{
		uint32_t shift = ((this.r[this.ins.opB] << 4) | this.sb) >> (this.ins.opN - 3);
		this.sb		   = shift & 0xf;
		this.opr2	   = (shift >> 4) & 0xffff;
	}
	else
	{
		uint32_t shift = ((this.sb << 16) | this.r[this.ins.opB]) << (this.ins.opN + 1);
		this.sb		   = (shift >> 16) & 0xf;
		this.opr2	   = shift & 0xffff;
	}
	this.cycles += (this.ins.opA == 7) ? 5 : 3;
}

void CPU_AddrRotate()
{
	uint32_t shift = (((this.sb << 16) | this.r[this.ins.opB]) << 4) | this.sb;
	if (this.ins.opN & 4)
	{
		shift >>= (this.ins.opN - 3);
		this.sb = shift & 0xf;
	}
	else
	{
		shift <<= (this.ins.opN + 1);
		this.sb = (shift >> 20) & 0xf;
	}
	this.opr2 = (shift >> 4) & 0xffff;
	this.cycles += (this.ins.opA == 7) ? 6 : 5;
}

void CPU_AddrImm6Addr()
{
	this.aluAddr = this.ins.imm;
	this.opr2	 = Bus_Load(this.aluAddr);
	this.cycles += (this.ins.opA == 7) ? 6 : 5;
}

void CPU_AddrExRb()
{
	this.opr2 = this.r[this.ins.opB];
	this.cycles += (this.ins.opA == 7) ? 5 : 3;
}

void CPU_AddrExImm16()
{
	this.opr1 = this.r[this.ins.opB];
	this.opr2 = CPU_FetchNext();
	this.cycles += (this.ins.opA == 7) ? 5 : 4;
}

void CPU_AddrExImm16Addr()
{
	this.aluAddr = CPU_FetchNext();
	this.opr1	 = this.r[this.ins.opB];
	if (this.ins.op0 != 0xd)
		this.opr2 = Bus_Load(this.aluAddr);
	this.cycles += (this.ins.opA == 7) ? 8 : 7;
}

void CPU_AddrExImm16AddrReverse()
{
	this.aluAddr = CPU_FetchNext();
	this.opr1	 = this.r[this.ins.opB];
	this.opr2	 = this.r[this.ins.opA];
	this.cycles += (this.ins.opA == 7) ? 8 : 7;
}

void CPU_AddrExASR()
{
	uint32_t shift = (this.r[this.ins.opB] << 4) | this.sb;
	if (shift & 0x80000)
		shift |= 0xf00000;
	shift >>= (this.ins.opN - 3);
	this.sb	  = shift & 0xf;
	this.opr2 = (shift >> 4) & 0xffff;
	this.cycles += (this.ins.opA == 7) ? 5 : 3;
}

uint32_t CPU_GetCSPC()
{
	return ((this.sr.cs << 16) | this.pc);
}

void CPU_SetCSPC(uint32_t newPC)
{
	this.pc	   = newPC & 0xffff;
	this.sr.cs = (newPC >> 16) & 0x3f;
}

void CPU_IncCSPC(int8_t offset)
{
	uint32_t cspc = CPU_GetCSPC();
	cspc += offset;
	CPU_SetCSPC(cspc);
}

uint32_t CPU_GetDS(uint8_t index)
{
	return ((this.sr.ds << 16) | this.r[index]);
}

void CPU_SetDS(uint8_t index, uint32_t data)
{
	this.sr.ds	  = (data >> 16) & 0x3f;
	this.r[index] = data & 0xffff;
}

void CPU_IncDS(uint8_t index, int16_t offset)
{
	uint32_t ds = CPU_GetDS(index);
	ds += offset;
	CPU_SetDS(index, ds);
}

uint32_t CPU_GetDataSegment()
{
	return (this.sr.ds);
}

void CPU_SetDataSegment(uint32_t data)
{
	this.sr.ds = data & 0x3f;
}

uint16_t CPU_FetchNext()
{
	uint16_t data = Bus_Load(CPU_GetCSPC());
	if (++this.pc == 0)
		this.sr.cs++;
	return (data);
}

void CPU_Branch()
{
	this.cycles += 2;
	if (this.ins.op1)
	{
		CPU_IncCSPC(-this.ins.imm);
		s_jumped = true;
	}
	else
		CPU_IncCSPC(this.ins.imm);
}

void CPU_Push(uint16_t data, uint8_t index)
{
	Bus_Store(this.r[index], data);
	this.r[index]--;
}

uint16_t CPU_Pop(uint8_t index)
{
	this.r[index]++;
	return (Bus_Load(this.r[index]));
}

void CPU_ActivatePendingIRQs()
{
	this.irqPending = true;
}

void CPU_TestIRQ()
{
	if (!this.irqEnabled || this.irqActive)
		return;
	uint16_t maskedIRQ	   = Misc_Read(0x3d21) & Misc_Read(0x3d22);
	uint16_t ppuMaskedIRQ  = PPU_Read(0x2862) & PPU_Read(0x2863);
	uint16_t spuIRQ		   = SPU_GetIRQ();
	uint16_t spuChannelIRQ = SPU_GetChannelIRQ();
	if (!maskedIRQ && !ppuMaskedIRQ && !spuIRQ && !spuChannelIRQ)
	{
		this.irqPending = false;
		return;
	}
	if (this.fiq)
	{
		CPU_DoFIQ();
	}
	else if (ppuMaskedIRQ)
	{
		CPU_DoIRQ(0);
	}
	else if (spuChannelIRQ)
	{
		CPU_DoIRQ(1);
	}
	else if (maskedIRQ & 0x0c00)
	{
		CPU_DoIRQ(2);
	}
	else if (maskedIRQ & 0x6100)
	{
		CPU_DoIRQ(3);
	}
	else if (spuIRQ)
	{
		CPU_DoIRQ(4);
	}
	else if (maskedIRQ & 0x1200)
	{
		CPU_DoIRQ(5);
	}
	else if (maskedIRQ & 0x0070)
	{
		CPU_DoIRQ(6);
	}
	else if (maskedIRQ & 0x008b)
	{
		CPU_DoIRQ(7);
	}
}

void CPU_DoIRQ(uint8_t irqNum)
{
	g_busTouched = true;
	if (this.irqActive || this.fiqActive || !this.irqEnabled)
		return;
	this.irqActive	 = true;
	this.sbBanked[0] = this.sb;
	CPU_Push(this.pc, 0);
	CPU_Push(this.sr.raw, 0);
	this.sb		= this.sbBanked[1];
	this.pc		= Bus_Load(0xfff8 + irqNum);
	this.sr.raw = 0;
}

void CPU_DoFIQ()
{
	g_busTouched = true;
	if (this.fiqActive || !this.fiqEnabled)
		return;
	this.fiqActive				  = true;
	this.fiq					  = false;
	this.sbBanked[this.irqActive] = this.sb;
	CPU_Push(this.pc, 0);
	CPU_Push(this.sr.raw, 0);
	this.sb		= this.sbBanked[2];
	this.pc		= Bus_Load(0xfff6);
	this.sr.raw = 0;
}

void CPU_SetFIQSource(uint16_t fiqSource)
{
	this.fiqSource = fiqSource;
}

void CPU_TriggerFIQ(uint16_t fiqSource)
{
	if (this.fiqSource == fiqSource)
		this.fiq = true;
}

CPU_t CPU_GetCpu()
{
	return (this);
}

/* Direct pointer to the live CPU state. Used by the unSP JIT (which needs
 * native-code-speed access to flags/registers/PC) and by the debugger's
 * memory/register editor (which needs to WRITE state, not just read a
 * snapshot of it like CPU_GetCpu() provides). Added alongside the
 * existing snapshot accessor rather than replacing it, since save-state
 * and the old debug print path already depend on the copy semantics. */
CPU_t* CPU_GetCpuPtr()
{
	return (&this);
}
// FODSOFT(TM). Neo Fodere de Frutos.