#include "gru/guest_heap.h"
#include <algorithm>
#include <bit>
#include <cstring>

namespace gru {
void FreeRanges::add(uint64_t at, uint64_t size) {
    if (!size) return; remove(at, size);   // given back twice: count it once
    auto next = at_.lower_bound(at);
    if (next != at_.end() && at + size == next->first) { size += next->second; auto gone = next++; erase(gone); }
    if (next != at_.begin()) { auto before = std::prev(next); if (before->first + before->second == at) { at = before->first; size += before->second; erase(before); } }
    insert(at, size);
}
uint64_t FreeRanges::take(uint64_t size) {
    auto i = by_size_.lower_bound({size, 0}); if (i == by_size_.end()) return 0;
    const uint64_t have = i->first, at = i->second; erase(at_.find(at)); if (have > size) insert(at + size, have - size); return at;
}
void FreeRanges::remove(uint64_t at, uint64_t size) {
    auto i = at_.upper_bound(at); if (i != at_.begin()) --i;
    while (i != at_.end() && i->first < at + size) {
        const uint64_t s = i->first, e = s + i->second; auto here = i++; if (e <= at) continue;
        erase(here); if (s < at) insert(s, at - s); if (e > at + size) insert(at + size, e - at - size);
    }
}

// Steps of 16 bytes up to 1 KB, then eight steps each time the size doubles, up to 256 KB.
int GuestHeap::class_of(uint64_t n) {
    if (n <= 1024) return int((n + 15) / 16);
    const int top = 63 - std::countl_zero(n - 1), step = top - 3;   // n - 1 is in [2^top, 2^(top+1))
    return 64 + (top - 10) * 8 + int(((n - 1) >> step) & 7) + 1;
}
uint64_t GuestHeap::class_size(int c) { if (c <= 64) return uint64_t(c) * 16; const int k = c - 65, top = 10 + k / 8; return (uint64_t(1) << top) + (uint64_t(k % 8 + 1) << (top - 3)); }

uint64_t GuestHeap::alloc(uint64_t size, uint64_t align, bool zero) {
    if (size > (uint64_t(1) << 40)) return 0;
    align = std::max<uint64_t>(align, 16); const uint64_t want = size + kHeader + (align > 16 ? align : 0); uint64_t start = 0, length; bool fresh = false;
    if (want <= kBig) { const int c = class_of(want); length = class_size(c); auto& s = spare_[size_t(c)]; if (!s.empty()) { start = s.back(); s.pop_back(); } }
    else length = (want + 0xFFF) & ~0xFFFull;
    if (!start && length > 1024) start = big_.take(length);
    if (!start) { start = more_(length); fresh = true; taken_ += start ? length : 0; if (!start) { start = big_.take(length); fresh = false; } if (!start) return 0; }
    const uint64_t p = (start + kHeader + align - 1) & ~(align - 1), head[4] = {size, start, length, mark(p)};
    std::memcpy(mem_.ptr(p - kHeader, kHeader), head, kHeader); used_ += length;
    if (zero && !fresh && size) std::memset(mem_.ptr(p, size), 0, size);
    return p;
}
bool GuestHeap::owns(uint64_t p) const { return p > kHeader && !(p & 15) && mem_.read<uint64_t>(p - 8) == mark(p); }
void GuestHeap::free(uint64_t p) {
    if (!p || !owns(p)) return;
    const uint64_t start = mem_.read<uint64_t>(p - 24), length = mem_.read<uint64_t>(p - 16); mem_.write<uint64_t>(p - 8, 0); used_ -= length;
    if (length <= kBig && class_size(class_of(length)) == length) spare_[size_t(class_of(length))].push_back(start); else big_.add(start, length);
}
uint64_t GuestHeap::resize(uint64_t p, uint64_t size) {
    if (!p) return alloc(size);
    const uint64_t old = mem_.read<uint64_t>(p - kHeader), start = mem_.read<uint64_t>(p - 24), length = mem_.read<uint64_t>(p - 16);
    if (size <= start + length - p && size + kHeader >= length / 2) { mem_.write<uint64_t>(p - kHeader, size); return p; }
    const uint64_t n = alloc(size); if (!n) return 0;
    if (const uint64_t k = std::min(old, size)) std::memcpy(mem_.ptr(n, k), mem_.ptr(p, k), k); free(p); return n;
}
}  // namespace gru
