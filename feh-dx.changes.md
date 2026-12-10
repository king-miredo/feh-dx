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
- **`--start-at` behavior by default for single-file arg**: when a single local file is passed as an argument (and no explicit `--start-at`/filelist/bg mode handling applies), feh-dx loads its containing directory and starts at that file.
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
- Updated `man/feh.pre` (and generated help/man text source) to document feh-dx behavior changes: default single-file argument loads containing directory/start-at behavior, fit-to-window default zoom (max) vs fill, scrollwheel zoom / Ctrl+wheel navigation, Space toggles fit/100%, Up/Down on-screen rotate, `-`/`=` zoom, fullscreen restore to previous window size/position, 75% centered default window, checkerboard colors, and clipboard menu actions.
- Updated `src/help.raw` to mention feh-dx defaults for `--start-at`, `--auto-zoom/--zoom`, `--no-jump-on-resort`, and checkerboard background.

## Build/install fixes
- Fixed `make install` target dependency (`install-bin` now depends on `src/feh-dx`, not `src/feh`).
- Stopped building/copying a `feh` binary; tests now invoke the package binary name (`src/${PACKAGE}` / `src/feh-dx`).

## Round 3 behavior tweaks
- Disabled mouse pointer wrapping during panning (XWarpPointer edge wrap removed) to avoid XWayland jump/teleport issues.
- Fine scrolling (Ctrl+arrow) and coarse/page scrolling (Alt+arrow) now keep the current scaling mode (no forced nearest-neighbor).
- Fixed animated GIF/animated image rotation: view rotation/flip is applied at render time so it persists across animated frames (instead of being overwritten by the next frame).
- Added Options menu toggle: **Smooth Scaling** (global for session, persists across images). `toggle_aliasing` key now applies globally to all windows.
