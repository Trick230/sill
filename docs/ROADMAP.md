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

## Order
1. With the user: a download that SmartScreen refuses (a test file Windows flags), a client certificate (installed in Windows), a passkey made with Windows Hello
2. More than one window
3. Blocking: frames, procedural hiding and stand-ins
4. Measurements, then a profile-guided build
5. Updates

## Interface
Working: window, tabs (pinned, muted, in groups), field, suggestions, bookmarks and their folders, cards, pages of Sill, menus, find bar,
developer tools beside the page, dialogs and permissions, sign-in and certificates, pages for errors, notifications,
lists, calendars and colours of forms, the address of links, the zoom, screen readers, protected video (Widevine and PlayReady). Pages are printed with the dialog of Windows.

| Priority | Left |
| --- | --- |
| Medium | Client certificates and notifications of service workers, never tried |
| Low | Suggestions in forms, with the passwords; the lists of frames of other sites |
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
The eleven kinds of script filters cover 78% of those in the lists; twenty kinds would cover 91%.

| Priority | Left |
| --- | --- |
| High | Hiding elements in frames of other sites |
| High | Procedural hiding, such as `:has-text` and `:upward` |
| High | Replacing text in scripts, and the kinds that only trusted lists may use |
| High | Stand-ins for google-ima and fingerprint2 |
| Medium | Regular expressions: one that is not valid makes the engine refuse every rule |
| Medium | Choosing lists, regional lists, filters of the user, a count for the page |
| Medium | A check that notices when YouTube changes |

## Functions
Working: profiles, spaces and private tabs; extensions of the Chrome Web Store and Edge Add-ons; passwords; importing from
other browsers; installing and being the default browser.

| Priority | Left |
| --- | --- |
| Essential | Filling forms with addresses and cards; making a passkey (the engine offers them, untried by hand); asking for the PIN of Windows before a password is copied |
| Essential | Updates, which need releases that are public |
| Essential | Downloads that SmartScreen refuses (not tested) |
| Important | Extensions: their shortcuts, side panels and clicks without a popup; opening their own popup and user scripts do not exist in the engine |
| Important | More than one window |
| Important | Screen readers: the find bar, notices, suggestions under the field, the lists of forms and the popups of extensions are not read yet; tabs are a flat list, not grouped |
| Later | Folders of bookmarks imported from other browsers: they come in without them |
| Later | Reading mode, floating video, split view, translation, synchronisation |
