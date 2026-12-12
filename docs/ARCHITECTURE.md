# Architecture

Layers, each depending only on the ones before it:

| Folder | Holds | May use |
|---|---|---|
| `src/core` | Tabs, spaces, session, history, bookmarks, settings, address input, discard policy, filter rules. Pure logic, unit tested | Standard library, and zlib (zip reader only) |
| `src/platform` | Files, downloads, handles, work posted to the UI thread, low-memory notice | Win32 |
| `src/engine` | WebView2, called only from `webview2/` inside it: environment, one live page (`TabView`), all live pages of a window (`TabHost`), what every window shares (`Engine`), `Blocker`, `Downloads`, `DevTools` | core, platform |
| `src/ui` | Window, column, field, pages of Sill, menus, cards, find bar, drawing, theme, what screen readers see | core, engine |
| `src/app` | What the process has (`Application`: start-up, single instance, windows) and each window (`BrowserWindow`): commands, session saving, what the pages of Sill show | everything |

`resources/` has the manifest and version, `tests/unit` and `tests/e2e` the tests, `tools/` the scripts.

## Rules
- A tab is data. It owns a `TabView` only while it is live; discarding destroys the view.
- Everything runs on the UI thread, except two workers. The frame clock waits for the screen while something moves and
  posts one message for each frame, sharing nothing. The other downloads and converts filter lists. It
  shares no state: it gets copies, writes files and posts its result. Engine callbacks must not destroy the view that called them:
  post the work with `UiThread::Post`.
  On Linux, `ClipboardOwner` adds a thread from a copy in the field until another program copies: it gets a copy of
  the text and has an X11 connection of its own.
- Asynchronous results hold a tab id or a weak reference, never a bare view pointer.
- The engine starts with the first page, never with the window.
- Pages leave the map before they are destroyed: closing a view moves the focus, which calls back.
- The window draws on the CPU (Direct2D software target). No GPU device.
- No timer runs while there is at most one live page, except the short delay before saving and the
  frames of an animation, which stop when it ends.
- Files are replaced atomically and keep the previous version as `.bak`.

## Discarding
`DecideDiscard` picks the least recently used page when the engine is over its budget, a page has been
idle for 5 minutes, or Windows reports low memory. One page at a time. Kept: the active page, audio,
microphone or camera, downloads, pages that answered a form, and pages with unsent text.

Limits: back and forward history is lost on a discard, and unsent text inside shadow DOM is not seen.

## Pages of Sill
Addresses that start with `sill:` are tabs with no view: `Panel` draws the rows that `Pages` gives it. The history
is a file that is added to as pages load and read when its page opens; nothing of it stays in memory. No page of
the web can go to these addresses.

## Over the pages
A page is a window of the engine and covers what the main one draws, so menus (`Menu`), cards (`Popover`) and the find
bar (`FindBar`) are windows of their own, owned by the main one. A menu of a page is built from the items of
`ContextMenuRequested`, whose deferral is completed when it goes, whatever was chosen.

What a page asks is a `Question`: `Prompts` makes it from an event of the engine, with a deferral, `TabHost` keeps those
of each page in a queue, and `Dialog` shows the first of the active tab. Each is answered once, with nothing when its
page goes. The menus take no focus: while one is open the raw input of the mouse tells of a click elsewhere, as the
window of a page belongs to another process.

`PagePickers` runs a script in a world of its own in each frame, which the page does not see, and asks it what is opened.
Lists, calendars and colours are then drawn by `Menu` and `ValuePicker`. It asks rather than being told, as the part of
the protocol that tells can be noticed by pages and keeps what they log.

The same script notices sign-ins. What it says is not trusted: the origin of a sign-in is compared with the address of the
view when it is offered, when it is filled and in the page itself, and the page cannot choose which one is filled.

`DevTools` is a second view that loads the interface the engine carries, at `devtools://`. A script that runs before it
replaces its socket: what it asks goes through a binding to `CallDevToolsProtocolMethod` of the page, and answers and
events come back the same way. The view may not go anywhere else, as another page there would reach the inspected one.

The engine only gives the icon of a site at 16 pixels on a screen of 96 dpi, so the page is asked to draw it at 64, and
the small one is used when it cannot.

The list of downloads of the engine is closed as it opens, as Sill has its own. It is opened when a file is all there and
still not given: the engine then asks whether to keep it, and only answers to its own list, which holds nothing of the
downloads that were said to be handled.

## Profiles and spaces
A tab belongs to a space, and a space to a store: that of its profile, or its own. The name of the store is that of the
profile of the engine its views are made in, and is part of the names of the history and bookmarks files. `Blocker`,
permissions and certificates are kept for each store. Private tabs are a space that is never saved, in the private mode
of the engine. Numbers of profiles and spaces are never given again, as a store that was deleted may not be gone yet.

## Windows
One process, one engine. Each `BrowserWindow` has a `TabModel`, a `TabHost` and a `MainWindow`; `Application` has what they
share. A space is in the model of one window, so a session file has one writer; taking it moves its tabs and gives its
live views another parent and another host. Tabs are numbered across windows. Settings are one object; bookmarks,
passwords and forms are copied to the other windows after each change, so none writes an older copy. The end of the engine
is told once, by `Engine`, to every host. A window that was closed is hidden and lets go of what it draws with, and the
object stays, because what it asked for may still answer. `windows.txt` has the spaces that are in front, for the next
start.

## Extensions
`Extensions` brings a package (CRX3) over https, checks that it is signed with the key its id comes from, and gives its
manifest that key so that the id stays. The engine loads the folder, for each store. To the engine each view is a window
of its own, so a popup would find itself when it asks for the tab in front: a script answers with the tab seen last.
The engine has no way to press the button of an extension either: `ExtensionEvents` makes a view of it that is not shown,
starts its worker over the protocol, has the events of its button and shortcuts told there, and closes the view.

## Updates
Off: no address and no key are built in (`src/app/updater.cpp`), as there are no releases. With them, a copy that is installed
looks once a day for `update.txt` and `update.sig`, its RSA signature (PKCS #1, SHA-256). The list says the version, and the name,
SHA-256 and size of each file, which are at `VERSION/NAME`:

    sill-update 1
    0.2.0
    sill.exe<TAB>HASH<TAB>SIZE

Only a newer version is taken, and only files that Sill is made of. They wait in `update` beside the program. When Sill ends they are
compared again with the list, and the new program runs from there: it waits for the one before to end, and replaces each file at
once, so that there is a whole program at every moment. Not when Windows ends: then they wait for the next time.

## Content blocking
`FilterRules` turns filter lists into declarativeNetRequest rules: filters that only name a domain are
grouped, so tens of thousands of them fit in a few rules. One regular expression that the engine does not take
makes it refuse every rule beside it, so only the common forms are let through (nothing that only scripts
know, such as looking around), and they go in a set of rules of their own. A rule with no pattern is tried on every request, so
only large groups of domains are one. `CosmeticRules` writes one sheet for every page, loaded by the
extension, and an index by host that `Blocker` searches when a document starts. In every frame that sheet
made a page with 12 of them 46 ms slower to load, so it stays on the page itself. `Scriptlets` writes the script filters by host
to another index: the script for a page has the filters of every host of its site, and is registered before the next page of that site:
a page that stays in the process of the one before gets only what was there by then. The other sites cost nothing. An extension would have had to name nearly 20,000 sites in every process. Filters for every
site that test the class of an ancestor, or that name no class, id or tag, are left out of it: they made each
style change 46 ms and the first paint 48 ms slower on a large page. `Blocker` writes them as an extension with no
script and installs it in the engine profile, which keeps it across restarts. Matching in the engine was
faster than answering `WebResourceRequested` in Sill (103 against 131 to 133 ms for a page with 400
scripts, 100 of them blocked; 150 ms with no blocking) and also covers frames.

With the real lists: 13 048 rules, about 0.5 s to download and convert, and no measurable memory in the
sessions after that (7.1 to 7.2 MB against 6.9 to 7.1 MB without).

## Checks
- `tools\setup.ps1`, then `tools\build.ps1` (`-Sanitize` for AddressSanitizer and UBSan)
- `build\bin\unit_tests.exe`
- `tests\e2e\hidden.ps1 tests\e2e\run.ps1`, on a desktop of its own so that no window is seen (`-Shots DIR` saves
  screenshots, `-NoLimits` skips the memory limits)
- On Linux, only `src/core` and its unit tests build for now: `tools/setup.sh`, `tools/build.sh` (`--sanitize`), `build/linux/bin/unit_tests`
- Windows can cross-build the same Linux core and tests with `tools\setup.ps1 -Linux` and `tools\build.ps1 -Linux` into `build/linux` (admin or Developer Mode needed to extract the sysroot)
