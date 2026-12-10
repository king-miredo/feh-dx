# feh-dx codebase issue analysis

## Scope / method

Quick static review of the current `feh-dx` working tree (post-change), focused on:
- regressions/risks introduced by the recent `feh-dx` behavior changes
- a few notable preexisting issues observed while tracing touched code paths

Evidence gathered from source inspection and a local build:
- `make -j4` succeeds.
- Build emits one preexisting warning in `src/imlib.c:2117` (`-Wformat-truncation` in `feh_edit_inplace_lossless`).

This is not a full audit/runtime test pass (`make test` / `make test-x11` not run here).

## Summary

The requested features are implemented and compile cleanly, but there are a few behavior/compatibility risks worth tracking. The highest-value follow-ups are: documenting/updating keybinding behavior, validating the new default single-file startup semantics against existing workflows/tests, and hardening the new clipboard helper.

## Findings

### 1) New default single-file argument behavior is a compatibility change (intentional, but broad)

- **Severity:** Medium (UX/compatibility)
- **Evidence:** `src/options.c:884-916` adds a default `--start-at`-like path when invoked with one local file argument (loads containing directory, sets `opt.start_list_at` to the argument, then continues normal arg processing).
- **Impact:**
  - `feh-dx image.jpg` now behaves like “open directory around `image.jpg` and start there”, not “show only that one image”. This matches the requested feature, but changes longstanding `feh` CLI behavior.
  - Scripts/workflows that depended on single-image-only viewing may be surprised.
  - Performance changes for large directories (directory scan now happens by default for single-file opens).
- **Notes:**
  - The code guards against explicit `--start-at`/filelist/bg mode and URL args, which is good.
  - It consumes the arg (`optind++`) before the normal loop, so it avoids double-adding.
- **Plan:**
  - Document this explicitly in `feh-dx` README/man/help text.
  - Consider an opt-out flag (e.g. keep explicit `--start-at` as-is and/or add a `--no-dir-around-file` style option) if compatibility matters.
  - Add/adjust tests for single-file invocation semantics.

### 2) Default zoom-mode change alters `--scale-down` / legacy sizing semantics

- **Severity:** Medium (behavioral semantics)
- **Evidence:**
  - Default now sets `opt.zoom_mode = ZOOM_MODE_MAX` (`src/options.c:56`).
  - Render logic now forces fit zoom when `zoom_mode` is active (`src/winwidget.c:533-546`).
  - `winwidget_resize()` still has separate `opt.scale_down` handling (`src/winwidget.c:1067-1075`).
  - `winwidget_render_image()` keeps a “legacy: fit window to image when no explicit sizing mode” branch (`src/winwidget.c:514-518`) that is now rarely reachable because `zoom_mode` defaults on.
- **Impact:**
  - The new default “fit whole image to window” works (and matches the clarified request), but option interactions are less clear (`--scale-down`, `--auto-zoom`, `--zoom`, `--geometry`, fullscreen).
  - Users may get “scale up to fit” even in cases where they mentally model `--scale-down` as “only shrink large images”.
- **Plan:**
  - Define intended precedence matrix for `zoom_mode` / `default_zoom` / `scale_down` / `geom_flags` / fullscreen.
  - Add a small comment block near render/resize logic documenting precedence.
  - Add regression tests/manual checks for: small image, large image, `--scale-down`, `--zoom percent`, `--geometry`, fullscreen toggle.

### 3) Keybinding remaps are intentional but create documentation and muscle-memory drift

- **Severity:** Medium (UX/docs)
- **Evidence:** `src/keyevents.c:150-210`
  - `next_img` no longer bound to Space (`157` now has no Space binding).
  - `zoom_fit` bound to Space (`184`).
  - Up/Down remapped to `orient_1` / `orient_3` (`204-205`).
  - `-`/`=` remapped to zoom out/in (`180-181`).
  - `reload_minus` / `reload_plus` unbound (`208-209`).
  - Scrollwheel remapped to zoom in `src/events.c:121-130` (Ctrl+wheel for prev/next).
- **Impact:**
  - Existing users/docs expecting feh defaults will be surprised.
  - In-app/menu help/man pages likely do not fully reflect the new bindings/defaults.
- **Plan:**
  - Update `man/feh.pre` keybinding sections and any help text to match `feh-dx` defaults.
  - Consider documenting “Ctrl+wheel for next/prev” and “Space toggles fit/100%”.
  - Optionally keep compatibility bindings behind a config/theme toggle if needed.

### 4) Clipboard implementation is functional but minimally hardened

- **Severity:** Low/Medium (robustness/portability)
- **Evidence:** `src/imlib.c:70-161`
  - Spawns `wl-copy` / `xclip` / `xsel` via `fork/execvp` (`feh_clipboard_write_with_cmd`).
  - Image copy writes a temp PNG under `/tmp` (`feh_unique_filename("/tmp/", ...)`), reads it fully into memory, pipes to clipboard command.
  - No check for `imlib_save_image()` success before reading/sending file (`133-136`, then read/send).
  - Fallback to `xclip` uses `-i <tmpfile>` while helper still sends empty stdin (`154-156`) (harmless, but clunky).
- **Impact:**
  - Large images cause extra disk I/O and a full in-memory buffer copy.
  - Silent/partial failure modes if PNG save fails.
  - Hardcoded `/tmp` is consistent with some existing code, but not ideal for all environments.
  - Wayland/X11 clipboard availability depends on external tools (expected), but errors are only surfaced as generic menu warnings.
- **Plan:**
  - Check `imlib_save_image()` return/result (and/or file stat size) before copying.
  - Avoid loading the whole temp file into RAM when using `xclip -i`; for `wl-copy` stream file contents in chunks.
  - Prefer `$TMPDIR` fallback pattern if project conventions allow.
  - Improve warning to mention which backend was attempted.

### 5) Fullscreen restore fix works, but window recreation can cause minor flicker/placement quirks

- **Severity:** Low (UX polish)
- **Evidence:**
  - Keyboard fullscreen toggle stores/restores geometry and recreates window (`src/keyevents.c` fullscreen branch).
  - Menu fullscreen callback does similar (`src/menu.c:1176-1244`).
  - `winwidget_create_window()` now centers non-fullscreen windows with no explicit X/Y geometry (`src/winwidget.c:246-260`) and also applies geometry-position defaults earlier (`218-229`).
- **Impact:**
  - Leaving fullscreen may briefly jump/recenter before the manual restore move/resize applies.
  - Under some WMs (tiling/managed placement), manual move/resize after map may be ignored or look racy.
- **Plan:**
  - Refactor to a single helper for fullscreen toggle/restore to avoid duplicate logic.
  - Consider setting target geometry before map/show in a way that cooperates better with WM hints.
  - Manual smoke test on floating and tiling WMs (X11), multi-monitor/Xinerama.

### 6) Centering logic is duplicated in `winwidget_create_window()`

- **Severity:** Low (maintainability)
- **Evidence:** `src/winwidget.c:218-229` centers when geometry flags are present but X/Y not set; `src/winwidget.c:246-260` centers again for any non-fullscreen/non-geom-positioned window.
- **Impact:**
  - Redundant logic increases chance of future divergence (especially with Xinerama/screen clipping changes).
- **Plan:**
  - Consolidate into one centering block with clear precedence (fullscreen > explicit geom > default centered).

### 7) Preexisting build warning remains (`jpegtran` lossless edit path)

- **Severity:** Low (code quality)
- **Evidence:** Build warning: `src/imlib.c:2117` (`snprintf(op_value, 4, "%d", 90 * op)` may truncate).
- **Impact:**
  - Not introduced by this change set; currently just noise in builds and a minor robustness smell.
- **Plan:**
  - Widen buffer or assert/validate `op` range before formatting.
  - Keep separate from `feh-dx` behavior changes unless already touching that function.

### 8) Validation gap: no automated test run after behavior changes

- **Severity:** Medium (process risk)
- **Evidence:** Only compile validation was performed (`make -j4`). No `make test` / `make test-x11` execution in this pass.
- **Impact:**
  - Behavior remaps/defaults (especially single-file startup, key/mouse bindings, zoom defaults) may break existing tests or scripts that encode old feh behavior.
- **Plan:**
  - Run `make test` next.
  - If feasible in environment, run targeted interactive/X11 smoke checks for: wheel zoom, space fit/100% toggle, fullscreen restore, sort staying on current file, clipboard menu actions.

## Suggested action plan (prioritized)

1. **Docs/help alignment (quick win)**
   - Update `man/feh.pre` and any in-repo usage docs for new defaults/bindings (`Space`, wheel, Up/Down rotate, default fit-to-window, default single-file directory loading).

2. **Behavior validation**
   - Run `make test`.
   - Manually smoke-test the changed flows (fullscreen restore, fit/fill modes, single-file startup, clipboard actions).

3. **Clipboard hardening**
   - Add save-success checks and chunked file streaming; improve error reporting.

4. **Code cleanup**
   - Deduplicate fullscreen toggle logic and window-centering logic.
   - Add a short precedence comment for zoom/sizing options.

5. **Compatibility decision**
   - Decide whether “single-file opens containing directory” should be unconditional default or guarded by an option/profile for script compatibility.
