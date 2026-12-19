#include "sjlj.h"

#if defined(_WIN64)

// rcx = buffer (Win64 calling convention)
extern "C" __attribute__((naked, returns_twice)) int rt_setjmp(rt::JmpBuf*) {
    asm volatile(
        "movq %rbx, 0(%rcx)\n\t"
        "movq %rbp, 8(%rcx)\n\t"
        "movq %rdi, 16(%rcx)\n\t"
        "movq %rsi, 24(%rcx)\n\t"
        "leaq 8(%rsp), %rdx\n\t"
        "movq %rdx, 32(%rcx)\n\t"
        "movq %r12, 40(%rcx)\n\t"
        "movq %r13, 48(%rcx)\n\t"
        "movq %r14, 56(%rcx)\n\t"
        "movq %r15, 64(%rcx)\n\t"
        "movq (%rsp), %rdx\n\t"
        "movq %rdx, 72(%rcx)\n\t"
        "movdqa %xmm6, 96(%rcx)\n\t"
        "movdqa %xmm7, 112(%rcx)\n\t"
        "movdqa %xmm8, 128(%rcx)\n\t"
        "movdqa %xmm9, 144(%rcx)\n\t"
        "movdqa %xmm10, 160(%rcx)\n\t"
        "movdqa %xmm11, 176(%rcx)\n\t"
        "movdqa %xmm12, 192(%rcx)\n\t"
        "movdqa %xmm13, 208(%rcx)\n\t"
        "movdqa %xmm14, 224(%rcx)\n\t"
        "movdqa %xmm15, 240(%rcx)\n\t"
        "xorl %eax, %eax\n\t"
        "retq\n\t");
}

// rcx = buffer, edx = value (0 becomes 1)
extern "C" __attribute__((naked)) void rt_longjmp(rt::JmpBuf*, int) {
    asm volatile(
        "movl %edx, %eax\n\t"
        "testl %eax, %eax\n\t"
        "jnz 1f\n\t"
        "movl $1, %eax\n\t"
        "1:\n\t"
        "movq 0(%rcx), %rbx\n\t"
        "movq 8(%rcx), %rbp\n\t"
        "movq 16(%rcx), %rdi\n\t"
        "movq 24(%rcx), %rsi\n\t"
        "movq 40(%rcx), %r12\n\t"
        "movq 48(%rcx), %r13\n\t"
        "movq 56(%rcx), %r14\n\t"
        "movq 64(%rcx), %r15\n\t"
        "movdqa 96(%rcx), %xmm6\n\t"
        "movdqa 112(%rcx), %xmm7\n\t"
        "movdqa 128(%rcx), %xmm8\n\t"
        "movdqa 144(%rcx), %xmm9\n\t"
        "movdqa 160(%rcx), %xmm10\n\t"
        "movdqa 176(%rcx), %xmm11\n\t"
        "movdqa 192(%rcx), %xmm12\n\t"
        "movdqa 208(%rcx), %xmm13\n\t"
        "movdqa 224(%rcx), %xmm14\n\t"
        "movdqa 240(%rcx), %xmm15\n\t"
        "movq 32(%rcx), %rsp\n\t"
        "jmpq *72(%rcx)\n\t");
}

#elif defined(__x86_64__)

// System V: rdi = buffer
extern "C" __attribute__((naked, returns_twice)) int rt_setjmp(rt::JmpBuf*) {
    asm volatile(
        "movq %rbx, 0(%rdi)\n\t"
        "movq %rbp, 8(%rdi)\n\t"
        "leaq 8(%rsp), %rdx\n\t"
        "movq %rdx, 32(%rdi)\n\t"
        "movq %r12, 40(%rdi)\n\t"
        "movq %r13, 48(%rdi)\n\t"
        "movq %r14, 56(%rdi)\n\t"
        "movq %r15, 64(%rdi)\n\t"
        "movq (%rsp), %rdx\n\t"
        "movq %rdx, 72(%rdi)\n\t"
        "xorl %eax, %eax\n\t"
        "retq\n\t");
}

// rdi = buffer, esi = value (0 becomes 1)
extern "C" __attribute__((naked)) void rt_longjmp(rt::JmpBuf*, int) {
    asm volatile(
        "movl %esi, %eax\n\t"
        "testl %eax, %eax\n\t"
        "jnz 1f\n\t"
        "movl $1, %eax\n\t"
        "1:\n\t"
        "movq 0(%rdi), %rbx\n\t"
        "movq 8(%rdi), %rbp\n\t"
        "movq 40(%rdi), %r12\n\t"
        "movq 48(%rdi), %r13\n\t"
        "movq 56(%rdi), %r14\n\t"
        "movq 64(%rdi), %r15\n\t"
        "movq 32(%rdi), %rsp\n\t"
        "jmpq *72(%rdi)\n\t");
}

#elif defined(__aarch64__)

// AAPCS64: x0 = buffer. Layout (sjlj.h): x19-x28 at 0-72, x29 at 80, x30 at 88, sp at 96,
// d8-d15 at 112-168. The return address (x30) is where rt_longjmp continues.
extern "C" __attribute__((naked, returns_twice)) int rt_setjmp(rt::JmpBuf*) {
    asm volatile(
        "stp x19, x20, [x0, #0]\n\t"
        "stp x21, x22, [x0, #16]\n\t"
        "stp x23, x24, [x0, #32]\n\t"
        "stp x25, x26, [x0, #48]\n\t"
        "stp x27, x28, [x0, #64]\n\t"
        "stp x29, x30, [x0, #80]\n\t"
        "mov x9, sp\n\t"
        "str x9, [x0, #96]\n\t"
        "stp d8, d9, [x0, #112]\n\t"
        "stp d10, d11, [x0, #128]\n\t"
        "stp d12, d13, [x0, #144]\n\t"
        "stp d14, d15, [x0, #160]\n\t"
        "mov w0, #0\n\t"
        "ret\n\t");
}

// x0 = buffer, w1 = value (0 becomes 1)
extern "C" __attribute__((naked)) void rt_longjmp(rt::JmpBuf*, int) {
    asm volatile(
        "ldp x19, x20, [x0, #0]\n\t"
        "ldp x21, x22, [x0, #16]\n\t"
        "ldp x23, x24, [x0, #32]\n\t"
        "ldp x25, x26, [x0, #48]\n\t"
        "ldp x27, x28, [x0, #64]\n\t"
        "ldp x29, x30, [x0, #80]\n\t"
        "ldr x9, [x0, #96]\n\t"
        "mov sp, x9\n\t"
        "ldp d8, d9, [x0, #112]\n\t"
        "ldp d10, d11, [x0, #128]\n\t"
        "ldp d12, d13, [x0, #144]\n\t"
        "ldp d14, d15, [x0, #160]\n\t"
        "cmp w1, #0\n\t"
        "csinc w0, w1, wzr, ne\n\t"
        "ret\n\t");  // (to x30: a RET is not checked by branch target identification)
}

#elif defined(__powerpc__) && !defined(__powerpc64__)

// PowerPC, 32-bit ABI on 64-bit registers (the Xbox 360). r3 = buffer. Layout (sjlj.h): r1 at 0,
// LR at 8, CR at 16, r14-r31 at 24-160 (whole: code built with -mpowerpc64 may keep 64-bit values
// there), f14-f31 at 176-312, v20-v31 at 320-496. rt_longjmp continues at the saved LR. Plain
// register numbers: the assembler is not given -mregnames for the C++ files.
asm(R"(
    .macro RT_SAVE_REGS
    std 1, 0(3)
    mflr 0
    std 0, 8(3)
    mfcr 0
    std 0, 16(3)
    std 14, 24(3)
    std 15, 32(3)
    std 16, 40(3)
    std 17, 48(3)
    std 18, 56(3)
    std 19, 64(3)
    std 20, 72(3)
    std 21, 80(3)
    std 22, 88(3)
    std 23, 96(3)
    std 24, 104(3)
    std 25, 112(3)
    std 26, 120(3)
    std 27, 128(3)
    std 28, 136(3)
    std 29, 144(3)
    std 30, 152(3)
    std 31, 160(3)
    stfd 14, 176(3)
    stfd 15, 184(3)
    stfd 16, 192(3)
    stfd 17, 200(3)
    stfd 18, 208(3)
    stfd 19, 216(3)
    stfd 20, 224(3)
    stfd 21, 232(3)
    stfd 22, 240(3)
    stfd 23, 248(3)
    stfd 24, 256(3)
    stfd 25, 264(3)
    stfd 26, 272(3)
    stfd 27, 280(3)
    stfd 28, 288(3)
    stfd 29, 296(3)
    stfd 30, 304(3)
    stfd 31, 312(3)
    addi 4, 3, 320
    stvx 20, 0, 4
    addi 4, 4, 16
    stvx 21, 0, 4
    addi 4, 4, 16
    stvx 22, 0, 4
    addi 4, 4, 16
    stvx 23, 0, 4
    addi 4, 4, 16
    stvx 24, 0, 4
    addi 4, 4, 16
    stvx 25, 0, 4
    addi 4, 4, 16
    stvx 26, 0, 4
    addi 4, 4, 16
    stvx 27, 0, 4
    addi 4, 4, 16
    stvx 28, 0, 4
    addi 4, 4, 16
    stvx 29, 0, 4
    addi 4, 4, 16
    stvx 30, 0, 4
    addi 4, 4, 16
    stvx 31, 0, 4
    .endm

    .text
    .align 2
    .globl rt_setjmp
    .type rt_setjmp, @function
rt_setjmp:
    RT_SAVE_REGS
    li 3, 0
    blr
    .size rt_setjmp, . - rt_setjmp

    # int rt_calljmp(JmpBuf* r3, void (*fn)(void*) r4, void* arg r5): fn(arg), with the place to come back
    # to in the buffer. Returns 0 when fn returned, or the value of an rt_longjmp to the buffer from inside fn.
    #
    # Xenia (the Xbox 360 emulator) keeps a record of every open call (stack pointer, return address) to
    # unwind its own stack with, and takes a jump to a return site as a longjmp only when the stack pointer
    # passes more than one open call: so rt_longjmp reaches the restore two calls deeper. It finds the
    # right place only if a call made from that same site is still open: the one below is, rt_setjmp's has
    # returned. And it takes the frame's size from any function whose range, as it sees it, has the site
    # in it; a function's range reaches as far as its furthest tail call. So there is one such site, here,
    # in a section the linker script puts before all other code. A jump Xenia gets wrong makes every
    # function above return through a new call: its record grew with each thread switch until it stopped
    # the thread ("Overflowed stackpoints", ~35 s into Twin Snakes).
    .section .text.rt_calljmp,"ax"
    .align 2
    .long 0
    .globl rt_calljmp
    .type rt_calljmp, @function
rt_calljmp:
    mflr 0
    stwu 1, -16(1)
    stw 0, 20(1)
    bl rt_calljmp_open
    lwz 0, 20(1)
    addi 1, 1, 16
    mtlr 0
    blr
    .size rt_calljmp, . - rt_calljmp

    .type rt_calljmp_open, @function
rt_calljmp_open:
    mr 6, 4
    RT_SAVE_REGS
    mflr 0
    stwu 1, -16(1)
    stw 0, 20(1)
    mtctr 6
    mr 3, 5
    bctrl
    lwz 0, 20(1)
    addi 1, 1, 16
    mtlr 0
    li 3, 0
    blr
    .size rt_calljmp_open, . - rt_calljmp_open
    .long 0

    .text
    .align 2
    .globl rt_longjmp
    .type rt_longjmp, @function
rt_longjmp:
    stwu 1, -16(1)
    mflr 0
    stw 0, 20(1)
    bl rt_longjmp_deeper
    trap
    .size rt_longjmp, . - rt_longjmp

    .type rt_longjmp_deeper, @function
rt_longjmp_deeper:
    stwu 1, -16(1)
    mflr 0
    stw 0, 20(1)
    bl rt_longjmp_restore
    trap
    .size rt_longjmp_deeper, . - rt_longjmp_deeper

    .type rt_longjmp_restore, @function
rt_longjmp_restore:
    ld 1, 0(3)
    ld 0, 8(3)
    mtlr 0
    ld 0, 16(3)
    mtcrf 0x38, 0
    ld 14, 24(3)
    ld 15, 32(3)
    ld 16, 40(3)
    ld 17, 48(3)
    ld 18, 56(3)
    ld 19, 64(3)
    ld 20, 72(3)
    ld 21, 80(3)
    ld 22, 88(3)
    ld 23, 96(3)
    ld 24, 104(3)
    ld 25, 112(3)
    ld 26, 120(3)
    ld 27, 128(3)
    ld 28, 136(3)
    ld 29, 144(3)
    ld 30, 152(3)
    ld 31, 160(3)
    lfd 14, 176(3)
    lfd 15, 184(3)
    lfd 16, 192(3)
    lfd 17, 200(3)
    lfd 18, 208(3)
    lfd 19, 216(3)
    lfd 20, 224(3)
    lfd 21, 232(3)
    lfd 22, 240(3)
    lfd 23, 248(3)
    lfd 24, 256(3)
    lfd 25, 264(3)
    lfd 26, 272(3)
    lfd 27, 280(3)
    lfd 28, 288(3)
    lfd 29, 296(3)
    lfd 30, 304(3)
    lfd 31, 312(3)
    addi 5, 3, 320
    lvx 20, 0, 5
    addi 5, 5, 16
    lvx 21, 0, 5
    addi 5, 5, 16
    lvx 22, 0, 5
    addi 5, 5, 16
    lvx 23, 0, 5
    addi 5, 5, 16
    lvx 24, 0, 5
    addi 5, 5, 16
    lvx 25, 0, 5
    addi 5, 5, 16
    lvx 26, 0, 5
    addi 5, 5, 16
    lvx 27, 0, 5
    addi 5, 5, 16
    lvx 28, 0, 5
    addi 5, 5, 16
    lvx 29, 0, 5
    addi 5, 5, 16
    lvx 30, 0, 5
    addi 5, 5, 16
    lvx 31, 0, 5
    mr. 3, 4
    bnelr
    li 3, 1
    blr
    .size rt_longjmp_restore, . - rt_longjmp_restore
)");

#else
#error "sjlj.cpp: only x86-64 (Win64 and System V), AArch64 and 32-bit PowerPC are implemented"
#endif
