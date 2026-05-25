cmake_minimum_required(VERSION 3.25)
project(ds4bt2usbds4 VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# --------------------------------------------------------------------------- #
# Compiler diagnostics
# --------------------------------------------------------------------------- #
add_compile_options(
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wconversion
    -Wsign-conversion
    -Wnull-dereference
    $<$<CONFIG:Debug>:-fsanitize=address,undefined>
    $<$<CONFIG:Debug>:-fno-omit-frame-pointer>
)
add_link_options(
    $<$<CONFIG:Debug>:-fsanitize=address,undefined>
)

# --------------------------------------------------------------------------- #
# System dependencies
# --------------------------------------------------------------------------- #
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUDEV REQUIRED libudev)

# libacl is optional; define DS4BT2USB_HAVE_ACL if found.
pkg_check_modules(LIBACL libacl)

# --------------------------------------------------------------------------- #
# Main executable
# --------------------------------------------------------------------------- #
file(GLOB_RECURSE MAIN_SOURCES CONFIGURE_DEPENDS
    src/app/*.cpp
    src/linux/*.cpp
    src/gadget/*.cpp
    src/ds4/*.cpp
    src/bridge/*.cpp
    src/main.cpp
)

add_executable(ds4bt2usbds4 ${MAIN_SOURCES})

target_include_directories(ds4bt2usbds4 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${LIBUDEV_INCLUDE_DIRS}
)

target_link_libraries(ds4bt2usbds4 PRIVATE
    ${LIBUDEV_LIBRARIES}
)

target_compile_definitions(ds4bt2usbds4 PRIVATE
    DS4BT2USB_VERSION="${PROJECT_VERSION}"
)

if(LIBACL_FOUND)
    target_include_directories(ds4bt2usbds4 PRIVATE ${LIBACL_INCLUDE_DIRS})
    target_link_libraries(ds4bt2usbds4 PRIVATE ${LIBACL_LIBRARIES})
    target_compile_definitions(ds4bt2usbds4 PRIVATE DS4BT2USB_HAVE_ACL=1)
endif()

# --------------------------------------------------------------------------- #
# Tests
# --------------------------------------------------------------------------- #
enable_testing()

# Collect all non-main source files for linking into tests.
file(GLOB_RECURSE LIB_SOURCES CONFIGURE_DEPENDS
    src/app/*.cpp
    src/linux/*.cpp
    src/gadget/*.cpp
    src/ds4/*.cpp
    src/bridge/*.cpp
)

# Build each test file as a separate executable.
file(GLOB TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)

foreach(TEST_SRC ${TEST_SOURCES})
    get_filename_component(TEST_NAME ${TEST_SRC} NAME_WE)
    add_executable(${TEST_NAME} ${TEST_SRC} ${LIB_SOURCES})

    # Test files intentionally use assert()-only variables and helpers.
    # Suppress the false-positives that fire when NDEBUG would make asserts vanish.
    set_source_files_properties(${TEST_SRC} PROPERTIES
        COMPILE_OPTIONS "-Wno-unused-but-set-variable;-Wno-unused-variable;-Wno-unused-function"
    )

    target_include_directories(${TEST_NAME} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${LIBUDEV_INCLUDE_DIRS}
    )
    target_link_libraries(${TEST_NAME} PRIVATE ${LIBUDEV_LIBRARIES})
    target_compile_definitions(${TEST_NAME} PRIVATE
        DS4BT2USB_VERSION="${PROJECT_VERSION}"
    )
    if(LIBACL_FOUND)
        target_include_directories(${TEST_NAME} PRIVATE ${LIBACL_INCLUDE_DIRS})
        target_link_libraries(${TEST_NAME} PRIVATE ${LIBACL_LIBRARIES})
        target_compile_definitions(${TEST_NAME} PRIVATE DS4BT2USB_HAVE_ACL=1)
    endif()

    add_test(NAME ${TEST_NAME} COMMAND ${TEST_NAME})
endforeach()
