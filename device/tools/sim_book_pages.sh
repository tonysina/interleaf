#!/bin/sh
# Phase 8 check of the Book Page Count status bar item (whole-book page X/Y) in the X3 simulator.
#   device/tools/sim_book_pages.sh [OUT_DIR]
# Build first: PLATFORMIO_BUILD_DIR=.pio/build-sim pio run -e simulator-X3
# For each book, on its own clone of fs_/ (book copied to /bp/, so its cache starts empty), the bottom bar shows
# title, Chapter Page Count and Book Page Count, and these runs share the card:
#   pass     idle on a page with one page turn every 20 s (a reader) until the count is exact,
#            then 150 turns 0.5 s apart: X must rise by exactly 1 per turn and Y must not move;
#   reboot   a new simulator process: the first status bar must already be exact;
#   font16   font size 14 -> 16: the first status bar is ~, then the pass makes it exact again;
#   font14   back to 14: exact at once (the 14 pt counts file is remembered);
#   turns    a fresh card, a page turn every 1.5 s from the start, so turns land between pass slices:
#            X must rise by exactly 1 per turn while the total is still estimated.
# Every run must log no abort, OOM, low-heap layout abort, silent restart or device-rule violation; the lowest heap of each run is printed.
# Logs (8b-sim-BOOK-RUN.log) and screenshots (8b-BOOK-RUN-*.png) go to OUT_DIR (default checkpoints/phase8).
# Only processes this script starts are stopped, by pid, never by name. Times are Mac time (the simulator runs in real time).
cd "$(dirname "$0")/../.." || exit 1
out=$(mkdir -p "${1:-checkpoints/phase8}" && cd "${1:-checkpoints/phase8}" && pwd) || exit 1
[ -x .pio/build-sim/simulator-X3/program ] || { echo "build the simulator first" >&2; exit 1; }
scratch=$(mktemp -d) || exit 1
trap 'rm -rf "$scratch"' EXIT
PASS_MS=${PASS_MS:-240000}
status=0

prep() { # BOOK_FILE NAME -> fresh card in $scratch/NAME
  card="$scratch/$2"
  rm -rf "$card"
  # Copy the folder fs_ points to: a symlinked fs_ copied as a link would let the runs write into it.
  cp -Rc "$(cd fs_ && pwd -P)" "$card" || exit 1
  [ -d "$card" ] && [ ! -L "$card" ] || exit 1
  mkdir -p "$card/bp" && cp "fs_/books/$1" "$card/bp/$2.epub" || exit 1
  font "$2" 14
}

font() { # NAME SIZE
  settings="$scratch/$1/.crosspoint/crossink-settings.json"
  jq --argjson size "$2" '.fontSize = $size | .readerStatusBars.bottom.hidden = false |
      .readerStatusBars.bottom.slots = [8, 0, 0, 0, 0, 5, 12]' "$settings" > "$settings.new" &&
    mv "$settings.new" "$settings" || exit 1
}

run() { # NAME RUN INPUT_SCRIPT SCREENSHOTS LIMIT_S
  # Boot straight into the book, as a restart from the reader does. A QUIT leaves the reader's load
  # counter at 1, which sends the next boot Home (crash-loop guard); clear it.
  state="$scratch/$1/.crosspoint/state.json"
  jq --arg p "/bp/$1.epub" '.openEpubPath = $p | .readerActivityLoadCount = 0' "$state" > "$state.new" &&
    mv "$state.new" "$state" || exit 1
  CROSSPOINT_SIM_SD="$scratch/$1" CROSSPOINT_SIM_INPUT_SCRIPT="$3" CROSSPOINT_SIM_SCREENSHOTS="$4" \
    device/tools/sim_x3.sh > "$out/8b-sim-$1-$2.log" 2>&1 &
  pid=$!
  ( sleep "$5"; pkill -P "$pid" 2>/dev/null; kill "$pid" 2>/dev/null ) &
  watchdog=$!
  wait "$pid"
  { kill "$watchdog"; wait "$watchdog"; } 2>/dev/null
  for bmp in "$out"/8b-"$1"-"$2"-*.bmp; do
    [ -f "$bmp" ] && sips -s format png "$bmp" --out "${bmp%.bmp}.png" > /dev/null && rm "$bmp"
  done
}

check() { # NAME RUN MODE
  python3 -I - "$out/8b-sim-$1-$2.log" "$3" <<'PY' || status=1
import re, sys
log, mode = sys.argv[1], sys.argv[2]
text = open(log, errors="replace").read()
draws = [(int(x), int(y), int(e)) for x, y, e in re.findall(r"Book page (\d+)/(\d+) exact=(\d)", text)]
mins = [int(m) for m in re.findall(r"Periodic: heap free=\d+ total=\d+ min=(\d+)", text)]
bad = re.findall(r"abort|OOM|out of memory|DEVICE RULE VIOLATED|Low heap during|Silent restart|Guru", text, re.I)
counted = len(re.findall(r"Book page count: spine=", text))
paused = len(re.findall(r"Suspending book page count build|Book page count waits for heap", text))
fails = []
if not draws: fails.append("no Book page lines")
if bad: fails.append("found: %s" % sorted(set(bad)))

def steps(seq):
    # Consecutive draws of the same page (status refresh, prewarm scan) count once.
    pages = [x for i, (x, _, _) in enumerate(seq) if i == 0 or x != seq[i - 1][0]]
    return [b - a for a, b in zip(pages, pages[1:])]

if draws and mode == "pass":
    first = next((i for i, d in enumerate(draws) if d[2] == 1), None)
    if first is None:
        fails.append("never exact")
    else:
        after = draws[first:]
        if any(e != 1 for _, _, e in after): fails.append("exact lost after it was reached")
        if len({y for _, y, _ in after}) != 1: fails.append("total moved after exact")
        d = steps(after)
        if len(d) < 150 or any(s != 1 for s in d): fails.append("steps after exact: %d, not +1: %s" % (len(d), [s for s in d if s != 1][:5]))
        print("  exact %d/%d after %d draws; %d turns checked" % (after[0][0], after[0][1], first, len(d)))
elif draws and mode == "exact-first":
    if draws[0][2] != 1: fails.append("first draw not exact: %s" % (draws[0],))
elif draws and mode == "estimate-then-exact":
    if draws[0][2] != 0: fails.append("first draw already exact: %s" % (draws[0],))
    if not any(e == 1 for _, _, e in draws): fails.append("never exact again")
elif draws and mode == "turns":
    d = steps(draws)
    # While estimated, X may jump only when a chapter before the reader is counted, which also moves Y.
    pages = [(x, y) for i, (x, y, _) in enumerate(draws) if i == 0 or x != draws[i - 1][0]]
    odd = [(a, b) for a, b in zip(pages, pages[1:]) if b[0] - a[0] != 1]
    if any(a[1] == b[1] for a, b in odd): fails.append("X moved by other than 1 with Y fixed: %s" % odd)
    if odd: print("  X jumps from a recount: %s" % odd)
    print("  %d turns, %d estimated draws, first %s last %s" % (len(d), sum(1 for _, _, e in draws if e == 0), draws[0], draws[-1]))
print("  first %s last %s; chapters counted %d; pauses %d; lowest heap %s" %
      (draws[0] if draws else None, draws[-1] if draws else None, counted, paused, min(mins) if mins else None))
print("  %s" % ("FAIL: " + "; ".join(fails) if fails else "ok"))
sys.exit(1 if fails else 0)
PY
}

book() { # BOOK_FILE NAME
  prep "$1" "$2"
  turns=""
  t=20000
  while [ "$t" -lt "$PASS_MS" ]; do turns="$turns$t:RIGHT;"; t=$((t + 20000)); done
  t=$((PASS_MS + 1000))
  for i in $(seq 1 150); do turns="$turns$t:RIGHT;"; t=$((t + 500)); done
  echo "== $2 pass"
  run "$2" pass "${turns}$((t + 2000)):QUIT" \
    "6000:$out/8b-$2-pass-estimated.bmp;$((PASS_MS - 500)):$out/8b-$2-pass-exact.bmp" $((t / 1000 + 60))
  check "$2" pass pass
  echo "== $2 reboot"
  run "$2" reboot "8000:QUIT" "6000:$out/8b-$2-reboot-exact.bmp" 60
  check "$2" reboot exact-first
  echo "== $2 font16"
  font "$2" 16
  turns=""
  t=20000
  while [ "$t" -lt "$PASS_MS" ]; do turns="$turns$t:RIGHT;"; t=$((t + 20000)); done
  run "$2" font16 "${turns}${PASS_MS}:QUIT" \
    "6000:$out/8b-$2-font16-estimated.bmp;$((PASS_MS - 500)):$out/8b-$2-font16-exact.bmp" $((PASS_MS / 1000 + 60))
  check "$2" font16 estimate-then-exact
  echo "== $2 font14"
  font "$2" 14
  run "$2" font14 "8000:QUIT" "6000:$out/8b-$2-font14-exact.bmp" 60
  check "$2" font14 exact-first
  echo "== $2 turns"
  prep "$1" "$2"
  turns=""
  t=3000
  for i in $(seq 1 60); do turns="$turns$t:RIGHT;"; t=$((t + 1500)); done
  run "$2" turns "${turns}$((t + 2000)):QUIT" "" $((t / 1000 + 60))
  check "$2" turns turns
}

book "Grimwood, Ken - Replay.epub" replay
book "Kasulke, Calvin - Several People Are Typing.epub" spat
exit $status
