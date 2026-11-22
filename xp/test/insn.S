// x86 instruction snippets for insn.c. Each snippet loads a random machine state, runs a few instructions and
// stores the state back; insn.c runs it on the host CPU (x86 hosts) and in the emulator and compares the results.
// Assembled into x86 hosts as is and, for ARM, embedded as the insn_x86.h blob.
#define FLG 24
#define CW 28
#define SW 30
#define MXCSR 32
#define MM 48
#define XMM 112
#define MEM 240
#define M(n) (MEM + (n))(%ebp)

// groups, matching insn.c
#define INT 0
#define CMOV 1
#define X87 2
#define MMX 3
#define SSE 4
#define SSE2 5
#define SSE3 6
#define SSSE3 7
// options: register class, inputs restricted to [-1, 1] and low result bits ignored, random rounding mode,
// results are floats or doubles whose NaN payloads (and single-precision denormals) are not compared
#define C_X87 0x100
#define C_VEC 0x200
#define APPROX 0x400
#define RC 0x800
#define F32 0x1000
#define F64 0x2000
// eflags masks
#define ARITH 0x8d5
#define LOGIC 0x8c5
#define SZPC 0xc5

    .text 0
    .globl insn_blob, insn_blob_end
insn_blob:
    .long (tests_end - tests) / 16
tests:

// T name, group, eflags mask, options: starts a snippet; E ends it.
.macro T name, group, flags=0, opts=0
    .text 2
name\@: .asciz "\name"
    .text 0
    .long code\@ - insn_blob, name\@ - insn_blob, \flags, \group | \opts
    .text 1
code\@:
    push %ebp; push %ebx; push %esi; push %edi
    mov 20(%esp), %ebp
    .set class, (\opts) & (C_X87 | C_VEC)
    .if class == C_X87
    call enter_x87
    .elseif class == C_VEC
    call enter_vec
    .else
    call enter_int
    .endif
.endm
.macro E
    pushf; popl FLG(%ebp)  // before the call: flags are not live across one for the dynarec (safeflags=1)
    .if class == C_X87
    call leave_x87
    .elseif class == C_VEC
    call leave_vec
    .else
    call leave_int
    .endif
    pop %edi; pop %esi; pop %ebx; pop %ebp
    ret
.endm
.macro TF name, flags=0, opts=0
    T "\name", X87, \flags, C_X87 | \opts
.endm
.macro TV name, group, flags=0, opts=0
    T "\name", \group, \flags, C_VEC | \opts
.endm
// keeps the masked flags of an intermediate step in memory
.macro SAVEF slot, mask
    pushf; andl $\mask, (%esp); popl M(\slot)
.endm

    .text 1
enter_x87:
    fninit; fldcw CW(%ebp)
    jmp enter_int
enter_vec:
    ldmxcsr MXCSR(%ebp)
    .irp i, 0, 1, 2, 3, 4, 5, 6, 7
    movq MM + 8 * \i(%ebp), %mm\i
    movups XMM + 16 * \i(%ebp), %xmm\i
    .endr
enter_int:
    pushl FLG(%ebp); popf
    mov 0(%ebp), %eax; mov 4(%ebp), %ecx; mov 8(%ebp), %edx; mov 12(%ebp), %ebx; mov 16(%ebp), %esi; mov 20(%ebp), %edi
    ret
leave_x87:
    fnstsw SW(%ebp); fninit
    jmp leave_int
leave_vec:
    stmxcsr MXCSR(%ebp)
    .irp i, 0, 1, 2, 3, 4, 5, 6, 7
    movq %mm\i, MM + 8 * \i(%ebp)
    movups %xmm\i, XMM + 16 * \i(%ebp)
    .endr
    emms
    push $0x1f80; ldmxcsr (%esp); lea 4(%esp), %esp
leave_int:
    mov %eax, 0(%ebp); mov %ecx, 4(%ebp); mov %edx, 8(%ebp); mov %ebx, 12(%ebp); mov %esi, 16(%ebp); mov %edi, 20(%ebp)
    ret

// ---- integer ----
.irp op, add, adc, sub, sbb, cmp, and, or, xor, test
    .ifc \op, test
    .set mask, LOGIC
    .else
    .ifc \op, and
    .set mask, LOGIC
    .else
    .ifc \op, or
    .set mask, LOGIC
    .else
    .ifc \op, xor
    .set mask, LOGIC
    .else
    .set mask, ARITH
    .endif; .endif; .endif; .endif
T "\op r32", INT, mask
    \op %ecx, %eax; SAVEF 60, mask
    \op M(0), %edx; SAVEF 56, mask
    \op %ebx, M(4)
E
T "\op r8 r16", INT, mask
    \op\()b %cl, %al; SAVEF 60, mask
    \op\()b %dh, %bl; SAVEF 56, mask
    \op\()b M(1), %ah; SAVEF 52, mask
    \op\()w %si, %di; SAVEF 48, mask
    \op\()w %dx, M(6)
E
T "\op imm", INT, mask
    \op\()l $-3, %esi; SAVEF 60, mask
    \op\()l $0x12345678, %edi; SAVEF 56, mask
    \op\()b $0x81, %al; SAVEF 52, mask
    \op\()w $0x7fff, %cx; SAVEF 48, mask
    \op\()l $1, M(8)
E
.endr
.irp op, inc, dec, neg, not
T "\op", INT, ARITH
    \op %eax; SAVEF 60, ARITH
    \op\()b %ch; SAVEF 56, ARITH
    \op\()w %dx; SAVEF 52, ARITH
    \op\()l M(0)
E
.endr
.irp op, shl, shr, sar, rol, ror, rcl, rcr
    .ifc \op, \op
    .set by1, 0x8c5; .set bycl, SZPC
    .endif
    .ifc \op, rol
    .set by1, 0x801; .set bycl, 1
    .endif
    .ifc \op, ror
    .set by1, 0x801; .set bycl, 1
    .endif
    .ifc \op, rcl
    .set by1, 0x801; .set bycl, 1
    .endif
    .ifc \op, rcr
    .set by1, 0x801; .set bycl, 1
    .endif
T "\op 1", INT, by1
    \op %eax; SAVEF 60, by1
    \op\()b %dl; SAVEF 56, by1
    \op\()w %si; SAVEF 52, by1
    \op\()l M(0)
E
T "\op cl", INT, bycl
    \op %cl, %eax; SAVEF 60, bycl
    \op\()l %cl, M(0); SAVEF 56, bycl
    and $15, %ecx; \op\()w %cl, %si; SAVEF 52, bycl
    and $7, %ecx; \op\()b %cl, %dh
E
T "\op cl any count", INT
    \op\()b %cl, %al
    \op\()w %cl, %dx
    \op\()b %cl, M(5)
E
T "\op imm", INT, bycl
    \op $5, %esi; SAVEF 60, bycl
    \op $31, %edi; SAVEF 56, bycl
    \op\()b $3, %bl; SAVEF 52, bycl
    \op\()w $9, %dx; SAVEF 48, bycl
    \op\()l $17, M(4)
E
.endr
.irp op, shld, shrd
T "\op", INT, SZPC
    \op $7, %ecx, %eax; SAVEF 60, SZPC
    \op $31, %ebx, M(0); SAVEF 56, SZPC
    \op %cl, %edx, %esi; SAVEF 52, SZPC
    \op %cl, %edi, M(4); SAVEF 48, SZPC
    \op\()w $5, %bx, %dx
E
.endr
T "mul", INT, 0x801
    mul %ecx; SAVEF 60, 0x801
    mulb %bl; SAVEF 56, 0x801
    mulw %si; SAVEF 52, 0x801
    mull M(0)
E
T "imul", INT, 0x801
    imul %ecx; SAVEF 60, 0x801
    imul %ebx, %esi; SAVEF 56, 0x801
    imul $-77, %edi, %ebx; SAVEF 52, 0x801
    imul $0x12345, M(0), %ecx; SAVEF 48, 0x801
    imulw %cx, %dx; SAVEF 44, 0x801
    imulb %dh
E
T "div", INT
    or $1, %ecx; cmp %ecx, %edx; jb 1f; xor %edx, %edx; 1: div %ecx
    mov %esi, %eax; or $1, %bx; xor %edx, %edx; divw %bx
    mov %edi, %eax; orb $1, M(0); xor %ah, %ah; divb M(0)
E
T "idiv", INT
    cdq; or $1, %ecx; cmp $-1, %ecx; jne 1f; mov $3, %ecx; 1: idiv %ecx
    mov %esi, %eax; cwd; or $2, %bx; and $-2, %bx; idivw %bx  # never 0 or -1
    movsbw %dl, %ax; orb $2, M(0); andb $-2, M(0); idivb M(0)
E
T "bsf bsr", INT, 0x40
    bsf %ecx, %eax; SAVEF 60, 0x40
    bsr M(0), %edx; SAVEF 56, 0x40
    bsfw %si, %di; SAVEF 52, 0x40
    bsr %ebx, %ebx
E
T "bt bts btr btc", INT, 1
    bt %ecx, %eax; SAVEF 60, 1
    bts %edx, %ebx; SAVEF 56, 1
    btr $7, %esi; SAVEF 52, 1
    btc $33, %edi; SAVEF 48, 1
    and $255, %ecx; btc %ecx, M(0); SAVEF 44, 1
    btsw %dx, %ax; SAVEF 40, 1
    btrl $9, M(4)
E
T "bswap xchg", INT
    bswap %eax; bswap %edx; xchg %ecx, %esi; xchg %bl, %bh; xchgw %di, %ax; xchg %edx, M(0)
E
T "xadd cmpxchg", INT, ARITH
    xadd %ebx, %esi; SAVEF 60, ARITH
    xaddb %cl, M(8); SAVEF 56, ARITH
    cmpxchg %edi, %edx; SAVEF 52, ARITH
    cmpxchg %ecx, M(0); SAVEF 48, ARITH
    mov M(12), %eax; cmpxchg %ebx, M(12); SAVEF 44, ARITH
    cmpxchgw %si, M(4)
E
T "cmpxchg8b", INT, 0x40
    cmpxchg8b M(0); SAVEF 60, 0x40
    mov M(8), %eax; mov M(12), %edx; cmpxchg8b M(8)
E
T "movzx movsx cwde cdq", INT
    movzbl %cl, %eax; movzwl M(0), %ebx; movsbl %dh, %esi; movswl %di, %edi; movsbw M(2), %cx
    mov %esi, M(4); cwde; mov %eax, M(8); cbw; mov %eax, M(12); cdq; mov %edx, M(16); cwd
E
T "lea", INT
    lea 0x12(%ecx, %edx, 4), %eax; lea (%ebx, %ebx, 8), %esi; lea -1(, %edi, 2), %edi; lea 0x7fffffff(%ecx), %edx
    leaw 3(%ebx, %esi), %cx
E
T "setcc jcc", INT
    .set i, 0
    .irp cc, o, no, b, ae, e, ne, be, a, s, ns, p, np, l, ge, le, g
    set\cc M(i)
    movb $0, M(16 + i); j\cc 1f; movb $1, M(16 + i); 1:
    .set i, i + 1
    .endr
E
T "cmovcc", CMOV
    .set i, 0
    .irp cc, o, no, b, ae, e, ne, be, a, s, ns, p, np, l, ge, le, g
    mov %edx, %eax; cmov\cc %ecx, %eax; cmov\cc M(i), %bx; mov %eax, M(i)
    .set i, i + 4
    .endr
E
T "lahf sahf cmc stc clc", INT, ARITH
    lahf; mov %ah, M(0); cmc; SAVEF 60, ARITH
    mov %bl, %ah; sahf; SAVEF 56, ARITH
    stc; SAVEF 52, ARITH
    clc; SAVEF 48, ARITH
    cmc
E
T "daa das", INT, 0xd5
    daa; SAVEF 60, 0xd5
    mov %ecx, %eax; sahf; das
E
T "aaa aas", INT, 0x11
    aaa; SAVEF 60, 0x11
    mov %ecx, %eax; aas
E
T "aam aad", INT, 0xc4
    aam; SAVEF 60, 0xc4
    mov %ecx, %eax; aad; SAVEF 56, 0xc4
    mov %edx, %eax; aam $16
E
T "push pop", INT
    push %eax; pushw %cx; pushl M(0); popl M(4); popw %si; pop %edi
    pushl $-5; pop %ebx
E

// ---- strings: esi and edi point into the state and are stored relative to it ----
.macro STR_END
    cld; sub %ebp, %esi; sub %ebp, %edi
.endm
T "rep movs", INT
    lea M(0), %esi; lea M(32), %edi; and $15, %ecx; rep movsb
    and $3, %edx; mov %edx, %ecx; rep movsl
    movsw
    STR_END
E
T "rep movs down", INT
    std; lea M(31), %esi; lea M(63), %edi; and $15, %ecx; rep movsb
    sub $3, %esi; sub $3, %edi; and $3, %edx; mov %edx, %ecx; rep movsl
    STR_END
E
T "rep stos lods", INT
    lea M(0), %edi; and $15, %ecx; rep stosb
    and $7, %edx; mov %edx, %ecx; rep stosl
    stosw
    lea M(8), %esi; lodsb; lodsw; mov %eax, %ebx; lodsl
    std; lea M(60), %edi; and $7, %ebx; mov %ebx, %ecx; rep stosl
    STR_END
E
T "repe cmps", INT, ARITH
    lea M(0), %esi; lea M(32), %edi; and $15, %ecx; rep movsb
    lea M(0), %esi; lea M(32), %edi; and $15, %edx; lea 1(%edx), %ecx; repe cmpsb; SAVEF 28, ARITH
    sub %ebp, %esi; mov %esi, M(24); sub %ebp, %edi; mov %edi, M(20); mov %ecx, M(16)
    lea M(32), %esi; lea M(0), %edi; mov $4, %ecx; repne cmpsl
    STR_END
E
T "repne scas", INT, ARITH
    lea M(0), %esi; and $15, %edx; mov MEM(%ebp, %edx), %al; lea M(0), %edi; mov $16, %ecx; repne scasb; SAVEF 60, ARITH
    sub %ebp, %edi; mov %edi, M(56); mov %ecx, M(52)
    lea M(0), %edi; mov $8, %ecx; repe scasw
    STR_END
E

// ---- x87, at the Windows default 53-bit precision ----
.irp op, add, sub, subr, mul, div, divr
TF "f\op"
    fldl M(0); f\op\()l M(8); fstpl M(32)
    flds M(16); f\op\()s M(20); fstpl M(40)
    fldl M(24); fldl M(0); f\op %st(1), %st; f\op %st, %st(1); fstpl M(48)
    fldl M(8); f\op\()p %st, %st(1); fstpl M(56)
E
TF "fi\op"
    fldl M(0); fi\op\()l M(8); fstpl M(32)
    flds M(16); fi\op\()s M(20); fstpl M(40)
E
.endr
TF "fadd fmul fdiv any rounding", 0, RC
    fldl M(0); faddl M(8); fstpl M(32)
    fldl M(8); fmull M(16); fstpl M(40)
    fldl M(16); fdivl M(24); fstpl M(48)
    flds M(4); fmuls M(12); fstps M(56)
    flds M(20); fsqrt; fstps M(60)
E
TF "fld fst", 0, RC
    flds M(0); fstpl M(32)
    fldl M(8); fsts M(40); fstpl M(44)
    fldl M(16); fst %st(1); fstp %st(0); fstl M(52); fstp %st(0)
    fldl M(24); fstps M(60)
E
TF "fld fstp 80-bit"
    fldt M(0); fstpl M(32)
    fldl M(16); fstpt M(40)
    flds M(24); fstpt M(50)
E
TF "fild"
    filds M(0); fstpl M(32)
    fildl M(4); fstpl M(40)
    fildll M(8); fstpl M(48)
E
TF "fild 64-bit rounding", 0, RC
    fildll M(8); fstpl M(32)
    fildll M(16); fstps M(40)
E
TF "fist fistp", 0, RC
    fldl M(0); fistl M(32); fistps M(36)
    fldl M(8); fistpll M(40)
    flds M(16); fistpl M(48)
    fldl M(24); fists M(52); fistpl M(56)
E
TF "frndint", 0, RC
    fldl M(0); frndint; fstpl M(32)
    fldl M(8); frndint; fstpl M(40)
    flds M(16); frndint; fstpl M(48)
E
TF "fchs fabs fsqrt fxch"
    fldl M(0); fchs; fstpl M(32)
    fldl M(8); fabs; fstpl M(40)
    fldl M(16); fsqrt; fstpl M(48)
    flds M(24); fsqrt; fstps M(28)
    fldl M(0); fldl M(8); fxch; fstpl M(56); fstpl M(0)
E
TF "fcom fucom ftst", 0
    fldl M(0); fcoml M(8); fnstsw %ax; and $0x4700, %ax; mov %ax, M(32)
    fcoms M(16); fnstsw %ax; and $0x4700, %ax; mov %ax, M(34)
    fldl M(24); fcom %st(1); fnstsw %ax; and $0x4700, %ax; mov %ax, M(36)
    fucom %st(1); fnstsw %ax; and $0x4700, %ax; mov %ax, M(38)
    fucomp; fnstsw %ax; and $0x4700, %ax; mov %ax, M(40)
    ftst; fnstsw %ax; and $0x4700, %ax; mov %ax, M(42)
    fcomp %st(0); fnstsw %ax; and $0x4700, %ax; mov %ax, M(44)
    fldl M(0); fldl M(8); fcompp; fnstsw %ax; and $0x4700, %ax; mov %ax, M(46)
    fldl M(16); fldl M(24); fucompp; fnstsw %ax; and $0x4700, %ax; mov %ax, M(48)
    fldl M(0); ficoml M(8); fnstsw %ax; and $0x4700, %ax; mov %ax, M(50)
    ficomps M(12); fnstsw %ax; sahf; setb M(52); sete M(53); setp M(54); seta M(55)
    andl $0x45004500, M(32); andl $0x45004500, M(36); andl $0x45004500, M(40)
    andl $0x45004500, M(44); andl $0x45004500, M(48); andw $0x4500, M(50)
E
TF "fcomi fucomi", 0x45
    fldl M(0); fldl M(8); fcomi %st(1), %st; SAVEF 60, 0x45
    fucomi %st(1), %st; SAVEF 56, 0x45
    fcomip %st(1), %st; SAVEF 52, 0x45
    fldl M(16); fucomip %st(1), %st
E
TF "fxam", 0
    .irp n, 0, 8, 16, 24
    fldl M(\n); fxam; fnstsw %ax; and $0x4700, %ax; mov %ax, M(32 + \n / 4); fstp %st(0)
    .endr
    flds M(4); fxam; fnstsw %ax; and $0x4700, %ax; mov %ax, M(40); fstp %st(0)
    fxam; fnstsw %ax; and $0x4500, %ax; mov %ax, M(42)
E
TF "fcmov", 0
    .set i, 0
    .irp cc, b, e, be, u, nb, ne, nbe, nu
    fldl M(0); fldl M(8); fcmov\cc %st(1), %st; fstpl M(i); fstp %st(0)
    .set i, i + 8
    .endr
E
TF "fld constants"
    fld1; fstpl M(0); fldz; fstpl M(8); fldpi; fstpl M(16); fldl2e; fstpl M(24)
    fldl2t; fstpl M(32); fldlg2; fstpl M(40); fldln2; fstpl M(48)
E
TF "fnstcw fnstsw fldcw", 0
    fnstcw M(0); fldl M(8); fldl M(16); fnstsw M(4); fnstsw %ax; and $0x7d00, %eax; mov %ax, M(6); andl $0x7d007d00, M(4)
    movw $0x0e7f, M(8); fldcw M(8); fldl M(16); fistpl M(12); fnstcw M(10)
E
TF "fscale fxtract"
    fldl M(0); fldl M(8); fscale; fstpl M(32); fstpl M(40)
    fldl M(16); fxtract; fstpl M(48); fstpl M(56)
E
TF "fprem fprem1"
    fldl M(0); fldl M(8); 1: fprem; fnstsw %ax; test $4, %ah; jnz 1b; and $0x4700, %ax; mov %ax, M(30)
    fstpl M(32); fstpl M(40)
    fldl M(16); fldl M(24); 1: fprem1; fnstsw %ax; test $4, %ah; jnz 1b; and $0x4700, %ax; mov %ax, M(28)
    fstpl M(48); fstpl M(56)
E
TF "f2xm1 fyl2x fyl2xp1", 0, APPROX
    fldl M(0); f2xm1; fstpl M(32)
    fldl M(8); fldl M(16); fabs; fyl2x; fstpl M(40)
    fldl M(24); fldl M(0); fmul %st(0), %st; fmull M(16); fyl2xp1; fstpl M(48)
E
TF "fsin fcos fptan fpatan", 0, APPROX
    fldl M(0); fsin; fstpl M(32)
    fldl M(8); fcos; fstpl M(40)
    fldl M(16); fsincos; fstpl M(48); fstpl M(56)
    fldl M(24); fptan; fstpl M(0); fstpl M(8)
    fldl M(16); fldl M(24); fpatan; fstpl M(16)
E

// ---- MMX ----
.irp op, paddb, paddw, paddd, paddsb, paddsw, paddusb, paddusw, psubb, psubw, psubd, psubsb, psubsw, psubusb, psubusw, pmullw, pmulhw, pmaddwd, pcmpeqb, pcmpeqw, pcmpeqd, pcmpgtb, pcmpgtw, pcmpgtd, pand, pandn, por, pxor, packsswb, packssdw, packuswb, punpcklbw, punpcklwd, punpckldq, punpckhbw, punpckhwd, punpckhdq
TV "\op mm", MMX
    \op %mm1, %mm0; \op M(0), %mm2; \op %mm3, %mm3
E
TV "\op xmm", SSE2
    \op %xmm1, %xmm0; \op M(0), %xmm2; \op %xmm3, %xmm3
E
.endr
.irp op, psllw, pslld, psllq, psrlw, psrld, psrlq, psraw, psrad
TV "\op mm", MMX
    \op $3, %mm0; \op $15, %mm1; \op $33, %mm2; \op %mm4, %mm3
    and $63, %ecx; movd %ecx, %mm7; \op %mm7, %mm5; \op M(0), %mm6
E
TV "\op xmm", SSE2
    \op $3, %xmm0; \op $15, %xmm1; \op $33, %xmm2; \op %xmm4, %xmm3
    and $63, %ecx; movd %ecx, %xmm7; \op %xmm7, %xmm5; \op M(0), %xmm6
E
.endr
TV "movd movq mm", MMX
    movd %eax, %mm0; movd %mm1, %ecx; movd M(0), %mm2; movd %mm3, M(4); movq M(8), %mm4; movq %mm5, M(16)
    movq %mm6, %mm7
E

// ---- SSE ----
.irp op, pavgb, pavgw, pmaxub, pminub, pmaxsw, pminsw, pmulhuw, psadbw
TV "\op mm", SSE
    \op %mm1, %mm0; \op M(0), %mm2; \op %mm3, %mm3
E
TV "\op xmm", SSE2
    \op %xmm1, %xmm0; \op M(0), %xmm2; \op %xmm3, %xmm3
E
.endr
TV "pshufw pextrw pinsrw pmovmskb mm", SSE
    pshufw $0x1b, %mm1, %mm0; pshufw $0xd2, M(0), %mm2; pextrw $2, %mm3, %eax; pextrw $7, %mm4, %ecx
    pinsrw $1, %edx, %mm5; pinsrw $3, M(8), %mm6; pmovmskb %mm7, %ebx; movntq %mm1, M(16)
E
.irp op, addps, addss, subps, subss, mulps, mulss, divps, divss, sqrtps, sqrtss, maxps, maxss, minps, minss, andps, andnps, orps, xorps, unpcklps, unpckhps
TV "\op", SSE, 0, F32
    \op %xmm1, %xmm0; \op M(0), %xmm2; \op %xmm3, %xmm3; \op %xmm5, %xmm4
E
.endr
TV "addps mulps divps sqrtps any rounding", SSE, 0, RC | F32
    addps %xmm1, %xmm0; mulps %xmm3, %xmm2; divps %xmm5, %xmm4; sqrtps %xmm7, %xmm6; addss M(0), %xmm1
E
TV "cmpps cmpss", SSE, 0, F32
    .irp i, 0, 1, 2, 3, 4, 5, 6, 7
    cmpps $\i, %xmm\i, %xmm0; movups %xmm0, M(0); cmpss $\i, M(16), %xmm\i
    .endr
E
TV "comiss ucomiss", SSE, ARITH
    comiss %xmm1, %xmm0; SAVEF 60, ARITH
    ucomiss M(0), %xmm2; SAVEF 56, ARITH
    comiss M(4), %xmm3; SAVEF 52, ARITH
    ucomiss %xmm5, %xmm4
E
.macro CVT_SS name, opts
TV "\name", SSE, 0, \opts
    cvtsi2ss %eax, %xmm0; cvtsi2ss M(0), %xmm1; cvtss2si %xmm2, %ecx; cvttss2si %xmm3, %edx; cvtss2si M(4), %ebx
    cvttss2si M(8), %esi; cvtpi2ps %mm0, %xmm4; cvtpi2ps M(16), %xmm5; cvtps2pi %xmm6, %mm1; cvttps2pi %xmm7, %mm2
E
.endm
CVT_SS "cvt ss ps"
CVT_SS "cvt ss ps any rounding", RC
TV "shufps movhlps movlhps", SSE
    shufps $0x1b, %xmm1, %xmm0; shufps $0xe4, M(0), %xmm2; shufps $0x4e, %xmm3, %xmm3; movhlps %xmm4, %xmm5
    movlhps %xmm6, %xmm7
E
TV "movups movss movlps movhps movmskps", SSE
    movups M(4), %xmm0; movaps M(16), %xmm1; movups %xmm2, M(36); movss M(8), %xmm3; movss %xmm4, %xmm5
    movss %xmm6, M(12); movlps M(16), %xmm7; movhps M(24), %xmm0; movlps %xmm1, M(32); movhps %xmm2, M(40)
    movmskps %xmm3, %eax; movntps %xmm4, M(48); stmxcsr M(28); prefetchnta M(0); sfence
E

// ---- SSE2 ----
.irp op, addpd, addsd, subpd, subsd, mulpd, mulsd, divpd, divsd, sqrtpd, sqrtsd, maxpd, maxsd, minpd, minsd, andpd, andnpd, orpd, xorpd, unpcklpd, unpckhpd
TV "\op", SSE2, 0, F64
    \op %xmm1, %xmm0; \op M(0), %xmm2; \op %xmm3, %xmm3; \op %xmm5, %xmm4
E
.endr
TV "addpd mulpd divpd sqrtpd any rounding", SSE2, 0, RC | F64
    addpd %xmm1, %xmm0; mulpd %xmm3, %xmm2; divpd %xmm5, %xmm4; sqrtpd %xmm7, %xmm6; addsd M(0), %xmm1
E
TV "cmppd cmpsd", SSE2, 0, F64
    .irp i, 0, 1, 2, 3, 4, 5, 6, 7
    cmppd $\i, %xmm\i, %xmm0; movups %xmm0, M(0); cmpsd $\i, M(16), %xmm\i
    .endr
E
TV "comisd ucomisd", SSE2, ARITH
    comisd %xmm1, %xmm0; SAVEF 60, ARITH
    ucomisd M(0), %xmm2; SAVEF 56, ARITH
    comisd M(8), %xmm3; SAVEF 52, ARITH
    ucomisd %xmm5, %xmm4
E
.macro CVT_SD name, opts
TV "\name sd pd", SSE2, 0, \opts
    cvtsi2sd %eax, %xmm0; cvtsi2sdl M(0), %xmm1; cvtsd2si %xmm2, %ecx; cvttsd2si %xmm3, %edx; cvtsd2si M(8), %ebx
    cvttsd2si M(16), %esi; cvtpi2pd %mm0, %xmm4; cvtpd2pi %xmm5, %mm1; cvttpd2pi %xmm6, %mm2
    cvtsd2ss %xmm7, %xmm7; cvtss2sd %xmm0, %xmm6
E
TV "\name dq ps pd", SSE2, 0, \opts
    cvtdq2ps %xmm1, %xmm0; cvtps2dq %xmm2, %xmm1; cvttps2dq %xmm3, %xmm2; cvtdq2pd %xmm4, %xmm3
    cvtpd2dq %xmm5, %xmm4; cvttpd2dq %xmm6, %xmm5; cvtpd2ps %xmm7, %xmm6; cvtps2pd M(0), %xmm7
E
.endm
CVT_SD "cvt"
CVT_SD "cvt any rounding", RC
TV "shufpd movsd movapd movhpd movlpd movmskpd", SSE2
    shufpd $1, %xmm1, %xmm0; shufpd $2, M(0), %xmm2; movsd M(8), %xmm3; movsd %xmm4, %xmm5; movsd %xmm6, M(16)
    movapd M(32), %xmm7; movupd %xmm0, M(20); movhpd M(40), %xmm1; movlpd M(48), %xmm2; movhpd %xmm3, M(56)
    movmskpd %xmm4, %eax
E
TV "movq movd movdqa movdqu xmm", SSE2
    movq M(0), %xmm0; movq %xmm1, M(8); movq %xmm2, %xmm3; movd %eax, %xmm4; movd %xmm5, %ecx; movd M(16), %xmm6
    movdqa M(32), %xmm7; movdqu M(20), %xmm1; movdqu %xmm2, M(44); movdq2q %xmm3, %mm0; movq2dq %mm1, %xmm2
    movnti %edx, M(60); movntdq %xmm4, M(32); lfence; mfence; pause
E
TV "maskmovdqu maskmovq", SSE2
    lea M(16), %edi; maskmovdqu %xmm1, %xmm0; lea M(40), %edi; maskmovq %mm1, %mm0; sub %ebp, %edi
E
TV "paddq psubq pmuludq", SSE2
    paddq %mm1, %mm0; psubq M(0), %mm2; pmuludq %mm3, %mm4
    paddq %xmm1, %xmm0; psubq M(16), %xmm2; pmuludq %xmm3, %xmm4; pmuludq M(32), %xmm5
E
TV "punpcklqdq punpckhqdq pshufd pshufhw pshuflw", SSE2
    punpcklqdq %xmm1, %xmm0; punpckhqdq M(0), %xmm2; pshufd $0x1b, %xmm3, %xmm4; pshufhw $0xd2, M(16), %xmm5
    pshuflw $0x4e, %xmm6, %xmm7
E
TV "pslldq psrldq pmovmskb pextrw pinsrw xmm", SSE2
    pslldq $3, %xmm0; psrldq $5, %xmm1; pslldq $16, %xmm2; psrldq $17, %xmm3; pmovmskb %xmm4, %eax
    pextrw $5, %xmm5, %ecx; pinsrw $6, %edx, %xmm6; pinsrw $1, M(0), %xmm7
E

// ---- SSE3 ----
.macro T3 op, opts
TV "\op", SSE3, 0, \opts
    \op M(0), %xmm2; \op M(16), %xmm3
    .ifnc \op, lddqu
    \op %xmm1, %xmm0; \op %xmm4, %xmm4
    .endif
E
.endm
.irp op, addsubps, haddps, hsubps, movsldup, movshdup
T3 \op, F32
.endr
.irp op, addsubpd, haddpd, hsubpd, movddup, lddqu
T3 \op, F64
.endr
T "fisttp", SSE3, 0, C_X87 | RC
    fldl M(0); fisttpl M(32); fldl M(8); fisttpll M(40); flds M(16); fisttps M(48); fldl M(24); fisttpl M(52)
E

// ---- SSSE3 ----
.irp op, pshufb, phaddw, phaddd, phaddsw, phsubw, phsubd, phsubsw, pmaddubsw, pmulhrsw, psignb, psignw, psignd, pabsb, pabsw, pabsd
TV "\op", SSSE3
    \op %mm1, %mm0; \op M(0), %mm2; \op %xmm1, %xmm0; \op M(16), %xmm2; \op %xmm3, %xmm3
E
.endr
TV "palignr", SSSE3
    palignr $3, %mm1, %mm0; palignr $9, M(0), %mm2; palignr $5, %xmm1, %xmm0; palignr $15, M(16), %xmm2
    palignr $20, %xmm3, %xmm4
E

    .text 0
tests_end:
    .text 3
insn_blob_end:
