# Task 022: Sixel and Kitty images in the terminal panels

## Problem

The bottom and side terminals cannot show images. Tools that preview images
in a terminal (yazi, chafa, timg, lsix, `kitten icat`, `mpv --vo=sixel`) fall
back to text or print nothing. Konsole shows them, because it supports the
Sixel, Kitty and iTerm2 image protocols. qtermwidget, which nvbeam embeds,
supports none of them.

Not in scope: images inside Neovim buffers. Nvbeam draws Neovim through the
UI protocol, not inside a terminal, so plugins that send Kitty sequences
(snacks.nvim and similar) stay blank in nvbeam even after this task. That
belongs to the `vim.ui.img` roadmap item.

## Upstream state (checked 2026-12-04)

- **qtermwidget 2.5.0** (2026-11-05) parses DCS, APC, PM and SOS control
  strings, the containers that Sixel (DCS) and Kitty (APC) images arrive in.
  Their contents are dropped. The device attributes reply is still
  `\033[?1;2c` (plain VT100), so no tool detects image support. Escape
  sequences go through a fixed 4096 character token buffer
  (`MAX_TOKEN_LENGTH` in `lib/Vt102Emulation.h`).
- **Issue [lxqt/qtermwidget#552](https://github.com/lxqt/qtermwidget/issues/552)**
  (Sixel) is open. The maintainers answered that they would rely on a
  contributor's work.
- **PR [lxqt/qtermwidget#645](https://github.com/lxqt/qtermwidget/pull/645)**
  adds Sixel through libsixel (+559 lines). It was opened 2026-05-26, has no
  reviews or comments and now conflicts with 2.5.0. Reference only.
- **Konsole master** (local clone: `/home/marek/nosync-Work/personal/konsole`)
  has all three protocols:
  - Sixel: its own decoder, no libsixel (`processSixel`, `SixelModeEnable`,
    `SixelModeDisable`, `SixelCharacterAdd` in `src/Vt102Emulation.cpp`).
  - Kitty: `Vt102Emulation::processGraphicsToken`. Direct transmission
    (`t=d`) only, formats 24, 32 and 100 (PNG), zlib (`o=z`), chunking
    (`m=1`), placement, deletion and query replies. No Unicode placeholders,
    no animation, no file or shared memory transmission.
  - iTerm2 OSC 1337 inline images.
  - Model: `TerminalGraphicsPlacement_t` and the `addPlacement`,
    `delPlacements`, `scrollPlacements` functions in `src/Screen.h`.
  - Painting: `TerminalPainter::drawImagesBelowText` and
    `drawImagesAboveText` in `src/terminalDisplay/TerminalPainter.cpp`.
    qtermwidget has no `TerminalPainter`; its painting lives in the single
    `lib/TerminalDisplay.cpp` (3852 lines), so this part needs adapting, not
    copying.
- Licenses: Konsole and qtermwidget are both GPL-2.0-or-later, so code moves
  between them freely. Nvbeam's own source stays MIT. Binaries that link
  qtermwidget are GPL-bound already today; this does not change that, but
  the fork's source must stay public.

## Decision

Option A (agreed 2026-12-04): fork qtermwidget, port the graphics code from
Konsole into the fork, build the fork inside nvbeam, and offer each feature
upstream as its own PR. Once upstream releases it and distributions ship it,
nvbeam can go back to the system library and the fork can be retired.

Rejected:
- Finishing PR #645: Sixel only, adds libsixel, and Kitty would still have to
  be written.
- Embedding Konsole's KPart: pulls in KDE Frameworks (KParts, KIO, ...),
  against the BSD and Windows goals.
- libghostty-vt (MIT, 1.0 on 2026-11-06): no Sixel in Ghostty, Kitty image
  support in the library is unconfirmed, it is terminal state only (nvbeam
  would write the whole widget) and its Zig build adds packaging work. Worth a
  separate evaluation for the README roadmap item "Find/Create better
  alternative to QTermWidget".

## Repositories

- Fork: https://github.com/mareksamec/qtermwidget, cloned to
  `/home/marek/nosync-Work/personal/qtermwidget`. Remote `upstream` points at
  `lxqt/qtermwidget`.
- Branch `nvbeam`: starts at tag `2.5.0`. Nvbeam pins a commit of this branch.
- Upstream PR branches start from `upstream/master` (3 commits past 2.5.0:
  translations and a const iteration change), one branch per feature, and
  are cherry-picked or merged into `nvbeam`.

## Change

### 0. Build the fork inside nvbeam (done on `feat/bundled-qtermwidget`)

1. `cmake/BundledQTermWidget.cmake` downloads the fork at a pinned commit
   (`NVBEAM_QTERMWIDGET_GIT_TAG`) and compiles `lib/*.cpp` itself into a
   static `qtermwidget6` target. The fork's own CMakeLists.txt is not used
   (it needs lxqt2-build-tools and Qt Linguist and builds a shared library),
   so the fork needs no build changes and its diff stays graphics only.
2. Keyboard layouts and the fork's color schemes are embedded as Qt
   resources under `:/qtermwidget/`, and `KB_LAYOUT_DIR` / `COLORSCHEMES_DIR`
   point there. No runtime files, no collision with a system qtermwidget,
   and a build-tree binary works without installing.
   `tests/tst_bundledterminal.cpp` checks that the widget finds them.
3. libutf8proc is used when found, as the distribution packages build it.
4. `-DNVBEAM_SYSTEM_QTERMWIDGET=ON` links the system qtermwidget6 instead
   (no images). The Arch CI job builds that way so the path keeps compiling.
5. Packaging: the release deb and rpm and the CI jobs install libutf8proc
   instead of qtermwidget; the Arch PKGBUILD and AUR packages depend on
   `libutf8proc` and vendor the fork tarball through
   `FETCHCONTENT_SOURCE_DIR_QTERMWIDGET`.
6. Not done: OpenBSD still builds with the terminal off. Whether the fork's
   pty code builds there with OpenBSD's Qt is untested (the OpenBSD
   workflow is manual).

### Progress (fork branch `sixel`, pinned by nvbeam)

Steps 1 and 2 are implemented as seven fork commits on top of 2.5.0, each
building on its own: Sixel decoder, images kept in `Screen`, drawing in
`TerminalDisplay`, the DCS parser hook with the DA1/XTSMGRAPHICS/DECSDM
replies, the pixel size reports, cell backgrounds compared with the color
scheme instead of the palette (a parent style sheet, like nvbeam's panel
background, changed the palette and every cell was painted over the image),
and cell sizes in device pixels (on a scaled monitor programs were told the
logical cell size, rendered too few pixels, and Qt stretched the image).
Tested headless (`tst_sixeldecoder`, `tst_sixelemulation`,
`tst_sixeldisplay`, `tst_sixelscaled`, and decoding ImageMagick and chafa
output against the source image) and in the app with `chafa -f sixel`,
including on a monitor scaled to 1.7.

Differences from the plan below:
- The decoder is a standalone `SixelDecoder` class with its own state
  machine instead of Konsole's tokenizer-bound code, since qtermwidget's
  parser is the older token based one.
- Images are decoded to ARGB32, not indexed: transparent backgrounds
  (P2 = 1) work, and redefining a color register does not recolor pixels
  already painted.
- Images are measured in logical pixels; on a HiDPI screen they show at
  1 image pixel per logical pixel, as in Konsole.
- Per-image limit 4096 x 4096 pixels, per-screen limit 256 MiB.

### 1. Shared image support (fork)

1. Port the placement model into `Screen`: add, scroll with the text, delete
   by Kitty's delete keys, separate lists for the main and alternate screen,
   cleared by erase display and reset.
2. Paint placements in `TerminalDisplay` below and above the text, with
   scaled pixmaps cached per placement. Handle `devicePixelRatio` so images
   are sharp on HiDPI.
3. Report pixel sizes: `CSI 14t` (window), `CSI 16t` (cell), and
   `ws_xpixel`/`ws_ypixel` in the pty window size. Tools size images from
   these.
4. Limits: maximum bytes per image and per screen, enforced before
   allocating. Any `cat` of untrusted output can carry image data, so this is
   a security requirement.

### 2. Sixel (fork)

1. Port Konsole's decoder for `DCS ... q`.
2. Advertise Sixel in the device attributes reply (`CSI ? 62;4c`, the `4`).
3. Color register query (`XTSMGRAPHICS`, `CSI ? 1;1 S`) and Sixel
   scrolling mode (`DECSDM`, mode 80).

### 3. Kitty (fork)

1. Port `processGraphicsToken`: transmit, transmit and display, place,
   delete, query, with the same keys and replies as Konsole.
2. Replace the fixed token buffer for APC strings with one that grows up to
   the per-image limit. One Kitty chunk may hold 4096 bytes of payload plus
   its keys, which already overflows `MAX_TOKEN_LENGTH`.
3. Later, separate steps: file and temp file transmission (`t=f`, `t=t`;
   regular files only, size limit, no `/proc` or `/sys`), Unicode
   placeholders (needed for images inside tmux).

### 4. Optional: iTerm2 OSC 1337 (fork)

Konsole has it and it reuses the placement model, so it is a small port.

### 5. Nvbeam

1. `[terminal]` config keys, commented out in the generated defaults:
   images on or off, memory limits, scaling quality. Covers the "image
   rendering preferences" item in `PROJECT.md`.
2. Check how yazi and other tools detect image support. Some decide by
   environment (`TERM_PROGRAM`) or `XTVERSION` instead of querying; decide
   whether nvbeam sets `TERM_PROGRAM`.
3. README and PROJECT.md: replace the "blocked: upstream has no sixel
   support" items.

## Tests

- Fork, no GUI: Sixel decoding of small fixed inputs compared with expected
  `QImage` pixels; Kitty key parsing, chunk joining, zlib and PNG decoding;
  limits rejecting oversized images.
- Nvbeam: the existing `ctest` suite keeps passing; the config keys get unit
  tests like the other config options.
- Manual, by the user in nvbeam: `img2sixel`, `chafa -f sixels`,
  `chafa -f kitty`, `kitten icat`, `timg`, `lsix`, yazi, `mpv --vo=sixel`;
  scrolling, clearing, resizing, alternate screen, HiDPI.

## Upstream contributions

LXQt's contribution guide
([Contributing Code](https://lxqt-project.org/wiki/Contributing-code.html),
section "Usage of LLMs") allows AI-assisted code with conditions:

- The PR description is written by the contributor, not pasted from an LLM.
  Claude prepares facts and notes (what changed, which Konsole functions
  were ported, test steps); Marek writes the PR text from them.
- The PR states where and how AI was used.
- Code taken from other programs names its source: each ported part cites
  the Konsole files and functions it came from.
- The contributor understands every line and can explain how it fits the
  rest of the program. "Saying that it works is far from enough."
- Issues and feature requests are not written by AI.
- Discuss first: before the first PR, Marek comments on #552 (in his own
  words) that he is porting Konsole's native Sixel decoder, and how that
  relates to PR #645.

Repository rules from the same guide: 4 spaces, match surrounding style, no
trailing whitespace, no debug statements or commented-out code, one working
feature or fix per commit with a descriptive capitalized message, real name
and email in commits. Bigger changes may need approval from several
developers, so keep each PR focused: shared image support with Sixel first,
Kitty second, iTerm2 last.

Nothing is sent upstream (PR, issue comment, discussion post) before Marek
has reviewed it.

## Order

0 (build integration) and 1 with 2 (Sixel) first: that is the shortest path
to an image on screen. Then 3 (Kitty), then 5, then 4 if still wanted.
