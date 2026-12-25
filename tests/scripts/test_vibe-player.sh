#!/usr/bin/env bash
# vibe-player
# tests/scripts/test_vibe-player.sh
#
# Command-line tests for vibe-player. They play short silent WAV files, so an
# audio device is used if there is one (miniaudio's null device otherwise).
# The keyboard tests need `script` (util-linux) for a terminal, and are
# skipped without it.
#
# Copyright (c) 2026 Rick Weyrauch
# SPDX-License-Identifier: MIT

source "$(dirname "$0")/lib.sh"

# Two short tracks and a playlist of them
make_tracks() {
    wav m/one.wav 600 TITLE=One ARTIST=Tester
    wav m/two.wav 600 TITLE=Two ARTIST=Tester
    printf '%s\n' "$PWD/m/one.wav" "$PWD/m/two.wav" >list.txt
}

# Runs vibe-player on a terminal, typing keystrokes, each sent whole (so an
# escape sequence arrives at once), 0.4 s apart; "pause" waits 1 s:
#   on_terminal KEY... -- args...
# sets OUT and RC like run, and saves the terminal settings after exit in STTY_AFTER.
# TERMINAL_COLUMNS sets the terminal's width (default: unknown).
on_terminal() {
    local keys=()
    while [[ $# -gt 0 && "$1" != "--" ]]; do
        keys+=("$1")
        shift
    done
    shift
    local cmd
    cmd=$(printf '%q ' "$VIBE_PLAYER" "$@")
    {
        sleep 1
        local key
        for key in "${keys[@]}"; do
            if [[ "$key" == "pause" ]]; then sleep 1; else printf '%s' "$key"; sleep 0.4; fi
        done
        sleep 2
    } | timeout --kill-after=5 30 script -qefc "stty cols ${TERMINAL_COLUMNS:-0}; $cmd; stty -a > '$WORK/stty_after'" /dev/null >"$WORK/.out" 2>&1
    RC=$?
    OUT="$(cat "$WORK/.out")"
    ERR=""
    STTY_AFTER="$(cat "$WORK/stty_after" 2>/dev/null)"
}

have_script() {
    command -v script >/dev/null 2>&1
}

test_help_lists_every_option() {
    run "$VIBE_PLAYER" --help
    expect_rc 0
    for option in --file --stdin --repeat --volume --even-volume --resume --no-interactive --verbose --version --help; do
        expect_out_has "$option"
    done
}

test_plays_a_playlist_to_the_end() {
    make_tracks
    run --timeout 15 "$VIBE_PLAYER" --no-interactive list.txt
    expect_rc 0
    local text
    text="$(plain "$OUT")"
    [[ "$text" == *"2 track(s)"* ]] || fail "track count missing"
    [[ "$text" == *"Track  1/2"* && "$text" == *"Track  2/2"* ]] || fail "did not play both tracks"
    [[ "$text" == *"Tester"*"One"* ]] || fail "tags not shown"
}

test_even_volume() {
    wav m/one.wav 600 TITLE=One "REPLAYGAIN_TRACK_GAIN=-6.5 dB"
    wav m/two.wav 600 TITLE=Two
    printf '%s\n' "$PWD/m/one.wav" "$PWD/m/two.wav" >list.txt
    local log="$HOME/.cache/vibe-player/vibe-player.log"
    run --timeout 15 "$VIBE_PLAYER" --no-interactive --verbose list.txt
    expect_rc 0
    ! grep -q "LUFS\|loudness" "$log" || fail "looked up the loudness without being asked"
    run --timeout 15 "$VIBE_PLAYER" --no-interactive --verbose --even-volume list.txt
    expect_rc 0
    grep -q "one.wav: -11.5 LUFS according to its tags" "$log" || fail "did not use the ReplayGain tag"
    grep -q "two.wav is silent" "$log" || fail "did not measure the other track"

    mkdir -p "$HOME/.config/vibe-player"
    echo "even-volume = maybe" >"$HOME/.config/vibe-player/settings.conf"
    run "$VIBE_PLAYER" list.txt
    expect_rc 1
    expect_err_has "even-volume in $HOME/.config/vibe-player/settings.conf must be on or off"
}

test_plays_from_stdin_resolving_relative_paths_from_here() {
    make_tracks
    printf 'm/one.wav\n' >rel.txt
    run --timeout 15 --stdin rel.txt "$VIBE_PLAYER" --stdin --no-interactive
    expect_rc 0
    [[ "$(plain "$OUT")" == *"One"* ]] || fail "did not play"
}

test_relative_paths_in_a_playlist_file_are_relative_to_it() {
    make_tracks
    mkdir -p lists
    printf '../m/two.wav\n' >lists/rel.m3u
    (cd / && timeout 15 "$VIBE_PLAYER" --no-interactive "$WORK/lists/rel.m3u" </dev/null >"$WORK/.out" 2>&1)
    RC=$?
    OUT="$(cat "$WORK/.out")"
    expect_rc 0
    [[ "$(plain "$OUT")" == *"Two"* ]] || fail "did not play"
}

test_plays_an_m3u_playlist() {
    make_tracks
    printf '#EXTM3U\n#EXTINF:1,Tester - One\n%s\n' "$PWD/m/one.wav" >list.m3u
    run --timeout 15 "$VIBE_PLAYER" --no-interactive list.m3u
    expect_rc 0
    [[ "$(plain "$OUT")" == *"1 track(s)"* ]] || fail "#EXTINF line read as a track"
}

test_plays_a_single_file() {
    make_tracks
    run --timeout 15 "$VIBE_PLAYER" --no-interactive --file m/two.wav
    expect_rc 0
    [[ "$(plain "$OUT")" == *"Two"* ]] || fail "did not play"
}

test_skips_paths_too_long_to_look_up() {
    make_tracks
    local long
    long="$(printf 'a%.0s' {1..5000})"
    printf '%s\n' "$long" "/$long" "$PWD/m/two.wav" >long.txt
    run --timeout 15 "$VIBE_PLAYER" --no-interactive long.txt
    expect_rc 0
    [[ "$(plain "$OUT")" == *"Two"* ]] || fail "did not play the good track"
    run "$VIBE_PLAYER" --no-interactive --file "$long"
    expect_rc 1
    expect_err_has "Failed to extract metadata"
}

test_skips_unreadable_tracks() {
    make_tracks
    echo "not audio" >m/broken.mp3
    printf '%s\n' "$PWD/m/missing.wav" "$PWD/m/broken.mp3" "$PWD/m/two.wav" >mixed.txt
    run --timeout 15 "$VIBE_PLAYER" --no-interactive mixed.txt
    expect_rc 0
    [[ "$(plain "$OUT")" == *"Two"* ]] || fail "did not reach the playable track"
    [[ "$(plain "$OUT")" == *"Skipped 2 unreadable tracks"* ]] || fail "skipped tracks not reported"
}

test_fails_when_no_track_can_be_played() {
    echo "not audio" >broken.mp3
    printf '%s\n' "$PWD/broken.mp3" "$PWD/missing.wav" >bad.txt
    run "$VIBE_PLAYER" --no-interactive bad.txt
    expect_rc 1
    expect_err_has "None of the tracks could be loaded"
}

test_repeat_keeps_playing() {
    make_tracks
    run --timeout 3 "$VIBE_PLAYER" --no-interactive --repeat --file m/one.wav
    expect_rc 124 # still playing when the time ran out
}

test_rejects_bad_playlists() {
    make_tracks
    run "$VIBE_PLAYER" missing.m3u
    expect_rc 1
    expect_err_has "Could not open playlist file"

    run "$VIBE_PLAYER" m/one.wav
    expect_rc 1
    expect_err_has "binary data"

    run "$VIBE_PLAYER" m
    expect_rc 1
    expect_err_has "is a folder, not a playlist file"

    printf '# only a comment\n\n' >empty.txt
    run "$VIBE_PLAYER" empty.txt
    expect_rc 1
    expect_err_has "no valid paths"

    run "$VIBE_PLAYER" --stdin --no-interactive
    expect_rc 1
    expect_err_has "Failed to parse playlist from stdin"
}

test_rejects_conflicting_sources() {
    make_tracks
    run "$VIBE_PLAYER" --file m/one.wav list.txt
    expect_rc 1
    expect_err_has "Give only one of"
    run "$VIBE_PLAYER" --stdin list.txt
    expect_rc 1
    run "$VIBE_PLAYER" --stdin --file m/one.wav
    expect_rc 1
}

SESSION=.local/state/vibe-player/session

# Plays the second of two 30-second tracks for a moment and quits
leave_a_session() {
    wav m/one.wav 30000 TITLE=One
    wav m/two.wav 30000 TITLE=Two
    printf '%s\n' m/one.wav m/two.wav >trip.txt
    on_terminal n f q -- trip.txt
    expect_rc 0
}

test_resumes_where_it_quit() {
    have_script || { echo "    (skipped: no script command)"; return; }
    leave_a_session
    grep -qx "index 1" "$HOME/$SESSION" || fail "the track was not saved"

    # Without --resume it is only mentioned
    run "$VIBE_PLAYER"
    expect_rc 1
    expect_err_has "or --resume to continue trip.txt, track 2 of 2 at 0:1"

    # From another folder, and without naming the playlist
    mkdir -p elsewhere
    (cd elsewhere && on_terminal q -- --resume; printf '%s' "$OUT" >"$WORK/resumed")
    grep -aqE "Two.*00:1[0-9]" "$WORK/resumed" || fail "did not go on in the second track"
    on_terminal q -- --resume trip.txt
    grep -aqE "Two.*00:1[0-9]" <<<"$OUT" || fail "did not go on in the named playlist"
}

test_asks_before_resuming() {
    have_script || { echo "    (skipped: no script command)"; return; }
    leave_a_session
    on_terminal $'\n' pause q --
    expect_rc 0
    grep -aq "Continue trip.txt, track 2 of 2" <<<"$OUT" || fail "did not ask"
    grep -aqE "Two.*00:1[0-9]" <<<"$OUT" || fail "did not go on after yes"
    on_terminal $'n\n' --
    ! grep -aq "Playing" <<<"$OUT" || fail "played after no"
    [[ -f "$HOME/$SESSION" ]] || fail "saying no should keep the session"
}

test_other_playlists_start_at_the_beginning() {
    have_script || { echo "    (skipped: no script command)"; return; }
    leave_a_session
    wav m/three.wav 30000 TITLE=Three
    echo m/three.wav >other.txt
    on_terminal q -- --resume other.txt
    grep -aqE "Three.*00:00" <<<"$OUT" || fail "did not start at the beginning"
}

test_session_is_kept_and_cleared() {
    have_script || { echo "    (skipped: no script command)"; return; }
    leave_a_session
    cp "$HOME/$SESSION" before
    on_terminal q -- --file m/one.wav
    cmp -s before "$HOME/$SESSION" || fail "--file changed the session"

    make_tracks
    run "$VIBE_PLAYER" --no-interactive list.txt
    expect_rc 0
    [[ ! -e "$HOME/$SESSION" ]] || fail "still there after playing to the end"
    run "$VIBE_PLAYER" --resume
    expect_rc 1
    expect_err_has "There is nothing to resume"
    run "$VIBE_PLAYER" --resume --file m/one.wav
    expect_rc 1
    expect_err_has "can't be used with --file"
}

test_session_is_saved_when_stopped_by_a_signal() {
    wav m/one.wav 30000 TITLE=One
    echo m/one.wav >trip.txt
    local signal
    for signal in HUP TERM INT; do
        rm -f "$HOME/$SESSION"
        # --foreground: the signal goes to the player only
        timeout --foreground -s "$signal" 1.5 "$VIBE_PLAYER" --no-interactive trip.txt >/dev/null 2>&1 </dev/null
        grep -q "^position [1-9]" "$HOME/$SESSION" || fail "not saved after SIG$signal"
    done
}

test_needs_something_to_play() {
    run "$VIBE_PLAYER"
    expect_rc 1
    expect_err_has "Please specify a playlist file, --stdin, or --file"
}

test_unreadable_single_file_is_an_error() {
    echo "not audio" >fake.mp3
    run "$VIBE_PLAYER" --file fake.mp3
    expect_rc 1
}

test_tags_with_control_characters_are_shown_safely() {
    wav evil.wav 600 TITLE=$'\e[2JCleared\e]0;title\a' ARTIST=Tester
    run --timeout 15 "$VIBE_PLAYER" --no-interactive --file evil.wav
    expect_rc 0
    # The player itself uses ESC [ ... m for colours and ESC [ K to clear the rest
    # of the line; nothing else may get through
    local others
    others=$(printf '%s' "$OUT" | sed -E 's/\x1B\[([0-9;]*m|K)//g' | grep -c $'\e' || true)
    expect_true "no terminal control sequences from tags" test "$others" -eq 0
    [[ "$(plain "$OUT")" == *"[2JCleared]0;title"* ]] || fail "title not shown"
}

test_keys_next_and_quit() {
    have_script || { echo "    (skipped: no script command)"; return; }
    make_tracks
    wav m/long.wav 20000 TITLE=Long
    printf '%s\n' "$PWD/m/long.wav" "$PWD/m/two.wav" "$PWD/m/long.wav" >keys.txt
    on_terminal n q -- keys.txt
    expect_rc 0
    [[ "$(plain "$OUT")" == *"Track  2/3"* ]] || fail "n did not move to the next track"
}

test_keys_pause_volume_and_seek() {
    have_script || { echo "    (skipped: no script command)"; return; }
    wav m/long.wav 30000 TITLE=Long
    on_terminal " " pause + pause f pause q -- --file m/long.wav
    expect_rc 0
    local text
    text="$(plain "$OUT")"
    [[ "$text" == *"[Paused ]"* ]] || fail "space did not pause"
    [[ "$text" == *"Vol: 30%"* ]] || fail "+ did not raise the volume"
    [[ "$text" == *"00:1"[0-9]"/00:30"* ]] || fail "f did not seek forward 10 s"
}

# Long titles in other scripts are cut by columns, not bytes: the line stays
# valid UTF-8 and the time sits in the same column as for an ASCII title
test_status_line_fits_non_ascii_titles() {
    have_script || { echo "    (skipped: no script command)"; return; }
    wav m/ascii.wav 3000 "TITLE=$(printf 'e%.0s' {1..40})" ARTIST=Zoe
    wav m/accents.wav 3000 "TITLE=$(printf '\xc3\xa9%.0s' {1..40})" ARTIST=$'Zo\xc3\xab'
    local name line prefix columns=()
    for name in ascii accents; do
        on_terminal pause q -- --file "m/$name.wav"
        expect_rc 0
        line="$(plain "$OUT" | grep -a 'Vol:' | tail -n 1)"
        printf '%s' "$line" | iconv -f UTF-8 -t UTF-8 >/dev/null 2>&1 \
            || fail "$name: the status line is not valid UTF-8: $line"
        prefix="${line%%|00:*}"
        columns+=("$(LC_ALL=C.UTF-8 bash -c 'printf %s "${#1}"' _ "$prefix")")
    done
    [[ "${columns[0]}" == "${columns[1]}" ]] \
        || fail "the time moved from column ${columns[0]} to ${columns[1]} with accented tags"
}

# A status line wider than the terminal would wrap and scroll the screen
test_status_line_fits_the_terminal() {
    have_script || { echo "    (skipped: no script command)"; return; }
    wav m/one.wav 9000 "TITLE=$(printf 'T%.0s' {1..40})" ARTIST=Somebody ALBUM=Something
    printf '%s\n' m/one.wav m/one.wav >two.txt
    local columns line
    for columns in 200 80 60 40 25; do
        TERMINAL_COLUMNS=$columns on_terminal q -- two.txt
        expect_rc 0
        line="$(plain "$OUT" | grep -a '^\[Playing\]' | tail -n 1)"
        [[ "$line" == *"00:0"[0-9]"/00:09"* ]] || fail "$columns columns: no time in: $line"
        (( ${#line} < columns )) || fail "$columns columns: the status line has ${#line}: $line"
    done
    TERMINAL_COLUMNS=80 on_terminal q -- two.txt
    [[ "$(plain "$OUT")" == *"Somebody"*"TTT..."*"Vol: 25%"*"Track  1/2"* ]] || fail "80 columns: a part is missing"
    TERMINAL_COLUMNS=200 on_terminal q -- two.txt
    [[ "$(plain "$OUT")" == *"Somebody"*"Something"*"TTT..."* ]] || fail "200 columns: a part is missing"
}

test_volume_steps_are_whole() {
    have_script || { echo "    (skipped: no script command)"; return; }
    wav m/long.wav 30000 TITLE=Long
    on_terminal "$(printf '+%.0s' {1..20})" pause pause ----- pause q -- --file m/long.wav
    expect_rc 0
    # The last value: 75% also shows on the way up
    [[ "$(plain "$OUT" | grep -a 'Vol:' | tail -n 1)" == *"Vol: 75%"* ]] || fail "100% less five steps is not 75%"
}

test_held_keys_do_not_pile_up() {
    have_script || { echo "    (skipped: no script command)"; return; }
    wav m/long.wav 30000 TITLE=Long
    # 60 keys at once: at one per update, q would take effect 6 seconds later
    on_terminal "$(printf '+-%.0s' {1..30})q" -- --file m/long.wav
    expect_rc 0
    [[ "$(plain "$OUT" | grep -a 'Vol:' | tail -n 1)" == *"|00:0"[0-3]"/"* ]] || fail "q waited for the other keys"
}

test_rejects_extra_arguments() {
    make_tracks
    run "$VIBE_PLAYER" list.txt other.txt
    expect_rc 1
    expect_err_has "Unexpected argument 'other.txt'"
}

test_arrow_keys_and_function_keys() {
    have_script || { echo "    (skipped: no script command)"; return; }
    wav m/long.wav 30000 TITLE=Long
    # Right arrow seeks; F5 (ESC [ 1 5 ~) must be ignored, not read as Esc + keys
    on_terminal $'\e[C' pause $'\e[15~' pause q -- --file m/long.wav
    expect_rc 0
    [[ "$(plain "$OUT")" == *"00:1"[0-9]"/00:30"* ]] || fail "right arrow did not seek"
}

test_terminal_is_restored_after_quitting() {
    have_script || { echo "    (skipped: no script command)"; return; }
    wav m/long.wav 20000 TITLE=Long
    on_terminal q -- --file m/long.wav
    expect_rc 0
    [[ "$STTY_AFTER" == *" icanon"* && "$STTY_AFTER" == *" echo"* ]] || fail "terminal left in raw mode"
}

test_ctrl_c_quits_and_restores_the_terminal() {
    have_script || { echo "    (skipped: no script command)"; return; }
    wav m/long.wav 20000 TITLE=Long
    on_terminal $'\x03' -- --file m/long.wav
    [[ "$STTY_AFTER" == *" icanon"* && "$STTY_AFTER" == *" echo"* ]] || fail "terminal left in raw mode"
}

test_logs_go_to_the_cache_folder() {
    make_tracks
    run --timeout 15 "$VIBE_PLAYER" --no-interactive --verbose --file m/one.wav
    expect_rc 0
    expect_true "log file" test -s "$HOME/.cache/vibe-player/vibe-player.log"
}

test_version_prints_project_version() {
    run "$VIBE_PLAYER" --version
    expect_rc 0
    expect_out_eq "vibe-player $PROJECT_VERSION"
}

test_settings_file() {
    make_tracks
    # Settings only tui-player has are fine
    settings "# usual" "volume = 40" "repeat = all" "theme = nord"
    # On repeat, it would go on until the time is up
    run --timeout 3 "$VIBE_PLAYER" --no-interactive list.txt
    expect_rc 124
    run "$VIBE_PLAYER" --no-interactive --repeat=false list.txt
    expect_rc 0
    if command -v script >/dev/null; then
        wav m/long.wav 30000 TITLE=Long
        on_terminal q -- --file m/long.wav
        [[ "$(plain "$OUT")" == *"Vol: 40%"* ]] || fail "the volume is not from the settings"
        on_terminal q -- --volume 70 --file m/long.wav
        [[ "$(plain "$OUT")" == *"Vol: 70%"* ]] || fail "--volume did not override the settings"
    fi
}

test_reports_mistakes_in_settings() {
    make_tracks
    local file="$HOME/.config/vibe-player/settings.conf"
    settings "volume = 40" "volum = 50"
    run "$VIBE_PLAYER" list.txt
    expect_rc 1
    expect_err_has "Error in $file: line 2: there is no setting 'volum'"
    run "$VIBE_PLAYER" --version
    expect_rc 0
    settings "volume = loud"
    run "$VIBE_PLAYER" list.txt
    expect_rc 1
    expect_err_has "Error: volume in $file must be a whole number from 0 to 100"
    settings "repeat = twice"
    run "$VIBE_PLAYER" list.txt
    expect_rc 1
    expect_err_has "Error: repeat in $file must be off, all or one"
    settings
    run "$VIBE_PLAYER" --volume 101 list.txt
    expect_rc 1
    expect_err_has "Error: --volume must be a whole number from 0 to 100"
}

run_tests "$@"
