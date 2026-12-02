#!/usr/bin/env python3
#
# frank-carma - drives the game over the USB CDC console (a
# USB_HID=OFF build): keys as HID usages, screenshots, waits, the log.
#
#   tools/play.py STEP...
#     tap HID          press and release (hex usage: 28 Enter, 29 Esc,
#                      52 Up, 51 Down, 50 Left, 4f Right, 2c Space)
#     down HID / up HID
#     wait SECONDS     (the log meanwhile goes to stdout)
#     shot OUT.png
#     cmd LINE         any console command ("mem", "memtypes")
#
#   e.g. tools/play.py tap 29 wait 2 tap 51 wait 1 shot build/a.png
#
# SPDX-License-Identifier: GPL-3.0-or-later
import os, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import console


def drain(port, seconds):
    end = time.time() + seconds
    buf = b""
    while time.time() < end:
        try:
            c = port.s.read(256) if port.s else b""
        except Exception:  # the board rebooted: the port comes back
            port.s = None
            time.sleep(0.5)
            port.open()
            continue
        if c:
            buf += c
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                sys.stdout.write(line.decode(errors="replace") + "\n")
                sys.stdout.flush()


def main():
    port = console.Port(wait=10)
    args = sys.argv[1:]
    i = 0
    while i < len(args):
        op = args[i]
        if op in ("tap", "down", "up"):
            hid = args[i + 1]
            line = {"tap": "tap %s", "down": "key %s 1", "up": "key %s 0"}[op] % hid
            port.write(("~C %s~" % line).encode())
            drain(port, 0.3)
            i += 2
        elif op == "wait":
            drain(port, float(args[i + 1]))
            i += 2
        elif op == "shot":
            console.shot(port, args[i + 1])
            i += 2
        elif op == "cmd":
            port.write(("~C %s~" % args[i + 1]).encode())
            drain(port, 1.0)
            i += 2
        else:
            sys.exit("unknown step " + op)


if __name__ == "__main__":
    main()
