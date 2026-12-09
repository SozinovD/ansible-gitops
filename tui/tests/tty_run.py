#!/usr/bin/env python3
"""Run a command in a pty and feed it keystrokes (whiptail needs a tty).

usage: tty_run.py [--delay SEC] --keys "DOWN ENTER text ESC" -- cmd [arg...]
Prints what the terminal showed (ANSI sequences stripped) and "rc=<code>".
"""
import os
import pty
import re
import select
import sys
import time

KEYS = {
    "ENTER": "\r", "ESC": "\x1b", "TAB": "\t", "SPACE": " ", "BS": "\x7f",
    "UP": "\x1b[A", "DOWN": "\x1b[B", "RIGHT": "\x1b[C", "LEFT": "\x1b[D",
    "F12": "\x1b[24~", "PGDN": "\x1b[6~", "PGUP": "\x1b[5~",
}


def main(argv):
    delay, keys, timeout = 0.8, [], 25
    while argv and argv[0] != "--":
        if argv[0] == "--delay":
            delay = float(argv[1])
            argv = argv[2:]
        elif argv[0] == "--timeout":
            timeout = int(argv[1])
            argv = argv[2:]
        elif argv[0] == "--keys":
            keys = argv[1].split()
            argv = argv[2:]
        else:
            raise SystemExit(f"unknown option {argv[0]}")
    argv = argv[1:]
    pid, fd = pty.fork()
    if pid == 0:
        os.execvp(argv[0], argv)
    import fcntl
    import struct
    import termios
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 32, 110, 0, 0))
    out = b""
    deadline = time.time() + timeout

    def pump(until):
        nonlocal out
        while time.time() < until:
            if not select.select([fd], [], [], 0.1)[0]:
                continue
            try:
                chunk = os.read(fd, 65536)
            except OSError:
                return False
            if not chunk:
                return False
            out += chunk
        return True

    alive = pump(time.time() + 2.0)
    # text is typed char by char: newt flushes the typeahead buffer when a box opens
    tokens = [t for token in keys for t in (token if token not in KEYS and token != "WAIT" else [token])]
    for token in tokens:
        if not alive:
            break
        if token != "WAIT":
            os.write(fd, KEYS.get(token, token).encode())
        alive = pump(time.time() + (delay + 1.5 if token == "WAIT" else delay if token in KEYS else 0.25))
    while alive and time.time() < deadline and pump(time.time() + 0.5):
        pass
    try:
        os.kill(pid, 9)
    except OSError:
        pass
    _, status = os.waitpid(pid, 0)
    text = re.sub(rb"\x1b\[[0-9;?]*[ -/]*[@-~]|\x1b[()][A-Z0-9]|\x1b[=>]", b"", out)
    text = re.sub(rb"\x1b\][^\x07]*\x07", b"", text).decode("utf-8", "replace")
    print(re.sub(r"[ \t]+\n", "\n", text).strip())
    rc = os.WEXITSTATUS(status) if os.WIFEXITED(status) else 128 + os.WTERMSIG(status)
    print(f"rc={rc}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
