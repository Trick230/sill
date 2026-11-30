# Guide

## Window
- The column holds the window buttons, the address, the new-tab row and the tabs. Drag its top to move
  the window; scroll it with the wheel.
- Click the address, or press Ctrl+L, to edit it. Enter opens it, Esc closes the field.
- Text without spaces that looks like an address is opened; anything else is searched on Google.
- Closing the last tab leaves a blank one.
- The theme follows Windows.

## Shortcuts

| Shortcut | Action |
| --- | --- |
| Ctrl+T | New tab |
| Ctrl+W, Ctrl+F4 | Close tab |
| Ctrl+Shift+T | Reopen the last closed tab, up to 50 |
| Ctrl+L | Address field |
| Ctrl+Tab, Ctrl+Shift+Tab | Next, previous tab |
| Ctrl+1 to Ctrl+8, Ctrl+9 | Tab by position, last tab |
| F5, Ctrl+R | Reload, also after a page stopped working |

Other page shortcuts, such as find, zoom, print and DevTools, are WebView2's own.

## Command line

| Argument | Effect |
| --- | --- |
| `URL` | Opens it. Handed to the running window when there is one |
| `--data-dir=PATH` | Profile folder. Each folder has its own window |
| `--budget-mb=N` | Engine memory that triggers discarding, 1000 by default |
| `--test-hooks` | Messages for the end-to-end tests |

## Data
The profile is a `data` folder next to `sill.exe` when that folder exists, otherwise
`%LOCALAPPDATA%\Sill`. It holds `session.txt`, its previous version `session.txt.bak`, and `WebView2`
with cookies and site data. A session that cannot be read is kept as `session.txt.unreadable`.

Sign-ins may not survive moving the profile to another PC, because the engine encrypts cookies for the
Windows account.

## Discarding
Background pages are suspended after a minute, which stops their scripts. The least recently used one
is closed when the engine is over its budget (pages used in the last minute are spared), after 30
minutes idle, or when Windows reports low memory. Selecting the tab loads it again at the same scroll
position.

Never discarded: the page on screen, sound, pages that asked for microphone or camera, downloads in
progress, pages that answered a form, and pages with unsent text.
