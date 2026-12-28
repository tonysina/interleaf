# InterLeaf

InterLeaf is reading firmware for one device, the Xteink X3 pocket e-reader. Each button does the same job on every screen, favorite books stay pinned to the top of the Library, and your place syncs through a KOReader server when the X3 sleeps and wakes. Pair a Bluetooth keyboard and you can also write notes, saved as plain text or Markdown on the SD card.

## What changed from CrossInk

I started with [CrossInk](https://github.com/uxjulia/CrossInk), a fork of [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader). I kept its EPUB, TXT and XTC reader and its KOReader sync, and removed support for other devices, the plugin system, over-the-air updates and extra themes. I added Notes, one button rule for every screen, pinned books, a page count for the whole book, and sync on wake. The FreeInk SDK supplies the keyboard driver.

The ESP32-C3 has no external RAM. A single 792 × 528 monochrome frame takes 52,272 bytes, so the size of the largest free block matters when opening a book or starting Wi-Fi. The [memory budget](docs/development/memory-budget.md) records both total free heap and the largest available block for each operation.

[Architecture](docs/development/architecture.md) · [Desktop simulator](docs/simulator.md) · [Sync behavior](docs/reading-stats-sync.md) · [Upstream credits](#credits)

## Features

**Reading**

- EPUB, TXT and XTC books, with a Library that searches, sorts and shows covers. Pin to Top keeps chosen books first
  in the Library and on Home.
- Built-in reader fonts (Lexend Deca and Bitter, 10 to 20 pt), and SD-card fonts for more families and sizes ([guide](docs/sd-card-fonts.md)).
- Text Darkness (Normal, Dark, Darker), orphan and widow line control, and hyphenation packs.
- Book Page Count on the status bar, showing your page in the whole book.
- Dictionary lookups ([guide](docs/dictionary.md)), clippings and bookmarks (Bookmarks & Clippings sits at the top of the Library).
- A button-driven reader menu, and custom button actions ([controls](docs/controls.md)).

**Notes and keyboard**

- Notes: a Bluetooth-keyboard notes mode. Notes are `.md` or `.txt` files in `/notes` on the SD card.
- The editor has writing modes (Normal, Typewriter, Pagination), Focus mode, Find and undo.
- Pair a Bluetooth keyboard under System settings.

**Buttons**

- One button rule on every screen: the side buttons move, button 1 is Back, button 2 opens or does the row's main action. On a setting, buttons 3 and 4 change its value.

**Stats and sync**

- Reading stats: books read, reading time, sessions and pages turned.
- Sync to a KOReader sync server ([guide](docs/reading-stats-sync.md)).
- Auto Sync: pushes the open book's position when the device sleeps, and pulls it when the device wakes.
- Sync Now on the reader menu syncs the open book.

**Transfer**

- Web portal and WebDAV for moving files to and from the card ([web server](docs/webserver.md)), Calibre wireless
  transfers, and OPDS catalogs ([user guide](docs/user-guide.md)).
- Nearby File Transfer and Nearby Position Sync between two InterLeaf readers, with no Wi-Fi network
  ([transfer](docs/nearby-file-transfer.md), [position](docs/nearby-position-sync.md)).

**Look**

- Two Home screens (Carousel and Minimal) in one RoundedRaff style, and UI Scale (12, 14 and 16 pt, default 14).
- UI Text Darkness thickens menu and Home text, separately from the book's Text Darkness.
- English-only menus. Books in any language read as before; hyphenation packs for other languages install from the SD card.
- Sleep screens: cover, custom images, and reading stats.

Full details: [User Guide](docs/user-guide.md) and [Reader Features](docs/reader-features.md).

## Version

Versions are calendar versions, `YEAR.MONTH.N`. `N` counts releases in that month, starting at 0 (the first is
`2026.12.0`). Development builds add the git hash, for example `2026.12.0+c3729c5`.

## Install

InterLeaf updates over USB only. There is no over-the-air update and no SD-card updater.

> **Do not use CrossPoint's or CrossInk's web flasher (Inky) for InterLeaf.** It is built for their firmware and
> partition layouts, not InterLeaf's.

1. Back up the full flash first, so you can go back to the old state:

   ```sh
   esptool --chip esp32c3 read_flash 0 0x1000000 interleaf-backup.bin
   ```

2. Build the firmware (see Build below). The app image is `.pio/build/default/firmware.bin`.
3. Write it at `0x10000`:

   ```sh
   esptool --chip esp32c3 write_flash 0x10000 .pio/build/default/firmware.bin
   ```

The first install on an X3 that does not run InterLeaf yet also needs InterLeaf's partition table
(`partitions.csv`: one 8 MB app slot at `0x10000`, fonts at `0x810000`): write
`.pio/build/default/partitions.bin` at `0x8000` and erase `otadata` (`erase_region 0xe000 0x2000`) before step 3.
Do not use `pio run --target upload`: it also rewrites the bootloader.

See [Installation](docs/installation.md) for details, including recovery from the backup.

## Build

InterLeaf uses PlatformIO. Initialize the submodules (including `freeink-sdk`) first:

```sh
git submodule update --init --recursive
```

| Environment | Use |
|---|---|
| `default` | X3 firmware |
| `debug` | X3 firmware with serial debug features |
| `simulator-X3` | Desktop simulator (no device needed) |

```sh
pio run -e default                                  # firmware
PLATFORMIO_BUILD_DIR=.pio/build-sim pio run -e simulator-X3   # simulator
```

If PlatformIO reports that `freeink-sdk/libs/hardware/BatteryMonitor` is not a directory, the submodule is not
initialized. Run the submodule command above and retry.

Simulator details: [Simulator](docs/simulator.md). Testing, serial logs and static analysis:
[Testing and Debugging](docs/development/testing-debugging.md). Environment setup:
[Getting Started](docs/development/getting-started.md). Architecture: [Architecture](docs/development/architecture.md).

Nix/NixOS users can use `nix develop -f nix` or `nix-shell nix`.

## Docs

- [User Guide](docs/user-guide.md): day-to-day use.
- [Controls](docs/controls.md): button actions and defaults.
- [SD Card Fonts](docs/sd-card-fonts.md): adding font families.
- [Dictionary](docs/dictionary.md).
- [Reading Stats and Sync](docs/reading-stats-sync.md).
- [Troubleshooting](docs/troubleshooting.md).
- [Installation](docs/installation.md) and [Hyphenation packs](docs/hyphenation-catalogs.md).

## Credits

- [CrossInk](https://github.com/uxjulia/CrossInk), the firmware InterLeaf forks.
- [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader), the upstream that CrossInk
  is based on. The CrossPoint Reader Calibre plugin and CrossPoint Sync are its names.
- Lector ([diogo7dias/lector](https://github.com/diogo7dias/lector), MIT): paragraph-line rules and Paperback Look.
- FreeInk SDK: the hardware and Bluetooth keyboard drivers.
- Fonts: [Lexend Deca](https://fonts.google.com/specimen/Lexend+Deca), [Bitter](https://fonts.google.com/specimen/Bitter), [Inter](https://fonts.google.com/specimen/Inter).

Upstream credits for individual ports are in [`CHANGELOG.md`](CHANGELOG.md).

## Licence

MIT. See [`LICENSE`](LICENSE). InterLeaf's changes are Copyright (c) 2026 Tony Sina. InterLeaf builds on code that is
Copyright (c) 2025 Dave Allie and Copyright (c) 2025 CrossPoint Reader organization; the MIT licence requires those
notices to stay in every copy. Licences of borrowed code and fonts are in [`licenses/`](licenses/).
