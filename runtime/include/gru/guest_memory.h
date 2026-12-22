#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include <algorithm>
#include <string>
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace gru {

// Flat guest address space made of a few host-backed regions.
class GuestMemory {
public:
    static constexpr int kTableBits = 37;   // guest addresses below 2^37 get direct page-table access in the CPU
    GuestMemory() {
        size_t bytes = (size_t(1) << (kTableBits - 12)) * sizeof(void*);
#ifdef _WIN32
        table_ = static_cast<void**>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        void* q = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        table_ = q == MAP_FAILED ? nullptr : static_cast<void**>(q);
#endif
    }
    void** page_table() const { return table_; }
    void map(uint64_t base, uint8_t* host, uint64_t size) { regions_.push_back({base, size, host}); if (!lazy_) expose(base, size); }
    // Make [addr, addr+size) visible to the CPU's direct page-table path.
    void expose(uint64_t addr, uint64_t size) {
        if (!table_) return;
        for (uint64_t pg = addr & ~0xFFFull; pg < addr + size; pg += 0x1000)
            if (pg >> kTableBits == 0) table_[pg >> 12] = page_host(pg);
    }
    // Host memory the driver owns (a mapped Vulkan allocation) shown at a guest address. It wins over whatever else is mapped there until removed.
    void overlay(uint64_t base, uint8_t* host, uint64_t size) { overlays_++; regions_.insert(regions_.begin(), {base, size, host, true}); expose(base, size); }
    void remove_overlay(uint64_t base) {
        for (auto it = regions_.begin(); it != regions_.end(); ++it) if (it->base == base && it->host && overlays_ > 0) {
            uint64_t size = it->size; regions_.erase(it);
            if (table_) for (uint64_t pg = base & ~0xFFFull; pg < base + size; pg += 0x1000) if (pg >> kTableBits == 0) table_[pg >> 12] = nullptr;   // what lay under the overlay was only reserved, never committed
            return; }
    }
    // The host page behind a whole guest page for the CPU's direct path: the topmost region touching the page must cover all of it
    // (a mapping that ends mid-page must not let the reserved memory below it answer for that page; those accesses take the callbacks instead).
    uint8_t* page_host(uint64_t pg) const {
        for (const auto& r : regions_) if (pg < r.base + r.size && pg + 0x1000 > r.base) return (pg >= r.base && pg + 0x1000 <= r.base + r.size) ? r.host + (pg - r.base) : nullptr;
        return nullptr;
    }
    uint8_t* ptr(uint64_t addr, uint64_t len = 1) const {
        for (const auto& r : regions_)
            if (addr >= r.base && len <= r.size && addr - r.base <= r.size - len) return r.host + (addr - r.base);
        return nullptr;
    }
    template <class T> T read(uint64_t addr) const { T v{}; if (auto p = ptr(addr, sizeof(T))) std::memcpy(&v, p, sizeof(T)); return v; }
    template <class T> void write(uint64_t addr, T v) const { if (auto p = ptr(addr, sizeof(T))) std::memcpy(p, &v, sizeof(T)); }
    // Where a host address sits in the guest's address space (for crash logs): "guest 0x... in the region 0x...+0x..., kind".
    std::string describe_host(const void* host) const {
        const uint8_t* h = static_cast<const uint8_t*>(host); char b[200];
        for (const auto& r : regions_) if (h >= r.host && h < r.host + r.size) {
            std::snprintf(b, sizeof b, "guest 0x%llx, in the region 0x%llx+0x%llx", (unsigned long long)(r.base + uint64_t(h - r.host)), (unsigned long long)r.base, (unsigned long long)r.size); return b; }
        return "not inside any guest region";
    }
    // Large sparse address range for the engine's own mmap/mprotect use (reserve now, commit on demand).
    // Linux: lazily backed by the OS. Windows: reserved with VirtualAlloc and committed per range.
    uint8_t* reserve(uint64_t base, uint64_t size) {
#ifdef _WIN32
        uint8_t* p = static_cast<uint8_t*>(VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS));
#else
        void* q = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        uint8_t* p = q == MAP_FAILED ? nullptr : static_cast<uint8_t*>(q);
#endif
        if (p) { lazy_ = true; map(base, p, size); lazy_ = false; }
        return p;
    }
    void commit(uint64_t addr, uint64_t size) {
#ifdef _WIN32
        // commit the reserved memory itself, never a driver mapping that happens to be shown at the same guest address
        for (const auto& r : regions_) if (!r.overlay && addr >= r.base && addr < r.base + r.size) {
            uint64_t n = std::min<uint64_t>(size, r.base + r.size - addr);
            if (!VirtualAlloc(r.host + (addr - r.base), n, MEM_COMMIT, PAGE_READWRITE)) { std::fprintf(stderr, "[mem] could not commit 0x%llx bytes at guest 0x%llx (error %lu)\n", (unsigned long long)n, (unsigned long long)addr, GetLastError()); return; }
            break; }
#endif
        expose(addr, size);
    }
private:
    struct Region { uint64_t base, size; uint8_t* host; bool overlay = false; };
    std::vector<Region> regions_;
    void** table_ = nullptr;
    bool lazy_ = false; int overlays_ = 0;
};

}  // namespace gru
