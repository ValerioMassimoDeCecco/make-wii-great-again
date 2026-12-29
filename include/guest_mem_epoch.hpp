#pragma once
// Guest RAM page write-epochs for texture cache validation.
// Every host-side write to guest MEM1/MEM2 bumps the epoch of each touched 4 KiB page.
// Textures remember the page epochs observed when they were decoded; if all match on the
// next bind the encoded bytes are unchanged and the decoded texture is reused without
// comparing the full source bytes.
// Writers and texture cache lookups both run on the guest thread (CPU stores, IOS
// translation helpers, DMA/audio emulation, FIFO processing).
#include <cstddef>
#include <cstdint>

namespace WiiPort {

constexpr uint32_t kGuestMem1Size = 128u * 1024u * 1024u;
constexpr uint32_t kGuestMem2Size = 64u * 1024u * 1024u;
constexpr uint32_t kGuestPageSize = 4096u;
constexpr uint32_t kGuestMem1Pages = kGuestMem1Size / kGuestPageSize;    // 32768
constexpr uint32_t kGuestMem2Pages = kGuestMem2Size / kGuestPageSize;    // 16384
constexpr uint32_t kGuestTotalPages = kGuestMem1Pages + kGuestMem2Pages; // 49152

inline uint32_t g_GuestPageEpoch[kGuestTotalPages];

inline void TouchMem1(uint32_t offset, size_t len) {
    if (len == 0 || offset >= kGuestMem1Size) return;
    if (len > size_t(kGuestMem1Size - offset)) len = size_t(kGuestMem1Size - offset);
    const uint32_t last = uint32_t((size_t(offset) + len - 1) >> 12);
    for (uint32_t page = offset >> 12; page <= last; ++page) ++g_GuestPageEpoch[page];
}

inline void TouchMem2(uint32_t offset, size_t len) {
    if (len == 0 || offset >= kGuestMem2Size) return;
    if (len > size_t(kGuestMem2Size - offset)) len = size_t(kGuestMem2Size - offset);
    const uint32_t last = kGuestMem1Pages + uint32_t((size_t(offset) + len - 1) >> 12);
    for (uint32_t page = kGuestMem1Pages + (offset >> 12); page <= last; ++page) ++g_GuestPageEpoch[page];
}

// Mirrors GuestToHostSlow / Write*Slow: MEM1 aliases 00/80/C0/E0, MEM2 aliases 10/90/D0.
inline void TouchGuestAddress(uint32_t addr, size_t len) {
    if (len == 0) return;
    const uint8_t top1 = (addr >> 24) & 0xF8;
    if (top1 == 0x00 || top1 == 0x80 || top1 == 0xC0 || top1 == 0xE0) {
        TouchMem1(addr & (kGuestMem1Size - 1u), len);
        return;
    }
    const uint8_t top2 = (addr >> 24) & 0xFC;
    if (top2 == 0x90 || top2 == 0xD0 || top2 == 0x10) {
        TouchMem2(addr & (kGuestMem2Size - 1u), len);
    }
}

// Maps a physical GX texture address (as consumed by gx::Memory::read) to guest page indices.
// Returns false when the range is not backed by MEM1/MEM2 (e.g. locked cache); callers then
// fall back to comparing the encoded bytes.
inline bool GuestTexturePageRange(uint32_t physical, size_t size, uint32_t& firstPage, uint32_t& pageCount) {
    if (size == 0) return false;
    uint32_t base, offset, regionSize;
    if (physical < kGuestMem1Size) {
        base = 0; offset = physical; regionSize = kGuestMem1Size;
    } else if (physical >= 0x10000000u && physical < 0x10000000u + kGuestMem2Size) {
        base = kGuestMem1Pages; offset = physical - 0x10000000u; regionSize = kGuestMem2Size;
    } else {
        return false;
    }
    if (offset >= regionSize || size > size_t(regionSize - offset)) return false;
    const uint32_t lastPage = base + uint32_t((size_t(offset) + size - 1) >> 12);
    firstPage = base + (offset >> 12);
    pageCount = lastPage - firstPage + 1u;
    return true;
}

} // namespace WiiPort
