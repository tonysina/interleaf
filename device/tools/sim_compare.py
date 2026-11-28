#!/usr/bin/env python3
"""Compare simulator heap figures with a device serial log, state by state (PLAN.md phase 1).

  sim_compare.py DEVICE_LOG SIM_LOG [--device-lines FROM:TO]
  sim_compare.py --self-test

Both logs use the firmware's log lines. Each log is cut into states at anchor events ([MEM] Boot,
[CPRO] open, [EPS] reader enter/exit); [MEM] Periodic lines belong to the state they fall in, named
home (outside a book) or reading. A state's figure is its lowest free and lowest largest block.
States with radio traffic ([WIFI], [KOSync], [SyncPrep]) are skipped: the simulator has no radio.
The k-th state of a name in one log is compared with the k-th of that name in the other.

Margin: the simulator must never read above the device (optimistic), and not more than
max(10 %, 8 KB) below it. Exit 1 when any compared state is outside the margin.
"""
import re
import sys

ANCHORS = [
    ("boot", re.compile(r"\[MEM\] Boot: heap free=(\d+) .*maxAlloc=(\d+)")),
    ("book_open", re.compile(r"\[CPRO\] open: free=(\d+) max_block=(\d+)")),
    ("reader_enter", re.compile(r"\[EPS\] reader enter: internal free=(\d+) max=(\d+)")),
    ("reader_exit", re.compile(r"\[EPS\] reader exit after caches: internal free=(\d+) max=(\d+)")),
]
PERIODIC = re.compile(r"\[MEM\] Periodic: heap free=(\d+) .*maxAlloc=(\d+)")
RADIO = re.compile(r"\[(WIFI|KOSync|SyncPrep|StatsSync)\]")


def states(lines):
    """[(name, free, largest, line_no)] in log order, radio states left out."""
    out, inBook, periodic, radio = [], False, None, False

    def flush():
        if periodic and not radio:
            out.append(("reading" if inBook else "home", *periodic))

    for number, line in lines:
        if RADIO.search(line):
            radio = True
        for name, pattern in ANCHORS:
            match = pattern.search(line)
            if match:
                flush()
                periodic, radio = None, False
                inBook = name in ("book_open", "reader_enter") or (inBook and name != "reader_exit" and name != "boot")
                out.append((name, int(match[1]), int(match[2]), number))
                break
        else:
            match = PERIODIC.search(line)
            if match:
                free, largest = int(match[1]), int(match[2])
                periodic = (free, largest, number) if not periodic else (
                    min(periodic[0], free), min(periodic[1], largest), periodic[2])
    flush()
    return out


def within(sim, device):
    """'ok', 'optimistic' or 'too low'."""
    if sim > device:
        return "optimistic"
    return "ok" if device - sim <= max(device // 10, 8192) else "too low"


def compare(device, sim):
    """Rows of (name, k, device free/largest, sim free/largest, verdicts) for states in both logs."""
    seen, rows = {}, []
    simByName = {}
    for state in sim:
        simByName.setdefault(state[0], []).append(state)
    for name, free, largest, line in device:
        k = seen.get(name, 0)
        seen[name] = k + 1
        if k < len(simByName.get(name, [])):
            s = simByName[name][k]
            rows.append((name, k + 1, line, free, largest, s[1], s[2], within(s[1], free), within(s[2], largest)))
    return rows


def numbered(path, span=None):
    with open(path, errors="replace") as handle:
        lines = list(enumerate(handle, 1))
    if span:
        first, last = span
        lines = [(n, l) for n, l in lines if first <= n <= last]
    return lines


def selfTest():
    device = states(enumerate([
        "[MEM] Boot: heap free=200000 total=249088 min=1 maxAlloc=110000",
        "[MEM] Periodic: heap free=100000 total=249088 min=1 maxAlloc=70000",
        "[EPS] reader enter: internal free=120000 max=90000; psram",
        "[MEM] Periodic: heap free=90000 total=249088 min=1 maxAlloc=70000",
        "[MEM] Periodic: heap free=85000 total=249088 min=1 maxAlloc=72000",
        "[EPS] reader exit after caches: internal free=88000 max=70000; psram",
        "[WIFI] selection enter",
        "[MEM] Periodic: heap free=60000 total=249088 min=1 maxAlloc=50000",
    ], 1))
    assert [s[0] for s in device] == ["boot", "home", "reader_enter", "reading", "reader_exit"], device
    assert device[3][1:3] == (85000, 70000), device[3]
    assert within(100001, 100000) == "optimistic" and within(92000, 100000) == "ok"
    assert within(89000, 100000) == "too low" and within(30000, 40000) == "too low"
    assert within(33000, 40000) == "ok"  # 8 KB floor beats 10 % for small values
    rows = compare(device, device[:2])
    assert len(rows) == 2 and all(r[7] == r[8] == "ok" for r in rows)
    print("sim_compare self-test: ok")


def main(argv):
    if argv[1:] == ["--self-test"]:
        selfTest()
        return 0
    if len(argv) not in (3, 5) or (len(argv) == 5 and argv[3] != "--device-lines"):
        print(__doc__.strip().splitlines()[2], file=sys.stderr)
        return 2
    span = tuple(int(x) for x in argv[4].split(":")) if len(argv) == 5 else None
    rows = compare(states(numbered(argv[1], span)), states(numbered(argv[2])))
    print("state\tk\tdevice_line\tdevice_free\tdevice_largest\tsim_free\tsim_largest\tfree\tlargest")
    for row in rows:
        print("\t".join(str(v) for v in row))
    bad = [r for r in rows if r[7] != "ok" or r[8] != "ok"]
    print(f"# {len(rows)} states compared, {len(bad)} outside the margin", file=sys.stderr)
    return 1 if bad or not rows else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
