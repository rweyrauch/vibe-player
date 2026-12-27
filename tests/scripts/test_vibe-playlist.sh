#!/usr/bin/env bash
# vibe-player
# tests/scripts/test_vibe-playlist.sh
#
# Command-line tests for vibe-playlist. Run by ctest, or by hand from the
# project folder:  bash tests/scripts/test_vibe-playlist.sh [name filter]
#
# Copyright (c) 2026 Rick Weyrauch
# SPDX-License-Identifier: MIT

source "$(dirname "$0")/lib.sh"

# A small tagged library under ./lib
make_library() {
    wav lib/jazz/so_what.wav 300 TITLE="So What" ARTIST="Miles Davis" ALBUM="Kind of Blue" GENRE=Jazz DATE=1959
    wav lib/jazz/take_five.wav 300 TITLE="Take Five" ARTIST="Dave Brubeck" GENRE=Jazz DATE=1959
    wav lib/rock/wild_side.wav 300 TITLE="Walk on the Wild Side" ARTIST="Lou Reed" GENRE=Rock DATE=1972
    wav lib/rock/romeo.wav 300 TITLE="Romeo Had Juliette" ARTIST="Lou Reed" GENRE=Rock DATE=1989
    wav lib/pop/bad_guy.wav 300 TITLE="Bad Guy" ARTIST="Billie Eilish" GENRE=Pop DATE=2019
    echo "not audio" >lib/notes.txt
    echo "not audio" >lib/rock/cover.jpg
}

test_help_lists_every_option() {
    run "$VIBE_PLAYLIST" --help
    expect_rc 0
    for option in --directory --file --library --prompt --like --refine --tui --for-player --theme --ai-backend --claude-model --chatgpt-model \
        --ai-model --ai-context-size --ai-threads --genre --artist --year --tracks --duration --max-per-artist --spread-artists --force-scan --verbose --version --shuffle --save --relative --help; do
        expect_out_has "$option"
    done
    expect_out_lacks "(default: claude) (default: claude)"
}

test_no_arguments_is_an_error() {
    run "$VIBE_PLAYLIST"
    expect_rc 1
    expect_err_has "Please specify --directory, --file, or --library with --prompt, --like, --genre, --artist or --year"
}

test_unknown_option_is_an_error() {
    run "$VIBE_PLAYLIST" --no-such-option
    expect_rc 1
    expect_err_has "Error parsing options"
}

test_directory_lists_audio_files_with_absolute_paths() {
    make_library
    run "$VIBE_PLAYLIST" --directory lib
    expect_rc 0
    expect_out_eq "$PWD/lib/jazz/so_what.wav
$PWD/lib/jazz/take_five.wav
$PWD/lib/pop/bad_guy.wav
$PWD/lib/rock/romeo.wav
$PWD/lib/rock/wild_side.wav"
    # Exactly one newline at the end, no blank line
    expect_true "output should end with a single newline" \
        bash -c '[[ "$(tail -c 1 "$1" | od -An -c | tr -d " ")" == "\\n" && "$(tail -c 2 "$1" | od -An -c | tr -d " ")" != "\\n\\n" ]]' _ "$WORK/.out"
}

test_relative_and_dotted_directories_give_the_same_paths() {
    make_library
    run "$VIBE_PLAYLIST" --directory "$PWD/lib"
    local absolute="$OUT"
    (cd lib/jazz && "$VIBE_PLAYLIST" --directory ../ >"$WORK/rel.txt" 2>/dev/null)
    expect_true "relative folder gives absolute paths" diff -q <(printf '%s\n' "$absolute") "$WORK/rel.txt"
}

test_missing_directory_is_an_error() {
    run "$VIBE_PLAYLIST" --directory nowhere
    expect_rc 1
    expect_err_has "Directory does not exist"
}

test_directory_without_audio_is_an_error() {
    mkdir empty
    echo text >empty/readme.txt
    run "$VIBE_PLAYLIST" --directory empty
    expect_rc 1
    expect_err_has "No audio files found"
}

test_single_file_positional_and_option() {
    wav one/song.wav 300 TITLE=Song
    run "$VIBE_PLAYLIST" one/song.wav
    expect_rc 0
    expect_out_eq "$PWD/one/song.wav"
    run "$VIBE_PLAYLIST" --file ./one/../one/song.wav
    expect_rc 0
    expect_out_eq "$PWD/one/song.wav"
}

test_unreadable_single_file_is_an_error() {
    echo "not audio" >fake.mp3
    run "$VIBE_PLAYLIST" fake.mp3
    expect_rc 1
    expect_err_has "Failed to extract metadata"
    run "$VIBE_PLAYLIST" --file missing.wav
    expect_rc 1
}

test_save_m3u_has_durations_and_names() {
    make_library
    run "$VIBE_PLAYLIST" --directory lib/jazz --save out.m3u
    expect_rc 0
    expect_out_eq ""
    expect_true "out.m3u written" test -f out.m3u
    expect_true "M3U header" bash -c 'head -1 out.m3u | grep -qx "#EXTM3U"'
    expect_file_has out.m3u "#EXTINF:0,Miles Davis - So What"
    expect_file_has out.m3u "$PWD/lib/jazz/take_five.wav"
}

test_save_other_names_writes_plain_text() {
    make_library
    run "$VIBE_PLAYLIST" --directory lib/pop --save out.json
    expect_rc 0
    expect_true "plain text" bash -c "[[ \"\$(cat out.json)\" == \"$PWD/lib/pop/bad_guy.wav\" ]]"
}

test_save_m3u_says_how_it_was_made() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --prompt $'miles\ndavis' --ai-backend keyword --save out.m3u
    expect_rc 0
    expect_true "wrong start: $(cat out.m3u)" test "$(head -3 out.m3u)" = "#EXTM3U
# Prompt: miles davis
# Reason: Matched: artist:davis, artist:miles"
    run "$VIBE_PLAYLIST" --library lib --like lib/jazz/so_what.wav --prompt jazz --ai-backend keyword --save like.m3u
    expect_rc 0
    expect_true "wrong start: $(cat like.m3u)" test "$(head -4 like.m3u)" = "#EXTM3U
# Prompt: Songs like So What by Miles Davis
# Prompt: jazz
# Reason: The song to find more like"

    # Not in plain text, nor without a prompt
    run "$VIBE_PLAYLIST" --library lib --prompt miles --ai-backend keyword --save out.txt
    expect_true "comments in plain text" bash -c '! grep -q "^#" out.txt'
    run "$VIBE_PLAYLIST" --library lib --prompt miles --ai-backend keyword
    expect_out_lacks "#"
    run "$VIBE_PLAYLIST" --directory lib --save all.m3u
    expect_true "comments without a prompt" bash -c '! grep -q "^# " all.m3u'
}

test_save_relative_paths() {
    make_library
    run "$VIBE_PLAYLIST" --directory lib/jazz --save lib/jazz.m3u --relative
    expect_rc 0
    expect_true "paths start from the playlist's folder" grep -qx "jazz/take_five.wav" lib/jazz.m3u
    mkdir lists
    run "$VIBE_PLAYLIST" --directory lib/pop --save lists/pop.txt --relative
    expect_rc 0
    expect_true "wrong path: $(cat lists/pop.txt)" test "$(cat lists/pop.txt)" = "../lib/pop/bad_guy.wav"

    # The playlist still works after moving everything
    mkdir moved
    mv lib lists moved
    expect_true "the path no longer leads to the track" test -f "moved/lists/$(cat moved/lists/pop.txt)"

    run "$VIBE_PLAYLIST" --directory moved/lib --relative
    expect_rc 1
    expect_err_has "--relative needs --save"
}

test_save_errors_are_reported() {
    make_library
    run "$VIBE_PLAYLIST" --directory lib --save no/such/folder/out.m3u
    expect_rc 1
    expect_err_has "Could not open file for writing"
    if [[ -w /dev/full ]]; then
        run "$VIBE_PLAYLIST" --directory lib --save /dev/full
        expect_rc 1
        expect_err_has "Could not write"
    fi
}

test_shuffle_keeps_the_same_tracks() {
    make_library
    run "$VIBE_PLAYLIST" --directory lib
    local sorted="$OUT"
    run "$VIBE_PLAYLIST" --directory lib --shuffle
    expect_rc 0
    expect_true "same tracks after shuffling" \
        diff -q <(printf '%s\n' "$sorted" | sort) <(printf '%s\n' "$OUT" | sort)
}

test_keyword_backend_picks_matching_tracks() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --prompt "lou reed" --ai-backend keyword
    expect_rc 0
    expect_out_eq "$PWD/lib/rock/romeo.wav
$PWD/lib/rock/wild_side.wav"
    run "$VIBE_PLAYLIST" --library lib --prompt "some jazz from the 50s" --ai-backend keyword
    expect_rc 0
    expect_out_has "so_what.wav"
    expect_out_has "take_five.wav"
    expect_out_lacks "bad_guy.wav"
}

test_like_finds_similar_songs() {
    make_library
    # The song comes first, then the only other one in its genre
    run "$VIBE_PLAYLIST" --library lib --like lib/jazz/so_what.wav --ai-backend keyword
    expect_rc 0
    expect_out_eq "$PWD/lib/jazz/so_what.wav
$PWD/lib/jazz/take_five.wav"

    # It doesn't have to be in the library, and stays first when shuffled
    wav new.wav 300 TITLE=New ARTIST=Someone GENRE=Rock DATE=1980
    run "$VIBE_PLAYLIST" --library lib --like new.wav --ai-backend keyword --shuffle
    expect_rc 0
    [[ "$(head -1 <<<"$OUT")" == "$PWD/new.wav" ]] || fail "the song is not first"
    expect_out_has "romeo.wav"
    expect_out_has "wild_side.wav"
    expect_out_lacks "bad_guy.wav"

    # Through a symbolic link it is still the same song
    ln -s lib/jazz lib-link
    run "$VIBE_PLAYLIST" --library lib --like lib-link/so_what.wav --ai-backend keyword
    expect_rc 0
    [[ "$(grep -c so_what <<<"$OUT")" == 1 ]] || fail "the song is in the playlist twice"
}

test_like_errors() {
    make_library
    run "$VIBE_PLAYLIST" --like lib/jazz/so_what.wav
    expect_rc 1
    expect_err_has "--library required with --like"
    run "$VIBE_PLAYLIST" --library lib --like missing.wav --ai-backend keyword
    expect_rc 1
    expect_err_has "Failed to extract metadata"
    run "$VIBE_PLAYLIST" --library lib --like lib/jazz/so_what.wav --file lib/pop/bad_guy.wav
    expect_rc 1
    expect_err_has "--like can't be used with"
    run "$VIBE_PLAYLIST" --library lib --like lib/pop/bad_guy.wav --ai-backend keyword
    expect_rc 1
    expect_err_has "No tracks with a similar genre"
    wav plain.wav 300
    run "$VIBE_PLAYLIST" --library lib --like plain.wav --ai-backend keyword
    expect_rc 1
    expect_err_has "has no artist or genre tag"
}

test_refine_errors() {
    make_library
    printf 'lib/jazz/so_what.wav\nlib/rock/romeo.wav\n' >old.m3u
    run "$VIBE_PLAYLIST" --library lib --refine old.m3u
    expect_rc 1
    expect_err_has "--refine needs --prompt"
    run "$VIBE_PLAYLIST" --refine old.m3u --prompt "but slower"
    expect_rc 1
    expect_err_has "--library required with"
    for other in "--like lib/jazz/so_what.wav" "--file lib/jazz/so_what.wav" "--directory lib"; do
        # shellcheck disable=SC2086 # an option and its value
        run "$VIBE_PLAYLIST" --library lib --refine old.m3u --prompt "but slower" $other
        expect_rc 1
        expect_err_has "--refine can't be used with"
    done
    run "$VIBE_PLAYLIST" --library lib --refine missing.m3u --prompt "but slower" --ai-backend keyword
    expect_rc 1
    expect_err_has "Could not open playlist file"
    run "$VIBE_PLAYLIST" --library lib --refine old.m3u --prompt "but slower" --genre polka --ai-backend keyword
    expect_rc 1
    expect_err_has "No tracks in the playlist match"
    # Words to search for don't say what to change
    run "$VIBE_PLAYLIST" --library lib --refine old.m3u --prompt "but slower" --ai-backend keyword
    expect_rc 1
    expect_out_eq ""
    expect_err_has "The keyword backend can't change a playlist"
}

# Types keys into the chat on a terminal and leaves what it drew in OUT
chat() {
    local keys="$1"
    shift
    # As for tui-player, see there
    ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}use_sigaltstack=0" READY_TEXT=vibe-playlist \
        run --timeout 25 python3 "$SCRIPTS_DIR/run_on_terminal.py" 100 30 "$keys" -- \
        "$VIBE_PLAYLIST" --tui --library lib --ai-backend keyword "$@"
}

test_tui_errors() {
    make_library
    run "$VIBE_PLAYLIST" --tui
    expect_rc 1
    expect_err_has "--library required with --tui"
    run "$VIBE_PLAYLIST" --tui --library lib --ai-backend keyword
    expect_rc 1
    expect_err_has "--tui needs a terminal"
    run "$VIBE_PLAYLIST" --tui --library lib --like lib/jazz/so_what.wav
    expect_rc 1
    expect_err_has "--tui can't be used with"
    run "$VIBE_PLAYLIST" --tui --library lib --theme plaid
    expect_rc 1
    expect_err_has "--theme must be terminal, dark, light, nord, gruvbox or solarized-light"
    run "$VIBE_PLAYLIST" --library lib --prompt jazz --for-player answer
    expect_rc 1
    expect_err_has "--for-player only works with --tui"
    run "$VIBE_PLAYLIST" --library lib --prompt jazz --theme nord
    expect_rc 1
    expect_err_has "--theme only works with --tui"
    settings "theme = plaid"
    run "$VIBE_PLAYLIST" --tui --library lib
    expect_rc 1
    expect_err_has "settings.conf must be terminal"
}

test_tui_makes_and_saves_a_playlist() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_library
    # The second message replaces the playlist, and is saved to the file from --save
    chat 'lou reed<pause>\r<pause>/save<pause>\r<pause>/quit<pause>\r' --prompt jazz --save out.txt
    expect_rc 0
    expect_out_has "So What"
    expect_out_lacks "Estimated cost"
    expect_true "the playlist is wrong: $(cat out.txt)" \
        test "$(cat out.txt)" = "$PWD/lib/rock/romeo.wav
$PWD/lib/rock/wild_side.wav"
}

test_tui_does_not_send_pasted_line_breaks() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_library
    chat 'lou\rreed\r'
    expect_rc 0
    expect_out_lacks "Made a playlist"
    RESIZE_ROWS=28 chat 'lou\rreed\r'
    expect_out_has "lou reed"
}

test_tui_remembers_what_was_typed() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_library
    # The answer to the question isn't kept
    chat 'jazz<pause>\r<pause>lou reed<pause>\r<pause>/quit<pause>\r<pause>yes<pause>\r'
    expect_rc 0
    local history="$HOME/.local/state/vibe-playlist/history"
    expect_true "the history is wrong: $(cat "$history")" test "$(cat "$history")" = "jazz
lou reed
/quit"
    expect_true "others can read the history" test "$(stat -c %a "$history")" = 600
    chat '\x1b[A\x1b[A<pause>\r<pause>/save out.txt<pause>\r'
    expect_rc 0
    expect_true "the wrong message came back: $(cat out.txt)" \
        test "$(cat out.txt)" = "$PWD/lib/rock/romeo.wav
$PWD/lib/rock/wild_side.wav"
}

test_tui_edits_the_playlist() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_library
    # Removes the first track, moves the next one down, undoes and redoes that
    chat '\t<pause>dJu\x12<pause>\t<pause>/save out.txt<pause>\r' --prompt "jazz rock"
    expect_rc 0
    expect_true "the playlist is wrong: $(cat out.txt)" \
        test "$(cat out.txt)" = "$PWD/lib/rock/romeo.wav
$PWD/lib/jazz/take_five.wav
$PWD/lib/rock/wild_side.wav"
}

test_settings_have_the_library_and_backend() {
    make_library
    mv lib "$HOME/Music"
    run "$VIBE_PLAYLIST" --prompt jazz
    expect_rc 1
    expect_err_has "--library required with --prompt, or a line such as library = ~/Music in $HOME/.config"
    settings "library = ~/Music" "ai-backend = keyword"
    run "$VIBE_PLAYLIST" --prompt jazz
    expect_rc 0
    expect_out_has "$HOME/Music/jazz/take_five.wav"
    run "$VIBE_PLAYLIST" --genre jazz
    expect_rc 0
    expect_out_has "$HOME/Music/jazz/take_five.wav"
    # The command line goes first
    run "$VIBE_PLAYLIST" --prompt jazz --ai-backend crayon
    expect_rc 1
    expect_err_has "Invalid AI backend 'crayon'"
    mkdir empty
    run "$VIBE_PLAYLIST" --prompt jazz --library empty
    expect_rc 1
    expect_err_has "No audio files found"
    settings "libary = ~/Music"
    run "$VIBE_PLAYLIST" --prompt jazz
    expect_rc 1
    expect_err_has "there is no setting 'libary'"
}

test_tui_plays_the_playlist_and_comes_back() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_library
    mkdir bin
    # shellcheck disable=SC2016 # for the script
    printf '#!/bin/sh\ncp "$1" played.m3u\necho "Error: silence" >&2\nexit 1\n' >bin/tui-player
    chmod +x bin/tui-player
    PATH="$PWD/bin:$PATH" chat '/play<pause>\r<pause><pause>/save out.m3u<pause>\r' --prompt jazz
    expect_rc 0
    expect_file_has played.m3u take_five.wav
    expect_file_has out.m3u take_five.wav
    expect_out_has "silence"

    # Ctrl-C in the player only ends the player
    printf '#!/bin/sh\nexec sleep 10\n' >bin/tui-player
    PATH="$PWD/bin:$PATH" chat '/play<pause>\r<pause><pause>\x03<pause><pause>/save after.m3u<pause>\r' --prompt jazz
    expect_file_has after.m3u take_five.wav
}

test_tui_ends_on_signals() {
    command -v python3 >/dev/null || { echo "    (skipped: no python3)"; return; }
    make_library
    END_SIGNAL=TERM chat 'x' --prompt jazz
    expect_rc 0
    # Ctrl-C asks first, as the playlist isn't saved
    END_SIGNAL=INT chat 'x' --prompt jazz
    expect_rc 4
    END_SIGNAL=INT chat 'x'
    expect_rc 0
}

test_filters_pick_tracks_without_ai() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --genre rock
    expect_rc 0
    expect_out_eq "$PWD/lib/rock/romeo.wav
$PWD/lib/rock/wild_side.wav"
    expect_err_has "2 of 5 tracks match"
    run "$VIBE_PLAYLIST" --library lib --genre rock --year 1970-1979
    expect_rc 0
    expect_out_eq "$PWD/lib/rock/wild_side.wav"
    # Several of one kind: any of them
    run "$VIBE_PLAYLIST" --library lib --artist "miles davis" --artist "billie eilish"
    expect_rc 0
    expect_out_eq "$PWD/lib/jazz/so_what.wav
$PWD/lib/pop/bad_guy.wav"
    run "$VIBE_PLAYLIST" --library lib --year 1950s --year 2010-
    expect_out_eq "$PWD/lib/jazz/so_what.wav
$PWD/lib/jazz/take_five.wav
$PWD/lib/pop/bad_guy.wav"
    run "$VIBE_PLAYLIST" --library lib --year=-1959
    expect_out_eq "$PWD/lib/jazz/so_what.wav
$PWD/lib/jazz/take_five.wav"
    # With a comma in the name, with a folder, and with a length
    wav lib/soul/september.wav 300 TITLE=September ARTIST="Earth, Wind & Fire" GENRE=Soul DATE=1978
    run "$VIBE_PLAYLIST" --library lib --artist "Earth, Wind & Fire"
    expect_out_eq "$PWD/lib/soul/september.wav"
    run "$VIBE_PLAYLIST" --directory lib --genre jazz --tracks 1
    expect_out_eq "$PWD/lib/jazz/so_what.wav"
}

test_filters_narrow_what_a_backend_sees() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --prompt "lou reed" --year 1980s --ai-backend keyword --tracks 2
    expect_rc 0
    # Tracks added to reach the length have to pass the filter too
    expect_out_eq "$PWD/lib/rock/romeo.wav"
    expect_err_has "Not enough tracks"
    # The song to find more like doesn't have to pass it
    run "$VIBE_PLAYLIST" --library lib --like lib/rock/romeo.wav --year 1970s --ai-backend keyword
    expect_rc 0
    expect_out_eq "$PWD/lib/rock/romeo.wav
$PWD/lib/rock/wild_side.wav"
}

test_filter_errors() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --genre polka
    expect_rc 1
    expect_err_has "No tracks match"
    run "$VIBE_PLAYLIST" --library lib --year 85
    expect_rc 1
    expect_err_has "--year must be"
    run "$VIBE_PLAYLIST" --library lib --artist "?"
    expect_rc 1
    expect_err_has "--artist needs a name"
    run "$VIBE_PLAYLIST" lib/pop/bad_guy.wav --genre pop
    expect_rc 1
    expect_err_has "can't be used with a single file"
    run "$VIBE_PLAYLIST" --library lib
    expect_rc 1
    expect_err_has "Please specify"
}

test_tracks_sets_the_number_of_tracks() {
    make_library
    # Fewer than match
    run "$VIBE_PLAYLIST" --library lib --prompt "lou reed" --ai-backend keyword --tracks 1
    expect_rc 0
    expect_out_eq "$PWD/lib/rock/romeo.wav"
    expect_err_has "Playlist: 1 track, "
    # More than match: the rest are similar ones
    wav lib/rock/heroes.wav 300 TITLE=Heroes ARTIST="David Bowie" GENRE=Rock DATE=1977
    run "$VIBE_PLAYLIST" --library lib --prompt "lou reed" --ai-backend keyword --tracks 3
    expect_rc 0
    expect_out_eq "$PWD/lib/rock/romeo.wav
$PWD/lib/rock/wild_side.wav
$PWD/lib/rock/heroes.wav"
    expect_err_has "Added 1 similar track to"
    # More than there are
    run "$VIBE_PLAYLIST" --library lib --prompt "lou reed" --ai-backend keyword --tracks 9
    expect_rc 0
    [[ "$(wc -l <<<"$OUT")" == 3 ]] || fail "expected 3 tracks"
    expect_err_has "Not enough tracks"
    # The song given with --like counts too
    run "$VIBE_PLAYLIST" --library lib --like lib/rock/heroes.wav --ai-backend keyword --tracks 2 --shuffle
    expect_rc 0
    [[ "$(wc -l <<<"$OUT")" == 2 && "$(head -1 <<<"$OUT")" == *heroes.wav ]] || fail "expected heroes.wav and another"
    # Without AI
    run "$VIBE_PLAYLIST" --directory lib --tracks 2
    expect_rc 0
    expect_out_eq "$PWD/lib/jazz/so_what.wav
$PWD/lib/jazz/take_five.wav"
}

test_duration_sets_the_playing_time() {
    local i
    for i in 1 2 3 4 5 6; do wav m/$i.wav 25000 TITLE=$i ARTIST=A$i GENRE=Rock; done
    run "$VIBE_PLAYLIST" --directory m --duration 1
    expect_rc 0
    [[ "$(wc -l <<<"$OUT")" == 2 ]] || fail "expected 2 tracks" # 50 s is closer than 75
    expect_err_has "Playlist: 2 tracks, 50 s"
    run "$VIBE_PLAYLIST" --library m --prompt rock --ai-backend keyword --duration 2m
    expect_rc 0
    [[ "$(wc -l <<<"$OUT")" == 5 ]] || fail "expected 5 tracks" # 125 s
    run "$VIBE_PLAYLIST" --directory m --duration 1h
    expect_rc 0
    expect_err_has "Not enough tracks"
    rm m/*
    wav m/long.wav 130000
    run "$VIBE_PLAYLIST" --directory m --duration 1
    expect_rc 1
    expect_err_has "No tracks fit in 1 min"
}

test_variety_rules() {
    local i
    for i in 1 2 3 4; do wav m/a$i.wav 300 TITLE=A$i ARTIST="The Band" GENRE=Rock; done
    for i in 1 2; do wav m/b$i.wav 300 TITLE=B$i ARTIST=Other GENRE=Rock; done
    # With a backend, a folder and filters
    run "$VIBE_PLAYLIST" --library m --prompt rock --ai-backend keyword --max-per-artist 1
    expect_rc 0
    expect_out_eq "$PWD/m/a1.wav
$PWD/m/b1.wav"
    run "$VIBE_PLAYLIST" --directory m --max-per-artist 2 --spread-artists
    expect_rc 0
    expect_out_eq "$PWD/m/a1.wav
$PWD/m/b1.wav
$PWD/m/a2.wav
$PWD/m/b2.wav"
    expect_err_has "Left out 2 tracks"
    run "$VIBE_PLAYLIST" --library m --genre rock --max-per-artist 3 --tracks 4
    expect_rc 0
    expect_out_eq "$PWD/m/a1.wav
$PWD/m/a2.wav
$PWD/m/a3.wav
$PWD/m/b1.wav"
    # Tracks added to reach the length keep to the limit too
    run "$VIBE_PLAYLIST" --library m --prompt other --ai-backend keyword --max-per-artist 2 --tracks 6
    expect_rc 0
    [[ "$(grep -c /a <<<"$OUT")" == 2 && "$(grep -c /b <<<"$OUT")" == 2 ]] || fail "expected two by each"
    expect_err_has "Not enough tracks"
    # The song given with --like stays first and counts
    run "$VIBE_PLAYLIST" --library m --like m/a4.wav --ai-backend keyword --max-per-artist 2 --spread-artists --shuffle
    expect_rc 0
    [[ "$(head -1 <<<"$OUT")" == */a4.wav && "$(sed -n 2p <<<"$OUT")" == */b?.wav ]] || fail "wrong order"
    [[ "$(grep -c /a <<<"$OUT")" == 2 ]] || fail "expected two by The Band"
    # As well as it goes
    rm m/b2.wav
    run "$VIBE_PLAYLIST" --directory m --spread-artists
    expect_rc 0
    [[ "$(wc -l <<<"$OUT")" == 5 ]] || fail "tracks are missing"
    expect_err_has "Too many tracks by one artist"
    run "$VIBE_PLAYLIST" --directory m --max-per-artist 0
    expect_rc 1
    expect_err_has "--max-per-artist must be"
}

test_length_errors() {
    make_library
    run "$VIBE_PLAYLIST" --directory lib --tracks 2 --duration 10
    expect_rc 1
    expect_err_has "not both"
    run "$VIBE_PLAYLIST" --directory lib --tracks none
    expect_rc 1
    expect_err_has "--tracks must be a number"
    run "$VIBE_PLAYLIST" --directory lib --duration 1:30
    expect_rc 1
    expect_err_has "--duration must be"
    run "$VIBE_PLAYLIST" lib/pop/bad_guy.wav --tracks 2
    expect_rc 1
    expect_err_has "can't be used with a single file"
}

test_keyword_backend_without_matches_is_an_error() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --prompt "polka" --ai-backend keyword
    expect_rc 1
    expect_err_has "No tracks matched"
    run "$VIBE_PLAYLIST" --library lib --prompt "the of a" --ai-backend keyword
    expect_rc 1
    expect_err_has "No keywords found"
}

test_library_cache_is_created_once_and_refreshed() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --prompt "pop" --ai-backend keyword
    expect_rc 0
    local caches=("$HOME"/.cache/vibe-player/metadata_*.json)
    expect_true "one cache file" test "${#caches[@]}" -eq 1 -a -f "${caches[0]}"
    # Other spellings of the same folder use the same cache
    run "$VIBE_PLAYLIST" --library "$PWD/lib/" --prompt "pop" --ai-backend keyword
    run "$VIBE_PLAYLIST" --library ./lib/../lib --prompt "pop" --ai-backend keyword
    caches=("$HOME"/.cache/vibe-player/metadata_*.json)
    expect_true "still one cache file" test "${#caches[@]}" -eq 1
    # A new track is found on the next run
    sleep 0.05
    wav lib/pop/new_song.wav 300 TITLE="Fresh" ARTIST="New Artist" GENRE=Pop DATE=2024
    run "$VIBE_PLAYLIST" --library lib --prompt "pop" --ai-backend keyword
    expect_rc 0
    expect_out_has "new_song.wav"
    # And a changed tag is read again
    sleep 0.05
    wav lib/pop/new_song.wav 300 TITLE="Fresh" ARTIST="New Artist" GENRE=Polka DATE=2024
    run "$VIBE_PLAYLIST" --library lib --prompt "pop" --ai-backend keyword
    expect_out_lacks "new_song.wav"
}

test_damaged_cache_is_rebuilt() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --prompt "pop" --ai-backend keyword
    local cache=("$HOME"/.cache/vibe-player/metadata_*.json)
    printf '{ "version": 3, "library_path": "%s", "tracks": [{"filename": "x"}, 42, "y"] ' "$PWD/lib" >"${cache[0]}"
    run "$VIBE_PLAYLIST" --library lib --prompt "pop" --ai-backend keyword
    expect_rc 0
    expect_out_has "bad_guy.wav"
}

test_force_scan_ignores_the_cache() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --prompt "pop" --ai-backend keyword
    run "$VIBE_PLAYLIST" --library lib --prompt "pop" --ai-backend keyword --force-scan
    expect_rc 0
    expect_out_has "bad_guy.wav"
}

test_prompt_needs_a_library() {
    run "$VIBE_PLAYLIST" --prompt "jazz" --ai-backend keyword
    expect_rc 1
    expect_err_has "--library required with --prompt"
}

test_missing_library_is_an_error() {
    run "$VIBE_PLAYLIST" --library nowhere --prompt "jazz" --ai-backend keyword
    expect_rc 1
    expect_err_has "Directory does not exist"
}

test_unknown_backend_is_an_error() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --prompt "jazz" --ai-backend magic
    expect_rc 1
    expect_err_has "Invalid AI backend 'magic'"
}

test_cloud_backends_need_api_keys() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --prompt "jazz"
    expect_rc 1
    expect_err_has "ANTHROPIC_API_KEY"
    run "$VIBE_PLAYLIST" --library lib --prompt "jazz" --ai-backend chatgpt
    expect_rc 1
    expect_err_has "OPENAI_API_KEY"
    ANTHROPIC_API_KEY="" run "$VIBE_PLAYLIST" --library lib --prompt "jazz"
    expect_rc 1
}

test_llamacpp_options_are_checked() {
    make_library
    run "$VIBE_PLAYLIST" --library lib --prompt "jazz" --ai-backend llamacpp
    expect_rc 1
    expect_err_has "--ai-model required"
    run "$VIBE_PLAYLIST" --library lib --prompt "jazz" --ai-backend llamacpp --ai-model missing.gguf
    expect_rc 1
    expect_err_has "Model file not found"
    echo "not a model" >fake.gguf
    for bad in "--ai-threads 0" "--ai-threads -2" "--ai-context-size 0" "--ai-context-size -1"; do
        # shellcheck disable=SC2086
        run "$VIBE_PLAYLIST" --library lib --prompt "jazz" --ai-backend llamacpp --ai-model fake.gguf $bad
        expect_rc 1
        expect_err_has "must be a positive number"
    done
    run "$VIBE_PLAYLIST" --library lib --prompt "jazz" --ai-backend llamacpp --ai-model fake.gguf
    expect_rc 1
    expect_err_has "Failed to load model"
    # llama.cpp's own loading chatter stays out of the terminal
    local lines
    lines=$(printf '%s\n' "$ERR" | wc -l)
    expect_true "few stderr lines (got $lines)" test "$lines" -lt 12
}

test_non_numeric_option_values_are_errors() {
    run "$VIBE_PLAYLIST" --directory . --ai-threads lots
    expect_rc 1
    expect_err_has "Error parsing options"
}

test_tags_with_control_characters_are_cleaned() {
    wav evil/track.wav 300 TITLE=$'Bad\e]0;owned\aTitle' ARTIST=$'Line\nBreak'
    run "$VIBE_PLAYLIST" --directory evil --save out.m3u
    expect_rc 0
    expect_true "no escape character in the playlist" bash -c '! grep -q $'"'"'\e'"'"' out.m3u'
    expect_file_has out.m3u "#EXTINF:0,Line Break - Bad]0;ownedTitle"
}

test_non_utf8_file_names_keep_their_bytes() {
    mkdir names
    wav "names/caf$(printf '\xe9').wav" 300
    run "$VIBE_PLAYLIST" --directory names
    expect_rc 0
    expect_true "raw bytes preserved" bash -c "printf '%s' \"\$1\" | grep -q \$'caf\\xe9.wav'" _ "$OUT"
    # And the library cache can be written with such a name in it
    run "$VIBE_PLAYLIST" --library names --prompt "caf" --ai-backend keyword
    local caches=("$HOME"/.cache/vibe-player/metadata_*.json)
    expect_true "cache written" test -f "${caches[0]}"
}

test_file_names_with_line_breaks_are_left_out() {
    mkdir odd
    wav odd/normal.wav 300
    wav "odd/two"$'\n'"lines.wav" 300
    run "$VIBE_PLAYLIST" --directory odd
    expect_rc 0
    expect_out_eq "$PWD/odd/normal.wav"
    expect_err_has "line break"
}

test_logs_go_to_the_cache_folder() {
    make_library
    run "$VIBE_PLAYLIST" --directory lib --verbose
    expect_rc 0
    expect_true "log file" test -s "$HOME/.cache/vibe-playlist/vibe-playlist.log"
}

test_rejects_extra_arguments() {
    wav m/one.wav 200 TITLE=One
    run "$VIBE_PLAYLIST" m/one.wav m/two.wav
    expect_rc 1
    expect_err_has "Unexpected argument 'm/two.wav'"
    expect_out_eq ""
    run "$VIBE_PLAYLIST" --file m/one.wav m/one.wav
    expect_rc 1
    expect_err_has "not both"
}

test_reports_a_failed_write_to_stdout() {
    [[ -w /dev/full ]] || { echo "    (skipped: no /dev/full)"; return; }
    wav m/one.wav 200 TITLE=One
    "$VIBE_PLAYLIST" --directory m >/dev/full 2>err.txt
    RC=$?
    expect_rc 1
    grep -q "Could not write the playlist" err.txt || fail "no error message"
}

test_save_format_ignores_the_case_of_the_extension() {
    wav m/one.wav 200 TITLE=One
    run "$VIBE_PLAYLIST" --directory m --save LIST.M3U
    expect_rc 0
    [[ "$(head -n 1 LIST.M3U)" == "#EXTM3U" ]] || fail "LIST.M3U is not in M3U format"
}

test_prompt_with_invalid_utf8() {
    wav m/one.wav 200 TITLE=One GENRE=Jazz
    # Not through run: some versions of timeout refuse such arguments
    "$VIBE_PLAYLIST" --library m --ai-backend keyword --verbose --prompt $'caf\xe9 jazz' >out.txt 2>&1
    RC=$?
    expect_rc 0
    [[ "$(iconv -f UTF-8 -t UTF-8 "$HOME/.cache/vibe-playlist/vibe-playlist.log" 2>&1)" == *"'caf jazz'"* ]] \
        || fail "the prompt was not cleaned"
}

test_version_prints_project_version() {
    run "$VIBE_PLAYLIST" --version
    expect_rc 0
    expect_out_eq "vibe-playlist $PROJECT_VERSION"
}

run_tests "$@"
