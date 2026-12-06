cmake_minimum_required(VERSION 3.16)
project(sanma-ai CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-O2 -Wall)

add_library(engine engine/shanten.cpp)
target_include_directories(engine PUBLIC engine)

add_executable(test_shanten tests/test_shanten.cpp)
target_link_libraries(test_shanten PRIVATE engine)

add_executable(sanma_bot bot/main.cpp)
target_link_libraries(sanma_bot PRIVATE engine)
target_include_directories(sanma_bot PRIVATE third_party)

enable_testing()
add_test(NAME shanten COMMAND test_shanten)
