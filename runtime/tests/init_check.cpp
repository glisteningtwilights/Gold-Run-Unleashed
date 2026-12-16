// Dev check: loads libil2cpp.so from a directory and runs its init functions through the translator.
#include "gru/machine.h"
#include <cstdio>
#include <cstdlib>
int main(int argc, char** argv) {
    if (argc < 3) { std::puts("usage: gru_init_check <dir with arm64 libs> <host Data dir (contains Managed/Metadata)>"); return 2; }
    gru::Machine m; std::string err; m.data_dir = argv[2]; m.trace = std::getenv("GRU_TRACE") != nullptr;
    if (!m.load_library(std::string(argv[1]) + "/libil2cpp.so", 0x10000000, err)) { std::printf("load failed: %s\n", err.c_str()); return 1; }
    auto* img = m.image("libil2cpp.so");
    int ok = 0;
    for (uint64_t fn : img->init_array) { m.call(fn, {0, 0, 0}); ok++; }
    std::printf("ran %d init functions\n", ok);
    m.call(m.find_export("il2cpp_set_data_dir"), {m.alloc_cstr("/data/Data/Managed")});
    uint64_t r = m.call(m.find_export("il2cpp_init"), {m.alloc_cstr("gru")});
    std::printf("il2cpp_init -> %llu\n", (unsigned long long)r);
    for (auto& [n, c] : m.unimplemented) std::printf("  unimplemented: %s x%d\n", n.c_str(), c);
}
