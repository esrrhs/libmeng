.text

#if defined(__ELF__)
.hidden swap_context
.hidden _swap_context
.hidden ini_context
.hidden _ini_context
#endif
.globl swap_context
.globl _swap_context
#if defined(__ELF__)
.type swap_context, %function
#endif
swap_context:
_swap_context:
	/* x0 = old_context, x1 = new_context */

	/* Save callee-saved registers into x0 */
	stp	x19, x20, [x0, #0]
	stp	x21, x22, [x0, #16]
	stp	x23, x24, [x0, #32]
	stp	x25, x26, [x0, #48]
	stp	x27, x28, [x0, #64]
	stp	x29, x30, [x0, #80]
	mov	x2, sp
	str	x2, [x0, #96]
	stp	d8,  d9,  [x0, #104]
	stp	d10, d11, [x0, #120]
	stp	d12, d13, [x0, #136]
	stp	d14, d15, [x0, #152]

	/* Restore callee-saved registers from x1 */
	ldp	x19, x20, [x1, #0]
	ldp	x21, x22, [x1, #16]
	ldp	x23, x24, [x1, #32]
	ldp	x25, x26, [x1, #48]
	ldp	x27, x28, [x1, #64]
	ldp	x29, x30, [x1, #80]
	ldr	x2, [x1, #96]
	mov	sp, x2
	ldp	d8,  d9,  [x1, #104]
	ldp	d10, d11, [x1, #120]
	ldp	d12, d13, [x1, #136]
	ldp	d14, d15, [x1, #152]

	ret

.globl ini_context
.globl _ini_context
#if defined(__ELF__)
.type ini_context, %function
#endif
ini_context:
_ini_context:
	ret

#if defined(__linux__) && defined(__ELF__)
.section .note.GNU-stack,"",%progbits
#endif
