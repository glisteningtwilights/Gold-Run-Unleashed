add_library(gru_loader STATIC src/elf_loader.cpp)
target_include_directories(gru_loader PUBLIC include)
add_executable(gru_elf_check tests/elf_check.cpp)
target_link_libraries(gru_elf_check PRIVATE gru_loader)
