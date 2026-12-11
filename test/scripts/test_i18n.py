#!/usr/bin/env python3
"""Check the English string generator and the firmware lookup, including blobs past 15-bit offsets."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import gen_i18n


class I18nTest(unittest.TestCase):
    def check_runtime(self, keys, english):
        with tempfile.TemporaryDirectory(prefix="crossink-i18n-") as tmp:
            output = Path(tmp)
            gen_i18n.generate_keys_header(keys, str(output / "I18nKeys.h"))
            gen_i18n.generate_strings_header(str(output / "I18nStrings.h"))
            gen_i18n.generate_strings_cpp(keys, english, str(output / "I18nStrings.cpp"))
            (output / "check.cpp").write_text(
                '#include "I18n.h"\n#include <cstdio>\n#include <cstring>\n'
                "int main() {\n"
                "  for (unsigned id = 0; id < static_cast<unsigned>(StrId::_COUNT); ++id) {\n"
                "    const char* value = I18N.get(static_cast<StrId>(id));\n"
                "    std::fwrite(value, 1, std::strlen(value) + 1, stdout);\n"
                "  }\n"
                '  return std::strcmp(I18N.get(StrId::_COUNT), "???") != 0;\n'
                "}\n"
            )
            executable = output / "check"
            subprocess.run(
                ["c++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I" + str(output), "-I" + str(ROOT / "lib/I18n"),
                 str(output / "check.cpp"), str(output / "I18nStrings.cpp"), str(ROOT / "lib/I18n/I18n.cpp"),
                 "-o", str(executable)],
                check=True,
            )
            result = subprocess.run([str(executable)], capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr.decode())
            self.assertEqual(result.stdout.split(b"\0")[:-1], [english[key].encode("utf-8") for key in keys])

    def test_all_firmware_strings(self):
        english = gen_i18n.load_english(str(ROOT / "lib/I18n/translations"))
        self.check_runtime(list(english), english)

    def test_large_blob(self):
        english = {"STR_PADDING": "a" * 33000, "STR_LOCAL": "English", "STR_FINAL": "Ende ü"}
        self.check_runtime(list(english), english)

    def test_blob_size_boundary(self):
        with tempfile.TemporaryDirectory(prefix="crossink-i18n-limit-") as tmp:
            output = str(Path(tmp) / "I18nStrings.cpp")
            gen_i18n.generate_strings_cpp(["STR_LIMIT"], {"STR_LIMIT": "x" * 65534}, output)
            with self.assertRaisesRegex(ValueError, "16-bit blob limit"):
                gen_i18n.generate_strings_cpp(["STR_LIMIT"], {"STR_LIMIT": "x" * 65535}, output)


if __name__ == "__main__":
    unittest.main()
