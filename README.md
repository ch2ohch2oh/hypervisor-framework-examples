# Hypervisor.framework examples

Learn hardware-assisted virtualization on Apple silicon with two C++ examples. Start with a guest that runs two Arm instructions, then try a guest that echoes text through a virtual console. The **host** is your C++ program. The **guest** is the code it runs in the VM. [Hypervisor.framework documentation](https://developer.apple.com/documentation/hypervisor)

## Build and run

```sh
make run
```

Expected output

```text
Guest returned 42
```

The Makefile builds with Clang and signs the executable with Apple’s Hypervisor entitlement. Use `make clean` to remove the executable.

## Follow one guest run

```asm
mov x0, #42
hvc #0
```

1. **Map memory.** `mmap` returns `page`, a **host virtual address**. The host writes the instructions through that pointer and passes it to `hv_vm_map`. The guest uses physical address `0x10000` to reach the same backing memory.
2. **Run the guest.** The host sets the virtual CPU’s (vCPU’s) program counter to `0x10000`. With `hv_vcpu_run`, the physical CPU executes `mov x0, #42` directly.
3. **Handle the exit.** The hypervisor call `hvc #0` triggers a VM exit. The host checks why `hv_vcpu_run` returned and reads `42` from the guest’s `X0` register.

### Where the CPU runs the guest

Arm uses hardware privilege levels called *exception levels*. The hypervisor uses EL2 to control guest execution. In this example, the guest runs at EL1 with stage 2 memory checks active. [Arm’s virtualization guide](https://developer.arm.com/-/media/Arm%20Developer%20Community/PDF/Learn%20the%20Architecture/Armv8-A%20virtualization.pdf#page=9)

```text
Host calls hv_vcpu_run
    |
    v
Hypervisor (EL2) enters the guest
    |
    v
Guest (EL1) executes mov x0, #42
    |
    | hvc #0
    v
CPU traps to the hypervisor (EL2)
    |
    v
hv_vcpu_run returns, and the host reads X0
```

## Where memory isolation happens

The CPU’s memory management unit uses page tables to translate addresses and enforce permissions. Arm calls a guest physical address an *intermediate physical address* (IPA).

```text
Guest virtual address
    |
    | Stage 1: guest OS controls the page tables
    v
Guest physical address (IPA)
    |
    | Stage 2: hypervisor controls the page tables
    v
Machine physical address
```

Stage 1 is disabled here, so the CPU uses `0x10000` directly as a guest physical address. Stage 2 translates it to the **host physical memory backing `page`** and checks execute permission. Each VM has its own stage 2 mappings, so two VMs can map `0x10000` to different physical pages. [Arm’s virtualization guide](https://developer.arm.com/-/media/Arm%20Developer%20Community/PDF/Learn%20the%20Architecture/Armv8-A%20virtualization.pdf#page=10)

### Experiment with execute permission

Remove `HV_MEMORY_EXEC` from `hv_vm_map` and run `make run` again. The first instruction fetch aborts and the program reports `Unexpected vCPU exit`. On an exception exit, `(exit_info->exception.syndrome >> 26) & 0x3f` gives the exception class. The abort is `0x20`, while `HVC` is `0x16`.

## Next example: guest echo

```sh
make run-echo
./hv-echo "Your own text"
```

The [guest echo function](echo_guest.S) reads one byte at a time from a virtual console and writes it back. The console lives at guest physical address `0x20000`. The [C++ host](echo.cpp) leaves that address unmapped so each load or store traps. This is *memory-mapped I/O* (MMIO).

1. On a guest load, the host puts the next input byte in `X0`.
2. On a guest store, the host reads `X0` and prints the byte.
3. After each access, the host advances the guest PC by 4 bytes and resumes it. At end-of-input, the guest returns from its echo function and executes `HVC` to finish.

[Arm’s guide to MMIO emulation](https://developer.arm.com/-/media/Arm%20Developer%20Community/PDF/Learn%20the%20Architecture/Armv8-A%20virtualization.pdf#page=13)

## KVM vs. software emulation

KVM is the Linux kernel feature that lets a VM run guest instructions directly on the physical CPU. A software emulator can instead translate guest instructions into host code.

```text
Guest instruction: mov x0, #42
    |
    +-- Hardware-assisted VM
    |   KVM enters the guest.
    |   The physical CPU executes the original instruction.
    |
    +-- Software-emulated VM
        The emulator translates the instruction into host code.
        The physical CPU executes the translated code.
```

This project uses Hypervisor.framework, the macOS API for the hardware-assisted path.

## Linux KVM equivalents

On Linux, a host program can use `/dev/kvm` directly to set up and run a VM.

```text
Host program calls KVM_RUN
    |
    v
KVM loads guest registers and configures stage 2 and traps
    |
    v
Arm hardware runs the guest at EL1
    |
    +-- Stage 2 allows access -> guest keeps running
    |
    +-- Stage 2 fault -> CPU switches to EL2 and reports the fault
                            |
                            +-- KVM handles it and resumes the guest
                            |
                            +-- KVM_RUN returns for device emulation
                                Host handles it and calls KVM_RUN again
```

KVM exposes these operations through `ioctl` calls.

| Operation | Hypervisor.framework | Linux KVM on Arm |
| --- | --- | --- |
| Create the VM | `hv_vm_create` | Open `/dev/kvm`, then call `KVM_CREATE_VM` |
| Register guest RAM | `hv_vm_map` | `KVM_SET_USER_MEMORY_REGION` |
| Create and initialize a vCPU | `hv_vcpu_create` | `KVM_CREATE_VCPU`, then `KVM_ARM_VCPU_INIT` |
| Write and read guest registers | `hv_vcpu_set_reg`, `hv_vcpu_get_reg` | `KVM_SET_ONE_REG`, `KVM_GET_ONE_REG` |
| Run and inspect a userspace exit | `hv_vcpu_run`, `hv_vcpu_exit_t` | `KVM_RUN`, shared `struct kvm_run` |

[Linux KVM API](https://docs.kernel.org/virt/kvm/api.html)
