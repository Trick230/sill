# Roadmap

## Principles
1. **Portable.** Every build dependency lives in `deps/`, pinned by SHA-256. Nothing is installed.
2. **Fast and lean.** C++ for all shipped code; compiler and flags chosen by measurement.
3. **Cheap to maintain.** No engine fork and no patched dependencies.
4. **Paid for.** Each feature states its idle cost.
5. **One look.** What the engine would draw itself is drawn by Sill wherever the engine allows it.

The WebView2 runtime is the one thing not bundled: Windows ships it and Microsoft patches it.

## Decisions
| Decision | Why |
| --- | --- |
| WebView2 | Part of Windows 11, security updates from Microsoft, shares files with other apps |
| No fork of Chromium or Firefox | Following their security patches would be the whole project |
| C++ rather than Rust | Equal in a ten-run test of a minimal WebView2 app (179 and 177 ms to ready, 2736 and 2750 KB private); the WebView2 SDK ships a C++ header |
| Clang, LLD and LTO, x86-64-v2 | One portable toolchain; runs on every PC that Windows 11 24H2 supports |
| CPU drawing | A GPU device costs more memory than this interface needs |
| Discard, not only suspend | With 10 sites, suspending 9 left 1277 to 1329 MB committed of 1327 to 1377 MB; closing them left 463 to 472 MB |
| Engine flags left as they are | The two that saved memory (14 to 17 MB) made JavaScript about 30% slower |
| Generic ad styles only on the page, not per page | Per page, the first paint of a large page went from 112 to 476 ms |
| Developer tools in a view of their own | They talk to the page through the protocol of the two views; no port is opened |
| Linux uses CEF | The same Chromium as WebView2: uniform pages, developer tools, extensions |
| Sill draws its own interface on Linux too | X11 window, painter on Cairo, CPU only, CEF pages as child windows |

| Counting what blocking stops is a choice | The engine only tells by reporting every request: a page of 400 requests loaded in 123 ms instead of 107 |
| Regular expressions of the lists in a set of their own | One that the engine refuses makes it refuse every rule beside it |

## Order
1. With the user: filling a card behind Windows Hello, a download that SmartScreen refuses (a test file Windows flags), a client certificate (installed in Windows), a passkey made with Windows Hello, copying a password behind Windows Hello
2. Decisions of the user: split view, translation (which service), synchronisation (where)
3. Measurements, then a profile-guided build
4. Updates: where releases are, and the key that signs them

## Linux
1. Core and unit tests on Linux (done)
2. Platform layer: files, work posted to the UI thread, low-memory notice (done)
3. Engine interface, so that ui and app stop depending on WebView2 (done)
4. First window: X11, CEF pinned by hash, one page and the address field, screenshot in CI under Xvfb (done)
5. The rest of the interface on Cairo

Known: `suggestions.cpp` (`iswalnum`) and `bookmarks.cpp` (`iswspace`) depend on the locale and differ from Windows for non-ASCII; they need locale-free helpers like `core/lower_case.h`.

## Interface
Working: window, tabs (in a column or on top, pinned, muted, in groups), field, suggestions, bookmarks and their folders, cards, the card of each site, pages of Sill, menus, find bar,
developer tools beside the page, dialogs and permissions, sign-in and certificates, pages for errors, notifications,
lists, calendars and colours of forms, also in frames of other sites, the address of links, the zoom, protected video
(Widevine and PlayReady), a floating video, a reading view, screen readers (also the find bar, notices, suggestions,
calendars and colours, tab groups). Pages are printed with the dialog of Windows. Where Sill keeps passwords for a site,
the engine offers none of its own suggestions there.

| Priority | Left |
| --- | --- |
| Medium | Client certificates and notifications of service workers, never tried |
| Decision | Split view: two pages side by side changes how the window is laid out |
| No way found | Choosing what to share of the screen, the inside of the developer tools |

## Speed and memory
To measure first:
- Blocking on against off, on real pages
- The page as a card, while a video plays
- The developer tools while open
- Asking a page for its icon at 64 pixels

Then, none of them measured yet: a profile-guided build; suspending sooner, which needs to notice uploads made with
`fetch`; connecting to a site while its address is typed.

## Blocking
Working: network rules (regular expressions too, in the forms the engine reads as the lists mean them), hiding with
styles and with a script, 42 kinds of script filters and 20 more for the lists of uBlock Origin itself
(99% of the script filters of the lists, YouTube apart), stand-ins for what pages wait for (players, measurements, places for ads), the
choice of lists and the regional ones in the settings, the user's own filters, a count for the page when chosen, and a
weekly check that YouTube still has what its script relies on.

| Priority | Left |
| --- | --- |
| Low | Filters that stand in only for what is blocked anyway (redirect-rule); JSON paths with more than names, depths and one condition |

## Functions
Working: profiles, spaces and private tabs; extensions of the Chrome Web Store and Edge Add-ons, with their side panel, shortcuts and clicks;
passwords, copied behind Windows Hello; importing from other browsers, folders of bookmarks included; installing and
being the default browser; addresses and cards, cards behind Windows Hello.

| Priority | Left |
| --- | --- |
| Essential | Making a passkey (the engine offers them, untried by hand) |
| Essential | Updates: the mechanism is there and off; it needs releases that are public and a key |
| Essential | Downloads that SmartScreen refuses: the list says so, and one that it does not know is asked about in the list of the engine; keeping one is untried by hand, and so is a file that is refused |
| Important | Extensions: rights to the page in front on a click (activeTab), which the protocol cannot give; cards in frames of other sites; opening their own popup and user scripts do not exist in the engine |
| Decision | Translation, which needs a service outside that sees the pages; synchronisation, which needs a place to keep the data |
