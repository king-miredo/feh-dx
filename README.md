# feh-dx

## About

feh-dx is an **extremely** opinionated modification of *feh-reloaded*, which adds support for animation playback to mainline feh.

There are a bunch of things that always bothered me about feh, so I went and changed them. Or rather, I pointed various AI agents at the problem; you have been warned.

The original readme for feh-reloaded is at the bottom of this file. See `COPYING` for the license.

feh-dx is a fork. Please do not send feh-dx bugs, feature requests, or support questions to the upstream feh or feh-reloaded developers. Report them to miredo <miredo@cock.li> instead.

## Changes

* images fit to window area by default
* default window size is now 75% of screen area
* menu options to copy image/path to clipboard
* new default keybinds (you can of course still change them)
* spacebar toggles between fit to window area and 100% zoom
* separate config from feh (due to the rather large amount of changes)
* significantly enhanced loading on slow systems/over the network
* built-in `--help` text is included by default (`help=1`)

There are certainly other changes; read the git history and the man page for further details.

It's still feh, but primarily built around being able to navigate through a folder of images. There remain quite a few reasons why you would want to have feh or feh-reloaded still installed, mostly related to scripts that use feh to do something, but feh-dx is designed for comfortable interactive viewing of folders full of images.

I shamelessly made several features more like jpegview on Windows. feh-dx is not meant to be a 1:1 clone of jpegview, it is still feh and should do many of the things that feh does, but ultimately, it is quite opinionated (read: I do what I want to make this comfortable for me; if you really hate things, point your favorite LLM at the source/your config file and set things up the way you'd like).

You know, I never did figure out what the "dx" was supposed to be, it just sounded cool. It isn't "deluxe". I'm half-tempted to rename this project feh-xxl because it is relatively unminimalist. It's still made to be mean and lean, but there are quite a few wrinkles in the design to combat pain points I've had with mainline feh, and this has fattened things up quite a bit, of course.

---

Original feh-reloaded README:

# feh-reloaded

[![Build Status](https://github.com/MANICX100/feh-reloaded/actions/workflows/c.yml/badge.svg)](https://github.com/MANICX100/feh-reloaded/actions/workflows/c.yml)
[![Total Downloads](https://img.shields.io/github/downloads/MANICX100/feh-reloaded/total?style=flat-square&logo=github)](https://github.com/MANICX100/feh-reloaded/releases)
[![Latest Release](https://img.shields.io/github/v/release/MANICX100/feh-reloaded?include_prereleases&style=flat-square)](https://github.com/MANICX100/feh-reloaded/releases)
[![Binary Size](https://img.shields.io/badge/binary%20size-~185%20KB-brightgreen?style=flat-square)](#performance--architecture)
[![Repo Size](https://img.shields.io/github/repo-size/MANICX100/feh-reloaded?style=flat-square)](https://github.com/MANICX100/feh-reloaded)
[![Code Size](https://img.shields.io/github/languages/code-size/MANICX100/feh-reloaded?style=flat-square)](https://github.com/MANICX100/feh-reloaded)
[![Top Language](https://img.shields.io/github/languages/top/MANICX100/feh-reloaded?style=flat-square&logo=c)](https://github.com/MANICX100/feh-reloaded)
[![C Standard](https://img.shields.io/badge/standard-C11-blue?style=flat-square&logo=c)](#build-process)
[![Platform](https://img.shields.io/badge/platform-Linux%20%7C%20BSD%20%7C%20X11-blue?style=flat-square&logo=linux)](#dependencies)
[![Animated Formats](https://img.shields.io/badge/animated-GIF%20%7C%20APNG%20%7C%20WebP%20%7C%20JXL%20%7C%20ANI-blueviolet?style=flat-square)](#supported-animated-formats)
[![UI](https://img.shields.io/badge/UI-none%20(endless%20loop)-orange?style=flat-square)](#design-principles)
[![Extra Dependencies](https://img.shields.io/badge/extra%20deps-zero-success?style=flat-square)](#dependencies)
[![Upstream Base](https://img.shields.io/badge/upstream-feh%203.13.1-informational?style=flat-square)](https://feh.finalrewind.org/)
[![License](https://img.shields.io/github/license/MANICX100/feh-reloaded?style=flat-square)](COPYING)
[![Last Commit](https://img.shields.io/github/last-commit/MANICX100/feh-reloaded?style=flat-square)](https://github.com/MANICX100/feh-reloaded/commits/master)
[![Commit Activity](https://img.shields.io/github/commit-activity/m/MANICX100/feh-reloaded?style=flat-square)](https://github.com/MANICX100/feh-reloaded/pulse)
[![GitHub Stars](https://img.shields.io/github/stars/MANICX100/feh-reloaded?style=flat-square)](https://github.com/MANICX100/feh-reloaded/stargazers)
[![GitHub Forks](https://img.shields.io/github/forks/MANICX100/feh-reloaded?style=flat-square)](https://github.com/MANICX100/feh-reloaded/network/members)
[![Open Issues](https://img.shields.io/github/issues/MANICX100/feh-reloaded?style=flat-square)](https://github.com/MANICX100/feh-reloaded/issues)
[![Pull Requests](https://img.shields.io/github/issues-pr/MANICX100/feh-reloaded?style=flat-square)](https://github.com/MANICX100/feh-reloaded/pulls)
[![Contributors](https://img.shields.io/github/contributors/MANICX100/feh-reloaded?style=flat-square)](https://github.com/MANICX100/feh-reloaded/graphs/contributors)

**feh-reloaded** is an opinionated, drop-in fork of the lightweight X11 image viewer **feh**, adding full native support for animated image formats — with **no extra UI**, **endless looping**, **zero extra dependencies**, and **zero performance regressions**.

The binary is built as **`feh`** and installed to **`/usr/local/bin/feh`** so it works seamlessly as a direct drop-in replacement for upstream `feh`.

---

## Quick One-Line Install

### Using `doas` (Recommended)

```bash
sh -c 'd=$(mktemp -d) && trap "rm -rf $d" EXIT && git clone --depth 1 https://github.com/MANICX100/feh-reloaded.git "$d" && make -C "$d" -j"$(nproc)" && doas make -C "$d" install PREFIX=/usr/local && case ":$PATH:" in *:/usr/local/bin:*) ;; *) echo '\''export PATH="/usr/local/bin:$PATH"'\'' >> ~/.profile && export PATH="/usr/local/bin:$PATH" ;; esac'
```

> **Need `doas`?** `doas` is OpenBSD's minimal, auditable alternative to `sudo`. Learn how to install and configure it on your platform:
> - [OpenDoas (Linux / BSD portable port)](https://github.com/Duncaen/OpenDoas)
> - [Arch Linux Wiki — doas](https://wiki.archlinux.org/title/Doas)
> - [Debian — opendoas](https://packages.debian.org/search?keywords=opendoas) | [Ubuntu — opendoas](https://packages.ubuntu.com/search?keywords=opendoas)
> - [Fedora — opendoas](https://packages.fedoraproject.org/pkgs/opendoas/opendoas/)
> - [Gentoo Wiki — doas](https://wiki.gentoo.org/wiki/Doas)
> - [Alpine Linux Wiki — Doas](https://wiki.alpinelinux.org/wiki/Doas)
> - [FreeBSD FreshPorts — doas](https://www.freshports.org/security/doas/)
> - [OpenBSD `doas(1)` Manual](https://man.openbsd.org/doas.1)

### Alternative using `sudo`

```bash
sh -c 'd=$(mktemp -d) && trap "rm -rf $d" EXIT && git clone --depth 1 https://github.com/MANICX100/feh-reloaded.git "$d" && make -C "$d" -j"$(nproc)" && sudo make -C "$d" install PREFIX=/usr/local && case ":$PATH:" in *:/usr/local/bin:*) ;; *) echo '\''export PATH="/usr/local/bin:$PATH"'\'' >> ~/.profile && export PATH="/usr/local/bin:$PATH" ;; esac'
```

---

## Motivation

The upstream [feh](https://feh.finalrewind.org/) image viewer explicitly rejects any built-in support for animated image formats, viewing them as close enough to video formats to be outside the scope of the project.

**I disagree.** Animated GIFs, APNGs, WebPs, JPEG XLs, and animated cursors are images — encountered every day alongside PNGs and JPEGs in local folders, image dumps, and browsers. Opening a directory of images in a minimalist viewer shouldn't freeze every animated file on frame 1 or force you to switch to a full video player.

**feh-reloaded** is an opinionated fork built around that single premise: keep everything that makes `feh` fast, minimal, and scriptable, and make animated images just work out of the box.

---

## Design Principles

- **Minimal diff against upstream `feh`**: Surgical changes localized to image loading, canvas compositing, and the X11 `select()` event loop — easy to audit and rebase against future upstream releases.
- **No UI clutter**: No playback bars, no frame counters, no scrubber controls, no on-screen overlays. Animated images simply open and **loop endlessly**.
- **Drop-in `feh` binary**: Built as `feh` and installed into `/usr/local/bin/feh`. All existing CLI flags, keybindings, themes, action scripts, slideshows, multiwindow mode, thumbnail viewer, stdin piping (`feh -`), and HTTP/HTTPS URLs continue to work identically.
- **Zero performance regressions (neutral or faster)**:
  - Static images take zero animation overhead (no per-frame allocations, no `gettimeofday()` calls when no animation is active, blocking `select()` sleeps indefinitely with 0% CPU).
  - Non-display modes (`--list`, `--loadable`, `--unloadable`, `--sort`) keep Imlib2's lazy header-only loading path completely untouched.
  - Display windows load frame 1 directly via `imlib_load_image_frame()` (avoiding double-parsing and benchmarking neutral-to-faster even on large static PNG/JPEG files).
  - Cached X11 atoms (`_NET_WM_NAME`, `_NET_WM_ICON_NAME`, `UTF8_STRING`) and window title deduplication eliminate redundant X11 round-trips on redraws and animation frames.
  - `O(1)` constant memory streaming for huge animations, while small/medium animations automatically hit Imlib2's existing LRU cache (`--cache-size`) for near-zero-microsecond looping.
- **Zero additional library dependencies**: Uses Imlib2's native multiframe loader API (`Imlib2 >= 1.8.0`) directly, and even drops the unused `libXt` header dependency (`<X11/Intrinsic.h>`).

---

## Supported Animated Formats

Any animated image format supported by your system's Imlib2 loaders works natively out of the box, including:

| Format | Extensions | Capabilities |
| :--- | :--- | :--- |
| **GIF** | `.gif` | Full canvas compositing, partial sub-frames, transparency, `NONE`/`CLEAR`/`PREV` disposal, variable per-frame delays |
| **APNG** | `.apng`, `.png` | `acTL`/`fcTL`/`fdAT`, alpha `OVER`/`SOURCE` blending, `NONE`/`BACKGROUND`/`PREVIOUS` disposal |
| **WebP** | `.webp` | Lossy & lossless animated WebP, alpha channel, sub-frame rects, blend & clear disposal |
| **JPEG XL** | `.jxl` | Animated JXL codestreams (including streaming unknown frame counts until end-of-stream) |
| **Windows Animated Cursor** | `.ani` | RIFF `ACON`/`anih`/`fram` animated cursors (also allowed through `magic=1` filtering) |
| **Future Imlib2 Loaders** | *auto* | Any future format setting `IMLIB_IMAGE_ANIMATED` in Imlib2 works automatically with no code changes |

Animated images work seamlessly across:
- Single image & slideshow mode (`feh anim.gif`, `feh -D 5 *.webp`, even while slideshow is paused!)
- Multi-window mode (`feh -w a.gif b.apng c.webp` — each window animates independently at its own frame rate)
- Thumbnail viewer (`feh -t` — clicking an animated thumbnail plays it smoothly in the viewer window)
- Interactive zoom, pan, fullscreen (`-F`), scale-down (`-.`), borderless (`-x`), and rotation — animations keep looping while zoomed, panned, or rotated
- Live reload (`r`, `--reload`, `--auto-reload`)
- Stdin (`feh - < anim.webp`) and remote HTTP/HTTPS URLs (`feh https://.../anim.gif`)

---

## Performance & Architecture

- **Stripped x86_64 binary size**: **~185 KB** (nearly identical to upstream `feh`).
- **Frame compositing**: Each animated window maintains a single full-canvas `Imlib_Image` (plus a lazily-allocated backup canvas only when `IMLIB_FRAME_DISPOSE_PREV` is encountered). Opaque animations keep `has_alpha = 0` so transparent checkerboard fills and alpha compositing are skipped.
- **Event loop**: `feh_main_iteration()` merges the soonest animation deadline with `feh`'s existing timer queue into a single `select()` timeout. Animations are never starved by mouse-motion X11 events, never drift over time, and do not break slideshow or reload timers.
- **Memory safety**: Verified with zero RSS growth (`+0 KB`) across 3,000+ consecutive animation frames and 50+ full load/step/free cycles.

---

## Dependencies

Core build & runtime dependencies (no extra libraries beyond upstream `feh`):

* **Imlib2 >= 1.8.0** (for native multiframe animation support; still compiles cleanly on older Imlib2 without animation)
* **libcurl** (disable with `curl=0`)
* **libpng**
* **libX11**
* **libXinerama** (disable with `xinerama=0`)

Optional dependencies:
* **libexif** (when building with `exif=1`)
* **libmagic** (when building with `magic=1`)

### Installing Build Dependencies by Distribution

- **Debian / Ubuntu**:
  ```bash
  doas apt-get install build-essential git libx11-dev libxinerama-dev libimlib2-dev libpng-dev libcurl4-openssl-dev
  ```
- **Fedora**:
  ```bash
  doas dnf install gcc make git libX11-devel libXinerama-devel imlib2-devel libpng-devel libcurl-devel
  ```
- **Arch Linux**:
  ```bash
  doas pacman -S base-devel git libx11 libxinerama imlib2 libpng curl
  ```
- **Alpine Linux**:
  ```bash
  doas apk add build-base git libx11-dev libxinerama-dev imlib2-dev libpng-dev curl-dev
  ```
- **FreeBSD**:
  ```bash
  doas pkg install gmake git libX11 libXinerama imlib2 png curl
  ```

---

## Build Process

### Configuration

`feh-reloaded` preserves all upstream `make` flags in [`config.mk`](config.mk). Pass them as `make` arguments:

```bash
make flag=bool
doas make install flag=bool
```

| Flag | Default | Description |
| :--- | :---: | :--- |
| `app` | `0` | Install icons to `/usr/share`, regardless of `DESTDIR` and `PREFIX`, and run `gtk-update-icon-cache` |
| `curl` | `1` | Use `libcurl` to view `https://` and similar URLs |
| `debug` | `0` | Debug build, enables `--debug` |
| `exif` | `0` | Built-in EXIF tag display support |
| `help` | `0` | Include built-in help text (refers to the manpage otherwise) |
| `install_fonts` | `1` | Install bundled `NotoSans-Medium.ttf` font to `font_dir` |
| `inotify` | `0` | Enable `inotify` for `--auto-reload` |
| `stat64` | `0` | Support CIFS shares from 64-bit hosts on 32-bit machines |
| `magic` | `0` | Use `libmagic` to filter unsupported file formats |
| `mkstemps` | `1` | Whether libc provides `mkstemps()` |
| `verscmp` | `1` | Whether libc provides `strverscmp()` |
| `xinerama` | `1` | Support Xinerama/XRandR multi-screen setups |

Standard build variables `CFLAGS`, `LDFLAGS`, `LDLIBS`, `PREFIX` (default: `/usr/local`), and `DESTDIR` are also supported:

```bash
CFLAGS='-O2 -march=native' make -j"$(nproc)"
doas make install PREFIX=/usr/local
```

### Manual Installation

**With `doas`:**
```bash
git clone https://github.com/MANICX100/feh-reloaded.git
cd feh-reloaded
make -j"$(nproc)"
doas make install app=1
```

**With `sudo`:**
```bash
git clone https://github.com/MANICX100/feh-reloaded.git
cd feh-reloaded
make -j"$(nproc)"
sudo make install app=1
```

---

## Testing

Run the non-X11 test suite (requires `perl >= 5.10` and `Test::Command`):

```bash
make test
```

---

## Upstream & License

**feh-reloaded** is forked from [feh](https://feh.finalrewind.org/) (originally by Tom Gilbert, maintained by Birte Kristina Friesel) and is distributed under the same MIT-style license. See [`COPYING`](COPYING) and [`AUTHORS`](AUTHORS) for full details.
