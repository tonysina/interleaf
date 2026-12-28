## [Unreleased]

## [2026.12.15] - 2026-12-28

### Fixed

- The SD card runs at 20 MHz instead of 40, inside the 25 MHz limit for this kind of connection. Another X3 owner's card was corrupted at 40 MHz.
- KOReader sync finds the exact place again when the position comes from a newer KOReader, instead of only the approximate percentage.
- Bookmark sync no longer gets stuck when a book reaches 128 synced bookmarks: deleting one makes room for the next. It also recovers when a sync was cut off halfway, and still sends the deletion of a book's last bookmark after the book moves to Read.
- When a book's saved position cannot be read, opening the book no longer overwrites it with the start of the book. It is replaced only once you turn a page.
- Enlarged JPEG images no longer read past the edge of the decoded image.
- Pairing a second Bluetooth keyboard no longer erases the first one's pairing. A keyboard that already lost its pairing must be paired again once.
- Wi-Fi: the first automatic connection gets 15 seconds instead of 7, and a network scan the radio refuses is retried instead of showing an empty list.
- A power press while the reader syncs before sleep wakes it. Before, the reader ignored the button until the sync ended, up to 15 seconds. What was not sent yet goes with the next sleep.
- Paragraphs, headings and quotes that a publisher marked as the start of a print page show their text instead of disappearing. Every book is indexed again once after this update.
- Indexing that starts after a quiet moment on a page runs at full speed from its first step.

## [2026.12.14] - 2026-12-15

### Added

- Undo an accidental chapter jump in EPUB books: right after holding a button to skip a chapter, and before you turn a page, hold the opposite button or press Back to return to the page you left. At any other time Back works as before.

### Changed

- Holding a reader button for an action (chapter skip, font size, rotation) now takes 0.75 seconds instead of 0.6, so a page turn that lingers on the button no longer skips a chapter. Short presses turn pages as quickly as before.

### Fixed

- A chapter with a table inside a table cell opens again; before, it always failed to open on the X3.
- A very long image description or attribute (over 4 KB) no longer cuts the chapter off at that point when the cut fell inside a character or `&quot;`.
- Ruby (furigana) stays on its own word when an earlier word on the line is hyphenated or broken.
- Manage Fonts: after updating or failing to download one font, the list no longer acts on the row next to the one highlighted, and a retried Update all no longer leaves the list empty.
- Deleting a book from the Library hides the Bookmarks & Clippings row when that book held the last ones.
- Choosing a book's dictionary reports no change when it could not be saved, instead of acting as if it was.
- Status bar settings save once when you leave the screen, not on every press of buttons 3 and 4.
- Auto Sync on sleep uploads a book's clippings only after you add or delete one, instead of re-sending all of them every time. Books with many highlights no longer run out of sleep-sync time before bookmarks and new clippings from other devices sync.
- Bookmark sync keeps working after you change the sync server or username: each book starts afresh with the new account. If a bookmark deletion was still unsent to the old account, that book waits until you switch back, so the deletion is not lost.
- Opening a settings screen (a keyboard, a picker, a confirmation, a submenu) when memory is very low now stays on Settings instead of restarting the reader.
- Pages using a font style that falls back to another style (e.g. UI italic) no longer slow down glyph drawing.

## [2026.12.13] - 2026-12-15

### Changed

- Lyra Carousel and Minimal keep their own Home screen, but every other screen (headers, lists, button hints, popups, keyboard, reader menu) now uses the RoundedRaff look.
- RoundedRaff look: folder names in the file browser have no square brackets, and only titles, section headers and the selected row are bold.
- On Lyra Carousel Home, Left and Right switch books or icons. Down jumps to the icons, and Up returns to the highlighted book. Lyra Carousel and Minimal Home details, including Minimal’s Menu popup, use the RoundedRaff look.
- Settings > Display > Theme is now **Home Screen**, with two choices: Carousel (the default) and Minimal. Both use the RoundedRaff look. A saved Dashboard theme comes up as Minimal; every other old theme comes up as Carousel, and the change is saved.

### Removed

- The Classic, Lyra, Lyra Extended, Dashboard and Cover Grid themes, and RoundedRaff's own list Home. The Dashboard sleep screen stays. The firmware is 43 KB smaller.
- Settings > Controls > Menu navigation (Directional or Legacy). It no longer changed anything: the side buttons move every list and the front buttons step values. A saved choice is ignored.

### Fixed

- Changing the theme many times in Settings no longer crashes the reader (it ran out of memory after about ten changes).
- A UI Scale or Home Screen value chosen from its popup in Settings now applies at once, not only after leaving Settings.
- Dictionary word selection, a dictionary definition shown over the page, and footnote previews no longer blank the book text around the button hints (#914 had come back).
- UI Text Darkness no longer fills in letters: white text (a highlighted row, the dark sleep screens) is not thickened, and bold interface text stops at the Dark amount under Darker. Regular black interface text and reader text are unchanged.

## [2026.12.12] - 2026-12-11

### Changed

- Settings > System > Release Notes, and the What's New screen after an update, show InterLeaf's own notes (CrossInk 2.0.0's notes are gone). The header shows the InterLeaf version without a "v".

### Removed

- Interface languages: InterLeaf's menus are English only. Settings > Language, installing interface languages from the SD card (`/.crossink/languages`), Download Languages (it had no download server) and the language-update prompts are gone. A device set to another language starts in English; settings and reading data are kept.
- Hyphenation Packs install only from the SD card (`/.crossink/hyphenation`); the download option is gone, and the screen lists only English and the packs on the card. English hyphenation stays built in, and books in other languages open and read as before.
- The firmware is 118 KB smaller and uses 2,384 bytes less static RAM, which leaves that much more free memory on every screen.

## [2026.12.11] - 2026-12-11

### Security

- File Transfer: other websites open in your browser can no longer list, upload, move, delete or change files and settings on the reader. The reader now refuses any change request (web page, WebDAV or the upload connection) that comes from a page it did not serve. Tools without a browser (curl, the Calibre plugin, WebDAV apps) work as before. Open the portal by the reader's IP address or `interleaf.local`.
- A web "move" can no longer put a file into the reader's protected settings folder.
- OPDS passwords are only sent over https connections whose certificate is checked. KOReader sync and stats upload refuse https servers, because the reader cannot check their certificates yet; plain http servers on your own network work as before.
- One wrong time from the network can no longer push the reader's clock far into the future, which could lock borrowed books as expired for good.

### Fixed

- Bookmarks: on some chapter lengths, a page counted the next page's bookmark as its own, so the bookmark icon showed on the wrong page and removing it deleted the next page's bookmark.
- Opening a bookmark in another chapter, or from Home, could land one page early.
- A book's own settings (font, margins, overrides) and its dictionary choice are saved safely: a power cut while saving no longer resets them to defaults.
- Books with a very long chapter title in the table of contents open again; before, they never opened or the reader restarted.
- Books with 65,536 or more table-of-contents entries open.
- Quoted text such as `content:"{"` in a book's CSS no longer drops the rest of the book's styles.
- A broken PNG image in a book no longer crashes the reader.
- Dictionary entries with very deep formatting no longer restart the reader.
- Leaving keyboard mode right after starting it no longer leaves Bluetooth running, which could crash the reader.
- Downloads from the web portal use less stack memory.

### Changed

- The reader is called InterLeaf on the network: the File Transfer hotspot is `InterLeaf`, the router shows `InterLeaf-<mac>`, and the portal address is `http://interleaf.local/` (was `crosspoint.local`). Update any bookmark or router reservation that used the old names.
- Stats backups are saved to `/.interleaf-stats-backup/` and the support export to `/interleaf-support.json`. Restore still finds backups in the old `/.crossink-stats-backup/` folder.
- Screens and the web portal no longer mention CrossInk, CrossPoint or the X4, except for the CrossPoint Reader Calibre plugin and CrossPoint Sync, which keep their names.
- The release notes screen no longer shows the CrossInk changelog link.

### Removed

- Code for hardware the X3 does not have: frontlight, touch screen and its gestures, the capacitive Home key, USB drive mode and PSRAM. The firmware is 57 KB smaller and uses 328 bytes less static RAM. Settings files from earlier versions still load: removed settings are ignored.
- CrossInk's website, its release and asset-publishing jobs, and CrossInk's release notes from before the fork.

## [2026.12.10] - 2026-12-10

### Fixed

- Opening a clipping (Library > Bookmarks & Clippings > clipping > Open, or from the reader) now lands on the page with the clipped words, also after a font size, font or margin change. Before, a clipping saved while the chapter was still being laid out could open many pages too far, on a page without the words.
- Tilt page turns: the motion sensor is reset at startup. It stays powered through restarts and sleep, and could keep a stuck state in which tilt never responded.
- Clipping selection uses much less memory. It no longer copies the whole screen (about 52 KB) when it opens or turns a page. It keeps only the page on screen and redraws it on each cursor move, as Lector's quote selection does. Clipping right after opening a book could leave under 8 KB of free memory and reload the page from the SD card on every cursor move. Selection, highlights and saved clippings look the same as before.

## [2026.12.9] - 2026-12-10

### Added

- UI Text Darkness (Settings > Display, after UI Scale): Normal, Dark or Darker for all text that is not book page text: Home, the Library, Settings, menus and popups, button hints, headers, the reader's status bar and reader menu, and toasts. It thickens each letter the same way as the book's Text Darkness with anti-aliasing off, whatever the anti-aliasing setting. The book page keeps following Text Darkness in Settings > Reader. Normal (the default) looks exactly as before.

## [2026.12.8] - 2026-12-10

### Changed

- "Bookmarks & Clippings" moved from Home to the top of the Library: when you have bookmarks or clippings, the Library list starts with that row, above the pinned books, in every sort (not in the cover grid or search results). Button 2 opens it and Back returns to the Library. Home has one row fewer, so on Lyra Extended at large UI scales Settings no longer touches the button hints.

## [2026.12.7] - 2026-12-10

### Added

- Favourite books: "Pin to Top" in a book's More... menu (Library and Browse Files, right after Mark as Finished) keeps the book first in the Library, under a "Pinned" heading in every sort, in the order you pinned them. On Home the book you are reading keeps the first place; pinned books come next, then the other recent books. A small bookmarked-book icon marks pinned rows. "Unpin" in the same place, or Remove from History, takes it off. Pins survive restarts and moving or renaming the book, and are never pushed out of the 18-book history. Minimal and Dashboard, which show one book, are unchanged.

## [2026.12.6] - 2026-12-09

### Changed

- Text Darkness now also darkens text with anti-aliasing off: Dark thickens each letter by one pixel to the right and down, Darker by two pixels to the right and one down ("Paperback Look" from Lector, diogo7dias/lector, MIT). Only the page text changes; the status bar and menus stay as they are, and pages with anti-aliasing on look exactly the same.

## [2026.12.5] - 2026-12-09

### Changed

- Books no longer leave the first line of a paragraph alone at the bottom of a page, or its last line alone at the top of the next, when the paragraph is four or more lines long: the page ends one line early instead. Rule ported from Lector (diogo7dias/lector, MIT). Chapters lay out again the first time they open.
- Anti-aliased page turns do less work: the first 80-row band of the anti-aliasing pass skips lines that cannot reach it instead of shaping every line on the page. Pages look exactly the same (CrossPoint #4652).

### Fixed

- With Book Page Count on the status bar, looking up a word or starting a clipping no longer runs short of memory: the background page count pauses while they are open and resumes after.
- Auto Sync no longer says "Jumped to 45% from Kindle" when the other device's position could not be found in this copy of the book; the book stays where it was.
- Notes with a Bluetooth keyboard: pressing Caps Lock no longer pauses typing while the keyboard's Caps Lock light is set; the light is looked up once when the keyboard connects.
- Settings: stepping a value with the side buttons 3/4 saves it once, when you move to another row or leave Settings, instead of writing the settings file on every press. Button 2 still saves at once.
- Indexing a book with a large stylesheet or an SD font uses less memory: stylesheet rules spill to a temporary file on the SD card instead of being cut short when memory runs low, and an SD font rebuilds only the letters of the current page when the larger set does not fit (CrossInk).
- Button presses are read straight from the two button ladders and the power button, and a crash report now names the cause (for example "Load access fault" or "Task watchdog reset") when the crash left no message (CrossInk #998).
- The firmware build now uses the chip's built-in (ROM) memory-copy routines and fails if memcpy would sit where it cannot run while the flash is busy, which on CrossInk caused start-up loops. This also leaves about 600 bytes more free memory (CrossInk).
- Uploading a new copy of a book, or clearing its cache, keeps the book's own dictionary choice and its footnote return position (CrossInk).
- Closing a dictionary definition with an SD font no longer re-indexes the chapter when memory was short: the reader first retries loading the font sizes the chapter uses (CrossInk #1001).
- Opening a book no longer flashes a Loading popup first: an EPUB goes straight to its page (or to Indexing on a first open), and other books show Loading only when the open takes longer than 0.3 s, including from Home or after sleep (CrossInk #995).
- After a layout change, the rebuilt pages of the current chapter are kept even if you leave before the chapter finishes indexing, so reopening the book does not index it again. The log names the layout setting that changed (CrossInk #995).
- A chapter laid out again after a layout change keeps its new pages when it is interrupted, even if an older half-built layout of the chapter under the old settings had more pages; the old layout no longer blocks the new one, so the chapter is not laid out from the start again on the next open.
- A line break (`<br>`) in verse or letters no longer adds paragraph spacing when Extra Paragraph Spacing is on; blank lines and gaps between stanzas stay. Only books read with Extra Paragraph Spacing lay out again (CrossInk).
- With Embedded Style on, a forced Paragraph Alignment (Justify, Left, Center or Right) now sets only the alignment of prose: centred headings, captions, images and verse keep the book's alignment. Only books read with Embedded Style on and a forced alignment lay out again (inspired by CrossPoint #4682, via CrossInk).
- With an SD font, publisher font sizes (small print, headings) use the nearest size that is loaded, so text no longer shrinks far below the chosen size; books read with an SD font lay out again. A font-size change made in the reader menu on the X3 buttons is kept even when the menu had too little memory to draw its preview (CrossInk).
- Soft hyphens no longer show in chapter titles in the table of contents and the status bar, also in books indexed before this change; their cache is not rewritten (CrossPoint #4659 by kanavnet, via CrossInk).
- A Bluetooth keyboard or page turner no longer disconnects after about 8 seconds idle: the reader accepts the keyboard's connection timing request and keeps its own 8 s timeout (Free-Ink SDK #236).
- With an SD-card font (Bitter, ChareInk, Lexend Deca), the space after a word that ends in a positively kerned pair no longer disappears: word widths now include the kerning. While a chapter is laid out the reader keeps a small kerning table (up to 20 KB, only when at least 44 KB stays free; otherwise it measures as before). Books lay out again once (CrossPoint #4553, via CrossInk).
- Covers and chapter illustrations sized with page-relative units (`vh`, `vw`) or `auto` show at the intended size and proportions; stylesheets are read again once when a book reopens (CrossInk).
- An image with both a CSS width and height is fitted inside that box with its own proportions instead of being stretched, for example chapter-head art that a cover rule gave a height (CrossInk #996).
- Letter spacing in the built-in Bitter and Lexend Deca and the Inter menu font is corrected: when a font has both an old and an OpenType kerning table the OpenType one is used, and a pair's specific rule is no longer added to its general rule. The SD-card Bitter and Lexend Deca files are rebuilt the same way (replace them on the card; ChareInk is unchanged). Spacing between some letter pairs changes slightly (CrossPoint #3795 and #4691, via CrossInk).

## [2026.12.4] - 2026-12-09

### Added

- **Auto Sync** pulls the open book's position when the reader wakes: it joins a saved Wi-Fi network (up to 5 seconds), and if another device is further along it jumps there and shows "Jumped to 45% from Kindle". It never jumps backwards, skips below 20% battery, with no saved network, or within 10 minutes of the last pull, and any button press during the check opens the book at once. With Ask on Conflicts, it asks first.
- **Sync Now** on the reader menu's front page syncs the open book.

### Changed

- **Auto Sync**, the first row of Settings > System > Sync Server, replaces Sync on Sleep (a saved Sync on Sleep choice carries over). It turns itself on when an account is first saved, and the side buttons 3/4 flip it. Changing the server URL no longer turns it off.
- A sync server that answers HTTP 412 to reading stats or clippings (a plain kosync server) is treated as not supporting them, so a book sync reports its position as synced.

## [2026.12.3] - 2026-12-08

### Added

- Minimal and Dashboard themes: Notes is in the Home menu, as on the other themes.

### Changed

- The book More… menu says "Reset Book Settings" (was "Reset Book Reader Settings"), so it fits at every UI Scale.

## [2026.12.2] - 2026-12-08

### Fixed

- Home keeps all available menu entries visible at every UI Scale on the X3. Classic, RoundedRaff, and Lyra Carousel scale their Home menu text, and RoundedRaff gives long button hints more room.
- Two-choice confirmations and the Wi-Fi Save and Forget prompts show the front buttons that switch the choice. Notes, the reader menu and the Minimal and Dashboard Home menus stop at the list ends when a side button is held.

## [2026.12.1] - 2026-12-08

### Changed

- **UI Scale** now offers 12, 14 and 16 (the UI text size in points) and defaults to 14; earlier Small and Large settings move to 14. Button hints use the next smaller size and their boxes grow to fit the label, and headers, popup titles, the Lyra Home menu and Reading Stats follow the scale.

## [2026.12.0] - 2026-12-08

### Removed

- Remove Check for Updates, SD Card Firmware Update and the Up + Power recovery screen: InterLeaf updates by USB only.

### Added

- Add a **Book Page Count** status bar item: your page in the whole book and the book's total in screen pages, `~X/Y` while estimated and `X/Y` once every chapter has been laid out. Remaining chapters are laid out in short steps while you rest on a page and while the reader prepares books on the charger; counts are saved for the last four fonts and layouts.
- Add **Notes** on the home screen: a Bluetooth-keyboard notes mode with a notes list (newest first) and a word-wrapped editor for `/notes`. New notes save as `.md` named after their first line; existing `.txt` notes open and save in place. Notes autosave after 10 s of idle, at most every 3 s on a paragraph break, and on leaving the editor; keyboard pairing stays reachable from the notes list.
- Notes editor: a Menu (button 2 or Ctrl+M) with Font Size (Small, Medium, Large), Word Count, Keyboard Layout, Shortcuts and Rename Note; keyboard shortcuts Ctrl+S save, Ctrl+N rename, Ctrl+W words and characters, Ctrl+K next keyboard layout. Keyboard layouts other than US load from `/notes/layouts/*.txt` on the SD card (see `docs/keyboard-layouts.md`); the active one shows its tag (for example `DE`) in the editor.
- Notes editor: writing modes (Normal, Typewriter with the cursor line kept in the middle, Pagination with whole-page turns and "Page X/Y"), Focus mode (text only), Find (Ctrl+F; Enter for the next match) and undo/redo a word at a time (Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z). Ctrl+T and Ctrl+P switch Typewriter and Pagination on and off, Ctrl+H Focus mode; the editor menu has Writing Mode and Focus Mode rows.
- Notes: hold Select on a note for Rename, Delete and Select notes (tick several notes and delete them together); Markdown notes show an `md` tag; the Notes and Keyboard tabs say what to do when they are empty; the keyboard's Caps Lock light follows Caps Lock; a typed name goes straight into the Rename field.
- Add a Bluetooth keyboard mode: pair and type from a BLE keyboard, with passkey pairing, bonded-keyboard reconnect, and a type-to-test screen. Reach it from **Bluetooth keyboard** in System settings.
- Add 18 pt and 20 pt sizes for the built-in Lexend Deca and Bitter reading fonts.
- Show the configured book or chapter time remaining beside book progress in the reader drawer and button menu.
- Support ten new Indic scripts when you using a compatible font. (CrossPoint #3787).
- Show a Delete button when viewing a clipping (#936).
- Add an optional Dutch hyphenation pack for EPUBs (#970).
- Add optional Sync on Sleep for EPUB progress, plus bookmarks, clippings, and reading sessions on compatible servers (CrossPoint #4531).
- Download more EPUB hyphenation packs over Wi-Fi and install compatible community packs from an SD card.
- Record and sync start and end book progress for EPUB and XTC reading sessions (#941).
- Prepare EPUBs in a selected folder and its subfolders while plugged in and asleep. Unplugging keeps the pages already prepared. Choose **Prepare Books While Charging** in System settings.

### Changed

- The firmware is now called **InterLeaf**: boot and sleep screens (new iL leaf logo), Settings footer, About, error messages, the web portal (title, header, footer, new logo and tab icon) and the default device name (**InterLeaf X3**). The **CrossInk Default** render mode is now called **Default**. SD-card folders and files keep their names (`/.crosspoint/`, `/.crossink/`, `crossink-support.json`).
- Versions are now calendar versions, `YEAR.MONTH.N` (N counts releases in that month, from 0), starting at **2026.12.0**; development builds add the git hash (`2026.12.0+c3729c5`).
- Library's Sort, Search and Settings moved to a Sort row above the first book. Delete is in More... and always asks first.
- Notes has no tabs: a Keyboard row at the top of the notes list shows the connected keyboard (or "Not connected"); button 2 opens the keyboard page (pair, connect, forget) and Back returns to the list. The keyboard's Left/Right arrow keys now press front buttons 3/4.
- One button rule on every screen: the side buttons move, button 1 is Back, button 2 opens or does the row's main thing. On a setting, buttons 3 and 4 change the value in place. On any other row button 3 is blank, and button 4 is the row's other action when there is one (Library and Browse Files book: More..., with Reading Stats inside; Library Sort row: More... with Search, Settings and Refresh Library; Notes note: More... with Rename first; ticked notes: Delete; paired keyboard: Forget, still asking first; OPDS catalog: Search; dictionary: Switch; clipping: Delete; saved Wi-Fi network: More... with Forget and Retry). On the carousel and cover-grid Home, the side buttons move through the covers and then the menu; buttons 3 and 4 do nothing. The Frontlight time picker's buttons 3 and 4 now read Previous / Next (they pick the field), and hints that named buttons with no job (Reading Stats Back / More, the image viewer's < / >, the Settings file list's Up / Down) are gone.
- The one button rule now covers Settings sub-pages and the Notes editor menu. Buttons 3 and 4 step values in place, and the side buttons move through options. All four move buttons switch the choice in confirmation dialogs. Clear Cache defaults to Cancel. Folder rows leave button 4 blank, and the folder picker has a Use this folder row. Tapping a side button at the end of a list wraps, and holding it stops at the end. Book More... puts Mark Finished or Unfinished first, Send to Nearby Device after Sync Book, and Delete Book last. Saved Wi-Fi puts Retry first. Back closes a note's More... menu.
- The one button rule now covers the reader lists, the reader's Controls page and Reading Stats: button 4 deletes a bookmark, clipping or looked-up word (it always asks first), buttons 3 and 4 change Controls values, a side-button press wraps in footnote links, and the side buttons only turn Reading Stats pages. The Prepare Books While Charging button 4 reads **Turn Off**.
- Buttons 3 and 4 now wrap a setting's value at either end, everywhere: from the last choice a press of 4 goes to the first and 3 goes back; numbers wrap from max to min, and a switch flips on either button (its hints read < and >). Holding a button still stops at the end. In the reader menu this covers font size, spacing, margins and the other value rows.
- **Prepare Books While Charging** shows its folder (or OFF) on the Settings row. Button 2 opens the folder picker directly, now titled **Prepare books from**, whose first row names the folder it picks (**Use this folder (/books)**). Button 4 turns it off.
- Every list moves with the side buttons only; front buttons 3 and 4 no longer move a selection and are blank unless the screen gives them a job (see the one button rule above). Blank buttons draw nothing.
- The reader menu has no tabs: it opens on a front page with the most-used actions (Select Chapter, Add Bookmark, Go to %, Auto Page Turn, Reading Stats, ...) and rows that open Font, Layout, Bookmarks & Clippings and Book Settings. Back returns to the front page, then closes the menu. The side buttons move through every list in the menu; on a setting, buttons 3 and 4 change it in place (OFF / ON, or < / >), with the text preview updating at once.
- Settings has no tabs: it opens on a list of its categories (Display, Reader, Controls, System); button 2 opens one and Back returns to the list. The side buttons move through the rows. On a setting, buttons 3 and 4 change it in place: OFF / ON for a switch, < / > for a choice or a number (no popup). Settings with their own picker screen (font, sleep time, margins, spacing) still open it with button 2.
- Book Page Count finishes more books: the count resumes on its own once memory recovers instead of waiting for a page turn, no longer pauses on a reported 32 KB block that is 12 bytes short, and goes on with other chapters when the chapter you are reading cannot finish laying out.
- Delete confirmations read "Delete <name>? This cannot be undone." in Library, Browse Files and Notes.
- With Incremental indexing, devices with PSRAM finish laying out the current EPUB chapter while you read instead of stopping after a set number of pages.
- Focus Reading bolds the first letter of short words and half of longer words, rounded up to a maximum of nine letters.
- Return to the reading position sooner after EPUB font and layout changes in Incremental mode. Update Chapter Page Count when background indexing finishes if the display can refresh the status bar on its own.
- With Incremental indexing, PSRAM devices prepare the first pages of the next EPUB chapter while you read for a smoother chapter turn.
- Smaller firmware downloads, especially on X3 and X4, by packing built-in glyph records, sharing font and icon data, and including the BMI270 motion driver only on compatible hardware.

### Fixed

- Section header underlines stay visible above a selected row, and popups no longer cover the battery level.
- Notes editor lines wrap by the real width of each letter, so wide letters no longer run past the right margin.
- Button hints wider than their button ("Connect", "« Cancel") get a wider outline instead of touching it.
- Clear the DNS cache safely when Wi-Fi addresses change to prevent a possible crash.
- Preserve the original line breaks and indentation in EPUB preformatted text, such as shaped poems.
- Stay in the selected chapter when following EPUB Contents links, including links to positions within a chapter.
- Indent EPUB blockquotes that rely on default margins (#956).
- Keep the last readable EPUB chapter when an SD read or write interrupts full or incremental indexing.
- Fix slow EPUB indexing and page turns caused by repeated glyph scans, stylesheet checks, and small chapter-index writes.
- On X3 and X4, look up publisher styles on the SD card before retrying a chapter in Safe Mode when memory runs low.
- Keep wide EPUB tables in a grid on X3 and X4 when an SD-card font leaves less memory for indexing.
- Remove stray spaces inside EPUB words split by publisher page numbers.
- Keep the EPUB’s Time Left estimate visible while relearning after a layout change.
- Turn off the frontlight as soon as sleep starts, including while Sync on Sleep is running.
- Use font filenames to pick the correct styles when scalable SD fonts have incorrect style metadata (adapted from CrossPoint #4325).

### Removed

- Remove SD-card plugins and the Plugin Hub.

## Before the fork

InterLeaf forked from CrossInk `development` at `b49c55faf` on 2026-11-28. CrossInk's own release notes
(v2.0.0 and older) are in its repository: <https://github.com/uxjulia/CrossInk/blob/development/CHANGELOG.md>.
