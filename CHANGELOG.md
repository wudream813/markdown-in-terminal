# Changelog

The format is [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and this
project uses semantic versioning. The version lives in `VERSION`; the Makefile,
CMakeLists and `mdt --version` all read it from there. The releases before 0.3.8
predate this file, so they are summarised from what their commits did.

## [0.3.28] — 2026-12-15

The second version of the page renderer (issue #4): `--render=image` now
typesets prose in a proportional font instead of a grid.

### Added

* **Proportional text in the page renderer.**  Paragraphs, lists, quotes,
  callouts and headings are wrapped by the real advance widths of a
  proportional face, measured in 1/64 pixel, so an `i` takes a third of the
  room of a `W` and centred / right-aligned text (directives, epigraph
  labels) sits on the pixel.  Level 1 and 2 headings are set at twice and one
  and a half times the body size.  Code blocks, inline code and tables keep
  the cell font.  Links are hit-tested where their words are drawn.
* **`--page-font=sans|mono|FILE`** (settings file: `page_font`).  `sans`, the
  default, takes the first of Segoe UI, Helvetica, Arial, DejaVu Sans, Noto
  Sans, Liberation Sans ... the system has; `mono` is the 0.3.27 renderer,
  pixel for pixel; a path names a TrueType file, and files of the same family
  beside it (`Foo-Bold.ttf`, `Foo-Italic.ttf`, ...) give the other styles.  A
  missing style is synthesised (bold by smearing, italic by shearing),
  mathematical alphanumerics fold to their letter in the right style, and
  characters the face lacks come from the CJK fallback.  Without a usable
  face mdt says so (status bar, or stderr with `--screenshot`) and uses the
  cell font.
* `tools/page_font_test.py` checks the widths, the styles, the heading sizes,
  the right edge and a click on a link; `refresh-check ... page` checks that
  a partial relayout in pixels ends where a full one does.  Both run in CI.

### Changed

* **Less memory.**  A font file is read once and shared: the cell font, the
  CJK fallback and the proportional faces used to keep their own copies (and
  the reader copied each file twice on the way in).  On the 11.7 MB prose
  benchmark the reader now peaks at 197 MB instead of 228 MB, 194 MB with
  proportional text, and the first screen comes a little sooner.

### Fixed

* **A click on the outline panel could fold the callout underneath it instead
  of navigating.**  The outline is an overlay drawn on top of the document,
  but clicks were tested against links and callout title bands first - and the
  body runs full width under the panel, so an entry sharing a row with a title
  band lost to the fold ("大纲点击的优先级低于折叠框").  Panel clicks win now,
  the way hover always did (`tools/toc_click_test.py`).

## [0.3.27] — 2026-11-27

An audit pass fixed the cases where content silently disappeared and the ones
where a full line lost its tail.  Every one has a strict regression check in
`tests/smoke.sh` (0.3.27 section).  A second pass over the Windows test report
fixed four more bugs - two of them in the graphics layer - each with a new
regression test under `tools/` that fails on the old behaviour.  Two build
warnings (an unused static on Windows, a `WIN32_LEAN_AND_MEAN` redefinition)
are gone as well.  A third pass, prompted by Windows Terminal 1.25, fixed the
dead Esc on kitty-keyboard terminals and `--gfx=auto` reporting "none" on a
terminal that renders sixel.

### Fixed

* **Lists and tables inside a blockquote vanished entirely.**  The quote layout
  had no case for `List`/`Table` children and its fallback reads fields those
  blocks do not fill, so `> - item` and `> | a | b |` rendered as nothing (the
  plain-text export still printed them).  Both are laid out like their
  list-item counterparts and keep the quote bar.
* **Third-level list items were silently dropped**, and with them code blocks,
  quotes, tables and formula blocks in a second-level item - only plain
  paragraphs survived one level of nesting.  Nested lists now render every
  block type at any depth; before, the screen and the text exported with `e`
  disagreed on what the document said.
* **`--line-numbers` (and Luogu documents, which turn it on by themselves) ate
  the tail of every wrapped code line.**  The wrap width ignored the gutter the
  drawing side reserved, so each full line lost `digits(line count) + 2`
  characters that were laid out and then clipped away.  Layout and drawing now
  share one gutter computation.
* **A wide CJK table never shrank and lost its right side.**  The per-column
  minimum width counted UTF-8 bytes (3 per Chinese character) while the natural
  width counts display columns (2), so the shrink loop always bailed out and
  the overflow was clipped off screen instead of wrapped.  The minimum is now
  the longest narrow (one-cell) word in display columns - wide characters may
  wrap anywhere anyway.
* **A heading ending in `#` lost it** ("# C#" became "# C").  The closing `#`
  run is now only stripped when CommonMark allows it: preceded by a space or
  tab ("## Foo ##" still becomes "Foo").
* **An image URL containing parentheses was cut at the first `)`**
  (`![d](x_(1).png)` left `.png)` as literal text).  The image branch now
  scans balanced parentheses like the link branch always has.
* **A local image with a Windows absolute path failed to load** (`C:\x.png`,
  `C:/x.png`, `\\server\share\x.png`, `file:///C:/x.png`): the document's
  directory was glued in front of it.  Absolute-path detection now knows
  drive letters and UNC paths, on every platform.
* **A non-interactive Windows run (`--dump`, `--diag`, `--screenshot`,
  `--version`) left the console code page on 65001**, where a parent shell on
  CP936/CP437 printed mojibake afterwards.  The saved code pages are restored
  on every exit path now.
* **`--diag` ignored `--entities`, `--escapes`, `--loose` and `--math`** (it
  always reported the defaults) **and previewed a converted 8-bit file as
  mojibake** ("first text" was parsed from the raw GBK bytes right next to the
  "converted to UTF-8 for rendering" line).  It now parses what the reader
  actually sees and honours the source-repair options like the dump does.
* **Two block images in one paragraph drew on top of each other.**  The
  paragraph laid both image lines out on the same row because the row offset
  was computed once per paragraph instead of once per image; the images now
  stack (`tools/multi_image_test.py`).
* **The same formula in two different table columns shared one baked bitmap**
  and both were drawn at the first formula's column: the bake cache key of a
  cell formula missed its in-cell column offset.  The offset is part of the
  key now (`tools/cell_math_pos_test.py`).
* **A remote `.svg` was downloaded synchronously on the main thread**, so the
  whole screen stayed blank until a slow download finished (remote rasters
  already loaded asynchronously).  SVGs now go through the same async loader
  and show the loading placeholder meanwhile (`tools/remote_stale_test.py` A).
* **After a reload (`R`) an image download that was still in flight wrote its
  stale result back into the just-cleared cache**, so the screen showed the old
  image again until the fresh download replaced it.  A download started before
  a reload is now dropped (`tools/remote_stale_test.py` B).
* **Esc was dead on terminals that honour the kitty keyboard protocol**
  (kitty, ghostty, Windows Terminal 1.25+): mdt pushes `ESC[>1u` at startup,
  which makes those terminals encode Esc as `CSI 27 u`, and the key table
  mapped only `CSI 13 u` (Enter) and dropped the rest.  The protocol codes for
  Esc/Enter/Tab/Backspace are decoded now, and mdt pops the flags on exit
  (`ESC[<1u`) so the shell keeps a working Esc too
  (`tools/kitty_key_test.py`).
* **`--gfx=auto` reported "none" on Windows Terminal although it renders
  sixel.**  Two halves: the capability probe stopped reading at the first
  zero-byte read (the Windows record reader says "nothing right now" that way
  whenever the queued records produce no bytes, e.g. key releases), and a
  still-incomplete reply was dropped at that moment - and ConPTY is known to
  split DA answers across reads.  The probe now waits out its timeout and its
  fragments, recognises a DA answer whose leading ESC the console host ate,
  and honours the README promise ("sixel: Windows Terminal 1.22+") when the
  host is Windows Terminal itself and its answer omitted the sixel token
  (`tools/da1_sixel_test.py`).

## [0.3.26] — 2026-10-25

Parsing takes a fifth less time, a reload a fifth less until the page is back.

### Changed

* **Faster parse.**  On the two 11 MB benchmark files the parser now runs
  half as many instructions, and the parse went from 0.18 to 0.14 s (prose)
  and from 0.59 to 0.49 s (mixed):
  * the inline parser sent every plain character through a dozen tests and
    appended it to the text on its own; a run of characters that cannot start
    anything is now copied in one piece, and the finished text is moved into
    its span instead of copied;
  * the entity decoder, the invisible-character repair and the backslash
    repair copied the text a byte at a time, and the decoder compared every
    `&...;` with all 80 known entities in full;
  * the test for a backslash-escaped file masked maths and code, and the
    repair then masked the whole file again; the mask is now made once, the
    test stops as soon as its verdict is certain, and its line walk no longer
    copies every line;
  * the masking pass itself skipped to the next byte that matters instead of
    testing every byte for the start of a line;
  * looking for `[label]: url` definitions copied every line of the file.
* **Faster reload.**  The encoding check copied the whole file before
  looking at it (5 MB less reload peak for the prose file), and the outline
  was collected through a record per block (200,000 of them in the mixed
  file).  With the faster parse, `r` / `--watch` brings the page back in
  0.31 s instead of 0.36 s (prose) and 0.66 s instead of 0.80 s (mixed), and
  the first screen comes after 0.28 s (0.34 s) and 0.67 s (0.81 s).

## [0.3.25] — 2026-10-25

A small file opens in 0.04 s instead of half a second, and laying out a big
one takes half the time.

### Changed

* **Start-up no longer waits out the terminal probe.**  At start mdt asks the
  terminal for its cell size, window size, primary device attributes and
  kitty graphics support, and then waited the whole 350 ms timeout even when
  every answer had long arrived.  The device-attributes query now goes last:
  every terminal answers it, in order, so once its answer is in nothing else
  is coming and the wait ends 10 ms later.  A terminal that does not answer
  it still gets the full timeout.  Not on Windows, where the console host
  answers that query itself ahead of the terminal behind ConPTY.  `--diag`
  uses the same probe and returns sooner too.
* **The maths engine starts when the first formula needs it.**  QuickJS and
  KaTeX took 0.13 s to start before the first frame, also for files without
  a formula, in a terminal without graphics (where formulas are drawn as
  Unicode text anyway) and for `--dump`.  `--dump` of a small file now takes
  7 ms instead of 0.14 s.  If the engine fails to start, the status bar says
  so for 8 s and the formulas fall back to Unicode, as before (the warning
  used to go to stderr before the screen was set up).
* **Layout in half the time.**  Every word carried a full copy of its span
  (text, link and all) while it was wrapped, was measured again after it had
  been cut out, and was copied once more into the line; ASCII text now also
  skips the width table.  Laying out the 11 MB prose file went from 0.8 to
  0.35 s, the mixed one from 0.8 to 0.5 s; `G` straight after the first
  screen (which lays out up to the end first) is instant, `--dump` of the
  prose file takes 1.4 s instead of 2.5 s, and the peak memory of the reader
  and of a reload both dropped by about 11 MB.
* Together: in a terminal that answers its probes the first screen of the
  prose file comes after 0.35 s (0.85 s), of the mixed file after 0.8 s
  (1.3 s); with kitty graphics the demo shows in 0.25 s instead of 0.6 s.

### Developer

* `tools/big_bench.py` answers the start-up probes like a terminal without
  graphics (`BENCH_SILENT=1` for the old silent pty) and times the first
  frame by the status bar, not by the last byte before the output goes quiet,
  which counted the frame the background layout draws when it finishes.
* `tools/mem_report.cpp` writes the layout signature to the file named by
  `MDT_LAYOUT_SIG`, and the signature now includes every style field of a
  run, so the layout changes were checked to give byte-identical results.

## [0.3.24] — 2026-10-25

Parsing a big document takes a third less time, and a reload of one keeps less
memory.

### Changed

* **Faster parse.**  The check for a backslash-escaped document (one that went
  through a generator escaping every `#`, `-` and `*`) split the whole file
  into lines and copied every line twice, even in files without a single
  backslash: 110-200 ms of an 11 MB file.  One `memchr` pass now settles it
  for most files, and the line walk works on indices.  Splitting into lines,
  `trim`, the blank / rule / fence / `$$` tests at the start of every line
  and entity decoding of text without a `&` no longer allocate, and the
  source is copied only when a pre-pass actually changed it.  On the two
  11 MB benchmark files the parse went from 0.39 to 0.20 s (prose) and from
  0.84 to 0.59 s (mixed); the first screen comes 0.15-0.25 s sooner and
  `r` / `--watch` brings the page back in 0.35 s instead of 0.7 s (prose)
  and 0.8 s instead of 1.0 s (mixed).
* **Less memory on reload.**  glibc raises its mmap threshold each time a
  large block is freed, so after the first parse the next document's big
  allocations went to the brk heap and stayed there as fragments.  mdt fixes
  the threshold at 128 KB (Linux only): the reload peak of the mixed file
  dropped from 357 to 338 MB, prose from 194 to 183 MB, at no cost in speed.

### Fixed

* A file with many unclosed `\(`, `\[`, `$` or backtick runs took quadratic
  time: the masking pass that keeps maths and code out of the escape check
  searched for the closing delimiter to the end of the file from every
  opening one.  1 MB of such lines took 6.4 s, now 0.6 s.  A failed search
  is remembered, and `tools/big_doc_test.py` (smoke) now checks this case too.
* That masking pass took a ```` ``` ```` in the middle of a line for the start
  of a code fence and so kept the rest of the file out of the escape check;
  fences are now recognised only at the start of a line, as in CommonMark.
  Documents without such a line render exactly as before (all fixtures and
  both benchmark files were compared byte for byte against 0.3.23).

## [0.3.23] — 2026-10-24

The reader no longer lays out a whole big document before it shows anything.

### Changed

* **Progressive layout.**  The interactive reader lays out the first two
  screens, draws them, and does the rest of the document in 12 ms slices
  while it waits for keys, so a key pressed meanwhile is answered at once.
  Everything that needs a row further down lays out up to it first: `G`,
  search hits, heading and outline jumps, scrollbar drags, and a reload or a
  resize that keeps the reading position.  Until the layout is complete the
  scrollbar and the percentage are estimates (the average block height times
  the blocks still to do), and one frame corrects them at the end.
  Documents under 2,000 blocks, `--dump`, `--screenshot` and `--diag` are
  laid out at once as before.  On the
  two 11 MB benchmark files the first screen comes 0.6-0.8 s sooner (prose
  1.8 -> 1.0 s, mixed 2.2 -> 1.5 s, both including ~0.5 s of pty probe
  timeouts), and `r` / `--watch` brings the page back in 0.5 s instead of
  1.4 s (prose) and 1.0 s instead of 1.8 s (mixed).
* A frame starts at the first block on screen (binary search) instead of
  walking every block of the document from the top.
* After `G` / End the end of the document stays in view through a resize (or
  a reload, or a formula near the end that turns out taller): the view used
  to keep the row number, which is no longer the end once the window is
  shorter.  With the layout running between keys, a `G` could also be read
  just before a resize was noticed and end up a few rows short.

### Added

* `refresh-check file.md WIDTH progressive` runs the whole check - formulas
  measured, folds toggled, theme changed - while the document is still laid
  out piecemeal; CI runs it on the fixtures and on a 7,500-block document
  (also under ASan/UBSan).
* `tools/progressive_test.py` (in `tests/smoke.sh`): `G`, `g`, a search near
  the end and a resize, all pressed right after the first frame of a
  50,000-block document (10,000 for a slow build), and a `--watch` reload in
  the middle that must keep the reader in place.  It waits for the status bar
  before the first key (a key sent while the reader probes the terminal can
  be taken for part of an answer), reads until the reader has quit, and has
  an overall timeout - the first v0.3.23 tag's arm64 (qemu) job hung in it.
* `tools/big_bench.py` also prints when the first byte of each key's answer
  arrived.

### Fixed

* `tools/workflow_lint.py` took `tools/make_big_docs.py` for a `make` call.

## [0.3.22] — 2026-10-23

The two cheap items left over from the big-document work, and two bugs of the
`t` key found on the way.

### Changed

* **`t` (next theme) no longer lays the document out again.**  Every block
  remembers the theme it was laid out in; the key only swaps the colours and
  drops the formula bitmaps, and `draw()` redoes the stale blocks it is about
  to show.  On an 11 MB file the key went from 0.8-0.9 s to 2 ms; blocks
  further down are redone when they come into view.  `make refresh-check` now
  also changes the theme, scrolls through the document and requires the
  colours to be exactly those of a full relayout in the new theme.
* **Smaller documents and layouts in memory.**  The fields only Luogu
  directives, cute-table styles, highlighted code lines, image blocks and
  definition lists use moved out of `Block` into a part that is allocated
  when they are set (`Block` 568 -> 264 bytes; four of those fields were never
  used at all and are gone).  `Line` (256 -> 232) and the table cells
  (96 -> 88) lost their padding.  The reader holds 352 MB instead of 421 MB
  for the mixed 11 MB file, 184 instead of 210 for the prose one; a reload
  peaks at 377 instead of 478.
* A block laid out again (a new formula, a fold, a theme) gives back the
  bitmaps of its previous layout at once instead of at the next full relayout.

### Fixed

* `t` dropped `--panels` and `--no-syntax`: the new theme was built from its
  name alone.
* The `t` cycle always started at "dark", so with `--theme=light` the first
  press went to "light" again and seemed to do nothing.

### Added

* `tools/theme_key_test.py` (in `tests/smoke.sh`) covers both `t` bugs.
* `tools/make_big_docs.py` writes the two 11 MB documents the README's numbers
  come from, `tools/big_bench.py` times the reader on them in a pty (first
  screen, every key, peak memory).

## [0.3.21] — 2026-10-21

Big documents: measured on two 11 MB files, three things were fixed and the
numbers are in the README ("Big documents").

### Fixed

* **Parsing was quadratic in the Luogu leaf directives.**  Every
  `::cute-table{...}` (and every unknown `::leaf`) was erased from the block
  list where it stood, which moved every block behind it.  An 11 MB file with
  1,500 of them took 11.9 s to parse, now 1.0 s; the same 1.5 MB Luogu-style
  test document went from 4.7 s to 0.65 s.  They are now dropped in one pass.
* **A page that showed new formulas relaid out the whole document.**  Formulas
  are measured when they come into view; when one is not the size the layout
  guessed, only the blocks that showed it are laid out again now and the rest
  of the document moves.  On a 10 MB file `j` / `g` onto such a page went from
  0.3-0.4 s to about 1 ms.  Folding a callout open or closed does the same
  (one block instead of the document).
* **A reload held two copies of the document.**  `r` and `--watch` parsed the
  new file while the old document and its layout were still alive: 690 MB peak
  for an 11 MB file, now 500 MB.  The old one is dropped first (the file is
  read before, so a read error still leaves the old document on screen).
* A `$$` block inside a list item came out as an empty row (the text was built
  and never added); it is now shown as its Unicode transcription.

### Changed

* The laid-out runs carry a 20-byte style instead of a whole `Span` (three
  strings, 120 bytes); link targets are interned.  `Run` is 72 bytes instead of
  168, and the reader holds 420 MB instead of 456 MB for the mixed 11 MB file.
* The layout moves lines into place instead of copying them two or three
  times, and trims the vectors once at the end of each block.
* Adjacent runs with different link targets are no longer merged into one
  (the second link used to open the first one's URL).
* `--diag` laid the document out twice.

### Added

* `tools/big_doc_test.py` (in `tests/smoke.sh`): writes a Luogu-flavoured
  document at 1.5 and 6 MB and fails if four times the size takes much more
  than four times as long (the old parser: x16.5).  Under `MDT_TEST_SLOWDOWN`
  (ASan, qemu) the documents are four times smaller and only the ratio counts:
  the arm64 artefact under qemu on a CI runner needed 532 s for the 6 MB one.
* `make refresh-check`: scrolls through a document with lazy formula metrics
  like the reader, folds every callout, and checks that the partial relayout
  ends exactly where a full relayout does.  CI runs it on every fixture, also
  under ASan + UBSan.
* `mem-report` prints parse and layout times and what each phase keeps
  resident (the parse figure used to be the peak after reading the file).

## [0.3.20] — 2026-10-21

An experimental second way to draw the page, asked for in issue #4.

### Added

* **The page renderer, `--render=image`** (key `p` switches while reading):
  mdt draws the whole screen itself - the text in a monospace font of its own,
  pictures and formulas at their exact pixel position, level 1 and 2 headings
  at twice the size - and sends it through the graphics protocol, one strip
  per text row.  Only rows whose pixels changed go out, and a row the terminal
  has seen recently is reused by content: kitty keeps it as an image and gets a
  new placement, sixel and iTerm2 get the cached payload.  Scrolling a line at
  200x60 cells costs one or two new strips and 10-20 ms; the first screen is
  the expensive one.  The outline, the help, the link dialog, the scrollbar and
  the status bar are drawn the same way.  It needs a graphics protocol and the
  cell size in pixels (`--cell=WxH` when the terminal does not say); without
  them the status bar says why and the reader stays with text.  Behind a
  Windows console host (ConPTY) the strips are broken up like any picture, so
  it is no use there - mintty / MSYS2 is fine.  `--screenshot` honours it, and
  in the settings file it is `render = image`.
* `tools/page_test.py` rebuilds the screen from what mdt sends to a kitty
  terminal - decoding every strip, honouring every placement and deletion -
  and requires it to equal `--screenshot --render=image` pixel for pixel; after
  one line of scrolling it must be the old screen moved up a row, with at most
  a few strips transmitted.  sixel and iTerm2: one strip per row, nothing
  re-encoded when scrolling, the status bar left to the text grid.  Without a
  protocol or a cell size the mode has to refuse and say why.

### Changed

* `--screenshot` is now drawn by the same code as the page renderer (the text
  mode output is byte-for-byte what it was).

## [0.3.19] — 2026-10-17

The reader follows the file now, and the "static binary" claim got a test
instead of a sentence.

### Added

* **`--watch`**: `mdt --watch notes.md` reloads whenever the file changes on
  disk, and keeps its place in the document - the reader in one window, the
  editor in another.  The watcher sits on the *directory*, so an editor that
  saves by writing a temporary file and renaming it over the original is picked
  up too; a reload waits 0.3 s for the writes to stop, and a change to a
  neighbouring file does not reload anything (the file's own timestamp and size
  decide).  Linux uses `inotify`, macOS `kqueue`, Windows
  `ReadDirectoryChangesW`, everything else - or a file system that refuses
  those - falls back to stat-ing the file four times a second
  (`MDT_WATCH_POLL=1` forces the fallback, which is how it is tested).
  It belongs to the interactive reader: with `--dump`, `--screenshot`, `--diag`
  or stdin it is an error rather than a flag that quietly does nothing.  In the
  settings file it is `watch = on`; `--no-watch` turns it off again.
* **A Windows runner that is actually Windows**: a `windows-latest` job builds
  the sources with MSYS2's MinGW and runs `tests/windows_native.sh` - the real
  fonts (`Consolas`, not Debian's copied into a wine prefix), a UTF-16 command
  line, so a Chinese file name is a fair test, real path separators and no
  compatibility layer - plus the whole command-line suite.  The wine job stays:
  a POSIX pty is the only way to test the interactive console, since Python on
  Windows has no `pty` module.  A release now publishes only if the native
  Windows job passes too.
* **A CI test for the musl claim**: the static build is run on Alpine, and the
  same document is rendered there and on the glibc runner and compared byte for
  byte.  "Runs on any distribution" is now checked rather than argued.

### Fixed

* **A status message now lives for its full time on screen**, counted from the
  first frame that shows it rather than from the moment it was set.  On a slow
  machine (or an emulated one - the arm64 build under qemu) the first frame
  after a reload could take longer than the message lived, so the message was
  never drawn at all: "the file was reloaded" looked like it had not been.

### Changed

* **`--screenshot` without any font says what to do**: the error now lists the
  directories it searched and the package to install on Debian/Ubuntu, Fedora,
  Alpine and Arch, instead of only "no usable monospace font found".  The
  README says the same for containers: `--dump`, the reader and `--watch` need
  no font at all; only `--screenshot` and pictures do.
* **The man page caught up**: `--watch`/`--no-watch`, the `watch` settings key,
  where `r` is no longer needed, and a "Reading" section that says what happens
  to the scroll position, search and the outline on a reload.
* The `--watch` test waits for the status line instead of looking at the
  screen once: a frame can arrive in more than one read, and the status line is
  drawn after the body, which made the check fail on Windows under wine.
* Shell completions know `--watch`/`--no-watch`, and `tests/cli.sh` now
  compares `--help` against the man page and the three completion files, so an
  option cannot be added to the program and forgotten in the documentation
  again (the audit found seven of those).

## [0.3.18] — 2026-10-16

Distribution packages, without a distribution: every release now carries a
`.deb` and an `.rpm` for both architectures, built from the same static
binaries and attached next to them.

### Added

* **`mdt_<version>-1_{amd64,arm64}.deb`** and
  **`mdt-<version>-1.{x86_64,aarch64}.rpm`**, built by the new
  `packaging/pkgs.py` (dpkg-deb for the former, rpmbuild for the latter - one
  x86-64 machine builds all four, because `rpmbuild --target aarch64` does not
  care that the payload is foreign, and nothing is compiled here anyway).
  Depends is empty on purpose: the binary is static.  `curl` and `xdg-utils`
  are Recommends only - remote pictures and the `o` key use them, nothing else
  does.  Both packages carry the man page and the bash/zsh/fish completions.
  The release job builds them and `SHA256SUMS` covers them, so
  `sudo apt install ./mdt_<version>-1_amd64.deb` works straight after a
  release, and so does `dnf install <url>`.

## [0.3.17] — 2026-10-16

Linux grew a second architecture: **arm64** (Raspberry Pi 4/5, ARM servers,
Ampere, Linux VMs on Apple silicon).  The audit had left this as "one more
cross build or runner, waiting for demand" - it turned out to be neither
exotic nor expensive.

### Added

* **`mdt-linux-arm64`**, built exactly like the x86-64 release artefact
  (`STATIC=1`, so it carries its own libc) and cross compiled from the same
  Ubuntu runner: `make arm64` produces `build/arm64/mdt` anywhere with
  `g++-aarch64-linux-gnu` installed, and `qemu-user-static` runs that binary on
  an x86-64 host through binfmt_misc, so the release job smoke-tests the real
  artefact before publishing it.  Verified here the same way: the full
  `tests/smoke.sh` and `tests/cli.sh` suites pass on the AArch64 binary under
  qemu.
* **`install.sh`** picks the arm64 build on `aarch64`/`arm64` Linux instead of
  telling you to compile it yourself.
* Homebrew's formula now has a Linux `on_arm` branch (`Hardware::CPU.arm?`),
  and the AUR package declares `arch=('x86_64' 'aarch64')` with per-architecture
  sources, so `mdt-bin` builds on both from the same PKGBUILD.

## [0.3.16] — 2026-10-16

One layer below the last fix: why the Windows leg of CI had been red since
0.3.14, and what it cost to find out.

### Fixed

* **Input reaches the program again under Wine - keys as much as mouse.**  The
  event loop asked the console how many records were waiting
  (`GetNumberOfConsoleInputEvents`) before reading.  Under Wine 9 - the version
  the CI runner installs - that count stays 0 while a key or a mouse report is
  already waiting, so the reader never woke up and never read anything at all:
  the failing "wheel / click / drag" checks were never about the mouse, every
  keystroke was lost the same way.  `PeekConsoleInput` is the second opinion
  now; it does not consume the record, so on a console that answers honestly
  this is one extra syscall per nap and nothing else changes.  Verified on a
  local Ubuntu wine 9 install identical to the runner's: wheel, click and drag
  all arrive, and an idle reader still reads nothing at all.  On a host whose
  count is honest (Windows proper, wine 10) the peek is consulted only when the
  count says zero, so the wake-up path is unchanged there.  A wine 10.0 run
  of the same suite is green too: wheel, click and drag all arrive and an
  idle reader logs no reads at all.

### Changed

* **The Windows checks now say what they know.**  `tools/mouse_test.py` and
  `tools/luogu_test.py` print the reader's own mode line (which host, which
  mode bits were kept) and its empty-read count when something is missing, and
  they skip the click/hover checks with that explanation when a host hands the
  program no mouse input at all - instead of failing checks the environment
  cannot pass.  `tools/wine_pty_test.py` waits for the first frame before
  typing and no longer hangs the suite on a child that never exits.

## [0.3.15] — 2026-10-16

Third round on issue #3: pictures on Windows, and where they went.

### Fixed

* **Pictures are no longer sprayed into the console (Windows).** A console host
  sits between mdt and the terminal, and it does not pass a long escape
  sequence through untouched - it draws it as text, wrapped at the console
  width.  Measured with this program under Wine: an SGR mouse report came back
  with one CR inserted, a kitty APC with two, a 2.7 KB sixel DCS with
  sixty-four, and an iTerm2 OSC was folded the same way, which is why WezTerm
  showed a document's formulas as a screenful of base64 instead of pictures.
  On Windows `--gfx=auto` now draws pictures only when the terminal answered
  the capability probe *itself*; a terminal that merely looks capable
  (`TERM_PROGRAM=WezTerm`, `KITTY_WINDOW_ID`, ...) gets the formulas as Unicode
  text.  `--gfx=kitty|sixel|iterm2` still forces a protocol, which is what a
  host that does pass sequences through needs (mintty: MSYS2's pty is not a
  ConPTY and pictures work there - that is the window in the issue's
  screenshot).  `tools/conpty_gfx_test.py` holds the line: a terminal claiming
  support must receive no picture sequences, and `--gfx=` must still emit them.

## [0.3.14] — 2026-10-16

Second round on issue #3: the release build of 0.3.13 still flickered, its mouse
did not work in WezTerm, and switching theme left the old theme's formula
backgrounds on screen.

### Fixed

* **The reader flickered and redrew without end (Windows).** `raw_intact()`
  compared the *requested* console mode with the current one, but a console
  does not have to keep every bit that was asked for (ConPTY drops some).  The
  comparison was therefore permanently false, and the "a child process cooked
  my tty" repair - which re-enters the alternate screen, clearing it, and hides
  the cursor - ran on *every* pass of the event loop.  Repairs now happen on the
  transition (and, if a host really keeps refusing, at most once every five
  seconds), and the mode that is remembered is the one the console said it kept
  rather than the one that was requested.  `tools/idle_frame_test.py` measures
  it: a still document is drawn once, and the "host drops a mode bit" case is
  simulated with `MDT_FAKE_STALE_MODE=1` so the regression is testable anywhere
  (90 frames in the old code, 1-6 now).
* **The loop spun at ~600 Hz while idle (Windows).** A console input handle
  reports itself as readable even when its buffer is empty, so the wait the
  event loop relies on returned immediately.  `wait_input()` now polls the
  console's buffer count and sleeps in between; a spurious "ready but nothing
  there" read costs a millisecond instead of a busy loop.
* **Mouse did not work under WezTerm (Windows).** 0.3.13 asked only for
  `ENABLE_VIRTUAL_TERMINAL_INPUT` and relied on the host forwarding mouse
  reports as VT bytes; WezTerm's ConPTY does not do that, so mice were simply
  lost (the log in the issue shows keyboard records arriving and no mouse
  events at all).  Both bits are requested now: `ENABLE_MOUSE_INPUT` is what
  makes the console produce `MOUSE_EVENT` records at all, and the VT bit keeps
  whatever the host forwards as a byte stream readable (a capability answer, a
  mouse report from a terminal that ConPTY does not translate).  The
  translation accepts either shape: a record that carries a character below
  0x100 is passed through as a byte - with VT input a UTF-8 character is
  several records and their bytes rebuild it exactly - and a record with no
  character (arrow, Home/End, Page Up/Down, F-keys, with Shift/Ctrl) goes
  through the key table.  Records are drained in one go, up to eight batches,
  so a key press that arrives as several records still reaches the parser as
  one sequence.  Whether the host kept each bit is written to the key log.
* **Frames are written in 4 KB pieces (Windows).** A whole frame used to be one
  `WriteFile` - megabytes for a long document, far more than a console can take
  in one gulp, which a reader scrolling past a big document feels as flicker.
* **Formula backgrounds did not follow a theme change (all platforms).** A
  formula bitmap has the theme's ink colour and the page background composited
  into it, and the layout keeps those bitmaps, while the terminal caches images
  by content - so neither noticed.  `set_theme()` now relayouts, which drops the
  layout's pictures and rebuilds them (the image *loader* is deliberately left
  alone: it holds downloaded pictures, which do not depend on the theme, and
  clearing it made mdt download every picture again - caught by
  `tools/async_image_test.py`), and the terminal cache is re-keyed with the
  theme's name plus a generation counter, which also fixes sixel payload reuse.
  `tools/theme_formula_test.py` drives the reader, presses `t` and requires
  image payloads that were never sent before: with the old single-line
  `set_theme()` the base64 sets are identical phase after phase, which is what
  "the background did not change" looks like on the wire.
* **MSYS2's MSYS shell was not detected** (`gcc -dumpmachine` reports
  `x86_64-pc-cygwin` there, not `x86_64-pc-msys`): it never took the GNU-dialect
  / `-lconv` branch, and `make TARGET=…` made it worse because `TARGET` is a
  make-internal variable.  Both spellings are recognised now.  The MSYS build
  also names its output `mdt.exe`, since MSYS gcc appends the suffix itself.

### Added

* `--diag` prints which input path is in use (`windows console records` /
  `windows byte stream` / `posix tty (bytes)`) - the two Windows paths differ in
  exactly the ways this issue was about.
* The key log also records what the console *kept* of the requested modes, so
  "the mouse is missing" can be told apart from "the console refused the bit".
* `tools/keylog_test.py` now also asserts that an idle reader waits instead of
  reading in a loop, and `tools/idle_frame_test.py` guards both halves of the
  flicker on every platform.

## [0.3.13] — 2026-10-15

Fixes the Windows console input path (issue #3) and makes the build work in
both MSYS2 shells.

### Fixed

* On Windows an arrow key or a mouse click could end the session silently with
  status 0 (issue #3, WezTerm).  mdt read bytes from the console handle, and
  that path is only as good as the host's VT translation: `ReadFile` on a
  console does not return arrow or function keys at all, discards mouse events,
  and one sequence can reach the application as several separate reads -
  leaving a lone `ESC`, which in mdt means "quit".  Input now comes from the
  console's own records (`ReadConsoleInputW`): keys are translated into the
  same escape sequences a terminal would send, mouse events into SGR reports at
  the same coordinates, and both are handed to the parser whole.  A console can
  also no longer look like end-of-input.  Redirected stdin (`mdt -` behind a
  pipe) still reads bytes, and if a console refuses records mdt falls back to
  that path with the host's VT translation switched back on.

### Added

* `MDT_KEY_LOG=/path/to/file` appends every chunk of input mdt received, hex
  and ASCII side by side, one line per read - the difference between "nothing
  arrived" and "it arrived in pieces".  `tools/keylog_test.py` asserts the
  property automatically, natively and under Wine.
* MSYS2 builds.  `make` now asks the compiler what it targets instead of
  matching its name, so `MSYSTEM=MINGW64` (where the compiler is plain `g++`)
  gets the Windows build.  In the `MSYSTEM=MSYS` shell the target is POSIX, and
  the build switches to `-std=gnu++17`/`-std=gnu11` (the strict ANSI modes hide
  `strdup`, `realpath` and friends) and links iconv as `-lconv`; those
  libraries are probed rather than assumed.  The same is handled in CMakeLists
  and documented in both READMEs.

### Documentation

* `README.zh-CN.md` caught up with the English one: the source layout map, the
  performance numbers and the whole "Display options" section (language,
  settings file, Markdown notes) were missing, as was how to build in MSYS2.
  `## 快捷键` and `## 许可` only exist in the Chinese file and stay there.
* Both READMEs and the man page describe the new Windows input path, and
  `MDT_KEY_LOG` sits next to `MDT_FRAME_LOG` in the environment tables.

## [0.3.12] — 2026-10-14

Fixes the outline panel for documents with more headings than rows (issue #2).

### Fixed

* An outline longer than the panel was only partly reachable (issue #2: thirty
  headings in a twenty-row terminal).  The panel kept showing the top of the
  list while the document scrolled on, and the selection could only be moved
  with a mouse - so the tail of the list could not be selected or jumped to at
  all.  The panel now behaves like a list: `J`/`K` walk it when it is open
  (without it they still jump through the document), the wheel over it walks it
  three entries at a time, and `Enter` jumps to the selection.

### Added

* The outline panel says how long it is: a `12/47` counter in the header and a
  `↑`/`↓` arrow in its right margin when the list continues past the panel.
  Before, a panel too short for the list looked exactly like the whole list.

## [0.3.11] — 2026-10-14

The interface now speaks Chinese as well as English, and the test suite no
longer cares what `LANG` the machine running it has.

### Added

* The interface speaks Chinese as well as English.  `--lang=zh`, `MDT_LANG=zh`,
  `lang = zh` in the settings file, or nothing at all on a machine whose `LANG`
  says `zh_CN.UTF-8`.  Translated: `--help`, the errors from the command line
  and from files, the settings file's complaints, and - in the reader - the
  status bar, the `?` help overlay, the outline panel title and the link dialog.
  `--diag` and `--list-caps` stay English on purpose: they end up in bug
  reports and a report is easier to read in one language.  `zh_TW`/`zh_HK` get
  the same text (one Chinese, the simplified one).  A language mdt does not
  speak is an error (`--lang=fr` exits 2, listing what it does take) rather than
  a silent fallback; an unknown `MDT_LANG` is a warning; an unknown `LANG` is
  not ours to complain about.

### Changed

* The test suite pins `MDT_LANG=en` for the checks that assert English strings
  (and accepts either language where the message follows the machine), so
  `make test` gives the same result on a Chinese machine as on an English one.

* The link dialog's buttons and the outline panel title used to be hard-coded
  Chinese in an otherwise English interface ("c 复制" / "o 浏览器打开" /
  "Esc 关闭"); they follow the language now.
* `--diag` reports the interface language and which of the four settings chose
  it, so a bug report says why the reader speaks what it speaks.

## [0.3.10] — 2026-10-14

A packaging release: nothing about how the reader draws changed, but it is now
installable from somewhere other than the releases page, and the release
workflow itself got the guards it was missing.

### Added

* `packaging/` — the manifests that make mdt installable from somewhere other
  than a release page: Scoop, Homebrew, winget and AUR, plus `gen.py` (downloads
  the artefacts of a tag, hashes them, rewrites every manifest) and `verify.py`
  (downloads every url in the manifests and compares the sha256, so a manifest
  that points at a file the tag does not have fails before it is published).
* `tools/workflow_lint.py`, run as the first step of both workflows: it parses
  the workflow YAML, substitutes `${{ … }}` and `sh -n`s every `run:` block, and
  checks that every `make <target>` a step calls exists in the Makefile.
* Releases now ship `install.sh`, `LICENSE` and a `SHA256SUMS` alongside the
  binaries.

### Changed

* The release workflow runs `tests/smoke.sh` on the commit it is about to tag
  (Linux and macOS legs) instead of publishing a build that was never tested.

## [0.3.9] — 2026-10-14

Everything below this line was in `Unreleased` before the release; 0.3.9 is the
first release that contains the P1/P2 batch from the audit (security fixes went
out earlier, in 0.3.8).

### Fixed

* A 4 MB document needed 500 MB of RAM. `--dump` used to allocate a screen as
  tall as the whole document (`Screen` keeps two cell buffers, 12 bytes a cell,
  so 190 MB of that file went to the framebuffer alone); it now lays the
  document out in 512-row slices and prints them as it goes - 281 MB → 99 MB
  peak, byte-for-byte identical output.
* A GBK ("ANSI") file is read instead of shown as mojibake.
* `--diag` with `--encoding=` no longer reports the raw bytes as invalid UTF-8
  after it has converted them.

### Added

* `--encoding=auto|utf-8|gbk|gb18030|big5|cp1252|latin1|off`, as a flag and as a
  config key. Auto-detection assumes GBK/GB18030; Big5 needs to be named
  explicitly, because GB18030's byte space is a superset of Big5's.
* Footnotes: `[^label]` is numbered where it is first *used*, the notes are
  printed as an ordered list at the end of the document, an undefined label
  stays literal and an unreferenced note is not printed.
* Definition lists: `Term` followed by `: definition` (or `~ definition`), with
  several definitions per term and wrapped text.
* GitHub alerts (`> [!NOTE]` … `> [!CAUTION]`), and `<details>`/`<summary>`
  rendered as a label line plus its body instead of "Summarybody".
* Reference links (`[text][ref]`, `[text][]`, `[ref]`), YAML front matter, and
  `# Title {#id}` heading attributes.
* A settings file (`~/.config/mdt/config`, `%APPDATA%\mdt\config`) whose values
  the command line overrides; a typo is reported with the file and line number.
* `NO_COLOR` (no-color.org) picks the monochrome theme, unless a theme was asked
  for explicitly.
* `--diag` reports the struct sizes, the row/line/run counts and the peak RSS of
  the document it laid out, so a memory report comes with numbers attached.
* `make STATIC=1` builds a fully static binary; the Linux release uses it.
* Man page (`docs/mdt.1`) and shell completions (bash, zsh, fish), installed by
  `make install`.
* `tools/mem_report.cpp` (`make mem-report`) prints the memory breakdown per
  phase, and `tools/memory_test.py` fails the suite if a 3 MB document goes over
  its memory budget.
* `install.sh`: one line downloads the release binary for this OS and
  architecture, checks that it runs, and puts it in your PATH's directory.
* `CHANGELOG.md`, `SECURITY.md`, `CONTRIBUTING.md`, a man page
  (`docs/mdt.1`) and shell completions for bash, zsh and fish.

### Changed

* The command line is checked: a bad value exits 2 and prints the values that
  would have worked, `--width`/`--height`/`--font-px`/`--cell` have ranges, two
  input files are refused instead of silently dropping one, two output modes are
  refused, and a directory says "`X` is a directory, not a file".
* `mdt --dump big.md | head` exits 0 instead of dying of SIGPIPE, and a file of
  more than 512 MB is refused instead of being read until the OOM killer wins.
* CI builds a static Linux binary and asserts with `ldd` that it is static, and
  runs the whole suite under ASan + UBSan (which found a 320-byte leak per
  `--screenshot` in the font loader).

## [0.3.8] — 2026-10-13

### Security

* **A document can no longer run commands.** Picture URLs and links opened with
  `o` were pasted into a shell command line (`popen("curl … \"<URL>\"")`,
  `system("xdg-open '<URL>'")`), so `![](https://host/i.png";cmd;#)` executed
  `cmd` merely by being opened. Both paths now hand the URL to `execvp` /
  `CreateProcessW` / `ShellExecuteW` as a single argument, and a link reaches the
  OS launcher only if its scheme is `http`, `https`, `mailto`, `ftp`, `ftps`,
  `file` or `tel`. Every earlier release is affected and marked as such.
* `tools/injection_test.py` covers both paths, with and without libcurl.

### Added

* `LICENSE` (MIT), `THIRD_PARTY_NOTICES.md`, the vendored licence texts, and
  `README.zh-CN.md`.
* Screenshots and install instructions in both READMEs.

## [0.3.7] — 2026-10-12

### Changed

* The fold arrow moved out of the callout title into the margin, so a long
  LaTeX-style title never wraps onto a row of its own.
* `mdt --version` prints the real version again (it read a copy of the number).

## [0.3.6] — 2026-10-11

### Fixed

* The fold arrow no longer wraps: it starts the title row instead of sitting
  inside it.

## [0.3.5] — 2026-10-11

### Fixed

* Outline entries highlight under the pointer, a callout title that wraps can be
  folded from any of its rows, and `r` (reload) keeps the fold state.

## [0.3.4] — 2026-10-11

### Added

* `e` copies the document to the clipboard as text, keeping quotes, lists,
  tables and callout content in full.

## [0.3.3] — 2026-10-11

### Fixed

* Tab and Enter were dead (the special-key codes never reached the key switch),
  and jumping from the outline or a search hit now opens the folded boxes on the
  way, instead of landing on a hidden row.

## [0.3.2] — 2026-10-11

### Fixed

* Search and the outline see the content of nested `:::directive` boxes.

## [0.3.1] — 2026-10-11

### Added

* A hover wash on folding-box titles; folding and hover are documented in the
  README.

## [0.3.0] — 2026-10-10

### Added

* Callout boxes fold when their title is clicked, `{open}` decides the initial
  state, and dialog buttons highlight on hover.

## [0.2.0] — 2026-10-10

### Added

* The Luogu (洛谷) remark-directive dialect: `:::info`-style callouts with
  coloured bars and title bands, `::cute-table`, `lines=5-6,11` highlighting,
  table merging (`^`, `<`, `>`) and booktabs separators.
* Click a link for a dialog that copies or opens it.
* Sixel: formula and picture bitmaps are composited over the callout title wash.
* A resize test and pty harnesses that wait for the first frame rather than
  sleeping a fixed number of seconds.

## [0.1.0] — 2026-10-07

First tagged release: a terminal Markdown reader with kitty, iTerm2 and sixel
images, a built-in TeX engine (MathJax inside QuickJS), GFM tables, task lists,
strikethrough, four themes, an outline panel, search, a scrollbar, mouse input,
Windows support (Win32 console layer, MinGW-w64 cross build, wine tests) and a
release workflow.

[Unreleased]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.27...HEAD
[0.3.27]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.26...v0.3.27
[0.3.12]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.11...v0.3.12
[0.3.11]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.10...v0.3.11
[0.3.10]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.9...v0.3.10
[0.3.9]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.8...v0.3.9
[0.3.8]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.7...v0.3.8
[0.3.7]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.6...v0.3.7
[0.3.6]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.5...v0.3.6
[0.3.5]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.4...v0.3.5
[0.3.4]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.3...v0.3.4
[0.3.3]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.2...v0.3.3
[0.3.2]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.1...v0.3.2
[0.3.1]: https://github.com/wudream813/markdown-in-terminal/compare/v0.3.0...v0.3.1
[0.3.0]: https://github.com/wudream813/markdown-in-terminal/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/wudream813/markdown-in-terminal/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/wudream813/markdown-in-terminal/releases/tag/v0.1.0
