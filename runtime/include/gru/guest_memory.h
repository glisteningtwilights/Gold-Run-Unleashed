#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace gru {

// Flat guest address space made of a few host-backed regions.
class GuestMemory {
public:
    void map(uint64_t base, uint8_t* host, uint64_t size) { regions_.push_back({base, size, host}); }
    uint8_t* ptr(uint64_t addr, uint64_t len = 1) const {
        for (const auto& r : regions_)
            if (addr >= r.base && addr + len <= r.base + r.size) return r.host + (addr - r.base);
        return nullptr;
    }
    template <class T> T read(uint64_t addr) const { T v{}; if (auto p = ptr(addr, sizeof(T))) std::memcpy(&v, p, sizeof(T)); return v; }
    template <class T> void write(uint64_t addr, T v) const { if (auto p = ptr(addr, sizeof(T))) std::memcpy(p, &v, sizeof(T)); }
    // Large sparse address range for the engine's own mmap/mprotect use (reserve now, commit on demand).
    // Linux: lazily backed by the OS. Windows: reserved with VirtualAlloc and committed per range.
    uint8_t* reserve(uint64_t base, uint64_t size) {
#ifdef _WIN32
        uint8_t* p = static_cast<uint8_t*>(VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS));
#else
        void* q = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        uint8_t* p = q == MAP_FAILED ? nullptr : static_cast<uint8_t*>(q);
#endif
        if (p) map(base, p, size);
        return p;
    }
    void commit(uint64_t addr, uint64_t size) {
#ifdef _WIN32
        if (auto* p = ptr(addr, 1)) VirtualAlloc(p, size, MEM_COMMIT, PAGE_READWRITE);
#else
        (void)addr; (void)size;
#endif
    }
private:
    struct Region { uint64_t base, size; uint8_t* host; };
    std::vector<Region> regions_;
};

}  // namespace gru
