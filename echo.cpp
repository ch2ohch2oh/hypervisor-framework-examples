#include "hv_check.h"

#include <mach/vm_page_size.h>
#include <sys/mman.h>

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

extern "C" const unsigned char echo_guest_begin[];
extern "C" const unsigned char echo_guest_end[];

static constexpr hv_ipa_t guest_code_address = 0x10000;
static constexpr hv_ipa_t console_address = 0x20000;
static constexpr uint32_t end_of_input = 0xffffffff;

static bool run_echo(hv_vcpu_t vcpu, const hv_vcpu_exit_t *exit_info,
                     std::string_view input) {
    constexpr uint64_t hvc = 0x16;
    constexpr uint64_t data_abort = 0x24;
    constexpr uint64_t syndrome_valid = 1ULL << 24;
    constexpr uint64_t word_access = 2;
    constexpr uint64_t register_64bit = 1ULL << 15;
    constexpr uint64_t write_access = 1ULL << 6;

    // Each MMIO access exits to the host. HVC ends the run after echo returns.
    for (;;) {
        check(hv_vcpu_run(vcpu), "hv_vcpu_run");
        if (exit_info->reason != HV_EXIT_REASON_EXCEPTION) {
            std::fprintf(stderr, "Unexpected vCPU exit (reason %u)\n",
                         static_cast<unsigned>(exit_info->reason));
            return false;
        }

        const auto &exception = exit_info->exception;
        const uint64_t syndrome = exception.syndrome;
        const uint64_t exception_class = (syndrome >> 26) & 0x3f;
        if (exception_class == hvc && (syndrome & 0xffff) == 0) {
            if (std::fflush(stdout) == EOF) {
                std::perror("flush console output");
                return false;
            }
            return true;
        }

        // Accept a data abort from a 32-bit load or store using W0.
        const uint64_t access_size = (syndrome >> 22) & 3;
        const uint64_t transfer_register = (syndrome >> 16) & 31;
        if (exception_class != data_abort || exception.physical_address != console_address ||
            (syndrome & syndrome_valid) == 0 || access_size != word_access ||
            transfer_register != 0 || (syndrome & register_64bit) != 0) {
            std::fprintf(stderr, "Unexpected exception (syndrome 0x%" PRIx64
                                 ", guest physical address 0x%" PRIx64 ")\n",
                         syndrome, static_cast<uint64_t>(exception.physical_address));
            return false;
        }

        // Emulate the console register. A load supplies input, and a store prints it.
        if (syndrome & write_access) {
            uint64_t value;
            check(hv_vcpu_get_reg(vcpu, HV_REG_X0, &value), "read console byte");
            if (std::putchar(static_cast<unsigned char>(value)) == EOF) {
                std::perror("write console output");
                return false;
            }
        } else {
            uint32_t value = end_of_input;
            if (!input.empty()) {
                value = static_cast<unsigned char>(input.front());
                input.remove_prefix(1);
            }
            check(hv_vcpu_set_reg(vcpu, HV_REG_X0, value), "supply console byte");
        }

        // The faulting AArch64 instruction is 4 bytes. Skip the access we just emulated.
        uint64_t pc;
        check(hv_vcpu_get_reg(vcpu, HV_REG_PC, &pc), "read PC");
        check(hv_vcpu_set_reg(vcpu, HV_REG_PC, pc + 4), "advance PC");
    }
}

int main(int argc, char **argv) {
    if (argc > 2) {
        std::fprintf(stderr, "Usage: %s [text]\n", argv[0]);
        return EXIT_FAILURE;
    }
    const std::string_view input = argc == 2 ? argv[1] : "Hello from the guest\n";

    // Load the assembled guest into one page of guest RAM.
    const size_t page_size = vm_page_size;
    const size_t guest_size = reinterpret_cast<uintptr_t>(echo_guest_end) -
                              reinterpret_cast<uintptr_t>(echo_guest_begin);
    if (guest_size == 0 || guest_size > page_size) {
        std::fprintf(stderr, "The echo guest must fit in one page\n");
        return EXIT_FAILURE;
    }
    void *page = mmap(nullptr, page_size, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANON, -1, 0);
    if (page == MAP_FAILED) {
        std::perror("mmap");
        return EXIT_FAILURE;
    }
    std::memcpy(page, echo_guest_begin, guest_size);

    // Map guest RAM and leave the console address unmapped so accesses trap.
    check(hv_vm_create(nullptr), "hv_vm_create");
    check(hv_vm_map(page, guest_code_address, page_size, HV_MEMORY_READ | HV_MEMORY_EXEC),
          "hv_vm_map");

    // Start the guest at EL1h with the console address in X1.
    hv_vcpu_t vcpu;
    hv_vcpu_exit_t *exit_info;
    check(hv_vcpu_create(&vcpu, &exit_info, nullptr), "hv_vcpu_create");
    uint64_t sctlr;
    check(hv_vcpu_get_sys_reg(vcpu, HV_SYS_REG_SCTLR_EL1, &sctlr), "read SCTLR_EL1");
    // Clear SCTLR_EL1.M so the guest uses the supplied addresses directly as IPAs.
    check(hv_vcpu_set_sys_reg(vcpu, HV_SYS_REG_SCTLR_EL1, sctlr & ~1ULL), "disable stage 1");
    check(hv_vcpu_set_reg(vcpu, HV_REG_PC, guest_code_address), "set PC");
    check(hv_vcpu_set_reg(vcpu, HV_REG_CPSR, 0x3c5), "set CPSR");
    check(hv_vcpu_set_reg(vcpu, HV_REG_X1, console_address), "set console address");
    const bool completed = run_echo(vcpu, exit_info, input);

    // Release the VM and the host page backing guest RAM.
    check(hv_vcpu_destroy(vcpu), "hv_vcpu_destroy");
    check(hv_vm_unmap(guest_code_address, page_size), "hv_vm_unmap");
    check(hv_vm_destroy(), "hv_vm_destroy");
    if (munmap(page, page_size) == -1) {
        std::perror("munmap");
        return EXIT_FAILURE;
    }
    return completed ? EXIT_SUCCESS : EXIT_FAILURE;
}
