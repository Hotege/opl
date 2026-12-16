
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/version.cpp.in
    ${CMAKE_CURRENT_BINARY_DIR}/configure/version.cpp
    @ONLY
)
set(VERSION_SRC ${CMAKE_CURRENT_BINARY_DIR}/configure/version.cpp)

file(GLOB_RECURSE OPL_SRCS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
)

list(FILTER OPL_SRCS EXCLUDE REGEX
    ".*/(opl\\.cpp|oplc\\.cpp)$"
)

add_library(opl SHARED
    ${OPL_SRCS}
    ${VERSION_SRC}
)
target_compile_definitions(opl PRIVATE OPL_BUILD_SHARED)
target_include_directories(opl PRIVATE ${CMAKE_SOURCE_DIR}/include)
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(opl PRIVATE $<$<CONFIG:Release>:-O2>)
else()
    target_compile_options(opl PRIVATE $<$<CONFIG:Release>:-O2>)
    target_link_options(opl PRIVATE $<$<CONFIG:Release>:-s>)
endif()
