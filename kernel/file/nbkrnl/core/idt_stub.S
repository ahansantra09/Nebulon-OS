/*
 * Minimal IDT handler stub.
 * When any interrupt fires, this handler just halts forever.
 * This prevents triple-faults after ExitBootServices.
 */

.text
.globl idt_handler_stub_no_err
.globl idt_handler_stub_err

idt_handler_stub_no_err:
    cli
1:
    hlt
    jmp 1b

idt_handler_stub_err:
    cli
1:
    hlt
    jmp 1b

.section .note.GNU-stack,"",@progbits
