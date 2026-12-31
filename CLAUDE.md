# CLAUDE.md

Guidance for Claude Code when working in this repository. [README.md](README.md) has the full documentation, including the architecture and every option.

## What this is

Three C++20 command-line programs for Linux:

- `vibe-playlist` (`list/`) makes playlists from a music library, with AI or without
- `vibe-player` (`player/`) is a plain terminal player
- `tui-player` (`tui_player/`) is a full-screen player, drawn with notcurses

Code that more than one program uses is in `common/`. Windows is only supported through WSL2.

## Commands

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release   # the first time downloads the libraries
cmake --build build

cd build
ctest -j 4 --output-on-failure            # all tests
ctest -L unit                             # only the unit tests
ctest -R 'cli.tui-player' -j 4            # the command-line tests of one program
./tests/vibe-player-tests --gtest_filter='Playlist*'

# One command-line test, from the top folder
BUILD_DIR=build bash tests/scripts/test_tui-player.sh test_themes

# From the top folder: clang-tidy on what the branch changes, or on everything
cmake --build build --target tidy-changed
cmake --build build --target tidy
```

Sanitizer build: add `-DCMAKE_BUILD_TYPE=RelWithDebInfo -DVIBE_PLAYER_SANITIZE=ON` in a separate folder, such as `build-san`. GitHub Actions runs the tests in both builds, and clang-tidy, so check all three before a pull request. Any clang-tidy finding is an error, and CI uses version 18.

## Where things are

- Each program's `main.cpp` has its option parsing and main loop. `tui_player/src/main.cpp` also has all the drawing and key handling.
- Logic that can be tested without a terminal goes in a library: `vibe-player-common`, `vibe-playlist-core` or `tui-player-core`. The unit tests link these. Prefer a small new file there over more code in a `main.cpp`.
- `common/`: `AudioPlayer` (the audio device) plays from a `TrackStream` (gapless decoding). `playback.h` has the track changes that both players share, including skipping files that can't be loaded.
- `common/src/volume_leveler.cpp` works out the gain of each track for `--even-volume`, with a thread that looks up loudness (`loudness.cpp`). `playback.cpp` passes it to `TrackStream`, which applies it, so that it changes exactly where a track does.
- `list/src/playlist_maker.h` makes playlists, with a backend or without. `main.cpp` only reads the options and writes the result.
- `list/src/chat_session.h` is the conversation of `vibe-playlist --tui`, without a screen. It runs `MakePlaylist` in a thread and passes its messages on in `update()`. `chat_screen.cpp` draws it and handles the keys. `chat_rules` has the options that commands change, and `chat_history` the file with what was typed. For a new command, also update `kHelp`, `README.md` and the man page.
- `vibe-player-terminal` (`common/src/terminal_ui.cpp`) has the notcurses code that both full-screen programs use. It links the core of notcurses, which is built without FFmpeg and can't read image files.
- `common/src/run_program.cpp` has one program open another on the same terminal: `/play` in the chat opens tui-player, and `c` in tui-player opens the chat (`playlist_chat.cpp`). Meanwhile tui-player keeps going on to the next track. The chat writes the name of the playlist to play to the file given with `--for-player`.
- `tui_player/src/lyrics.cpp` reads lyrics, with times for lines and maybe words. `lyrics_rows.cpp` works out which rows to show and how much of the line has been sung. While they are on the screen, the main loop wakes up when the next word is due.
- `tui_player/src/album_art.cpp` finds album art, and `image.cpp` decodes it with the system's libraries and scales it to the exact size it is drawn at, as notcurses' own scaling is rough.
- `list/`: each AI backend implements `AIBackend`. Claude and ChatGPT search the library through the tools in `library_tools`. `llamacpp` puts tracks in the prompt, and `keyword` uses no model.
- `list/src/api_usage.cpp` has the price table. When you change model IDs or prices, update `kPricesFrom` too.

## Conventions

- Every source file starts with the header comment the others have: project, path, what it is for, copyright and `SPDX-License-Identifier: MIT`.
- There is no clang-format file: match the code around you (4 spaces, mostly braces on their own line).
- Comments say why, in plain words. Don't narrate the change you are making.
- Tags, file names, lyrics and playlist contents are untrusted. Pass them through `SafeText` before printing them, and measure text with `DisplayWidth` or `FitToColumns`, not `size()`.
- File paths may not be valid UTF-8. Keep them byte for byte, and only sanitize copies for display.
- `vibe-playlist` writes the playlist to stdout, for piping into a player. Everything else goes to stderr or the log.
- In the full-screen programs, take colors from the theme by what they are for. Don't write color values in the drawing code.
- In `list/`, tell the user something through `Reporter`, not `std::cerr`, except in `main.cpp`. Backends must end soon when their stop token asks for it.
- API keys come only from the environment. Never log them or put them in a file.
- Lyrics come only from `.lrc` files and tags. Don't add downloading.

## Changing options or keys

Keep all of these in step:

- the `--help` text, and for keys the help screen. In tui-player that is `HELP_ENTRIES`, which has room for 13 entries with actions of at most 15 characters
- `README.md` and the man page in `man/`
- the `test_help_lists_every_option` test
- for options worth keeping, the settings file (`common/src/settings.cpp`)
- `CHANGELOG.md`, and `packaging/debian-changelog` for the version in progress

## Tests

- New `test_*` functions in `tests/scripts/test_<program>.sh` are found by themselves. New unit test files must be added to `tests/CMakeLists.txt`.
- The tests need no network, API key or sound card, and must stay that way. Real Claude and ChatGPT requests cost money: ask first.
- Each command-line test runs in its own folder with its own `HOME`, at the same time as others. Don't rely on order or on exact timing.
- `run_on_terminal.py` runs a full-screen program on a simulated terminal. In the chat, put `<pause>` before `\r`, or it is taken for a line break in pasted text. notcurses sends only the characters that change, so text on the screen may not appear whole in the output. Set `RESIZE_ROWS` to look at a full redraw instead.

## Pitfalls

- notcurses installs its own signal handlers. tui-player and the chat put their own back after starting it, so that they can save the session or ask first on Ctrl-C.
- Nothing may write to stderr while the chat is on the screen. `common/` still does, so load the library before, and catch what saving writes (`ErrorOutput`).
- An image drawn with pixels hides anything on top of it. That is why album art is drawn with characters while something covers it.
- The audio callback never waits: if `TrackStream`'s lock is taken, it plays silence for that buffer. So hold the lock only briefly, and don't take it on every poll.
- To run tui-player or the chat from a sanitizer build, set `ASAN_OPTIONS=use_sigaltstack=0`.
- llama.cpp is pinned to a tag because its master often breaks.

## Versions and releases

The version is in `project()` in the top `CMakeLists.txt`. CMake stops if the top entry of `packaging/debian-changelog` is for another version. `cpack -G DEB` in the build folder makes the package that goes on the GitHub release.

Work happens on branches, with a pull request into `main`.
