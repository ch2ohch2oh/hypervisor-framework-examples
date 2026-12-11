#pragma once

#include <Hypervisor/Hypervisor.h>

#include <cstdio>
#include <cstdlib>

inline void check(hv_return_t result, const char *operation) {
    if (result != HV_SUCCESS) {
        std::fprintf(stderr, "%s failed (0x%08x)\n", operation,
                     static_cast<unsigned>(result));
        std::exit(EXIT_FAILURE);
    }
}
