#!/usr/bin/env python3
"""Reads a frame record (logs/<session>/frames.csv, made by a Debug build with [core] FrameLog=1) and
says how even the motion was: frame lengths, game steps per frame, and where each frame fell among
the screen's refreshes. Release 4, spike S4.1.

    framelog.py frames.csv [--every N]      N = seconds per row of the table over time (default 30)

Columns of the file are described in src/core/nba2001core.cpp (FrameLog).
"""
import csv
import sys


def pct(sorted_vals, p):
    if not sorted_vals:
        return 0
    return sorted_vals[min(len(sorted_vals) - 1, int(len(sorted_vals) * p / 100))]


def spread(name, vals, unit="ms", scale=1000.0):
    v = sorted(vals)
    if not v:
        print(f"  {name}: no data")
        return
    mean = sum(v) / len(v)
    print(f"  {name}: mean {mean / scale:.2f}, median {pct(v, 50) / scale:.2f}, 95% {pct(v, 95) / scale:.2f}, "
          f"99% {pct(v, 99) / scale:.2f}, longest {v[-1] / scale:.2f} {unit}")


def shares(name, counts, order=None):
    total = sum(counts.values())
    if not total:
        return
    keys = order or sorted(counts)
    print(f"  {name}: " + ", ".join(f"{k}: {counts.get(k, 0) * 100.0 / total:.1f}%" for k in keys if counts.get(k, 0)))


def bucket(n, top=3):
    return str(n) if n < top else f"{top}+"


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    every = 30
    if "--every" in sys.argv:
        every = int(sys.argv[sys.argv.index("--every") + 1])
        args = [a for a in args if a != str(every)]
    if not args:
        print(__doc__)
        return 1
    rows, lost = [], 0
    with open(args[0], newline="") as f:
        head = None
        for line in csv.reader(f):
            if not line:
                continue
            if line[0].startswith("#"):
                lost += 1
                continue
            if head is None:
                head = line
                continue
            if len(line) != len(head):
                continue                          # the last line of a game ended mid-write
            rows.append(dict(zip(head, map(int, line))))
    if len(rows) < 3:
        print("no frames in the file")
        return 1
    t0 = rows[0]["t_us"]
    print(f"{args[0]}: {len(rows)} frames over {(rows[-1]['t_us'] - t0) / 1e6:.0f} s" + (f"; {lost} notes of lost rows" if lost else ""))

    # frames in play: the match loop took a time step for this frame and the one before
    for i, r in enumerate(rows):
        r["dt"] = r["t_us"] - rows[i - 1]["t_us"] if i else 0
        r["dtick"] = r["tick"] - rows[i - 1]["tick"] if i else 0
        r["play"] = bool(i and r["passes"] and rows[i - 1]["passes"])
        r["shown"] = r["d_t_us"] + r["pace_us"] + r["present_us"] if r["d_t_us"] else 0
        r["work"] = r["dt"] - rows[i - 1]["flip_us"] if i else 0     # from the end of one flip to the start of the next
    caps = sorted(set(r.get("maxfps", 0) for r in rows))
    groups = []
    for cap in caps:
        name = f" at MaxFps={cap}" if len(caps) > 1 or cap else ""
        groups.append((f"In play (the match loop running){name}", [r for r in rows if r["play"] and r.get("maxfps", 0) == cap]))
    groups.append(("Everything else (menus, pause, loading)", [r for r in rows if not r["play"] and r["dt"]]))
    for label, sel in groups:
        print(f"\n{label}: {len(sel)} frames")
        if not sel:
            continue
        secs = sum(r["dt"] for r in sel) / 1e6
        print(f"  {len(sel) / secs:.1f} frames a second over {secs:.0f} s")
        spread("frame length", [r["dt"] for r in sel])
        spread("inside the flip", [r["flip_us"] for r in sel])
        spread("  of that, frame rate limit wait", [r["pace_us"] for r in sel if r["d_t_us"]])
        spread("  of that, Present", [r["present_us"] for r in sel if r["d_t_us"]])
        spread("the game's own work per frame", [r["work"] for r in sel])
        c = {}
        for r in sel:
            c[bucket(r["dtick"], 5)] = c.get(bucket(r["dtick"], 5), 0) + 1
        shares("1/120 s ticks per frame", c, ["0", "1", "2", "3", "4", "5+"])
        if label.startswith("In play"):
            c = {}
            for r in sel:
                c[bucket(r["steps"])] = c.get(bucket(r["steps"]), 0) + 1
            shares("GAME STEPS PER FRAME", c, ["0", "1", "2", "3+"])
            steps = sum(r["steps"] for r in sel)
            print(f"  {steps / secs:.2f} steps a second (60 is real time)")
            # the longest run of frames that all held the same number of steps, and how often the number changes
            changes = sum(1 for a, b in zip(sel, sel[1:]) if a["steps"] != b["steps"])
            print(f"  the step count changes from one frame to the next {changes * 100.0 / max(1, len(sel) - 1):.1f}% of the time")

    # where frames fell among the screen's refreshes
    disp = [r for r in rows if r["flags"] & 1 and r["period_ns"] > 0 and r["shown"]]
    print(f"\nScreen refreshes (from the desktop compositor): {len(disp)} frames with an answer")
    if disp:
        period = sorted(r["period_ns"] for r in disp)[len(disp) // 2] / 1000.0
        print(f"  one refresh is {period / 1000:.3f} ms ({1e6 / period:.2f} Hz)")
        dgroups = [(f"in play at MaxFps={cap}" if len(caps) > 1 else "in play", [r for r in disp if r["play"] and r.get("maxfps", 0) == cap]) for cap in caps]
        dgroups.append(("everything else", [r for r in disp if not r["play"]]))
        for label, sel in dgroups:
            if len(sel) < 10:
                continue
            idx = []
            phase = []
            counted = len(set(r["refresh"] for r in sel)) > len(sel) // 10      # Wine's count stands still
            for r in sel:
                ahead = (r["shown"] - r["vblank_us"]) / period
                idx.append(r["refresh"] + int(ahead // 1) if counted else int(round(r["vblank_us"] / period)) + int(ahead // 1))
                phase.append(ahead % 1.0)
            per = {}
            for a, b in zip(idx, idx[1:]):
                d = b - a
                per[bucket(d, 4)] = per.get(bucket(d, 4), 0) + 1
            shares(f"{label}: screen refreshes from one frame to the next", per, ["0", "1", "2", "3", "4+"])
            q = [0] * 4
            for p in phase:
                q[int(p * 4) % 4] += 1
            print(f"  {label}: where in the refresh the frame was handed over (quarters): " + ", ".join(f"{x * 100.0 / len(phase):.0f}%" for x in q))
    dx = [r for r in rows if r["flags"] & 2]
    if dx:
        print(f"  DXGI statistics: {len(dx)} frames with an answer; Presents {dx[-1]['pc'] - dx[0]['pc']}, refreshes {dx[-1]['prc'] - dx[0]['prc']}")

    # over time
    print(f"\nOver time, {every} s a row (in play only): start s, MaxFps, frames a second, steps per frame 0 / 1 / 2+ in %, longest frame ms")
    start, grp = None, []
    def out(grp, start):
        if len(grp) < 20:
            return
        secs = sum(r["dt"] for r in grp) / 1e6
        n = len(grp)
        z = sum(1 for r in grp if r["steps"] == 0) * 100.0 / n
        o = sum(1 for r in grp if r["steps"] == 1) * 100.0 / n
        print(f"  {(start - t0) / 1e6:7.0f}  {grp[-1].get('maxfps', 0):4d}  {n / secs:6.1f}   {z:5.1f} {o:5.1f} {100 - z - o:5.1f}   {max(r['dt'] for r in grp) / 1000:7.1f}")
    for r in rows:
        if not r["play"]:
            continue
        if start is None or r["t_us"] - start >= every * 1e6:
            if grp:
                out(grp, start)
            start, grp = r["t_us"], []
        grp.append(r)
    if grp:
        out(grp, start)
    return 0


if __name__ == "__main__":
    sys.exit(main())
