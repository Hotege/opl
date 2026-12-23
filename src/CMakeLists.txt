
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

# The opl command. Its target cannot be named opl, which is the library, so only
# the file is. The .pdb gets another name because both land in the same
# directory with MSVC.
add_executable(opl_cli
    ${CMAKE_CURRENT_SOURCE_DIR}/opl.cpp
)
set_target_properties(opl_cli PROPERTIES
    OUTPUT_NAME opl
    PDB_NAME opl_cli
)
target_compile_definitions(opl_cli PRIVATE OPL_USE_SHARED)
target_include_directories(opl_cli PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(opl_cli PRIVATE opl)
