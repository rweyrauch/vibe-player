# Everything but main(), as a library so the unit tests can link it
add_library(vibe-playlist-core STATIC
    src/ai_prompt_builder.cpp
    src/ai_backend_claude.cpp
    src/ai_backend_llamacpp.cpp
    src/ai_backend_chatgpt.cpp
    src/ai_backend_keyword.cpp
    src/library_search.cpp
    src/library_tools.cpp
    src/similar_tracks.cpp
    src/playlist_length.cpp
    src/tag_filter.cpp
    src/variety.cpp
    src/reporter.cpp
    src/playlist_maker.cpp
    src/api_usage.cpp
    src/chat_history.cpp
    src/chat_rules.cpp
    src/chat_session.cpp
    src/line_editor.cpp
)

target_include_directories(vibe-playlist-core PUBLIC src)

target_link_libraries(vibe-playlist-core PUBLIC
    vibe-player-common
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

# Playlist generator executable
add_executable(vibe-playlist
    src/main.cpp
    src/chat_screen.cpp
    src/run_player.cpp
)

target_link_libraries(vibe-playlist
    vibe-playlist-core
    vibe-player-terminal
    cxxopts::cxxopts
)

# Installation
install(TARGETS vibe-playlist DESTINATION bin COMPONENT vibe-player)
