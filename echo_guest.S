// This code is copied into guest RAM. All branches are relative.
.section __TEXT,__const
.p2align 2
.globl _echo_guest_begin, _echo_guest_end

_echo_guest_begin:
    bl L_echo
    hvc #0

// X1 points to the virtual console's read/write register.
L_echo:
    ldr w0, [x1]
    cmn w0, #1             // The device returns 0xffffffff at end-of-input.
    b.eq L_done
    str w0, [x1]
    b L_echo
L_done:
    ret

_echo_guest_end:
