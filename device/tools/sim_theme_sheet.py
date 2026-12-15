#!/usr/bin/env -S uv run --script
# /// script
# dependencies = ["pillow"]
# ///
"""Home screen contact sheet: runs the X3 simulator once per (Home screen, screen) and puts the two side by side.

Usage (build first: PLATFORMIO_BUILD_DIR=.pio/build-sim pio run -e simulator-X3):
  uv run device/tools/sim_theme_sheet.py <out-dir>
Writes <out-dir>/<screen>.png and the raw BMPs in <out-dir>/raw/. The theme is set by writing uiTheme into the
cloned card's /.crosspoint/crossink-settings.json; the card is a fresh clone of fs_/ per run (fs_/ is not changed).
"""
import json, os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

REPO = Path(__file__).resolve().parents[2]
THEMES = {4: "Carousel", 5: "Minimal"}  # stored uiTheme values
# Settings > Display (first category), Home Screen row selected (sixth row).
DISPLAY = ["ENTER"] + ["DOWN"] * 5
DETAILS = {
    "display_carousel": (4, ["DOWN", "LEFT", "ENTER"] + DISPLAY),
    "display_minimal": (5, ["LEFT"] + DISPLAY),
    "carousel_cover_right": (4, ["RIGHT"]),
    "carousel_icons_down": (4, ["DOWN"]),
    "carousel_cover_roundtrip": (4, ["RIGHT", "DOWN", "RIGHT", "UP"]),
    "minimal_menu": (5, ["BACK"]),
}


def keys(theme, screen):
    if screen in DETAILS:
        return DETAILS[screen][1]
    if theme == 4:
        files, settings, book = ["DOWN", "ENTER"], ["DOWN", "LEFT", "ENTER"], ["ENTER"]
    else:
        files, settings, book = ["ENTER"], ["LEFT"], ["RIGHT"]
    menu = book + ["WAIT", "ENTER"]
    return {"home": [], "library": files, "settings": settings, "reader_menu": menu,
            # Reader menu > Book Settings > Delete Book Cache: a confirm dialog every theme reaches the same way.
            "confirm": menu + ["WAIT", "UP", "ENTER", "WAIT"] + ["DOWN"] * 7 + ["ENTER"]}[screen]


EXPECT = {"library": "FileBrowser", "settings": "Settings", "reader_menu": "EpubReaderDrawer", "confirm": "Confirmation",
          "display_carousel": "Settings", "display_minimal": "Settings"}


def run(theme, screen, raw):
    bmp = raw / f"{screen}_{theme}.bmp"
    bmp.unlink(missing_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        sd = Path(tmp) / "fs_"
        subprocess.run(["cp", "-Rc", str(REPO / "fs_"), str(sd)], check=True)
        cfg = sd / ".crosspoint/crossink-settings.json"
        cfg.write_text(json.dumps({**json.loads(cfg.read_text()), "uiTheme": theme}))
        sync = sd / ".crosspoint/koreader.json"
        if sync.exists():
            sync.write_text(json.dumps({
                **json.loads(sync.read_text()), "serverUrl": "http://127.0.0.1:9", "syncOnSleep": False,
                "syncStats": False, "syncClippings": False, "syncBookmarks": False,
            }))
        t, script = 4500, []  # Home is drawn by ~3.5 s (carousel warmup included)
        for k in keys(theme, screen):
            t += 2500 if k == "WAIT" else 400
            if k != "WAIT":
                script.append(f"{t}:{k}")
        t += 3000
        env = {"CROSSPOINT_SIM_SD": str(sd), "CROSSPOINT_SIM_INPUT_SCRIPT": ";".join(script + [f"{t + 800}:QUIT"]),
               "CROSSPOINT_SIM_SCREENSHOTS": f"{t}:{bmp}"}
        try:
            log = subprocess.run(["device/tools/sim_x3.sh"], cwd=REPO, env={**os.environ, **env},
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=t / 1000 + 20).stdout
        except subprocess.TimeoutExpired:
            log = ""
    acts = re.findall(r"Entering activity: (\S+)", log)
    want = EXPECT.get(screen)
    ok = bmp.exists() and (not want or want in acts)
    return theme, screen, ok, acts[2:]


def sheet(screen, raw, out):
    ims = [Image.open(raw / f"{screen}_{i}.bmp") if (raw / f"{screen}_{i}.bmp").exists() else None for i in THEMES]
    w, h = next(((im.width // 2, im.height // 2) for im in ims if im), (524, 788))  # uniform 1/2 (HiDPI capture)
    font, pad, cols = ImageFont.load_default(size=28), 44, len(THEMES)
    page = Image.new("RGB", (cols * w, h + pad), "white")
    for i, (theme, im) in enumerate(zip(THEMES, ims)):
        x, y = i * w, 0
        ImageDraw.Draw(page).text((x + 10, y + 6), f"{theme} {THEMES[theme]}" + ("" if im else " (no capture)"), "black",
                                  font)
        if im:
            page.paste(im.convert("RGB").resize((w, h), Image.LANCZOS), (x, y + pad))
    page.save(out / f"{screen}.png")


def main():
    out = Path(sys.argv[1]).resolve()
    raw = out / "raw"
    raw.mkdir(parents=True, exist_ok=True)
    screens = ["home", "library", "settings", "reader_menu", "confirm"]
    with ThreadPoolExecutor(7) as pool:
        cases = [(t, s) for s in screens for t in THEMES] + [(t, s) for s, (t, _) in DETAILS.items()]
        results = list(pool.map(lambda a: run(*a, raw), cases))
    for theme, screen, ok, acts in results:
        print(f"{'ok  ' if ok else 'FAIL'} {screen:12} {THEMES[theme]:14} {' > '.join(acts)}")
    for s in screens:
        sheet(s, raw, out)
    for s, (t, sequence) in DETAILS.items():
        bmp = raw / f"{s}_{t}.bmp"
        if bmp.exists():
            with Image.open(bmp) as im:
                im.save(out / f"{s}.png")
        print(f"{s}: {' '.join(sequence)}")
    print(f"sheets in {out}")
    sys.exit(0 if all(r[2] for r in results) else 1)


if __name__ == "__main__":
    main()
