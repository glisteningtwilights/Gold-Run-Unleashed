// The memory the game asks for (malloc and mmap), given out again once the game has given it back.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>
#include "gru/guest_memory.h"

namespace gru {

// Address ranges that are free to use again. Neighbours are joined; the smallest range that fits is used first.
class FreeRanges {
public:
    void add(uint64_t at, uint64_t size);
    uint64_t take(uint64_t size);              // 0 if nothing fits
    void remove(uint64_t at, uint64_t size);   // this part is in use, whatever the list says
    uint64_t total() const { return total_; }
private:
    void insert(uint64_t at, uint64_t size) { at_[at] = size; by_size_.insert({size, at}); total_ += size; }
    void erase(std::map<uint64_t, uint64_t>::iterator i) { by_size_.erase({i->second, i->first}); total_ -= i->second; at_.erase(i); }
    std::map<uint64_t, uint64_t> at_; std::set<std::pair<uint64_t, uint64_t>> by_size_; uint64_t total_ = 0;
};

// malloc, free and relatives. Small blocks come in fixed sizes and go back to a list for that size; big ones are kept as ranges.
class GuestHeap {
public:
    // `more(size)` gives fresh, zeroed memory aligned to 16 bytes that is never given back, or 0.
    GuestHeap(GuestMemory& mem, std::function<uint64_t(uint64_t)> more) : mem_(mem), more_(std::move(more)) {}
    uint64_t alloc(uint64_t size, uint64_t align = 16, bool zero = false);   // 0 if there is no memory left
    void free(uint64_t p);            // a pointer that did not come from here is left alone
    uint64_t resize(uint64_t p, uint64_t size);
    bool owns(uint64_t p) const;
    uint64_t used() const { return used_; }
    uint64_t taken() const { return taken_; }
private:
    static constexpr uint64_t kHeader = 32, kBig = 256 * 1024;   // before each block: its size, where it really starts, its real length, and a mark that proves it is one of ours
    static uint64_t mark(uint64_t p) { return (p * 0x9E3779B97F4A7C15ull) ^ 0x6772756E68656170ull; }
    static int class_of(uint64_t total); static uint64_t class_size(int c);
    GuestMemory& mem_; std::function<uint64_t(uint64_t)> more_; std::array<std::vector<uint64_t>, 144> spare_; FreeRanges big_; uint64_t used_ = 0, taken_ = 0;
};
}  // namespace gru
