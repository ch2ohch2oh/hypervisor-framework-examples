#include <Hypervisor/Hypervisor.h>
#include <mach/vm_page_size.h>
#include <sys/mman.h>

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static void check(hv_return_t result, const char *operation) {
    if (result != HV_SUCCESS) {
        std::fprintf(stderr, "%s failed (0x%08x)\n", operation,
                     static_cast<unsigned>(result));
        std::exit(EXIT_FAILURE);
    }
}

int main() {
    // Define the guest program and its guest physical address (Arm IPA).
    constexpr hv_ipa_t guest_address = 0x10000;
    constexpr uint32_t guest_code[] = {
        0xd2800540, // mov x0, #42
        0xd4000002, // hvc #0
    };

    // Allocate one page of guest RAM and copy the instructions into it.
    const size_t page_size = vm_page_size;
    // page is a host virtual address. memcpy writes the guest code through it.
    void *page = mmap(nullptr, page_size, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANON, -1, 0);
    if (page == MAP_FAILED) {
        std::perror("mmap");
        return EXIT_FAILURE;
    }
    std::memcpy(page, guest_code, sizeof(guest_code));

    // Create the VM and map the code page into its physical address space.
    check(hv_vm_create(nullptr), "hv_vm_create");
    // hv_vm_map takes page, a host virtual address. Stage 2 maps guest_address,
    // a guest physical address, to the physical memory backing page.
    // The guest can read and execute it. The host's mmap mapping is writable.
    check(hv_vm_map(page, guest_address, page_size, HV_MEMORY_READ | HV_MEMORY_EXEC),
          "hv_vm_map");

    // Create the vCPU on this host thread and set its initial guest state.
    hv_vcpu_t vcpu;
    hv_vcpu_exit_t *exit_info;
    check(hv_vcpu_create(&vcpu, &exit_info, nullptr), "hv_vcpu_create");
    // With guest virtual address translation (stage 1) off, the CPU uses
    // the PC value directly as the IPA for the first instruction fetch.
    check(hv_vcpu_set_reg(vcpu, HV_REG_PC, guest_address), "set PC");
    // Start in AArch64 EL1h with debug, SError, IRQ, and FIQ masked.
    check(hv_vcpu_set_reg(vcpu, HV_REG_CPSR, 0x3c5), "set CPSR");

    // Run the guest directly on the CPU until a VM exit returns control.
    check(hv_vcpu_run(vcpu), "hv_vcpu_run");

    // Handle the VM exit and read X0 if the guest executed HVC.
    // The syndrome's bits 31–26 hold the Arm exception class. AArch64 HVC is 0x16.
    constexpr uint64_t hvc_exception_class = 0x16;
    const bool guest_called_host =
        exit_info->reason == HV_EXIT_REASON_EXCEPTION &&
        ((exit_info->exception.syndrome >> 26) & 0x3f) == hvc_exception_class;
    if (guest_called_host) {
        uint64_t x0;
        check(hv_vcpu_get_reg(vcpu, HV_REG_X0, &x0), "read X0");
        std::printf("Guest returned %" PRIu64 "\n", x0);
    } else {
        std::fprintf(stderr, "Unexpected vCPU exit (reason %u)\n",
                     static_cast<unsigned>(exit_info->reason));
    }

    // Tear down the VM before releasing the host memory backing guest RAM.
    check(hv_vcpu_destroy(vcpu), "hv_vcpu_destroy");
    check(hv_vm_unmap(guest_address, page_size), "hv_vm_unmap");
    check(hv_vm_destroy(), "hv_vm_destroy");
    if (munmap(page, page_size) == -1) {
        std::perror("munmap");
        return EXIT_FAILURE;
    }
    return guest_called_host ? EXIT_SUCCESS : EXIT_FAILURE;
}
