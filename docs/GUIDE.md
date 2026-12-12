# Guide

## Window
- The column holds back, forward and reload, the window buttons, the address and the tabs, with a
  new-tab row after them. Drag a tab to move it. A ring in place of the icon means the page is loading. Drag its top to move
  the window; scroll it with the wheel.
- The tabs may stand on top instead, in the settings: a bar with the address in the middle, the tabs under it and
  then the bookmarks with their names. Its empty parts move the window, and the wheel scrolls tabs that do not fit.
- Click the address, or press Ctrl+L, and type right there. It shows the address without
  https://, and copying all of it copies the full one. Enter opens it; Esc or a click on the page
  leaves it as it was.
- Text without spaces that looks like an address is opened; anything else is searched with the engine chosen in the
  settings.
- Closing the last tab leaves a blank one.
- The right button shows a menu on pages, tabs, bookmarks and the field. On a page it has what the engine offers, and
  Inspect. The page keeps the focus until the arrows are used.
- A tab can be pinned, muted or put in a group of a colour, in its menu. Those that are pinned stay first and have no
  cross; links opened from a tab of a group join it. The sign of one that plays mutes it.
- The theme follows Windows unless the settings say otherwise, and so do animations, which also stop while the battery
  saver is on. Glass shows the windows behind; while the transparency effects of Windows are off it shows the wallpaper,
  blurred by Sill.
- Sill and the menus of the engine are in English. Sites are asked for the languages of Windows, and their dates and
  numbers follow it.

## Shortcuts

| Shortcut | Action |
| --- | --- |
| Ctrl+T | New tab |
| Ctrl+W, Ctrl+F4 | Close tab |
| Ctrl+Shift+T | Reopen the last closed tab, up to 50 |
| Ctrl+L | Address field |
| Ctrl+Shift+B | Turn content blocking off or on for the site of the page |
| Ctrl+D | Bookmark the page, or no longer |
| Ctrl+Shift+O | Bookmarks |
| Ctrl+Tab, Ctrl+Shift+Tab | Next, previous tab |
| Ctrl+1 to Ctrl+8, Ctrl+9 | Tab by position, last tab |
| Ctrl+F; F3, Shift+F3 | Find in the page; next place, the one before |
| F12, Ctrl+Shift+I | Developer tools, beside the page |
| F5, Ctrl+R | Reload, also after a page stopped working |
| Ctrl+H, Ctrl+J, Ctrl+, | History, downloads, settings |
| Ctrl++, Ctrl+-, Ctrl+0 | Larger, smaller, usual size, kept for each site |
| Ctrl+P, Ctrl+S | Print, save the page |

Other page shortcuts, such as zoom and print, are WebView2's own.

## Command line

| Argument | Effect |
| --- | --- |
| `URL` | Opens it. Handed to the running window when there is one |
| `--data-dir=PATH` | Profile folder. Each folder has its own window |
| `--budget-mb=N` | Engine memory that triggers discarding, 600 by default |
| `--suspend-after-ms=N` | Time out of sight before a page is suspended, 60000 by default, 1000 at least |
| `--no-blocking` | No content blocking and no list downloads |
| `--filter-list=URL` | Uses this list instead of the built-in ones. Can be repeated. https only, except localhost |
| `--trusted-filter-list=URL` | The same, for a list whose script filters may do anything in a page, as those of uBlock Origin may |
| `--test-hooks` | Messages for the end-to-end tests |

## History, downloads and settings
Ctrl+H, Ctrl+J and the buttons at the bottom of the column show the latest in a small card; its last row, or the
shortcut again, opens all of them in a tab that needs no engine. Ctrl+, opens the settings. A download shows its card
for some seconds when it starts. Type on the history page to search it.
History is kept on this PC for 90 days, which the settings change; only http and https pages are in it. The
settings take effect at once, except turning blocking on or off, which waits for the next start.

The field suggests pages from the history and the bookmarks as you type: choose with the arrows or the mouse.

## Bookmarks
Ctrl+D, or the star at the right of the address, keeps the page; the same again lets it go. The first three rows of
them stand as icons over the tabs: a click opens the page in the tab in front, the middle button opens
it behind, and dragging puts them in order. Ctrl+Shift+O or the button at the bottom of the column shows the latest,
and all of them when asked again; type there to search. They are in `bookmarks.txt` in
the profile and stay when the history is cleared.

A bookmark goes into a folder by dragging it there, or with Folder in its menu, which also makes a new one or takes it
out. Edit, in the same menu or on the bookmarks page, changes its name, address and folder: choose one from the list,
or type the name of a new one. Dragging puts the folders in order too. They stand after the bookmarks over the tabs; a
click shows what they hold right under them, the middle button opens all of it, and their menu renames or removes them
(their bookmarks stay). In what a folder shows, dragging puts the bookmarks in order and the right button has the menu
of each.

## Settings
| Category | What it has |
| --- | --- |
| General | Search engine |
| Appearance | Theme, the page as a card, tabs in a column or on top, side and width of the column, size, glass, animations |
| Tabs | Opening the tabs of the last time, where new tabs and links open, where closing one leads, bookmarks beside the tabs |
| Memory | When idle pages are suspended and discarded |
| Downloads | Folder, asking for each file |
| Blocking | Ads and trackers, tracking prevention, the filter lists and your own filters, sites where it is off |
| Addresses and cards | What forms are filled with: cards without their code, and only after Windows Hello. Not in frames of other sites, nor in private tabs; cards only over https |
| Privacy | How long history is kept, clearing it, clearing the data of sites, what sites were allowed or refused |
| Keyboard and mouse | Shortcuts and gestures |

## Find and developer tools
Ctrl+F shows a bar over the page. Each page keeps its own text while the tab stays on it; Enter or F3 goes on, Shift
goes back, Esc closes it.

F12, or Inspect in the menu of a page, opens the developer tools of the engine at its right; drag the space between
them to resize, and press F12 again to close. They are of one tab at a time and follow it. What they changed in the
page, such as scripts turned off or a slow network, is undone when they close.

## What pages ask
Questions of a page, such as a dialog, a permission or a sign-in, stand over it and go with its tab. Esc takes one back;
a permission taken back that way is asked again another time. Closing a tab whose page has something unsaved asks
first; a second Ctrl+W closes it anyway. So does closing the window.

A page that cannot be opened is replaced by one that says why. When its certificate is not valid the user may go on,
for that certificate and until Sill closes; the address then says that it is not safe.

## Profiles, spaces and private tabs
The button at the bottom right of the column has them. A profile has sign-ins, history and bookmarks of its own. A space
is a set of tabs inside a profile, signed in with it unless it was made apart; those of the profile are icons over the
buttons, with a menu for their name, icon, colour and place. Ctrl+Shift+1 to Ctrl+Shift+9 go to them.

A space is shown in the window it is chosen in, or in one of its own with "Open in a new window" in its menu. It is in
front in one window only: choosing it elsewhere brings that window. Its pages go along without being loaded again. Closing
a window keeps its tabs for when the space is opened again; closing the last ends Sill. Private tabs are in one window.

Ctrl+Shift+N opens private tabs, and closes them all the second time. Nothing of them is written down: no history,
session, icons, zoom or downloads, only the files that were downloaded. Blocking cannot be turned off for a site there.

In a test with one page in each, a second profile and two more pages took the engine from 153-155 MB to 207-211 MB.

## Extensions
Open the page of an extension in the Chrome Web Store or in Edge Add-ons and press "Add to Sill", over the page. Sill
says what it may do before it is added. The puzzle button of the column has those of the profile in front, and their
pages; the settings turn them off, open their options and remove them. They are looked for newer versions once a day,
and one that asks for more is not updated by itself. Private tabs have none.

Their shortcuts work while a page is in front, unless Sill uses the same keys, and the settings show them. An extension
with no page of its own is told that its button was pressed, but is not given the page for it: what it may do there is
what it was given when it was added.

Only extensions of manifest version 3 run, as the engine has no other. Native programs were not tried.

## Passwords
Sill offers to keep the password that a page is sent, and offers those it keeps on a click in the field, for the site
that is in front and no other. Where a new one is made it offers a strong one. They are kept on this PC, protected by
Windows for its user, and shared by the spaces of a profile; private tabs neither keep nor offer any. The settings copy
them, remove them, and import them from the CSV file of another browser. A copied one stays out of the history of the
clipboard and leaves it after half a minute.

The general settings import the bookmarks and the history of other browsers: Firefox and those made on Chromium.

## Installing
The general settings install Sill for the user, with a shortcut in the start menu and an entry in the list of programs
to remove it, and list it among the browsers of Windows; the choice of the default one is made in the settings of
Windows. `sill.exe --install` and `sill.exe --uninstall` do the same. The data stays when it is removed.

## Sound
Sill has its own entry, with its name and icon, in the Windows volume mixer, apart from other apps that use
WebView2. It appears when a page starts to play.

## Screen readers
Narrator and other tools of UI Automation read what Sill draws itself: the buttons, tabs, bookmarks and
spaces of the column, the pages of Sill with their headings, switches and choices, menus, cards and
dialogs, and the names of fields. They can press, choose and turn those parts too. Pages are read by the
engine. Nothing of this runs until such a tool asks.

## Task Manager
Windows groups processes by executable or by package identity, and the engine runs as another
executable. `tools\identity.ps1 -Register` gives the Sill in `build\bin` an identity for the current
user, so the engine appears under it. It needs the Windows developer mode, moves nothing, and
`-Unregister` undoes it. Sill works the same without it.

## Data
The profile is a `data` folder next to `sill.exe` when that folder exists, otherwise
`%LOCALAPPDATA%\Sill`. It holds `session.txt`, one more for each space, `spaces.txt`, `windows.txt`, `bookmarks.txt` and `downloads.txt`, each with its previous version
in `.bak`, `history.txt`, `settings.txt`, `zoom.txt`, `passwords.bin`, `forms.bin` (addresses and cards), `Icons` with site icons, `Extensions`, `Blocker` with the filter rules and the sites where blocking is off, and `WebView2`
with cookies and site data. A session or bookmarks that cannot be read are kept as `.unreadable`. Icons
not refreshed for 60 days are removed.

Sign-ins may not survive moving the profile to another PC, because the engine encrypts cookies for the
Windows account.

## Content blocking
On by default. The first page starts the download of EasyList, EasyPrivacy, Peter Lowe's list, five
uBlock Origin lists and the regional list of the language of Windows; the rules apply as soon as they are
ready and are refreshed when older than four days. The settings turn each list on or off, others too
(cookie notices, annoyances, tracking in addresses, malicious sites, regional lists of other languages),
and open `my-filters.txt`, the user's own filters, which count once it is saved and Sill is in front again.
They can also count what is stopped on each page, shown in the card of its site. It is off by default: the
engine then reports every request to Sill, and a page of 400 requests took 123 ms to load instead of 107. A list that does not answer is used as it was, or left out, and is tried again after an hour at the
earliest. Nothing changes without EasyList.

Ctrl+Shift+B turns blocking off for the site, which then shows "(ads allowed)" next to its address. It
covers the subdomains too. Elements are hidden with style sheets: the filters for every site through the extension, on the page itself
and not in its frames, and those for one site by Sill. Filters for one site that CSS cannot express (`:has-text`,
`:upward`, `:matches-css`, `:matches-attr`, `:matches-path`, `:min-text-length`, `:xpath`, `:remove`) are applied by a
small script on that site only, again when the page changes; `:style` becomes CSS. The script filters of 42 kinds run in the
pages of the sites they name, from code of Sill: the lists only give names and patterns. The lists of uBlock
Origin itself are trusted with 20 more, which rewrite scripts and answers, set any value, cookie or
stored item, and click; other lists never reach them. Other script filters, and those the engine cannot
express exactly, are skipped; regular expressions are kept in the forms that the engine reads as the lists mean them. Tracking parameters that the
lists name are removed from addresses, windows to the hosts they name are not opened, and pages are asked not
to sell or share data (Global Privacy Control). The tracking prevention of the engine is set to strict for the
whole profile, so Ctrl+Shift+B does not change it. Some blocked scripts, images and
sounds are replaced by empty ones, so that pages do not break, and links that only lead to another site go
there directly. On YouTube a small script removes the
ads from the data of the player. `tools\youtube_check.ps1` checks over plain HTTP that what it relies on is still there, and runs
each week in the workflow `youtube`, which fails when YouTube changed.

## Discarding
Background pages are suspended after a minute, which stops their scripts. So is the page in front while
the window is minimized, unless it plays sound, captures or downloads. The least recently used one
is discarded when the engine is over its budget (pages used in the last minute are spared), after 5
minutes idle, or when Windows reports low memory. Its tab stays, always; selecting it loads the page again at the same scroll
position.

Never discarded: the page on screen, sound, pages that asked for microphone or camera, downloads in
progress, pages that answered a form, and pages with unsent text.
