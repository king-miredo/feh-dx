# feh-dx changes

This file tracks the `feh-dx` modifications made on top of this `feh-reloaded` / feh codebase.

## Requested changes (from user)

- Our modifications will go under the name **`feh-dx`**.
- The resulting binary will be **`feh-dx`**.
- The updated man page will be under **`feh-dx(1)`**.
- I want scrollwheel to zoom by default.
- I want to remain on the same file when I change the sort mode.
- I want a menu option to copy the current image to the clipboard, and another menu option to copy the image's path.
- I want the viewer to zoom images to the window size by default (up and down).
- I want the initial window size to be 75% of the screen size, centered.
- I want the default transparent checkerboard pattern to be `#111111` and `#444444`.
- I want the `--start-at` behavior to be the default (so you don't need to use it ever).
- I want up/down to rotate the image (on screen, not on disk).
- I want `-` and `=` to be zoom instead.

## Implementation notes

(Updated as changes are implemented.)


## Implemented changes

### Identity / build outputs
- `help` build switch now defaults to `1` (`config.mk`), so a plain `make` includes built-in `--help` text.
- Renamed package/binary identity to `feh-dx` (`config.mk`: `PACKAGE ?= feh-dx`, version fallback `3.13.1-dx`).
- Build now produces only `src/feh-dx` (no `feh` binary built/installed, to avoid conflicting with plain feh and to keep breaking changes isolated).
- Install target installs executable as `feh-dx` (`/usr/local/bin/feh-dx` by default) and man page as `feh-dx.1` (`man feh-dx(1)`). Makefile install dependency fixed to use `src/feh-dx`.
- Uninstall removes both `feh` and `feh-dx` names where present.
- Updated man page header/name to `FEH-DX(1)` / `feh-dx`.


### Behavior / UX defaults
- **Scrollwheel zoom by default**: mouse wheel up/down now maps to `zoom_in`/`zoom_out` (instead of prev/next image). Ctrl+wheel keeps image navigation (`prev_img`/`next_img`).
- **Stay on same file when changing sort mode**: default `jump_on_resort` changed to off (`0`) in options initialization. Sorting from menu now keeps current image unless `--jump-on-resort` is explicitly enabled.
- **Menu clipboard actions**: added `Copy Image to Clipboard` and `Copy Image Path` entries to file menus (main/single/thumbnail/thumbnail-viewer menus). Clipboard implementation uses external helpers (`wl-copy`, `xclip`, `xsel`) with PNG export for image copy.
- **Zoom-to-window by default (up and down)**: default `zoom_mode` set to `ZOOM_MODE_MAX` so images fit window in both directions unless overridden.
- **Initial window size 75% of screen, centered**: for normal image windows (non-thumbnail, non-fullscreen, no explicit geometry), initial window is sized to 75% of screen and centered (including Xinerama-aware centering).
- **Default transparent checkerboard changed**: default checks now use `#111111` and `#444444` instead of the old gray values.
- **`--start-at` behavior by default for single-file arg**: when a single local file is passed as an argument (and no explicit `--start-at`/filelist/bg mode handling applies), feh-dx loads its containing directory and starts at that file. This expansion is limited to plain viewer invocations; batch/query/output/action modes keep operating on exactly the named files. `--no-dir-expand` disables the expansion for viewer use.
- **Key remaps**:
  - Up/Down now rotate image on screen (mapped to `orient_1` / `orient_3`; non-destructive view rotation path).
  - `-` and `=` now zoom out/in (`zoom_out` / `zoom_in`).
  - Old `reload_minus` / `reload_plus` default keybindings were removed to free `-`/`+` behavior for zoom.

### Notes / caveats
- Clipboard copy depends on external clipboard tools being installed (`wl-copy` for Wayland, `xclip`/`xsel` for X11). The menu action reports a warning if none succeed.
- The source still includes legacy `feh`-named internals/config paths in places (historical codebase), but the requested product/binary/man identity for this fork is now `feh-dx`.
- Build was validated with `make clean && make -j4` in this workspace.

## Round 2 fixes/changes

### Zoom default clarified (fit, not fill)
- Adjusted default auto-zoom behavior so `ZOOM_MODE_MAX` **fits the whole image inside the window** (preserving aspect ratio, no cropping), including when the image is smaller than the window (scales up to fit available space).
- `--zoom fill` / `ZOOM_MODE_FILL` behavior remains available as a configurable option (crops edges to fill window while preserving aspect ratio).
- Updated man page text for `--zoom max|fill` to clarify the difference.

### Fullscreen toggle restores previous window size/position
- Added `old_x/old_y/old_w/old_h` to `winwidget` to remember windowed geometry.
- When entering fullscreen (keybinding or menu), current window geometry is saved.
- When exiting fullscreen, the previous windowed size/position is restored (instead of recreating from image dimensions).

### Spacebar zoom toggle (fit <-> 100%)
- Rebound `zoom_fit` to `Space` (also kept keypad `/` and `/` fallback bindings).
- Space now toggles: if image is already zoomed to fit the available window area, it zooms to 100%; otherwise it zooms to fit the whole image in the available window.
- Removed Space as default `next_img` binding to make room for this behavior.

### Build validation
- Rebuilt successfully with `make -j4` after round 2 changes.

## Config/path separation (feh-dx)
- Switched runtime config lookup to feh-dx-specific paths:
  - `$XDG_CONFIG_HOME/feh-dx/{themes,keys,buttons}`
  - `~/.config/feh-dx/{themes,keys,buttons}`
  - `/etc/feh-dx/{themes,keys,buttons}`
- Stopped reading legacy feh config locations for themes (no `~/.fehrc` migration/read).
- Switched background script output to `~/.feh-dxbg` and made it emit `--no-feh-dxbg` (while still accepting `--no-fehbg` for compatibility).
- Switched install/runtime data paths and desktop/icon naming to feh-dx-specific locations (`share/feh-dx/*`, `share/doc/feh-dx`, `feh-dx.desktop`, icon names `feh-dx.*`).
- Updated X11 app name/icon/title fallback strings to `feh-dx`.

## Documentation updates
- Updated `man/feh-dx.pre` (and generated help/man text source) to document feh-dx behavior changes: default single-file argument loads containing directory/start-at behavior, fit-to-window default zoom (max) vs fill, scrollwheel zoom / Ctrl+wheel navigation, Space toggles fit/100%, Up/Down on-screen rotate, `-`/`=` zoom, fullscreen restore to previous window size/position, 75% centered default window, checkerboard colors, and clipboard menu actions.
- Updated `src/help.raw` to mention feh-dx defaults for `--start-at`, `--auto-zoom/--zoom`, `--no-jump-on-resort`, and checkerboard background.

## Build/install fixes
- Fixed `make install` target dependency (`install-bin` now depends on `src/feh-dx`, not `src/feh`).
- Stopped building/copying a `feh` binary; tests now invoke the package binary name (`src/${PACKAGE}` / `src/feh-dx`).

## Round 3 behavior tweaks
- Disabled mouse pointer wrapping during panning (XWarpPointer edge wrap removed) to avoid XWayland jump/teleport issues.
- Fine scrolling (Ctrl+arrow) and coarse/page scrolling (Alt+arrow) now keep the current scaling mode (no forced nearest-neighbor).
- Fixed animated GIF/animated image rotation: view rotation/flip is applied at render time so it persists across animated frames (instead of being overwritten by the next frame).
- Added Options menu toggle: **Smooth Scaling** (global for session, persists across images). `toggle_aliasing` key now applies globally to all windows.

## Round 4 bug fixes (from `change-analysis.md`)
- **Batch modes no longer expand a single file argument**: `--list`, `--customlist`, `--loadable`, `--unloadable`, `--action`, index/thumbnail, montage and output modes now operate on exactly the named files. Added `--no-dir-expand` to disable the new single-file directory expansion for viewer use.
- **View rotation/flip survives resizing**: `winwidget_render_image()` no longer loses `orient`/`flip`/`mirror` when it resets zoom/placement (this broke rotation with `--zoom PERCENT` or Auto-Zoom off).
- **Reset menu restores dimensions correctly**: after a 90/270° view rotation, Reset now recomputes `im_w`/`im_h` (and file info dimensions), not just for drag rotation.
- **Drag rotation composes with view transforms**: interactive Ctrl+2 rotation now renders the `orient`/`flip`/`mirror` view transform together with the arbitrary angle instead of silently ignoring it.
- **Cached transformed frames**: the transformed image is cached and invalidated on transform/image/animation-frame changes, avoiding a full-image clone on every pan/zoom/overlay redraw.
- **Clipboard image copy**: saves a clone (no longer changes the live image format, which could break lossless JPEG edits), checks `imlib_save_image_with_errno_return()` failure, and honours `$TMPDIR`.
- **Fullscreen restore geometry**: queries the real window geometry before saving, so WM-moved windows restore to their actual position.
- **Cleanup**: fixed `test/feh.t` `use strict` compile error, renamed the man source to `man/feh-dx.pre` so `test/mandoc.t` checks the page that is actually built, fixed a stray `.` in the man page and the stale mousewheel binding table, removed a misindented `else if`, and silenced the pre-existing `op_value` truncation warning.
- **X11 test scripts** now invoke `feh-dx`, expect `feh-dx` titles, use `.feh-dxbg`, and pass `--no-dir-expand` where single-file behavior is assumed.
- Note: the screenshot-baseline X11 tests (`test/feh-scr-i.t`) need their reference images regenerated for the new 75% default window and scroll/rotation defaults.

## Round 5 fixes (smoke-test findings)

- **Fullscreen exit now restores the window position reliably.**
  - `winwidget_move()` always issues the move and now also sends EWMH
    `_NET_MOVERESIZE_WINDOW` with `StaticGravity`, so `x`/`y` refer to the
    client area.  Some window managers (notably KWin on Wayland/XWayland)
    treat plain `XMoveWindow` coordinates as frame coordinates and offset the
    window by its titlebar height; this affected the saved position.
  - `winwidget_show()` now waits for `MapNotify` instead of returning on the
    first `StructureNotify` event (which could be a `ConfigureNotify`).
  - The fullscreen keybinding and menu action re-apply the saved position
    after the window has been mapped.
- **Clipboard image copy fixed.**  When `$TMPDIR` was set without a trailing
  slash, the temporary path was built as e.g. `/tmpfeh_...png`, so saving the
  PNG failed and the menu reported that no clipboard helper was available.
  The temporary directory now gets a trailing slash before calling
  `feh_unique_filename()`.  Verified with `wl-copy` under KWin/Wayland.

## Round 6: deferred directory scanning and menu key hints

- **Background directory scanning / loading feedback.**
  - Directory enumeration (and any required fallback `stat()` calls) now runs in a background worker
    thread instead of blocking startup.
  - The normal viewer window is created immediately with a checkerboard background and status text
    (e.g. `(... files found, scanning...)`) while the directory is being scanned.
  - The first loadable image found is previewed as soon as possible and kept as the current image
    when the scan finishes (unless `--start-at` selects another file).
  - Scan progress is shown in the window title and centered status text; the busy cursor is used
    during scanning.
  - Batch modes (`--list`, `--customlist`, `--index`, thumbnails, montage, background, output,
    actions, etc.) still use synchronous file-list preparation.
  - Directory walks use `d_type` from `readdir()`/`scandir()` to classify regular files and
    directories without a per-entry `stat()`.  This removes a slow metadata round-trip per file on
    remote filesystems; `DT_UNKNOWN`, symlinks and other types still fall back to the full
    `stat()` path.
  - While a slow directory listing is in progress (for example on kio-fuse), the status text and
    title now say `Listing directory...` with elapsed seconds instead of showing an apparently
    frozen scan counter.
- **Configured key bindings in menus.**
  - Menu items now show the active binding(s) from the feh-dx key configuration, right-aligned
    (for example `Exit    Esc, q`, `Reload    r`, `Fullscreen    f`).
  - Added an Options menu toggle, **Show Keybindings**, to hide/show the hints at runtime.
  - Added `--menu-keys` (default) and `--no-menu-keys` command-line options.
  - Hints are generated from the live `keys[]` table, so custom bindings from the feh-dx keys file
    are reflected automatically.
- **Build validation:** `make -j4` completes without warnings.

## Round 7: non-blocking image loading and slideshow menu

- **Asynchronous image loading.**  Images are now decoded in a forked child process and transferred
  back to the viewer through a shared memory file descriptor, so the UI keeps responding and the
  previous image stays visible while the next one loads.
  - Progress is reported while the file is being read (including HTTP transfers via libcurl) and
    while it is being decoded.  For the first ~200 ms nothing is shown, so ordinary local loads
    remain flicker-free.
  - The window title and a centered overlay show `Loading file... 3.1 / 8.0 MB (39%)` followed by
    `Decoding file... 42%`.  Redraws reuse a cached copy of the image underneath the status text.
  - Navigating to the next/previous image, jumping, reloading or closing the window abandons the
    pending load immediately (SIGTERM, then SIGKILL after two seconds as a fallback).  `Esc` keeps
    its normal quit behavior and never cancels a load.
  - Failed or ignored images are removed from the list and the search continues in the same
    direction, as before.
  - Animated images transfer their frame count, delay and previous-frame state, so animation keeps
    working with the process-isolated loader; later frames are still decoded lazily by the parent.
  - Explicit reloads (`r`, the Reload menu entry, `--reload` timers and inotify updates) use the same
    asynchronous path in the slideshow viewer.
- **Enter advances to the next image.**  `Return` is now part of `next_img` (together with
  `Right`/`n`).  `action_0` stays available on `0` and `KP 0`, so `--action` still works.
- **Slideshow options in the menu.**  The right-click menu now has a Slideshow submenu with:
  - Pause/continue (same as `h`),
  - Delay presets from 0.5 s to 60 s (or Off),
  - On Last Slide: Loop, Hold or Quit,
  - Next Image and Previous Image.
- **Build validation:** `make -j4` completes without warnings.

## Round 8: faster startup on remote filesystems and image cache

- **Window appears and the named image is decoded before the directory scan.**
  When a single file is passed as the only argument, feh-dx used to `stat(2)`
  it on the main thread before mapping the window.  On kio-fuse/sftp that stat
  can block for as long as the directory listing, so the viewer window did not
  appear at all until the remote side answered.  The window is now mapped
  before the first status text is drawn, and the exact file argument is decoded
  immediately while its containing directory is scanned in the background for
  navigation.  Speculative preview failures (for example when the argument is
  actually a directory) are kept quiet; the scanner reports real problems.
  `--start-at` previews are likewise started from the scan poll instead of
  before the first window flush.
- **No working-directory font probes before the window maps.**  The bundled
  fonts are now loaded by absolute path.  Imlib2 probes a bare font name
  relative to the current directory before searching the font path, which on a
  slow network mount could block the first window until the directory listing
  was fetched.  This affected every image type, not just animated GIFs.
- **Decoded image cache.**  Decoded images are kept in an LRU cache
  (128 MiB by default).  Navigating back to a recently viewed file installs
  the cached pixels immediately, without a load job or a filesystem
  round-trip.  Animated images cache their first composed frame plus the
  animation state, so playback resumes from the first frame without a partial
  loop.  Converted/temporary animation files and images larger than half the
  cache budget are not cached.
- **Title bar `[cached]` marker.**  An image restored from the cache is marked
  in the window title, so a file that changed on disk and therefore still
  shows the old contents is explained.  `r`, the Reload menu entry and
  `--reload`/auto-reload drop the cache entry and re-read the file; ordinary
  navigation to the same path uses the cached copy.
- **`FEH_IMAGE_CACHE_MB`** controls the cache budget in MiB (`0` disables it).
  The cache is freed on exit.

## Round 9: keep the first image out of the directory scan's way

- **The directory scan no longer competes with the first image.**  With a
  single-file argument, the background directory walk used to start together
  with the image load.  On a 20,495-entry kio-fuse/sftp folder the scan kept
  the share busy: the file's first read took ~0.8 s, the decoder's reopen
  waited 3.3 s behind the `scandir`, and its read took another 6.2 s, so the
  image only appeared after ~10 s.  The walk is now held until the first image
  is installed, the load fails, or the argument turns out to be a directory;
  it then runs while the image is already on screen.  Measured on the same
  file/folder: ~0.6 s from launch to visible image, with the 22 s listing
  happening afterwards instead of on top of it.
- **The named file is transferred once.**  The loader used to read the whole
  file for the progress bar and then let Imlib2 read it again.  Files up to
  64 MiB are now kept in memory and decoded from there
  (`imlib_load_image_mem` / `imlib_load_image_frame_mem`), falling back to the
  path for larger files or formats that need a real file.  This removes the
  second transfer and the "100 % but nothing happens" pause; the progress
  overlay now moves straight from reading to decoding.  Later frames of an
  animation are still loaded from the path.
- **The title keeps the file name while scanning.**  Once an image was on
  screen, the scan status replaced the whole title (`feh-dx (listing
  directory... 12s)`) until the listing finished.  The title is now the normal
  title template plus the scan state, so the file name (and `[cached]`) stay
  visible; a custom `--title` is honoured too.  The position shows `[0 of 0]`
  until the scan completes, because the position is not known before the list
  is built.

## Round 10: menu polish, random mode, window sizing

- **The info menu reports the real file size.**  Files whose metadata was
  filled in from the decoded image never went through `stat`, leaving the size
  at `-1` and the menu at "0Kb".  The size is now looked up lazily.
- **Checkbox and radio state is repainted.**  Activating a menu entry hides the
  menu before applying the change, so toggles changed while the menu's pixmap
  was unmapped and stayed visibly stale until the pointer moved.  The menu is
  now marked for a full repaint when hidden; changing the slideshow delay or
  the on-last-slide mode shows the new selection on the next open.
- **No more `[0 of 0]` during the scan.**  While the `--start-at` file (or the
  single named file) is on screen but not yet part of the filelist, the default
  title drops the position instead of showing `[0 of 0]`.  Custom `--title`
  templates are left alone.
- **`-z` starts on a randomized image.**  The preview shown while the scan runs
  used to be the first entry the directory walk found, so `feh-dx -r -z` always
  opened the same picture.  With `--randomize`, previews wait up to 200 ms for
  the listing; a quick scan yields a genuinely shuffled first image, and a
  slow one falls back to a random entry already found instead of delaying
  startup.
- **Wrapping no longer reshuffles.**  The list is shuffled once; going from the
  last image back to the first keeps the order.  `Ctrl+r` (and Sort List ->
  Randomize) draws a new order explicitly and stays on the current file unless
  `--jump-on-resort` is set.  The menu entry now shows its key hint.
- **Configurable window size and classic window mode.**  `--window-size`
  (1-100, default 75) and `FEH_WINDOW_PERCENT` choose the initial window size;
  `--window-mode fit` and `FEH_WINDOW_MODE=fit` size the window to the image
  like classic feh.  `scale` remains the default.

## Round 11: background preloading of the next image

- **Preload the next image in slideshow mode.**  After the current image is
  displayed (and the directory scan has settled), the next entry in the current
  viewing direction is decoded in a background child and stored in the decoded
  image cache.  Pressing next then hits the cache instead of touching the
  filesystem or decoding again.  If an image is viewed after moving backwards,
  the previous entry is preloaded instead, so browsing works in both
  directions.
- **No wasted work while key-repeating.**  Preloading starts after a short
  (50 ms) delay, so rapid navigation does not fork a decoder for every skipped
  file.  If next/prev is pressed while the preload of that exact target is
  still running, the job is promoted to the foreground load instead of being
  cancelled and restarted.
- **Safe around filelist changes.**  Any preload host is cancelled before
  sorting, randomizing, reloading, removing files or closing the window.  A
  preload that fails to decode is discarded silently and normal navigation
  still skips it as usual.  Preloading is disabled when the decoded cache is
  disabled (`FEH_IMAGE_CACHE_MB=0`), and can be turned off with
  `--no-preload-next` (`--preload-next` re-enables it).
- **Paused slideshows stay paused.**  While a background load/preload keeps
  timers running, the slide-change and auto-reload timers now defer themselves
  when paused instead of advancing the slideshow.

## Round 12: canceled-load feedback and low-resolution previews

- **Short grace period before cancelling a load.**  Navigating away from a
  freshly started load no longer cancels it immediately.  The load gets 50 ms
  to finish; if it completes in time the image is shown briefly, then the
  queued navigation continues.  Rapid key repeat keeps at most one queued
  target and navigates relative to it.
- **Skipped-file feedback.**  Files whose loads are abandoned are collected while
  the new target loads.  The status overlay lists their file names and the
  window title shows the skipped count together with the current filelist
  position (`[17 of 120] - name`).  After the next image appears the status
  briefly shows the skipped names (for example `Skipped: a.jpg, b.jpg`) before
  clearing.
- **Low-resolution preview cache.**  Every image placed in the decoded cache
  also gets a separate downscaled copy (max dimension 256 px, 16 MiB default,
  `FEH_PREVIEW_CACHE_MB`, disabled when the main cache is disabled).  When
  loading a file that is no longer in the full cache but still has a preview,
  the preview is shown as a placeholder until the full image arrives.  Previews
  are dropped together with their cache entry on reload.
- **Docs:** man page updated for the grace period, skipped-name feedback and
  preview cache.  `TODO.txt` cleared of both completed items.

## Round 13: animation frames decode from memory

- **Remote animations no longer refetch the file for every frame.**  Animated
  files up to 64 MiB keep their encoded bytes in the animation state, and
  `feh_anim_step()` decodes later frames with `imlib_load_image_frame_mem()`.
  The loader child passes the bytes to the parent through the same shared
  memory buffer as the first frame.  Local and mounted-remote animations thus
  avoid reopening the path for every frame; HTTP URLs still play from their
  local temporary download.  Animations larger than the limit, or loaded
  without an available buffer, fall back to loading frames from the path.
- **Shared buffer in the decoded cache.**  The encoded bytes use reference
  counting, so cache entries and the active animation share one copy.  The
  cache size accounting includes the buffer, and very large buffers are not
  cached if they would exceed half the cache limit.
- **Docs:** man page updated. `TODO.txt` cleared of the completed remote
  animation item.

## Round 14: animation frame stepping

- **Step through animation frames.** `,` steps to the previous frame and `.`
  steps to the next frame; both pause playback and wrap at the ends.
  Backward steps rebuild the canvas from frame 1 so disposal and overlay
  frames look correct; this uses the in-memory encoded file when available.
- **Playback toggle.** `/` pauses or continues animation playback (it is no
  longer a `zoom_fit` fallback; Space and keypad `/` remain bound to
  `zoom_fit`). New key actions: `prev_frame`, `next_frame`,
  `toggle_animation`.
- **Source tarball script.** `scripts/make-source-tarball.sh` packs the git-tracked files (with local edits) into `feh-dx-source.tar.gz` under a `feh-dx/` folder, so you can build on other machines.
- **Frame counter in title.** While an animation is paused, the window title
  shows ` [Frame N/M]`.
- **Paused animation pauses the slideshow.** While the displayed animation is
  paused, the slideshow auto-advance timer does not change images.
- **Docs:** man page and `--help` updated.

## Round 15: status overlay keeps current zoom

- **Zooming during the skipped message no longer restores the old view.**
  Redrawing the image now refreshes the cached status background and keeps the
  active status overlay visible. When the message clears, the current zoomed
  view stays on screen.
- **Status messages moved to the top-left corner.** Loading, skipped and other
  status messages no longer appear in the center of the window.

## Round 16: audit batch 1 (keys, buttons, options docs)

- **Clipboard actions are bindable.** Added key actions `copy_image` and
  `copy_path` (unbound by default). Menu key hints now use them. Both run the
  same clipboard code as the menu entries.
- **`--jump-on-resort` added.** Restores jumping to the first image after a
  resort; `--no-jump-on-resort` remains the default.
- **Docs aligned with code.**
  - `src/help.raw`: fixed default keys (Enter = next image, Space = fit/100%
    toggle, `=`/`-` zoom, Up/Down rotation, Page Up/Down direction, animation
    keys, scrolling keys), listed unbound actions, added `--jump-on-resort`,
    `--menu-keys`/`--no-menu-keys`, and corrected `--zoom` wording.
  - `man/feh-dx.pre`: corrected rotation symbols, Page Up/Down directions,
    mousewheel labels, reload key headings (unbound), removed duplicate
    `zoom_in`/`zoom_out` button lines, added `randomize` (`Ctrl+r`), copy
    actions, `--jump-on-resort`, and updated `--zoom` text.
- **Audit plan:** added `feh-dx.audit.md` to record agreed findings and fixes.

## Round 17: audit batch 2 (menus, options, window sizing/zoom)

- **Auto-Zoom off no longer resizes the window.** Window-to-image sizing now
  only happens with `--window-mode fit`. With scale mode and Auto-Zoom off,
  the image is shown at 100% (or the `--zoom` percent) in the current window.
- **File > Reset keeps window size.** Reset still restores image dimensions
  after rotation, but no longer calls `winwidget_resize` directly.
- **Correct edit/view labels.** Single-window and thumbnail-viewer menus now
  say "Change View" unless `--edit` is used.
- **Thumbnail overview actions use the selected thumbnail.** Copy Image, Copy
  Image Path, Save Image, and Background now act on the selected image file
  instead of the thumbnail sheet. The `copy_image` / `copy_path` key actions
  use the same code.
- **`--scale-down` is shrink-only.** Large images shrink to fit the window;
  small images stay at 100% even with fit-to-window zoom. Docs and help
  updated.
- **Window sizing fixes.** Default window sizing uses the active Xinerama
  screen size. Docs/help now list the options ignored by `--window-size`, the
  loading-window resize note, and the `percent`/`image` mode aliases.
- **Freeze Window Size menu matches key `g`.** The checkbox checks only
  width/height flags, toggling keeps X/Y position flags, and the window is
  re-rendered after the change.

## Round 18: clipboard keys, --thumbnails note

- **Default clipboard keybinds.** `Ctrl+c` copies the image, `Ctrl+Shift+c`
  copies the image path. Man page and `help.raw` updated.
- **`TODO.txt`:** noted that `--thumbnails` on recursive folders tries to build
  one huge contact sheet and fails on known imlib2 image size limits; it needs
  a paged or virtual layout.

## Round 19: audit batch 3 (loading, cache, animation, preload, reload)

- **No copying or saving a preview placeholder.** Copy Image and Save Image
  show "Wait for the image to finish loading" in the status line while the
  low-resolution preview is on screen.
- **Cache cleanup.** `feh_image_cache_drop()` now always drops the preview
  entry too, including for images too large for the main cache.
- **Loader fixes.** HTTP downloads no longer double-close the temp fd or cache
  a failed result. dcraw closes its temp fd in the parent and waits for its own
  child; ImageMagick closes the temp fd on fork failure.
- **Preload handover errors.** If a background preload job is handed to the
  foreground and fails, its error is now printed unless `--quiet` is set.
- **Cancel escalation for orphaned load jobs.** Orphans are reaped and get
  SIGKILL after the 2 s timeout through a timer, instead of only on the next
  job or at exit.
- **Animation loop reset.** Starting a new loop frees the saved
  disposal=previous frame, so a wrap cannot restore stale pixels.
- **Preload respects last-slide mode.** With `--on-last-slide hold` or `quit`,
  the preloader no longer wraps to the first/last image.
- **Slideshow reload is always asynchronous.** The menu and key reload paths in
  the slideshow window never fall back to `feh_reload_image()`. Thumbnail
  viewer and multiwindow keep their old path for now.
- **`--image-cache-size MB` added.** Sets the decoded image cache size and
  overrides `FEH_IMAGE_CACHE_MB`; `0` disables the cache. Man page and
  `help.raw` updated, and the preview cache docs no longer say "cached image".
- **Background `--reload` scan.** In the slideshow viewer, the reload timer now
  rescans in the background thread (reusing the startup scanner), keeps the
  current image visible, shows "Rescanning..." in the status line, and reuses
  the async reload path.

## Round 20: audit batch 4 (code sanity)

- **Caption Backspace guard.** Backspace on a NULL or empty caption no longer
  steps before the string and corrupts memory.
- **Thumbnail random guard.** The random key in thumbnail mode no longer
  divides by zero when the list has one file.
- **Background timers while paused.** Timer gating now checks the whole timer
  list and keeps `SCAN_POLL`, `RELOAD_SCAN_POLL`, `PRELOAD_START`,
  `PRELOAD_POLL`, and `LOAD_ORPHAN_REAP` running while paused or dragging.
- **Inotify safety.** `inotify_fd` defaults to -1, select checks require
  `auto_reload`, and the handler skips windows with no file and empty event
  names.
- **`TODO.txt`:** cleared the keybind, docs-match, and general sanity items.

## Round 21: scrolling thumbnail grid

- **New `--thumbnails` grid.** Replaced the static contact sheet with a
  responsive vertical scrolling grid. It opens at 75% of the screen by default,
  honors geometry and fullscreen, reflows columns on resize, and draws only
  visible tiles. Thumbnails decode, scale, crop, apply alpha, and use the XDG
  thumbnail cache in background worker processes (up to four jobs at once).
  Cache stays off unless `-P` is set.
- **Grid interaction.** Left click selects; double-click or Enter opens the
  linked viewer. Right-click selects the tile under the pointer and opens the
  grid menu; an empty-area right-click uses the current selection. The wheel
  scrolls vertically. Selection highlight covers the tile and its label; hover
  does nothing.
- **New configurable keys.** Added `grid_left`, `grid_right`, `grid_up`,
  `grid_down`, `grid_page_up`, `grid_page_down`, `grid_first`, `grid_last`,
  `grid_open`, and `toggle_thumbnails`. `render` still opens the selection;
  `r` rescans. Removal and deletion reflow the grid.
- **Linked viewer and grid swap.** Opening a tile hides the grid and shows one
  linked slideshow viewer; closing either window reveals the other if it
  exists. `q`/Escape/Exit closes all. The viewer uses `--thumb-title`, shares
  the grid filelist, updates grid selection and scroll position on navigation,
  and supports async loading, preload (paused while hidden), inotify reload,
  rotation, zoom, remove/delete, and sorting. The viewer File menu has a
  "Thumbnails" entry.
- **Grid menu and rescan.** The grid File menu now has View Image, Rescan, Sort
  List, Save Image, Save List, Copy Image, Copy Image Path, Background, Close,
  and Exit (Reset and Resize Window removed). Rescan uses the background
  scanner, keeps the selected file when present, and shows status. Startup
  `-t` scanning also uses the background scanner, and single-file `-t` expands
  the folder and selects that file.
- **Option behavior.** Kept grid thumbnail size (default 60 px), `-y`, `-E`,
  `-X`, `-s`, `-a`, font, `--index-info` (default `%n`), and `-P`. Fixed `-t`
  overwriting an earlier `--index-info`. `--limit-width`, `--limit-height`,
  `--output`, and `--output-only` now apply only to index/montage;
  `--thumb-redraw` is accepted but ignored by the grid. `--start-at` still
  applies. The grid does not auto-refresh on file changes; the viewer keeps
  inotify reload.
- **Live-test fixes.** Start the background scanner when the grid opens from a
  pending scan, so startup does not stick on `Scanning...`. Draw the selection
  tint through an alpha image so it blends over the thumbnail and label instead
  of replacing the cell.
- **Docs and TODO.** Updated `help.raw`, man page, and audit notes. Cleared the
  recursive `--thumbnails` item from `TODO.txt`.

## Round 22: compact grid labels and single-window grid/viewer

- **Compact long labels.** Grid labels now use a grid-specific wrapper that
  wraps at the label width and breaks long unbroken file names at character
  boundaries. Both label measurement and drawing use the same wrapper, so long
  filenames wrap onto multiple lines instead of widening grid cells.
- **One window for grid and viewer.** The thumbnail grid and its viewer now
  share one window. Switching to the viewer changes the window type and mode in
  place; switching back to the grid reuses the same window and keeps selection,
  filelist, fullscreen state, and geometry. The hidden second viewer window and
  grid/viewer reveal-on-close swap were removed. Active loads, preloads,
  inotify watches, and slideshow timers are stopped while the grid is shown,
  and a pending initial scan can finish into the grid without loading an image.
- **Thumbnail menu in normal slideshow.** File > Thumbnails is always available
  in the slideshow File menu (not only with `-t`), and opens the grid in the
  current window. `t`/toggle_thumbnails switches the same window both ways.
- **Docs.** Updated man page and `help.raw` for grid labels, single-window
  switching, and the Thumbnails menu entry.

## Round 23: fix corrupt selection highlight

- **Corrupt pixels in selected grid tiles.** `imlib_create_image()` does not
  clear its pixels. Drawing a thumbnail leaves blending enabled, so the
  semi-transparent selection tint was blended onto stale memory instead of
  replacing it. This showed garbage strips and wrong colours inside the
  selected tile, especially with some layouts and scales. The tint fill now
  disables blending first, so every tint pixel is overwritten before the tint
  is blended onto the cell.

## Round 24: code sanity audit of the grid changes

- **Timers no longer outlive a destroyed window.** `winwidget_destroy()` only
  removed timers pointing at the window in one multiwindow reload case. A
  pending `SCAN_POLL` (or another timer) could fire after the window was freed,
  for example when a viewer was switched to the grid during a scan and then
  closed. All timers with that window's data are now removed on destroy, and
  `feh_remove_timer_by_data()` removes every matching timer instead of only the
  first.
- **Preview temp node cleanup.** Closing or switching a viewer to the grid now
  frees the temporary `--start-at` preview node if it owns it, instead of
  leaving it allocated.
- **Thumbnail cache writer fixes.** `feh_png_write_png_fd()` now closes the fd
  itself on `fdopen()` failure and returns `-1` on errors instead of `0` (which
  the caller treated as success and renamed an empty/corrupt temp file). The
  caller no longer closes the already-closed temp fd a second time.
- **Checks:** rebuilt normally; ran the grid, viewer swap, rescan, cache write,
  removal and delete paths under headless Xvfb with AddressSanitizer +
  UndefinedBehaviorSanitizer and with Valgrind. No errors, invalid accesses,
  uninitialised reads, or definite leaks were reported.

## Round 25: CI workflow fixes

- **Test fixtures updated for the fork name.** `test/no-loadable-files` and
  `test/no-loadable-files.help` now expect `feh-dx:` and `feh-dx --help`,
  matching the renamed binary.
- **Inotify cleanup in non-display modes.** `feh_clean_exit()` now closes
  `inotify_fd` only when it was opened, so list mode with `inotify=1` no longer
  reports `inotify close failed`.
- **Build with `verscmp=0`.** Added `-D_DEFAULT_SOURCE` to `CFLAGS`, so
  `DT_REG`/`DT_DIR` are available for the directory scanner on glibc when
  `_GNU_SOURCE` is not defined by `HAVE_STRVERSCMP`.
- **Workflow updated.** Uses `actions/checkout@v5`, installs `mandoc` so the
  man page lint test runs, stops the matrix job on the first failed build/test,
  and disables fail-fast across matrix entries. All four `inotify`/`verscmp`
  combinations were built and tested in a clean Ubuntu container.

