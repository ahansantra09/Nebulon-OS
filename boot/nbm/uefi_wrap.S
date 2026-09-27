/*
 * Minimal UEFI ABI wrapper for x86_64
 *
 * Converts from System V ABI (RDI,RSI,RDX,RCX,R8,R9 + stack)
 * to Microsoft x64 ABI (RCX,RDX,R8,R9 + stack + 32-byte shadow).
 *
 * Prototype:
 *   void *nebuloader_call_efi(void *func, unsigned long nargs, ...);
 *
 * SysV layout:
 *   rdi  = func
 *   rsi  = nargs
 *   rdx  = arg1  (MS: rcx)
 *   rcx  = arg2  (MS: rdx)
 *   r8   = arg3  (MS: r8)
 *   r9   = arg4  (MS: r9)
 *   16(%rbp) = arg5  (MS: shadow+0)
 *   24(%rbp) = arg6  (MS: shadow+8)
 *   32(%rbp) = arg7  (MS: shadow+16)
 *   40(%rbp) = arg8  (MS: shadow+24)
 */

.text
.globl nebuloader_call_efi
.hidden nebuloader_call_efi
nebuloader_call_efi:
    push %rbp
    mov %rsp, %rbp

    /* Save function pointer */
    mov %rdi, %r10

    /* Save nargs */
    mov %rsi, %r11

    /* Save all SysV register args to stack, then pop into MS ABI positions */
    push %rdx           /* SysV arg1 */
    push %rcx           /* SysV arg2 */
    push %r8            /* SysV arg3 */
    push %r9            /* SysV arg4 */

    /* Pop into MS ABI register positions (reverse order) */
    pop %r9             /* SysV arg4 → MS r9 */
    pop %r8             /* SysV arg3 → MS r8 */
    pop %rdx            /* SysV arg2 → MS rdx */
    pop %rcx            /* SysV arg1 → MS rcx */

    /*
     * Stack args (arg5+):
     * SysV: 16(%rbp), 24(%rbp), ...
     * MS:   shadow(32 bytes) + stack args
     *
     * We need to copy up to 4 stack args (arg5-arg8)
     * which covers up to 8 total MS ABI args.
     */

    /* Allocate shadow space + space for up to 4 stack args (64 bytes) */
    sub $96, %rsp

    /* Copy stack args from SysV frame to MS call frame */
    /* SysV stack args start at 16(%rbp) */
    /* MS shadow space: 0(%rsp) to 31(%rsp) */
    /* MS stack args: 32(%rsp), 40(%rsp), 48(%rsp), 56(%rsp) */

    movq 16(%rbp), %rax
    movq %rax, 32(%rsp)      /* arg5 */

    movq 24(%rbp), %rax
    movq %rax, 40(%rsp)      /* arg6 */

    movq 32(%rbp), %rax
    movq %rax, 48(%rsp)      /* arg7 */

    movq 40(%rbp), %rax
    movq %rax, 56(%rsp)      /* arg8 */

    /* Call the UEFI function */
    call *%r10

    /* Clean up */
    add $96, %rsp
    pop %rbp
    ret
