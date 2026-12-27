# Common library (shared code)
add_library(vibe-player-common STATIC
    src/fold_text.cpp
    src/loudness.cpp
    src/player.cpp
    src/track_stream.cpp
    src/metadata.cpp
    src/metadata_cache.cpp
    src/playlist.cpp
    src/playback.cpp
    src/playlist_view.cpp
    src/run_program.cpp
    src/sample_tap.cpp
    src/session.cpp
    src/settings.cpp
    src/text_util.cpp
    src/theme.cpp
    src/volume_leveler.cpp
)

target_include_directories(vibe-player-common PUBLIC include)

# The programs print this for --version.
target_compile_definitions(vibe-player-common PUBLIC VIBE_PLAYER_VERSION="${PROJECT_VERSION}")

target_link_libraries(vibe-player-common
    nlohmann_json::nlohmann_json
    spdlog::spdlog
    tag
    unistring # to search without regard to case and accents; notcurses needs it too
)

# Shared by the full-screen programs. The core of notcurses is enough: the rest only
# reads images from files. Linking it statically keeps the programs from depending on
# the libnotcurses-core.so in the build folder, or on the system's, which may be
# another version.
add_library(vibe-player-terminal STATIC
    src/terminal_ui.cpp
)

target_include_directories(vibe-player-terminal PUBLIC include)

target_link_libraries(vibe-player-terminal PUBLIC
    notcurses-core-static
)
