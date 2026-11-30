# Roadmap

## Principles
1. **Portable.** Every build dependency lives in `deps/`, pinned by SHA-256. Nothing is installed.
2. **Fast and lean.** C++ for all shipped code; compiler and flags chosen by measurement.
3. **Cheap to maintain.** No engine fork and no patched dependencies.
4. **Paid for.** Each feature states its idle cost.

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

## Phases
| Phase | Contents | Status |
| --- | --- | --- |
| Base | Window, tabs, field, session, discarding, tests | Working |
| Daily use | Content blocker, site icons, tab reordering, history, downloads, settings, suggestions (working); passwords | Next |
| Quality | Accessibility, profile-guided build, installer and updates | Planned |
| Extras | Reading mode, floating video, workspaces, split view | Planned |
