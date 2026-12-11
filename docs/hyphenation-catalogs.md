# Hyphenation packs

Hyphenation packs help split long words at the end of a line. A book uses the
pack for its own language. English hyphenation is built in.

Packs are CPHY v1 files that you copy to the SD card and install on the reader.
Packs exist for Albanian, Belarusian, Bulgarian, Catalan, Croatian, Czech,
Danish, Dutch, Finnish, French, Galician, German, Icelandic, Italian, Kurmanji,
Latin, Lithuanian, Mongolian (Cyrillic), Norwegian, Polish, Portuguese, Russian,
Serbian (Cyrillic), Slovenian, Spanish, Swedish, Turkish, and Ukrainian.
Norwegian uses `no` (not `nb` or `nn`), and the Kurmanji pack uses `ku`.
Catalan words containing a middle dot (`l·l`) do not use pattern hyphenation.

If a book's pack is missing, InterLeaf offers once per reading session to open
**Hyphenation Packs**. You can cancel and keep reading.

## Install from SD

1. Get the `hyph-xx.cphyph` files you want. The `crossink-languages-<version>.zip`
   of a [CrossInk release](https://github.com/uxjulia/CrossInk/releases) has
   them in its `.crossink/hyphenation` folder. The
   [CrossPoint hyphenation asset archive](https://github.com/crosspoint-reader/crosspoint-assets/releases/expanded_assets/hyphenation-v1-d81cc50)
   also has compatible packs. You can also make a pack (see below).
2. Copy the files to `/.crossink/hyphenation/` on your SD card. Create the
   folder if it is missing. Show hidden files if you cannot see `.crossink`.
3. Open **Settings > Reader > Page Layout > Hyphenation Packs**.
4. Select the pack marked **Install**. The reader installs it and restarts to
   Home; reopen your book afterward.

The list shows English (**Built in**), installed packs (**Installed**) and packs
with a file on the SD card (**Install**). With no packs on the card, it shows only
English.

The filename code must match the code inside the file, as two lowercase letters.
The EPUB should use that code (for example, `da` or `da-DK`). Use a CPHY v1
pack of at most 256 KiB, with a minimum of 2 letters before and after a break.
Packs must use the Latin or Cyrillic character ranges already supported by the
reader's hyphenation engine. A pack does not add a font or support for a new
script.

Copying the file does not install it. InterLeaf checks the filename and pack
header when listing a file, then verifies the full pack before installing it.
The list shows up to 16 local-only entries and keeps installed packs visible
even if their SD files are missing. You can install up to 10 packs, depending
on their combined size.

Installed packs offer **Update** (when the SD file is present), **Delete**, and
**Cancel**. To replace an installed pack, copy the new file to the same path and
select **Update**. Deleting an installed pack also restarts the reader. Its SD
file stays available for reinstallation. Removing or replacing an SD file alone
does not change the installed pack.

If a pack installs but doesn't seem to do anything, check that the EPUB's
language matches the pack and that **Hyphenation** is enabled under **Page
Layout** or in the book's **Layout** menu.

Turn **Hyphenation** on under **Settings > Reader > Page Layout** to use automatic
hyphenation. Turning it off does not remove your packs. Hyphens already present
in a book's text still appear.

Books adjust automatically after a pack changes. You do not need to clear the
book cache, and your bookmarks and reading position are kept.

## Make a pack for another language

Start with a compiled trie from [Typst Hypher's `tries/` directory](https://github.com/typst/hypher/tree/main/tries).
The files there are Hypher tries, not installable packs. If you only have a
UTF-8 TeX pattern file, such as one from [CTAN's hyph-utf8 collection](https://ctan.org/pkg/hyph-utf8),
you need to compile it first. Do not rename a `.tex` or `.bin` file to
`.cphyph`.

To compile patterns yourself, use [Hypher's trie generator](https://github.com/typst/hypher/blob/d81cc506416bffef2a75ee2dc969d4b41bc36613/tests/generate.rs).
In a checkout of that revision, put your UTF-8 patterns under `patterns/`,
add the language and filename to the generator's `languages` array, and update
the array's length if you added an entry. Use `Latn` or `Cyrl` as appropriate
and use patterns intended for minima of 2 on both sides of a break.
With Rust installed, run these commands from the Hypher checkout:

```sh
rustc --edition 2021 --test -O tests/generate.rs -o hypher-generate
./hypher-generate --exact generate_code
```

The generator reads `\patterns{...}` blocks; it does not import separate
TeX exception lists. It writes `tries/xx.bin`, where `xx` is your language
code. Its test can report that files were outdated after rewriting them;
rerun it to check that the output is current.
Use [InterLeaf's SD pack script](../scripts/package_hyphenation_sd.py) to wrap
that trie as CPHY v1. From an InterLeaf checkout, run:

```sh
python3 scripts/package_hyphenation_sd.py xx /path/to/tries/xx.bin
```

Use the same code as the compiled trie. This command is for patterns intended
for 2/2 minima; it does not make a pack with different minima compatible.

Copy the result to the SD card and install it as described above. Try it
with an EPUB tagged for that language. If you share your pack, include
the original pattern source and any license notices required by its terms.

For the pattern sources and exact trie generation of the bundled pack sources, see
[the Dutch source notice](../assets/hyphenation-v2/README.md) and
[the supplemental source notice](../assets/hyphenation-extra/README.md).
