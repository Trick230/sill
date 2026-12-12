<div align="center">

<img src="docs/assets/logo.png" height="96" alt="">

# Sill

**A Windows 11 browser that keeps hundreds of tabs and pays only for the ones in use.**

[![ci](https://github.com/Trick230/sill/actions/workflows/ci.yml/badge.svg)](https://github.com/Trick230/sill/actions/workflows/ci.yml)
![Platform](https://img.shields.io/badge/platform-Windows%2011%20x64-0078d4)
![Language](https://img.shields.io/badge/C%2B%2B-23-00599c)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

</div>

[![Sill with a column of tabs and a page](docs/assets/hero.png)](docs/assets/hero.png)

<sub>An earlier build in the dark theme. The sites are made up, and only the open tab has a page in memory.</sub>

Sill is a column of tabs, one field and the page. There is no toolbar, start page or account. The
window is native C++ and the pages run on WebView2, the engine Windows already ships and updates, so
there is no second copy of Chromium to download, patch or keep in memory.

> [!IMPORTANT]
> Sill is in early development. There are no releases yet.

## Highlights

- **The engine starts when a page does.** A blank window runs no browser process at all.
- **A tab is data until you open it.** Restored tabs cost kilobytes, not a renderer each.
- **Background pages give memory back.** Sill discards by memory budget, idle time and system
  pressure, one page at a time, and restores the scroll position.
- **Nothing you are doing is thrown away.** Pages with sound, calls, downloads, unsent text or the
  answer to a form stay alive.
- **Ads and trackers are blocked inside the engine.** EasyList, EasyPrivacy, the uBlock Origin lists and
  Peter Lowe's list become rules the engine matches itself: no request passes through Sill and no extension process runs.
- **One look.** Menus, dialogs, permissions, errors, the find bar, downloads, bookmarks, history and settings
  are drawn by Sill, and the developer tools open beside the page.
- **Profiles and spaces.** Each profile has its own sign-ins, history and bookmarks, and holds sets of tabs. Private
  tabs leave nothing behind.
- **Self-contained build.** Every tool and library is pinned by hash inside the project folder.

## Benchmarks

| State | Sill process, private memory | Engine, committed memory |
| --- | --- | --- |
| Blank window | 8.1 to 8.2 MB | No process |
| 400 tabs, one simple page open | 9.9 MB | 151 to 154 MB |

Range of three runs of `tests/e2e/run.ps1` on Windows 11 build 26300 with WebView2 158. The script fails
when the Sill process exceeds its memory limits.

## Installation

```powershell
git clone https://github.com/Trick230/sill
cd sill
powershell -ExecutionPolicy Bypass -File tools\setup.ps1   # compiler and libraries, into deps\
powershell -ExecutionPolicy Bypass -File tools\build.ps1   # build\bin\sill.exe
```

Requires Windows 11 x64 with the WebView2 runtime, which Windows 11 includes. The build tools take
about 1 GB and install nothing on the system.

## Usage

```powershell
build\bin\sill.exe                        # restores the last session
build\bin\sill.exe https://example.com    # opens an address, in the running window if there is one
```

| Shortcut | Action |
| --- | --- |
| Ctrl+T / Ctrl+W / Ctrl+Shift+T | New tab / close tab / reopen tab |
| Ctrl+L | Address field |
| Ctrl+D / Ctrl+Shift+O | Bookmark the page / bookmarks |
| Ctrl+H / Ctrl+J / Ctrl+, | History / downloads / settings |
| Ctrl+F / F12 | Find in the page / developer tools |
| Ctrl+Shift+B | Turn blocking off or on for the site |
| Ctrl+Tab / Ctrl+Shift+Tab | Next tab / previous tab |
| Ctrl+1 to Ctrl+8 / Ctrl+9 | Tab by position / last tab |
| Middle click on a tab / drag it | Close it / move it |

Everything else: **[docs/GUIDE.md](docs/GUIDE.md)**.

## How it works

1. **Model:** tabs are plain data, saved atomically a moment after they change.
2. **Demand:** selecting a tab creates its engine view. Nothing else does.
3. **Policy:** a pure function picks the next page to suspend or discard.
4. **Probe:** the page and all its frames are asked for unsent text before anything closes.
5. **Drawing:** the window is drawn on the CPU, so it holds no GPU device.

The layers and their rules are in **[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)**.

## Data and privacy

- Sill has no telemetry, account or server. Its only network requests are the downloads of the filter
  lists from easylist.to, ublockorigin.github.io and pgl.yoyo.org, about every four days while in use. `--no-blocking` turns it off.
- What you type leaves the machine only when you press Enter: to the address, or to the search engine chosen in the settings.
- The session, history, bookmarks and settings are local text files. Cookies and site data stay in the local WebView2 profile.
- WebView2 is a Microsoft component with its own network activity, such as SmartScreen checks.

## Development

```powershell
build\bin\unit_tests.exe                                    # core logic
powershell -ExecutionPolicy Bypass -File tests\e2e\hidden.ps1 tests\e2e\run.ps1  # the real browser, out of sight
powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Sanitize
```

| Path | Contents |
| --- | --- |
| `src/core` | Tabs, session, history, bookmarks, settings, discard policy, filter rules |
| `src/platform` | Files, handles, UI thread |
| `src/engine` | WebView2 pages and their lifetime, blocking, downloads, developer tools |
| `src/ui` | Window, tab column or bar, field, menus, cards, drawing |
| `src/app` | Start-up, commands, session |
| `tests` | Unit and end-to-end tests |

See [CONTRIBUTING.md](CONTRIBUTING.md) and the [roadmap](docs/ROADMAP.md).

## Limitations

- Windows 11 x64 only.
- Elements are not hidden in frames of other sites, and filters the engine cannot express exactly are skipped.
- Some things are still drawn by the engine, such as suggestions in forms.
- A discarded page loses its back and forward history.
- Push notifications and the Web Payment API are not available in WebView2.
- The interface is not exposed to screen readers yet.

## Acknowledgements

- [EasyList and EasyPrivacy](https://easylist.to), the
  [uBlock Origin lists](https://github.com/uBlockOrigin/uAssets) and
  [Peter Lowe's list](https://pgl.yoyo.org/adservers/), downloaded at run time under their own licenses
- [Microsoft Edge WebView2](https://developer.microsoft.com/microsoft-edge/webview2/), the engine
- [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), [CMake](https://cmake.org) and
  [Ninja](https://ninja-build.org), the build tools
- [zlib](https://zlib.net), the zip reader for extensions, under the zlib License
- [Nunito](https://github.com/googlefonts/nunito), the interface font, under the SIL Open Font License
- [Material Symbols](https://github.com/google/material-design-icons), the icons, under the Apache License 2.0
- [Search](https://github.com/driceroland/Search) by Office Commun, the inspiration for the interface

## License

Released under the [MIT License](LICENSE).
