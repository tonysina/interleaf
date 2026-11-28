#!/bin/bash
# Phase 3 test runner: the unsplit 425 KB chapter of ~/Downloads/Several People Are Typing - Calvin Kasulke.epub
# usage: sim_chapter_cases.sh NAME SETTINGS_JQ STATE_JQ PROGRESS(spine:page or -) SCRIPT AFTER_REBOOT_SCRIPT
cd ~/projects/interleaf
name=$1; S=$(mktemp -d); cp -Rc fs_device_20261128 $S/card
B="Several People Are Typing - Calvin Kasulke.epub"; cp "$HOME/Downloads/$B" "$S/card/books/"
c=$S/card/.crosspoint
jq --arg p "/books/$B" ".openEpubPath=\$p | $3" $c/state.json > $S/s && mv $S/s $c/state.json
jq "$2" $c/crossink-settings.json > $S/s && mv $S/s $c/crossink-settings.json
if [ "$4" != - ]; then mkdir -p $c/epub_5119759825026576775; python3 - "$c/epub_5119759825026576775/progress.bin" "${4%%:*}" "${4##*:}" <<'PY'
import struct, sys, zlib
rec = struct.pack('<HHHI', int(sys.argv[2]), int(sys.argv[3]), 0, 0) + bytes([0xC5, 0]) + struct.pack('<I', 1)
open(sys.argv[1], 'wb').write(rec + struct.pack('<I', zlib.crc32(rec) & 0xffffffff))
PY
fi
CROSSINK_SIMULATOR_LIVE_DUMP="${LIVE_DUMP:-}" CROSSPOINT_SIM_SD=$S/card CROSSPOINT_SIM_INPUT_SCRIPT="$5" CROSSPOINT_SIM_INPUT_SCRIPT_AFTER_REBOOT="$6" timeout 300 device/tools/sim_x3.sh > .pio/case_$name.log 2>&1
echo "== $name exit=$? restarts=$(rg -c 'Silent restart' .pio/case_$name.log) lowheap=$(rg -c 'Low heap during' .pio/case_$name.log) oom=$(rg -c 'SIMRESOURCE oom' .pio/case_$name.log) failed=$(rg -c 'INDEX_FAILED|Index failed|MEMORY_ERROR|Failed to' .pio/case_$name.log)"
rg 'Loading file|Cache build complete|Low heap during|Silent restart|pages persisted|Resolved|percent' .pio/case_$name.log | cut -c1-150 | tail -6
rg 'Periodic' .pio/case_$name.log | awk '{for(i=1;i<=NF;i++){if($i~/^free=/)f=substr($i,6); if($i~/^maxAlloc=/)a=substr($i,10); if($i~/^min=/)m=substr($i,5)}; if(!lo||f<lo)lo=f; if(!la||a<la)la=a; mm=m} END{print "lowest periodic free",lo,"lowest largest",la,"min ever",mm}'
rm -rf $S
