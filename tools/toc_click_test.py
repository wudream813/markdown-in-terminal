#!/usr/bin/env python3
"""A click on the outline panel must navigate, not fold what hides underneath.

The outline is an overlay drawn on top of the document, but the click handler
tested links and callout title bands first - so clicking an outline entry that
sits on the same row as a title band (the body runs full width under the
panel) folded the box instead of jumping ("大纲点击的优先级低于折叠框").

    python3 tools/toc_click_test.py ./build/mdt
"""
import fcntl
import os
import pty
import select
import struct
import sys
import termios
import time

BIN = sys.argv[1] if len(sys.argv) > 1 else "./build/mdt"
DOC = "tests/fixtures/toc-click.md"
COLS, ROWS = 80, 24
# outline panel: pw = min(42, max(24, cols/3)) = 26 at 80 columns, on the right
PANEL_X = COLS - 26 + 2      # first label column of the panel
BAND_ROW = 2                 # screen row of the callout title band (see fixture)


def run_case(click_x, click_y):
    pid, fd = pty.fork()
    if pid == 0:
        env = dict(os.environ)
        env["TERM"] = "xterm-256color"
        env["MDT_LANG"] = "en"
        os.execvpe(BIN, [BIN, "--toc", DOC], env)
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", ROWS, COLS, 0, 0))
    out = b""
    t0 = time.time()
    sent = False
    while time.time() - t0 < 9:
        r, _, _ = select.select([fd], [], [], 0.2)
        if r:
            try:
                chunk = os.read(fd, 1 << 20)
            except OSError:
                break
            if not chunk:
                break
            out += chunk
        if not sent and b"for help" in out and time.time() - t0 > 0.5:
            os.write(fd, b"\x1b[<0;%d;%dM" % (click_x + 1, click_y + 1))
            time.sleep(0.2)
            os.write(fd, b"\x1b[<0;%d;%dm" % (click_x + 1, click_y + 1))
            sent = True
        if sent and time.time() - t0 > 4.5:
            break
    try:
        os.close(fd)
    except OSError:
        pass
    try:
        os.kill(pid, 9)
        os.waitpid(pid, 0)
    except OSError:
        pass
    return out


# 1. clicking an outline entry that shares its row with the title band beneath
#    the panel must jump to the entry and leave the fold alone
out = run_case(PANEL_X, BAND_ROW)
if b"FOLD_CONTENT_HIDDEN" in out:
    print("   FAIL the click folded the callout underneath instead of using "
          "the outline entry")
    sys.exit(1)
if b"UNIQUE_TARGET_MARKER" not in out:
    print("   FAIL the click on the outline entry did not jump to the target")
    sys.exit(1)
print("   ok outline click navigates and does not fold underneath")

# 2. clicking the title band in the document body must still fold
out = run_case(2, BAND_ROW)
if b"FOLD_CONTENT_HIDDEN" not in out:
    print("   FAIL clicking the callout title band in the body no longer folds")
    sys.exit(1)
print("   ok body title band still folds")
