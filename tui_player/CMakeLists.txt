# Lyrics loading and parsing, as a library so the unit tests can link it
add_library(tui-player-lyrics STATIC
    src/lyrics.cpp
)

target_include_directories(tui-player-lyrics PUBLIC src)

target_link_libraries(tui-player-lyrics PUBLIC
    vibe-player-common
    spdlog::spdlog
    tag
)

# Player executable
add_executable(tui-player
    src/main.cpp
)

target_link_libraries(tui-player
    tui-player-lyrics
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
