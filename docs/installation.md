---
title: Installation
nav_order: 2
---

# Installation

## Supported Devices

- Xteink X3

## Languages and hyphenation

You can add menu languages and hyphenation packs without erasing your reader.
Some devices keep installed packs on the SD card, so keep that card in the
reader. See [Languages](./languages.md) for setup and recovery.

## Web Installation via USB

#### For new installs and updates.

Flashing means writing the CrossInk firmware (the reader's software) onto the device. Inky does this from your browser over a USB cable. Use a browser that supports it, such as Chrome or Edge.

1. Connect your reader to your computer with a USB-C cable.
2. Open [https://inky.crossink.dev/#flash-tools](https://inky.crossink.dev/#flash-tools) and select your device model.
3. The latest version is selected for you. To go back to an earlier build, pick it from the dropdown.
4. Choose the firmware option you want to install.
5. Click **Flash Firmware** and follow the prompts.

Keep the reader connected until Inky says it is finished. Some devices need to be put into download mode first. If Inky asks, follow the steps it shows. Always select your exact device model.

## Updating InterLeaf

InterLeaf updates over USB only: there is no SD card or over-the-air update, and the X3 has a single app
slot. Take a full flash backup first, then flash as described above (see `PLAN.md`, phase 6).

## USB Locked Devices

Some devices ship with USB data transfer turned off, so a computer cannot flash them. If that is yours:

1. Open [https://inky.crossink.dev/#flash-tools](https://inky.crossink.dev/#flash-tools) and tick **I have a locked device** at the top.
2. The latest version is selected for you. To go back to an earlier build, pick it from the dropdown.
3. Choose the firmware option you want to download.
4. Click **Download update.bin** and follow the instructions on the page.
