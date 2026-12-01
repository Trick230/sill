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
1. Dialogs, permissions and the address of links, drawn by Sill
2. Profiles and spaces
3. Extensions
4. Passwords and private windows
5. Blocking: frames, procedural hiding and stand-ins
6. Measurements, then a profile-guided build
7. Default browser, installer, updates and accessibility

## Interface
Working: window, tabs, field, suggestions, bookmarks, cards, pages of Sill, menus, find bar, developer tools beside
the page.

| Priority | Left |
| --- | --- |
| High | `alert`, `confirm`, `prompt` and leaving a page |
| High | Permissions, with a list by site in the settings |
| High | Address of the link under the pointer |
| High | Pages for errors and for certificates that are not valid |
| Medium | Sign-in of a site, opening another program, client certificates |
| Medium | Notifications of sites, a sign for the zoom, every shortcut of the engine checked |
| Medium | Menus that do not take the focus from the page |
| Low | Buttons of the PDF reader, printing with the dialog of Windows |
| No way found | `select` lists, date and colour pickers, form suggestions, screen sharing, the inside of the developer tools |

## Speed and memory
To measure first:
- Blocking on against off, on real pages
- The page as a card, while a video plays
- The developer tools while open, and each further profile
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
| Priority | Left |
| --- | --- |
| In progress | Profiles that hold spaces: the data is done, the engine and the interface are not connected |
| In progress | Extensions: installing from the Chrome and Edge stores, managing, popups. Most of the interfaces work in a test; opening its own popup and user scripts do not exist in the engine |
| Essential | Passwords, form filling, passkeys (not tested) |
| Essential | Default browser, installer, updates |
| Essential | Private windows, importing from another browser |
| Essential | Protected video, and downloads that SmartScreen refuses (neither tested) |
| Important | More than one window; muting, pinning and grouping tabs |
| Important | Folders and editing of bookmarks; zoom kept for each site |
| Important | Screen readers: nothing is exposed yet |
| Later | Reading mode, floating video, split view, translation, synchronisation |
