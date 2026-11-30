# MicroSlate v2.1 (X3 fork) — what it does today

The checklist MicroSlate v3 lite has to meet before it replaces `feat/x3-v2.1`. Taken from the code at
`901708c` (2026-11-26). Fill the last column when lite ships. If lite falls short, the fallback is to keep v2.1
and move it to ESP-IDF 5 (measure RAM first with a minimal build; v2.1 has ~35 KB free during a keyboard connect).

| Area | v2.1 today | v3 lite |
|---|---|---|
| **Notes** | Plain `.txt` files in `/notes` on the SD card; title derived from the filename | |
| | Up to 50 notes listed, newest first; 16 KB per note (larger files are refused, not truncated) | |
| | New Note → title prompt; rename (Ctrl+N in editor or file list); delete (Ctrl+D in file list) | |
| | Safe save: write `.tmp`, keep previous version as `.bak`, recover a `.tmp` after a crash | |
| | Autosave: after 10 s idle, at most every 60 s while typing, and at paragraph breaks (≥3 s apart) | |
| | Saves before sleep, short Power, the 5 s Back restart and the CrossInk switch, from any screen | |
| **Editor** | Cursor keys, Home/End, Backspace/Delete; Shift+arrows/Home/End select | |
| | Ctrl+A/C/X/V select all, copy, cut, paste | |
| | Ctrl+F find (Enter = next, Esc = close) | |
| | Ctrl+S save, Esc save and back to the file list | |
| | Writing modes: normal (scrolling), typewriter (current line centred), pagination (Ctrl+Left/Right = page); Tab cycles, Ctrl+T / Ctrl+P toggle | |
| | Ctrl+Z clean mode (no header); Ctrl+W word count on/off | |
| | Caps Lock | |
| **Keyboard layouts** | QWERTY, Russian (ЙЦУКЕН), German (QWERTZ) incl. AltGr; Ctrl+K cycles | |
| **Display** | 4 orientations; dark mode; font size small/medium/large (Noto Sans 12/14/16); battery level (X3 fuel gauge) | |
| | X3 panel: non-blocking fast refresh, panel kept powered 2 s between refreshes (menu input lag fix) | |
| **Bluetooth keyboards** | Up to 4 paired keyboards; auto-reconnect cycles through them with backoff | |
| | Scan screen (keyboards only / all devices), connect, Paired Keyboards screen with forget (Right or D, then Enter) | |
| | "Just Works" pairing with LE Secure Connections; bonds kept across sleep and app switches (NimBLE holds 4 bonds) | |
| | Keyboard released before sleep/app switch; first reconnect immediately after wake | |
| | BLE transmit power setting | |
| | Pairings backed up to `/microslate/ble_kb.json` (restored after an NVS wipe) | |
| **Wi-Fi Sync** | Up to 4 saved networks, entered on the device; auto-connect to the strongest | |
| | Password screen: Tab shows/hides the typed text | |
| | `/microslate/wifi-import.txt` (name line, password line) imported on Sync start, then deleted | |
| | Failed connect says why: wrong password?, network not found, timeout, or driver reason code | |
| | HTTP server on port 80 + mDNS `microslate.local`: `/api/files` list, `/notes/<name>` download, `/api/sync-complete` | |
| | PC side: `sync/microslate_sync.py` one-way backup (device → PC; never uploads or deletes) | |
| | Passwords stay in NVS only (no SD copy since `7b4a1d1`); re-enter after a full-flash erase | |
| **Settings** | Orientation, Dark Mode, Writing Mode, Font Size, Keyboard Layout, BLE Power, Bluetooth, Paired Keyboards | |
| | Saved in NVS, copy in `/microslate/ui_prefs.json` (restored after an NVS wipe) | |
| **Power** | Hold Power 3 s or 5 min idle → deep sleep with sleep screen; SD card power cut in sleep (X3) | |
| | Light sleep between loop passes (160 MHz max, 10 MHz min); task watchdog reboots a wedged loop after 30 s | |
| | Hold Back 5 s → restart | |
| **Physical buttons** | Navigate menus, file list, settings, Bluetooth screens without a keyboard (X3 button mapping) | |
| **Dual boot** | Main-menu "Switch to CrossInk" (`esp_ota_set_boot_partition`, since `901708c`); registers "MicroSlate" in shared NVS `ota_names` | |
| | Lives in ota_1 (0x810000, 5 MB); `pio -t upload` blocked | |
