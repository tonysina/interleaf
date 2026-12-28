---
title: Installation
nav_order: 2
---

# Installation

## Supported Devices

- Xteink X3

## Hyphenation packs

The interface is English. You can add hyphenation packs for books in other
languages without erasing your reader. See [Hyphenation packs](./hyphenation-catalogs.md).

## Flashing InterLeaf

InterLeaf is flashed over USB with `esptool`. Do not use Inky or CrossPoint's web flasher: they are built
for CrossInk and CrossPoint firmware and partition layouts, not InterLeaf's.

1. Connect the X3 with a USB-C cable. Check the port with `ls /dev/cu.usbmodem*` (macOS) before each step.
2. Back up the full flash first:

   ```sh
   esptool --chip esp32c3 read_flash 0 0x1000000 interleaf-backup.bin
   ```

3. Download `interleaf-<version>.bin` from the [latest release](https://github.com/tonysina/interleaf/releases/latest),
   or build it with `pio run -e default`. The build writes `.pio/build/default/firmware.bin`.
4. Write it at `0x10000`:

   ```sh
   esptool --chip esp32c3 write_flash 0x10000 interleaf-<version>.bin
   ```

5. Reboot the reader and check that it starts.

First install only (the X3 does not run InterLeaf yet): before step 4, write InterLeaf's partition table and clear
`otadata`. The release has the table as `interleaf-<version>-partitions.bin`, and a build writes
`.pio/build/default/partitions.bin`:

```sh
esptool --chip esp32c3 write_flash 0x8000 interleaf-<version>-partitions.bin
esptool --chip esp32c3 erase_region 0xe000 0x2000
```

Do not use `pio run --target upload`: it also rewrites the bootloader.

To go back, write the backup with `esptool --chip esp32c3 write_flash 0 interleaf-backup.bin`.

## Updating InterLeaf

InterLeaf updates over USB only: there is no SD card or over-the-air update, and the X3 has a single app
slot. Take a full flash backup first, then flash as described above.

