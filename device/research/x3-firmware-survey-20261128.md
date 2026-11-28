# Other X3/X4 firmwares: what InterLeaf can use (2026-11-28)

Read from each project's README and docs, not its code. Memory claims are the projects' own, not measured
here. Licence decides whether code can be ported (MIT) or only ideas.

## Worth taking

| Idea | From | Licence | Where it helps |
|---|---|---|---|
| Stream each chapter as XML in 4 KiB input blocks; parser keeps paragraph/page state across blocks; bounded text-layout window; page cache written in 5-page chunks; large chapters kept as normalized XHTML on the SD card | Papyrix (`bigbag/papyrix-reader`, 521 stars, active), `docs/rendering-pipeline.md` "Page Cache", "Cache Scheduling" | MIT | Phase 3 (chapter size): memory stops growing with chapter length. Compare with CrossInk's incremental section build before porting. |
| Separate reader boot mode: the device restarts between UI mode and reader mode; reader state is allocated only after a largest-free-block check, and on failure it boots UI mode with an out-of-memory message | Papyrix, `docs/architecture.md` | MIT | Phase 3 and later annotations: reading starts from a near-boot heap (device: boot 202,840 B free vs Home 105,296 B). Same pattern as our planned Notes mode and CrossInk's `silentReboot`. |
| Restart after an encrypted sync, because one TLS connection leaves the heap too fragmented to open a book | Encre (`Rukkaitto/encre`, from scratch, developed on an X3) | MIT | KOReader sync now: our walk log shows the largest block falls from 94,196 to 57,332 B after sync. Cheap to add. |
| Desktop parser tool (`make reader-test FILE=book.epub`) for text dumps, batch parsing and cache comparison | Papyrix | MIT | Phase 1/3: host checks of the parser on the whole library, faster than the simulator. |
| EPUB optimizer that prepares books for the X4's display and memory limits | `bigbag/xteink-epub-optimizer` | check | Compare with `device/tools/split_epub.py` (our fallback) |
| Bluetooth-keyboard text editor under `/notes` with pairing, document switching, autosave | CrossPointXT (already in PLAN as wiring reference) | MIT | Phases 4-5 |

## Worth measuring later

- **Native ESP-IDF instead of Arduino** (LightPoint, `znelson/lightpoint`, a CrossPoint fork; also ESP-IDF 6.0.1).
  May free RAM that the Arduino layer holds (loop task, HAL). LightPoint publishes no numbers. A large
  change: candidate for the 5a audit, not before.

## Not useful for InterLeaf

- Biscuit (games, wireless tools), CrossPet (virtual pet), ECHO (calendar, WebDAV), SUMI (X4-first,
  last push 2026-05), CrossSmudge and InkPointX (personal CrossInk forks; nothing memory-related in
  their READMEs), BookFusion Ink (account-based, closed model).
- Rustmix (Rust, X4): shows a Rust reader runs on the C3, but it relies on host-prepared EPUB caches
  and has no licence, so no code can be taken. It does not change the "no rewrite" conclusion.
- Crossing (CrossPoint alternative, "better sync for large books"): repository not found; not checked.

## Sources

- Firmware directory: https://pocketink.io/firmware/
- https://github.com/bigbag/papyrix-reader (`docs/architecture.md`, `docs/rendering-pipeline.md`)
- https://github.com/Rukkaitto/encre
- https://github.com/znelson/lightpoint
- https://github.com/lukecarbis/CrossPointXT
- https://github.com/aimindseye/rustmix-x4-firmware
- https://github.com/yokki-vans/InkPointX, https://github.com/Mumfee/CrossSmudge,
  https://github.com/yattsu/biscuit, https://github.com/filippocobelli/echo, https://github.com/psychoplath9450/SUMI
- Crossing: https://www.ereadersforum.com/threads/crossing-firmware-v1-2-10-for-xteink-x3-x4-cover-grid-in-app-fonts-and-better-sync-for-large-books.13366/
