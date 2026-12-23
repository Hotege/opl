
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/test_version.cpp.in
    ${CMAKE_CURRENT_BINARY_DIR}/configure/test_version.cpp
    @ONLY
)
set(TEST_VERSION_SRC ${CMAKE_CURRENT_BINARY_DIR}/configure/test_version.cpp)

file(GLOB_RECURSE OPL_TEST_SRCS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
)

include(FetchContent)
set(GTEST_SOURCE_DIR "${PROJECT_SOURCE_DIR}/_deps/googletest")
if(EXISTS "${GTEST_SOURCE_DIR}/CMakeLists.txt")
    message(STATUS "Using existing GoogleTest: ${GTEST_SOURCE_DIR}")
    add_subdirectory(
        "${GTEST_SOURCE_DIR}"
        "${PROJECT_BINARY_DIR}/_deps/googletest-build"
        EXCLUDE_FROM_ALL
    )
else()
    message(STATUS "GoogleTest not found, downloading...")
    FetchContent_Declare(
        googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.15.2
        SOURCE_DIR "${GTEST_SOURCE_DIR}"
    )
    FetchContent_MakeAvailable(googletest)
endif()

add_executable(opl_test
    ${TEST_VERSION_SRC}
    ${OPL_TEST_SRCS}
)
target_compile_definitions(opl_test PRIVATE CODES="${CMAKE_SOURCE_DIR}/codes")
target_include_directories(opl_test PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(opl_test PRIVATE
    opl
    GTest::gtest
    GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(opl_test
    DISCOVERY_MODE PRE_TEST
)

add_test(NAME oplCliTest
    COMMAND ${CMAKE_COMMAND}
        -DOPL=$<TARGET_FILE:opl_cli>
        -DVERSION=${PROJECT_VERSION}
        -DCODES=${CMAKE_SOURCE_DIR}/codes
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli/$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/test_cli.cmake
)
