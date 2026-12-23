cmake_minimum_required(VERSION 3.22)
project(il2cppdump LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(il2cppdump SHARED il2cpp_runtime_dump.cpp)
target_compile_options(il2cppdump PRIVATE -O2 -fvisibility=hidden)
target_link_libraries(il2cppdump PRIVATE log dl)
