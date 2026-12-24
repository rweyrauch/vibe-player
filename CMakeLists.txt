cmake_minimum_required(VERSION 3.21)  # notcurses 3.0.14+ requires 3.21
project(vibe-player VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# compile_commands.json, for clang-tidy and editors
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Fetch libraries. GIT_SHALLOW leaves out their history, over 1 GB in all.
include(FetchContent)

# Fetch cxxopts library
FetchContent_Declare(
    cxxopts
    GIT_REPOSITORY https://github.com/jarro2783/cxxopts.git
    GIT_TAG v3.3.1
    GIT_SHALLOW TRUE
)

# Fetch miniaudio library (header only: common/src/track_stream.cpp compiles the
# implementation). SOURCE_SUBDIR points at a directory with no CMakeLists.txt so
# FetchContent only downloads it and does not add miniaudio's own "miniaudio"
# target, which would clash with the one llama.cpp defines in vendor/miniaudio.
FetchContent_Declare(
    miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 0.11.26
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR header-only-no-cmake
)

# Fetch nlohmann/json library
FetchContent_Declare(
    json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW TRUE
)

# Fetch cpp-httplib library
FetchContent_Declare(
    httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    GIT_TAG v0.72.0
    GIT_SHALLOW TRUE
)

# Fetch spdlog library
FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.17.0
    GIT_SHALLOW TRUE
)

# Fetch notcurses library
FetchContent_Declare(
    notcurses
    GIT_REPOSITORY https://github.com/dankamongmen/notcurses.git
    GIT_TAG v3.0.18
    GIT_SHALLOW TRUE
)
set(USE_QRCODEGEN OFF CACHE BOOL "" FORCE)
set(USE_PANDOC OFF CACHE BOOL "" FORCE)
set(BUILD_FFI_LIBRARY OFF CACHE BOOL "" FORCE)
set(BUILD_EXECUTABLES OFF CACHE BOOL "" FORCE)
set(USE_MULTIMEDIA "ffmpeg" CACHE STRING "" FORCE)
set(USE_DEFLATE OFF CACHE BOOL "" FORCE)

# Fetch TagLib library
FetchContent_Declare(
    taglib
    GIT_REPOSITORY https://github.com/taglib/taglib.git
    GIT_TAG v2.3.2
    GIT_SHALLOW TRUE
)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_BINDINGS OFF CACHE BOOL "" FORCE)

# Fetch GoogleTest, for the unit tests
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.18.0
    GIT_SHALLOW TRUE
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)

# Fetch llama.cpp library
FetchContent_Declare(
    llama
    GIT_REPOSITORY https://github.com/ggerganov/llama.cpp.git
    # Pinned: master breaks often (e.g. src/models/moshi.cpp fails to compile after b13468)
    GIT_TAG b13468
    GIT_SHALLOW TRUE
)

# Configure llama.cpp build options
set(LLAMA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(LLAMA_CURL OFF CACHE BOOL "" FORCE)
# Build ggml for a fixed CPU level, not the build machine's (GGML_NATIVE would
# add -march=native, and the programs would then crash with "Illegal
# instruction" on older CPUs). On x86-64 the level is x86-64-v3: AVX2, FMA,
# F16C and BMI2, which every x86-64 CPU since Intel Haswell (2013) and AMD Zen
# has. Other architectures ignore these options.
set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
set(GGML_AVX ON CACHE BOOL "" FORCE)
set(GGML_AVX2 ON CACHE BOOL "" FORCE)
set(GGML_FMA ON CACHE BOOL "" FORCE)
set(GGML_F16C ON CACHE BOOL "" FORCE)
set(GGML_BMI2 ON CACHE BOOL "" FORCE)
set(GGML_AVX_VNNI OFF CACHE BOOL "" FORCE)
set(GGML_AVX512 OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(cxxopts miniaudio json httplib spdlog notcurses taglib llama)

# tui-player links notcurses statically, so it does not depend on the
# libnotcurses*.so files in the build tree (they are found there through the
# binary's RUNPATH, which breaks once the build tree is gone, and the system
# copy may be a different version). notcurses' static library asks for FFmpeg's
# full static dependency list (pkg-config --static), which needs the static or
# development files of every codec FFmpeg was built with. Link FFmpeg's shared
# libraries instead, as the shared notcurses library does: keep the CMake
# targets in the list (notcurses-core-static) and replace the rest.
get_target_property(_nc_static_libs notcurses-static INTERFACE_LINK_LIBRARIES)
set(_nc_static_targets "")
foreach(_lib IN LISTS _nc_static_libs)
    if(TARGET "${_lib}")
        list(APPEND _nc_static_targets "${_lib}")
    endif()
endforeach()
set_target_properties(notcurses-static PROPERTIES INTERFACE_LINK_LIBRARIES
    "${_nc_static_targets};${AVCODEC_LIBRARIES};${AVDEVICE_LIBRARIES};${AVFORMAT_LIBRARIES};${SWSCALE_LIBRARIES};${AVUTIL_LIBRARIES}")

find_package(Threads REQUIRED)

# Include directories
include_directories(${miniaudio_SOURCE_DIR})
include_directories(${miniaudio_SOURCE_DIR}/extras)
include_directories(${taglib_SOURCE_DIR}/taglib)
include_directories(${taglib_SOURCE_DIR}/taglib/toolkit)
include_directories(${taglib_SOURCE_DIR}/taglib/mpeg/id3v2)
include_directories(${taglib_SOURCE_DIR}/taglib/ogg)
include_directories(${taglib_SOURCE_DIR}/taglib/flac)
include_directories(${taglib_BINARY_DIR})
include_directories(${notcurses_SOURCE_DIR}/include)

# CPack configuration for creating .deb packages
set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGE_NAME "vibe-player")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Vibe Player - AI-powered music player and playlist generator")
# Lines of the long description stay under 80 columns, as Debian expects
set(CPACK_PACKAGE_DESCRIPTION "An AI-powered command-line music player and playlist generator.
Features include AI playlist generation, playback controls, volume
adjustment, seeking, and full library search.")
set(CPACK_PACKAGE_CONTACT "Rick Weyrauch <rpweyrauch@gmail.com>")
set(CPACK_PACKAGE_VENDOR "Rick Weyrauch")

# Debian-specific settings
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Rick Weyrauch <rpweyrauch@gmail.com>")
set(CPACK_DEBIAN_PACKAGE_SECTION "sound")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
# Work out Depends from the shared libraries the programs actually link
# (FFmpeg, OpenSSL, zstd and so on), using dpkg-shlibdeps
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/rweyrauch/vibe-player")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
# Strip the programs, and give packaged directories the usual 0755 whatever
# the umask of the user building the package
set(CPACK_STRIP_FILES ON)
set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

# Package metadata
set(CPACK_RESOURCE_FILE_README "${CMAKE_SOURCE_DIR}/README.md")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")

# Debian packages carry their license as /usr/share/doc/<package>/copyright
install(FILES LICENSE DESTINATION share/doc/vibe-player RENAME copyright COMPONENT vibe-player)

# The package's changelog (Debian format) must describe this version
set(DEBIAN_CHANGELOG "${CMAKE_SOURCE_DIR}/packaging/debian-changelog")
file(STRINGS "${DEBIAN_CHANGELOG}" DEBIAN_CHANGELOG_TOP LIMIT_COUNT 1)
if(NOT DEBIAN_CHANGELOG_TOP MATCHES "^vibe-player \\(${PROJECT_VERSION}\\) ")
    message(FATAL_ERROR "The top entry of packaging/debian-changelog is not for version "
                        "${PROJECT_VERSION}: add an entry for it, and one to CHANGELOG.md")
endif()

# Debian wants the changelog and the man pages compressed with gzip -9n (-n
# leaves out the file name and time, so the package builds the same each time)
find_program(GZIP_EXECUTABLE gzip REQUIRED)
set(MAN_PAGES vibe-playlist.1 vibe-player.1 tui-player.1)
set(COMPRESSED_DOCS)
foreach(page IN LISTS MAN_PAGES)
    list(APPEND COMPRESSED_DOCS "${CMAKE_BINARY_DIR}/man/${page}.gz")
    add_custom_command(
        OUTPUT "${CMAKE_BINARY_DIR}/man/${page}.gz"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/man"
        COMMAND ${GZIP_EXECUTABLE} -9n -c "${CMAKE_SOURCE_DIR}/man/${page}" > "${CMAKE_BINARY_DIR}/man/${page}.gz"
        DEPENDS "${CMAKE_SOURCE_DIR}/man/${page}"
        COMMENT "Compressing man page ${page}"
        VERBATIM)
    install(FILES "${CMAKE_BINARY_DIR}/man/${page}.gz" DESTINATION share/man/man1 COMPONENT vibe-player)
endforeach()
add_custom_command(
    OUTPUT "${CMAKE_BINARY_DIR}/changelog.gz"
    COMMAND ${GZIP_EXECUTABLE} -9n -c "${DEBIAN_CHANGELOG}" > "${CMAKE_BINARY_DIR}/changelog.gz"
    DEPENDS "${DEBIAN_CHANGELOG}"
    COMMENT "Compressing the changelog"
    VERBATIM)
list(APPEND COMPRESSED_DOCS "${CMAKE_BINARY_DIR}/changelog.gz")
add_custom_target(vibe-player-docs ALL DEPENDS ${COMPRESSED_DOCS})
install(FILES "${CMAKE_BINARY_DIR}/changelog.gz" DESTINATION share/doc/vibe-player COMPONENT vibe-player)

# Package only this project's programs (install component "vibe-player"), not
# what the fetched dependencies install: TagLib's and notcurses' headers,
# libraries, CMake and pkg-config files, and taglib-config
set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};${PROJECT_NAME};vibe-player;/")

include(CPack)

# Optional AddressSanitizer and UndefinedBehaviorSanitizer build of this
# project's code (not the fetched libraries), for running the tests under
option(VIBE_PLAYER_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(VIBE_PLAYER_SANITIZE)
    # float-cast-overflow (a double too large for the integer it is converted
    # to) is not part of "undefined" in GCC, so it is named on its own
    add_compile_options(-fsanitize=address,undefined,float-cast-overflow -fno-omit-frame-pointer
                        -fno-sanitize-recover=undefined,float-cast-overflow)
    add_link_options(-fsanitize=address,undefined,float-cast-overflow)
endif()

add_subdirectory(common)
add_subdirectory(player)
add_subdirectory(list)
add_subdirectory(tui_player)

# Unit tests (GoogleTest) and command-line tests (bash), run with ctest
option(VIBE_PLAYER_BUILD_TESTS "Build the tests" ON)
if(VIBE_PLAYER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Static analysis of this project's code (not the fetched libraries), with the
# checks in .clang-tidy:  cmake --build build --target tidy
# It only needs the configured build folder, not a finished build.
find_program(CLANG_TIDY_EXECUTABLE clang-tidy)
find_program(RUN_CLANG_TIDY_EXECUTABLE run-clang-tidy)
if(CLANG_TIDY_EXECUTABLE AND RUN_CLANG_TIDY_EXECUTABLE)
    # Matches the source files to check and the headers to report on
    string(REGEX REPLACE "([][+.*()^$?|{}\\\\])" "\\\\\\1" TIDY_ROOT "${CMAKE_SOURCE_DIR}")
    set(TIDY_FILES "^${TIDY_ROOT}/(common|list|player|tui_player|tests)/")
    set(TIDY_COMMAND ${RUN_CLANG_TIDY_EXECUTABLE} -quiet
        -clang-tidy-binary ${CLANG_TIDY_EXECUTABLE}
        -p ${CMAKE_BINARY_DIR}
        -header-filter=${TIDY_FILES})
    add_custom_target(tidy
        COMMAND ${TIDY_COMMAND} ${TIDY_FILES}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Running clang-tidy"
        USES_TERMINAL
        VERBATIM)
    # The same for just the files this branch changes, and those that include
    # them:  cmake --build build --target tidy-changed
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_custom_target(tidy-changed
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/cmake/tidy_changed.py
                ${CMAKE_SOURCE_DIR} ${TIDY_COMMAND}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Running clang-tidy on the changed files"
            USES_TERMINAL
            VERBATIM)
    endif()
endif()
