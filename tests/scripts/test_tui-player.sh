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
    for option in --file --stdin --repeat --lyrics --lyrics-layout --blitter --verbose --version --help; do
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

test_version_prints_project_version() {
    run "$TUI_PLAYER" --version
    expect_rc 0
    expect_out_eq "tui-player $PROJECT_VERSION"
}

run_tests "$@"
