#!/usr/bin/env python3
"""Book state on delete and folder move, through the real simulator web server and WebDAV.

Run after: PLATFORMIO_BUILD_DIR=.pio/build-sim pio run -e simulator-X3
C3: web /delete (file and folder) and WebDAV DELETE clear the book's cache dir, bookmarks and highlights,
so a new book uploaded under the same name starts clean. C2: WebDAV MOVE refuses a folder that holds a book
(its state is keyed by path) and still moves a folder without books.
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_web_rename_state import available_port, cache_path, native_hashes, store_fixture, store_path  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
BOOKS = [("/books/Web.epub", "epub"), ("/books/Dav.xtc", "xtc"), ("/shelf/Folder.txt", "txt"),
         ("/shelf/sub/Deep.epub", "epub"), ("/moving/Kept.epub", "epub")]


def state_files(sd: Path, path: str, kind: str, hashes: dict[str, int]) -> list[Path]:
    files = [sd / cache_path(path, kind, hashes) / "progress.bin", sd / store_path(path, kind)]
    if kind == "epub":
        files.append(sd / store_path(path, kind, True))
    return files


def run(program: Path) -> None:
    with tempfile.TemporaryDirectory(prefix="crossink-web-delete-") as temporary:
        root = Path(temporary)
        sd = root / "fs_"
        sd.mkdir()
        hashes = native_hashes(root, [path for path, _ in BOOKS])
        for path, kind in BOOKS:
            book = sd / path.lstrip("/")
            book.parent.mkdir(parents=True, exist_ok=True)
            book.write_bytes(b"Book bytes\n")
            progress, bookmarks, *clippings = state_files(sd, path, kind, hashes)
            progress.parent.mkdir(parents=True, exist_ok=True)
            progress.write_bytes(b"saved position")
            bookmarks.parent.mkdir(parents=True, exist_ok=True)
            bookmarks.write_bytes(store_fixture(path))
            for clipping in clippings:
                clipping.parent.mkdir(parents=True, exist_ok=True)
                clipping.write_bytes(store_fixture(path, True))
        (sd / "pics/sub").mkdir(parents=True)
        (sd / "pics/sub/a.png").write_bytes(b"png")

        port = available_port()
        url = f"http://127.0.0.1:{port}"
        env = os.environ.copy()
        # Same File Transfer boot as test_web_rename_state.py: target 6, payload 2 (hotspot, no UI timing).
        env.update(SDL_VIDEODRIVER="dummy", CROSSPOINT_SIM_SD=str(sd), CROSSPOINT_SIM_HTTP_PORT=str(port),
                   CROSSPOINT_SIM_SILENT_REBOOT_MAGIC=str(0xC1EAB007),
                   CROSSPOINT_SIM_SILENT_REBOOT_TARGET="6", CROSSPOINT_SIM_SILENT_REBOOT_PAYLOAD="2")
        env.pop("CROSSINK_SIMULATOR_SMOKE_TEST", None)
        env.pop("CROSSPOINT_SIM_INPUT_SCRIPT", None)
        log_path = root / "simulator.log"
        with log_path.open("w") as log:
            process = subprocess.Popen([str(program)], cwd=root, env=env, stdout=log, stderr=subprocess.STDOUT)
            try:
                deadline = time.monotonic() + 45
                while True:
                    try:
                        with urllib.request.urlopen(url + "/", timeout=1) as response:
                            if response.status == 200:
                                break
                    except (OSError, urllib.error.URLError):
                        if process.poll() is not None or time.monotonic() >= deadline:
                            raise RuntimeError("Simulator web portal did not start")
                        time.sleep(0.1)

                def send(method: str, path: str, data: bytes | None = None, headers: dict | None = None):
                    request = urllib.request.Request(url + path, data=data, method=method, headers=headers or {})
                    try:
                        response = urllib.request.urlopen(request, timeout=10)
                    except urllib.error.HTTPError as error:
                        response = error
                    with response:
                        return response.code, response.read().decode()

                def cleared(path: str, kind: str) -> None:
                    left = [str(f.relative_to(sd)) for f in state_files(sd, path, kind, hashes) if f.exists()]
                    assert not left, f"{path}: state kept after delete: {left}"

                dav_path = lambda p: urllib.parse.quote(p)  # noqa: E731

                status, body = send("POST", "/delete", urllib.parse.urlencode({"path": BOOKS[0][0]}).encode())
                assert status == 200, (status, body)
                cleared(*BOOKS[0])
                print("PASS: web /delete of a file clears the book's state")

                status, body = send("DELETE", dav_path(BOOKS[1][0]))
                assert status == 204, (status, body)
                cleared(*BOOKS[1])
                print("PASS: WebDAV DELETE of a file clears the book's state")

                status, body = send("POST", "/delete", urllib.parse.urlencode({"path": "/shelf"}).encode())
                assert status == 200, (status, body)
                assert not (sd / "shelf").exists()
                cleared(*BOOKS[2])
                cleared(*BOOKS[3])
                print("PASS: web /delete of a folder clears the state of every book inside")

                move = {"Destination": url + "/moved", "Overwrite": "F"}
                status, body = send("MOVE", "/moving", headers=move)
                assert (status, body) == (400, "Only files can be moved"), (status, body)
                assert (sd / BOOKS[4][0].lstrip("/")).exists() and not (sd / "moved").exists()
                assert all(f.exists() for f in state_files(sd, *BOOKS[4], hashes))
                print("PASS: WebDAV MOVE refuses a folder that holds a book")

                status, body = send("MOVE", "/pics", headers={"Destination": url + "/pictures", "Overwrite": "F"})
                assert status == 201, (status, body)
                assert (sd / "pictures/sub/a.png").exists()
                print("PASS: WebDAV MOVE still moves a folder without books")
                print("5 delete/move state checks passed.")
            except BaseException:
                print(log_path.read_text()[-12000:])
                raise
            finally:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--program", type=Path, default=ROOT / ".pio/build-sim/simulator-X3/program")
    args = parser.parse_args()
    run(args.program.resolve())
