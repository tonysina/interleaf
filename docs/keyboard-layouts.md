# Keyboard layouts for Notes

The Notes editor types US QWERTY by default. Other layouts are small text files on the SD card in
`/notes/layouts/`, one file per layout, for example `/notes/layouts/de.txt`. Two examples are in
`docs/keyboard-layouts/` (`uk.txt`, `de.txt`).

## Switching

- **Ctrl+K** in the editor, or **Menu > Keyboard Layout**, steps US -> each file in name order -> US.
- The choice is kept in the settings (`noteKeyboardLayout`, the file name).
- While a layout other than US is active, its short tag (for example `DE`) is shown at the bottom right of the
  editor, next to the keyboard state.
- Only the active layout is in memory (about 1.1 KB while the editor is open).
- Shortcuts (Ctrl+S, Ctrl+K and the others) always use the US key positions.
- The Rename text field types US.

## File format

Plain UTF-8 text, one line per setting or key. Lines that start with `#` and empty lines are ignored.
The format is a subset of MicroSlate's layout files, so most of its files work unchanged (see the limits below).

```
name = Deutsch (QWERTZ)
short = DE
base = us

Y = z Z
Q = q Q @
SEMICOLON = ö Ö
ISO_BACKSLASH = < > |
```

Settings (before the keys):

| Line | Meaning |
|---|---|
| `name = ...` | Full name (up to 31 bytes). |
| `short = DE` | Tag shown in the editor (up to 7 bytes). Without it, the file name in capitals is used. |
| `base = us` | Start from US; list only the keys that differ (the default). |
| `base = none` | Start empty: keys that are not listed type nothing. Must come before the first key line. |

Key lines: `KEY = normal shift altgr shift+altgr`. Give 1 to 4 values; columns you leave out keep the base
value (US for normal and Shift, nothing for AltGr). AltGr is the right Alt key; a key without an AltGr value
types its normal character with AltGr.

- `KEY` is the key's place on a US keyboard: a letter `A`..`Z`, a digit `0`..`9`, or `GRAVE MINUS EQUAL LBRACKET
  RBRACKET BACKSLASH HASH SEMICOLON APOSTROPHE COMMA DOT SLASH ISO_BACKSLASH`, or a HID usage such as `0x2D`.
  `HASH` is the extra key left of Enter and `ISO_BACKSLASH` the extra key right of the left Shift on European
  keyboards.
- A value is what the key types: one character (up to 4 bytes of UTF-8), or `none`.
- Escapes: `\s` space, `\\` backslash, `é` a character by its code (four hex digits), `\u{1F600}` any code.
- `+caps` / `-caps` at the end of a line are accepted and ignored.

A line with a mistake (unknown key, more than 4 values, a value longer than 4 bytes, an unknown escape, `base`
after a key line) is skipped; the rest of the file still applies. The editor shows "DE: 2 bad lines skipped"
and the log names the first bad line number.

## Limits (compared with MicroSlate)

- Accent keys: `dead:´` types the accent itself; it does not combine with the next letter (no `é` from `´ e`).
  `compose` lines are ignored.
- `altgr = any-alt` and `latin = ...` are ignored (AltGr is the right Alt key only).
- Caps Lock acts as Shift on the letters A-Z only: on German, Caps Lock with `;` types `ö`, not `Ö`.
- Keypad keys and `INTL1`/`INTL3` are not supported.
- In the simulator the host keyboard sends text, not key positions: the `HASH` and `ISO_BACKSLASH` keys cannot be
  tested there.
