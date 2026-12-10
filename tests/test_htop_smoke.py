#!/usr/bin/env python3
"""PTY smoke test for the interactive ncurses process monitor."""

import fcntl
import os
import pty
import select
import struct
import subprocess
import termios
import time


def main() -> int:
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 30, 120, 0, 0))
    env = os.environ.copy()
    env["TERM"] = "xterm-256color"

    process = subprocess.Popen(
        ["./build/cpu-reader-htop"],
        stdin=slave,
        stdout=slave,
        stderr=slave,
        close_fds=True,
        env=env,
    )
    os.close(slave)

    output = bytearray()
    sent_quit = False
    last_quit = 0.0
    deadline = time.monotonic() + 15.0
    try:
        while time.monotonic() < deadline:
            readable, _, _ = select.select([master], [], [], 0.1)
            if readable:
                try:
                    chunk = os.read(master, 8192)
                except OSError:
                    break
                if not chunk:
                    break
                output.extend(chunk)
                if len(output) > 1_000_000:
                    del output[:-100_000]

            now = time.monotonic()
            if b"CPU READER PRO" in output and now - last_quit >= 0.5:
                os.write(master, b"q")
                sent_quit = True
                last_quit = now

            if process.poll() is not None:
                break

        if process.poll() is None:
            process.kill()
            process.wait(timeout=2)
            raise RuntimeError("monitor did not exit after receiving q")

        if not sent_quit:
            raise RuntimeError("monitor did not render its expected header")
        if process.returncode != 0:
            raise RuntimeError(f"monitor exited with status {process.returncode}")

        print("htop monitor PTY smoke test passed")
        return 0
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=2)
        os.close(master)


if __name__ == "__main__":
    raise SystemExit(main())
