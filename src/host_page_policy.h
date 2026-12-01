// Host memory page-size policy and subpage occupancy tracker.
// The guest address space and Dynarmic page table always use 4 KiB pages.
// On POSIX hosts with larger kernel pages (e.g. 16 KiB on Raspberry Pi 5 /
// Asahi Linux, or 64 KiB on enterprise ARM64 kernels), SubpageTracker tracks
// live 4 KiB guest subpages per host page so mprotect/madvise stay host-page
// aligned without disturbing live sibling guest pages.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace host_page_policy {

constexpr std::size_t kGuestPageSize = 4096;
constexpr std::size_t kRequiredPageSize = kGuestPageSize;  // guest page granularity
constexpr std::size_t kMaxSupportedPageSize = 65536;

struct Result {
    bool supported = false;
    long detected = 0;
    std::string message;
};

inline bool is_power_of_two(std::size_t v) { return v != 0 && (v & (v - 1)) == 0; }

inline Result evaluate(long page_size) {
    if (page_size <= 0) {
        return {false, page_size,
                "Failed to determine the host memory page size; supported host page sizes are 4096..65536-byte powers of two."};
    }
    const auto ps = static_cast<std::size_t>(page_size);
    if (ps >= kGuestPageSize && ps <= kMaxSupportedPageSize && is_power_of_two(ps)) {
        return {true, page_size, {}};
    }
    return {false, page_size,
            "Unsupported host memory page size (" + std::to_string(page_size) +
                " bytes); supported host page sizes are 4096, 8192, 16384, 32768, and 65536 bytes."};
}

class SubpageTracker {
public:
    bool init(std::size_t host_page_size, std::uint64_t address_space_bytes = (1ull << 32)) {
        if (!evaluate(static_cast<long>(host_page_size)).supported) return false;
        if (address_space_bytes == 0 || (address_space_bytes % host_page_size) != 0) return false;
        host_page_size_ = host_page_size;
        address_space_bytes_ = address_space_bytes;
        subpages_per_host_ = static_cast<unsigned>(host_page_size / kGuestPageSize);
        host_shift_ = 12;
        for (std::size_t s = host_page_size; s > kGuestPageSize; s >>= 1) ++host_shift_;
        if (subpages_per_host_ > 1) {
            masks_.assign(static_cast<std::size_t>(address_space_bytes >> host_shift_), 0u);
        } else {
            masks_.clear();
        }
        return true;
    }

    std::size_t host_page_size() const { return host_page_size_; }
    unsigned subpages_per_host() const { return subpages_per_host_; }

    std::uint16_t host_mask_at(std::uint64_t addr) const {
        if (subpages_per_host_ <= 1 || addr >= address_space_bytes_) return 0;
        return masks_[static_cast<std::size_t>(addr >> host_shift_)];
    }

    template <class OsCommitFn>
    bool commit_range(std::uint32_t start, std::uint64_t end, OsCommitFn&& os_commit) {
        if (end <= start) return true;
        if (end > address_space_bytes_) return false;
        if (subpages_per_host_ <= 1) {
            return os_commit(std::uint64_t(start), end - start);
        }
        const std::uint64_t hp_begin = std::uint64_t(start) >> host_shift_;
        const std::uint64_t hp_end = (end + host_page_size_ - 1) >> host_shift_;

        // First commit any contiguous runs of host pages currently completely unmapped.
        bool in_run = false;
        std::uint64_t run_start = 0;
        for (std::uint64_t hp = hp_begin; hp < hp_end; ++hp) {
            if (masks_[static_cast<std::size_t>(hp)] == 0) {
                if (!in_run) {
                    in_run = true;
                    run_start = hp;
                }
            } else if (in_run) {
                if (!os_commit(run_start << host_shift_, (hp - run_start) << host_shift_)) return false;
                in_run = false;
            }
        }
        if (in_run) {
            if (!os_commit(run_start << host_shift_, (hp_end - run_start) << host_shift_)) return false;
        }

        // Mark all newly committed 4 KiB guest subpages live.
        for (std::uint64_t hp = hp_begin; hp < hp_end; ++hp) {
            masks_[static_cast<std::size_t>(hp)] |= subpage_mask(hp, start, end);
        }
        return true;
    }

    template <class ZeroSubpageFn, class OsDecommitFn>
    void decommit_range(std::uint32_t start, std::uint64_t end, ZeroSubpageFn&& zero_subpage,
                        OsDecommitFn&& os_decommit) {
        if (end <= start || end > address_space_bytes_) return;
        if (subpages_per_host_ <= 1) {
            os_decommit(std::uint64_t(start), end - start);
            return;
        }
        const std::uint64_t hp_begin = std::uint64_t(start) >> host_shift_;
        const std::uint64_t hp_end = (end + host_page_size_ - 1) >> host_shift_;

        bool in_run = false;
        std::uint64_t run_start = 0;
        auto flush_run = [&](std::uint64_t run_end) {
            if (!in_run) return;
            os_decommit(run_start << host_shift_, (run_end - run_start) << host_shift_);
            in_run = false;
        };

        for (std::uint64_t hp = hp_begin; hp < hp_end; ++hp) {
            const std::uint16_t drop = subpage_mask(hp, start, end);
            const std::uint16_t prev = masks_[static_cast<std::size_t>(hp)];
            const std::uint16_t dropped = static_cast<std::uint16_t>(prev & drop);
            const std::uint16_t next = static_cast<std::uint16_t>(prev & ~drop);
            masks_[static_cast<std::size_t>(hp)] = next;
            if (prev != 0 && next == 0) {
                if (!in_run) {
                    in_run = true;
                    run_start = hp;
                }
            } else {
                flush_run(hp);
                if (dropped != 0 && next != 0) {
                    const std::uint64_t hp_base = hp << host_shift_;
                    for (unsigned b = 0; b < subpages_per_host_; ++b) {
                        if (dropped & (1u << b)) {
                            zero_subpage(hp_base + std::uint64_t(b) * kGuestPageSize, kGuestPageSize);
                        }
                    }
                }
            }
        }
        flush_run(hp_end);
    }

private:
    std::uint16_t subpage_mask(std::uint64_t hp, std::uint32_t start, std::uint64_t end) const {
        const std::uint64_t hp_base = hp << host_shift_;
        const std::uint64_t lo = std::max<std::uint64_t>(start, hp_base);
        const std::uint64_t hi = std::min<std::uint64_t>(end, hp_base + host_page_size_);
        const unsigned lo_sub = static_cast<unsigned>((lo - hp_base) / kGuestPageSize);
        const unsigned hi_sub = static_cast<unsigned>((hi - hp_base) / kGuestPageSize);
        const unsigned count = hi_sub - lo_sub;
        const std::uint32_t bits = (count >= 16u) ? 0xFFFFu : (((1u << count) - 1u) << lo_sub);
        return static_cast<std::uint16_t>(bits);
    }

    std::size_t host_page_size_ = kGuestPageSize;
    std::uint64_t address_space_bytes_ = 1ull << 32;
    unsigned host_shift_ = 12;
    unsigned subpages_per_host_ = 1;
    std::vector<std::uint16_t> masks_;
};

}  // namespace host_page_policy
