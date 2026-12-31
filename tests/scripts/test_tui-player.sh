#!/usr/bin/env bash
# vibe-player
# tests/scripts/test_tui-player.sh
#
# Command-line tests for tui-player: options, playlists and errors. The
# full-screen interface needs a terminal that answers notcurses' queries, so
# it isn't driven from here.
#
# Copyright (c) 2026 Rick Weyrauch
# SPDX-License-Identifier: MIT

source "$(dirname "$0")/lib.sh"

make_tracks() {
    wav m/one.wav 600 TITLE=One
    printf '%s\n' "$PWD/m/one.wav" >list.txt
}

test_help_lists_every_option() {
    run "$TUI_PLAYER" --help
    expect_rc 0
    for option in --file --stdin --repeat --volume --even-volume --resume --lyrics --lyrics-layout --spectrum --blitter --theme --verbose --version --help; do
        expect_out_has "$option"
    done
    expect_out_lacks "--no-interactive"
}

test_rejects_unknown_option_values() {
    make_tracks
    run "$TUI_PLAYER" --blitter crayon list.txt
    expect_rc 1
    expect_err_has "--blitter must be default, ascii, half, quad, sextant, braille or pixel"
    run "$TUI_PLAYER" --lyrics-layout sideways list.txt
    expect_rc 1
    expect_err_has "--lyrics-layout must be 'beside' or 'over'"
    run "$TUI_PLAYER" --theme plaid list.txt
    expect_rc 1
    expect_err_has "--theme must be terminal, dark, light, nord, gruvbox or solarized-light"
    run "$TUI_PLAYER" --no-such-option
    expect_rc 1
    expect_err_has "Error parsing options"
}

test_rejects_bad_playlists() {
    make_tracks
    run "$TUI_PLAYER" missing.m3u
    expect_rc 1
    expect_err_has "Could not open playlist file"

    run "$TUI_PLAYER" m/one.wav
    expect_rc 1
    expect_err_has "binary data"

    run "$TUI_PLAYER" m
    expect_rc 1
    expect_err_has "is a folder, not a playlist file"

    printf '\n# nothing\n' >empty.txt
    run "$TUI_PLAYER" empty.txt
    expect_rc 1
    expect_err_has "no valid paths"

    run "$TUI_PLAYER" --stdin
    expect_rc 1
    expect_err_has "Failed to parse playlist from stdin"
}

test_rejects_conflicting_sources() {
    make_tracks
    run "$TUI_PLAYER" --file m/one.wav list.txt
    expect_rc 1
    expect_err_has "Give only one of"
    run "$TUI_PLAYER" --stdin --file m/one.wav
    expect_rc 1
    expect_err_has "Give only one of"
}

test_needs_something_to_play() {
    run "$TUI_PLAYER"
    expect_rc 1
    expect_err_has "Please specify a playlist file, --stdin, or --file"
}

test_fails_when_no_track_can_be_played() {
    echo "not audio" >broken.mp3
    printf '%s\n' "$PWD/broken.mp3" "$PWD/missing.wav" >bad.txt
    run "$TUI_PLAYER" bad.txt
    expect_rc 1
    expect_err_has "None of the tracks could be loaded"
    run "$TUI_PLAYER" --file broken.mp3
    expect_rc 1
}

test_messages_show_file_names_safely() {
    run "$TUI_PLAYER" $'evil\e]0;owned\a.m3u'
    expect_rc 1
    expect_err_lacks $'\e'
}

# Types keys into tui-player on a terminal and leaves what it drew in OUT
on_terminal() {
    local keys="$1"
    shift
    # notcurses and AddressSanitizer both want to set the signal stack, which makes
    # sanitizer builds abort when the player quits
    ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}use_sigaltstack=0" \
        run --timeout 25 python3 "$SCRIPTS_DIR/run_on_terminal.py" 100 40 "$keys" -- "$TUI_PLAYER" "$@"
}

# The states drawn, oldest first
states() {
    grep -aoE 'Playing|Paused|Stopped' <<<"$OUT" | tr '\n' ' '
}

test_key_releases_are_not_key_presses() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/long.wav 30000 TITLE=Long
    # Space pressed (:1) and released (:3), in the kitty keyboard protocol
    on_terminal '\x1b[32;1:1u\x1b[32;1:3u' --file m/long.wav
    expect_rc 0
    [[ "$(states)" == "Playing Paused " ]] || fail "space should pause once; states: $(states)"
}

test_held_keys_do_not_pile_up() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/long.wav 30000 TITLE=Long
    # 60 volume keys, then stop, which must take effect within 1.5 seconds
    on_terminal "$(printf '+-%.0s' {1..30})s" --file m/long.wav
    expect_rc 0
    [[ "$(states)" == *"Stopped"* ]] || fail "still handling old keys; states: $(states)"
}

test_default_blitter_depends_on_the_terminal() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/long.wav 30000 TITLE=Long
    local log="$HOME/.cache/tui-player/tui-player.log"
    KITTY_GRAPHICS=1 on_terminal q --verbose --file m/long.wav
    expect_rc 0
    grep -q "Selected blitter: pixel (requested: default)" "$log" || fail "kitty: not pixel by default"
    rm -f "$log"
    KITTY_GRAPHICS=1 on_terminal q --verbose --blitter half --file m/long.wav
    grep -q "Selected blitter: half-block (2x1)" "$log" || fail "kitty: --blitter half was not used"
    rm -f "$log"
    on_terminal q --verbose --file m/long.wav
    grep -q "Selected blitter: default" "$log" || fail "no graphics: pixel used by default"
}

# Whether the screen had half blocks on it, which are only used for album art
drew_art_with_characters() {
    grep -aqE '▀|▄' <<<"$OUT"
}

test_pixel_art_does_not_hide_what_is_over_it() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    python3 "$SCRIPTS_DIR/make_mp3_with_cover.py" cover.mp3
    KITTY_GRAPHICS=1 on_terminal n --file cover.mp3
    expect_rc 0
    ! drew_art_with_characters || fail "uncovered art should be drawn with pixels"
    KITTY_GRAPHICS=1 on_terminal h --file cover.mp3
    drew_art_with_characters || fail "art under the help should be drawn with characters"
    # The playlist covers all of the art, which must not show through
    KITTY_GRAPHICS=1 on_terminal l --file cover.mp3
    ! drew_art_with_characters || fail "the art shows through the playlist"
}

test_shows_album_art_of_each_type() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    local type
    for type in jpg png webp; do
        python3 "$SCRIPTS_DIR/make_mp3_with_cover.py" cover.mp3 "$SCRIPTS_DIR/../media/squares.$type"
        on_terminal n --blitter half --file cover.mp3
        expect_rc 0
        drew_art_with_characters || fail "the $type cover was not drawn"
    done
    # Anything else only goes to the log, which is written on quitting
    python3 "$SCRIPTS_DIR/make_mp3_with_cover.py" cover.mp3 "$SCRIPTS_DIR/make_mp3_with_cover.py"
    on_terminal q --blitter half --file cover.mp3
    expect_rc 0
    ! drew_art_with_characters || fail "drew something that is not an image"
    grep -q "not a JPEG, PNG or WebP image" "$HOME/.cache/tui-player/tui-player.log" || fail "nothing in the log"
}

test_shows_a_cover_from_the_folder() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/long.wav 30000 TITLE=Long
    cp "$SCRIPTS_DIR/../media/squares.jpg" m/Cover.JPG
    on_terminal n --blitter half --file m/long.wav
    expect_rc 0
    drew_art_with_characters || fail "the cover was not drawn"
}

test_shows_album_art_from_ogg_files() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    # 20 seconds of silence with a checkered PNG cover
    on_terminal n --blitter half --file "$SCRIPTS_DIR/../media/cover.ogg"
    expect_rc 0
    drew_art_with_characters || fail "the cover was not drawn"
}

test_song_info_shows_the_full_file_name() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav "m/one.wav" 30000 TITLE=One GENRE=Polka
    on_terminal i --file m/one.wav
    expect_rc 0
    grep -aq "Song Info" <<<"$OUT" || fail "no song info"
    grep -aq "one.wav" <<<"$OUT" || fail "no file name"
    grep -aq "Polka" <<<"$OUT" || fail "no genre"
    # A second press closes it again before anything is drawn
    on_terminal ii --file m/one.wav
    ! grep -aq "Song Info" <<<"$OUT" || fail "still open after a second press"
}

test_shuffle_and_repeat_keys() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/one.wav 30000 TITLE=One
    wav m/two.wav 30000 TITLE=Two
    printf '%s\n' m/one.wav m/two.wav >list.txt
    on_terminal zr list.txt
    expect_rc 0
    grep -aq "Shuffle" <<<"$OUT" || fail "shuffle is not shown"
    # Only what changes on the screen is sent, which may leave out the space
    grep -aqE "Repeat ?all" <<<"$OUT" || fail "repeat all is not shown"
    # The screen may or may not be drawn between two keys, so look at what a
    # resized window shows after both
    RESIZE_ROWS=30 on_terminal rr list.txt
    grep -aqE "Repeat ?one" <<<"$OUT" || fail "repeat one is not shown"
    # --repeat starts with repeat all
    on_terminal q --repeat list.txt
    grep -aq "Repeat all" <<<"$OUT" || fail "--repeat is not shown"
    RESIZE_ROWS=30 on_terminal zz list.txt
    grep -aqE "Track ?1 ?of ?2" <<<"$OUT" || fail "the status is not shown"
    ! grep -aq "Shuffle" <<<"$OUT" || fail "shuffle still on after a second press"
}

test_resumes_where_it_quit() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    local i
    for i in One Two Three; do
        wav "m/$i.wav" 30000 "TITLE=$i"
        echo "m/$i.wav"
    done >trip.txt
    on_terminal nzrrfq trip.txt
    expect_rc 0
    local session="$HOME/.local/state/vibe-player/session"
    grep -qx "index 1" "$session" || fail "the track was not saved"
    on_terminal x --resume
    expect_rc 0
    grep -aqE "00:1[0-9]" <<<"$OUT" || fail "did not go on at the same position"
    grep -aq "Track 2 of 3  |  Shuffle  |  Repeat one" <<<"$OUT" || fail "track, shuffle or repeat not restored"
    # The other player goes on from the same place
    run "$VIBE_PLAYER"
    expect_err_has "or --resume to continue trip.txt, track 2 of 3 at 0:1"
}

test_session_is_saved_when_stopped_by_a_signal() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/one.wav 30000 TITLE=One
    echo m/one.wav >trip.txt
    local signal session="$HOME/.local/state/vibe-player/session"
    for signal in HUP TERM INT; do
        rm -f "$session"
        END_SIGNAL=$signal on_terminal x trip.txt
        expect_rc 0
        grep -q "^position [1-9]" "$session" || fail "not saved after SIG$signal"
    done
}

test_logs_only_problems_by_default() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/one.wav 30000 TITLE=One
    printf '%s\n' missing.wav m/one.wav >list.txt
    local log="$HOME/.cache/tui-player/tui-player.log"
    on_terminal q list.txt
    expect_rc 0
    grep -q '\[warning\]' "$log" || fail "the missing track was not logged"
    ! grep -qE '\[(info|debug)\]' "$log" || fail "more than problems logged"
}

test_log_view_shows_the_log() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/one.wav 30000 TITLE=One
    on_terminal t --verbose --file m/one.wav
    expect_rc 0
    grep -aq "tui-player.log" <<<"$OUT" || fail "no log view"
    grep -aq "Selected blitter" <<<"$OUT" || fail "the log's text is not shown"
    # A second press closes it again before anything is drawn
    on_terminal tt --file m/one.wav
    ! grep -aq "tui-player.log" <<<"$OUT" || fail "still open after a second press"
}

test_selected_track_stays_visible_when_the_window_shrinks() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    local i
    for i in {10..39}; do
        wav "m/$i.wav" 30000 "TITLE=Song$i"
        echo "m/$i.wav"
    done >list.m3u
    # Open the playlist and go down to Song34, then leave room for about ten tracks
    RESIZE_ROWS=24 on_terminal "l$(printf 'j%.0s' {1..24})" list.m3u
    expect_rc 0
    grep -aq "Song34" <<<"$OUT" || fail "the selected track is out of view after shrinking"
}

# A playlist of 60 tracks, of which 26 fit on the 40-row screen
make_long_playlist() {
    wav m/one.wav 30000 TITLE=One
    printf 'm/one.wav\n%.0s' {1..60} >long.txt
}

# expect_track_after KEYS NUMBER: with these keys, that track is played
expect_track_after() {
    RESIZE_ROWS=30 on_terminal "$1" long.txt
    expect_rc 0
    grep -aqE "Track ?$2 ?of ?60" <<<"$OUT" || fail "not on track $2 after $1"
}

test_page_keys_move_through_the_playlist() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_long_playlist
    local page_up='\x1b[5~' page_down='\x1b[6~' home='\x1b[H' end='\x1b[F'
    expect_track_after "l$page_down\r" 27
    expect_track_after "l$end$page_up\r" 34
    expect_track_after "l$end${home}j\r" 2
    # They do nothing while the playlist is hidden
    expect_track_after "$end\r" 1
}

# Like make_long_playlist, with something to find on tracks 21 and 24
make_playlist_to_search() {
    wav m/one.wav 30000 TITLE=One
    wav m/query.wav 30000 "TITLE=Quiet /n Jóga" ARTIST=Björk
    printf 'm/one.wav\n%.0s' {1..20} >long.txt
    printf 'm/query.wav\nm/one.wav\nm/one.wav\nm/query.wav\n' >>long.txt
    printf 'm/one.wav\n%.0s' {1..36} >>long.txt
}

test_search_finds_and_plays_a_track() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_playlist_to_search
    # Letters that are commands elsewhere, q for one, are text here
    expect_track_after '/bjork q\r' 21
    expect_track_after '/bjork\x1b[B\r' 24
    expect_track_after '/bjork\x1b[A\r' 24
    expect_track_after '/bjorkx\x7f\r' 21
    # A / typed with Shift+7, as on a German keyboard, in the kitty protocol
    expect_track_after '\x1b[55;2;47ubjork\r' 21
}

test_search_can_be_canceled() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_playlist_to_search
    # Without a match, Enter plays nothing; Esc goes back
    expect_track_after '/polka\r' 1
    expect_track_after 'ljj/bjork\x1b[27u\r' 3
    RESIZE_ROWS=30 on_terminal '/bjork' long.txt
    grep -aq "Search: bjork" <<<"$OUT" || fail "the search is not shown"
    grep -aq "1 of 2" <<<"$OUT" || fail "the number of matches is not shown"
    RESIZE_ROWS=30 on_terminal '/bjork\x1b[27u' long.txt
    ! grep -aqE "Search|Playlist" <<<"$OUT" || fail "Esc did not close the playlist the search opened"
}

test_mouse_scrolls_and_plays_in_the_playlist() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_long_playlist
    # Button, column and row, from 1; M is a press and m a release
    local wheel_down='\x1b[<65;50;10M' click='\x1b[<0;50;4M\x1b[<0;50;4m'
    expect_track_after "l$wheel_down$wheel_down$click" 7
    # The playlist closes, so another click there does nothing
    expect_track_after "l$wheel_down$click$click" 4
    expect_track_after "$click" 1
    # Nor does one on the help, which is in front of the playlist
    expect_track_after 'lh\x1b[<0;50;18M\x1b[<0;50;18m' 1
}

test_mouse_seeks_on_the_progress_bar() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/long.wav 60000 TITLE=Long
    # The middle of the bar
    RESIZE_ROWS=30 on_terminal '\x1b[<0;51;38M\x1b[<0;51;38m' --file m/long.wav
    expect_rc 0
    grep -aqE "00:3[0-9] ?/ ?01:00" <<<"$OUT" || fail "did not go to the middle of the song"
}

# expect_color fg|bg RRGGBB: something was drawn in this color
expect_color() {
    drew_color "$@" || fail "$1 color $2 was not used"
}
drew_color() {
    local code=38 rgb
    [[ "$1" == bg ]] && code=48
    rgb="$((16#${2:0:2}));$((16#${2:2:2}));$((16#${2:4:2}))"
    grep -aqE "[[;]$code;2;$rgb[;m]" <<<"$OUT"
}

test_even_volume() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav long.wav 30000 "REPLAYGAIN_TRACK_GAIN=-6.5 dB"
    on_terminal q --even-volume --verbose --file long.wav
    expect_rc 0
    grep -q "long.wav: -11.5 LUFS" "$HOME/.cache/tui-player/tui-player.log" || fail "did not use the ReplayGain tag"
}

test_spectrum() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    # Half a minute of a 1 kHz tone
    python3 - tone.wav <<'PYTHON'
import math, struct, sys, wave
with wave.open(sys.argv[1], "wb") as out:
    out.setnchannels(1)
    out.setsampwidth(2)
    out.setframerate(8000)
    period = [int(16000 * math.sin(2 * math.pi * i / 8)) for i in range(8)]
    out.writeframes(struct.pack("<8h", *period) * 30000)
PYTHON
    # A full redraw, also of the bars, which don't depend on the volume
    export RESIZE_ROWS=30
    on_terminal e --volume 0 --file tone.wav
    expect_rc 0
    expect_out_has "██"
    on_terminal x --spectrum --file tone.wav
    expect_out_has "██"
    # Off by default, and e turns it off again
    on_terminal x --file tone.wav
    expect_out_lacks "█"
    on_terminal e --spectrum --file tone.wav
    expect_out_lacks "█"
    # No bars while paused, and none in a terminal without room for them
    on_terminal u --spectrum --file tone.wav
    expect_out_has "Paused"
    expect_out_lacks "█"
    RESIZE_ROWS=16 on_terminal x --spectrum --file tone.wav
    expect_out_has "Playing"
    expect_out_lacks "█"
}

test_themes() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/long.wav 30000 TITLE=Long
    export KEEP_ESCAPES=1
    # The colors of the terminal: dark red text on light yellow, with a green
    # (color 2) for the progress bar. Its background is left alone.
    local colors="701010 FFFFD0 000000 C01C28 107010 806000 12488B A347BA 007080 D0CFCC"
    colors+=" 5E5C64 F66151 33D17A E9AD0C 2A7BDE C061CB 33C7DE FFFFFF"
    TERMINAL_COLORS="$colors" on_terminal h --file m/long.wav
    expect_rc 0
    expect_color fg 701010
    expect_color fg 107010
    ! drew_color bg FFFFD0 || fail "painted over the terminal's own background"
    # A built-in theme paints its own
    TERMINAL_COLORS="$colors" on_terminal x --theme Nord --file m/long.wav
    expect_color bg 2E3440
    expect_color fg A3BE8C
    ! drew_color fg 107010 || fail "the terminal's color is used in a built-in theme"
    # Without an answer from the terminal, colors for a dark one
    on_terminal x --file m/long.wav
    expect_color fg 7FC8A0
    ! drew_color bg 101014 || fail "painted a background without a theme"
}

# Three long tracks in the library, two of them in list.m3u. vibe-playlist is on the PATH.
make_chat_library() {
    wav "$HOME/Music/one.wav" 30000 TITLE=One GENRE=Jazz
    wav "$HOME/Music/two.wav" 30000 TITLE=Two GENRE=Rock
    wav "$HOME/Music/three.wav" 30000 TITLE=Three GENRE=Jazz
    printf '%s\n' "$HOME/Music/one.wav" "$HOME/Music/two.wav" >list.m3u
    settings "library = ~/Music" "ai-backend = keyword"
    PATH="$(dirname "$VIBE_PLAYLIST"):$PATH"
}

# What the session says is playing: the paths after its first line that is empty
session_tracks() {
    sed '1,/^$/d' "$HOME/.local/state/vibe-player/session" | xargs -n1 basename | tr '\n' ' '
}

test_chat_changes_the_playlist() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_chat_library
    # The current track is in the new playlist, which isn't saved
    on_terminal 'c<pause><pause><pause><pause>jazz<pause>\r<pause><pause>/play<pause>\r<pause><pause><pause><pause>q' list.m3u
    expect_rc 0
    expect_out_has "Type words to look for"
    expect_true "wrong playlist: $(session_tracks)" test "$(session_tracks)" = "one.wav three.wav "
    expect_file_has "$HOME/.local/state/vibe-player/session" "index 0"
    expect_true "list.m3u has changed" grep -q two.wav list.m3u
    expect_true "the session names the old file" grep -qx "source " "$HOME/.local/state/vibe-player/session"
    local position
    position=$(sed -n 's/^position //p' "$HOME/.local/state/vibe-player/session")
    expect_true "the music did not play on: $position" test "$position" -gt 4000
}

test_chat_saves_the_playlist() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_chat_library
    # The current track isn't in the new playlist: it comes first until it has ended
    on_terminal 'c<pause><pause><pause><pause>rock<pause>\r<pause><pause>/save new.m3u<pause>\r<pause>/quit<pause>\r<pause><pause><pause><pause>q' list.m3u
    expect_rc 0
    expect_true "wrong playlist: $(session_tracks)" test "$(session_tracks)" = "one.wav two.wav "
    expect_true "wrong source" grep -qx "source $PWD/new.m3u" "$HOME/.local/state/vibe-player/session"
    expect_true "the old track was saved" bash -c '! grep -q one.wav new.m3u'

    # n goes on to the new playlist
    on_terminal 'c<pause><pause><pause><pause>rock<pause>\r<pause><pause>/play<pause>\r<pause><pause><pause><pause>n<pause>q' list.m3u
    expect_true "wrong playlist: $(session_tracks)" test "$(session_tracks)" = "two.wav "
}

test_chat_again_keeps_the_saved_file() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_chat_library
    # The second time, the old track still plays before the new playlist
    on_terminal 'c<pause><pause><pause><pause>rock<pause>\r<pause><pause>/save new.m3u<pause>\r<pause>/quit<pause>\r<pause><pause><pause><pause>c<pause><pause><pause><pause>/play<pause>\r<pause><pause><pause><pause>q' list.m3u
    expect_rc 0
    expect_true "wrong playlist: $(session_tracks)" test "$(session_tracks)" = "one.wav two.wav "
    expect_true "the session lost the file" grep -qx "source $PWD/new.m3u" "$HOME/.local/state/vibe-player/session"
}

test_chat_can_be_left_without_a_change() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_chat_library
    mkdir tmp
    TMPDIR="$PWD/tmp" on_terminal 'c<pause><pause><pause><pause>/quit<pause>\r<pause><pause><pause><pause>q' list.m3u
    expect_rc 0
    expect_true "wrong playlist: $(session_tracks)" test "$(session_tracks)" = "one.wav two.wav "
    expect_true "wrong source" grep -qx "source $PWD/list.m3u" "$HOME/.local/state/vibe-player/session"
    expect_true "temporary files are left" test -z "$(ls -A tmp)"
}

test_chat_problems_are_shown() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_chat_library
    settings "library = ~/Music"
    ANTHROPIC_API_KEY="" on_terminal 'c<pause><pause><pause><pause><pause>\x1b<pause>q' list.m3u
    expect_rc 0
    expect_out_has "Playlist Chat"
    expect_out_has "ANTHROPIC_API_KEY environment variable not set"
    settings
    on_terminal 'c<pause><pause><pause>q' list.m3u
    expect_out_has "The chat needs to know where your music is"
    [[ -e "$(dirname "$TUI_PLAYER")/vibe-playlist" ]] && return
    printf '#!/bin/sh\nPATH=/nowhere exec "%s" "$@"\n' "$TUI_PLAYER" >player
    chmod +x player
    TUI_PLAYER="$PWD/player" on_terminal 'c<pause><pause><pause>q' list.m3u
    expect_out_has "vibe-playlist isn't installed"
}

test_the_end_of_the_playlist_waits_for_the_chat() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_chat_library
    wav short.wav 2500 TITLE=Short
    on_terminal 'c<pause><pause><pause><pause>jazz<pause>\r<pause><pause>/play<pause>\r<pause><pause><pause><pause>q' --file short.wav
    expect_rc 0
    expect_true "wrong playlist: $(session_tracks)" test "$(session_tracks)" = "one.wav three.wav "
}

test_ending_the_player_ends_the_chat() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_chat_library
    END_SIGNAL=TERM on_terminal 'c<pause><pause><pause><pause>jazz<pause>\r' list.m3u
    expect_rc 0
    expect_true "wrong playlist: $(session_tracks)" test "$(session_tracks)" = "one.wav two.wav "
}

test_settings_file() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/long.wav 30000 TITLE=Long
    echo m/long.wav >list.txt
    settings "volume = 40" "repeat = one" "lyrics = yes" "theme = nord"
    KEEP_ESCAPES=1 on_terminal x list.txt
    expect_rc 0
    expect_color bg 2E3440
    on_terminal x list.txt
    grep -aqE "Volume: +40%.*Repeat one" <<<"$OUT" || fail "volume or repeat is not from the settings"
    grep -aq "No lyrics found" <<<"$OUT" || fail "the lyrics are not shown"
    # The command line goes first
    KEEP_ESCAPES=1 on_terminal x --theme gruvbox list.txt
    expect_color bg 282828
    on_terminal x --volume 70 --repeat --lyrics=false list.txt
    grep -aqE "Volume: +70%.*Repeat all" <<<"$OUT" || fail "the options did not override the settings"
    ! grep -aq "No lyrics found" <<<"$OUT" || fail "the lyrics are shown with --lyrics=false"
}

test_lyrics_follow_each_word() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    wav m/long.wav 30000 TITLE=Long
    # A slow start still draws 'bravo' before it is sung, and the song gets past it
    echo '[00:00.00]<00:00.00>Alfa <00:03.00>bravo <00:20.00>charlie' >m/long.lrc
    echo m/long.wav >list.txt
    for layout in beside over; do
        on_terminal 'x<pause>x<pause>x' --lyrics --lyrics-layout "$layout" list.txt
        expect_rc 0
        # Drawn again, on its own, in the color of what has been sung
        [[ "$(grep -ao bravo <<<"$OUT" | wc -l)" == 2 ]] || fail "$layout: 'bravo' did not light up once"
        [[ "$(grep -ao charlie <<<"$OUT" | wc -l)" == 1 ]] || fail "$layout: 'charlie' was drawn again"
    done
}

test_reports_mistakes_in_settings() {
    make_tracks
    local file="$HOME/.config/vibe-player/settings.conf" setting
    for setting in "even-volume = maybe" "theme = plaid" "blitter = crayon" "lyrics = maybe" "spectrum = maybe" "lyrics-layout = sideways"; do
        settings "$setting"
        run "$TUI_PLAYER" list.txt
        expect_rc 1
        expect_err_has "Error: ${setting%% *} in $file must be"
    done
}

test_rejects_extra_arguments() {
    make_tracks
    run "$TUI_PLAYER" list.txt other.txt
    expect_rc 1
    expect_err_has "Unexpected argument 'other.txt'"
}

test_version_prints_project_version() {
    run "$TUI_PLAYER" --version
    expect_rc 0
    expect_out_eq "tui-player $PROJECT_VERSION"
}

run_tests "$@"
