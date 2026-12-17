# Launcher core (folders, settings, APK install, mod list) plus the Windows launcher window.
include(FetchContent)
FetchContent_Declare(miniz GIT_REPOSITORY https://github.com/richgel999/miniz.git GIT_TAG 3.0.2)
FetchContent_Declare(json GIT_REPOSITORY https://github.com/nlohmann/json.git GIT_TAG v3.11.3 GIT_SHALLOW TRUE)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_FUZZERS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(miniz json)

add_library(gru_launcher_core STATIC core/layout.cpp core/settings.cpp core/installer.cpp core/mods_create.cpp core/mods.cpp core/updater.cpp)
target_include_directories(gru_launcher_core PUBLIC core)
target_link_libraries(gru_launcher_core PUBLIC miniz nlohmann_json::nlohmann_json)

add_executable(launcher_core_check tests/core_check.cpp)
target_link_libraries(launcher_core_check PRIVATE gru_launcher_core)

if(NOT GRU_VERSION)
  set(GRU_VERSION "dev")
endif()
if(WIN32)
  FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb.git GIT_TAG master GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(stb)
  if(TRUE)
    set(GRU_LAUNCHER_RC app/launcher.rc)   # the manifest turns on modern controls and sharp text on high-DPI screens
  endif()
  add_executable(GoldRunUnleashed WIN32 app/main_win.cpp app/update_win.cpp ${GRU_LAUNCHER_RC})
  target_compile_definitions(GoldRunUnleashed PRIVATE GRU_VERSION="${GRU_VERSION}" GRU_COMMIT="${GRU_COMMIT}")   # the release tag this build belongs to; "dev" for local builds
  target_include_directories(GoldRunUnleashed PRIVATE app ${stb_SOURCE_DIR})
  target_link_libraries(GoldRunUnleashed PRIVATE gru_launcher_core comctl32 comdlg32 shell32 uxtheme msimg32 winhttp)
  target_link_options(GoldRunUnleashed PRIVATE -municode)
  if(TRUE)
    set_source_files_properties(app/launcher.rc PROPERTIES INCLUDE_DIRECTORIES ${PROJECT_SOURCE_DIR}/resources)
  endif()
endif()
