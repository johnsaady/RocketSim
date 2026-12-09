cmake_minimum_required(VERSION 3.16)
project(RocketSim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  add_compile_options(/utf-8 /W3)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# The physics engine (plain C++, works on any OS)
add_library(physics STATIC src/physics.cpp)
target_include_directories(physics PUBLIC src)

# The Windows app (Win32 + GDI+, both built into Windows)
if(WIN32)
  add_executable(RocketSim WIN32 src/main.cpp)
  target_link_libraries(RocketSim PRIVATE physics gdiplus winmm)
  if(MINGW)
    target_link_options(RocketSim PRIVATE -municode)
  endif()
endif()

# Console program that flies every preset mission and prints the results
add_executable(RocketSimTest src/test_missions.cpp)
target_link_libraries(RocketSimTest PRIVATE physics)
