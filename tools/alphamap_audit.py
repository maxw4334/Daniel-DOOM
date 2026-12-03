#!/usr/bin/env python3
"""Daniel DOOM: audit the 1993 alpha maps (0.4 / 0.5 format) for places a
player can't get to: steps too tall to climb, lifts and doors whose trigger
can't be reached or that point at nothing, and line specials the engine
ignores.

usage: alphamap_audit.py DOOM.WAD [MAP ...] [--engine 05|04] [--verbose]

It reads only the WAD the user supplies and prints a report; nothing from the
WAD is stored.

How it works: starting from the player's sector it walks to every sector the
engine's own movement test (p_user.c: step up <= 24, ceiling >= floor + 48,
no ML_BLOCKING) allows.  Every trigger that can be reached is applied as a
range of heights (a door can be open or shut, a lift up or down, a floor
before or after it rises), which only ever lets more through, and the walk
repeats until nothing changes.  What is still out of reach after that is
out of reach in the game too (keys are assumed found).
"""
import struct, sys
from collections import defaultdict

STEP = 24
GAP = 48
ML_BLOCKING, ML_TWOSIDED = 1, 4

# 0.5's tables (p_spec.c); 0.4's are filled in from its executable.
CROSS = {2: 'door open', 3: 'door close', 4: 'door raise', 5: 'floor raise',
         10: 'lift', 12: 'light', 13: 'light', 16: 'door close30', 17: 'light',
         19: 'floor lower', 22: 'plat raise nearest', 104: 'light', 1000: 'exit'}
USE = {1: 'manual door', 26: 'blue door', 27: 'yellow door', 28: 'red door',
       7: 'stairs', 11: 'exit', 14: 'plat +32', 15: 'plat +24', 18: 'floor nearest',
       20: 'plat nearest', 21: 'lift', 29: 'door raise', 101: 'floor raise',
       102: 'floor lower', 103: 'door open'}
MANUAL = {1, 26, 27, 28}
THINGNAMES = {1: 'player 1 start', 5: 'blue card', 6: 'yellow card', 13: 'red card',
              2001: 'shotgun', 2002: 'chaingun', 2003: 'launcher', 2004: 'plasma',
              2005: 'chainsaw', 2006: 'bfg'}


def read_wad(path):
    data = open(path, 'rb').read()
    ident, n, off = struct.unpack_from('<4sii', data, 0)
    lumps = []
    for i in range(n):
        p, s, name = struct.unpack_from('<ii8s', data, off + 16 * i)
        lumps.append((name.rstrip(b'\0').decode('latin1'), data[p:p + s]))
    return lumps


def maps_in(lumps):
    return [i for i in range(len(lumps) - 5) if lumps[i + 1][0] == 'FLATNAME']


class Map:
    def __init__(self, lumps, i):
        self.name = lumps[i][0]
        pts = lumps[i + 2][1]
        n = struct.unpack_from('<i', pts)[0]
        self.points = [struct.unpack_from('<hh', pts, 4 + 4 * k) for k in range(n)]
        ld = lumps[i + 3][1]
        n = struct.unpack_from('<i', ld)[0]
        self.lines = []
        v03 = FORMAT == '03'    # 0.3: no special or tag on lines or sectors
        for k in range(n):
            o = 4 + (32 if v03 else 36) * k
            if v03:
                p1, p2, flags, length = struct.unpack_from('<4h', ld, o)
                special = tag = 0
            else:
                p1, p2, flags, length, special, tag = struct.unpack_from('<6h', ld, o)
            hdr = 8 if v03 else 12
            sides = [struct.unpack_from('<6h', ld, o + hdr + 12 * s) for s in range(2)]
            secs = [sides[0][1], sides[1][1] if flags & ML_TWOSIDED else -1]
            self.lines.append(dict(p1=p1, p2=p2, flags=flags, special=special, tag=tag, sec=secs))
        sd = lumps[i + 4][1]
        n = struct.unpack_from('<i', sd)[0]
        self.sectors = []
        for k in range(n):
            o = struct.unpack_from('<i', sd, 4 + 4 * k)[0]
            if v03:
                fh, ch, ft, ct, light, special, lc = struct.unpack_from('<7h', sd, o)
                tag = 0
                sl = list(struct.unpack_from('<%dh' % lc, sd, o + 14))
            else:
                fh, ch, ft, ct, light, special, tag, lc = struct.unpack_from('<8h', sd, o)
                sl = list(struct.unpack_from('<%dh' % lc, sd, o + 16))
            self.sectors.append(dict(floor=fh, ceil=ch, ftex=ft, special=special, tag=tag, lines=sl))
        th = lumps[i + 5][1]
        n = struct.unpack_from('<i', th)[0]
        self.things = [struct.unpack_from('<6h', th, 4 + 12 * k) for k in range(n)]

    def neighbours(self, s):
        out = []
        for li in self.sectors[s]['lines']:
            l = self.lines[li]
            if l['flags'] & ML_TWOSIDED:
                o = l['sec'][1] if l['sec'][0] == s else l['sec'][0]
                if o != s:
                    out.append(o)
        return out

    def tagged(self, tag):
        # tag 0: every untagged sector in the original; nothing with the fixes
        if not tag and '--fixed' not in sys.argv:
            return [k for k, s in enumerate(self.sectors) if s['tag'] == 0]
        return [k for k, s in enumerate(self.sectors) if s['tag'] == tag] if tag else []


def door_rule(m):
    """Daniel DOOM's both-sided doors (the engine does the same, d_mapfix.c):
    a closed sector that some manual-door line opens is a door, and its other
    open faces get that line's special too (turned to face out if needed)."""
    changed = []
    for d, sec in enumerate(m.sectors):
        if sec['ceil'] > sec['floor']:
            continue
        kinds = [m.lines[li]['special'] for li in sec['lines']
                 if m.lines[li]['special'] in MANUAL and m.lines[li]['sec'][1] == d]
        if not kinds:
            continue
        for li in sec['lines']:
            l = m.lines[li]
            if l['special'] or not l['flags'] & ML_TWOSIDED or l['flags'] & ML_BLOCKING:
                continue
            if l['sec'][0] == d:
                l['sec'] = [l['sec'][1], l['sec'][0]]
                l['p1'], l['p2'] = l['p2'], l['p1']
                changed.append((li, 'flipped'))
            else:
                changed.append((li, ''))
            l['special'] = kinds[0]
    return changed


# Map fixes (the engine's table in d_mapfix.c says the same):
# (map, 'line'|'sector', index, field, value)
FIXES05 = [
    # E1M2: the switch by the rocket launcher's pillar (special 9, which 0.5
    # doesn't have) lowers the pillar, as its tag says it should.
    ('E1M2', 'line', 267, 'special', 102),
    # E1M2: the armour's ledge is 32 up; make it 24.
    ('E1M2', 'sector', 183, 'floor', 88),
    # E1M6: the pit by the soulsphere: its switch (raise floor, tag 0) raises
    # the pit to the floor around it, and stepping out of the pit lowers the
    # soulsphere's ledge (tag 773, which nothing used) to that floor.
    ('E1M6', 'sector', 139, 'tag', 900),
    ('E1M6', 'line', 693, 'special', 18),
    ('E1M6', 'line', 693, 'tag', 900),
    ('E1M6', 'line', 703, 'special', 19),
    ('E1M6', 'line', 703, 'tag', 773),
    # E1M2: part of the pit around the launcher's pillar becomes a lift.
    ('E1M2', 'sector', 10, 'special', 4),
    # E1M7: the step out of the low room under the ledge, halfway.
    ('E1M7', 'sector', 50, 'floor', 72),
    # E1M9: the square below the ledge becomes a lift.
    ('E1M9', 'sector', 218, 'special', 4),
    # E1M10: two pits 120 deep; 24 deep instead.
    ('E1M10', 'sector', 11, 'floor', 72),
    ('E1M10', 'sector', 15, 'floor', 72),
    # E1M13: an alcove 32 high that can be entered but not left.
    ('E1M13', 'line', 838, 'flags', 5),
]


# 0.4's fixes (the runtime's table in recomp/rt/mapfix04.c says the same).  0.4
# has no floor movers: the runtime adds perpetual lifts (sector special 4 here)
# and runs switches 101 (start a perpetual lift) and 102 (lower floor).
FIXES04 = [
    # E1M2: the stairs at sectors 39 and 40 have 32-unit steps.
    ('E1M2', 'sector', 39, 'floor', 24),
    ('E1M2', 'sector', 40, 'floor', 48),
    # E1M7: each way into most of the map is two 64-unit steps; the middle one
    # becomes a lift.
    ('E1M7', 'sector', 16, 'special', 4),
    ('E1M7', 'sector', 58, 'special', 4),
    ('E1M7', 'sector', 44, 'special', 4),
    # E1M5: the room and stairs below the ledge at sector 209 are 96 below it
    # with no way back; they are raised 72 (floors and ceilings, nothing in
    # them changes) so the ledge is a 24-unit step.
] + [('E1M5', 'sector+', s, f, d) for s in [205] + list(range(210, 223)) for f, d in (('floor', 72), ('ceil', 72))] + [
    # E1M9: two pools 32 deep (one leads to a room up a 32-unit step) become 24
    # deep, and a pit 120 deep with a 56-high passage at its top becomes a lift.
    ('E1M9', 'sector', 33, 'floor', -24),
    ('E1M9', 'sector', 55, 'floor', -24),
    ('E1M9', 'sector', 26, 'special', 4),
    # E1M11: a hole 112 deep in a platform becomes a lift; a pit 72 deep
    # becomes 24 deep.
    ('E1M11', 'sector', 23, 'special', 4),
    ('E1M11', 'sector', 89, 'floor', -24),
]


def apply_fixes(m, fixes):
    for name, kind, idx, field, value in fixes:
        if name == m.name:
            if kind == 'sector+':       # relative change
                m.sectors[idx][field] += value
            else:
                (m.lines if kind == 'line' else m.sectors)[idx][field] = value


def lowest_ceil_around(m, s):
    n = [m.sectors[o]['ceil'] for o in m.neighbours(s)]
    return min(n) if n else m.sectors[s]['ceil']


def lowest_floor_around(m, s):
    return min([m.sectors[o]['floor'] for o in m.neighbours(s)] + [m.sectors[s]['floor']])


def highest_floor_around(m, s):
    n = [m.sectors[o]['floor'] for o in m.neighbours(s)]
    return max(n) if n else m.sectors[s]['floor']


def next_highest_floor(m, s):
    h = m.sectors[s]['floor']
    n = [m.sectors[o]['floor'] for o in m.neighbours(s) if m.sectors[o]['floor'] > h]
    return min(n) if n else h


def stair_chain(m, s):
    """The sectors 0.5's EV_BuildStairs raises from s, with their new heights."""
    tex = m.sectors[s]['ftex']
    h = m.sectors[s]['floor'] + 8
    out = [(s, h)]
    seen = {s}
    cur = s
    while True:
        nxt = None
        for li in m.sectors[cur]['lines']:
            l = m.lines[li]
            if l['flags'] & ML_TWOSIDED and l['sec'][0] == cur:
                o = l['sec'][1]
                if m.sectors[o]['ftex'] != tex:
                    break
                if o not in seen:
                    nxt = o
                    break
        if nxt is None:
            return out
        h += 8
        out.append((nxt, h))
        seen.add(nxt)
        cur = nxt


def audit(m, verbose=False):
    ns = len(m.sectors)
    flo = [s['floor'] for s in m.sectors]
    fhi = flo[:]
    clo = [s['ceil'] for s in m.sectors]
    chi = clo[:]
    notes = []

    starts = [t for t in m.things if t[3] == 1]
    if not starts:
        return ['no player 1 start']
    start = starts[0][5]

    def widen_floor(s, h):
        changed = False
        if h < flo[s]:
            flo[s] = h; changed = True
        if h > fhi[s]:
            fhi[s] = h; changed = True
        return changed

    def widen_ceil(s, h):
        changed = False
        if h > chi[s]:
            chi[s] = h; changed = True
        if h < clo[s]:
            clo[s] = h; changed = True
        return changed

    # perpetual plats (sector special 4) move from the start
    for k, s in enumerate(m.sectors):
        if s['special'] == 4:
            widen_floor(k, lowest_floor_around(m, k))
            widen_floor(k, highest_floor_around(m, k))

    def passable(a, b, l):
        if l['flags'] & ML_BLOCKING or not l['flags'] & ML_TWOSIDED:
            return False
        lo = max(flo[a], flo[b] - STEP)
        hi = min(fhi[a], chi[b] - GAP)
        return lo <= hi

    def walk():
        seen = {start}
        todo = [start]
        while todo:
            a = todo.pop()
            for li in m.sectors[a]['lines']:
                l = m.lines[li]
                if not l['flags'] & ML_TWOSIDED:
                    continue
                b = l['sec'][1] if l['sec'][0] == a else l['sec'][0]
                if b not in seen and passable(a, b, l):
                    seen.add(b)
                    todo.append(b)
        return seen

    def effect(l, side_sector):
        sp, ch = l['special'], False
        if sp in MANUAL:
            if l['sec'][1] >= 0:
                d = l['sec'][1]
                ch |= widen_ceil(d, lowest_ceil_around(m, d) - 4)
            return ch
        for t in m.tagged(l['tag']):
            if sp in (2, 4, 16, 29, 103):
                ch |= widen_ceil(t, lowest_ceil_around(m, t) - 4)
            elif sp == 3:
                ch |= widen_ceil(t, flo[t])
            elif sp == 101 and LIFT101:
                ch |= widen_floor(t, lowest_floor_around(m, t))
                ch |= widen_floor(t, min(highest_floor_around(m, t), m.sectors[t]['ceil'] - 56))
            elif sp in (5, 101):
                ch |= widen_floor(t, min(lowest_ceil_around(m, t), m.sectors[t]['ceil']))
            elif sp in (19, 102):
                ch |= widen_floor(t, highest_floor_around(m, t))
            elif sp in (18, 20, 22):
                ch |= widen_floor(t, next_highest_floor(m, t))
            elif sp in (14, 15):
                ch |= widen_floor(t, m.sectors[t]['floor'] + (32 if sp == 14 else 24))
            elif sp in (10, 21):
                ch |= widen_floor(t, lowest_floor_around(m, t))
            elif sp == 7:
                for s2, h in stair_chain(m, t):
                    ch |= widen_floor(s2, h)
        return ch

    used = set()
    while True:
        reach = walk()
        changed = False
        for li, l in enumerate(m.lines):
            sp = l['special']
            if not sp:
                continue
            if sp in CROSS:
                ok = l['sec'][0] in reach or (l['sec'][1] >= 0 and l['sec'][1] in reach)
            elif sp in USE:
                ok = l['sec'][0] in reach      # only from side 0 (P_PlayerUseSpecialLine)
            else:
                ok = False
            if ok:
                used.add(li)
                changed |= effect(l, l['sec'][0])
        if not changed:
            break

    # --- report ---
    # traps: reachable sectors from which the start can't be reached again
    back = {start}
    todo = [start]
    while todo:
        b = todo.pop()
        for li in m.sectors[b]['lines']:
            l = m.lines[li]
            if not l['flags'] & ML_TWOSIDED:
                continue
            a = l['sec'][1] if l['sec'][0] == b else l['sec'][0]
            if a in reach and a not in back and passable(a, b, l):
                back.add(a)
                todo.append(a)
    traps = sorted(reach - back)
    m.traps = set(traps)
    if traps:
        notes.append('no way back from sectors %s' % traps)
        exits = []
        for li, l in enumerate(m.lines):
            a, b = l['sec']
            if b < 0 or not l['flags'] & ML_TWOSIDED:
                continue
            for x, y in ((a, b), (b, a)):
                if x in reach and x not in back and y in back:
                    why = 'blocking flag' if l['flags'] & ML_BLOCKING else \
                        'step %d' % (flo[y] - fhi[x]) if flo[y] - fhi[x] > STEP else \
                        'gap %d' % (chi[y] - max(fhi[x], flo[y]))
                    exits.append('%d(%d->%d %s)' % (li, x, y, why))
        notes.append('  ways out: ' + (', '.join(exits[:12]) or 'none') + (' ...' if len(exits) > 12 else ''))
    for li, l in enumerate(m.lines):
        sp = l['special']
        if sp and sp not in CROSS and sp not in USE:
            notes.append('line %d: special %d is not handled by this engine' % (li, sp))
        elif sp and sp not in MANUAL and sp not in (11, 1000) and sp in (set(CROSS) | set(USE)) \
                and sp not in (12, 13, 17, 104) and not m.tagged(l['tag']):
            notes.append('line %d: special %d (%s) has tag %d, which no sector has'
                         % (li, sp, CROSS.get(sp) or USE.get(sp), l['tag']))
        elif sp in USE and sp not in (11,) and li not in used and l['sec'][1] >= 0 \
                and l['sec'][1] in reach and l['sec'][0] not in reach:
            notes.append('line %d: switch %d (%s) faces away from the reachable side'
                         % (li, sp, USE[sp]))
        elif sp and li not in used:
            notes.append('line %d: special %d (%s) cannot be reached'
                         % (li, sp, CROSS.get(sp) or USE.get(sp, '?')))

    # tall steps between a reachable sector and one that is not
    for li, l in enumerate(m.lines):
        if not l['flags'] & ML_TWOSIDED or l['flags'] & ML_BLOCKING:
            continue
        a, b = l['sec']
        for x, y in ((a, b), (b, a)):
            if x in reach and y not in reach:
                step = flo[y] - fhi[x]
                gap = chi[y] - fhi[x]
                why = []
                if step > STEP:
                    why.append('step up %d' % step)
                if chi[y] - max(flo[x], flo[y] - STEP) < GAP:
                    why.append('opening %d' % gap)
                notes.append('line %d: sector %d -> %d blocked (%s)' % (li, x, y, ', '.join(why) or '?'))

    m.reach, m.used, m.flo, m.fhi = reach, used, flo, fhi

    # unreachable areas: unreachable sectors joined by any two-sided line
    comp = {}
    for s0 in range(ns):
        if s0 in reach or s0 in comp:
            continue
        cid = len(set(comp.values()))
        comp[s0] = cid
        todo = [s0]
        while todo:
            a = todo.pop()
            for o in m.neighbours(a):
                if o not in reach and o not in comp:
                    comp[o] = cid
                    todo.append(o)
    areas = defaultdict(lambda: dict(secs=[], things=[], gates=[], specials=[]))
    for s0, c in comp.items():
        areas[c]['secs'].append(s0)
    for t in m.things:
        if t[5] in comp:
            areas[comp[t[5]]]['things'].append(t[3])
    for li, l in enumerate(m.lines):
        a, b = l['sec']
        if b >= 0 and (a in comp) != (b in comp):
            x, y = (b, a) if a in comp else (a, b)
            why = 'blocking flag' if l['flags'] & ML_BLOCKING else \
                'step %d' % (flo[y] - fhi[x]) if flo[y] - fhi[x] > STEP else 'opening %d' % (chi[y] - fhi[x])
            areas[comp[y]]['gates'].append('%d(%s)' % (li, why))
        if l['special'] and li not in used:
            for x in (a, b):
                if x >= 0 and x in comp:
                    areas[comp[x]]['specials'].append('%d:sp%d' % (li, l['special']))
    m.areas = areas
    unreachable_items = []
    for t in m.things:
        if t[5] not in reach and t[5] >= 0:
            unreachable_items.append('%s (type %d) at %d,%d in sector %d'
                                     % (THINGNAMES.get(t[3], 'thing'), t[3], t[0], t[1], t[5]))
    exits = [li for li, l in enumerate(m.lines) if l['special'] in (11, 1000)]
    exit_ok = any(li in used for li in exits)
    arealines = []
    for c, a in sorted(areas.items(), key=lambda kv: -len(kv[1]['things'])):
        if not a['things'] and len(a['secs']) < 3 and not a['specials'] and not verbose:
            continue
        g = sorted(set(a['gates']))
        arealines.append('  area %d: sectors %s; things %s; ways in: %s%s' % (
            c, a['secs'][:12] + (['...'] if len(a['secs']) > 12 else []),
            sorted(a['things']), ', '.join(g[:8]) + (' ...' if len(g) > 8 else ''),
            '; dead specials ' + ', '.join(sorted(set(a['specials']))) if a['specials'] else ''))
    head = '%s: %d/%d sectors reachable, exit %s' % (
        m.name, len(reach), ns, 'reachable' if exit_ok else ('NOT reachable' if exits else 'none'))
    if '--areas' in sys.argv:
        return [head] + [n for n in notes if 'blocked' not in n] + arealines
    return [head] + notes + (['things out of reach: %d' % len(unreachable_items)]
                             + ['  ' + u for u in unreachable_items if verbose or 'start' not in u] if unreachable_items else [])


def draw(m, path):
    from PIL import Image, ImageDraw
    xs = [p[0] for p in m.points]; ys = [p[1] for p in m.points]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    sc = min(1800 / max(1, x1 - x0), 1800 / max(1, y1 - y0))
    W, H = int((x1 - x0) * sc) + 40, int((y1 - y0) * sc) + 40
    im = Image.new('RGB', (W, H), (20, 20, 20))
    d = ImageDraw.Draw(im)
    P = lambda k: (20 + (m.points[k][0] - x0) * sc, H - 20 - (m.points[k][1] - y0) * sc)
    for li, l in enumerate(m.lines):
        a, b = l['sec']
        ra = a in m.reach; rb = b >= 0 and b in m.reach
        if l['special']:
            col = (255, 220, 0) if li in m.used else (255, 0, 255)
        elif not l['flags'] & ML_TWOSIDED:
            col = (120, 200, 120) if ra else (200, 60, 60)
        elif ra != rb:
            col = (255, 255, 255)
        elif a in getattr(m, 'traps', ()) or (b >= 0 and b in getattr(m, 'traps', ())):
            col = (255, 140, 0)
        else:
            col = (60, 110, 60) if ra else (110, 40, 40)
        d.line([P(l['p1']), P(l['p2'])], fill=col, width=3 if col == (255, 255, 255) or l['special'] else 1)
        trap_edge = b >= 0 and (a in getattr(m, 'traps', ())) != (b in getattr(m, 'traps', ()))
        if ra != rb and l['flags'] & ML_TWOSIDED or (l['special'] and li not in m.used) or trap_edge:
            (xa, ya), (xb, yb) = P(l['p1']), P(l['p2'])
            d.text(((xa + xb) / 2 + 3, (ya + yb) / 2), str(li), fill=(255, 255, 255))
    for t in m.things:
        x = 20 + (t[0] - x0) * sc; y = H - 20 - (t[1] - y0) * sc
        c = (0, 200, 255) if t[3] == 1 else (255, 140, 0) if t[5] not in m.reach else (90, 90, 160)
        d.ellipse([x - 3, y - 3, x + 3, y + 3], fill=c)
    im.save(path)


LIFT101 = False
FORMAT = '05'


def use_engine(v):
    """0.4 has far fewer specials (decompiled P_PlayerUseSpecialLine /
    P_PlayerCrossSpecialLine): manual doors, lights and the exit."""
    global FORMAT
    FORMAT = v
    if v == '03':
        # 0.3's maps have no line specials or tags; its engine isn't decoded yet,
        # so this assumes 0.4's step (24) and headroom (48)
        CROSS.clear(); USE.clear(); MANUAL.clear()
    if v == '04':
        CROSS.clear(); CROSS.update({104: 'light', 1000: 'exit'})
        USE.clear(); USE.update({1: 'manual door'})
        MANUAL.clear(); MANUAL.add(1)


def main():
    eng = next((a.split('=', 1)[1] for a in sys.argv if a.startswith('--engine=')), '05')
    use_engine(eng)
    if eng == '04' and '--fixed' in sys.argv:
        # the runtime's switches: 101 starts a perpetual lift, 102 lowers a floor
        global LIFT101
        LIFT101 = True
        USE.update({101: 'lift (runtime)', 102: 'lower floor (runtime)'})
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    verbose = '--verbose' in sys.argv
    pngdir = next((a.split('=', 1)[1] for a in sys.argv if a.startswith('--png=')), None)
    lumps = read_wad(args[0])
    want = set(args[1:])
    for i in maps_in(lumps):
        if want and lumps[i][0] not in want:
            continue
        try:
            m = Map(lumps, i)
            if '--fixed' in sys.argv:
                apply_fixes(m, FIXES04 if eng == '04' else FIXES05)
                for li, how in door_rule(m):
                    print('%s: door rule: line %d %s' % (m.name, li, how))
        except Exception as e:
            print('%s: could not read (%s)' % (lumps[i][0], e))
            continue
        for line in audit(m, verbose):
            print(line)
        if pngdir and hasattr(m, 'reach'):
            draw(m, '%s/%s.png' % (pngdir, m.name))
        print()


if __name__ == '__main__':
    main()
