#!/usr/bin/env python3
"""Open every EPUB in a folder in the X3 simulator at its hardest point and report how it fared.

  sim_library_check.py BOOKS_DIR [--wait-ms 25000] [--only SUBSTRING] [--self-test]

For each book: find the largest spine item (by uncompressed size), then boot the simulator on a fresh
clone of the device card (fs_device_20261128/) with full-section indexing and a jump to 95 % of that
item. That forces the whole chapter to be laid out at once, the case that runs out of heap first.
Prints one TSV row per book; exit 1 when any book aborted, restarted, ran out of memory or fell back
from the default render mode.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from urllib.parse import unquote
from pathlib import Path
from xml.etree import ElementTree

ROOT = Path(__file__).resolve().parents[2]
CARD = ROOT / "fs_device_20261128"


def largest_spine_item(epub):
    """(spine index, href, uncompressed bytes) of the biggest spine document."""
    with zipfile.ZipFile(epub) as archive:
        container = ElementTree.fromstring(archive.read("META-INF/container.xml"))
        opf_path = next(e.get("full-path") for e in container.iter() if e.tag.endswith("rootfile"))
        opf = ElementTree.fromstring(archive.read(opf_path))
        base = os.path.dirname(opf_path)
        manifest = {e.get("id"): e.get("href") for e in opf.iter() if e.tag.endswith("}item")}
        sizes = {i.filename: i.file_size for i in archive.infolist()}
        best = (0, "", -1)
        spine = [e.get("idref") for e in opf.iter() if e.tag.endswith("}itemref")]
        for index, idref in enumerate(spine):
            href = manifest.get(idref, "")
            path = os.path.normpath(os.path.join(base, href.split("#")[0])).replace("\\", "/")
            size = sizes.get(path, sizes.get(unquote(path), 0))
            if size > best[2]:
                best = (index, href, size)
        return best


def summarize(log, spine):
    """Counts and the final render mode for the forced chapter, from a simulator log."""
    modes = re.findall(rf"(?:Silent indexing complete: chapter={spine} pages=(\d+) mode=(\d)|"
                       rf"primary section cache built: spine={spine} \S+ mode=(\d)[^\n]*? pages=(\d+))", log)
    mode, pages = "-", "-"
    if modes:
        last = modes[-1]
        mode = last[1] or last[2]
        pages = last[0] or last[3]
    mins = [int(m) for m in re.findall(r"\[MEM\] Periodic: heap free=\d+ total=\d+ min=(\d+)", log)]
    return {
        "lowheap": len(re.findall(r"Low heap during", log)),
        "restarts": len(re.findall(r"Silent restart", log)),
        "oom": len(re.findall(r"SIMRESOURCE oom", log)),
        "mode": mode,
        "pages": pages,
        "min_free": min(mins) if mins else "-",
    }


def run_book(epub, wait_ms):
    index, href, size = largest_spine_item(epub)
    with tempfile.TemporaryDirectory() as scratch:
        card = Path(scratch) / "card"
        subprocess.run(["cp", "-Rc", str(CARD), str(card)], check=True)
        shutil.copy(epub, card / "books" / epub.name)
        state_path = card / ".crosspoint" / "state.json"
        state = json.loads(state_path.read_text())
        state.update(openEpubPath=f"/books/{epub.name}", pendingBookmarkSpine=index, pendingBookmarkProgress=0.95)
        state_path.write_text(json.dumps(state))
        settings_path = card / ".crosspoint" / "crossink-settings.json"
        settings = json.loads(settings_path.read_text())
        settings["indexingMethod"] = 1  # full section: the whole chapter is laid out at once
        settings_path.write_text(json.dumps(settings))
        env = dict(os.environ, CROSSPOINT_SIM_SD=str(card), CROSSPOINT_SIM_INPUT_SCRIPT=f"{wait_ms}:QUIT",
                   CROSSPOINT_SIM_INPUT_SCRIPT_AFTER_REBOOT=f"{wait_ms}:QUIT")
        try:
            done = subprocess.run([str(ROOT / "device/tools/sim_x3.sh")], env=env, capture_output=True,
                                  text=True, errors="replace", timeout=wait_ms / 1000 * 3 + 60)
            log, code = done.stdout + done.stderr, done.returncode
        except subprocess.TimeoutExpired as expired:
            log, code = (expired.stdout or b"").decode(errors="replace"), "timeout"
    result = summarize(log, index)
    result.update(book=epub.name, spine=index, chapter_kb=size // 1024, exit=code)
    return result, log


def self_test():
    log = ("[1] [ERR] [EHP] Low heap during page layout (1 free, 1 max alloc); aborting section build\n"
           "[2] [DBG] [MAIN] Silent restart (target=reader cleanImageBase=0)\n"
           "[3] [DBG] [ERS] Silent indexing complete: chapter=5 pages=972 mode=2 free=1 maxAlloc=1\n"
           "[4] [INF] [MEM] Periodic: heap free=9 total=249088 min=3000 maxAlloc=1\n"
           "[5] [INF] [MEM] Periodic: heap free=9 total=249088 min=2500 maxAlloc=1\n")
    got = summarize(log, 5)
    assert got == {"lowheap": 1, "restarts": 1, "oom": 0, "mode": "2", "pages": "972", "min_free": 2500}, got
    got = summarize("[1] [DBG] [ERS] primary section cache built: spine=3 font=-1 mode=0 embedded=1 focus=0 "
                    "guide=0 pages=41 free=1 maxAlloc=1 building=0\n", 3)
    assert got["mode"] == "0" and got["pages"] == "41", got
    print("sim_library_check self-test: ok")


def main(argv):
    if "--self-test" in argv:
        self_test()
        return 0
    if len(argv) < 2:
        print(__doc__.strip().splitlines()[2], file=sys.stderr)
        return 2
    folder = Path(argv[1])
    wait_ms = int(argv[argv.index("--wait-ms") + 1]) if "--wait-ms" in argv else 25000
    only = argv[argv.index("--only") + 1] if "--only" in argv else ""
    logs = ROOT / ".pio" / "library-check"
    logs.mkdir(parents=True, exist_ok=True)
    columns = ["book", "spine", "chapter_kb", "pages", "mode", "lowheap", "restarts", "oom", "min_free", "exit"]
    print("\t".join(columns), flush=True)
    bad = 0
    for epub in sorted(folder.glob("*.epub")):
        if only and only not in epub.name:
            continue
        try:
            result, log = run_book(epub, wait_ms)
        except Exception as error:  # a broken EPUB is a finding, not a reason to stop the batch
            print(f"{epub.name}\terror: {error}", flush=True)
            bad += 1
            continue
        (logs / f"{epub.stem}.log").write_text(log)
        print("\t".join(str(result[c]) for c in columns), flush=True)
        bad += bool(result["lowheap"] or result["restarts"] or result["oom"] or result["mode"] not in ("0",)
                    or result["exit"] not in (0,))
    print(f"# {bad} book(s) with a problem; logs in {logs}", file=sys.stderr)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
