include(FetchContent)
# Dynarmic (0BSD) is fetched at configure time, never vendored into this repo.
set(DYNARMIC_FRONTENDS "A64" CACHE STRING "" FORCE)
set(DYNARMIC_TESTS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_USE_BUNDLED_EXTERNALS ON CACHE BOOL "" FORCE)
set(DYNARMIC_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_USE_PRECOMPILED_HEADERS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(dynarmic
  GIT_REPOSITORY https://github.com/azahar-emu/dynarmic.git
  GIT_TAG a46601580d5512d324104f985b5f0209dc980ddc
  GIT_SHALLOW FALSE
  GIT_SUBMODULES externals/fmt externals/mcl externals/xbyak externals/robin-map externals/zydis externals/zycore)
FetchContent_MakeAvailable(dynarmic)

find_package(ZLIB REQUIRED)
add_library(gru_loader STATIC src/elf_loader.cpp src/dynarmic_cpu.cpp src/machine.cpp src/libc_shims.cpp src/file_shims.cpp src/thread_shims.cpp src/jni.cpp src/android_java.cpp src/sys_shims.cpp src/zlib_shims.cpp src/fs_shims.cpp src/signal_shims.cpp src/libm_shims.cpp src/gles.cpp src/gles_generated.cpp src/gles_manual.cpp src/egl_shims.cpp src/printf_shims.cpp src/aaudio_shims.cpp src/session.cpp)
target_include_directories(gru_loader PUBLIC include)
target_link_libraries(gru_loader PUBLIC dynarmic ZLIB::ZLIB ${CMAKE_DL_LIBS})

add_executable(gru_elf_check tests/elf_check.cpp)
target_link_libraries(gru_elf_check PRIVATE gru_loader)
add_executable(gru_cpu_smoke tests/cpu_smoke.cpp)
target_link_libraries(gru_cpu_smoke PRIVATE gru_loader)
add_executable(gru_init_check tests/init_check.cpp)
target_link_libraries(gru_init_check PRIVATE gru_loader)
add_executable(gru_engine_check tests/engine_check.cpp)
target_link_libraries(gru_engine_check PRIVATE gru_loader)

# The game window. Windows build uses ANGLE for EGL/GLES and miniaudio (public domain / MIT-0) for sound; both are fetched at configure time.
FetchContent_Declare(miniaudio GIT_REPOSITORY https://github.com/mackron/miniaudio.git GIT_TAG 0.11.22)
FetchContent_MakeAvailable(miniaudio)
add_executable(gru_player player/main.cpp player/audio_out.cpp)
target_include_directories(gru_player PRIVATE ${miniaudio_SOURCE_DIR})
target_link_libraries(gru_player PRIVATE gru_loader)
if(WIN32)
  target_link_options(gru_player PRIVATE -mwindows)
endif()
