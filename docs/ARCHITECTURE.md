# Architecture

Layers, each depending only on the ones before it:

| Folder | Holds | May use |
|---|---|---|
| `src/core` | Tab model, session format, address input, discard policy, filter rules. Pure logic, unit tested | Standard library |
| `src/platform` | Files, downloads, handles, work posted to the UI thread, low-memory notice | Win32 |
| `src/engine` | WebView2: environment, one live page (`TabView`), all live pages (`TabHost`) | core, platform |
| `src/ui` | Window, column, field, drawing, theme | core, engine |
| `src/app` | Start-up, single instance, commands, session saving | everything |

`resources/` has the manifest and version, `tests/unit` and `tests/e2e` the tests, `tools/` the scripts.

## Rules
- A tab is data. It owns a `TabView` only while it is live; discarding destroys the view.
- Everything runs on the UI thread, except the worker that downloads and converts filter lists. It
  shares no state: it gets copies, writes files and posts its result. Engine callbacks must not destroy the view that called them:
  post the work with `UiThread::Post`.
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

## Content blocking
`FilterRules` turns filter lists into declarativeNetRequest rules: filters that only name a domain are
grouped, so tens of thousands of them fit in a few rules. Regular expressions are left out: one that the
engine does not take makes it refuse every rule. A rule with no pattern is tried on every request, so
only large groups of domains are one. `CosmeticRules` writes one sheet for every page, loaded by the
extension, and an index by host that `Blocker` searches when a document starts. In every frame that sheet
made a page with 12 of them 46 ms slower to load, so it stays on the page itself. `Scriptlets` writes the script filters by host
to another index: the script for a page is found when its navigation starts and registered for that page only,
so the other sites cost nothing. An extension would have had to name nearly 20,000 sites in every process. Filters for every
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
- `tests\e2e\run.ps1` (`-Shots DIR` saves screenshots, `-NoLimits` skips the memory limits)
