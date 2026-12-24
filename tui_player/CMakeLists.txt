# Lyrics, song info, spectrum, themes, and the log and playlist views, as a library so the unit tests can link it
add_library(tui-player-core STATIC
    src/lyrics.cpp
    src/log_tail.cpp
    src/playlist_search.cpp
    src/playlist_view.cpp
    src/spectrum.cpp
    src/theme.cpp
    src/track_info.cpp
)

target_include_directories(tui-player-core PUBLIC src)

target_link_libraries(tui-player-core PUBLIC
    vibe-player-common
    spdlog::spdlog
    tag
    unistring # to search without regard to case and accents; notcurses needs it too
)

# Player executable
add_executable(tui-player
    src/main.cpp
)

target_link_libraries(tui-player
    tui-player-core
    vibe-player-common
    cxxopts::cxxopts
    nlohmann_json::nlohmann_json
    spdlog::spdlog
    notcurses-static
    tag
    Threads::Threads
    m
)

# Installation
install(TARGETS tui-player DESTINATION bin COMPONENT vibe-player)
