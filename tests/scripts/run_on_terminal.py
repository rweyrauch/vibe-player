#!/usr/bin/env python3
# vibe-player
# tests/scripts/run_on_terminal.py
#
# Runs a program on a new terminal (a pty) and types keys into it, answering the
# questions notcurses asks a terminal at startup, as tui-player waits for them.
#
#   run_on_terminal.py COLUMNS ROWS KEYS -- PROGRAM ARGS...
#
# KEYS may contain Python escapes such as \x1b. They are sent all at once, 1.5
# seconds after the start. The program is then left running for 1.5 seconds,
# unless it exits. Where KEYS has <pause>, it waits half a second before going on.
# Prints its output without escape sequences, and exits with 3
# if the program never drew anything.
#
# With KITTY_GRAPHICS=1 in the environment, the terminal says it is kitty, which
# tells notcurses that it can show images. With RESIZE_ROWS=N, the terminal gets N
# rows after the keys, and only what is drawn from then on is printed. With
# END_SIGNAL=NAME, such as TERM, the program is sent that signal at the end and
# gets 3 seconds to exit, or else this exits with 4.
#
# TERMINAL_COLORS="TEXT BACKGROUND COLOR0 COLOR1..." has the terminal report these
# colors, each as RRGGBB. READY_TEXT is what the program draws once it has started,
# "Volume" unless given. With KEEP_ESCAPES=1, the output is printed as it is.
#
# Copyright (c) 2026 Rick Weyrauch
# SPDX-License-Identifier: MIT

import fcntl
import os
import pty
import re
import select
import signal
import struct
import sys
import termios
import time

START_DELAY = 1.5
KEY_DELAY = 1.5
PAUSE = 0.5


def main():
    columns, rows, keys = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
    command = sys.argv[5:]
    keys = [part.encode().decode("unicode_escape").encode("latin-1") for part in keys.split("<pause>")]
    ready_text = os.environ.get("READY_TEXT", "Volume").encode()

    # "I am a VT220 with the kitty keyboard protocol switched on"
    answers = b"\x1b[?27u\x1b[?62;22c"
    if os.environ.get("KITTY_GRAPHICS") == "1":
        answers = b"\x1bP>|kitty(0.38.0)\x1b\\" + answers

    colors = os.environ.get("TERMINAL_COLORS", "").split()
    if colors:
        names = ["10", "11"] + [f"4;{i}" for i in range(len(colors) - 2)]
        replies = [f"\x1b]{name};rgb:{c[0:2]}/{c[2:4]}/{c[4:6]}\x1b\\" for name, c in zip(names, colors)]
        answers = "".join(replies).encode() + answers

    pid, terminal = pty.fork()
    if pid == 0:
        # Images need the size in pixels too: 10 x 20 for each character
        size = struct.pack("HHHH", rows, columns, columns * 10, rows * 20)
        fcntl.ioctl(0, termios.TIOCSWINSZ, size)
        os.environ.update(TERM="xterm-256color", COLORTERM="truecolor", LC_ALL="C.UTF-8")
        os.execvp(command[0], command)

    output = b""
    started = None
    begin = time.monotonic()
    typed = None
    pause_until = None
    resize_rows = int(os.environ.get("RESIZE_ROWS", 0))
    while True:
        now = time.monotonic()
        if typed is not None and now - typed > KEY_DELAY:
            if not resize_rows:
                break
            size = struct.pack("HHHH", resize_rows, columns, columns * 10, resize_rows * 20)
            fcntl.ioctl(terminal, termios.TIOCSWINSZ, size)
            resize_rows = 0
            typed = now
            output = b""
        if started is None and now - begin > 15:
            break  # it never drew anything
        if select.select([terminal], [], [], 0.05)[0]:
            try:
                data = os.read(terminal, 65536)
            except OSError:
                break  # the program has exited
            output += data
            if b"\x1b[c" in data:
                os.write(terminal, answers)
            if started is None and ready_text in output:
                started = time.monotonic()
        if typed is None and started is not None and time.monotonic() - started > START_DELAY:
            if pause_until is None or time.monotonic() >= pause_until:
                os.write(terminal, keys.pop(0))
                pause_until = time.monotonic() + PAUSE
                if not keys:
                    typed = time.monotonic()

    end_signal = os.environ.get("END_SIGNAL")
    exited = False
    if end_signal:
        os.kill(pid, signal.Signals["SIG" + end_signal])
        deadline = time.monotonic() + 3
        while not exited and time.monotonic() < deadline:
            if select.select([terminal], [], [], 0.05)[0]:
                try:
                    os.read(terminal, 65536)  # or it may wait for room to write
                except OSError:
                    pass
            exited = os.waitpid(pid, os.WNOHANG)[0] == pid
    if not exited:
        try:
            os.kill(pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        os.waitpid(pid, 0)
    text = output
    if os.environ.get("KEEP_ESCAPES") != "1":
        text = re.sub(rb"\x1b\[[0-9;:?=<>]*[A-Za-z]", b"", output)
    sys.stdout.buffer.write(text)
    if end_signal and not exited:
        sys.exit(4)
    sys.exit(0 if started is not None else 3)


if __name__ == "__main__":
    main()
