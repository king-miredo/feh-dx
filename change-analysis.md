# feh-dx code change analysis

Analysis of the current working tree (commit `c28fa6e` plus uncommitted round‑3,
animation‑rotation, and smooth‑scaling changes).

- Method: source inspection of the recent diff, targeted greps, a clean
  `make -j4`, and a few non‑interactive runs of the built binary.
- Build: `make -j4` succeeds. Only the pre-existing
  `-Wformat-truncation` warning in `src/imlib.c` (`feh_edit_inplace_lossless`)
  remains.
- Tests: could not be executed in this environment (`prove`, `Test::More`,
  `Test::Command`, `mandoc`, and X/Wayland test tooling are missing). Several
  test defects were nonetheless found by inspection and by running the binary
  directly.

## Fix status (round 4)

All findings below have been addressed in the working tree:

- #1 batch modes no longer expand single-file arguments; `--no-dir-expand` added
- #2 `test/feh.t` declaration order fixed (compiles under `use strict`)
- #3 render resize preserves `orient`/`flip`/`mirror`
- #4 menu Reset recomputes dimensions after view rotation
- #5 clipboard saves a clone, checks the save result and honours `$TMPDIR`
- #6 man source renamed to `man/feh-dx.pre`; `man/feh-dx.1` is now built
- #7 X11 scripts use `feh-dx`, `feh-dx` titles, `.feh-dxbg`, and `--no-dir-expand`
- #8 drag rotation composes with view transforms
- #9 transformed frames are cached and invalidated on frame/transform changes
- #10 stray `.` removed
- #11 mousewheel binding table corrected
- #12 `else if` indentation fixed
- #13 fullscreen save queries real geometry first
- #14 `op_value` buffer/`snprintf` size fixed (warning gone)

Remaining test caveat: the screenshot baselines in `test/feh-scr-i.t` were
generated for the old default window size/behavior and need to be regenerated
on an X server.

## Summary

| # | Severity | Area | One-line summary |
|---|----------|------|------------------|
| 1 | High | CLI / `src/options.c` | Single-file “open containing directory” default is applied to `--list`, `--customlist`, `--loadable`, `--unloadable`, and `--action`, so batch commands silently operate on the whole directory. |
| 2 | High | `test/feh.t` | Test file no longer compiles: `$feh_name` is used before its `my` declaration. |
| 3 | High | View rotation / `src/winwidget.c`, `src/imlib.c` | With `--zoom PERCENT` (or auto-zoom turned off), rotating/flipping is lost or renders a squashed image because `winwidget_render_image()` calls `winwidget_reset_image()` after the transform was set. |
| 4 | High/Medium | Menu Reset / `src/menu.c` | “Reset” after a 90/270° view rotation clears the transform but leaves `im_w/im_h` swapped, so the image is distorted. |
| 5 | Medium | Clipboard / `src/imlib.c` | “Copy Image” mutates the live image format to PNG (can disable lossless JPEG edit later) and ignores `imlib_save_image()` failure. |
| 6 | Medium | Man page test / build | `test/mandoc.t` checks `man/feh-dx.1`, but the build only produces `man/feh.1`; installing copies it. The test fails whenever `mandoc` is installed. |
| 7 | Medium | X11 tests | `test/feh-i.t`, `test/feh-scr-i.t`, `test/feh-bg-i.t` still invoke `feh`, expect `feh` window titles and `test/.fehbg`, and assume single-file args do not load a directory. |
| 8 | Medium/Low | Rotation modes | Interactive drag-rotation (`has_rotated`) ignores `orient`/`flip`/`mirror`, and can reset `im_w/im_h`, breaking combinations with Up/Down rotation. |
| 9 | Low/Medium | Rendering performance | The new transform render path clones the full source image on every render (including animation frames and panning). |
| 10 | Low | Docs | Stray `" ."` line in `man/feh.pre` renders a literal period. |
| 11 | Low | Docs | Mouse-binding table is stale: wheel 4/5 are documented as prev/next but are now zoom; Ctrl+wheel is undocumented there. |
| 12 | Low | Style | Misindented `else if` in `src/keyevents.c`. |
| 13 | Low | Fullscreen restore | Restore position relies on `winwid->x/y`, which `ConfigureNotify` never updates, so WM-managed moves may restore to a stale position. |
| 14 | Info | Build | Pre-existing `-Wformat-truncation` warning in `feh_edit_inplace_lossless`. |

---

## 1) Single-file directory expansion is applied to batch/query modes

**Severity:** High (silent behavior change, potentially destructive)
**Location:** `src/options.c:876-900`

The new default expands a single local file argument into its containing
directory:

```c
if (finalrun && !opt.start_list_at && !opt.filelistfile && !opt.bgmode
        && (argc - optind == 1) && !path_is_url(argv[optind])) {
    ...
    add_file_to_filelist_recursively(tmp, FILELIST_FIRST);
```

The guard only excludes `--start-at`, `--filelist`, and background mode. It does
**not** exclude list/query/action modes, so `feh-dx` scans and processes the whole
directory:

```
$ env -u DISPLAY ./src/feh-dx --list test/tiny.pbm
feh-dx WARNING: test/warning-no-loader - No Imlib2 loader for that file format
...
NUM  FORMAT  WIDTH  HEIGHT  PIXELS  SIZE  ALPHA  FILENAME
1    png     4000   3000     12M    150k    X     test/huge.png
2    pnm     1      1         1       9     -     test/tiny.pbm
```

```
$ env -u DISPLAY ./src/feh-dx --customlist '%f' test/tiny.pbm
test/huge.png
test/tiny.pbm
$ env -u DISPLAY ./src/feh-dx --loadable test/ok/png
test/ok/gif
test/ok/jpg
test/ok/jpg_exif
test/ok/png
test/ok/pnm
$ env -u DISPLAY ./src/feh-dx --unloadable test/ok/png ; echo $?
1
$ env -u DISPLAY ./src/feh-dx --list --quiet --action 'echo %F' test/tiny.pbm
test/huge.png
test/tiny.pbm
...
```

The last example shows `--action` executing against unrelated sibling files.

Impact:

- `--list`, `--customlist`, `--loadable`, `--unloadable` all report/act on the
  whole directory instead of the requested file.
- `--unloadable` now returns a false non-zero status when sibling files are not
  images.
- `--action` is affected too. Commands like `--action 'rm %F' single.jpg` would
  run against every image in the directory, which is a safety problem.
- It breaks the existing test expectation
  `test/feh.t:193-195`: `feh --list test/tiny.pbm` must have empty stderr, but
  the directory scan emits warnings for non-image files.

Suggested fix: only apply the single-file expansion for actual viewer usage, or
gate it on the absence of batch modes (`opt.list`, `opt.customlist`,
`opt.loadables`, `opt.unloadables`, `opt.index`, `opt.thumbs`, any configured
action, etc.). Add an explicit opt-out flag as well.

## 2) `test/feh.t` does not compile under `use strict`

**Severity:** High (test suite broken)
**Location:** `test/feh.t:9` and `test/feh.t:15`

```perl
my $feh         = "src/${feh_name}";   # line 9 uses $feh_name
...
my $feh_name = $ENV{'PACKAGE'};        # line 15 declares it
```

Under `use strict`, using a lexical before its `my` declaration is a compile
error. Reproduced with a stubbed `Test::Command`:

```
$ PERL5LIB=/tmp/perlstub perl -c test/feh.t
Global symbol "$feh_name" requires explicit package name (did you forget to
declare "my $feh_name"?) at test/feh.t line 9.
test/feh.t had compilation errors.
exit=255
```

Fix: move `my $feh_name = ...` above the `my $feh = ...` line.

## 3) View rotation/flip is lost (or corrupts the image) with `--zoom` / auto-zoom off

**Severity:** High (common option breaks a core new feature)
**Locations:** `src/imlib.c:1926-1956`, `src/winwidget.c:509-518`,
`src/winwidget.c:1270-1281`

`feh_edit_inplace()` now sets the view transform and then calls
`winwidget_render_image(w, 1, 0)`:

```c
w->orient = new_orient;
...
winwidget_render_image(w, 1, 0);
```

Inside `winwidget_render_image()`, when not fullscreen and `resize` is true, the
resize path calls `winwidget_reset_image()`, which now clears the transform:

```c
if (opt.default_zoom) {
    ...
    winwidget_reset_image(winwid);   /* clears orient/flip/mirror */
} else if (!opt.geom_flags && !opt.zoom_mode) {
    ...
    winwidget_reset_image(winwid);
}
```

`opt.default_zoom` is set by the documented `--zoom PERCENT` option
(`src/options.c:708-714`), and `opt.zoom_mode == 0` is reachable from the
“Auto-Zoom” menu/key toggle.

Consequences:

- With `--zoom 50`, `--zoom 100`, etc., pressing Up/Down/flip/mirror sets the
  transform and then immediately clears it again. Rotation appears to do
  nothing (180/flip) or leaves `im_w/im_h` swapped while the transform is gone,
  producing a squashed/mis-cropped image (90/270).
- Turning Auto-Zoom off (`opt.zoom_mode = 0`) has the same effect on the next
  `winwidget_rerender_all(1)` (e.g. the Auto-Zoom menu callback itself).
- Any other `winwidget_render_image(..., 1, ...)` call after a view rotation
  can wipe it.

Suggested fix: separate “reset zoom/pan state” from “clear view transform”
(e.g. only clear transforms on a genuinely new image), or make the
render-image resize branches preserve `orient/flip/mirror` and re-derive
`im_w/im_h` from the actual image plus the transform.

## 4) Menu “Reset” leaves display dimensions swapped after a 90/270° view rotation

**Severity:** High/Medium
**Locations:** `src/menu.c:1286-1294`, `src/winwidget.c:1270-1281`,
`src/imlib.c:1926-1956`

View rotation swaps `im_w`/`im_h` for 90/270° and keeps the actual `Imlib_Image`
unrotated. The Reset handler only repairs dimensions for the old
`has_rotated` (drag-rotation) case:

```c
case CB_RESET:
    if (m->fehwin->has_rotated) {
        m->fehwin->im_w = gib_imlib_image_get_width(m->fehwin->im);
        m->fehwin->im_h = gib_imlib_image_get_height(m->fehwin->im);
        winwidget_resize(...);
    }
    winwidget_reset_image(m->fehwin);   /* clears orient, not im_w/im_h */
    winwidget_render_image(m->fehwin, 1, 0);
```

A view rotation sets `orient` and swaps `im_w/im_h` but leaves
`has_rotated == 0`, so Reset clears `orient` and leaves the swapped dimensions.
The subsequent render uses swapped dimensions with an untransformed image,
which distorts the picture. `FEH_FILE(...)->info->width/height` are also left
swapped.

Suggested fix: give `winwidget_reset_image()` (or its callers) a way to
recompute `im_w/im_h` from the source image, or restore dimensions whenever
`orient` was odd.

## 5) Clipboard image copy mutates the live image format and ignores save failure

**Severity:** Medium
**Locations:** `src/imlib.c:120-155`, `src/menu.c:1364-1370`

```c
imlib_context_set_image(im);
imlib_image_set_format("png");
imlib_save_image(tmp);        /* return value not checked */
...
char *buf = emalloc((size_t) st.st_size);
```

Issues:

- `im` is the live window image (`m->fehwin->im`), so setting its format to
  `"png"` persists after the copy. `feh_edit_inplace()` decides whether to use
  the lossless `jpegtran` path by checking
  `gib_imlib_image_format(w->im)`. After copying a JPEG to the clipboard, that
  check sees `"png"` and rotates using the lossy reload/re-save path instead.
- `imlib_save_image()` failure is not detected; the code then opens/reads the
  file anyway and silently falls back to `xclip` with a missing file.
- The full PNG is read into memory; large images can cause a large allocation
  spike.
- Hard-coded `/tmp` and no `$TMPDIR` handling.

Suggested fix: save from a clone (or restore the original format afterwards),
check save success, and stream the file to the clipboard backend instead of
loading it all.

## 6) `test/mandoc.t` references a man page that is never built

**Severity:** Medium (test failure on machines with `mandoc`)
**Locations:** `test/mandoc.t:23-26`, `man/Makefile:3-8`, `Makefile:27-31`

`man/Makefile` derives targets from `*.pre`, so `man/feh.pre` produces
`man/feh.1`. `make install-man` also depends on `man/feh.1` and copies it to
`feh-dx.1`.

But the updated test does:

```perl
my $feh_name = $ENV{'PACKAGE'} || 'feh';
for my $file ($feh_name) {
    qx{mandoc -Tlint -Werror man/${file}.1};
```

With `PACKAGE=feh-dx`, it validates `man/feh-dx.1`, which never exists (only
`man/feh.1`). The test will fail (non-zero exit from `mandoc` because the file
is missing) on any machine that has `mandoc`.

Suggested fix: rename the man source to `man/feh-dx.pre` and update
`Makefile`/install, or point the test at the actually built `man/feh.1`
(renaming is more consistent with the fork’s naming requirement).

## 7) Interactive X11 tests are stale (`feh` name, titles, `.fehbg`, single-file semantics)

**Severity:** Medium (`make test-x11` path is broken/incorrect)
**Locations:** `test/feh-i.t:39-43,108-130`, `test/feh-scr-i.t:42`,
`test/feh-bg-i.t:20-21,82`

These tests still:

- launch `feh` instead of `src/feh-dx` / `feh-dx` (`StartApp("feh ...")`,
  `system("feh --bg-...")`);
- match windows by `qr{^feh}`, while the code now sets the class/title default
  to `feh-dx`;
- expect titles like `feh [1 of 1] - test/ok/png`;
- delete `test/.fehbg`, while the wallpaper script is now `~/.feh-dxbg`;
- pass single files while assuming only that file is loaded (e.g.
  `feh_start(q{}, 'test/ok/png')` expects `[1 of 1]`, but the new single-file
  default loads all five files in `test/ok`).

Even though `make test` only runs `test/feh.t` and `test/mandoc.t`, these are
part of `make test-x11` and no longer test the fork correctly.

## 8) Drag-rotation (`has_rotated`) ignores view transforms and can desync dimensions

**Severity:** Medium/Low (edge interaction)
**Locations:** `src/winwidget.c:630-634`, `src/events.c:625-650`

`winwidget_render_image()` gives the interactive-rotation path priority:

```c
if (winwid->has_rotated) {
    ... render with winwid->im_angle ...
} else if (winwid->orient || winwid->flip || winwid->mirror) {
    ... view transform path ...
}
```

If an `orient`/`flip`/`mirror` is active when the user enters Ctrl+2 drag
rotation, those transforms are silently ignored, and the MODE_ROTATE handler
recomputes `im_w/im_h` from an untransformed 0° clone, fighting the swapped
display dimensions from a previous 90/270° view rotation. Combining Up/Down
with drag rotation can therefore produce wrong dimensions/orientation.

Suggested fix: apply `orient/flip/mirror` before/alongside the angle rotation,
or reset derived state when entering drag-rotation.

## 9) Transform rendering clones the full image on every render

**Severity:** Low/Medium (performance/memory)
**Location:** `src/winwidget.c:637-670`

When any view transform is active, every render does:

```c
imlib_context_set_image(winwid->im);
src = imlib_clone_image();
... flip/orientate ...
gib_imlib_render_image_part_on_drawable_at_size(...);
```

This happens for every animated frame, every pan/zoom step, and every overlay
redraw. For large images (the repo has a 4000×3000 test image) and animations
this is a full-image copy per frame, which can cause noticeable CPU and memory
churn. It also leaves the Imlib context pointing at the freed clone after
`imlib_free_image()`; subsequent code paths happen to set their own context, but
restoring `winwid->im` as the current context would be safer.

Suggested fix: cache the transformed image and invalidate it when the frame or
transform changes, or render the transform only for the requested region.

## 10) Man page: stray indented period line

**Severity:** Low (formatting)
**Location:** `man/feh.pre:1873`

```
Scroll down
.Pq fine scroll; feh-dx keeps current scaling mode
 .
.It Aq Alt+Left Bq scroll_left_page
```

The line ` .` (leading space) is text, not an mdoc control line, so groff
renders a literal period:

```
Scroll down (fine scroll; feh-dx keeps current scaling mode)
  .
```

Remove the leading space (make it `.` on its own line).

## 11) Man page mouse-binding table is stale

**Severity:** Low (docs)
**Location:** `man/feh.pre:2033-2052`

The binding table still documents:

```
.It 4 Ao mousewheel down Ac Bq prev_img
.It 5 Ao mousewheel up Ac Bq next_img
.It unbound Bq zoom_in
.It unbound Bq zoom_out
```

Actual defaults from `src/events.c:118-121` are wheel 4 = `zoom_in`,
wheel 5 = `zoom_out`, Ctrl+wheel 4 = `prev_img`, Ctrl+wheel 5 = `next_img`.
The later “MOUSE ACTIONS Default Bindings” prose is correct, so the table and
prose contradict each other. Update the table.

## 12) Misindented `else if` in `src/keyevents.c`

**Severity:** Low (style only; no behavior change)
**Location:** `src/keyevents.c:700`

```c
    }
        else if (feh_is_kp(EVENT_toggle_aliasing, state, keysym, button)) {
```

Two extra tabs. It still binds to the preceding `if/else if` chain, so it is
cosmetic, but worth fixing to avoid confusion/lint noise.

## 13) Fullscreen restore can use a stale window position

**Severity:** Low
**Locations:** `src/keyevents.c:809-811`, `src/menu.c:1192-1194`,
`src/events.c:429-459`

The new fullscreen restore stores `winwid->x/y` when entering fullscreen and
reuses them when leaving. `winwidget->x/y` is only updated by `winwidget_move()`,
`winwidget_resize()` while fullscreen, and `winwidget_get_geometry()`.
`feh_event_handle_ConfigureNotify()` updates only size, not position. If the
window manager moved the window (common with floating/tiling WMs), the stored
position may not be the actual pre-fullscreen position. Consider reading actual
geometry (`winwidget_get_geometry`) unconditionally when entering fullscreen.

## 14) Pre-existing build warning

**Severity:** Info
**Location:** `src/imlib.c:2128`

```
warning: ‘%d’ directive output may be truncated writing between 1 and 11 bytes
into a region of size 4 [-Wformat-truncation=]
snprintf(op_value, 4, "%d", 90 * op);
```

Not introduced by the recent changes, but it indicates the `jpegtran` value
buffer cannot hold all theoretical `int` values. An assertion or a wider buffer
would remove the warning.

---

## Things that look correct / are worth keeping

- Default start-at expansion is correctly suppressed for explicit
  `--start-at`, `--filelist`, URLs, directories, and background mode.
- The animation rotation fix (transform at render time) works for the default
  configuration: the animated canvas is re-orientated for every frame instead of
  relying on one-time pixel rotation.
- Fine and coarse scrolling now both pass `force_alias = 0`, matching the claim
  that they keep the current scaling mode.
- The global `Smooth Scaling` toggle and `toggle_aliasing` key use a consistent
  inverted mapping (`force_aliasing = 0` means smooth/anti-aliased), and the
  render path re-applies `opt.force_aliasing` for every window.
- Mouse-edge pointer wrapping removal leaves pan offsets consistent; the
  removed block had no leftover unused locals.
- `make -j4` is clean apart from the known `format-truncation` warning.
