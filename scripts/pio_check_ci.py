"""Run `pio check` exactly as CI does. Used by ci.yml and bin/pio-check-ci.

Run with PlatformIO's own Python. Extra arguments go to `pio check`,
for example: python scripts/pio_check_ci.py -e default
"""

import sys
from functools import cache
from pathlib import Path

from platformio.__main__ import main
from platformio.check.tools.cppcheck import CppcheckCheckTool
from platformio.package.manager.tool import ToolPackageManager


# Keep the analyzer used by the previous ESP32 platform. The new
# bundled analyzer needs libpcre3, unavailable on Ubuntu 26.04.
@cache
def cppcheck_path():
    package = ToolPackageManager().install("platformio/tool-cppcheck@~1.21100.0")
    return str(Path(package.path) / "cppcheck")


# Resolve the replacement after the platform prepares build metadata.
original = CppcheckCheckTool.configure_command


def configure_command(self, language, src_file):
    command = original(self, language, src_file)
    command[0] = cppcheck_path()
    return command


CppcheckCheckTool.configure_command = configure_command
sys.argv[1:1] = ["check", "--fail-on-defect", "low", "--fail-on-defect", "medium", "--fail-on-defect", "high"]
raise SystemExit(main())
