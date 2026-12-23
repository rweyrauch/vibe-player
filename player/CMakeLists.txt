# Player executable
add_executable(vibe-player
    src/main.cpp
    src/terminal.cpp
)

target_link_libraries(vibe-player
    vibe-player-common
    cxxopts::cxxopts
    nlohmann_json::nlohmann_json
    spdlog::spdlog
    tag
    Threads::Threads
    m
)

# Installation
install(TARGETS vibe-player DESTINATION bin COMPONENT vibe-player)
