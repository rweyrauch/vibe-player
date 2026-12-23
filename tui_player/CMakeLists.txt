# Player executable
add_executable(tui-player
    src/main.cpp
    src/lyrics.cpp
)

target_link_libraries(tui-player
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
