#!/bin/sh
# Open one EPUB in the X3 simulator on a fresh clone of the device card (fs_device_20261128/).
#   device/tools/sim_book.sh BOOK.epub [INPUT_SCRIPT]
# The book is copied to /books/ on the clone and set as the book to resume, so the simulator boots
# straight into it with no cache. INPUT_SCRIPT defaults to '60000:QUIT' (see CROSSPOINT_SIM_INPUT_SCRIPT).
# The clone is deleted afterwards; the log goes to stdout/stderr.
[ -f "$1" ] || { echo "usage: $0 BOOK.epub [INPUT_SCRIPT]" >&2; exit 2; }
cd "$(dirname "$0")/../.." || exit 1
card_source=fs_device_20261128
[ -d "$card_source" ] || { echo "missing $card_source/ (copy of the device card)" >&2; exit 1; }
scratch=$(mktemp -d) || exit 1
trap 'rm -rf "$scratch"' EXIT
cp -Rc "$card_source" "$scratch/card" || exit 1
name=$(basename "$1")
cp "$1" "$scratch/card/books/$name" || exit 1
state="$scratch/card/.crosspoint/state.json"
jq --arg path "/books/$name" '.openEpubPath = $path' "$state" > "$state.new" && mv "$state.new" "$state" || exit 1
CROSSPOINT_SIM_SD="$scratch/card" CROSSPOINT_SIM_INPUT_SCRIPT="${2:-60000:QUIT}" device/tools/sim_x3.sh
