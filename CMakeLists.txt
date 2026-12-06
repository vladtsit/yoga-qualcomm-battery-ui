cmake_minimum_required(VERSION 3.24)

set(YOGA_RELEASE_VERSION "1.0.0" CACHE STRING "Release version (major.minor.patch)")
if(NOT YOGA_RELEASE_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "YOGA_RELEASE_VERSION must use major.minor.patch.")
endif()

project(YogaBatteryControl LANGUAGES CXX VERSION "${YOGA_RELEASE_VERSION}")

if(NOT WIN32)
    message(FATAL_ERROR "Yoga Battery Control targets Windows.")
endif()
if(NOT MSVC)
    message(FATAL_ERROR "Yoga Battery Control requires the Visual Studio C++ toolchain.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(YOGA_BUILD_TESTS "Build non-writing unit tests" ON)

add_library(yoga_core STATIC
    src/core.cpp
)
target_include_directories(yoga_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_options(yoga_core PRIVATE /W4 /WX /permissive- /utf-8)

set(YOGA_ICON_PATH "${CMAKE_CURRENT_BINARY_DIR}/generated/YogaBatteryControl.ico")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
execute_process(
    COMMAND powershell.exe -NoLogo -NoProfile -NonInteractive
        -ExecutionPolicy Bypass
        -File "${CMAKE_CURRENT_SOURCE_DIR}/resources/Generate-Icon.ps1"
        -OutputPath "${YOGA_ICON_PATH}"
    RESULT_VARIABLE YOGA_ICON_RESULT
)
if(NOT YOGA_ICON_RESULT EQUAL 0)
    message(FATAL_ERROR "Could not generate the application icon.")
endif()

set(YOGA_RESOURCE_VERSION "${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0")
set(YOGA_ASSEMBLY_VERSION "${PROJECT_VERSION}.0")
configure_file(
    resources/app.rc.in
    "${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc"
    @ONLY
)
configure_file(
    resources/YogaBatteryControl.manifest.in
    "${CMAKE_CURRENT_BINARY_DIR}/generated/YogaBatteryControl.manifest"
    @ONLY
)

add_executable(YogaBatteryControl WIN32
    src/main.cpp
    src/windows_services.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/YogaBatteryControl.manifest"
)
target_compile_definitions(YogaBatteryControl PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_compile_options(YogaBatteryControl PRIVATE /W4 /WX /permissive- /utf-8)
target_include_directories(YogaBatteryControl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(YogaBatteryControl PRIVATE
    yoga_core
    bcrypt
    powrprof
    uxtheme
)
target_link_options(
    YogaBatteryControl
    PRIVATE
        /DYNAMICBASE
        /NXCOMPAT
        "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'"
)
set_target_properties(YogaBatteryControl PROPERTIES
    OUTPUT_NAME "YogaBatteryControl"
)

if(YOGA_BUILD_TESTS)
    enable_testing()
    add_executable(yoga_core_tests tests/core_tests.cpp)
    target_compile_definitions(yoga_core_tests PRIVATE YOGA_TEST_BUILD=1)
    target_compile_options(yoga_core_tests PRIVATE /W4 /WX /permissive- /utf-8)
    target_link_libraries(yoga_core_tests PRIVATE yoga_core)
    add_test(NAME yoga_core_tests COMMAND yoga_core_tests)
    add_test(
        NAME startup_elevation_invariants
        COMMAND powershell.exe -NoLogo -NoProfile -NonInteractive
            -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/Test-StartupElevation.ps1"
            -Repository "${CMAKE_CURRENT_SOURCE_DIR}"
            -Manifest "${CMAKE_CURRENT_BINARY_DIR}/generated/YogaBatteryControl.manifest"
            -Icon "${YOGA_ICON_PATH}"
    )
    add_test(
        NAME package_staging_safety
        COMMAND powershell.exe -NoLogo -NoProfile -NonInteractive
            -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/Test-PackageSafety.ps1"
            -Repository "${CMAKE_CURRENT_SOURCE_DIR}"
    )
endif()

install(TARGETS YogaBatteryControl RUNTIME DESTINATION .)
install(FILES
    README.md
    LICENSE
    SECURITY.md
    DESTINATION .
)
