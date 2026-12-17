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

## Next review areas

- Menu actions and labels (beyond key hints).
- Option defaults and option interactions.
- Window sizing and zoom behavior (including the `--zoom` question above).
- Loading, cache, animation, and preloading code.
- General code sanity checks.
