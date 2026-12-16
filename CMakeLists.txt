
cmake_minimum_required(VERSION 3.18)

project(opl
    VERSION 1.0.0
    LANGUAGES C CXX
)
set(CMAKE_CXX_STANDARD 17)

option(BUILD_TESTING "Build testing" ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
add_subdirectory(src)
include(CTest)
if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(tests)
endif()
