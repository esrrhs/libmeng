.text
.globl swap_context
.globl _swap_context
#if defined(_WIN32)
.def _swap_context; .scl 2; .type 32; .endef
.def swap_context; .scl 2; .type 32; .endef
#endif
_swap_context:
swap_context:
	movl	4(%esp), %eax   /* old_context */
	movl	8(%esp), %edx   /* new_context */

	movl	%ebx, 0(%eax)
	movl	%ebp, 4(%eax)
	movl	%esi, 8(%eax)
	movl	%edi, 12(%eax)

	leal	4(%esp), %ecx
	movl	%ecx, 16(%eax)

	movl	(%esp), %ecx
	movl	%ecx, 20(%eax)

	/*
	 * Windows x86 TEB fields via FS (offsets differ from x64 GS).
	 *   StackBase            fs:0x04
	 *   StackLimit           fs:0x08
	 *   FiberData            fs:0x10
	 *   DeallocationStack    fs:0xe0c
	 *   GuaranteedStackBytes fs:0xf78
	 */
	movl	%fs:0x04, %ecx
	movl	%ecx, 24(%eax)
	movl	%fs:0x08, %ecx
	movl	%ecx, 28(%eax)
	movl	%fs:0xe0c, %ecx
	movl	%ecx, 32(%eax)
	movl	%fs:0x10, %ecx
	movl	%ecx, 36(%eax)
	movl	%fs:0xf78, %ecx
	movl	%ecx, 40(%eax)

	movl	0(%edx), %ebx
	movl	4(%edx), %ebp
	movl	8(%edx), %esi
	movl	12(%edx), %edi

	movl	24(%edx), %ecx
	movl	%ecx, %fs:0x04
	movl	28(%edx), %ecx
	movl	%ecx, %fs:0x08
	movl	32(%edx), %ecx
	movl	%ecx, %fs:0xe0c
	movl	36(%edx), %ecx
	movl	%ecx, %fs:0x10
	movl	40(%edx), %ecx
	movl	%ecx, %fs:0xf78

	movl	16(%edx), %esp
	pushl	20(%edx)

	ret

.globl ini_context
.globl _ini_context
#if defined(_WIN32)
.def _ini_context; .scl 2; .type 32; .endef
.def ini_context; .scl 2; .type 32; .endef
#endif
_ini_context:
ini_context:
	ret
