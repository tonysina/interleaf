#!/usr/bin/env python3
"""
Generate the built-in English interface strings.

The interface is English only. Reads english.yaml and the frozen languages.json
registry (language codes and native names, used for keyboard layouts and
hyphenation pack names) and generates:
- I18nKeys.h:      Language enum, StrId enum, helpers
- I18nStrings.h:   string table declarations
- I18nStrings.cpp: English string blob, offsets, language codes and names

english.yaml holds flat entries:
  _language_name: "English"
  _language_code: "EN"
  STR_KEY: "text"

By default the script scans the src/ and lib/ trees for STR_* references and
reports keys that are never used. Pass --strip-unused to omit them from the
generated output.

Usage:
    python gen_i18n.py [translations_dir [output_dir]] [options]
"""

import hashlib
import json
import os
import re
import sys
from pathlib import Path
from typing import Dict, List, Optional, Set

BLOB_LIMIT = 0xFFFF  # Offsets are uint16_t.


# ---------------------------------------------------------------------------
# YAML file reading (simple key: "value" format, no PyYAML dependency)
# ---------------------------------------------------------------------------


def _unescape_yaml_value(raw: str, filepath: str = "", line_num: int = 0) -> str:
    """
    Process escape sequences in a YAML value string.

    Recognized escapes:  \\\\  →  \\       \\"  →  "       \\n  →  newline
    """
    result: List[str] = []
    i = 0
    while i < len(raw):
        if raw[i] == "\\" and i + 1 < len(raw):
            nxt = raw[i + 1]
            if nxt == "\\":
                result.append("\\")
            elif nxt == '"':
                result.append('"')
            elif nxt == "n":
                result.append("\n")
            else:
                raise ValueError(f"{filepath}:{line_num}: unknown escape '\\{nxt}'")
            i += 2
        else:
            result.append(raw[i])
            i += 1
    return "".join(result)


def parse_yaml_file(filepath: str) -> Dict[str, str]:
    """
    Parse a simple YAML file of the form:
        key: "value"

    Only supports flat key-value pairs with quoted string values.
    Aborts on formatting errors.
    """
    result = {}
    with open(filepath, "r", encoding="utf-8") as f:
        for line_num, raw_line in enumerate(f, start=1):
            line = raw_line.rstrip("\n\r")

            if not line.strip():
                continue

            match = re.match(r'^([A-Za-z_][A-Za-z0-9_]*)\s*:\s*"(.*)"$', line)
            if not match:
                raise ValueError(
                    f"{filepath}:{line_num}: bad format: {line!r}\n"
                    f'  Expected:  KEY: "value"'
                )

            key = match.group(1)
            raw_value = match.group(2)

            # Un-escape: process character by character to handle
            # \\, \", and \n sequences correctly
            value = _unescape_yaml_value(raw_value, filepath, line_num)

            if key in result:
                raise ValueError(f"{filepath}:{line_num}: duplicate key '{key}'")

            result[key] = value

    return result


def load_english(translations_dir: str) -> Dict[str, str]:
    english = parse_yaml_file(str(Path(translations_dir) / "english.yaml"))
    if english.get("_language_code", "").upper() != "EN":
        raise ValueError("english.yaml must declare _language_code: EN")
    return {key: value for key, value in english.items() if not key.startswith("_")}


def known_languages():
    """Frozen language identities: keyboard layouts and hyphenation pack names use them."""
    root = Path(__file__).resolve().parent.parent if "__file__" in globals() else Path.cwd()
    return json.loads((root / "lib/I18n/languages.json").read_text(encoding="utf-8"))


# ---------------------------------------------------------------------------
# Unused-string detection
# ---------------------------------------------------------------------------

_GENERATED_FILENAMES: Set[str] = {"I18nKeys.h", "I18nStrings.h", "I18nStrings.cpp"}


def find_used_string_keys(
    src_dirs: List[str],
    skip_filenames: Optional[Set[str]] = None,
) -> Set[str]:
    """
    Scan C/C++ source files under *src_dirs* for STR_* identifiers.

    Files whose basename appears in *skip_filenames* are skipped so that
    the generated I18n files don't count as "usage" of themselves.

    Returns the set of all STR_KEY names that appear at least once.
    """
    if skip_filenames is None:
        skip_filenames = _GENERATED_FILENAMES

    pattern = re.compile(r"\bSTR_[A-Za-z0-9_]+\b")
    used: Set[str] = set()

    for src_dir in src_dirs:
        p = Path(src_dir)
        if not p.is_dir():
            continue
        for f in p.rglob("*"):
            if f.suffix not in {".cpp", ".h", ".c"}:
                continue
            if f.name in skip_filenames:
                continue
            try:
                text = f.read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            for m in pattern.finditer(text):
                used.add(m.group(0))

    return used


def report_unused_keys(
    string_keys: List[str],
    used_keys: Set[str],
) -> List[str]:
    """Return a sorted list of keys from *string_keys* absent in *used_keys*."""
    return [k for k in sorted(string_keys) if k not in used_keys]


# ---------------------------------------------------------------------------
# C++ string escaping
# ---------------------------------------------------------------------------


def escape_cpp_string(s: str) -> List[str]:
    r"""
    Convert *s* into one or more C++ string literal segments.

    Non-ASCII characters are emitted as \xNN hex sequences. After each
    hex escape a new segment is started so the compiler doesn't merge
    subsequent hex digits into the escape.

    Returns a list of string segments (without quotes). For simple ASCII
    strings this is a single-element list.
    """
    if not s:
        return [""]

    s = s.replace("\n", "\\n")

    # Build a flat list of "tokens", where each token is either a regular
    # character sequence or a hex escape.  A segment break happens after
    # every hex escape.
    segments: List[str] = []
    current: List[str] = []
    i = 0

    def _flush() -> None:
        segments.append("".join(current))
        current.clear()

    while i < len(s):
        ch = s[i]

        if ch == "\\" and i + 1 < len(s):
            nxt = s[i + 1]
            if nxt in 'ntr"\\':
                current.append(ch + nxt)
                i += 2
            elif nxt == "x" and i + 3 < len(s):
                current.append(s[i : i + 4])
                _flush()  # segment break after hex
                i += 4
            else:
                current.append("\\\\")
                i += 1
        elif ch == '"':
            current.append('\\"')
            i += 1
        elif ord(ch) < 128:
            current.append(ch)
            i += 1
        else:
            for byte in ch.encode("utf-8"):
                current.append(f"\\x{byte:02X}")
                _flush()  # segment break after hex
            i += 1

    # Flush remaining content
    _flush()

    return segments


def format_cpp_string_literal(segments: List[str], indent: str = "    ") -> List[str]:
    """
    Format string segments (from escape_cpp_string) as indented C++ string
    literal lines, each wrapped in quotes.
    Also wraps long segments to respect ~120 column limit.
    """
    # Effective limit for content: 120 - 4 (indent) - 2 (quotes) - 1 (comma/safety) = 113
    # Using 113 to match clang-format exactly (120 - 4 - 2 - 1)
    MAX_CONTENT_LEN = 113

    lines: List[str] = []

    for seg in segments:
        # Short segment (e.g. hex escape or short text)
        if len(seg) <= MAX_CONTENT_LEN:
            lines.append(f'{indent}"{seg}"')
            continue

        # Long segment - wrap it
        current = seg
        while len(current) > MAX_CONTENT_LEN:
            # Find best split point
            # Scan forward to find last space <= MAX_CONTENT_LEN
            last_space = -1
            idx = 0
            while idx <= MAX_CONTENT_LEN and idx < len(current):
                if current[idx] == " ":
                    last_space = idx

                # Handle escapes to step correctly
                if current[idx] == "\\":
                    idx += 2
                else:
                    idx += 1

            # If we found a space, split after it
            if last_space != -1:
                # Include the space in the first line
                split_point = last_space + 1
                lines.append(f'{indent}"{current[:split_point]}"')
                current = current[split_point:]
            else:
                # No space, forced break at MAX_CONTENT_LEN (or slightly less)
                cut_at = MAX_CONTENT_LEN
                # Don't cut in the middle of an escape sequence
                if current[cut_at - 1] == "\\":
                    cut_at -= 1

                lines.append(f'{indent}"{current[:cut_at]}"')
                current = current[cut_at:]

        if current:
            lines.append(f'{indent}"{current}"')

    return lines


# ---------------------------------------------------------------------------
# Code generators
# ---------------------------------------------------------------------------


def generate_keys_header(string_keys: List[str], output_path: str, verbose: bool = False) -> None:
    """Generate I18nKeys.h."""
    lines: List[str] = [
        "#pragma once",
        "#include <cstdint>",
        "",
        "// THIS FILE IS AUTO-GENERATED BY gen_i18n.py. DO NOT EDIT.",
        "// clang-format off",
        "",
        "namespace i18n_strings {",
        "extern const char STRINGS_EN_DATA[];",
        "extern const uint16_t OFFSETS_EN[];",
        "}  // namespace i18n_strings",
        "",
        "// Language enum: keyboard layouts and hyphenation pack names. The interface is English only.",
        "enum class Language : uint8_t {",
    ]
    for i, (lang, _) in enumerate(known_languages()):
        lines.append(f"  {lang} = {i},")
    lines += [
        "  _COUNT",
        "};",
        "",
        "// Language codes and native names (defined in I18nStrings.cpp)",
        "extern const char* const LANGUAGE_CODES[];",
        "extern const char* const LANGUAGE_NAMES[];",
        "",
        "// String IDs",
        "enum class StrId : uint16_t {",
    ]
    lines += [f"  {key}," for key in string_keys]
    lines += [
        "  // Sentinel - must be last",
        "  _COUNT",
        "};",
        "",
        "constexpr uint8_t getLanguageCount() { return static_cast<uint8_t>(Language::_COUNT); }",
    ]
    _write_file(output_path, lines, verbose)


def generate_strings_header(output_path: str, verbose: bool = False) -> None:
    """Generate I18nStrings.h."""
    lines = [
        "#pragma once",
        '#include "I18nKeys.h"',
        "",
        "// THIS FILE IS AUTO-GENERATED BY gen_i18n.py. DO NOT EDIT.",
        "// clang-format off",
        "",
        "namespace i18n_strings {",
        "",
        "extern const char STRINGS_EN_DATA[];",
        "extern const uint16_t OFFSETS_EN[];",
        "",
        "}  // namespace i18n_strings",
    ]
    _write_file(output_path, lines, verbose)


def generate_strings_cpp(
    string_keys: List[str], english: Dict[str, str], output_path: str, verbose: bool = False
) -> int:
    """Generate I18nStrings.cpp and return the blob size in bytes."""
    offsets: List[int] = []
    size = 0
    for key in string_keys:
        offsets.append(size)
        size += len(english[key].encode("utf-8")) + 1
    if size > BLOB_LIMIT:
        raise ValueError(f"English blob size ({size} bytes) exceeds 16-bit blob limit (65535)")

    lines: List[str] = [
        "// THIS FILE IS AUTO-GENERATED BY gen_i18n.py. DO NOT EDIT.",
        "// clang-format off",
        '#include "I18nStrings.h"',
        "",
        "#include <cstddef>",
        "",
        "const char* const LANGUAGE_CODES[] = {",
    ]
    for code, _ in known_languages():
        _append_string_entry(lines, code)
    lines += ["};", "", "const char* const LANGUAGE_NAMES[] = {"]
    for _, name in known_languages():
        _append_string_entry(lines, name)
    lines += ["};", "", "namespace i18n_strings {", "", "const char STRINGS_EN_DATA[] ="]
    for key in string_keys:
        _append_string_data_entry(lines, english[key])
    if not string_keys:
        _append_string_data_entry(lines, "")
    lines += [";", "", "const uint16_t OFFSETS_EN[] = {"]
    for i in range(0, len(offsets), 12):
        lines.append("    " + ", ".join(str(o) for o in offsets[i : i + 12]) + ",")
    lines += [
        "};",
        "",
        "}  // namespace i18n_strings",
        "",
        "static_assert(sizeof(i18n_strings::OFFSETS_EN) / sizeof(i18n_strings::OFFSETS_EN[0]) ==",
        "                  static_cast<size_t>(StrId::_COUNT),",
        '              "OFFSETS_EN size mismatch");',
    ]
    _write_file(output_path, lines, verbose)
    return size


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------


def _append_string_data_entry(lines: List[str], text: str) -> None:
    """
    Escape *text*, append a \\0 null separator, and format as indented C++
    string literal lines for inclusion in a flat char data array blob.
    """
    segments = escape_cpp_string(text)
    # Append the null entry separator to the last segment
    if segments and segments[-1] != "":
        segments[-1] += "\\0"
    elif segments:
        segments[-1] = "\\0"
    else:
        segments = ["\\0"]
    lines.extend(format_cpp_string_literal(segments))


def _append_string_entry(lines: List[str], text: str, comment: str = "") -> None:
    """Escape *text*, format as indented C++ lines, append comma (and optional comment)."""
    segments = escape_cpp_string(text)
    formatted = format_cpp_string_literal(segments)
    suffix = f",  // {comment}" if comment else ","
    formatted[-1] += suffix
    lines.extend(formatted)


def _write_file(path: str, lines: List[str], verbose: bool = False) -> None:
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
        f.write("\n")
    if verbose:
        print(f"Generated: {path}")


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------


def main(
    translations_dir: Optional[str] = None,
    output_dir: Optional[str] = None,
    src_dirs: Optional[List[str]] = None,
    strip_unused: bool = False,
    verbose: bool = False,
) -> None:
    if translations_dir is None or output_dir is None:
        if len(sys.argv) == 3:
            translations_dir, output_dir = sys.argv[1], sys.argv[2]
        else:
            # Default for no arguments or other arguments (e.g. SCons)
            translations_dir, output_dir = "lib/I18n/translations", "lib/I18n/"
    if src_dirs is None:
        src_dirs = ["src", "lib"]

    for label, directory in (("Translations", translations_dir), ("Output", output_dir)):
        if not os.path.isdir(directory):
            print(f"Error: {label} directory not found: {directory}")
            sys.exit(1)

    try:
        english = load_english(translations_dir)
        string_keys = list(english)

        scan_dirs = [d for d in src_dirs if os.path.isdir(d)]
        used_keys = find_used_string_keys(scan_dirs) if scan_dirs else set(string_keys)
        unused = report_unused_keys(string_keys, used_keys) if scan_dirs else []

        missing_keys = sorted(used_keys - set(string_keys))
        if missing_keys:
            print(f"\n  CRITICAL: {len(missing_keys)} string(s) used in source but missing from english.yaml:")
            for key in missing_keys:
                print(f"    - {key}")
            print()
            sys.exit(1)

        if verbose and unused:
            print(f"  Unused keys ({len(unused)}):")
            for key in unused:
                print(f"    - {key}")
        if unused and strip_unused:
            string_keys = [k for k in string_keys if k not in set(unused)]
            print(f"  Stripping {len(unused)} unused string(s) from output.")

        out = Path(output_dir)
        generate_keys_header(string_keys, str(out / "I18nKeys.h"), verbose)
        generate_strings_header(str(out / "I18nStrings.h"), verbose)
        size = generate_strings_cpp(string_keys, english, str(out / "I18nStrings.cpp"), verbose)

        print(f"  English strings: {len(string_keys)} keys, {size:,} B + {2 * len(string_keys):,} B offsets")
        if unused and not strip_unused:
            print(f"  Unused keys: {len(unused)} (pass --strip-unused to remove them)")
    except Exception as e:
        print(f"\nError: {e}")
        sys.exit(1)


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description="Generate the built-in English interface strings.")
    parser.add_argument("translations_dir", nargs="?", default=None,
                        help="Directory holding english.yaml (default: lib/I18n/translations)")
    parser.add_argument("output_dir", nargs="?", default=None, help="Output directory (default: lib/I18n/)")
    parser.add_argument("--src-dirs", nargs="+", metavar="DIR", default=None,
                        help="Source directories to scan for STR_* usage (default: src lib)")
    parser.add_argument("--strip-unused", action="store_true", help="Remove unused STR_* keys from the output")
    parser.add_argument("--verbose", "-v", action="store_true", help="List unused keys and generated files")
    args = parser.parse_args()
    main(args.translations_dir, args.output_dir, args.src_dirs, args.strip_unused, args.verbose)
else:
    try:
        Import("env")
        main(strip_unused=True)
        keys_path = Path("lib/I18n/I18nKeys.h")
        layout_hash = hashlib.sha256(keys_path.read_bytes()).hexdigest()[:16]
        # StrId values are compiled into every tr(...) call. Include the
        # generated layout in the command signature so PlatformIO rebuilds
        # consumers when IDs move, not only the generated string table.
        env.Append(CPPDEFINES=[f"I18N_LAYOUT_{layout_hash}"])
    except NameError:
        pass
