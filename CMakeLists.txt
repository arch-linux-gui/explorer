cmake_minimum_required(VERSION 3.16)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PROJECT_VERSION_STRING)

project(explorer VERSION ${PROJECT_VERSION_STRING} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Arch installs libexec helpers under /usr/lib (explorer-helper goes to
# /usr/lib/explorer/). Set before anything includes GNUInstallDirs, so a
# packager's -DCMAKE_INSTALL_LIBEXECDIR still wins.
set(CMAKE_INSTALL_LIBEXECDIR "lib" CACHE PATH "Program executables (LIBEXECDIR)")

find_package(Qt6 REQUIRED COMPONENTS
    Core
    Gui
    Widgets
    Network
    Concurrent
    DBus
)

find_package(PkgConfig REQUIRED)
pkg_check_modules(ALPM REQUIRED libalpm)

find_package(spdlog REQUIRED)

add_subdirectory(src/utils)
add_subdirectory(src/core)
add_subdirectory(src/gui)
add_subdirectory(src/daemon)

# Defines BUILD_TESTING (default ON) and calls enable_testing().
include(CTest)
if(BUILD_TESTING)
    find_package(Catch2 3 REQUIRED)
    add_subdirectory(tests)
endif()

add_executable(${PROJECT_NAME}
    src/main.cpp
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    gui
    core
    utils
)

target_compile_options(${PROJECT_NAME} PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

# Install target
install(TARGETS ${PROJECT_NAME}
    RUNTIME DESTINATION bin
)

# Install desktop file
install(FILES assets/explorer.desktop
    DESTINATION share/applications
)

# Install icon
install(FILES assets/explorer.png
    DESTINATION share/pixmaps
)
