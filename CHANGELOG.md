# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added
- Spaces in windows of their own.
- Updates that are signed and go in when Sill ends. Off until there are releases.
- A program that SmartScreen does not know is asked about, instead of being checked for ever.
- Downloads that fail, or are refused, say why.
- Shortcuts of extensions, and their button when they have no page of their own.
- Native window with a tab column and one address and search field.
- Session saving and restoring, reopening closed tabs, one window per profile.
- Suspending and discarding of background pages, with checks for unsent text, sound, capture, downloads
  and form answers.
- Recovery after the engine or a page stops.
- Content blocking with EasyList, EasyPrivacy, the uBlock Origin lists and Peter Lowe's, matched by the engine, with a switch per site.
- Site icons, tab reordering and an application icon.
- Acrylic backdrop, animations, navigation buttons, a loading ring and the Nunito font.
- An optional package identity, so that Task Manager shows the engine under Sill.
- An entry of its own in the Windows volume mixer.
- Background pages are closed sooner: over 600 MB or after 5 minutes.
- The page in front is suspended while the window is minimized.
- The engine starts at the first typed character, so the first address opens sooner.
- Ad elements are hidden, and YouTube ads removed.
- Tracking parameters removed, listed popups kept closed, Global Privacy Control and strict tracking prevention.
- Empty stand-ins for blocked files, and links that only lead elsewhere are skipped.
- Script filters of eleven kinds, with code of our own.
- History, downloads and settings pages, drawn by Sill.
- Suggestions from the history in the field, and buttons for the pages of Sill.
- Bookmarks, as icons over the tabs, with a page of their own and suggestions in the field.
- Cards with the latest history, downloads and bookmarks, in place of the engine's list of downloads.
- Site icons taken at 64 pixels, and icons of the interface larger and on whole pixels.
- The thin scroll bar of Windows 11.
- The engine in English like Sill, with sites still asked for the languages of Windows.
- Dialogs, permissions, sign-in, certificates, notifications and the pages for errors drawn by Sill, with a list of
  what sites were allowed in the settings.
- Installing, and being the default browser.
- Tabs that are pinned, muted or in a group.
- Passwords, and importing from other browsers.
- Extensions of the Chrome Web Store and of Edge Add-ons.
- Profiles, spaces and private tabs.
- Lists, calendars and colours of pages drawn by Sill.
- The address of the link under the pointer, and the zoom, which is kept for each site.
- Printing with the dialog of Windows.
- Closing a tab asks when its page has something unsaved.
- Menus drawn by Sill, also those of the pages, and one for the tabs.
- A find bar drawn by Sill, and the developer tools beside the page (F12).
- Settings for the tabs, and a category for the shortcuts.
- Appearance settings, and animations on the pages of Sill.
- Address bar edited in place, with its own selection and caret.
- Portable build, unit tests and end-to-end tests with memory limits.

### Changed
- New tabs open after all the others, unless the settings say otherwise.

### Fixed
- YouTube videos started without sound after the first one.
- The corners of a page as a card were square at its first showing.
- The process stayed alive, hidden, when the window was closed after pressing Alt.
