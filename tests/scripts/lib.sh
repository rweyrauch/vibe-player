# vibe-player
# tests/scripts/lib.sh
#
# Helpers for the command-line test scripts. Each script sources this file,
# defines functions named test_*, and ends with run_tests.
#
# Programs come from the environment (ctest sets them); unset, they are looked
# up in ./build:
#   VIBE_PLAYLIST, VIBE_PLAYER, TUI_PLAYER, MAKE_TEST_MEDIA
#
# Copyright (c) 2026 Rick Weyrauch
# SPDX-License-Identifier: MIT

set -u

BUILD_DIR="${BUILD_DIR:-build}"
SCRIPTS_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
VIBE_PLAYLIST="${VIBE_PLAYLIST:-$BUILD_DIR/list/vibe-playlist}"
VIBE_PLAYER="${VIBE_PLAYER:-$BUILD_DIR/player/vibe-player}"
TUI_PLAYER="${TUI_PLAYER:-$BUILD_DIR/tui_player/tui-player}"
MAKE_TEST_MEDIA="${MAKE_TEST_MEDIA:-$BUILD_DIR/tests/make-test-media}"

# The version --version should print, from project() in the top CMakeLists.txt
PROJECT_VERSION="$(sed -n 's/^project(vibe-player VERSION \([0-9.]*\).*/\1/p' \
    "$(dirname "${BASH_SOURCE[0]}")/../../CMakeLists.txt")"

for program in "$VIBE_PLAYLIST" "$VIBE_PLAYER" "$TUI_PLAYER" "$MAKE_TEST_MEDIA"; do
    if [[ ! -x "$program" ]]; then
        echo "Missing program: $program (build first, or set the variables listed in lib.sh)" >&2
        exit 2
    fi
done

# Every test runs in a fresh folder with its own HOME, so caches and logs
# never touch the real ones and tests can't affect each other
TEST_ROOT="$(mktemp -d "${TMPDIR:-/tmp}/vibe-player-cli.XXXXXX")"
trap 'chmod -R u+rwx "$TEST_ROOT" 2>/dev/null; rm -rf "$TEST_ROOT"' EXIT
# API keys must never leak into tests
unset ANTHROPIC_API_KEY OPENAI_API_KEY

PASSED=0
FAILED=0
FAILED_NAMES=()
CURRENT_FAILED=0

# Runs a command, saving its output and exit status for the checks below:
#   run [--stdin FILE] [--timeout SECONDS] command args...
# sets OUT (stdout), ERR (stderr) and RC (exit status; 124 if it timed out)
run() {
    local stdin=/dev/null limit=20
    while [[ $# -gt 0 ]]; do
        case "$1" in
            --stdin) stdin="$2"; shift 2 ;;
            --timeout) limit="$2"; shift 2 ;;
            *) break ;;
        esac
    done
    timeout --kill-after=5 "$limit" "$@" <"$stdin" >"$WORK/.out" 2>"$WORK/.err"
    RC=$?
    OUT="$(cat "$WORK/.out")"
    ERR="$(cat "$WORK/.err")"
}

fail() {
    echo "    FAIL: $*" >&2
    CURRENT_FAILED=1
}

show_output() {
    echo "    --- exit status: $RC" >&2
    echo "    --- stdout:" >&2
    printf '%s\n' "$OUT" | head -20 | sed 's/^/    | /' >&2
    echo "    --- stderr:" >&2
    printf '%s\n' "$ERR" | head -20 | sed 's/^/    | /' >&2
}

expect_rc() {
    if [[ "$RC" != "$1" ]]; then
        fail "expected exit status $1, got $RC"
        show_output
    fi
}

# expect_out_eq EXPECTED: stdout is exactly EXPECTED
expect_out_eq() {
    if [[ "$OUT" != "$1" ]]; then
        fail "stdout differs"
        diff <(printf '%s\n' "$1") <(printf '%s\n' "$OUT") | sed 's/^/    /' >&2
    fi
}

expect_out_has() {
    if [[ "$OUT" != *"$1"* ]]; then
        fail "stdout lacks: $1"
        show_output
    fi
}

expect_out_lacks() {
    if [[ "$OUT" == *"$1"* ]]; then
        fail "stdout should not contain: $1"
        show_output
    fi
}

expect_err_has() {
    if [[ "$ERR" != *"$1"* ]]; then
        fail "stderr lacks: $1"
        show_output
    fi
}

expect_err_lacks() {
    if [[ "$ERR" == *"$1"* ]]; then
        fail "stderr should not contain: $1"
        show_output
    fi
}

# expect_file_has FILE TEXT
expect_file_has() {
    if [[ ! -f "$1" ]] || ! grep -qF -- "$2" "$1"; then
        fail "$1 lacks: $2"
    fi
}

expect_true() {
    local description="$1"
    shift
    if ! "$@"; then
        fail "$description"
    fi
}

# The players' settings file, with these lines: settings LINE...
settings() {
    mkdir -p "$HOME/.config/vibe-player"
    printf '%s\n' "$@" >"$HOME/.config/vibe-player/settings.conf"
}

# Silent tagged WAV files: wav PATH DURATION_MS [TAG=VALUE ...]
wav() {
    mkdir -p "$(dirname "$1")"
    "$MAKE_TEST_MEDIA" "$@" || { echo "make-test-media failed for $1" >&2; exit 2; }
}

# The output with terminal control sequences removed and \r turned into new
# lines, so status lines can be searched
plain() {
    printf '%s' "$1" | tr '\r' '\n' | sed -E 's/\x1B\[[0-9;?]*[A-Za-z]//g'
}

# run_tests [NAME]: runs the test with exactly that name or, if there is none,
# every test with NAME in its name; all of them without NAME
run_tests() {
    local names
    names=$(declare -F | awk '{print $3}' | grep '^test_' )
    local filter="${1:-}"
    if declare -F "$filter" >/dev/null && [[ "$filter" == test_* ]]; then
        names="$filter"
    fi
    for name in $names; do
        if [[ -n "$filter" && "$name" != *"$filter"* ]]; then
            continue
        fi
        WORK="$TEST_ROOT/$name"
        mkdir -p "$WORK/home"
        export HOME="$WORK/home"
        CURRENT_FAILED=0
        # Each test runs in a subshell, so one can't change another's state;
        # its failures come back through the subshell's exit status
        (cd "$WORK" && RC=0 OUT="" ERR="" && "$name"; exit "$CURRENT_FAILED")
        if [[ $? -ne 0 ]]; then
            CURRENT_FAILED=1
        fi
        if [[ $CURRENT_FAILED -eq 0 ]]; then
            PASSED=$((PASSED + 1))
            echo "ok   $name"
        else
            FAILED=$((FAILED + 1))
            FAILED_NAMES+=("$name")
            echo "FAIL $name"
        fi
    done
    echo
    echo "$PASSED passed, $FAILED failed"
    if [[ $((PASSED + FAILED)) -eq 0 ]]; then
        echo "No test matches: $filter" >&2
        exit 2
    fi
    if [[ $FAILED -gt 0 ]]; then
        printf '  %s\n' "${FAILED_NAMES[@]}"
        exit 1
    fi
}
