// Dev check: loads an AArch64 .so given on the command line and prints a summary.
#include "gru/elf_loader.h"
#include <cstdio>
#include <fstream>
#include <iterator>
int main(int argc, char** argv) {
    if (argc < 2) { std::puts("usage: gru_elf_check <lib.so>"); return 2; }
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<uint8_t> f((std::istreambuf_iterator<char>(in)), {});
    gru::ElfImage img; std::string err;
    if (!gru::load_elf(f, argv[1], 0x10000000, img, err)) { std::printf("FAILED: %s\n", err.c_str()); return 1; }
    std::printf("mapped %zu bytes, relative relocs %zu, import relocs %zu, undefined %zu, exports %zu, init_array %zu, needed %zu\n",
                img.memory.size(), img.relative_relocs, img.import_relocs.size(), img.undefined.size(), img.exports.size(), img.init_array.size(), img.needed.size());
}
