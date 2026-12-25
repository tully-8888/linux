/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2012 ARM Ltd.
 */

#include <linux/linkage.h>
#include <linux/sizes.h>

#include <asm/asm-offsets.h>
#include <asm/asm-uaccess.h>
#include <asm/assembler.h>
#include <asm/cache.h>

/*
 * Copy to user space from a kernel buffer (alignment handled by the hardware)
 *
 * Parameters:
 *	x0 - to
 *	x1 - from
 *	x2 - n
 * Returns:
 *	x0 - bytes not copied
 */
	.macro ldrb1 reg, ptr, val
	ldrb  \reg, [\ptr], \val
	.endm

	.macro strb1 reg, ptr, val
	user_ldst 9998f, sttrb, \reg, \ptr, \val
	.endm

	.macro ldrh1 reg, ptr, val
	ldrh  \reg, [\ptr], \val
	.endm

	.macro strh1 reg, ptr, val
	user_ldst 9997f, sttrh, \reg, \ptr, \val
	.endm

	.macro ldr1 reg, ptr, val
	ldr \reg, [\ptr], \val
	.endm

	.macro str1 reg, ptr, val
	user_ldst 9997f, sttr, \reg, \ptr, \val
	.endm

	.macro ldp1 reg1, reg2, ptr, val
	ldp \reg1, \reg2, [\ptr], \val
	.endm

	.macro stp1 reg1, reg2, ptr, val
	user_stp 9997f, \reg1, \reg2, \ptr, \val
	.endm

	.macro cpy1 dst, src, count
	.arch_extension mops
	USER_CPY(9997f, 1, cpyfpwt [\dst]!, [\src]!, \count!)
	USER_CPY(9996f, 1, cpyfmwt [\dst]!, [\src]!, \count!)
	USER_CPY(9996f, 1, cpyfewt [\dst]!, [\src]!, \count!)
	.endm

#ifndef CONFIG_KASAN_HW_TAGS
#define LARGE_COPY_MIN SZ_16K
#endif

end	.req	x5
srcin	.req	x15
SYM_FUNC_START(__arch_copy_to_user)
	add	end, x0, x2
	mov	srcin, x1
#include "copy_template.S"
	mov	x0, #0
	ret

#ifdef LARGE_COPY_MIN
	/*
	 * Store pairs only where privileged stores check the same permissions
	 * as STTR. Keep tag checks, protection keys and GCS on the usual path.
	 * raw_copy_to_user() has already masked the user pointer.
	 */
.Llarge_copy:
alternative_if ARM64_HAS_S1POE
	b	.Lnormal_copy
alternative_else_nop_endif
alternative_if ARM64_HAS_GCS
	b	.Lnormal_copy
alternative_else_nop_endif
#ifdef CONFIG_ARM64_MTE
	get_current_task tmp1
	ldr	tmp1, [tmp1, #THREAD_SCTLR_USER]
	tst	tmp1, #SCTLR_EL1_TCF0_MASK
	b.ne	.Lnormal_copy
#endif
	/* A pair must never straddle a page or a tag granule. */
1:	tst	dst, #15
	b.eq	2f
	ldrb	tmp1w, [src], #1
	USER(9998f, sttrb tmp1w, [dst])
	add	dst, dst, #1
	sub	count, count, #1
	b	1b
2:	/* LDNP may ignore the address dependency on src. */
	dmb	ishld
alternative_if ARM64_HAS_PAN
	SET_PSTATE_PAN(0)
alternative_else_nop_endif
	/* Each completed pair advances dst, including on the fault path. */
3:	ldnp	A_l, A_h, [src]
	ldnp	B_l, B_h, [src, #16]
	ldnp	C_l, C_h, [src, #32]
	ldnp	D_l, D_h, [src, #48]
	USER(9995f, stp A_l, A_h, [dst], #16)
	USER(9995f, stp B_l, B_h, [dst], #16)
	USER(9995f, stp C_l, C_h, [dst], #16)
	USER(9995f, stp D_l, D_h, [dst], #16)
	add	src, src, #64
	sub	count, count, #64
	cmp	count, #64
	b.hs	3b
4:	cmp	count, #16
	b.lo	5f
	ldp	A_l, A_h, [src], #16
	USER(9995f, stp A_l, A_h, [dst], #16)
	sub	count, count, #16
	b	4b
5:
alternative_if ARM64_HAS_PAN
	SET_PSTATE_PAN(1)
alternative_else_nop_endif
	b	.Ltiny15

9995:
alternative_if ARM64_HAS_PAN
	SET_PSTATE_PAN(1)
alternative_else_nop_endif
	b	9998f
#endif

	// Exception fixups
9996:	b.cs	9997f
	// Registers are in Option A format
	add	dst, dst, count
9997:	cmp	dst, dstin
	b.ne	9998f
	// Before being absolutely sure we couldn't copy anything, try harder
	ldrb	tmp1w, [srcin]
USER(9998f, sttrb tmp1w, [dst])
	add	dst, dst, #1
9998:	sub	x0, end, dst			// bytes not copied
	ret
SYM_FUNC_END(__arch_copy_to_user)
EXPORT_SYMBOL(__arch_copy_to_user)
