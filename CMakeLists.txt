cmake_minimum_required(VERSION 3.20)
project(GoldRunUnleashed LANGUAGES CXX)
if(WIN32)
  enable_language(RC)   # the programs' icon and version information
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_subdirectory(runtime)
add_subdirectory(launcher)
