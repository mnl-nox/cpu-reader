#!/usr/bin/env python3
"""PTY smoke test for the interactive ncurses process monitor."""

import fcntl
import os
import pty
import select
import signal
import struct
import termios
import time


def main() -> int:
    pid, terminal = pty.fork()
    if pid == 0:
        os.environ["TERM"] = "xterm-256color"
        os.execv("./build/cpu-reader-htop", ["./build/cpu-reader-htop"])

    fcntl.ioctl(terminal, termios.TIOCSWINSZ, struct.pack("HHHH", 30, 120, 0, 0))
    output = bytearray()
    sent_controls = False
    deadline = time.monotonic() + 15.0
    exit_status = None

    try:
        while time.monotonic() < deadline:
            readable, _, _ = select.select([terminal], [], [], 0.1)
            if readable:
                try:
                    chunk = os.read(terminal, 8192)
                except OSError:
                    chunk = b""
                if chunk:
                    output.extend(chunk)
                    if len(output) > 1_000_000:
                        del output[:-100_000]

            if b"CPU READER PRO" in output and not sent_controls:
                # Exercise thread mode, extended columns, CPU/MEM/PID sorting,
                # then quit. No mutating action is sent to a real process.
                os.write(terminal, b"\x1b[15~ tc\x1b[17~q")
                sent_controls = True

            waited, status = os.waitpid(pid, os.WNOHANG)
            if waited == pid:
                exit_status = os.waitstatus_to_exitcode(status)
                break

        if exit_status is None:
            os.kill(pid, signal.SIGKILL)
            _, status = os.waitpid(pid, 0)
            exit_status = os.waitstatus_to_exitcode(status)
            raise RuntimeError("monitor did not exit after receiving q")

        if not sent_controls:
            raise RuntimeError("monitor did not render its expected header or accept controls")
        if exit_status != 0:
            raise RuntimeError(f"monitor exited with status {exit_status}")

        print("htop monitor PTY smoke test passed")
        return 0
    finally:
        try:
            os.close(terminal)
        except OSError:
            pass


if __name__ == "__main__":
    raise SystemExit(main())