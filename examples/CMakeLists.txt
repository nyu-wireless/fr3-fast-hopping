# SPDX-License-Identifier: GPL-3.0-or-later
# cmake -S . -B build -DCMAKE_PREFIX_PATH=$HOME/uhd-fastlock && cmake --build build
cmake_minimum_required(VERSION 3.16)
project(fr3_fast_hopping_examples LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(UHD 4.11 CONFIG REQUIRED)
message(STATUS "UHD found in ${UHD_DIR}")

foreach(example hop_b210 hop_two_level)
  add_executable(${example} ${example}.cpp)
  target_include_directories(${example} PRIVATE ${UHD_INCLUDE_DIRS})
  target_link_libraries(${example} PRIVATE ${UHD_LIBRARIES})
  target_compile_options(${example} PRIVATE -Wall -Wextra)
endforeach()
