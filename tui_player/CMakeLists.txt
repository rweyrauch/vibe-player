# Lyrics, album art, song info, spectrum, search and the log view, as a library so the unit tests can link it
add_library(tui-player-core STATIC
    src/album_art.cpp
    src/image.cpp
    src/lyrics.cpp
    src/lyrics_rows.cpp
    src/log_tail.cpp
    src/playlist_chat.cpp
    src/playlist_search.cpp
    src/spectrum.cpp
    src/track_info.cpp
)

target_include_directories(tui-player-core PUBLIC src)

target_link_libraries(tui-player-core PUBLIC
    vibe-player-common
    spdlog::spdlog
    tag
    PRIVATE PkgConfig::IMAGE_LIBRARIES
)

# Player executable
add_executable(tui-player
    src/main.cpp
)

target_link_libraries(tui-player
    tui-player-core
    vibe-player-terminal
    vibe-player-common
    cxxopts::cxxopts
    nlohmann_json::nlohmann_json
    spdlog::spdlog
    tag
    Threads::Threads
    m
)

# Installation
install(TARGETS tui-player DESTINATION bin COMPONENT vibe-player)
