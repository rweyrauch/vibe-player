# Playlist generator executable
add_executable(vibe-playlist
    src/main.cpp
    src/ai_prompt_builder.cpp
    src/ai_backend_claude.cpp
    src/ai_backend_llamacpp.cpp
    src/ai_backend_chatgpt.cpp
    src/ai_backend_keyword.cpp
    src/library_search.cpp
    src/library_tools.cpp
)

target_link_libraries(vibe-playlist
    vibe-player-common
    cxxopts::cxxopts
    nlohmann_json::nlohmann_json
    httplib::httplib
    spdlog::spdlog
    tag
    llama
    Threads::Threads
    m
    dl
    ssl
    crypto
)

# Installation
install(TARGETS vibe-playlist DESTINATION bin COMPONENT vibe-player)