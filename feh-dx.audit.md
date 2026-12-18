# feh-dx audit plan

Durable record of the codebase review. Each finding is discussed with the
user, then recorded here with its decision and fix status.

## Batch 1: docs vs code (keys, buttons, options)

| # | Finding | Decision | Status |
|---|---------|----------|--------|
| 1 | Clipboard menu actions had no key actions or key hints | Add `copy_image` and `copy_path` actions, unbound by default | Fixed |
| 2 | `src/help.raw` default keys were stale | Update `help.raw` to match code | Fixed |
| 3 | `help.raw` and man showed `+`/`-` as reload keys | Document reload actions as unbound; `=`/`+` and `-` are zoom | Fixed |
| 4 | Rotation docs had `<`/`>` swapped | Keep code; man/help now say `Up, >` = clockwise, `Down, <` = counterclockwise | Fixed |
| 5 | Page Up/Page Down docs were reversed | Keep code; docs now say Page Up = `jump_back`, Page Down = `jump_fwd` | Fixed |
| 6 | Mousewheel labels said down = zoom in | Fix labels: wheel up = zoom in, wheel down = zoom out; remove duplicate unbound zoom lines | Fixed |
| 7 | Man page had no `randomize` key entry | Add `Ctrl+r` entry to man and help | Fixed |
| 8 | `--jump-on-resort` was referenced but did not exist | Add `--jump-on-resort` option and docs | Fixed |
| 9 | `--zoom PERCENT` docs said fullscreen/fixed geometry only | Document actual behavior (sizes normal window; sets zoom in fullscreen/fixed geometry; auto-zoom limits it) | Fixed (docs only) |

### Notes from batch 1

- The user does not like the current `--zoom PERCENT` behavior (it resizes a
  normal window to the scaled image). It is documented for now. Revisit the
  intended behavior later.
- Related open question: turning Auto-Zoom off (`Z` or menu) can resize a
  normal window to the image because the render path treats
  `!opt.zoom_mode` like classic fit-window mode. Review together with the
  window sizing/zoom batch.
- `help.raw` is compiled into `--help` output (`Makefile` rule `help.inc`).

## Batch 2: menus, option defaults, window sizing/zoom

| # | Finding | Decision | Status |
|---|---------|----------|--------|
| 1 | Auto-Zoom off treated scale mode as fit mode and resized the window to the image | Only `--window-mode fit` resizes the window to the image | Fixed |
| 2 | File > Reset resized the window only after rotation | Update dimensions and render; do not resize directly | Fixed |
| 3 | Single-window and thumbnail-viewer menus always said "Edit in Place" | Use "Change View" unless `--edit` is set | Fixed |
| 4 | Thumbnail overview copy, save, and background actions used the thumbnail sheet | Act on the selected thumbnail's file | Fixed |
| 5 | `--scale-down` did nothing with default fit-to-window zoom | Make it shrink-only: large images shrink to fit, small images stay at 100% | Fixed |
| 6 | Window sizing docs and Xinerama sizing | Document option interactions and `percent`/`image` aliases; use the active Xinerama screen size | Fixed |
| 7 | Freeze Window Size menu differed from key `g` | Use width/height flags only, keep position flags, and re-render | Fixed |

## Batch 3: loading, cache, animation, preloading, reload

| # | Finding | Decision | Status |
|---|---------|----------|--------|
| 1 | Copy/Save during a preview placeholder acted on the low-resolution preview | Show "Wait for the image to finish loading" in the status line; do not copy or save the preview | Fixed |
| 2 | `feh_image_cache_drop()` skipped the preview cache when the full entry was missing | Always drop the preview entry too | Fixed |
| 3 | `feh_http_load_image()` closed the same fd twice on failure and stored NULL in the conversion cache | Let `fclose()` close the fd; cache only a valid path | Fixed |
| 4 | `feh_dcraw_load_image()` leaked the temp fd and reaped any child; ImageMagick fork failure leaked the fd | Close the fd in the parent, wait for `childpid`, and close on fork failure | Fixed |
| 5 | A preload job handed to the foreground kept `quiet=1`, so load errors were hidden | Report the load error when a quiet job fails in the foreground | Fixed |
| 6 | Cancelled jobs were moved to the orphan list, so the 2 s SIGKILL escalation and reaping did not run | Track orphan cancel time, escalate to SIGKILL, and drive it with a timer | Fixed |
| 7 | Animation loop wrap kept `prev_im` from the end of the previous loop | Free/reset saved previous-frame state when frame 1 starts a new loop | Fixed |
| 8 | Preload wrapped to the first/last image even with `--on-last-slide hold|quit` | Wrap the preload target only with `--on-last-slide resume` | Fixed |
| 9 | Decoded cache only used by slideshow; menu reload used the blocking loader in some cases | Leave thumbnail viewer and multiwindow behavior as is. Slideshow reload (including menu) never uses the blocking path | Fixed (slideshow) |
| 10 | Cache size was env-only and preview docs implied cached images only | Add `--image-cache-size` (overrides `FEH_IMAGE_CACHE_MB`); fix preview wording | Fixed |
| 11 | `--reload` rebuilt the filelist synchronously in the main loop | Reuse the background scanner for slideshow `--reload` and update the status line while it runs | Fixed |

### Notes from batch 3

- Preview placeholders only exist in the slideshow viewer; copy path still works
  during a placeholder because it does not use the preview pixels.
- `--image-cache-size 0` disables the decoded cache and its preview cache.
- Thumbnail viewer and multiwindow still use the synchronous reload path for now;
  they are planned for a wider rework.
- `--reload` still uses the old synchronous rebuild for `--filelist` and for
  non-slideshow windows.

## Batch 4: general code sanity checks

| # | Finding | Decision | Status |
|---|---------|----------|--------|
| 1 | Caption Backspace on an empty caption wrapped `cpos` and wrote before the string | Ignore Backspace when the caption is NULL or empty | Fixed |
| 2 | Random key in thumbnail mode divided by zero when `filelist_len == 1` | Only pick a random target when there is more than one file | Fixed |
| 3 | Paused or dragging viewer blocked `RELOAD_SCAN_POLL`, `LOAD_ORPHAN_REAP`, and `PRELOAD_POLL`, and only the first timer name was checked | Run background timers independent of pause and check the whole timer list | Fixed |
| 4 | Inotify code tested `inotify_fd` without `auto_reload`, default fd was 0, and the handler dereferenced `window->file` unchecked | Default `inotify_fd` to -1, guard with `auto_reload`, and skip windows without a file or with an empty event name | Fixed |

### Notes from batch 4

- All key actions are configurable through the keys file. Menu-only options
  without key actions: `Show Keybindings`, `Keep HTTP Files`, and the Slideshow
  Delay / On Last Slide radios.
- Still open: high framerate GIF slowdown at large zoom, and the `--zoom
  PERCENT` behavior question from batch 1.

## Batch 5: scrolling thumbnail grid

| # | Finding | Decision | Status |
|---|---------|----------|--------|
| 1 | `--thumbnails` built one huge contact sheet and failed on recursive folders | Replace with responsive vertical scrolling grid of visible tiles; background decode/cache jobs | Fixed (live-tested in Xephyr) |
| 2 | Grid keys, mouse selection, and viewer linkage were fixed to old sheet behavior | Add configurable grid actions, click/double-click/right-click rules, linked slideshow viewer, and grid/viewer swap | Fixed (live-tested in Xephyr) |
| 3 | Grid menu and rescan used old sheet actions | Rebuild grid File menu; background rescan keeps selection and shows status; single-file `-t` expands its folder | Fixed |
| 4 | `-t` overwrote earlier `--index-info`, and grid-related flags mixed index/montage behavior | Preserve earlier `--index-info`; keep grid default `%n`; limit width/height/output to index/montage; accept but ignore `--thumb-redraw` for grid | Fixed |

### Notes from batch 5

- Kept `--index` and `--montage` unchanged.
- Grid cache stays off by default and `-P` enables it (up to 1024 px).
- Grid does not auto-refresh on file changes; the viewer mode keeps inotify reload.
- Round 22: grid and viewer share one window; long labels wrap without widening tiles; File > Thumbnails works in normal slideshows.

## Next review areas

- High framerate GIF playback slowdown at large zoom (needs profiling).
- `--zoom PERCENT` behavior (open from batch 1).
