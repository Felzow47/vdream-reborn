// SPDX-License-Identifier: GPL-3.0+

/* The interpreter's fast loop, included twice by cpu.c: as RunWatched (WATCH 1), which also looks out
 * for idle loops, and as RunPlain (WATCH 0).
 *
 * It keeps the program counter and the flags in local variables, and jumps straight from one instruction
 * to the code of the next. Only plain work is done here, on registers, RAM and ROM. Whatever may touch
 * the hardware, or uses SR or PC as an ordinary register, is left untouched for CPU_Tick (label `slow`),
 * so there is one place that decides what those do. */

#define OP_A (ins >> 9 & 7)
#define OP_B (ins & 7)
#define IMM6 (ins & 0x3f)

/* SR and PC back where everyone else looks for them. Its DS part never leaves this.sr. */
#define SYNC()                                                                                                        \
	do                                                                                                                 \
	{                                                                                                                  \
		uint32_t at = (uint32_t)(ip - base);                                                                           \
		this.pc		= (uint16_t)at;                                                                                    \
		this.sr.raw = (uint16_t)((this.sr.raw & 0xfc00) | (at >> 16 & 0x3f) | (carry >> 16 & 1) << 6 |                 \
								 (sign >> 16 & 1) << 7 | (last >> 15 & 1) << 8 | ((last & 0xffff) ? 0 : SR_Z));         \
	} while (0)

#define FLAGS()                                                                                                       \
	carry = (uint32_t)(this.sr.raw & SR_C) << 10;                                                                      \
	sign  = (uint32_t)(this.sr.raw & SR_S) << 9;                                                                       \
	last  = this.sr.raw & SR_Z ? 0 : (uint32_t)(this.sr.raw & SR_N) << 7 | 1

/* Whether a jump leads to the same block of ROM, away from its ends: see `enter`. */
#define NEAR(to)                                                                                                      \
	(!(((to) ^ (uint32_t)(ip - base)) >> 20) && ((to) & 0xfffff) >= reach + ((to) < 0x100000 ? 0x4000 : 0) &&          \
	 ((to) & 0xfffff) + reach <= 0x100000)

/* Straight to the code of the next instruction where the compiler can jump to a stored label (GCC, Clang);
 * through one switch elsewhere (Microsoft's), which does the same, a little slower. */
#ifdef __GNUC__
#	define DISPATCH() goto* code[s_kind[ins >> 3]]
#else
#	define DISPATCH() goto dispatch
#endif
#define NEXT()                                                                                                        \
	do                                                                                                                 \
	{                                                                                                                  \
		ins = *ip++;                                                                                                   \
		DISPATCH();                                                                                                   \
	} while (0)

#if WATCH
#	define COUNT_OR(n, onLost)                                                                                        \
		do                                                                                                             \
		{                                                                                                              \
			total += (n);                                                                                              \
			if (s_idle.recording)                                                                                      \
			{                                                                                                          \
				if (s_idle.length == IDLE_MAX)                                                                         \
					goto onLost;                                                                                       \
				s_idle.cycles[s_idle.length++] = (uint8_t)(n);                                                         \
			}                                                                                                          \
		} while (0)
#	define PUT(addr, data) CPU_Store(addr, (uint16_t)(data))
#	define JUMPED_BACK()                                                                                              \
		if (!s_idle.recording || s_idle.r[7] == (uint16_t)(ip - base))                                                 \
		goto watch
#else
#	define COUNT_OR(n, onLost) total += (n)
#	define PUT(addr, data) ram[addr] = (uint16_t)(data)
#	define JUMPED_BACK()
#endif

#define COUNT(n) COUNT_OR(n, lost)

#define DONE(n)                                                                                                       \
	do                                                                                                                 \
	{                                                                                                                  \
		COUNT(n);                                                                                                      \
		if (total >= limit)                                                                                            \
			goto out;                                                                                                  \
		NEXT();                                                                                                        \
	} while (0)

#define LOAD()                                                                                                        \
	do                                                                                                                 \
	{                                                                                                                  \
		if (addr < RAM_SIZE)                                                                                           \
			b = ram[addr];                                                                                             \
		else if (addr >= 0x4000 && addr < BUS_SIZE && g_busMap[addr >> 20])                                            \
			b = g_busMap[addr >> 20][addr & 0xfffff];                                                                  \
		else                                                                                                           \
			goto slow;                                                                                                 \
	} while (0)

#define NEED_B()                                                                                                      \
	if (OP_B >= 6)                                                                                                     \
	goto slow

/* The operands: each sets a, b and the cycles the instruction takes. */
#define IN_BP                                                                                                         \
	addr = (r[5] + IMM6) & 0xffff;                                                                                     \
	LOAD();                                                                                                            \
	a = r[OP_A];                                                                                                       \
	n = 6;
#define IN_IMM6                                                                                                       \
	a = r[OP_A];                                                                                                       \
	b = IMM6;                                                                                                          \
	n = 2;
#define IN_AT                                                                                                         \
	NEED_B();                                                                                                          \
	addr = r[OP_B];                                                                                                    \
	LOAD();                                                                                                            \
	a = r[OP_A];                                                                                                       \
	n = 6;
#define IN_ATDEC                                                                                                      \
	IN_AT                                                                                                              \
	r[OP_B]--;
#define IN_ATINC                                                                                                      \
	IN_AT                                                                                                              \
	r[OP_B]++;
#define IN_INCAT                                                                                                      \
	NEED_B();                                                                                                          \
	addr = (uint16_t)(r[OP_B] + 1);                                                                                    \
	LOAD();                                                                                                            \
	a = r[OP_A];                                                                                                       \
	r[OP_B]++;                                                                                                         \
	n = 6;
#define IN_DS                                                                                                         \
	NEED_B();                                                                                                          \
	addr = (uint32_t)(this.sr.raw >> 10) << 16 | r[OP_B];                                                              \
	if ((ins >> 3 & 3) == 3)                                                                                           \
		addr = (addr + 1) & 0x3fffff;                                                                                  \
	LOAD();                                                                                                            \
	a = r[OP_A];                                                                                                       \
	switch (ins >> 3 & 3)                                                                                              \
	{                                                                                                                  \
		case 1:                                                                                                        \
			addr--;                                                                                                    \
			break;                                                                                                     \
		case 2:                                                                                                        \
			addr++;                                                                                                    \
			break;                                                                                                     \
	}                                                                                                                  \
	r[OP_B]		= (uint16_t)addr;                                                                                      \
	this.sr.raw = (uint16_t)((this.sr.raw & 0x3ff) | (addr >> 16 & 0x3f) << 10);                                       \
	n			= 6;
#define IN_REG                                                                                                        \
	NEED_B();                                                                                                          \
	a = r[OP_A];                                                                                                       \
	b = r[OP_B];                                                                                                       \
	n = 3;
#define IN_IMM16                                                                                                      \
	NEED_B();                                                                                                          \
	a = r[OP_B];                                                                                                       \
	b = *ip++;                                                                                                         \
	n = 4;
#define IN_AT16                                                                                                       \
	NEED_B();                                                                                                          \
	addr = *ip;                                                                                                        \
	LOAD();                                                                                                            \
	ip++;                                                                                                              \
	a = r[OP_B];                                                                                                       \
	n = 7;
#define IN_AT6                                                                                                        \
	b = ram[IMM6];                                                                                                     \
	a = r[OP_A];                                                                                                       \
	n = 5;
#define IN_ASR                                                                                                        \
	NEED_B();                                                                                                          \
	a = r[OP_A];                                                                                                       \
	b = (uint32_t)((int32_t)((uint32_t)r[OP_B] << 16 | (uint32_t)this.sb << 12) >> (12 + (ins >> 3 & 3) + 1));         \
	this.sb = b & 0xf;                                                                                                 \
	b		= b >> 4 & 0xffff;                                                                                         \
	n		= 3;
#define IN_SHIFT                                                                                                      \
	NEED_B();                                                                                                          \
	a = r[OP_A];                                                                                                       \
	if (ins & 0x20)                                                                                                    \
	{                                                                                                                  \
		b		= ((uint32_t)r[OP_B] << 4 | this.sb) >> ((ins >> 3 & 3) + 1);                                          \
		this.sb = b & 0xf;                                                                                             \
		b >>= 4;                                                                                                       \
	}                                                                                                                  \
	else                                                                                                               \
	{                                                                                                                  \
		b		= ((uint32_t)this.sb << 16 | r[OP_B]) << ((ins >> 3 & 3) + 1);                                         \
		this.sb = b >> 16 & 0xf;                                                                                       \
		b &= 0xffff;                                                                                                   \
	}                                                                                                                  \
	n = 3;

#define SUM(x)                                                                                                        \
	last  = a + b + (x);                                                                                               \
	carry = last;                                                                                                      \
	sign  = last ^ (a ^ b) << 1;
#define DO_ADD                                                                                                        \
	SUM(0)                                                                                                             \
	r[OP_A] = (uint16_t)last;
#define DO_ADC                                                                                                        \
	SUM(carry >> 16 & 1)                                                                                               \
	r[OP_A] = (uint16_t)last;
#define DO_CMP                                                                                                        \
	b ^= 0xffff;                                                                                                       \
	SUM(1)
#define DO_SUB                                                                                                        \
	DO_CMP                                                                                                             \
	r[OP_A] = (uint16_t)last;
#define DO_SBC                                                                                                        \
	b ^= 0xffff;                                                                                                       \
	DO_ADC
#define DO_NEG                                                                                                        \
	last	= 0u - b;                                                                                                  \
	r[OP_A] = (uint16_t)last;
#define DO_XOR                                                                                                        \
	last	= a ^ b;                                                                                                   \
	r[OP_A] = (uint16_t)last;
#define DO_LD                                                                                                         \
	last	= b;                                                                                                       \
	r[OP_A] = (uint16_t)last;
#define DO_OR                                                                                                         \
	last	= a | b;                                                                                                   \
	r[OP_A] = (uint16_t)last;
#define DO_AND                                                                                                        \
	last	= a & b;                                                                                                   \
	r[OP_A] = (uint16_t)last;
#define DO_TST last = a & b;

#define CODE_ALU(op, in)                                                                                              \
	k_##op##_##in:                                                                                                     \
	{                                                                                                                  \
		int32_t n;                                                                                                     \
		IN_##in;                                                                                                       \
		(void)a;                                                                                                       \
		DO_##op;                                                                                                       \
		DONE(n);                                                                                                       \
	}
#define CODE_JUMP(op, taken)                                                                                          \
	k_##op##_F:                                                                                                        \
	if (taken)                                                                                                         \
	{                                                                                                                  \
		ip += IMM6;                                                                                                    \
		DONE(4);                                                                                                       \
	}                                                                                                                  \
	DONE(2);                                                                                                           \
	k_##op##_B:                                                                                                        \
	if (taken)                                                                                                         \
	{                                                                                                                  \
		ip -= IMM6;                                                                                                    \
		COUNT(4);                                                                                                      \
		JUMPED_BACK();                                                                                                 \
		if (total >= limit)                                                                                            \
			goto out;                                                                                                  \
		NEXT();                                                                                                        \
	}                                                                                                                  \
	DONE(2);

#define IS_C (carry & 0x10000)
#define IS_S (sign & 0x10000)
#define IS_N (last & 0x8000)
#define IS_Z (!(last & 0xffff))

/* Runs until `budget` cycles are spent, or something else has to be decided first; at least one
 * instruction. The caller has checked CPU_IrqQuiet. */
static int32_t RUN_NAME(int32_t budget)
{
#ifdef __GNUC__
#	define ENTRY(name) &&k_##name,
	static const void* const code[] = {CPU_KINDS(ENTRY)};
#	undef ENTRY
#endif
	uint16_t* const ram = g_bus.ram;
	uint16_t* const r	= this.r;
	const uint16_t *ip, *base;
	uint32_t last, carry, sign;
	uint32_t ins, a, b, addr, reach;
	int32_t total = 0, limit;

enter:
{
	/* A jump goes 63 words at most and takes 4 cycles: this far, the program cannot leave the block of ROM. */
	uint32_t at = CPU_GetCSPC(), off = at & 0xfffff;

	limit = budget;
	reach = (uint32_t)(budget - total) * 16 + 128;
	if (off < reach + 0x4000 || off + reach > 0x100000)
	{
		if (budget - total > 64)
			limit = total + 64;
		reach = 64 * 16 + 128;
	}
	base = g_busMap[at >> 20];
	if (!base || off < reach + (at < 0x100000 ? 0x4000 : 0) || off + reach > 0x100000 ||
		(this.sr.raw & (SR_N | SR_Z)) == (SR_N | SR_Z)) /* `last` cannot stand for both */
	{
		limit = budget;
		goto tick;
	}
	ip	  = base + off;
	base  = ip - at;
	FLAGS();
	NEXT();
}

slow:
	ip--;
	SYNC();
tick:
{
	int32_t n = CPU_Tick();

#if WATCH
	if (s_idle.recording && g_busTouched)
	{
		total += n;
		s_jumped = false;
		goto lostSynced;
	}
	COUNT_OR(n, lostSynced);
	if (s_jumped)
		CPU_WatchLoop();
	s_jumped = false;
	if (s_idle.active)
		return (total);
#else
	total += n;
	s_jumped = false;
#endif
	if (total >= budget || !CPU_IrqQuiet() || VSmile_IsHalted())
		return (total);
	goto enter;
}

#if WATCH
watch:
	SYNC();
	CPU_WatchLoop();
	if (s_idle.active)
		return (total);
	if (total >= limit)
		goto out;
	NEXT();

lost: /* no idle loop here: look again a little later */
	SYNC();
lostSynced:
	s_idle.recording = false;
	s_idle.wait		 = IDLE_WAIT;
	return (total);
#endif

out:
	SYNC();
	return (total);

#ifndef __GNUC__
dispatch:
	switch (s_kind[ins >> 3])
	{
#	define ENTRY(name)                                                                                               \
		case KIND_##name:                                                                                              \
			goto k_##name;
		CPU_KINDS(ENTRY)
#	undef ENTRY
	}
#endif

k_SLOW:
	goto slow;

#define CODES(op)                                                                                                     \
	CODE_ALU(op, BP)                                                                                                   \
	CODE_ALU(op, IMM6)                                                                                                 \
	CODE_ALU(op, AT)                                                                                                   \
	CODE_ALU(op, ATDEC)                                                                                                \
	CODE_ALU(op, ATINC)                                                                                                \
	CODE_ALU(op, INCAT)                                                                                                \
	CODE_ALU(op, DS)                                                                                                   \
	CODE_ALU(op, REG)                                                                                                  \
	CODE_ALU(op, IMM16)                                                                                                \
	CODE_ALU(op, AT16)                                                                                                 \
	CODE_ALU(op, AT6)                                                                                                  \
	CODE_ALU(op, ASR)                                                                                                  \
	CODE_ALU(op, SHIFT)
	CODES(ADD)
	CODES(ADC)
	CODES(SUB)
	CODES(SBC)
	CODES(CMP)
	CODES(NEG)
	CODES(XOR)
	CODES(LD)
	CODES(OR)
	CODES(AND)
	CODES(TST)
#undef CODES

k_STR_BP:
	addr = (r[5] + IMM6) & 0xffff;
	if (addr >= RAM_SIZE)
		goto slow;
	PUT(addr, r[OP_A]);
	DONE(6);
k_STR_AT:
	NEED_B();
	addr = r[OP_B];
	if (addr >= RAM_SIZE)
		goto slow;
	PUT(addr, r[OP_A]);
	DONE(6);
k_STR_ATDEC:
	NEED_B();
	addr = r[OP_B];
	if (addr >= RAM_SIZE)
		goto slow;
	PUT(addr, r[OP_A]);
	r[OP_B]--;
	DONE(6);
k_STR_ATINC:
	NEED_B();
	addr = r[OP_B];
	if (addr >= RAM_SIZE)
		goto slow;
	PUT(addr, r[OP_A]);
	r[OP_B]++;
	DONE(6);
k_STR_INCAT:
	NEED_B();
	addr = (uint16_t)(r[OP_B] + 1);
	if (addr >= RAM_SIZE)
		goto slow;
	PUT(addr, r[OP_A]);
	r[OP_B]++;
	DONE(6);
k_STR_AT16:
	NEED_B();
	addr = *ip;
	if (addr >= RAM_SIZE)
		goto slow;
	ip++;
	PUT(addr, r[OP_B]);
	DONE(7);
k_STR_AT6:
	PUT(IMM6, r[OP_A]);
	DONE(5);

	CODE_JUMP(JCC, !IS_C)
	CODE_JUMP(JCS, IS_C)
	CODE_JUMP(JSC, !IS_S)
	CODE_JUMP(JSS, IS_S)
	CODE_JUMP(JNE, !IS_Z)
	CODE_JUMP(JE, IS_Z)
	CODE_JUMP(JPL, !IS_N)
	CODE_JUMP(JMI, IS_N)
	CODE_JUMP(JBE, !IS_C || IS_Z)
	CODE_JUMP(JA, IS_C && !IS_Z)
	CODE_JUMP(JLE, IS_Z || IS_S)
	CODE_JUMP(JG, !IS_Z && !IS_S)
	CODE_JUMP(JVC, !IS_N == !IS_S)
	CODE_JUMP(JVS, !IS_N != !IS_S)
	CODE_JUMP(JMP, true)

k_GOTO: /* LD PC with the word that follows: the long jump inside a bank */
	if (ins != 0x9f0f)
		goto slow;
	addr = ((uint32_t)(ip + 1 - base) & 0x3f0000) | *ip;
	if (!NEAR(addr))
		goto slow;
	ip = base + addr;
	COUNT(5);
	JUMPED_BACK();
	if (total >= limit)
		goto out;
	NEXT();

k_POP:
{
	uint32_t count = ins >> 3 & 7, first = OP_A + 1, sp = r[0];

	if (OP_B || sp + count >= RAM_SIZE)
		goto slow;
	if (ins == 0x9a90) /* the end of a function */
	{
		this.sr.raw = ram[sp + 1];
		this.pc		= ram[sp + 2];
		r[0]		= (uint16_t)(sp + 2);
		COUNT_OR(8, lostSynced);
		if (total >= limit)
			return (total);
		addr = CPU_GetCSPC();
		if (!NEAR(addr) || (this.sr.raw & (SR_N | SR_Z)) == (SR_N | SR_Z))
			goto enter;
		ip = base + addr;
		FLAGS();
		NEXT();
	}
	if (first + count > 6)
		goto slow;
	for (uint32_t i = 0; i < count; i++)
		r[first + i] = ram[sp + 1 + i];
	r[0] = (uint16_t)(sp + count);
	DONE((int32_t)(2 * count + 4));
}
k_PSH:
{
	uint32_t count = ins >> 3 & 7, first = OP_A, sp = r[0];

	if (OP_B || first >= 6 || first < count || sp < count || sp >= RAM_SIZE)
		goto slow;
	for (uint32_t i = 0; i < count; i++)
		PUT(sp - i, r[first - i]);
	r[0] = (uint16_t)(sp - count);
	DONE((int32_t)(2 * count + 4));
}
k_CALL:
{
	uint32_t sp = r[0], to = IMM6 << 16 | *ip;

	if (sp < 2 || sp >= RAM_SIZE)
		goto slow;
	ip++;
	SYNC();
	PUT(sp, this.pc);
	PUT(sp - 1, this.sr.raw);
	r[0] = (uint16_t)(sp - 2);
	CPU_SetCSPC(to);
	COUNT_OR(9, lostSynced);
	if (total >= limit)
		return (total);
	if (!NEAR(to))
		goto enter;
	ip = base + to;
	NEXT();
}
k_MULU:
k_MULS:
{
	uint32_t x = r[OP_A], y = r[OP_B];

	if (OP_A >= 6 || OP_B >= 6)
		goto slow;
	if (ins & 0x100) /* the same sums as CPU_OpMULS */
		addr = x * (uint32_t)(int16_t)y - (x & 0x8000 ? y << 16 : 0);
	else
		addr = x * y;
	if (y & 0x8000)
		addr -= x << 16;
	r[3] = (uint16_t)addr;
	r[4] = (uint16_t)(addr >> 16);
	DONE(12);
}
}

#undef OP_A
#undef OP_B
#undef IMM6
#undef SYNC
#undef NEXT
#undef DISPATCH
#undef FLAGS
#undef NEAR
#undef COUNT
#undef COUNT_OR
#undef PUT
#undef JUMPED_BACK
#undef DONE
#undef LOAD
#undef NEED_B
#undef IN_BP
#undef IN_IMM6
#undef IN_AT
#undef IN_ATDEC
#undef IN_ATINC
#undef IN_INCAT
#undef IN_DS
#undef IN_REG
#undef IN_IMM16
#undef IN_AT16
#undef IN_AT6
#undef IN_ASR
#undef IN_SHIFT
#undef SUM
#undef DO_ADD
#undef DO_ADC
#undef DO_CMP
#undef DO_SUB
#undef DO_SBC
#undef DO_NEG
#undef DO_XOR
#undef DO_LD
#undef DO_OR
#undef DO_AND
#undef DO_TST
#undef CODE_ALU
#undef CODE_JUMP
#undef IS_C
#undef IS_S
#undef IS_N
#undef IS_Z
#undef RUN_NAME
#undef WATCH
