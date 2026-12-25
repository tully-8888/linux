/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2012 ARM Ltd.
 */

#include <linux/linkage.h>
#include <linux/sizes.h>

#include <asm/asm-uaccess.h>
#include <asm/assembler.h>
#include <asm/cache.h>

/*
 * Copy from user space to a kernel buffer (alignment handled by the hardware)
 *
 * Parameters:
 *	x0 - to
 *	x1 - from
 *	x2 - n
 * Returns:
 *	x0 - bytes not copied
 */

	.macro ldrb1 reg, ptr, val
	user_ldst 9998f, ldtrb, \reg, \ptr, \val
	.endm

	.macro strb1 reg, ptr, val
	strb \reg, [\ptr], \val
	.endm

	.macro ldrh1 reg, ptr, val
	user_ldst 9997f, ldtrh, \reg, \ptr, \val
	.endm

	.macro strh1 reg, ptr, val
	strh \reg, [\ptr], \val
	.endm

	.macro ldr1 reg, ptr, val
	user_ldst 9997f, ldtr, \reg, \ptr, \val
	.endm

	.macro str1 reg, ptr, val
	str \reg, [\ptr], \val
	.endm

	.macro ldp1 reg1, reg2, ptr, val
	user_ldp 9997f, \reg1, \reg2, \ptr, \val
	.endm

	.macro stp1 reg1, reg2, ptr, val
	stp \reg1, \reg2, [\ptr], \val
	.endm

	.macro cpy1 dst, src, count
	.arch_extension mops
	USER_CPY(9997f, 0, cpyfprt [\dst]!, [\src]!, \count!)
	USER_CPY(9996f, 0, cpyfmrt [\dst]!, [\src]!, \count!)
	USER_CPY(9996f, 0, cpyfert [\dst]!, [\src]!, \count!)
	.endm

#define LARGE_COPY_MIN SZ_16K

end	.req	x5
srcin	.req	x15
SYM_FUNC_START(__arch_copy_from_user)
	add	end, x0, x2
	mov	srcin, x1
#include "copy_template.S"
	mov	x0, #0				// Nothing to copy
	ret

	/*
	 * Keep every user access unprivileged. Align the source to avoid
	 * crossing a page with any one load.
	 */
.Llarge_copy:
	tst	src, #7
	b.eq	1f
	USER(9998f, ldtrb tmp1w, [src])
	strb	tmp1w, [dst], #1
	add	src, src, #1
	sub	count, count, #1
	b	.Llarge_copy
1:	USER(2f, ldtr A_l, [src])
	USER(2f, ldtr A_h, [src, #8])
	USER(2f, ldtr B_l, [src, #16])
	USER(2f, ldtr B_h, [src, #24])
	USER(2f, ldtr C_l, [src, #32])
	USER(2f, ldtr C_h, [src, #40])
	USER(2f, ldtr D_l, [src, #48])
	USER(2f, ldtr D_h, [src, #56])
	stp	A_l, A_h, [dst]
	stp	B_l, B_h, [dst, #16]
	stp	C_l, C_h, [dst, #32]
	stp	D_l, D_h, [dst, #48]
	add	src, src, #64
	add	dst, dst, #64
	sub	count, count, #64
	cmp	count, #64
	b.hs	1b
	/*
	 * No store in a faulting block has executed. Drain its readable
	 * prefix with the same unprivileged loads as the short tail.
	 */
2:	cmp	count, #8
	b.lo	.Ltiny15
	USER(9998f, ldtr tmp1, [src])
	str	tmp1, [dst], #8
	add	src, src, #8
	sub	count, count, #8
	b	2b

	// Exception fixups
9996:	b.cs	9997f
	// Registers are in Option A format
	add	dst, dst, count
9997:	cmp	dst, dstin
	b.ne	9998f
	// Before being absolutely sure we couldn't copy anything, try harder
USER(9998f, ldtrb tmp1w, [srcin])
	strb	tmp1w, [dst], #1
9998:	sub	x0, end, dst			// bytes not copied
	ret
SYM_FUNC_END(__arch_copy_from_user)
EXPORT_SYMBOL(__arch_copy_from_user)
