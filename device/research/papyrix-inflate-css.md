# Papyrix vs InterLeaf: inflate window and CSS rule memory
## Q1 — Decompression (inflate) window
### InterLeaf
- `lib/miniz/src/InflateStream.cpp:13-16`: tinfl dictionary fixed 32768 B
  (`TINFL_LZ_DICT_SIZE`); need per stream = ~11 KB aligned tinfl state + 32 KB
  window (`requiredStorageSize`, L20-24).
- Allocation is per operation: each consumer builds a fresh stream and `init()`
  (L34-95) claims the loaned ~48 KB framebuffer block via `buildscratch::claim`
  (`lib/Memory/BuildScratch.h:11-29`, single claimant); on failure it mallocs
  the ~11 KB state and a 32 KB window from PSRAM heap (128 KB reserve),
  internal heap (16 KB reserve, `lib/MemoryBudget/PoolBudget.h:15-16`) or the
  default heap (sim). Window is transient, freed in `deinit()` (L104-112).
- Callers: chapter HTML stream `lib/Epub/Epub/Section.cpp:130-147` (releases SD
  font bitmaps first if heap is short); per-ZIP-entry streaming
  `lib/ZipFile/ZipFile.cpp:341` and `1050-1125`; one-shot extraction uses no
  window (L880-930); PNG decode streams straight from SD: 2 KB read buffer +
  32 KB window per image (`lib/PngToBmpConverter/PngToBmpConverter.cpp:270-290`);
  tiny cached-image blocks use uzlib's ~1 KB `InflateReader`
  (`lib/InflateReader/InflateReader.h:8-12`, `lib/Epub/Epub/image/PxcV2.h:6-13`).
- Failure: scratch already claimed + no 32768-B contiguous heap block → `No admitted storage for inflate window` (InflateStream.cpp:82-86); the observed OOM (largest=26612).
### Papyrix
- One 32 KB inflate dictionary per chapter build, carved out of the chapter
  scratch and shared by everything: `lib/PageCache/src/EpubChapterParser.cpp:88-91`
  — `ParserScratch scratchBuffer(renderer_.getFrameBuffer(),
  renderer_.getBufferSize())`, `BuildArena scratch(...)`,
  `activeDict_ = scratchBuffer.data()`. The scratch is the renderer's
  framebuffer, or a 64 KiB PSRAM block on S3 boards when the largest free
  block ≥ 80 % of the request (`lib/Memory/src/ParserScratch.h:9-22`;
  `docs/rendering-pipeline.md:53`).
- `activeDict_` is passed as the ZIP dictionary for CSS preparation
  (EpubChapterParser.cpp:104), chapter HTML (L112-114), XML extraction
  (L119-141, 3 retries) and the parser's `readItemFn` (L150-152), which also
  extracts images to temp SD files
  (`lib/Epub/src/Epub/parsers/ChapterHtmlSlimParser.cpp:1405-1433`).
  `readItemContentsToStream` forwards it to `ZipFile::readFileToStream`
  (`lib/Epub/src/Epub.cpp:971-979`).
- Per entry, `lib/ZipFile/src/ZipFile.cpp:622-671`: try 2×chunkSize + 32 KB
  from the `BuildArena` (bump allocator with scopes over the same buffer,
  `lib/Memory/src/BuildArena.h:53-140`); on arena shortfall fall back to heap
  mallocs and the fixed 32 KB slice
  (`ctx.reader.init(true, arenaBacked ? arenaDictionary : dictBuffer)`, L666).
  `InflateReader::init(streaming, externalBuffer)` uses the caller buffer, no
  malloc (`lib/InflateReader/src/InflateReader.h:44-52`, `.cpp:12-32`); uzlib
  state is ~1 KB vs tinfl's ~11 KB.
- Memory short: arena fallbacks counted and reported (ZipFile.cpp:636-655,
  ScratchReporter EpubChapterParser.cpp:22-40); extraction retried 3×; a
  still-failing chapter stays incomplete and a restart replays only uncached
  pages (`docs/rendering-pipeline.md:100`). The 32 KB window itself can never
  OOM: it is the frame buffer (or PSRAM) slice, alive for the whole build.
### Difference
Ours: up to 43 KB (11 KB state + 32 KB window) of fresh heap per ZIP entry /
image / section stream, lifetime one operation, pool = loaned frame buffer →
PSRAM → internal → default heap. Papyrix: one 32 KB window + ~1 KB state,
lifetime the whole chapter build, pool frame buffer or PSRAM, zero heap in the
common path; ours costs 43 KB per operation and can fail, Papyrix ~33 KB total and cannot.

## Q2 — CSS rules in memory
### InterLeaf
- `CssParser::loadFromCache()` (`lib/Epub/Epub/css/CssParser.cpp:2150-2400`)
  hydrates an arena of `CachedRule` = 2×u32 hash + u16 selectorLen +
  `CssStyle` (`lib/Epub/Epub/css/CssParser.h:282-287`). `CssStyle` is 100 B
  (`lib/Epub/Epub/css/CssStyle.h:196-247`, 12× 5-B `CssLength`, 4-B property
  flags) → `CachedRule` = 112 B; arena = ruleCount×112 + 1 KiB
  (CssParser.cpp:2228-2250). 201 rules ≈ 23.5 KB arena; the observed
  `delta=-29792` is the free-heap span over the whole `loadFromCache`
  (`lib/Epub/Epub/Section.cpp:938-949`), arena + allocator overhead.
- Selector *text* is not stored in RAM (hashes only; text re-read from the SD
  cache via an 8-B-per-rule offset index, CssParser.cpp:2263-2280, or a 4×1 KiB
  `DiskRuleMemo`, CssParser.h:303-313).
- Lifetime: the `CssParser` is owned by `Epub` (`lib/Epub/Epub.h:53`); the
  arena is re-cleared and re-hydrated at every section build
  (Section.cpp:938, 1441 → `loadFromCache` starts with `clear()`), stays
  resident between builds for the life of the book (released only by
  `clear()`, `lib/Epub/Epub/Epub.cpp:924,964`): ~23.5 KB resident for the whole book, reallocated while a 32 KB inflate window is also needed in background builds.
### Papyrix
- In RAM: `std::map<std::string, CssStyle> styleMap_`
  (`lib/Epub/src/Epub/css/CssParser.h:85`) — full selector string kept, unlike
  ours. `CssStyle` ≈ 72 B (CssStyle.h:88-105; `CssLength` = float+unit = 8 B)
  + 16 B SSO string + ~28 B map node ≈ 116-130 B/rule.
- Limits: 512 rules, 256 B/selector, 64 KiB per source stylesheet
  (CssParser.h:76-78; enforced `lib/Epub/src/Epub.cpp:484`). Worst case
  ≈ 60 KB for 512 rules.
- Disk cache `styles.bin` (Epub.cpp:472): per rule u32 selectorLen + selector +
  47 B style payload (`CssParser.cpp:19,333-400`); keeps "property flags,
  precedence, and relative units" (`docs/rendering-pipeline.md:70`).
- Lifetime: loaded once per book, keyed by source fingerprint
  (Epub.cpp:456-473), held by `Epub` for the session (Epub.h:30); complete
  page-cache reads never touch CSS (docs:70). A per-rule `hasHeap` check
  (CssParser.cpp:26-31) aborts the load instead of fragmenting when short.
### Difference
Bytes per rule are comparable (ours 112 B vs ~120-130 B) and both keep rules
resident while reading. Differences: (a) Papyrix caps at 512 rules (~60 KB
worst case) vs our 1500 (`CssParser.cpp:48`, up to ~168 KB); (b) Papyrix loads
once per book vs our clear+re-hydrate on every section build; (c) ours stores
only selector hashes in RAM, Papyrix stores full selectors; (d) Papyrix
budget-checks each rule, ours one arena up front (disk-index fallback if not
admitted, CssParser.cpp:2233-2250).

## Changes InterLeaf could make (ranked)
1. **Per-build shared inflate window (port Papyrix's `activeDict_`).** Add
   `InflateStream::init(streaming, uint8_t* externalWindow)` (model: papyrix
   `lib/InflateReader/src/InflateReader.cpp:12-32`) and take one 32 KB slice
   from the existing buildscratch loan at build start (`Section.cpp:130`), passed through the ZipFile streaming paths (`ZipFile.cpp:341,1068`). Kills the observed OOM (window no longer heap-dependent) and cuts per-entry 43 KB churn to ~11 KB. Risk: the buildscratch claim must outlive all builds using it (single claimant today); sharing is safe because builds are single-threaded.
2. **Load the CSS arena once per book, not per section build.** Adopt
   Papyrix's fingerprint guard (`papyrix lib/Epub/src/Epub.cpp:456`): skip
   `clear()`+hydrate in `loadFromCache` when cache path/fingerprint is
   unchanged. Saves the ~23.5 KB free/alloc churn (and the fragmentation that
   shrinks `largest` to 26612) on every build after the first. Risk: cache
   invalidation must track book changes as `hasCache()` does today.
3. **Lower the resident-rule ceiling from 1500 toward Papyrix's 512**
   (`CssParser.cpp:48`), or hydrate only a 512-rule subset and serve the rest
   from the existing disk index. Bounds worst-case CSS RAM (~60 KB vs ~168 KB).
   Risk: books with >512 simple rules degrade to per-lookup SD seeks (the
   fallback path already exists and is correct).
4. **Port Papyrix's retry/reporting on extraction failure**
   (`EpubChapterParser.cpp:119-141`): 3 attempts + scratch high-water/fallback
   counters (ScratchReporter, L22-40). No memory saving; makes the OOM self-healing. Risk: negligible (3× SD read on failure).
