
cmake_minimum_required(VERSION 3.15)

project(NetTimeSync VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(BUILD_TESTS "Build unit tests" ON)

enable_testing()

# Find C++ source files
file(GLOB_RECURSE SRC_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

if(NOT SRC_FILES)
    message(FATAL_ERROR "No .cpp source files found in the src directory!")
endif()

# Main application
add_executable(nettimesync ${SRC_FILES})

if(WIN32)
    target_link_libraries(nettimesync PRIVATE ws2_32)
endif()

# Google Test
if(BUILD_TESTS)
    find_package(GTest REQUIRED)

    # Add a separate test executable when test source files exist
    file(GLOB_RECURSE TEST_FILES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp"
    )

    if(TEST_FILES)
        add_executable(nettimesync_test ${TEST_FILES})

        target_link_libraries(nettimesync_test
            PRIVATE
            GTest::gtest
            GTest::gtest_main
        )

        add_test(NAME nettimesync_test COMMAND nettimesync_test)
    else()
        message(WARNING "BUILD_TESTS is ON, but no test source files were found.")
    endif()
endif()
