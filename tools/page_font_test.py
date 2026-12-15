#!/usr/bin/env python3
"""The page renderer's proportional text (--page-font, 0.3.28).

    python3 tools/page_font_test.py [binary]      # default: ./build/mdt

Rendered with --screenshot --render=image and checked by pixels:

* the default face is proportional: a paragraph of "i" takes fewer lines than
  one of "W" with the same number of letters (with --page-font=mono, the cell
  font of 0.3.20, they take the same number);
* italic is drawn slanted (the cell font has no italic), bold is heavier;
* mathematical alphanumerics (U+1D6FC) fold to a letter that has ink;
* a level 1 heading is taller than a level 2 heading, which is taller than
  body text;
* right-aligned text (a Luogu ::::align{right}) ends at the content edge to
  the pixel, not somewhere inside the last cell.

And in a pty, page mode on a kitty terminal: a click in the middle of a link
opens the dialog for that link (hit testing uses the cells the proportional
run covers).  The dialog is drawn into the page image, so the test presses c
in it and reads the URL from the OSC 52 clipboard sequence; a click on plain
text next to it must open nothing.

Without any proportional font on the machine the checks are skipped, but the
fallback must work: the screenshot still comes out, in the cell font.
"""
import base64, os, pty, re, select, struct, fcntl, termios, time, sys, zlib, tempfile, subprocess

BIN = sys.argv[1] if len(sys.argv) > 1 else "./build/mdt"
SLOWDOWN = float(os.environ.get("MDT_TEST_SLOWDOWN", "1") or 1)
CW, CH = 10, 20
fails = []
tmp = tempfile.mkdtemp()


def ok(msg):
    print("  ok  " + msg)


def png_decode(path):
    data = open(path, "rb").read()
    i, idat, w, h = 8, b"", 0, 0
    while i < len(data):
        n, = struct.unpack(">I", data[i:i + 4])
        t, c = data[i + 4:i + 8], data[i + 8:i + 8 + n]
        if t == b"IHDR":
            w, h = struct.unpack(">II", c[:8])
        elif t == b"IDAT":
            idat += c
        i += 12 + n
    raw = zlib.decompress(idat)
    stride, bpp, pos = w * 4, 4, 0
    prev, rows = bytearray(stride), []
    for _ in range(h):
        f = raw[pos]; pos += 1
        line = bytearray(raw[pos:pos + stride]); pos += stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + b) & 255
            elif f == 3: line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else (b if pb <= pc else c))) & 255
        rows.append(bytes(line))
        prev = line
    return w, h, rows


def shot(md, cols=60, rows=20, extra=()):
    src = os.path.join(tmp, "doc.md")
    open(src, "w", encoding="utf-8").write(md)
    out = os.path.join(tmp, "shot.png")
    r = subprocess.run([BIN, "--render=image", "--screenshot=" + out, "--width=%d" % cols,
                        "--height=%d" % rows, "--cell=%dx%d" % (CW, CH), "--no-scrollbar",
                        "--math=unicode", *extra, src],
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=dict(os.environ, MDT_LANG="en"))
    if r.returncode != 0:
        fails.append("screenshot failed: " + r.stderr.decode(errors="replace"))
        return None, r.stdout.decode(errors="replace")
    return png_decode(out), r.stdout.decode(errors="replace") + r.stderr.decode(errors="replace")


def ink(img, y0, y1, x0=0, x1=None):
    """Pixels in the band that differ from the page background (top-left pixel)."""
    w, h, rows = img
    x1 = w if x1 is None else x1
    bg = rows[0][0:3]
    n = 0
    for y in range(max(0, y0), min(h, y1)):
        r = rows[y]
        for x in range(x0, x1):
            if r[4 * x:4 * x + 3] != bg:
                n += 1
    return n


def text_rows(img, doc_rows):
    """Cell rows (above the status bar) with any ink."""
    return [r for r in range(doc_rows) if ink(img, r * CH, (r + 1) * CH) > 0]


def ink_extent(img, y0, y1):
    w, h, rows = img
    bg = rows[0][0:3]
    xs = [x for y in range(y0, y1) for x in range(w) if rows[y][4 * x:4 * x + 3] != bg]
    return (min(xs), max(xs)) if xs else (None, None)


# ---------------------------------------------------------------- the face --
img, said = shot("x\n")
prop = img is not None and ", " in said.split("font", 1)[-1]
if img is None:
    print("page font checks FAILED")
    sys.exit(1)
if not prop:
    print("  --  no proportional font on this machine: %s" % said.strip())
    ok("the screenshot falls back to the cell font")
else:
    ok("proportional face: %s" % said.strip().split("font ", 1)[-1].rstrip(")"))

if prop:
    # proportional widths: 160 letters each
    narrow = shot("i" * 10 + (" " + "i" * 9) * 15 + "\n")[0]
    wide = shot("W" * 10 + (" " + "W" * 9) * 15 + "\n")[0]
    ni, nw = len(text_rows(narrow, 19)), len(text_rows(wide, 19))
    if ni < nw:
        ok("proportional: 160 i's take %d line(s), 160 W's take %d" % (ni, nw))
    else:
        fails.append("not proportional: i's take %d lines, W's take %d" % (ni, nw))
    mi = len(text_rows(shot("i" * 10 + (" " + "i" * 9) * 15 + "\n", extra=["--page-font=mono"])[0], 19))
    mw = len(text_rows(shot("W" * 10 + (" " + "W" * 9) * 15 + "\n", extra=["--page-font=mono"])[0], 19))
    if mi == mw:
        ok("--page-font=mono: the cell font again (%d and %d lines)" % (mi, mw))
    else:
        fails.append("--page-font=mono is not monospaced: %d vs %d lines" % (mi, mw))

    # italic slants: the letters' ink moves right towards the top
    def lean(md):
        im = shot(md)[0]
        w, h, rows = im
        bg = rows[0][0:3]
        def cx(y0, y1):
            xs = [x for y in range(y0, y1) for x in range(w) if rows[y][4 * x:4 * x + 3] != bg]
            return sum(xs) / max(1, len(xs))
        return cx(3, 9) - cx(11, 15)
    up, it = lean("llllllll\n"), lean("*llllllll*\n")
    if it > up + 1.0:
        ok("italic is slanted (top of the ink %.1f px further right than upright)" % (it - up))
    else:
        fails.append("italic is not slanted (%.1f vs %.1f)" % (it, up))
    reg = ink(shot("mmmmmmmm\n")[0], 0, CH)
    bold = ink(shot("**mmmmmmmm**\n")[0], 0, CH)
    if bold > reg * 1.15:
        ok("bold is heavier (%d vs %d ink pixels)" % (bold, reg))
    else:
        fails.append("bold is not heavier: %d vs %d" % (bold, reg))

    # mathematical italic alpha (U+1D6FC) folds to an italic alpha
    a = ink(shot("\U0001D6FC\U0001D6FD\U0001D6FE\n")[0], 0, CH)
    if a > 30:
        ok("mathematical alphanumerics are drawn (%d ink pixels)" % a)
    else:
        fails.append("U+1D6FC.. drew %d ink pixels" % a)

    # heading sizes: the ink height of the first line of each
    def height(md):
        im = shot(md)[0]
        rs = [y for y in range(0, 2 * CH) if ink(im, y, y + 1, 4 * CW) > 0]   # above the rule
        return (max(rs) - min(rs) + 1) if rs else 0
    h1, h2, body = height("# Hgjkl\n"), height("## Hgjkl\n"), height("Hgjkl\n")
    if h1 > h2 > body:
        ok("heading 1 > heading 2 > body text (%d, %d, %d px of ink)" % (h1, h2, body))
    else:
        fails.append("heading sizes: h1 %d, h2 %d, body %d" % (h1, h2, body))

    # right alignment is pixel-exact: the last ink ends at the content edge.
    # 60 columns less a margin on each side = 58, and right-aligned text ends
    # with column 57 (as in the text mode): 570 px.  "l" has almost no right
    # side bearing, so the ink stops within a couple of pixels of it.
    im = shot(":::align{right}\nfill ill\n:::\n")[0]
    rs = text_rows(im, 19)
    lo, hi = ink_extent(im, rs[0] * CH, (rs[0] + 1) * CH) if rs else (None, None)
    if hi is not None and 570 - 3 <= hi < 570:
        ok("right-aligned text ends at x=%d, the content edge is 570" % hi)
    else:
        fails.append("right-aligned text ends at %s, expected just before 570" % hi)

# ------------------------------------------------- a click on a prop link --
COLS, ROWS = 80, 24


def run(args, steps):
    env = dict(os.environ, MDT_LANG="en", TERM="xterm-256color", COLORTERM="truecolor")
    pid, fd = pty.fork()
    if pid == 0:
        os.execvpe(args[0], args, env)
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", ROWS, COLS, 0, 0))
    out = [b""]

    def drain(quiet):
        last = time.time()
        end = time.time() + 20 * SLOWDOWN
        while time.time() < end:
            r, _, _ = select.select([fd], [], [], 0.05)
            if r:
                try:
                    d = os.read(fd, 1 << 16)
                except OSError:
                    return
                if not d:
                    return
                out[-1] += d
                last = time.time()
            elif time.time() - last > quiet:
                return

    def send(k):
        # mdt may be gone already (Esc with no dialog open quits): Linux
        # swallows a write to the orphaned pty, macOS answers EIO
        try:
            os.write(fd, k)
            return True
        except OSError:
            return False

    drain(2.5 * SLOWDOWN)
    for k in steps:
        out.append(b"")
        send(k)
        drain(1.0 * SLOWDOWN)
    if send(b"\x1b"):
        drain(0.3)
        if send(b"q"):
            drain(0.5)
    try:
        os.close(fd)
    except OSError:
        pass
    try:
        os.waitpid(pid, 0)
    except ChildProcessError:
        pass
    return out


if prop:
    url = "https://example.com/proportional-link"
    md = "Some words first, then [the link](%s) and the rest.\n" % url
    src = os.path.join(tmp, "link.md")
    open(src, "w").write(md)
    # where the link is: its colour in the screenshot (the theme's link blue)
    out = os.path.join(tmp, "link.png")
    subprocess.run([BIN, "--render=image", "--screenshot=" + out, "--width=%d" % COLS,
                    "--height=%d" % ROWS, "--cell=%dx%d" % (CW, CH), "--no-scrollbar", src],
                   stdout=subprocess.DEVNULL, env=dict(os.environ, MDT_LANG="en"))
    w, h, rows = png_decode(out)
    xs = [x for y in range(CH) for x in range(w)
          if abs(rows[y][4 * x] - 102) < 30 and abs(rows[y][4 * x + 1] - 170) < 30
          and abs(rows[y][4 * x + 2] - 245) < 30]
    if not xs:
        fails.append("could not find the link in the screenshot")
    else:
        col = (min(xs) + max(xs)) // 2 // CW          # 0-based cell under the link's middle
        mono_col = md.index("[the link]") + 1 + 4      # where it would be in the cell font
        base = [BIN, "--gfx=kitty", "--render=image", "--cell=%dx%d" % (CW, CH), "--no-scrollbar", src]
        def clicked(c):
            click = b"\x1b[<0;%d;1M\x1b[<0;%d;1m" % (c + 1, c + 1)
            chunks = run(base, [click, b"c"])
            return base64.b64encode(url.encode()) in b"".join(chunks[1:])
        if clicked(col):
            ok("a click on column %d (the cell font would have it at %d) opens the link" % (col, mono_col))
        else:
            fails.append("a click on the link (column %d) did not open its dialog" % col)
        off = max(xs) // CW + 6   # plain text after the link
        if not clicked(off):
            ok("a click on the plain text after it (column %d) opens nothing" % off)
        else:
            fails.append("a click on plain text (column %d) opened the link" % off)

if fails:
    print("\npage font checks FAILED:")
    for f in fails:
        print("   - " + f)
    sys.exit(1)
print("page font checks passed")
