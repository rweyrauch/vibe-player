# Tests: GoogleTest unit tests for the shared code, and bash scripts that run
# the three programs. Run them all from the build folder with:  ctest
# (ctest -L unit or ctest -L cli runs just one kind)

FetchContent_MakeAvailable(googletest)
include(GoogleTest)

# Writes short silent WAV files with tags, for the tests to play and scan
add_executable(make-test-media tools/make_test_media.cpp)
target_link_libraries(make-test-media tag)
# TagLib's WAV headers include their neighbours by bare name
set(TAGLIB_RIFF_INCLUDES ${taglib_SOURCE_DIR}/taglib/riff ${taglib_SOURCE_DIR}/taglib/riff/wav)
target_include_directories(make-test-media PRIVATE ${TAGLIB_RIFF_INCLUDES})

add_executable(vibe-player-tests
    unit/test_text_util.cpp
    unit/test_playlist.cpp
    unit/test_metadata.cpp
    unit/test_metadata_cache.cpp
    unit/test_album_art.cpp
    unit/test_image.cpp
    unit/test_lyrics.cpp
    unit/test_lyrics_rows.cpp
    unit/test_log_tail.cpp
    unit/test_playlist_search.cpp
    unit/test_playlist_view.cpp
    unit/test_theme.cpp
    unit/test_spectrum.cpp
    unit/test_track_info.cpp
    unit/test_prompt_builder.cpp
    unit/test_library_search.cpp
    unit/test_library_tools.cpp
    unit/test_keyword_backend.cpp
    unit/test_similar_tracks.cpp
    unit/test_playlist_length.cpp
    unit/test_tag_filter.cpp
    unit/test_variety.cpp
    unit/test_playlist_maker.cpp
    unit/test_api_usage.cpp
    unit/test_chat_history.cpp
    unit/test_chat_rules.cpp
    unit/test_chat_session.cpp
    unit/test_line_editor.cpp
    unit/test_playback.cpp
    unit/test_track_stream.cpp
    unit/test_volume_leveler.cpp
    unit/test_session.cpp
    unit/test_settings.cpp
    unit/test_support.cpp
)
target_link_libraries(vibe-player-tests
    vibe-playlist-core
    tui-player-core
    vibe-player-common
    GTest::gtest_main
)
# The unit tests make media files with the same code as make-test-media
target_include_directories(vibe-player-tests PRIVATE tools unit ${TAGLIB_RIFF_INCLUDES})
target_compile_definitions(vibe-player-tests PRIVATE
    MAKE_TEST_MEDIA_NO_MAIN
    TEST_MEDIA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/media")
target_sources(vibe-player-tests PRIVATE tools/make_test_media.cpp)
# In the sanitizer build, ignore leaks in audio libraries miniaudio loads and
# unloads at run time (see lsan.supp)
set(SANITIZER_TEST_ENV)
if(VIBE_PLAYER_SANITIZE)
    set(SANITIZER_TEST_ENV "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/lsan.supp:print_suppressions=0")
endif()

set(UNIT_TEST_PROPERTIES LABELS unit)
if(SANITIZER_TEST_ENV)
    list(APPEND UNIT_TEST_PROPERTIES ENVIRONMENT "${SANITIZER_TEST_ENV}")
endif()
gtest_discover_tests(vibe-player-tests
    PROPERTIES ${UNIT_TEST_PROPERTIES}
    DISCOVERY_TIMEOUT 60)

# Command-line tests, one script per program. Each test_* function in a script
# is a test of its own, so ctest -j can run them at the same time.
find_program(BASH_EXECUTABLE bash REQUIRED)
foreach(prog vibe-playlist vibe-player tui-player)
    set(script ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_${prog}.sh)
    # Configure again when a script changes, to find its new tests
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${script})
    file(STRINGS ${script} functions REGEX "^test_[A-Za-z0-9_]+\\(\\)")
    if(NOT functions)
        message(FATAL_ERROR "Found no tests in ${script}")
    endif()
    foreach(function IN LISTS functions)
        string(REGEX REPLACE "\\(.*" "" function "${function}")
        string(REGEX REPLACE "^test_" "cli.${prog}." name "${function}")
        add_test(NAME ${name} COMMAND ${BASH_EXECUTABLE} ${script} ${function})
        set_tests_properties(${name} PROPERTIES
            LABELS cli
            TIMEOUT 120
            ENVIRONMENT "VIBE_PLAYLIST=$<TARGET_FILE:vibe-playlist>;VIBE_PLAYER=$<TARGET_FILE:vibe-player>;TUI_PLAYER=$<TARGET_FILE:tui-player>;MAKE_TEST_MEDIA=$<TARGET_FILE:make-test-media>")
        if(SANITIZER_TEST_ENV)
            set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT "${SANITIZER_TEST_ENV}")
        endif()
    endforeach()
endforeach()
