#!/usr/bin/env python3
"""Estimate cube frame windows from a .gmd level. Usage: python gd_frame_windows.py level.gmd
Physics are approximations of GD (240 ticks/s): treat results as estimates."""
import base64, html, re, sys, zlib

DT = 1 / 240
JUMP, GRAVITY, MAX_FALL = 603.72, 2794.0, 810.0
SPEEDS = [311.58, 251.16, 387.42, 468.0, 576.0]        # header kA4 = 0..4
SPEED_PORTALS = {200: 251.16, 201: 311.58, 202: 387.42, 203: 468.0, 1334: 576.0}
SOLIDS = {**{i: (30, 30) for i in range(1, 8)}, 40: (30, 14)}
SPIKES = {8: (6, 12), 39: (6, 5.6), 103: (4, 7.6), 392: (2.6, 4.8)}
# gamemodes, gravity, size, dual, teleport, pads and orbs: not simulated
UNSUPPORTED = {10, 13, 35, 36, 47, 67, 84, 101, 111, 140, 141, 286, 660, 745,
               747, 1022, 1330, 1331, 1332, 1333, 1594, 1704, 1751, 1933}

def load(path):
    text = open(path, encoding="utf-8", errors="ignore").read()
    m = re.search(r"<k>k4</k>\s*<s>(.*?)</s>", text, re.S)
    if not m:
        sys.exit("No level data (k4) found in this file.")
    data = html.unescape(m.group(1).strip())
    if data.startswith("H4sI"):
        data = zlib.decompress(base64.urlsafe_b64decode(data + "=" * (-len(data) % 4)), 47).decode()
    parts = [p.split(",") for p in data.split(";") if p]
    pairs = [dict(zip(p[::2], p[1::2])) for p in parts]
    return pairs[0], [o for o in pairs[1:] if "1" in o]

class Level:
    def __init__(self, header, objs):
        self.solids, self.spikes, self.portals = {}, {}, []
        self.stop = None
        last = 0
        for o in objs:
            i, x, y = int(o["1"]), float(o.get("2", 0)), float(o.get("3", 0))
            if i in SPEED_PORTALS:
                self.portals.append((x, SPEED_PORTALS[i]))
            elif i in UNSUPPORTED:
                if self.stop is None or x < self.stop[0]:
                    self.stop = (x, i)
            elif i in SOLIDS or i in SPIKES:
                w, h = SOLIDS.get(i) or SPIKES[i]
                s = float(o.get("32", 1))
                if round(float(o.get("6", 0))) % 180 == 90:
                    w, h = h, w
                box = (x - w*s/2, x + w*s/2, y - h*s/2, y + h*s/2)
                grid = self.solids if i in SOLIDS else self.spikes
                for c in range(int(box[0] // 30), int(box[1] // 30) + 1):
                    grid.setdefault(c, []).append(box)
                last = max(last, x)
        self.end = self.stop[0] - 15 if self.stop else last + 90
        self.portals.sort()
        speed = SPEEDS[int(header.get("kA4", 0) or 0)]
        self.xs, x, p = [0.0], 0.0, 0
        while x <= self.end:
            while p < len(self.portals) and self.portals[p][0] <= x:
                speed = self.portals[p][1]; p += 1
            x += speed * DT
            self.xs.append(x)

    def done(self, s):
        return self.xs[s[0]] >= self.end

    def step(self, s, press):
        """state = (tick, y, vy, grounded). Returns None on death."""
        t, y, vy, _ = s
        if press:
            vy = JUMP
        vy = max(vy - GRAVITY*DT, -MAX_FALL)
        ny, ground = y + vy*DT, False
        x = self.xs[t + 1]
        cols = range(int((x - 15) // 30), int((x + 15) // 30) + 1)
        if ny <= 15:
            ny, vy, ground = 15, 0, True
        for c in cols:
            for l, r, b, top in self.solids.get(c, ()):
                if x + 15 > l and x - 15 < r and ny - 15 <= top and ny + 15 > b:
                    if vy <= 0 and y - 15 >= top - 10:
                        ny, vy, ground = top + 15, 0, True
                    elif x + 4.5 > l and x - 4.5 < r and ny - 4.5 < top and ny + 4.5 > b:
                        return None
        for c in cols:
            for l, r, b, top in self.spikes.get(c, ()):
                if x + 15 > l and x - 15 < r and ny - 15 < top and ny + 15 > b:
                    return None
        return (t + 1, ny, vy, ground)

key = lambda s: (s[0], round(s[1], 2), round(s[2], 1), s[3])
dead = set()
furthest = 0

def solve(lv, start):
    """Depth-first search. Returns ticks where it jumps, or None if unbeatable."""
    global furthest
    choices = lambda s: [True, False] if s[3] else [False]
    stack = [(start, choices(start), False)]
    while stack:
        s, ch, _ = stack[-1]
        furthest = max(furthest, lv.xs[s[0]])
        if lv.done(s):
            return [stack[i-1][0][0] for i in range(1, len(stack)) if stack[i][2]]
        if not ch:
            dead.add(key(s)); stack.pop(); continue
        press = ch.pop()
        n = lv.step(s, press)
        if n and key(n) not in dead:
            stack.append((n, choices(n), press))
    return None

def analyse(lv):
    s, results = (0, 15, 0, True), []
    while True:
        sol = solve(lv, s)
        if sol is None:
            return results, False
        if not sol:
            return results, True
        first, run, cur = sol[0], [], s
        while cur and not lv.done(cur):
            n = lv.step(cur, True) if cur[3] else None
            if n and solve(lv, n) is not None:
                run.append(cur)
            elif run and run[0][0] <= first <= run[-1][0]:
                break
            else:
                run = []
            cur = lv.step(cur, False)
        results.append((lv.xs[run[0][0]], len(run)))
        s = lv.step(run[len(run)//2], True)

if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    lv = Level(*load(sys.argv[1]))
    if lv.stop:
        print(f"Note: stopping at unsupported object ID {lv.stop[1]} (x={lv.stop[0]:.0f}).")
    results, ok = analyse(lv)
    print(f"{'#':>4} {'x':>8} {'240fps':>7} {'~60fps':>7}")
    for i, (x, w) in enumerate(results, 1):
        print(f"{i:>4} {x:>8.0f} {w:>7} {w/4:>7.2f}")
    if not ok:
        print(f"No path found past x={furthest:.0f}. Check for unrecognised objects there.")
    elif results:
        print(f"{len(results)} jumps, tightest window: {min(w for _, w in results)} ticks")
    else:
        print("No jumps needed.")
