# Vibe Player

[![Tests](https://github.com/rweyrauch/vibe-player/actions/workflows/tests.yml/badge.svg)](https://github.com/rweyrauch/vibe-player/actions/workflows/tests.yml)

**Note: This app was vibe-coded with Claude, including this document.**

Command-line tools for building and playing music playlists on Linux, including playlists generated from a text prompt by an AI model.

- **vibe-playlist**: builds a playlist from a directory, a single file, or a text prompt
- **vibe-player**: plays a playlist in the terminal with keyboard controls
- **tui-player**: same as vibe-player, with a full-screen terminal UI and album art

```bash
./vibe-playlist --library ~/Music --prompt "upbeat workout music" | ./tui-player --stdin
```

The [chat](#chat) of vibe-playlist, to make a playlist and keep changing it:

![The chat of vibe-playlist: two requests to Claude and what they cost on the left, the playlist on the right](docs/images/vibe-playlist-chat.png)

tui-player with album art, lyrics and the spectrum:

![tui-player playing a song, with the album cover, its lyrics with the current line highlighted, and the spectrum](docs/images/tui-player.png)

## Design

- Each tool does one job. They connect through pipes and playlist files.
- Playlists are generated once and can be played any number of times.
- Data goes to stdout; messages go to stderr.
- Most dependencies are fetched by CMake. The others are common system libraries.

## Features

### vibe-playlist

- Builds playlists from a directory, a single file, or a text prompt
- Finds more songs like one you give it
- Changes a playlist you already have, as you ask
- Has a full-screen [chat](#chat), to make a playlist and keep changing it until it is right
- Picks tracks by genre, artist and year, without AI
- AI backends: Claude, ChatGPT, llama.cpp (local), or plain keyword matching
- The Claude and ChatGPT backends search the whole library using tool calls; llama.cpp is shown 50 tracks, chosen to match words in the prompt
- Extracts and caches track metadata
- Shows the tokens used and an estimated cost after each Claude or ChatGPT playlist
- Makes the playlist as long as you ask, in tracks or playing time, with every backend
- Limits the tracks per artist and keeps them apart, if you want
- Optional shuffle
- Writes to stdout, or to an M3U or text file

### vibe-player

- Plays playlists from a file or stdin, or a single audio file
- Keyboard controls: play, pause, seek, volume, next track
- Repeat mode
- Resumes where you left off, also in the other player
- Gapless playback: tracks with the same sample rate and number of channels follow each other without a pause, for live and continuous albums
- Can play all tracks equally loud (see [Even volume](#even-volume))
- One-line status display with track metadata
- Formats: WAV, MP3, FLAC, OGG

### tui-player

- Plays the same playlists as vibe-player, with the same keys and more
- Full-screen UI built on notcurses
- Shows the album art embedded in MP3, FLAC, Ogg Vorbis and M4A files, or else an image in the track's folder named `cover`, `folder`, `front`, `album` or `albumart` (JPEG, PNG or WebP)
- Shows lyrics in time with the song, from `.lrc` files or the file's tags (see [Lyrics](#lyrics))
- Shows a live spectrum of the music (see [Spectrum](#spectrum))
- Shows title, artist, album, playback state, a progress bar, volume and track number
- Resumes where you left off, also in the other player
- Shuffles with `z`, and repeats the playlist or one track with `r`
- Pops up more about the song with `i`, including its full file name
- Opens the playlist in the chat of vibe-playlist with `c`, while the music plays on (see [Changing the playlist](#changing-the-playlist))
- Follows its own log on screen with `t`
- Adapts to terminal resizing; needs at least 30 × 15 characters

## Requirements

- Linux (other Unix-like systems may work, but aren't tested)
- CMake 3.21 or later, and pkg-config
- A C++20 compiler (g++ or clang++)
- Development files for:
  - libjpeg-turbo (its TurboJPEG interface), libpng 1.6 and libwebp, which tui-player uses to decode album art
  - libunistring, ncurses and zlib, which notcurses needs (vibe-playlist also uses libunistring)
  - OpenSSL, for the Claude and ChatGPT backends

CMake fetches the other dependencies: miniaudio, cxxopts, TagLib, nlohmann/json, cpp-httplib, spdlog, notcurses, and llama.cpp.

Installing the development files:

```bash
# Ubuntu/Debian
sudo apt-get install pkg-config libturbojpeg0-dev libpng-dev libwebp-dev \
    libunistring-dev libncurses-dev zlib1g-dev libssl-dev

# Fedora/RHEL
sudo dnf install pkgconf-pkg-config turbojpeg-devel libpng-devel libwebp-devel \
    libunistring-devel ncurses-devel zlib-devel openssl-devel

# Arch Linux
sudo pacman -S pkgconf libjpeg-turbo libpng libwebp libunistring ncurses zlib openssl
```

## Building

```bash
mkdir build
cd build
cmake ..
make
```

This builds `vibe-playlist`, `vibe-player` and `tui-player`.

To build a Debian package, run `cpack -G DEB` in the build folder. The package installs the three programs and their man pages (`man vibe-playlist`, `man vibe-player`, `man tui-player`). To read a man page without installing it, run `man -l man/tui-player.1`.

Changes in each version are listed in [CHANGELOG.md](CHANGELOG.md).

## Testing

The build includes the tests. To build without them, configure with `-DVIBE_PLAYER_BUILD_TESTS=OFF`. Run them from the build folder:

```bash
ctest              # everything
ctest -L unit      # unit tests of the shared code (GoogleTest)
ctest -L cli       # command-line tests of the three programs
ctest -j 4         # everything, four tests at a time
```

The unit tests cover playlists, metadata, the metadata cache, text cleanup, lyrics parsing, song info, the spectrum, the log view, the AI reply parser, library search and the keyword backend. The command-line tests are bash scripts in `tests/scripts`. They make their own silent test tracks, run each program in a temporary folder with its own `HOME`, and need no network or API key. To run one script by itself, give it the build folder, and optionally part of a test name:

```bash
BUILD_DIR=build bash tests/scripts/test_vibe-playlist.sh
BUILD_DIR=build bash tests/scripts/test_vibe-player.sh keys
```

The keyboard tests use `script` from util-linux for vibe-player and Python 3 for tui-player. Without them, they are skipped.

GitHub Actions runs the tests on every pull request and every push to `main`, in a Release build and in a sanitizer build, and checks the code with clang-tidy ([.github/workflows/tests.yml](.github/workflows/tests.yml)).

To check for memory errors and undefined behavior, build with AddressSanitizer and UBSan in a separate folder and run the tests there:

```bash
cmake -S . -B build-san -DCMAKE_BUILD_TYPE=RelWithDebInfo -DVIBE_PLAYER_SANITIZE=ON
cmake --build build-san
cd build-san && ctest -j 4
```

To run tui-player from that build, set `ASAN_OPTIONS=use_sigaltstack=0`, since notcurses sets up its own signal stack.

### Static analysis

With clang-tidy installed (`sudo apt install clang-tidy`, version 18 or later), check the project's own code from any configured build folder:

```bash
cmake --build build --target tidy           # every source file
cmake --build build --target tidy-changed   # those your branch affects
```

`tidy-changed` checks the source files that differ from `main` and those that include a changed header. It checks every file if `.clang-tidy` or the main `CMakeLists.txt` changed. Pull requests run it on GitHub, and each push to `main` checks everything.

The checks are listed in [.clang-tidy](.clang-tidy), with the reasons some are left out. Any finding is an error. If one is a false alarm, add `// NOLINT(check-name): reason` to the line. If you install clang-tidy after configuring, run `cmake` again to get the `tidy` target.

## Quick start

AI playlist with Claude (get an API key at [console.anthropic.com](https://console.anthropic.com)):

```bash
export ANTHROPIC_API_KEY="sk-ant-your-key-here"
./vibe-playlist --library ~/Music --prompt "upbeat workout songs" | ./tui-player --stdin
```

Playlist from a directory:

```bash
./vibe-playlist --directory ~/Music/Jazz > jazz.txt
./vibe-player jazz.txt

# or pipe it directly
./vibe-playlist --directory ~/Music | ./tui-player --stdin
```

## Usage

### Generating playlists

```bash
# From a directory, to stdout
./vibe-playlist --directory ~/Music/Jazz

# Save to a file, shuffled
./vibe-playlist --directory ~/Music --shuffle --save shuffled.m3u

# From a single file
./vibe-playlist --file song.mp3

# From a prompt (Claude is the default backend)
./vibe-playlist --library ~/Music --prompt "chill music for studying"
./vibe-playlist --library ~/Music --prompt "jazz" --claude-model balanced

# More like this song
./vibe-playlist --library ~/Music --like song.mp3
./vibe-playlist --library ~/Music --like song.mp3 --prompt "but slower"

# Change a playlist you already have
./vibe-playlist --library ~/Music --refine old.m3u --prompt "but slower" --save new.m3u

# In a full-screen chat
./vibe-playlist --library ~/Music --tui

# By genre, artist or year, without AI
./vibe-playlist --library ~/Music --genre rock --year 1980-1989 --shuffle

# With a set length
./vibe-playlist --library ~/Music --prompt "jazz" --tracks 20
./vibe-playlist --library ~/Music --prompt "road trip" --duration 1h30m

# With another AI backend
./vibe-playlist --library ~/Music --prompt "jazz" --ai-backend chatgpt --chatgpt-model balanced
```

Options:

| Option | Description |
| ------ | ----------- |
| `--directory <path>` | Build a playlist from a directory |
| `--file <path>` | Build a playlist from one file |
| `<audio_file>` | Same as `--file` (positional) |
| `--library <path>` | Music library to search (needed for `--prompt`, `--like`, `--tui` and the [filters](#filters), unless it is in the [settings file](#settings-file)) |
| `--prompt <text>` | Describe the playlist you want |
| `--like <file>` | Find more songs like this one. Add `--prompt` to say what should be different |
| `--refine <playlist>` | Change this playlist as `--prompt` says (see [Refining](#refining-a-playlist)) |
| `--tui` | Make and change a playlist in a full-screen [chat](#chat) |
| `--for-player <file>` | Used by tui-player when it opens the chat: the name of the playlist to play is written to this file |
| `--theme <theme>` | Colors of the chat: `terminal` (the default) or a [built-in theme](#themes) |
| `--ai-backend <type>` | `claude`, `chatgpt`, `llamacpp` or `keyword` (default: `claude`) |
| `--claude-model <model>` | `fast`, `balanced`, `best` or a full model ID (default: `fast`) |
| `--chatgpt-model <model>` | `fast`, `balanced`, `best` or a full model ID (default: `fast`) |
| `--ai-model <path>` | GGUF model file (required for `llamacpp`) |
| `--ai-threads <n>` | CPU threads for llama.cpp (default: 4) |
| `--ai-context-size <n>` | Context size for llama.cpp (default: 4096) |
| `--genre <name>` | Only tracks of this genre (see [Filters](#filters)) |
| `--artist <name>` | Only tracks by this artist |
| `--year <years>` | Only tracks from a year (`1985`), a range (`1980-1989`, `2010-`, `-1969`) or a decade (`1980s`) |
| `--tracks <n>` | Number of tracks in the playlist (see [Length](#playlist-length)) |
| `--duration <time>` | About how long it should play: minutes, or a time such as `2h` or `1h30m` |
| `--max-per-artist <n>` | Most tracks by the same artist (see [Variety](#variety)) |
| `--spread-artists` | Avoid two tracks in a row by the same artist |
| `--shuffle` | Shuffle the playlist |
| `--save <file>` | Save to a file instead of stdout: M3U if the name ends in `.m3u` or `.m3u8`, otherwise one path per line |
| `--relative` | With `--save` or `--tui`: write [paths relative to the saved file](#relative-paths) |
| `--force-scan` | Rescan metadata, ignoring the cache |
| `--verbose` | Log everything, not only warnings and errors |
| `--version` | Print the version |

#### Refining a playlist

`--refine` starts from a playlist file instead of from nothing. The AI gets its tracks and your `--prompt`, keeps what still fits, and replaces the rest from your library:

```bash
./vibe-playlist --library ~/Music --refine party.m3u --prompt "less disco, and end quietly" --save party2.m3u
./vibe-playlist --library ~/Music --refine party2.m3u --prompt "make it longer" --duration 2h --save party3.m3u
```

vibe-playlist then says how many tracks were kept, removed and added. The playlist you give isn't changed, unless you save to the same file with `--save`. Don't redirect the output to that file with `>`: the shell empties it before vibe-playlist can read it.

- It works with `claude`, `chatgpt` and `llamacpp`. The `keyword` backend can't tell what a change means.
- The playlist can have up to 500 tracks. Tracks in it don't have to be in the library. Files that can't be read are left out, with a warning.
- The length and variety options work as usual. The filters also apply to the tracks already in the playlist. Without `--tracks` or `--duration`, the AI is asked to keep it about as long as it was.

#### Chat

`--tui` opens a full-screen chat with the AI, with the playlist beside it:

```bash
./vibe-playlist --library ~/Music --tui
./vibe-playlist --library ~/Music --tui --prompt "songs for a long drive" --max-per-artist 2
./vibe-playlist --library ~/Music --tui --refine party.m3u
```

Say what you want to hear, and then what to change: "slower", "no more than one song by Queen", "end with something quiet". Each message is a request to the AI that keeps what still fits. It also gets your earlier messages about this playlist, so "even slower" works. The line at the bottom always shows about what the chat has cost so far.

| Type | To |
| ---- | -- |
| `/new <text>` | Make a new playlist, instead of changing this one |
| `/tracks 20`, `/duration 1h30m` | Set the length |
| `/genre rock; jazz`, `/artist <name>`, `/year 1980s` | Only choose from these tracks. `;` separates several values |
| `/max-per-artist 2`, `/spread-artists` | Keep one artist from taking over |
| `/options` | Show what is set. `off` removes an option, as in `/tracks off` |
| `/backend chatgpt best` | Switch to another backend, and to another model if you like |
| `/undo`, `/redo` | Take back the last change, or make it again |
| `/play` | Listen to the playlist in tui-player. When you quit it, you are back in the chat |
| `/save <file>` | Save the playlist: as M3U, or as plain text if the name ends in `.txt`. It asks before replacing a file that it didn't make. Without a name, it uses the last one, or the one given with `--save` |
| `/help` | Show the commands |
| `/quit` | Leave. It asks first if the playlist isn't saved |

| Key | Action |
| --- | ------ |
| `Enter` | Send the message |
| `Esc` | Cancel a request that is running, or else empty the line |
| `Tab` | Go to the playlist and back. The arrows, `j` / `k`, `PgUp` / `PgDn`, `Home` and `End` move through it |
| `PgUp` / `PgDn` | Scroll the chat |
| `Up` / `Down` | Bring back what you typed before, also in earlier chats |
| `Ctrl-C` | Cancel a request, or leave |

In the playlist, after `Tab`:

| Key | Action |
| --- | ------ |
| `d` | Remove the track. The AI doesn't choose it again in this playlist |
| `J` / `K` | Move the track down / up |
| `p` | Pin the track, or unpin it. Pinned tracks stay, whatever the AI, the filters and the limits say |
| `u` / `Ctrl-R` | Undo / redo |

The mouse wheel scrolls too. In a terminal narrower than 80 columns, `Tab` switches between the chat and the playlist.

- Undo goes back over the AI's changes as well as your own, so you can return to an earlier playlist without paying for another request. `/new` starts without the pinned and removed tracks.
- The backend, filter, length and variety options apply to the whole chat. Changing them with a command is free, and counts from your next message on.
- The last 100 messages and commands are kept in `~/.local/state/vibe-playlist/history`, which only you can read. Delete the file to forget them.
- A line break in pasted text becomes a space, so that pasting never sends a message by itself.
- A canceled request may still cost something, which isn't in the total.
- With the `keyword` backend, which costs nothing, each message is a new search.

#### Filters

`--genre`, `--artist` and `--year` pick tracks by their tags. With only `--library`, the playlist has every track that matches, free, offline and without AI:

```bash
./vibe-playlist --library ~/Music --genre jazz --year 1950s
./vibe-playlist --library ~/Music --artist "Lou Reed" --artist "David Bowie"
./vibe-playlist --library ~/Music --genre rock --shuffle --tracks 30
```

Give an option more than once to accept any of several values. Different options all have to match. A name matches whole words anywhere in the tag, so `rock` finds Indie Rock and `beatles` finds The Beatles, but `rap` doesn't find Trap. Case, accents and punctuation don't matter. Tracks without the tag never match.

With `--prompt` or `--like`, the filters narrow the library first, so the AI only chooses from tracks that match. They also work with `--directory`.

#### Playlist length

`--tracks` and `--duration` don't rely on the AI to count. They ask it for a few tracks more than needed, and vibe-playlist then leaves out what doesn't fit. If there are too few, it adds tracks from your library like the ones already chosen, going by genre, artist and year, and says how many. If nothing similar is left, the playlist stays shorter, with a warning.

With `--duration`, the playlist ends as close to that time as the tracks allow, usually within a few minutes. Tracks whose playing time isn't known are left out. The song given with `--like` always stays and counts toward the length.

With `--directory`, or with filters and no AI, the playlist is cut but not filled up. Add `--shuffle` for a random pick.

#### Variety

`--max-per-artist` and `--spread-artists` keep one artist from taking over. vibe-playlist enforces both itself, also when an AI chose the tracks, and with filters or `--directory`:

```bash
./vibe-playlist --library ~/Music --prompt "90s rock" --max-per-artist 2 --spread-artists
./vibe-playlist --library ~/Music --genre jazz --shuffle --max-per-artist 3 --tracks 30
```

- `--max-per-artist` keeps the first tracks by each artist and leaves out the rest. Tracks added to reach a length keep to the limit too.
- `--spread-artists` moves tracks only where two by the same artist would play in a row. If one artist has too many tracks for that, it does the best it can and says so.

"The Beatles" and "Beatles" count as the same artist, and "Santana feat. Rob Thomas" counts as Santana. Tracks without an artist, or by "Various Artists", aren't limited. The song given with `--like` stays first and counts toward the limit.

### Playing playlists

```bash
./vibe-player playlist.m3u                  # from a file
./vibe-playlist --directory ~/Music | ./vibe-player --stdin
./vibe-player --file song.mp3               # a single file
./vibe-player playlist.m3u --repeat
./vibe-player playlist.m3u --no-interactive
./tui-player playlist.m3u --lyrics --blitter half
```

| Option | Description | Player |
| ------ | ----------- | ------ |
| `<playlist_file>` | Playlist file (positional) | Both |
| `--stdin` | Read the playlist from stdin | Both |
| `--file <path>` | Play a single audio file | Both |
| `--repeat` | Restart the playlist when it ends | Both |
| `--volume <percent>` | Volume to start with, 0 to 100 (default: 25) | Both |
| `--even-volume` | Play all tracks [equally loud](#even-volume) | Both |
| `--resume` | Continue where either player last quit (see [Resuming](#resuming)) | Both |
| `--verbose` | Log everything, not only warnings and errors | Both |
| `--version` | Print the version | Both |
| `--no-interactive` | Play without keyboard controls | vibe-player |
| `--lyrics` | Show the lyrics at startup | tui-player |
| `--lyrics-layout beside\|over` | Put the lyrics beside the album art (the default, when there is room) or over it | tui-player |
| `--spectrum` | Show the [spectrum](#spectrum) at startup | tui-player |
| `--blitter <type>` | How to draw the album art: `default`, `ascii`, `half`, `quad`, `sextant`, `braille` or `pixel` (needs a terminal with Sixel or Kitty graphics). The default is `pixel` in terminals with Kitty graphics, such as kitty, and `half` in others | tui-player |
| `--theme <theme>` | Colors: `terminal` (the default) uses the terminal's own, or a [built-in theme](#themes) | tui-player |

### Settings file

Put the options you usually want in `~/.config/vibe-player/settings.conf`. Both players read it, and options on the command line override it:

```ini
# Both players
volume = 40            # 0 to 100
even-volume = on       # on or off
repeat = all           # off, all or one (one: tui-player only)

# tui-player
theme = nord           # see Themes below
lyrics = on            # on or off
lyrics-layout = over   # beside or over
spectrum = on          # on or off
blitter = half         # see --blitter above

# vibe-playlist
library = ~/Music      # so that you can leave out --library
ai-backend = claude    # claude, chatgpt, llamacpp or keyword
```

The chat of vibe-playlist uses the `theme` too. A `#` starts a comment, so it can't be in the path of the library.

Leave out what you don't want to change. To turn a setting off for one run, use `--repeat=false`, `--even-volume=false`, `--lyrics=false` or `--spectrum=false`. When you resume a playlist, it goes on with the repeat mode it had. If the file has a mistake, the players say where and don't start.

### Even volume

Songs from different albums are often not equally loud. With `--even-volume`, or `even-volume = on` in the settings file, both players turn each track up or down so that you don't have to:

- Tracks of one album that follow each other are all changed by the same amount, so its quiet songs stay quiet.
- Loudness comes from a file's ReplayGain tags. Most files have none: those are measured in the background, which takes less than a second for most songs, and only once. The results are kept in `~/.cache/vibe-player/loudness`. Your music files are not changed.
- The first time you play a track that has not been measured yet, its volume can shift a little in the first seconds. The tracks after it are measured ahead of time.
- Everything is brought to -18 LUFS, the level ReplayGain uses. Most music is louder than that, so it gets quieter: turn the volume up to make up for it. Quiet tracks are turned up by 12 dB at most, and never so far that they distort.

### Themes

By default, tui-player uses the colors of your terminal's own theme and leaves its background alone. Colors that would be hard to read on that background are adjusted. If the terminal doesn't report its colors, tui-player assumes a dark background.

`--theme` picks a built-in theme instead: `dark`, `light`, `nord`, `gruvbox` or `solarized-light`. These paint their own background, so they look the same in any terminal with true color:

```bash
./tui-player playlist.m3u --theme nord
```

### Resuming

Both players remember the playlist, track and position when you quit, and also whether shuffle and repeat were on. Either player can go on from there:

```bash
./tui-player                       # asks whether to continue
./tui-player --resume              # continues without asking
./tui-player --resume trip.m3u     # continues if trip.m3u was playing last, otherwise starts it
```

Only the last playlist is remembered, in `~/.local/state/vibe-player/session`. It is forgotten once the playlist has played to its end. Files played with `--file` aren't remembered, and leave the last playlist's place alone.

tui-player looks best in a terminal of at least 80 × 24 with 256-color or true-color and good Unicode support.

## Keyboard controls

Single keys, no Enter needed. Letter keys work in upper or lower case.

| Key | Action | Player |
| --- | ------ | ------ |
| `Space` | Play / pause | Both |
| `u` | Pause | Both |
| `s` | Stop | Both |
| `n` | Next track | Both |
| `p` | Previous track | Both |
| `f` or `→` | Forward 10 seconds | Both |
| `b` or `←` | Back 10 seconds | Both |
| `+` / `-` | Volume up / down (5%) | Both |
| `↑` / `↓`, `=` / `_` | Volume up / down (5%) | tui-player |
| `z` | Shuffle on / off: plays the other tracks once in random order, then goes back to the playlist's own order when turned off | tui-player |
| `r` | Repeat: off, the whole playlist, or one track | tui-player |
| `l` | Show / hide the playlist | tui-player |
| `j` / `k` | Move the playlist selection down / up | tui-player |
| `PgDn` / `PgUp` | Move the playlist selection down / up by a page | tui-player |
| `Home` / `End` | Select the first / last playlist track | tui-player |
| `Enter` | Play the selected playlist track | tui-player |
| `/` | Search the playlist (see [below](#searching-the-playlist)) | tui-player |
| `y` | Show / hide the lyrics | tui-player |
| `v` | Lyrics beside / over the album art | tui-player |
| `e` | Show / hide the spectrum | tui-player |
| `i` | Song info: file name and folder, album track, year, genre, composer, audio format and size | tui-player |
| `c` | Change the playlist in a [chat](#changing-the-playlist) | tui-player |
| `t` | Show / hide the end of the log, updated live | tui-player |
| `Esc` | Close the log, the help or song info, then the playlist or lyrics | tui-player |
| `h` | Help: shown on screen in tui-player, printed to the terminal in vibe-player | Both |
| `q` | Quit | Both |

### Searching the playlist

Press `/` in tui-player and type a few letters of a song's artist, title, album or file name. The selection jumps to the first match from the current one on. Several words can be from different places, such as `order faith` for New Order's True Faith. Case, accents and apostrophes don't matter.

`↑` and `↓` go to the other matches, `Enter` plays the selected one, and `Esc` cancels the search. While you type, letters are not commands.

### Mouse

tui-player also takes the mouse: the wheel scrolls the playlist, a click on a track plays it, and a click on the progress bar goes to that place in the song. To select text on the screen with the mouse, hold `Shift` in most terminals.

### On the screen

vibe-player's status line looks like this:

```text
[Playing] Artist - Album - Song Title|01:23/03:45|Vol: 70%|Track  3/12
```

In a narrow terminal it leaves out the album first, then the artist, the track number and the volume.

In tui-player, the playback state is color-coded: green for playing, amber for paused, coral for stopped.

## Changing the playlist

Press `c` in tui-player to open the playlist in the [chat](#chat) of vibe-playlist. The music plays on, and goes on to the next track, while you say what to change. The player's own keys don't work until you are back.

The chat needs to know where your music is. Put that in the [settings file](#settings-file), and which AI to use if it isn't Claude:

```ini
library = ~/Music
ai-backend = chatgpt
```

| Type | To |
| ---- | -- |
| `/play` | Go back to the player with this playlist, saved or not |
| `/save <file>` | Save the playlist, and stay in the chat |
| `/quit` | Go back with the playlist you last saved in this chat, or without a change if you saved none |

- If the current song is in the new playlist, it plays on and the rest follows from there. If not, it plays to its end, and then the new playlist starts.
- If the playlist ends while you are in the chat, the music stops, and starts again with your new playlist.
- If the chat can't open, for example because an API key is missing, the player says why.
- vibe-playlist has to be in the same folder as tui-player or on your `PATH`, as it is when both are installed.

## Spectrum

tui-player shows a live spectrum of the music with `e`, or at startup with `--spectrum`: low notes on the left, high ones on the right. It sits between the album art and the song's title, and the art gets smaller to make room. The volume doesn't change the height of the bars.

The spectrum needs a terminal with at least 20 rows. In a smaller one, it appears once you make the window bigger.

## Lyrics

tui-player shows lyrics with `y`, or at startup with `--lyrics`. They go in one of two places, and `v` switches between them:

- **Beside the album art** (the default): the art moves left and the lyrics panel sits on its right. When the terminal is too narrow for both, the lyrics go over the art instead.
- **Over the album art** (`--lyrics-layout over`): a few lines around the current one, on a darkened band across the middle of the cover, with the rest of the art left visible.

Tracks without album art show the lyrics in a panel in the middle of the screen. Long lines wrap.

tui-player looks for lyrics in this order:

1. A `.lrc` file with the same name as the track, in the same folder (`Song.mp3` → `Song.lrc`)
2. A synchronized lyrics (SYLT) frame in an MP3's ID3v2 tag, if its timestamps are in milliseconds
3. The track's lyrics tag: USLT in MP3, `LYRICS` in FLAC and Ogg, `©lyr` in M4A

Lyrics with LRC timestamps (`[01:23.45]`) follow the song: the current line is highlighted in the middle. Lyrics without timestamps scroll down at the pace of the song, and the panel says "not synced". Lyrics are not downloaded.

If the words have their own times, they light up one by one as they are sung. tui-player reads word times from enhanced LRC (`[00:12.00]<00:12.00>When <00:12.40>the <00:12.65>truth`), from LRC with the word times in square brackets, and from SYLT frames that time each word or syllable.

## Playlist formats

vibe-playlist writes playlists as plain text (the default) or M3U. The players read both the same way: one path per line, skipping blank lines and lines that start with `#`. Relative paths are relative to the playlist's folder, or to the current folder for a playlist read from stdin. Track details such as title and artist always come from the audio files' tags.

| | Text | M3U |
| - | ---- | --- |
| Works with other players | Varies | Yes (VLC and others) |
| Use for | Hand-written lists, scripts | Sharing with other players |

### M3U

Extended M3U, with each track's duration and a display name. The players skip the `#` lines.

```text
#EXTM3U
#EXTINF:245,Artist Name - Song Title
/absolute/path/to/song.mp3
#EXTINF:312,Another Artist - Another Song
/absolute/path/to/song2.flac
```

```bash
./vibe-playlist --directory ~/Music --save playlist.m3u
```

A playlist made with `--prompt`, `--like` or the chat also says how it was made, in comments that players ignore:

```text
#EXTM3U
# Prompt: rainy Sunday jazz
# Prompt: but slower
# Reason: Slow brushed drums, sets a calm opening
#EXTINF:245,Artist Name - Song Title
/absolute/path/to/song.mp3
```

- `# Prompt:` lines are what you asked for, the oldest first. `--refine` keeps those of the playlist it changes, and adds the new one. In the chat, the AI also sees them as your earlier messages.
- `# Reason:` says why the AI chose the next track. Claude and ChatGPT give reasons, for playlists of up to about 100 tracks, which makes their replies a little longer. The `keyword` backend names the words that matched, and `llamacpp` gives no reasons. Tracks that `--refine` keeps also keep their reason.

Keep this in mind before you share a playlist. To leave the comments out, save it as text.

### Relative paths

vibe-playlist writes absolute paths, so a playlist works from any folder on your computer. With `--relative`, the paths start from the folder that the playlist is saved in. Keep the playlist with your music, and it still works when you move the folder or copy it to another computer:

```bash
./vibe-playlist --directory ~/Music/Jazz --save ~/Music/jazz.m3u --relative
```

If you move only the playlist, the players no longer find the tracks.

### Text

One path per line, absolute or relative. Lines starting with `#` are comments. vibe-playlist writes this format to stdout, and to files whose names don't end in `.m3u` or `.m3u8`.

```text
# Rock
/home/user/Music/Rock/song1.mp3
/home/user/Music/Rock/song2.mp3
```

```bash
./vibe-playlist --directory ~/Music --save playlist.txt
```

## AI backends

The Claude and ChatGPT backends give the model search tools (by artist, genre, album, title, year range, plus a library overview). The model runs several searches and returns a list of tracks. Your track metadata is sent to the provider.

| | Claude | ChatGPT | llama.cpp | keyword |
| - | ------ | ------- | --------- | ------- |
| Setup | `ANTHROPIC_API_KEY` | `OPENAI_API_KEY` | A GGUF model file (1-5 GB) | None |
| Runs offline | No | No | Yes | Yes |
| Library coverage | Whole library | Whole library | 50 tracks per request, and the playlist to refine | Whole library |
| Cost | API usage | API usage | Free | Free |

The `keyword` backend matches words in the prompt against track metadata, without any model. It also understands decades, such as "80s" and "1980s".

With `--like`, the song you give is always first in the playlist, and it doesn't have to be in the library. Claude and ChatGPT get its tags and search from there. The `keyword` backend compares genre, artist and year, takes at most three songs by one artist, and gives a different playlist each time when many songs are equally close.

### Cost

After making a playlist with Claude or ChatGPT, vibe-playlist shows on stderr how many tokens it used and about what that cost, for example:

```text
claude-haiku-5-5: 43,900 tokens in, 1,310 out, in 4 requests. Estimated cost: $0.0050 at December 2026 prices, which may have changed.
```

The estimate uses standard prices built into the program. Your account may have others. For models whose prices it doesn't know, it shows only the tokens. The provider's own usage page has the actual cost.

### Claude

```bash
export ANTHROPIC_API_KEY="sk-ant-your-key-here"
./vibe-playlist --library ~/Music --prompt "90s alternative rock" --claude-model balanced --save 90s.m3u
```

| Preset | Model |
| ------ | ----- |
| `fast` (default) | Claude Haiku 5.5 |
| `balanced` | Claude Sonnet 5.5 |
| `best` | Claude Opus 5.5 |

vibe-playlist prints the playlist to stdout. Its progress, including each search Claude runs, goes to the [log](#logs) with `--verbose`.

### ChatGPT

Get a key at [platform.openai.com/api-keys](https://platform.openai.com/api-keys).

```bash
export OPENAI_API_KEY="your-openai-api-key"
./vibe-playlist --library ~/Music --prompt "energetic indie rock" --ai-backend chatgpt --chatgpt-model balanced
```

| Preset | Model |
| ------ | ----- |
| `fast` (default) | GPT-6.1 Terra |
| `balanced` | GPT-6.2 Sol |
| `best` | GPT-6.3 Astra |

### llama.cpp

Runs a local model. No API key; nothing leaves your machine.

The model can't search, so it chooses from a list of 50 tracks. Tracks whose artist, album, title or genre contain words from your prompt are listed first, and a random sample fills the rest. Prompts that name an artist, album or genre work best.

| Model | Size | Quality | Speed |
| ----- | ---- | ------- | ----- |
| TinyLlama-1.1B | ~600 MB | Basic | Fast |
| Mistral-7B-Instruct | ~4 GB | Good | Medium |
| Llama-3-8B-Instruct | ~5 GB | Best | Slower |

```bash
mkdir -p ~/models && cd ~/models
wget https://huggingface.co/TheBloke/Mistral-7B-Instruct-v0.2-GGUF/resolve/main/mistral-7b-instruct-v0.2.Q4_K_M.gguf

./vibe-playlist \
    --library ~/Music \
    --prompt "relaxing ambient music" \
    --ai-backend llamacpp \
    --ai-model ~/models/mistral-7b-instruct-v0.2.Q4_K_M.gguf \
    --ai-threads 8
```

### Writing prompts

Specific prompts give better results. Mood, era, instrumentation, activity and similar artists all help:

```bash
--prompt "atmospheric electronic music with no vocals"
--prompt "instrumental music for coding, consistent tempo"
--prompt "90s grunge and alternative rock"
--prompt "upbeat indie rock from the 2010s with female vocals"
--prompt "artists like Radiohead but more upbeat"
```

The model only sees your tags (artist, album, title, genre, year), so well-tagged files help.

## Combining the tools

```bash
# Generate once, play many times
./vibe-playlist --library ~/Music --prompt "workout music" --save workout.m3u
./vibe-player workout.m3u --repeat

# Count the tracks in a playlist
./vibe-playlist --directory ~/Music | grep -c .
```

## Troubleshooting

**"ANTHROPIC_API_KEY not set"** or **"OPENAI_API_KEY not set"**: export the key, and add the line to `~/.bashrc` or `~/.zshrc` to keep it.

**"Model file not found" (llama.cpp)**: pass an absolute path to `--ai-model` and check the file exists.

**Poor playlists**:

- Make the prompt more specific.
- Try `balanced` or `best` for Claude or ChatGPT, or a larger llama.cpp model.
- Check that your files have metadata tags.

**"Error loading audio file"**: check the file exists, is readable, and is WAV, MP3, FLAC or OGG. Try `./vibe-player --file song.mp3`.

**No sound**: check the system volume, press `+`, and check your audio device with `aplay -l`.

**"Failed to parse playlist from stdin"**: check vibe-playlist's output with `./vibe-playlist ... | head`, and look at stderr and the [log](#logs) for errors.

## Logs

Only warnings and errors are logged, unless `--verbose` is given. Logs are written to:

- `~/.cache/vibe-playlist/vibe-playlist.log` (generator)
- `~/.cache/vibe-player/vibe-player.log` (vibe-player)
- `~/.cache/tui-player/tui-player.log` (tui-player)

With `--verbose` they also include AI prompts and responses, tool calls, metadata extraction and cache operations.

In tui-player, `t` shows the end of its log and follows it as it grows.

## Architecture

```text
  directory / file / prompt
             │
             ▼
     ┌───────────────┐
     │ vibe-playlist │  directory scan, AI generation, metadata cache
     └───────┬───────┘
             │ text / M3U (stdout or file)
      ┌──────┴───────┐
      ▼              ▼
┌─────────────┐ ┌─────────────┐
│ vibe-player │ │ tui-player  │
│ status line │ │ notcurses UI│
│             │ │ album art   │
└─────────────┘ └─────────────┘
```

AI backends:

```text
AIBackend (interface)
    ├── ClaudeBackend     tool use, multi-turn (Messages API)
    ├── ChatGPTBackend    function calling, multi-turn (Responses API)
    ├── LlamaCppBackend   local inference
    └── KeywordBackend    keyword matching, no model

LibrarySearch (search tools for the Claude and ChatGPT backends)
    ├── searchByArtist()
    ├── searchByGenre()
    ├── searchByAlbum()
    ├── searchByTitle()
    ├── searchByYearRange()
    └── getLibraryOverview()
```

### Project structure

```text
vibe-player/
├── common/                 # Shared library
│   ├── include/            # metadata, metadata cache, playback, player, playlist, themes, text utilities
│   └── src/
├── list/                   # vibe-playlist
│   └── src/                # main.cpp, AI backends, library search, chat
├── player/                 # vibe-player
│   └── src/                # main.cpp, terminal (raw keys, colors)
├── tui_player/             # tui-player
│   └── src/                # main.cpp, lyrics
├── tests/
│   ├── unit/               # GoogleTest unit tests
│   ├── scripts/            # command-line tests (bash)
│   └── tools/              # make-test-media: writes tagged test tracks
├── man/                    # man pages
├── packaging/              # Debian changelog
├── CHANGELOG.md
└── CMakeLists.txt
```

### Libraries

- Audio: [miniaudio](https://github.com/mackron/miniaudio)
- Metadata and album art: [TagLib](https://github.com/taglib/taglib)
- JSON: [nlohmann/json](https://github.com/nlohmann/json)
- HTTP: [cpp-httplib](https://github.com/yhirose/cpp-httplib)
- Logging: [spdlog](https://github.com/gabime/spdlog)
- Local LLM: [llama.cpp](https://github.com/ggerganov/llama.cpp)
- CLI parsing: [cxxopts](https://github.com/jarro2783/cxxopts)
- Terminal UI: [notcurses](https://github.com/dankamongmen/notcurses) (tui-player, and the chat of vibe-playlist)
- Album art decoding: [libjpeg-turbo](https://libjpeg-turbo.org/), [libpng](http://www.libpng.org/pub/png/libpng.html) and [libwebp](https://developers.google.com/speed/webp) (tui-player)

## Scope

This is not a library manager, a full media player like VLC, or a streaming client, and it has few configuration options by design.

## License

vibe-player's source code is released under the [MIT License](LICENSE).

The programs are built with the libraries listed under [Libraries](#libraries), each under its own license:

| Library | License |
| ------- | ------- |
| miniaudio | Public domain (Unlicense) or MIT No Attribution |
| TagLib | LGPL 2.1 or MPL 1.1 |
| nlohmann/json, cpp-httplib, spdlog, llama.cpp, cxxopts | MIT |
| notcurses | Apache 2.0 |
| libjpeg-turbo | IJG and BSD |
| libpng | PNG Reference Library License |
| libwebp | BSD |

## Contributing

Fork and extend as you like.
