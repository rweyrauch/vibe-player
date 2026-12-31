# Changelog

All notable changes to this project are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/).

When you change the version, also add an entry to
[packaging/debian-changelog](packaging/debian-changelog): the .deb package
installs that file as its changelog, and CMake stops if its top entry doesn't
match the version in `CMakeLists.txt`.

## [Unreleased]

## [1.4.0] - 2026-12-31

### Added

- M3U playlists that vibe-playlist makes with a prompt say how they were made, in
  comments that players ignore: the prompts at the top, and why the AI chose each
  track. `--refine` and the chat keep them.
- `c` in tui-player opens the playlist in the chat of vibe-playlist. The music plays on
  while you change it, and then goes on with the new playlist.
- `library` and `ai-backend` in the settings file, so that vibe-playlist doesn't need
  `--library` and `--ai-backend` each time.
- Lyrics in tui-player light up word by word, if the `.lrc` file or the tag has a time
  for each word.

### Changed

- Synchronized lyrics in tui-player move on up to a tenth of a second sooner, right
  when the next line starts.

### Fixed

- MP3 files whose synchronized lyrics tag times each word or syllable showed every one
  of them on a line of its own.
- A damaged `.lrc` file with a very long row of `<` could stop tui-player for minutes.

## [1.3.0] - 2026-12-24

### Added

- `--even-volume` in both players, and `even-volume` in the settings file, play all
  tracks equally loud. They use ReplayGain tags, or measure the files that have none.
  Tracks of one album that follow each other keep their differences.
- `--relative` in vibe-playlist saves paths relative to the playlist file, so that a
  playlist kept with the music still works on another computer.
- tui-player shows a cover image from the track's folder, such as `cover.jpg` or
  `folder.png`, for tracks without embedded album art.

### Changed

- tui-player no longer needs FFmpeg. It decodes album art with libjpeg-turbo,
  libpng and libwebp, which most systems already have.

### Removed

- Album art in formats other than JPEG, PNG and WebP, such as BMP and GIF, is no
  longer shown.

## [1.2.0] - 2026-12-24

### Added

- `e` in tui-player shows a live spectrum of the music below the album art.
  `--spectrum`, or `spectrum = on` in the settings file, shows it from the start.
- `--tracks` and `--duration` in vibe-playlist set the length of the playlist,
  with every backend. vibe-playlist cuts it to that length, or adds similar
  tracks if there are too few.
- `--genre`, `--artist` and `--year` in vibe-playlist pick tracks by their tags,
  without AI. With `--prompt` or `--like`, they narrow the library that the AI
  chooses from.
- `--max-per-artist` in vibe-playlist limits the tracks by one artist, and
  `--spread-artists` avoids two in a row, whatever chose the tracks.
- `--refine` in vibe-playlist changes a playlist you already have as `--prompt`
  says, such as "but slower". It works with Claude, ChatGPT and llama.cpp.
- `--tui` in vibe-playlist opens a full-screen chat, to make a playlist and keep
  changing it until it is right. It always shows about what the chat has cost.
  You can also remove, move and pin tracks by hand, undo any change, set the
  options, switch the backend and listen to the playlist in tui-player. Up and
  Down bring back the last 100 messages, also from earlier chats.

### Fixed

- vibe-playlist reports an error if the connection to Claude or ChatGPT breaks
  while it is sending. Before, it could end without a message.
- A line break in a song's tags no longer mixes up the list of songs that
  vibe-playlist gives to llama.cpp.

## [1.1.0] - 2026-12-23

### Added

- `--like` in vibe-playlist finds more songs like the one you give it, with any
  backend. `--prompt` can add what should be different.
- vibe-playlist shows the tokens used and an estimated cost after making a
  playlist with Claude or ChatGPT.
- `i` in tui-player pops up more about the song: the full name of its file and
  the folder it is in, its place on the album, year, genre, composer, audio
  format and size.
- `t` in tui-player shows the end of its log and follows it as it grows.
- `z` in tui-player turns shuffle on and off, and `r` switches between no repeat,
  repeating the playlist and repeating one track. The line with the volume shows
  which are on.
- Page Up, Page Down, Home and End move through the playlist in tui-player, and
  the mouse works too: scroll the playlist, click a track to play it, or click
  the progress bar to go there. To select text, hold Shift in most terminals.
- `/` in tui-player searches the playlist by artist, title, album or file name
  while you type.
- `--theme` in tui-player picks one of the built-in themes: `dark`, `light`,
  `nord`, `gruvbox` or `solarized-light`.
- A settings file for both players, `~/.config/vibe-player/settings.conf`, for
  the options you usually want. Options on the command line override it.
- `--volume` in both players sets the volume to start with.
- Both players remember the playlist, track and position on quitting. `--resume`
  continues there, and without a playlist they ask whether to.
- Gapless playback in vibe-player and tui-player, for live and continuous
  albums. Tracks follow each other without a pause when they have the same sample
  rate and number of channels. The silence that MP3 encoders add at both ends of
  a track is left out, also for files that don't say how much there is.

### Changed

- tui-player uses the colors of the terminal's own theme, also on light
  backgrounds, instead of fixed ones for a dark terminal.
- Only warnings and errors are logged by default. `--verbose` logs everything.

## [1.0.3] - 2026-12-23

### Added

- tui-player shows the album art embedded in Ogg Vorbis files.

## [1.0.2] - 2026-12-23

### Added

- `tidy` build target that checks the code with clang-tidy, using the checks in
  `.clang-tidy`. GitHub Actions runs it, and any finding is an error.

### Changed

- tui-player draws album art with real pixels by default in terminals with the
  Kitty graphics protocol, such as kitty. `--blitter half` gives the old look.

### Fixed

- vibe-player and tui-player aborted with a core dump when a playlist or
  `--file` named a path that can't be looked up, such as one that is too long.
  Such tracks are now skipped like missing ones.
- vibe-player and tui-player report any other unexpected error instead of
  aborting. vibe-player also left the terminal without echo when that happened.
- tui-player no longer treats releasing a key as pressing it again in terminals
  with the kitty keyboard protocol, where Space paused and resumed at once.
- vibe-player's status line fits the terminal instead of wrapping and scrolling
  the screen. In narrow terminals it leaves out the album first, then the
  artist, the track number and the volume.
- Held keys no longer pile up in vibe-player and tui-player, which handled at
  most ten keys a second.
- The keyword backend ignores filler words such as "me" and "some", matches
  two-letter words only as whole words, and understands decades such as "1980s".
- Playlists that start with a UTF-8 byte order mark no longer get a false first
  track.
- All three programs reject extra file arguments instead of ignoring them.
- vibe-playlist reports an error when it can't write the playlist to stdout,
  accepts prompts with invalid UTF-8, and writes M3U for `.M3U` in capitals too.
- The volume is shown rounded (75%, not 74%).
- Lyrics with old Mac line endings are split into lines.
- With `--blitter pixel`, the album art hid the help, the playlist and lyrics
  over the art. The art is now drawn with characters while one of them covers it.
- Parts of the album art showed through the playlist.
- With `--blitter pixel` in a terminal without graphics, lyrics over the album
  art are tinted by the art again.
- The selected track in tui-player's playlist stays in view when the window
  shrinks.
- vibe-playlist saves its log before running a llama.cpp model, so the log isn't
  lost if that crashes.

## [1.0.1] - 2026-12-23

### Added

- `--version` option for vibe-playlist, vibe-player and tui-player.
- GitHub Actions runs the tests on every pull request and push to `main`, in
  a Release build and with AddressSanitizer and UBSan.

### Changed

- The sanitizer build also checks for float-to-integer overflow.

### Fixed

- vibe-playlist's llama.cpp backend crashed with "Illegal instruction" on
  CPUs older than the one the program was built on: llama.cpp was compiled
  with `-march=native`, because the options meant to stop that had been
  renamed. It is now built for x86-64-v3 (AVX2, FMA, F16C, BMI2), which every
  x86-64 CPU since Intel Haswell (2013) and AMD Zen supports. The 1.0.0
  package needed a CPU with AVX-VNNI (Intel 12th generation or later, or AMD
  Zen 5).
- Long titles, artists and albums in other scripts are shortened by screen
  columns instead of bytes. vibe-player could cut a character in half and
  send invalid UTF-8 to the terminal, and accented or East Asian tags threw
  its status line out of line. tui-player cut such tags too short and
  centered them off to one side.
- tui-player's playlist panel no longer writes long titles over its right
  border.
- vibe-playlist clamps numbers the model sends to its library tools instead
  of converting out-of-range values to `int`, and the Claude backend reads
  tool calls safely when a field is missing.

## [1.0.0] - 2026-12-23

The first packaged release.

### Added

- `vibe-playlist` builds playlists from a folder, a single file, or a
  description of the music you want. Four backends choose the tracks: Claude,
  ChatGPT, a local llama.cpp model, or offline keyword matching.
- `vibe-player` plays playlists in the terminal with a one-line status display.
- `tui-player` plays playlists in a full-screen terminal interface with album
  art, a playlist panel and a help overlay.
- tui-player shows lyrics from a `.lrc` file next to the track or from the
  track's tags. Synchronized lyrics follow the song. Lyrics go beside the album
  art or over it: `v` switches between the two, and `--lyrics-layout` picks
  one at startup.
- Playlists are plain text, one path per line, or extended M3U.
- Unit tests for the shared code and command-line tests for the three
  programs, run with `ctest`. The build can also use AddressSanitizer and
  UBSan (`-DVIBE_PLAYER_SANITIZE=ON`).
- A Debian package, built with CPack, that installs the three programs, their
  man pages, this changelog and the license.
- The MIT license.

### Changed

- The llama.cpp backend uses llama.cpp's current batch API and decodes long
  prompts in chunks, so prompts longer than the batch size work.
- The library metadata cache is refreshed on every run, and different
  spellings of the same library path (with or without a trailing `/`, relative
  or absolute) share one cache.
- tui-player links notcurses statically.
- Updated the bundled libraries: cxxopts 3.3.1, nlohmann/json 3.12.0,
  cpp-httplib 0.72.0, spdlog 1.17.0, TagLib 2.3.2 and notcurses 3.0.18.
- vibe-player handles the terminal and the keyboard with its own code instead
  of the GPL-3.0 `colors` library.

### Fixed

- The README, the man pages and vibe-playlist's `--help` describe the
  playlist formats, options and requirements as they are.
- Stop, repeat, UTF-8 tags and the arrow keys in vibe-player.
- A data race on the audio decoder.
- Seeking and track durations are precise to the millisecond.
- Unreadable tracks are skipped on next, previous, Enter and at startup.
- Library scans continue past folders that can't be read.
- Files whose names aren't valid UTF-8 keep their real paths.
- vibe-playlist finds the song list in AI replies that contain other
  bracketed text.
- Binary files given as playlists are rejected instead of being read as
  paths.
- Each tui-player gets its own album art temporary file.
- tui-player sizes the album art for each track's cover, and scrolls unsynced
  lyrics by wrapped lines.
- vibe-playlist reports unexpected errors instead of aborting.
- A metadata cache entry missing an optional tag no longer makes the whole
  cache unreadable.
- Files with no audio (for example a text file named `.mp3`) are no longer
  accepted as tracks.
- Playlists leave out files whose names contain a line break, which would
  have broken the playlist file, and saving reports a failed write.
- Next and previous on an empty playlist.
- `.lrc` files with huge timestamps or offsets no longer crash tui-player.
- vibe-playlist ignores out-of-range and repeated song numbers in AI replies,
  and the keyword backend matches words with accented letters.

### Security

- Terminal control characters in tags, file names, lyrics, error messages and
  log messages are removed before they are shown. Invalid UTF-8, including
  encoded surrogates, is replaced.

[Unreleased]: https://github.com/rweyrauch/vibe-player/compare/v1.4.0...HEAD
[1.4.0]: https://github.com/rweyrauch/vibe-player/compare/v1.3.0...v1.4.0
[1.3.0]: https://github.com/rweyrauch/vibe-player/compare/v1.2.0...v1.3.0
[1.2.0]: https://github.com/rweyrauch/vibe-player/compare/v1.1.0...v1.2.0
[1.1.0]: https://github.com/rweyrauch/vibe-player/compare/v1.0.3...v1.1.0
[1.0.3]: https://github.com/rweyrauch/vibe-player/compare/v1.0.2...v1.0.3
[1.0.2]: https://github.com/rweyrauch/vibe-player/compare/v1.0.1...v1.0.2
[1.0.1]: https://github.com/rweyrauch/vibe-player/compare/v1.0.0...v1.0.1
[1.0.0]: https://github.com/rweyrauch/vibe-player/releases/tag/v1.0.0
