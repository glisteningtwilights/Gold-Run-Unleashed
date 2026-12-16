#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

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
private:
    struct Region { uint64_t base, size; uint8_t* host; };
    std::vector<Region> regions_;
};

}  // namespace gru
