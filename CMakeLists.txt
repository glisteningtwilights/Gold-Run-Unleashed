cmake_minimum_required(VERSION 3.20)
project(GoldRunUnleashed LANGUAGES CXX)
if(WIN32)
  enable_language(RC)   # the programs' icon and version information
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(FetchContent)
FetchContent_Declare(json GIT_REPOSITORY https://github.com/nlohmann/json.git GIT_TAG v3.11.3 GIT_SHALLOW TRUE)   # used by both parts
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(json)
add_subdirectory(runtime)
add_subdirectory(launcher)
