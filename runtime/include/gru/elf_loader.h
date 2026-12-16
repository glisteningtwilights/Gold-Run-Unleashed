#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace gru {

struct ElfImage {
    std::string name;
    uint64_t base = 0;                          // guest address the image is mapped at
    std::vector<uint8_t> memory;                // mapped image with relocations applied
    std::map<std::string, uint64_t> exports;    // symbol -> guest address
    std::vector<std::string> needed;            // DT_NEEDED
    std::vector<std::string> undefined;         // imports to resolve
    std::vector<uint64_t> init_array;           // guest addresses
    struct Reloc { uint64_t where; std::string symbol; int64_t addend; uint32_t type; };
    std::vector<Reloc> import_relocs;           // relocations against imports (resolved by the host)
    size_t relative_relocs = 0;
    uint64_t phoff = 0; uint16_t phnum = 0;     // program headers (inside the mapped image for these libraries)
};

// Parses an AArch64 ELF shared object from memory and maps it at `base`.
// Returns false and fills `error` on failure.
bool load_elf(const std::vector<uint8_t>& file, const std::string& name, uint64_t base, ElfImage& out, std::string& error);

}  // namespace gru
