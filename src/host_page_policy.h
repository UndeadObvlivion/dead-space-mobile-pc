// Host memory page-size policy. The guest address space and Dynarmic page table
// use 4 KiB pages; on POSIX hosts, mprotect/madvise operate at the host kernel's
// page granularity, so larger host pages (16 KiB / 64 KiB) require subpage
// tracking and are rejected cleanly at startup until implemented.
#pragma once

#include <cstddef>
#include <string>

namespace host_page_policy {

constexpr std::size_t kRequiredPageSize = 4096;

struct Result {
    bool supported = false;
    long detected = 0;
    std::string message;
};

inline Result evaluate(long page_size) {
    if (page_size == long(kRequiredPageSize)) return {true, page_size, {}};
    if (page_size <= 0) {
        return {false, page_size,
                "Failed to determine the host memory page size; this build currently requires 4096-byte host memory pages."};
    }
    return {false, page_size,
            "This build currently requires 4096-byte host memory pages; this system uses " +
                std::to_string(page_size) + "-byte pages. Larger-page support has not been implemented."};
}

}  // namespace host_page_policy
