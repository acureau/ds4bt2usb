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
# Shared core library (used by the daemon and every test executable)
# --------------------------------------------------------------------------- #
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS
    src/app/*.cpp
    src/linux/*.cpp
    src/gadget/*.cpp
    src/ds4/*.cpp
    src/bridge/*.cpp
)

add_library(ds4bt2usb_core STATIC ${CORE_SOURCES})

target_include_directories(ds4bt2usb_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${LIBUDEV_INCLUDE_DIRS}
)

target_link_libraries(ds4bt2usb_core PUBLIC
    ${LIBUDEV_LIBRARIES}
)

target_compile_definitions(ds4bt2usb_core PUBLIC
    DS4BT2USB_VERSION="${PROJECT_VERSION}"
)

if(LIBACL_FOUND)
    target_include_directories(ds4bt2usb_core PUBLIC ${LIBACL_INCLUDE_DIRS})
    target_link_libraries(ds4bt2usb_core PUBLIC ${LIBACL_LIBRARIES})
    target_compile_definitions(ds4bt2usb_core PUBLIC DS4BT2USB_HAVE_ACL=1)
endif()

# --------------------------------------------------------------------------- #
# Main executable
# --------------------------------------------------------------------------- #
add_executable(ds4bt2usbds4 src/main.cpp)
target_link_libraries(ds4bt2usbds4 PRIVATE ds4bt2usb_core)

# --------------------------------------------------------------------------- #
# Tests
# --------------------------------------------------------------------------- #
enable_testing()

# Build each test file as a separate executable.
file(GLOB TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)

foreach(TEST_SRC ${TEST_SOURCES})
    get_filename_component(TEST_NAME ${TEST_SRC} NAME_WE)
    add_executable(${TEST_NAME} ${TEST_SRC})
    target_link_libraries(${TEST_NAME} PRIVATE ds4bt2usb_core)

    # Tests are assert()-based; keep assertions enabled even in Release builds.
    # The warning suppressions cover helpers/variables that are only referenced
    # by assert() when NDEBUG would otherwise be defined.
    target_compile_options(${TEST_NAME} PRIVATE
        -UNDEBUG
        -Wno-unused-but-set-variable
        -Wno-unused-variable
        -Wno-unused-function
    )

    add_test(NAME ${TEST_NAME} COMMAND ${TEST_NAME})
endforeach()
