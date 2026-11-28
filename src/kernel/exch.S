#include <gint/config.h>

.global _gint_exch
.section .gint.exch, "ax"
.align 4

_gint_exch:
	sts.l	pr, @-r15

	/* Get the first word of the gint hardware array (HWMPU). If it has the
	   last bit set, we're SH3 */
	mov.l	.gint, r0
	mov.l	@r0, r0
	tst	#1, r0
	mov.l	.expevt_sh4, r6
	mov.l	.tra_sh4, r7
	bt	syscall
	mov.l	.expevt_sh3, r6
	mov.l	.tra_sh3, r7

syscall:
	/* If this is trapa #31, save context and run the syscall interface. */
	mov.l	@r6, r4
	mov.w	.expevt_trapa, r5
	mov.l	@r7, r0
	cmp/eq	r4, r5
	bf	catch
	cmp/eq	#31*4, r0
	bf	catch

	add	#-20, r15
	mov.l	.syscall_entry_plus1, r0
	mov	r15, r4
	mov.l	.callback, r1
	mov.l	@r1, r1
	jsr	@r1
	mov.l	r0, @r4

	bra	end
	add	#20, r15

catch:
#ifdef GINT_CRASH_QR
	/* Preserve the fault context before calling the exception catcher.
	   The frame is private to this invocation, including nested catches.
	   R0-R7 in the interrupted bank are accessible through Rn_BANK when
	   SSR.RB=0. For bank-1 faults they are not trustworthy (see decoder). */
	add	#-96, r15
	mov	r15, r0
	stc	r0_bank, r1
	mov.l	r1, @(0, r0)
	stc	r1_bank, r1
	mov.l	r1, @(4, r0)
	stc	r2_bank, r1
	mov.l	r1, @(8, r0)
	stc	r3_bank, r1
	mov.l	r1, @(12, r0)
	stc	r4_bank, r1
	mov.l	r1, @(16, r0)
	stc	r5_bank, r1
	mov.l	r1, @(20, r0)
	stc	r6_bank, r1
	mov.l	r1, @(24, r0)
	stc	r7_bank, r1
	mov.l	r1, @(28, r0)
	mov.l	r8, @(32, r0)
	mov.l	r9, @(36, r0)
	mov.l	r10, @(40, r0)
	mov.l	r11, @(44, r0)
	mov.l	r12, @(48, r0)
	mov.l	r13, @(52, r0)
	mov.l	r14, @(56, r0)
	mov	r15, r1
	add	#100, r1
	mov.l	r1, @(60, r0)
	add	#64, r0
	stc	gbr, r1
	mov.l	r1, @r0
	sts	pr, r1
	mov.l	r1, @(4, r0)
	sts	mach, r1
	mov.l	r1, @(8, r0)
	sts	macl, r1
	mov.l	r1, @(12, r0)
	stc	spc, r1
	mov.l	r1, @(16, r0)
	stc	ssr, r1
	mov.l	r1, @(20, r0)
	mov.l	@r7, r1
	shlr2	r1
	mov.l	r1, @(28, r0)
	mov.l	.gint, r1
	mov.l	@r1, r1
	mov	r1, r2
	mov	#1, r1
	tst	r1, r2
	mov.l	.tea_sh4, r1
	bt	1f
	mov.l	.tea_sh3, r1
1:
	mov.l	@r1, r1
	mov.l	r1, @(24, r0)
#endif
	/* Panic if the catcher is NULL */
	mov.l	.catcher, r0
	mov.l	r4, @-r15
	mov.l	@r0, r0
	tst	r0, r0
	bf	1f
	bra	panic
	mov.l	@r15+, r4
1:

	/* Set BL=0, IMASK=15 */
	stc	sr, r7
	mov.l	r7, @-r15
	mov.l	.SR_set_IMASK, r1
	or	r7, r1
	mov.l	.SR_clear_BL, r2
	and	r2, r1
	ldc	r1, sr

	/* Call the catcher and leave if it returns zero (exception handled) */
	jsr	@r0
	nop

	ldc.l	@r15+, sr
	tst	r0, r0
	bf.s	panic
	mov.l	@r15+, r4
#ifdef GINT_CRASH_QR
	add	#96, r15
#endif
	bra	end
	nop

panic:
#ifdef GINT_CRASH_QR
	/* Commit the saved frame only for an unhandled exception. Restore
	   the original stack layout before following the existing panic path. */
	mov.l	.crash_context, r0
	mov	#24, r1
2:
	mov.l	@r15+, r2
	mov.l	r2, @r0
	add	#4, r0
	dt	r1
	bf	2b
	mov	#1, r1
	mov.l	r1, @r0
#endif
	/* RTE to the panic function, but manually, so that SPC is preserved */
	ldc	r4, r4_bank
	lds.l	@r15+, pr

	/* Here we switch banks so r0..r7 change meaning! */
	stc	ssr, r0
	ldc	r0, sr

	mov.l	.panic, r0
	mov.l	@r0, r0
	jmp	@r0
	nop

end:
	lds.l	@r15+, pr
	rte
	nop

.align 4

.gint:
	.long	_gint
.expevt_sh4:
	.long	0xff000024
.expevt_sh3:
	.long	0xffffffd4
.catcher:
	.long	_gint_exc_catcher
.panic:
	.long	_gint_exc_panic
.SR_set_IMASK:
	.long	(0xf << 4)
.SR_clear_BL:
	.long	~(1 << 28)
.callback:
	.long	_gint_inth_callback
.syscall_entry_plus1:
	.long	_syscall_entry + 1
.tra_sh3:
	.long	0xffffffd0
.tra_sh4:
	.long	0xff000020
#ifdef GINT_CRASH_QR
.crash_context:
	.long	_gint_crash_context
.tea_sh4:
	.long	0xff00000c
.tea_sh3:
	.long	0xfffffffc
#endif
.expevt_trapa:
	.word	0x160
