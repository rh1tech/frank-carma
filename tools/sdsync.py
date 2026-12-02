#!/usr/bin/env python3
#
# frank-carma - copies a folder to the SD card over the USB CDC
# console (a USB_HID=OFF build running), file by file with tools/console.py's
# put; files already there with the same size are skipped, and so are
# names with a ~ (the console's command delimiter).
#
#   tools/sdsync.py LOCAL_DIR REMOTE_DIR      e.g. gamedata/carmdemo /carma
#
# SPDX-License-Identifier: GPL-3.0-or-later
import os, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import console


def remote_ls(port, path):
    port.s.reset_input_buffer()
    port.write(("~C ls %s~" % path).encode())
    entries = {}
    while True:
        line = console.read_line(port, 10)
        if line is None or line == "OK" or line.startswith("ERR"):
            return entries if line == "OK" else None
        parts = line.split(None, 2)
        if len(parts) == 3 and parts[0] in ("d", "-"):
            entries[parts[2].upper()] = (parts[0], int(parts[1]))


def command(port, line):
    port.s.reset_input_buffer()
    port.write(("~C %s~" % line).encode())
    return console.read_line(port, 10)


def main():
    local, remote = sys.argv[1].rstrip("/"), sys.argv[2].rstrip("/")
    port = console.Port(wait=10)
    t0, total, sent, skipped = time.time(), 0, 0, 0
    for dirpath, dirnames, filenames in os.walk(local):
        dirnames.sort()
        rel = os.path.relpath(dirpath, local)
        rdir = remote if rel == "." else remote + "/" + rel.replace(os.sep, "/")
        have = remote_ls(port, rdir)
        if have is None:
            r = command(port, "mkdir " + rdir)
            if r != "OK":
                sys.exit("mkdir %s: %r" % (rdir, r))
            have = {}
        for name in sorted(filenames):
            if name.startswith("."):
                continue
            if "~" in name:  # it would end the "~C put ...~" command
                print("skipped (a ~ in the name): " + os.path.join(dirpath, name))
                continue
            lp = os.path.join(dirpath, name)
            size = os.path.getsize(lp)
            if have.get(name.upper()) == ("-", size):
                skipped += 1
                continue
            for attempt in range(3):
                if console.put_file(port, lp, rdir + "/" + name) == 0:
                    break
            else:
                sys.exit("failed: " + lp)
            sent += 1
            total += size
    dt = time.time() - t0
    print("%d files sent (%d KB, %.0f KB/s), %d already there" % (sent, total // 1024, total / 1024 / max(dt, 1e-3), skipped))


if __name__ == "__main__":
    main()
