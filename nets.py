#!/usr/bin/env python3
"""Check a layout for opens and shorts with nets and draw what it found: one page with a picture of the real shapes at every place.

The short way: one command that compiles nets (once), builds the index, checks, and writes the page

    nets.py check LAYOUT --out DIR --metal M1=68/20 --metal M2=69/20 --via V1=68/44:M1:M2 --label 68/5=M1 [what else nets takes]
    nets.py check LAYOUT --out DIR @layers.txt [--net NAME]

  LAYOUT       the layout, an OASIS file
  --out DIR    gets report.txt (what nets printed), found.txt (the same for a program), page.html, notes.json (see --notes below);
               with --net they are report.net.txt, found.net.txt and page.net.html, so the page of the whole layout stays;
               also the index (layout.odb) and the two programs (bin/), which are made again only when their source is newer
  @FILE        take options from FILE, as many per line as you like (a # at the start of a line or after a blank starts a remark):
               the layers of a process go there once
  everything else is handed to nets: --label-depth, --label-skip, --labels, --net, --follow-max, --limit, --jobs ...
               (--label-skip CELL: the text in this cell and in all it places is not taken as names; * = any run of letters.
               For memories, pads, standard cells: the names inside them are theirs, not the chip's.)
  --top NAME   the top cell, when more than one cell is placed by no other (without it the builder picks one and check says which)
  --cc CC      the C compiler (default: $CC, cc, gcc).  --title TEXT, --max-views, --per-finding, --max-causes: as below.
  It prints the answer of nets (PASS / FAIL and the numbers) and where the files are. Exit code: that of nets (0 nothing wrong,
  1 some short or open), 2 when a step could not be done. nets.c must lie next to this file.

Or step by step:

    nets OUT.odb --metal ... --via ... --label ... [--net NAME]... --report FOUND.txt
    nets.py FOUND.txt PAGE.html [--title TEXT] [--notes NOTES.json] [--max-views N] [--per-finding N] [--max-causes N]

FOUND.txt is the file nets writes with --report. PAGE.html is one file with everything inside: it needs no other file and no
network, and opens straight from the disk. Standard library only; runs with Python 3.6.

When the report covers the whole layout (no --net), the page starts with who has what to fix:
  the layout    a picture of the whole layout: every block as a box, and where the findings are (red short, orange open, grey
                those that are about names of cells only); beside it a few sentences on how the findings are spread
  the blocks    a row for every block (a placement of the first cell, from the top down, below which the names spread out), a row
                for what lies between blocks and one for what is above them (first where the top meets a block, then where
                two blocks meet, then the top alone, then the inside of a block), with the number of different things to fix and of
                findings, the place to look at first, and a column "Analysis" that is empty
  what to fix  the findings put together: the same cell with the same two names at the same points is one thing, however often
                the cell is placed. Each has an id that stays the same from run to run, its kind, the blocks it is found in (an open
                that a cell has inside itself is counted in every block the cell is placed in) and
                its cell; kind and block can be ticked in the heads of the table to keep some (clicking a row of the block table
                ticks that block alone).
(A floating label is a text that lies on no shape of its metal: it names nothing.)
A finding is one of four kinds. Short: one placement of a cell has two of its own names on one piece of metal. Open: a name on
separate pieces, each with a text of its own. "One net, several names?": names of different cells on one piece, or two names of
a cell that differ in upper and lower case only; this may be how the chip is meant to be. "Names of a cell": a name on more
pieces than it has texts, that is the same text of a cell placed many times; the name belongs to the cell, not to the chip.
--notes FILE is where the analysis goes: a JSON file {id: {"note": ..., "owner": ..., "status": ...}}, the ids being those of the
table ("block:NAME" for a block). When the file is not there it is written with every id and what it stands for; when it is, its
notes are shown in the column, it is completed with the ids of this run, and ids no longer found are kept and marked.
The column can be written on the page too (the small button in each row); "save notes.json" gives the file to put in its place.

The page is laid out for a desktop screen. On top: the answer and a tile per finding (a small picture and the line to look at first:
a point contact, a crossing with no via, the smallest gap, the via of a chain), so many findings fit on one screen; the buttons
keep one kind. Clicking a tile opens its card under the tiles, clicking again closes it; several can be open.
A card says what is wrong and where, with a picture of each place, side by side:
  an open net   where two of its groups come nearest on a layer (the gap is drawn with its size), where they touch in one point
                only, and where one lies over the other with no via between
  a short       the chain of shapes that joins the two names (asked for with --net), outlined in red
The shapes are the ones in the layout: a slanted shape is drawn slanted. Colour = layer. Shapes of the net in question are
drawn strong, with an outline whose colour says which of its groups they belong to; everything else in the window is pale.
A window more than four times longer than it is high (or the other way round) is stretched to fit (the picture says by how much).
Positions are shown in um; a switch at the top shows layout units instead. Clicking a picture makes it large; then the wheel
zooms and dragging moves it. Without JavaScript the page is complete: every card is there, closed, and opens with a click.

In one finding the --per-finding places to look at first get a picture (4), and at most --max-views pictures are drawn in all (300);
the other places are listed without one, and the page says how many.
Exit code: 0 the page was written; 2 the report could not be read (it is not complete when the check did not finish).
"""
import argparse
import hashlib
import html
import json
import os
import re
import shutil
import subprocess
import sys
import time

LAYER_FILL = ['#3b6fd4', '#e07b2a', '#2f9e6b', '#b0509e', '#c2a21a', '#3aa6c4', '#d4544f', '#7a6bd0', '#6f8f2a', '#c46a9a', '#4f7f7f', '#9a6a3a']
GROUP_LINE = ['#111111', '#d0006f', '#0077aa', '#8a5a00', '#5b2bb5', '#1f7a1f']
VIA_FILL = '#222222'


class Bad(Exception):
    pass


def rowname(o):
    """the row of the block table a finding is counted in: its block, or the two blocks it lies between, or above the blocks"""
    b = o['blocks']
    if o['more_blocks'] or len(b) > 2:
        return 'between 3 or more blocks'
    if len(b) == 1:
        return 'above the blocks' if b[0] == '(top)' else b[0]
    x = sorted(b, key=lambda v: (v == '(top)', v))
    return 'between %s and %s' % (x[0], 'what is above the blocks' if x[1] == '(top)' else x[1])


def rowsof(o):
    """the rows a finding is counted in. An open that one placement of a cell has inside itself is counted in every block its labels are in:
    it is the cell that is open, wherever it is placed; anything else is counted once, in its block or between the blocks it spans"""
    if o['kind'] == 'open' and o['two']:
        return [b for b in o['blocks'] if b != '(top)'] or ['above the blocks']
    return [rowname(o)]


def pl(n, word):
    return '%d %s%s' % (n, word, '' if n == 1 else 's')


def between(row):
    return row.startswith('between ')


# the least number of fields of each kind of record (the kind itself counted)
NEED = {'unit': 2, 'top': 2, 'layer': 6, 'extent': 5, 'short': 3, 'open': 3, 'net': 6, 'float': 5, 'more': 4, 'summary': 4, 'label': 6, 'group': 7, 'gap': 9, 'touch': 5, 'nogap': 3,
        'skip': 4, 'leftout': 4, 'novia': 8, 'moregroups': 2, 'shortwith': 9, 'chain': 6, 'cp': 11, 'chainmore': 2, 'own': 26, 'two': 5, 'blocklevel': 3, 'block': 6, 'view': 5, 'r': 7, 'p': 11, 'viewend': 3, 'noview': 2}


def read_report(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            rows = [ln.rstrip('\n').split('\t') for ln in f if ln.strip()]
    except OSError as e:
        raise Bad('cannot read %s: %s' % (path, e))
    if not rows or rows[0][0] != 'nets-report':
        raise Bad('%s is not a report written by nets --report' % path)
    if rows[0][1:] != ['1']:
        raise Bad('%s is a report of version %s; this script reads version 1' % (path, ' '.join(rows[0][1:])))
    rep = {'unit': 0.0, 'top': '', 'layers': [], 'extent': None, 'findings': [], 'more': None, 'summary': None, 'own': [], 'blocks': []}
    cur = None      # the finding being read
    item = None     # its last line that can carry a picture
    view = None
    try:
        for r in rows[1:]:
            k = r[0]
            if len(r) < NEED.get(k, 1):
                raise ValueError('%d fields, at least %d expected' % (len(r), NEED[k]))
            if k in ('r', 'p', 'chain') and not 0 <= int(r[1]) < len(rep['layers']):
                raise ValueError('layer number %s is not one of the layers' % r[1])
            if view is not None and k not in ('r', 'p', 'viewend'):
                raise ValueError('a window is not closed')
            if k == 'unit':
                rep['unit'] = float(r[1])
            elif k == 'top':
                rep['top'] = r[1]
            elif k == 'layer':
                rep['layers'].append({'name': r[2], 'l': r[3], 'd': r[4], 'via': r[5] == 'via', 'lo': r[6] if len(r) > 6 else '', 'hi': r[7] if len(r) > 7 else ''})
            elif k == 'extent':
                rep['extent'] = [int(v) for v in r[1:5]]
            elif k in ('short', 'open', 'net', 'float'):
                view = None; item = None
                if k == 'short':
                    cur = {'kind': 'short', 'names': r[1:], 'labels': [], 'items': []}
                elif k == 'open':
                    cur = {'kind': 'open', 'name': r[1], 'groups': int(r[2]), 'labels': [], 'items': []}
                elif k == 'net':
                    cur = {'kind': 'net', 'name': r[1], 'nlabel': int(r[2]), 'groups': int(r[3]), 'nfloat': int(r[4]), 'others': r[6:6 + int(r[5])], 'labels': [], 'items': []}
                else:
                    cur = {'kind': 'float', 'name': r[1], 'labels': [{'name': r[1], 'metal': r[2], 'x': int(r[3]), 'y': int(r[4]), 'hit': False}], 'items': []}
                rep['findings'].append(cur)
            elif k == 'more':
                rep['more'] = [int(v) for v in r[1:4]]
            elif k == 'blocklevel':
                rep['blockcell'] = r[2]
            elif k == 'block':
                rep['blocks'].append((r[1], [int(v) for v in r[2:6]]))
            elif k == 'own':
                nb = int(r[24].rstrip('+')); nn = int(r[25 + nb])
                two = None if r[13] == '-' else {'cell': r[13], 'depth': int(r[14]), 'path': r[15], 'a': r[16], 'ax': int(r[17]), 'ay': int(r[18]), 'b': r[19], 'bx': int(r[20]), 'by': int(r[21]), 'x': int(r[22]), 'y': int(r[23])}
                rep['own'].append({'kind': r[1], 'n': int(r[2]), 'groups': int(r[3]), 'ndist': int(r[4]), 'cell': r[5], 'depth': int(r[6]), 'path': r[7], 'lx': int(r[8]), 'ly': int(r[9]), 'x': int(r[10]), 'y': int(r[11]),
                                   'metal': r[12], 'two': two, 'more_blocks': r[24].endswith('+'), 'blocks': r[25:25 + nb], 'nn': nn, 'names': r[26 + nb:]})
                o = rep['own'][-1]; item = o; cur = None
                if o['n'] < 1 or o['groups'] < 1 or o['depth'] < 0 or o['ndist'] < 1 or not 1 <= len(o['names']) <= nn or nb < 1:
                    raise ValueError('an owner record has a number that cannot be')
                if r[1] not in ('short', 'open') or len(r[25:25 + nb]) != nb or not r[26 + nb:]:
                    raise ValueError('an owner record is not whole')
            elif k == 'nolabels':
                rep['nolabels'] = True
            elif k == 'leftout':
                rep.setdefault('leftout', []).append((r[1], int(r[2]), int(r[3])))
            elif k == 'summary':
                rep['summary'] = [int(v) for v in r[1:4]]
            elif k == 'two':
                if not rep['own'] or not rep['own'][-1]['two']:
                    raise ValueError('nothing it belongs to')
                t = rep['own'][-1]['two']; t['x2'] = int(r[1]); t['y2'] = int(r[2]); t['ma'] = r[3]; t['mb'] = r[4]
            elif cur is None and k not in ('view', 'r', 'p', 'viewend', 'noview'):
                raise Bad('a "%s" record before any finding' % k)
            elif k == 'label':
                cur['labels'].append({'name': r[1], 'metal': r[2], 'x': int(r[3]), 'y': int(r[4]), 'hit': r[5] == '1'})
            elif k == 'group':
                item = {'t': 'group', 'part': r[1] == 'more', 'n': int(r[2]), 'metal': r[3], 'x': int(r[4]), 'y': int(r[5]), 'g': int(r[6])}; cur['items'].append(item)
            elif k == 'gap':
                item = {'t': 'gap', 'metal': r[1], 'd': (int(r[2]), int(r[3])), 'a': (int(r[4]), int(r[5])), 'b': (int(r[6]), int(r[7])), 'boxed': r[8] == '1'}; cur['items'].append(item)
            elif k == 'touch':
                item = {'t': 'touch', 'metal': r[1], 'a': (int(r[2]), int(r[3])), 'boxed': r[4] == '1'}; cur['items'].append(item)
            elif k == 'nogap':
                item = {'t': 'nogap', 'metal': r[1], 'reach': int(r[2])}; cur['items'].append(item)
            elif k == 'skip':
                item = {'t': 'skip', 'metal': r[1], 'why': r[2], 'n': int(r[3])}; cur['items'].append(item)
            elif k == 'novia':
                item = {'t': 'novia', 'metal': r[1], 'rel': r[2], 'other': r[3], 'via': r[4], 'n': int(r[5]), 'a': (int(r[6]), int(r[7]))}; cur['items'].append(item)
            elif k == 'moregroups':
                item = {'t': 'moregroups', 'n': int(r[1])}; cur['items'].append(item)
            elif k == 'shortwith':
                item = {'t': 'shortwith', 'other': r[1], 'la': None if r[2] == '-' else (r[2], int(r[3]), int(r[4])), 'lo': None if r[5] == '-' else (r[5], int(r[6]), int(r[7])), 'n': int(r[8]), 'chain': [], 'more': 0}
                cur['items'].append(item)
            elif k == 'chain':
                item['chain'].append({'lay': int(r[1]), 'box': [int(v) for v in r[2:6]], 'pieces': []})
            elif k == 'cp':
                item['chain'][-1]['pieces'].append([int(v) for v in r[3:11]])
            elif k == 'chainmore':
                item['more'] = int(r[1])
            elif k in ('view', 'noview') and item is None:
                raise ValueError('nothing it belongs to')
            elif k == 'view':
                view = {'win': [int(v) for v in r[1:5]], 'shapes': [], 'shown': 0, 'total': 0}; item['view'] = view
            elif k == 'r':
                x0, y0, x1, y1 = (int(v) for v in r[3:7]); view['shapes'].append((int(r[1]), int(r[2]), [x0, y0, x1, y0, x1, y1, x0, y1]))
            elif k == 'p':
                view['shapes'].append((int(r[1]), int(r[2]), [int(v) for v in r[3:11]]))
            elif k == 'viewend':
                view['shown'] = int(r[1]); view['total'] = int(r[2]); view = None
            elif k == 'noview':
                item['noview'] = int(r[1])
            else:
                raise Bad('unknown record "%s"' % k)
    except (IndexError, ValueError, TypeError, KeyError) as e:
        raise Bad('%s is damaged near a "%s" record (%s)' % (path, k, e))
    if view is not None:
        raise Bad('%s ends inside a window: the report is not complete' % path)
    if rep['summary'] is None:
        raise Bad('%s has no summary record: the check did not finish, so the report is not complete' % path)
    if not rep['layers']:
        raise Bad('%s names no layers' % path)
    if rep['own']:      # written for every finding of the whole layout: as many as the summary counts
        got = (sum(1 for o in rep['own'] if o['kind'] == 'short'), sum(1 for o in rep['own'] if o['kind'] == 'open'))
        if got != tuple(rep['summary'][:2]):
            raise Bad('%s is damaged: owner records for %d short and %d open, but the summary counts %d and %d' % ((path,) + got + tuple(rep['summary'][:2])))
    elif any(f['kind'] in ('short', 'open') for f in rep['findings']):
        raise Bad('%s is damaged: it lists findings of the whole layout but has no owner records' % path)
    return rep


def esc(s):
    return html.escape(str(s), quote=True)


class Page:
    def __init__(self, rep, max_views, per=4):
        self.rep = rep; self.unit = rep['unit']; self.max_views = max_views; self.per = per; self.left_out = 0; self.max_causes = 300; self.max_shapes = 1200; self.causes = []; self.ctiles = []; self.ccards = []; self.blockrows = []; self.drawn = 0; self.skipped = 0; self.capped = 0; self.defs = []
        metals = [k for k, l in enumerate(rep['layers']) if not l['via']]
        self.fill = {}
        for n, k in enumerate(metals):
            self.fill[k] = LAYER_FILL[n % len(LAYER_FILL)]
        for k, l in enumerate(rep['layers']):
            if l['via']:
                self.fill[k] = VIA_FILL
        self.order = metals + [k for k, l in enumerate(rep['layers']) if l['via']]      # vias are drawn last: they are small and lie on the metal

    def um(self, v):
        return ('%.4f' % (v / self.unit)).rstrip('0').rstrip('.') if self.unit else '?'

    def pt(self, x, y):
        """a point, written in both units; the page shows one of them (the switch at the top)"""
        if not self.unit:
            return '(%d, %d)' % (x, y)
        return '<span class="u">(%d, %d)</span><span class="m">(%s, %s)</span>' % (x, y, self.um(x), self.um(y))

    def plain(self, v):
        """a distance for the words in a picture: um when the unit is known"""
        return '%s um' % self.um(v) if self.unit else '%d' % v

    def dist(self, v):
        if not self.unit:
            return '%d' % v
        return '<span class="u">%d</span><span class="m">%s um</span>' % (v, self.um(v))

    def picture(self, view, marks, chain=None, labels=(), most=None):
        """marks: ('gap', a, b, text) | ('at', a, text); chain: the shapes of a short; labels: label records to show when inside.
        Returns (the picture, the same small without its words) or (a note, '') when no picture is drawn.
        The shapes are written once, in the list of definitions of the page, and used by both."""
        if self.drawn >= self.max_views:
            self.skipped += 1
            return '<p class="note">no picture: only the first %d are drawn (--max-views)</p>' % self.max_views, ''
        self.drawn += 1; vid = 'v%d' % self.drawn
        x0, y0, x1, y1 = view['win']; w = max(x1 - x0, 1); h = max(y1 - y0, 1)
        if w >= h:
            W = 1000.0; H = max(1000.0 * h / w, 1000.0 / 4)
        else:
            H = 1000.0; W = max(1000.0 * w / h, 1000.0 / 4)
        sx = W / w; sy = H / h
        stretch = ''
        if abs(sx / sy - 1) > 0.02:
            stretch = 'not to scale: %s is drawn %.1f times larger than %s' % (('up', sy / sx, 'across') if sy > sx else ('across', sx / sy, 'up'))

        def X(x):
            return (x - x0) * sx

        def Y(y):
            return (y1 - y) * sy

        def poly(c, cls, extra=''):
            pts = ' '.join('%.1f,%.1f' % (X(c[i]), Y(c[i + 1])) for i in range(0, len(c), 2))
            return '<polygon class="%s" points="%s"%s/>' % (cls, pts, extra)

        def words(cx, cy, text, cls, size):
            """a line of text kept inside the picture: its middle is moved, and it is made smaller when it is wider than the picture"""
            half = len(text) * size * 0.29
            if 2 * half > W - 12:
                size = max(size * (W - 12) / (2 * half), 12.0); half = (W - 12) / 2
            cx = min(max(cx, half + 6), W - half - 6); cy = min(max(cy, size + 2), H - 6)
            return '<text class="%s" x="%.1f" y="%.1f" font-size="%.1f" text-anchor="middle">%s</text>' % (cls, cx, cy, size, esc(text))
        shapes = view['shapes'][:most or self.max_shapes]
        S = ['<rect class="bg" x="0" y="0" width="%.1f" height="%.1f"/>' % (W, H)]; M = []; T = []
        for strong in (0, 1):
            for k in self.order:
                for lay, g, c in shapes:
                    if lay != k or (g != 0) != bool(strong):
                        continue
                    if strong:
                        S.append(poly(c, 'n', ' fill="%s" stroke="%s"' % (self.fill[k], GROUP_LINE[(g - 1) % len(GROUP_LINE)])))
                    else:
                        S.append(poly(c, 'o', ' fill="%s"' % self.fill[k]))
        for s in chain or ():
            b = s['box']
            for c in (s['pieces'] or [[b[0], b[1], b[2], b[1], b[2], b[3], b[0], b[3]]]):
                S.append(poly(c, 'chain'))
        for m in marks:
            if m[0] == 'gap':
                a, b = m[1], m[2]
                M.append('<line class="gap" x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f"/>' % (X(a[0]), Y(a[1]), X(b[0]), Y(b[1])))
                for p in (a, b):
                    M.append('<circle class="dot" cx="%.1f" cy="%.1f" r="9"/>' % (X(p[0]), Y(p[1])))
                T.append(words((X(a[0]) + X(b[0])) / 2, (Y(a[1]) + Y(b[1])) / 2 - 18, m[3], 'lab', 34))
            elif x0 <= m[1][0] <= x1 and y0 <= m[1][1] <= y1:
                a = m[1]; cx = X(a[0]); cy = Y(a[1])
                M.append('<circle class="ring" cx="%.1f" cy="%.1f" r="24"/><circle class="dot" cx="%.1f" cy="%.1f" r="7"/>' % (cx, cy, cx, cy))
                T.append(words(cx, cy - 34, m[2], 'lab', 34))
        for l in labels:
            if x0 <= l['x'] <= x1 and y0 <= l['y'] <= y1:
                cx = X(l['x']); cy = Y(l['y'])
                M.append('<path class="cross" d="M%.1f %.1fh28M%.1f %.1fv28"/>' % (cx - 14, cy, cx, cy - 14))
                T.append(words(cx + 14 + len(l['name']) * 8, cy + 36, l['name'], 'name', 28))
        self.defs.append('<g id="%ss">%s</g><g id="%sm">%s</g><g id="%st">%s</g>' % (vid, ''.join(S), vid, ''.join(M), vid, ''.join(T)))
        box = 'viewBox="0 0 %.1f %.1f"' % (W, H)
        cap = ['window <span class="u">(%d, %d) to (%d, %d)</span><span class="m">(%s, %s) to (%s, %s) um</span>' % (x0, y0, x1, y1, self.um(x0), self.um(y0), self.um(x1), self.um(y1)) if self.unit else 'window (%d, %d) to (%d, %d)' % (x0, y0, x1, y1)]
        if stretch:
            cap.append(stretch)
        if view['total'] > len(shapes):
            cap.append('<b>%d of the %d shapes in this window are drawn</b> (the shapes of the net first)' % (len(shapes), view['total']))
        else:
            cap.append('%d shape%s' % (view['total'], '' if view['total'] == 1 else 's'))
        big = ('<div class="pic"><svg class="big" %s style="max-width:%dpx;max-height:%dpx" data-x0="%d" data-y1="%d" data-sx="%r" data-sy="%r" role="img" aria-label="layout shapes around the place">'
               '<use href="#%ss"/><use href="#%sm"/><use href="#%st"/></svg><p class="cap">%s</p><p class="pos" aria-live="off"></p></div>') % (box, int(W * 0.46), int(H * 0.46), x0, y1, sx, sy, vid, vid, vid, '; '.join(cap))
        small = '<svg class="th" %s aria-hidden="true"><use href="#%ss"/><use href="#%sm"/></svg>' % (box, vid, vid)
        return big, small

    def items(self, f):
        """the lines of a finding. Returns (html, [(rank, one line for the overview, small picture)]): the lowest rank is the line to look at first"""
        out = []; heads = []; labels = f['labels']; name = f.get('name', ''); group = ''
        for it in f['items']:
            t = it['t']; pic = small = ''; rank = None; line = ''; draw = None
            if t == 'group':
                group = '<h3>Group %d: %s%d shape%s, one on %s at %s</h3>' % (it['g'], 'more than ' if it['part'] else '', it['n'], '' if it['n'] == 1 else 's', esc(it['metal']), self.pt(it['x'], it['y']))
                out.append(group)
                continue
            if t == 'gap':
                d = it['d']; parts = [p for p in ('%s across' % self.dist(d[0]) if d[0] else '', '%s up' % self.dist(d[1]) if d[1] else '') if p]
                txt = '<b>%s</b>: nearest other group is %s away, between %s and %s%s' % (esc(it['metal']), ' and '.join(parts), self.pt(*it['a']), self.pt(*it['b']), ' (a slanted piece measured by its box)' if it['boxed'] else '')
                short = ' and '.join(p for p in ('%s across' % self.plain(d[0]) if d[0] else '', '%s up' % self.plain(d[1]) if d[1] else '') if p)
                rank = 2 + max(d) / (max(d) + 1.0); line = '%s gap %s at %s' % (esc(it['metal']), ' and '.join(parts), self.pt(*it['a']))
                if 'view' in it:
                    draw = (it['view'], [('gap', it['a'], it['b'], 'gap ' + short)], None, labels)
            elif t == 'touch':
                txt = '<b>%s</b>: %s at %s' % (esc(it['metal']), 'the boxes of slanted pieces of this and another group meet (the metal itself may be apart)' if it['boxed'] else 'touches another group in one point only', self.pt(*it['a']))
                rank = 0; line = '%s %s at %s' % (esc(it['metal']), 'boxes of slanted pieces meet' if it['boxed'] else 'touches in one point only', self.pt(*it['a']))
                if 'view' in it:
                    draw = (it['view'], [('at', it['a'], 'one point')], None, labels)
            elif t == 'nogap':
                txt = '<b>%s</b>: no other group of %s within %s' % (esc(it['metal']), esc(name), self.dist(it['reach']))
                rank = 4; line = 'no other group within %s on %s' % (self.dist(it['reach']), esc(it['metal']))
            elif t == 'skip':
                txt = '<b>%s</b>: not searched (%d shapes %s)' % (esc(it['metal']), it['n'], 'on this layer' if it['why'] == 'layer' else 'of the group on this layer')
            elif t == 'novia':
                txt = '<b>%s %s %s</b> of another group with no %s between: %d place%s, the first at %s' % (esc(it['metal']), esc(it['rel']), esc(it['other']), esc(it['via']), it['n'], '' if it['n'] == 1 else 's', self.pt(*it['a']))
                rank = 1; line = '%s %s %s, no %s: %d place%s, first at %s' % (esc(it['metal']), esc(it['rel']), esc(it['other']), esc(it['via']), it['n'], '' if it['n'] == 1 else 's', self.pt(*it['a']))
                if 'view' in it:
                    draw = (it['view'], [('at', it['a'], 'no ' + it['via'])], None, labels)
            elif t == 'moregroups':
                txt = '%d more group%s of %s not searched from' % (it['n'], '' if it['n'] == 1 else 's', esc(name))
            elif t == 'shortwith':
                if not it['n']:
                    txt = '<b>Short with %s</b>: the way is not traced (the net is too large to follow; run nets with --follow-max N)' % esc(it['other'])
                    rank = -1; line = 'short with %s, way not traced' % esc(it['other'])
                else:
                    la = it['la']; lo = it['lo']; lay = self.rep['layers']
                    txt = '<b>Short with %s</b>: %s%s has a label on %s at %s. The join is on this chain of %d shape%s (outlined in red), %s side first:' % (
                        esc(it['other']), ('%s has a label on %s at %s; ' % (esc(name), esc(la[0]), self.pt(la[1], la[2]))) if la else '', esc(it['other']), esc(lo[0]), self.pt(lo[1], lo[2]), it['n'], '' if it['n'] == 1 else 's', esc(name))
                    rows = ''.join('<li>%s %s to %s</li>' % (esc(lay[s['lay']]['name']), self.pt(s['box'][0], s['box'][1]), self.pt(s['box'][2], s['box'][3])) for s in it['chain'][:30])
                    if len(it['chain']) > 30 or it['more']:
                        rows += '<li>... %d more</li>' % (len(it['chain']) - min(len(it['chain']), 30) + it['more'])
                    txt += '<ol class="chain">%s</ol>' % rows
                    if it['n'] == 1:
                        txt += '<p class="note">This one shape carries labels of both names, or sits where their metal is one and the same: it cannot be narrowed down further.</p>'
                    via = [s for s in it['chain'] if lay[s['lay']]['via']]; key = via[0] if via else it['chain'][0]
                    rank = -1; line = 'short with %s: chain of %d, %s at %s' % (esc(it['other']), it['n'], esc(lay[key['lay']]['name']), self.pt(key['box'][0], key['box'][1]))
                    marks = []
                    if la:
                        marks.append(('at', (la[1], la[2]), name))
                    marks.append(('at', (lo[1], lo[2]), it['other']))
                    if 'view' in it:
                        draw = (it['view'], marks, it['chain'], ())
            else:
                continue
            if 'noview' in it:
                self.capped += 1; pic = '<p class="note">no picture: nets writes at most %d windows per run</p>' % it['noview']
            out.append([txt, pic, rank, line, draw])
        # the pictures go to the places to look at first, self.per of them in a finding
        want = sorted((k for k, o in enumerate(out) if not isinstance(o, str) and o[4]), key=lambda k: (out[k][2], k)); small = {}
        for n, k in enumerate(want):
            if n < self.per:
                out[k][1], small[k] = self.picture(*out[k][4][:2], chain=out[k][4][2], labels=out[k][4][3])
            else:
                self.left_out += 1; out[k][1] = '<p class="note">no picture: the %d places of a finding to look at first get one (--per-finding)</p>' % self.per
        for k, o in enumerate(out):
            if not isinstance(o, str) and o[2] is not None:
                heads.append((o[2], o[3], small.get(k, '')))
        return ''.join(o if isinstance(o, str) else '<div class="item"><p>%s</p>%s</div>' % (o[0], o[1]) for o in out), heads

    def summary(self, notes):
        """the owners: who has what to fix. Returns (html, {finding number: its row in the table}, the list of things to fix)"""
        own = self.rep['own']
        if not own:
            return '', {}, []
        causes = {}; order = []; rows = {}; roworder = []; of = {}; nth = {'short': 0, 'open': 0}; number = {}; cls_of = {}
        n = 0
        for f in self.rep['findings']:       # the findings of the page are the first of each kind, in the order of the owner records
            n += 1
            if f['kind'] in ('short', 'open'):
                number[(f['kind'], nth[f['kind']])] = n; nth[f['kind']] += 1
        seen = {'short': 0, 'open': 0}
        for o in own:
            b = o['blocks']
            rws = rowsof(o); row = rws[0]
            two = o['two']
            if o['kind'] == 'open':
                # one placement of a cell has the name on two pieces: an open of that cell. Else, more separate pieces than texts is the same
                # text of a cell placed many times: the name belongs to the cell, not to the chip. A name is one finding, so it is one line.
                cls = 'open' if two or o['ndist'] >= o['groups'] else 'local'
                key = ('open', '', 0, 0, 0, 0, (o['names'][0],))
            elif two and two['a'].lower() == two['b'].lower():
                # the two names of the cell differ in upper and lower case only: one net written two ways
                cls = 'alias'; key = ('alias', two['cell'], two['ax'], two['ay'], two['bx'], two['by'], (two['a'], two['b']))
            elif two:
                # one placement of a cell has two of its names on this piece: that cell is where to look, and the same in every placement of it is one thing
                cls = 'short'; key = ('short', two['cell'], two['ax'], two['ay'], two['bx'], two['by'], (two['a'], two['b']))
            else:
                # every name comes from another cell: it may be one net seen from several cells
                cls = 'alias'; key = ('alias', '', 0, 0, 0, 0, tuple(o['names']) + (str(o['nn']),))
            cls_of[id(o)] = cls
            c = causes.get(key)
            if c is None:
                cid = hashlib.md5('\t'.join(str(v) for v in key[:6] + key[6]).encode('utf-8')).hexdigest()[:8]
                c = causes[key] = {'id': cid, 'kind': o['kind'], 'cls': cls, 'cell': two['cell'] if two else o['cell'], 'depth': two['depth'] if two else o['depth'], 'case': bool(two) and cls == 'alias',
                                   'names': [two['a'], two['b']] if two and o['kind'] == 'short' else o['names'], 'nn': 2 if two and o['kind'] == 'short' else o['nn'], 'count': 0, 'rows': {}, 'ex': o, 'labels': 0, 'groups': 0, 'num': None}
                order.append(c)
            if 'view' in o and 'vo' not in c:
                c['vo'] = o
            c['count'] += 1; c['labels'] = max(c['labels'], o['n']); c['groups'] = max(c['groups'], o['groups'])
            c.setdefault('touch', set()).update(b for b in o['blocks'] if b != '(top)')
            num = number.get((o['kind'], seen[o['kind']])); seen[o['kind']] += 1
            if num is not None:
                of[num] = row
                if c['num'] is None:
                    c['num'] = num
            for row in rws:
                c['rows'][row] = c['rows'].get(row, 0) + 1
                r = rows.get(row)
                if r is None:
                    r = rows[row] = {'short': [0, set()], 'open': [0, set()], 'local': [0, set()], 'alias': [0, set()], 'best': None}; roworder.append(row)
                r[cls][0] += 1; r[cls][1].add(c['id'])
                if cls in ('short', 'open') and (r['best'] is None or (c['kind'] == 'short', o['n']) > (r['best'][0]['kind'] == 'short', r['best'][1]['n'])):
                    r['best'] = (c, o)
        # where to look first: where the top meets a block, then where two blocks meet, then the top alone, then the inside of a block
        byn = lambda x: ('what is above the blocks' not in x, -(len(rows[x]['short'][1]) + len(rows[x]['open'][1])), -(rows[x]['short'][0] + rows[x]['open'][0]), -rows[x]['local'][0], x)
        fixed = sorted((x for x in roworder if between(x)), key=byn) + [x for x in ('above the blocks',) if x in rows]       # where to look first: what lies between blocks, then what is above them, then the blocks
        rest = sorted((x for x in roworder if x not in fixed), key=lambda x: (-(len(rows[x]['short'][1]) + len(rows[x]['open'][1])), -(rows[x]['short'][0] + rows[x]['open'][0]), -rows[x]['local'][0], x))
        def note(key):
            v = notes.get(key) or {}
            tx = lambda x: '' if x is None else x if isinstance(x, str) else str(x)
            txt = ''.join('<i class="%s">%s</i> ' % (c, esc(tx(v[k]))) for k, c in (('status', 'st'), ('owner', 'ow')) if tx(v.get(k)))
            return '%s%s' % (txt, esc(tx(v.get('note'))))
        def cnt(v):
            return '<td class="num">%s</td>' % ('%d <span class="of">in %d</span>' % (len(v[1]), v[0]) if v[0] else '')
        def where(co):
            c, o = co; x, y = (o['two']['x'], o['two']['y']) if o['two'] else (o['x'], o['y'])
            metal = (o['two'].get('ma', '') if o['two'] else o['metal'])
            return '%s in %s, %sat %s' % (esc(' + '.join(c['names'][:3]) + (' ...' if c['nn'] > 3 else '')), esc(c['cell']), esc(metal) + ' ' if metal else '', self.pt(x, y))
        body = []
        # the table shows 8 rows of what lies between blocks, what is above them, and 12 blocks; the rest opens with a click. At most 300 rows are written:
        # 100 between and 200 others, those with the most to fix
        btw = [x for x in fixed if between(x)]; oth = [x for x in fixed if not between(x)] + rest; listed = btw[:100] + oth[:200]
        for row in listed:
            r = rows[row]; best = r['best']; extra = (btw.index(row) >= 8) if between(row) else (row in rest and rest.index(row) >= 12)
            body.append('<tr class="blk%s" data-b="%s"><td class="bn">%s</td>%s%s%s%s<td>%s</td><td class="an" data-id="%s">%s</td></tr>' % (
                ' extra' if extra else '', esc(row), esc(row), cnt(r['short']), cnt(r['open']), cnt(r['alias']), cnt(r['local']), where(best) if best else '', esc('block:' + row), note('block:' + row)))
        hidden = sum(1 for x in body if x.startswith('<tr class="blk extra"')); cut = len(fixed + rest) - len(listed)
        more = '<p class="note morerows">%d more rows are in the table (%d of them between blocks); <a href="#" id="allrows">show them</a>%s</p>' % (
            hidden, max(len(btw[:100]) - 8, 0), ' (%d rows with less to fix are left out)' % cut if cut else '') if hidden or cut else ''
        self.blockrows = listed
        t1 = ('<table class="sumt"><thead><tr><th>Block (a placement of %s), or between which</th><th title="one placement of a cell has two of its names on one piece of metal. Counted: different things to fix (the same cell, points and names), in how many findings">Short</th>'
              '<th title="a name on separate pieces, each with a text of its own">Open</th><th title="names of different cells on one piece of metal: this may be one net seen from several cells, each calling it by its own name">One net, several names?</th>'
              '<th title="a name on more separate pieces than it has texts is the same text of a cell placed many times: it belongs to the cell, not to the chip. Opens of such a name are counted here and not as open">Names of a cell</th><th>Look first</th><th>Analysis</th></tr></thead><tbody>%s</tbody></table>%s' % (esc(self.rep.get('blockcell') or 'the top cell'), ''.join(body), more))
        pri = lambda c: 0 if any('what is above the blocks' in x for x in c['rows']) else 1 if any(between(x) for x in c['rows']) else 2 if 'above the blocks' in c['rows'] else 3
        # among opens the name on the fewest pieces first: a net cut in two is more likely a break than a name used in many places
        rank = sorted(order, key=lambda c: (['short', 'open', 'alias', 'local'].index(c['cls']), pri(c), c['groups'] if c['kind'] == 'open' else 0, -c['count'], -c['labels'], c['id']))
        self.causes = rank
        crow = []; self.ctiles = []; self.ccards = []
        for k, c in enumerate(rank[:self.max_causes]):
            o = c['ex']; kinds = sorted(c['rows'], key=lambda x: (0 if 'what is above the blocks' in x else 1 if between(x) else 2 if x == 'above the blocks' else 3, -c['rows'][x], x))
            what = {'short': '<span class="tag short">SHORT</span>', 'open': '<span class="tag open">OPEN</span>', 'alias': '<span class="tag float">SEVERAL NAMES</span>', 'local': '<span class="tag float">NAME OF A CELL</span>'}[c['cls']]
            blk = ''.join('<span class="bk">%s%s</span>' % (esc(x), ' <span class="of">%d</span>' % c['rows'][x] if len(kinds) > 1 else '') for x in kinds[:3]) + (' <span class="of">and %d more</span>' % (len(kinds) - 3) if len(kinds) > 3 else '')
            cell = esc(c['cell']) if c['cls'] in ('short', 'open') else esc(c['ex']['two']['cell']) + ' <span class="of">upper and lower case</span>' if c.get('case') else '<span class="of">several</span>'
            names = esc(' + '.join(c['names']) + (' and %d more' % (c['nn'] - len(c['names'])) if c['nn'] > len(c['names']) else ''))
            src = c.get('vo') or o; metal = src['two'].get('ma', '') if src['two'] else src['metal']
            at = '%s%s' % (esc(metal) + ' ' if metal else '', self.pt(*((src['two']['x'], src['two']['y']) if src['two'] else (src['x'], src['y']))))
            # its card: the two labels with the shapes around them when the report has them, else the card of the finding, else words only
            vo = c.get('vo'); small = ''; target = 'c' + c['id']; body = []
            if vo:
                t = vo['two']; pic, small = self.picture(vo['view'], [('at', (t['x'], t['y']), t['a']), ('at', (t['x2'], t['y2']), t['b'])], most=400)
                body.append('<div class="item"><p>In cell <b>%s</b>, %s at %s and %s at %s of the cell are %s. Shown: the placement %s, where they are at %s and %s.</p>%s</div>' % (
                    esc(t['cell']), esc(t['a']), self.pt(t['ax'], t['ay']), esc(t['b']), self.pt(t['bx'], t['by']), 'on one piece of metal' if c['kind'] == 'short' else 'on two separate pieces',
                    esc(t['path']), self.pt(t['x'], t['y']), self.pt(t['x2'], t['y2']), pic))
            elif c['num']:
                target = 'f%d' % c['num']
            if target[0] == 'c':
                body.insert(0, '<p>%d finding%s; %s. An example: %s, in %s.%s</p>' % (c['count'], '' if c['count'] == 1 else 's', ', '.join('%s %d' % (esc(x), c['rows'][x]) for x in kinds[:6]) + (' and %d more' % (len(kinds) - 6) if len(kinds) > 6 else ''), at, esc(o['path']),
                                                                             ' More about it: <a href="#f%d" class="go">the card of the finding</a>.' % c['num'] if c['num'] else ''))
                self.ccards.append('<details class="card" id="%s" data-k="%s"><summary><h2>%s %s%s</h2><span class="sum">%d finding%s</span></summary><div class="body">%s</div></details>' % (
                    target, c['cls'], what, names, ' in %s' % cell if c['cls'] in ('short', 'open') or c.get('case') else '', c['count'], '' if c['count'] == 1 else 's', ''.join(body)))
            c['target'] = target; c['at'] = at; c['xy'] = (src['two']['x'], src['two']['y']) if src['two'] else (src['x'], src['y'])
            self.ctiles.append('<a class="tile%s" href="#%s" data-k="%s" data-b="%s" title="%s">%s<span class="tx"><b>%s %s</b><span class="ln">%s%s</span><span class="ln">%d finding%s, %s%s</span></span></a>' % (
                ' xr' if k >= 40 else '', target, c['cls'], esc('\x1f'.join(kinds + sorted(x for x in c.get('touch', ()) if x not in kinds))), esc(c['id']), '<span class="thumb">%s</span>' % small if small else '', what, names, cell, '', c['count'], '' if c['count'] == 1 else 's', esc(kinds[0]), ' and %d more' % (len(kinds) - 1) if len(kinds) > 1 else ''))
            crow.append('<tr%s data-k="%s" data-b="%s"><td class="id">%s</td><td>%s</td><td>%s</td><td>%s%s</td><td>%s</td><td class="num">%d</td><td>%s <a href="#%s" class="go">card</a></td><td class="an" data-id="%s">%s</td></tr>' % (
                ' class="xr"' if k >= 20 else '', c['cls'], esc('\x1f'.join(kinds + sorted(x for x in c.get('touch', ()) if x not in kinds))), c['id'], what, blk, cell, ' <span class="of">top cell</span>' if not c['depth'] and c['cls'] in ('short', 'open') else '', names, c['count'], at, target, c['id'], note(c['id'])))
        left = len(rank) - len(crow)
        t2 = ('<details class="causes" open><summary>What to fix: %s and %s, out of %s (the same cell, points and names in many placements is one)</summary>'
              '<p class="note fcount" id="fcount"></p><table class="sumt" id="mend"><thead><tr><th>id</th><th class="fh" data-f="k">kind</th><th class="fh" data-f="b">block</th><th>cell</th><th>names</th><th>findings</th><th>an example</th><th>Analysis</th></tr></thead><tbody>%s</tbody></table>%s</details>' % (
                  pl(sum(1 for c in rank if c['cls'] == 'short'), 'different short'), pl(sum(1 for c in rank if c['cls'] == 'open'), 'different open'), pl(len(own), 'finding'), ''.join(crow), ('<p class="note morerows" id="morem">%d more are in the table; <a href="#" id="allmend">show them</a></p>' % (len(crow) - 20) if len(crow) > 20 else '') + ('<p class="note">%d more are not listed (--max-causes N lists more)</p>' % left if left else '')))
        return self.overview(rows, rank, cls_of) + t1 + t2, of, rank

    def overview(self, rows, rank, cls_of):
        """the whole layout with its blocks and where the findings are, and a few sentences about how they are spread"""
        rep = self.rep; own = rep['own']; ext = rep['extent']
        tot = {'short': 0, 'open': 0, 'alias': 0, 'local': 0}
        for c in rank:
            tot[c['cls']] += c['count']
        ns, no = rep['summary'][:2]; things = {'short': sum(1 for c in rank if c['cls'] == 'short'), 'open': sum(1 for c in rank if c['cls'] == 'open')}
        say = []
        soft_s = ns - tot['short']
        nfl = rep['summary'][2] if len(rep['summary']) > 2 else 0
        first = '<b>To fix: %s and %s%s.</b>' % (pl(things['short'], 'short'), pl(things['open'], 'open'), ', and %s (a text on no metal)' % pl(nfl, 'floating label') if nfl else '')
        if not things['short'] and not things['open']:
            first = '<b>No short and no open to fix was found%s.</b>' % ('; %s (a text on no metal) to fix' % pl(nfl, 'floating label') if nfl else '')
        if soft_s:
            first += ' To confirm, not to fix: %s where two names of different cells are on one piece of metal, which is often one net with two names.' % pl(soft_s, 'more short finding' if things['short'] else 'short finding')
        if tot['local']:
            first += ' To pass over: %s about a name that a cell carries in every placement, a name of the cell and not of the chip.' % pl(tot['local'], 'open finding')
        todo = [c for c in rank if c['cls'] in ('short', 'open') and c.get('target')]
        if todo:          # what they are, each a link to its card
            first += '<span class="todo">' + ''.join('<span class="ln"><span class="pn %s">%d</span> <span class="tag %s">%s</span> <a href="#%s" class="go">%s</a> %s%s</span>' % (
                c['cls'], i + 1, c['cls'], c['cls'].upper(), c['target'], esc(' + '.join(c['names'][:2])), c['at'], ', %d findings' % c['count'] if c['count'] > 1 else '') for i, c in enumerate(todo[:6])) + (
                '<span class="ln">and %d more in the table below</span>' % (len(todo) - 6) if len(todo) > 6 else '') + (
                '<span class="ln">%d more are not listed on this page (--max-causes N lists more)</span>' % (things['short'] + things['open'] - len(todo)) if things['short'] + things['open'] > len(todo) else '') + '</span>'
        say.append(first)
        say.append('<b>Short</b> = two names joined on one piece of metal. Of %s, %d: a cell joins two names of its own (<b>%s to fix</b>); %d: the two names come from different cells, or differ in case only (one net, several names?).' % (pl(ns, 'short finding'), tot['short'], pl(things['short'], 'different thing'), soft_s))
        say.append('<b>Open</b> = one name on pieces of metal that do not touch. Of %s, %d: each piece has a text of its own (%d of them inside one placement of a cell); %d: the same text of a cell placed many times (a name of the cell).' % (
            pl(no, 'open finding'), tot['open'], sum(1 for o in own if o['kind'] == 'open' and o['two']), tot['local']))
        bad = [(len(rows[x]['short'][1]) + len(rows[x]['open'][1]), rows[x]['short'][0] + rows[x]['open'][0], x) for x in rows]; bad = sorted((b for b in bad if b[0]), key=lambda b: (0 if 'what is above the blocks' in b[2] else 1 if between(b[2]) else 2 if b[2] == 'above the blocks' else 3, -b[0], -b[1], b[2]))
        allbad = tot['short'] + tot['open']
        if bad and allbad:
            say.append('<b>Where</b>: ' + '; '.join('%s %s in %s (%d%%)' % (esc(x), pl(n, 'thing'), pl(f, 'finding'), min(round(100.0 * f / allbad), 100)) for n, f, x in bad[:4]) + ('; %d more have some' % (len(bad) - 4) if len(bad) > 4 else '') + ('. %d of %d blocks have none.' % (max(len(rep['blocks']) - sum(1 for b in bad if not between(b[2]) and b[2] != 'above the blocks'), 0), len(rep['blocks'])) if rep['blocks'] else '.'))
        rep_ = [c for c in rank if c['cls'] in ('short', 'open') and c['count'] > 1][:3]
        if rep_:
            say.append('<b>Most repeated</b>: ' + '; '.join('%s in cell %s, %d placements' % (esc(' + '.join(c['names'][:2])), esc(c['cell']), c['count']) for c in rep_) + '. Fixing the cell fixes every placement.')
        soft = tot['alias'] + tot['local']
        LAST['hint'] = ''
        if own and soft * 5 >= len(own) * 4:
            LAST['hint'] = '%d%% of the findings are about names of cells, not of the chip: text from every level was taken as a name. Leave out the cells that carry names of their own (--label-skip CELL, * = any run of letters), take the text of the upper levels only (--label-depth N), or give the names in a file (--labels).' % round(100.0 * soft / len(own))
            say.append('<b>%d%% of the findings are about names of cells, not of the chip</b>: text from every level was taken as a name. To check the nets of the chip itself, leave out the cells that carry names of their own, such as memories, pads and standard cells (nets --label-skip CELL; nets OUT.odb --texts lists the cells with the most text), take the text of the upper levels only (--label-depth N), or give the names in a file (--labels).' % round(100.0 * soft / len(own)))
        if not ext or ext[2] <= ext[0] or ext[3] <= ext[1]:
            return '<div class="over"><ul class="say">%s</ul></div>' % ''.join('<li>%s</li>' % x for x in say)
        x0, y0, x1, y1 = ext
        for name, b in rep['blocks']:
            x0 = min(x0, b[0]); y0 = min(y0, b[1]); x1 = max(x1, b[2]); y1 = max(y1, b[3])
        w = x1 - x0; h = y1 - y0; W = 1000.0; H = min(max(W * h / w, 250.0), 1400.0); sx = W / w; sy = H / h
        G = 140; gw = w / float(G); gh = h / float(max(int(G * H / W), 1)); grid = {}
        for o in own:
            x, y = (o['two']['x'], o['two']['y']) if o['two'] else (o['x'], o['y'])
            if not (x0 <= x <= x1 and y0 <= y <= y1):
                continue
            k = (min(int((x - x0) / gw), G - 1), int((y - y0) / gh)); g = grid.setdefault(k, [0, 0, 0]); g[{'short': 0, 'open': 1}.get(cls_of[id(o)], 2)] += 1
        top = max([max(g[0], g[1]) for g in grid.values()] + [1])
        out = ['<svg class="map" viewBox="0 0 %.0f %.0f" role="img" aria-label="the layout: blocks and where the findings are"><rect class="bg" width="%.0f" height="%.0f"/>' % (W, H, W, H)]
        import math
        for (gx, gy), g in sorted(grid.items()):
            cls = 'hs' if g[0] and g[0] >= g[1] else 'ho' if g[1] else 'hn'
            op = 0.22 if cls == 'hn' else 0.35 + 0.65 * math.log(1 + max(g[0], g[1])) / math.log(1 + top)
            out.append('<rect class="%s" x="%.1f" y="%.1f" width="%.1f" height="%.1f" opacity="%.2f"><title>%d short, %d open, %d about names of cells</title></rect>' % (cls, gx * gw * sx, H - (gy + 1) * gh * sy, gw * sx + 0.3, gh * sy + 0.3, op, g[0], g[1], g[2]))
        named = 0
        for name, b in sorted(rep['blocks'], key=lambda nb: -(nb[1][2] - nb[1][0]) * (nb[1][3] - nb[1][1])):
            r = rows.get(name); n = (len(r['short'][1]), len(r['open'][1])) if r else (0, 0)
            bx = (b[0] - x0) * sx; by = (y1 - b[3]) * sy; bw = (b[2] - b[0]) * sx; bh = (b[3] - b[1]) * sy
            out.append('<rect class="mb%s" data-b="%s" x="%.1f" y="%.1f" width="%.1f" height="%.1f"><title>%s: %d things to fix as short, %d as open</title></rect>' % (' has' if n[0] or n[1] else '', esc(name), bx, by, max(bw, 1), max(bh, 1), esc(name), n[0], n[1]))
            short = name.split(' (')[0]
            if named < 24 and bw > 70 and bh > 26 and not short.startswith('@'):
                named += 1; fs = min(22.0, bw / max(len(short), 6) * 1.5)
                out.append('<text class="mt" x="%.1f" y="%.1f" font-size="%.1f">%s</text>' % (bx + 5, by + fs + 3, fs, esc(short)))
                if n[0] or n[1]:
                    out.append('<text class="mn" x="%.1f" y="%.1f" font-size="%.1f">%s</text>' % (bx + 5, by + 2 * fs + 6, fs * 0.85, 'short %d, open %d' % n))
        pins = [c for c in rank if c['cls'] in ('short', 'open') and c.get('target')][:6]          # the same ones, in the same order, as the list beside the picture
        spot = []
        for c in pins:                 # a mark that would lie on an earlier one goes 27 up, or 27 sideways when there is no room above
            px = min(max((c['xy'][0] - x0) * sx, 15.0), W - 15.0); py = min(max((y1 - c['xy'][1]) * sy, 15.0), H - 15.0); left = px > W * 0.55; py0 = py; k = 0
            while any(abs(px - q[0]) < 27 and abs(py - q[1]) < 27 for q in spot) and k < 40:
                k += 1; py -= 27.0
                if py < 15.0:
                    py = py0; px += -27.0 if left else 27.0
            spot.append((px, py, left))
        for i, c in reversed(list(enumerate(pins))):
            px, py, left = spot[i]
            out.append('<a href="#%s" class="go pin %s"><title>%s %s</title><circle cx="%.1f" cy="%.1f" r="13"/><text class="pnum" x="%.1f" y="%.1f">%d</text><text class="plab" x="%.1f" y="%.1f"%s>%s %s</text></a>' % (
                c['target'], c['cls'], c['cls'].upper(), esc(' + '.join(c['names'][:2])), px, py, px, py + 5, i + 1, px - 18 if left else px + 18, py + 5, ' text-anchor="end"' if left else '', c['cls'].upper(), esc(' + '.join(c['names'][:2]))))
        out.append('</svg>')
        key = '<p class="cap">%sEvery block is a box (blue outline: it has something to fix; click it to keep its findings). Red = short, orange = open, the stronger the more; grey = findings about names of cells only. %s</p>' % ('<b>Numbered marks: what to fix</b>, with the numbers of the list beside the picture. A mark is at one text of the thing, not at the bridge or the break itself: click it for the card, which shows that. ' if pins else '', 'Window %s to %s.' % (self.pt(x0, y0), self.pt(x1, y1)))
        return '<div class="over"><div class="mapbox">%s%s</div><ul class="say">%s</ul></div>' % (''.join(out), key, ''.join('<li>%s</li>' % x for x in say))

    def label_table(self, labels, limit=12):
        if not labels:
            return ''
        rows = ''.join('<tr><td>%s</td><td>%s</td><td>%s</td>%s</tr>' % (esc(l['name']), esc(l['metal']), self.pt(l['x'], l['y']), '' if l['hit'] else '<td>not on any shape</td>') for l in labels[:limit])
        more = '<p class="note">%d more labels not listed</p>' % (len(labels) - limit) if len(labels) > limit else ''
        return '<details class="labs"><summary>%d label%s</summary><table><tr><th>label</th><th>on</th><th>at</th></tr>%s</table>%s</details>' % (len(labels), '' if len(labels) == 1 else 's', rows, more)

    def card(self, n, f):
        """returns (the card, its tile in the overview)"""
        k = f['kind']; heads = []
        if k == 'short':
            kinds = 'short'; head = '<span class="tag short">SHORT</span> %s' % ' + '.join(esc(x) for x in f['names'])
            body = '<p>These names are on one piece of connected metal.</p>' + self.label_table(f['labels'])
            body += '<p class="note">For the chain of shapes that joins two of them, with a picture: ask for one of them alone, with --net %s (nets.py check LAYOUT --out DIR ... --net %s writes page.net.html; or nets ... --net %s --report FILE)</p>' % ((esc(f['names'][0]),) * 3)
            line = '%d names on one piece of metal%s' % (len(f['names']), '; a label at %s' % self.pt(f['labels'][0]['x'], f['labels'][0]['y']) if f['labels'] else '')
        elif k == 'open':
            kinds = 'open'; head = '<span class="tag open">OPEN</span> %s: %d separate groups' % (esc(f['name']), f['groups'])
            html_, heads = self.items(f)
            body = self.label_table(f['labels']) + (html_ or '<p class="note">Nearest places are worked out for the first open names only: ask for it alone, with --net %s (nets.py check LAYOUT --out DIR ... --net %s writes page.net.html; or nets ... --net %s --report FILE)</p>' % ((esc(f['name']),) * 3))
            line = '%d separate groups' % f['groups']
        elif k == 'float':
            l = f['labels'][0]
            kinds = 'float'; head = '<span class="tag float">FLOAT</span> %s' % esc(f['name'])
            body = '<p>The label for %s at %s is not on any %s shape.</p>' % (esc(l['metal']), self.pt(l['x'], l['y']), esc(l['metal']))
            line = 'label for %s at %s is on no shape' % (esc(l['metal']), self.pt(l['x'], l['y']))
        else:
            bad = []; kk = []
            if f['others']:
                bad.append('<span class="tag short">SHORT</span>'); kk.append('short')
            if f['groups'] > 1:
                bad.append('<span class="tag open">OPEN</span>'); kk.append('open')
            if not bad:
                bad.append('<span class="tag ok">OK</span>' if f['groups'] else '<span class="tag float">NOT ON ANY SHAPE</span>'); kk.append('ok' if f['groups'] else 'float')
            kinds = ' '.join(kk)
            head = '%s net %s: %d label%s on %d group%s' % (' '.join(bad), esc(f['name']), f['nlabel'], '' if f['nlabel'] == 1 else 's', f['groups'], '' if f['groups'] == 1 else 's')
            if f['others']:
                head += ', short with %s' % ' + '.join(esc(x) for x in f['others'][:8]) + (' and %d more' % (len(f['others']) - 8) if len(f['others']) > 8 else '')
            if f['nfloat']:
                head += ', %d floating label%s' % (f['nfloat'], '' if f['nfloat'] == 1 else 's')
            html_, heads = self.items(f)
            body = self.label_table(f['labels']) + html_
            line = '%d label%s on %d group%s' % (f['nlabel'], '' if f['nlabel'] == 1 else 's', f['groups'], '' if f['groups'] == 1 else 's')
        heads.sort(key=lambda h: h[0])
        lines = [h[1] for h in heads[:2]] or [line]; small = next((h[2] for h in heads if h[2]), '')
        more = ' <span class="cnt">+%d</span>' % (len(heads) - 2) if len(heads) > 2 else ''
        plain = lambda x: re.sub(r'<span class="u">.*?</span>|<[^>]+>', '', x)
        tile = '<a class="tile" href="#f%d" data-k="%s" title="%s">%s<span class="tx"><b>%s</b>%s</span></a>' % (
            n, kinds, esc(' | '.join(html.unescape(plain(x)) for x in ([head] + [h[1] for h in heads[:3]] or [line])) + (' | and %d more lines' % (len(heads) - 3) if len(heads) > 3 else '')), '<span class="thumb">%s</span>' % small if small else '', head.split(': ')[0] if k in ('open', 'net') else head,
            ''.join('<span class="ln">%s%s</span>' % (x, more if i == len(lines) - 1 else '') for i, x in enumerate(lines)))
        return '<details class="card" id="f%d" data-k="%s"><summary><h2>%s</h2><span class="sum">%s</span></summary><div class="body">%s</div></details>' % (n, kinds, head, lines[0], body), tile

    def render(self, title, notes=None):
        rep = self.rep; ns, no, nf = rep['summary']; bad = ns or no
        cards = []; tiles = []
        summ, rowof, _ = self.summary(notes or {})
        notesjson = json.dumps(notes or {}, sort_keys=True).replace('<', '\\u003c')          # for the page, where the notes can be written and saved as a file again
        for n, f in enumerate(rep['findings'], 1):
            c, t = self.card(n, f); cards.append(c)
            if not self.ctiles or f['kind'] == 'float':          # with the things to fix on the page, the tiles are theirs; a floating label keeps its own
                tiles.append(t.replace('<a class="tile" ', '<a class="tile" data-b="%s" ' % esc(rowof.get(n, '')), 1))
        tiles = self.ctiles + tiles; cards = self.ccards + cards
        if len(self.ctiles) > 40:
            tiles.append('<p class="note morerows" id="moret">%d more tiles; <a href="#" id="alltiles">show them</a></p>' % (len(self.ctiles) - 40))
        legend = ''.join('<span class="sw"><i style="background:%s"></i>%s %s/%s%s</span>' % (self.fill[k], esc(l['name']), esc(l['l']), esc(l['d']), ' (%s-%s)' % (esc(l['lo']), esc(l['hi'])) if l['via'] else '') for k, l in enumerate(rep['layers']))
        legend += ''.join('<span class="sw"><i class="ln" style="border-color:%s"></i>group %d</span>' % (c, k + 1) for k, c in enumerate(GROUP_LINE[:3]))
        legend += '<span class="sw"><i class="pale"></i>not of this net</span><span class="sw"><i class="ln" style="border-color:#e00000;border-width:3px"></i>chain of a short</span><span class="sw"><i class="redl"></i>gap</span>'
        notes = []
        if rep['more'] and any(rep['more']):
            notes.append('<b>Not on this page: %d more short, %d more open, %d more floating label.</b> nets lists the first of each kind; run it with --limit all for every one.' % tuple(rep['more']))
        if self.skipped:
            notes.append('<b>%d places have no picture</b>: only the first %d are drawn (--max-views N draws more).' % (self.skipped, self.max_views))
        if self.left_out:
            notes.append('<b>%d places have no picture</b>: in a finding the %d places to look at first get one (--per-finding N draws more).' % (self.left_out, self.per))
        if self.capped:
            notes.append('<b>%d places have no picture</b>: nets writes the shapes of a limited number of places per run. Ask for fewer nets at a time (--net NAME).' % self.capped)
        lo = [x for x in rep.get('leftout', ()) if x[1]]
        if lo:
            notes.append('<b>Not every text was taken as a name</b>: the text in these cells and in all they place was left out (--label-skip): %s. What is wrong inside them, or between a name of theirs and the rest, is not on this page.' % ', '.join('%s (%s)' % (esc(x[0]), pl(x[1], 'cell')) for x in lo))
        if not rep['findings']:
            notes.append('Nothing was checked: give nets the text that names the nets (--label LAYER/TYPE=METAL; nets OUT.odb --texts shows the text there is).' if rep.get('nolabels') else 'Nothing to show: no short, no open, no floating label.')
        unit = '%g layout units = 1 um' % rep['unit'] if rep['unit'] else 'the length of a layout unit is not known'
        switch = '<label class="unsw" for="un">show layout units instead of um</label>' if rep['unit'] else ''
        nolab = rep.get('nolabels')
        return PAGE % {'title': esc(title), 'cls': 'none' if nolab else 'fail' if bad else 'pass', 'verdict': 'NOT CHECKED' if nolab else 'FAIL' if bad else 'PASS', 'headline': 'there are no labels: nothing can be reported as short or open' if nolab else '%d short, %d open, %d floating label' % (ns, no, nf), 'top': esc(rep['top']), 'unit': esc(unit), 'switch': switch,
                       'legend': legend, 'notes': ''.join('<p class="warn">%s</p>' % x for x in notes), 'summ': summ, 'tiles': ''.join(tiles), 'cards': ''.join(cards), 'nfind': len(rep['findings']), 'ndrawn': self.drawn, 'defs': ''.join(self.defs), 'notesjson': notesjson}


PAGE = """<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>%(title)s</title>
<style>
:root{--ink:#16181d;--mute:#5b6270;--line:#d9dde4;--bg:#f5f6f8;--card:#fff}
*{box-sizing:border-box}body{margin:0;font:14px/1.45 -apple-system,BlinkMacSystemFont,"Segoe UI",Helvetica,Arial,sans-serif;color:var(--ink);background:var(--bg)}
main{max-width:1680px;margin:0 auto;padding:12px}
h1{font-size:18px;margin:0;display:inline}h2{font-size:14px;margin:0;display:inline;overflow-wrap:anywhere}h3{font-size:13px;margin:10px 0 2px;color:var(--mute);font-weight:600;overflow-wrap:anywhere;grid-column:1/-1}
p{margin:4px 0;overflow-wrap:anywhere}
.u{display:none}.m{color:inherit}#un{position:fixed;top:0;left:0;opacity:0;pointer-events:none}#un:checked~* .u{display:inline}#un:checked~* .m{display:none}
.unsw{cursor:pointer;color:#1f55c0;text-decoration:underline;font-size:12px;margin-left:8px}
.verdict{display:inline-block;padding:1px 9px;border-radius:6px;color:#fff;font-weight:700;margin-right:8px}.fail .verdict{background:#c62828}.pass .verdict{background:#2e7d32}.none .verdict{background:#5b6270}
.head{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:10px 12px;margin:0 0 10px}.head .meta{color:var(--mute);font-size:12px;margin-left:8px}
.pn{display:inline-block;width:18px;height:18px;line-height:18px;border-radius:50%%;text-align:center;color:#fff;font-size:11px;font-weight:700}.pn.short{background:#c62828}.pn.open{background:#b26a00}.pin circle{stroke:#fff;stroke-width:2.5}.pin.short circle{fill:#c62828}.pin.open circle{fill:#b26a00}.pin .pnum{fill:#fff;font-size:15px;font-weight:700;text-anchor:middle}.pin .plab{font-size:17px;font-weight:600;fill:#1a1d21;paint-order:stroke;stroke:#fff;stroke-width:5px;stroke-linejoin:round}.pin{cursor:pointer}.an .ed{margin-left:6px;font-size:11px;padding:0 6px;border:1px solid var(--line);border-radius:10px;background:#fff;color:#1f55c0;cursor:pointer}td.an.changed{background:#fff8e1}.nf{display:inline}.nf input{font:inherit;font-size:12px;width:120px;margin-right:4px;padding:1px 4px}.nf input.wide{width:300px}.nf button{font-size:12px;margin-right:4px}#savemsg{font-size:12px;color:var(--mute);margin-left:8px}.todo{display:block;margin:4px 0 2px}.todo .ln{display:block;margin:2px 0}.tag{display:inline-block;padding:0 6px;border-radius:4px;font-size:11px;font-weight:700;color:#fff;vertical-align:1px}.tag.short{background:#c62828}.tag.open{background:#b26a00}.tag.float{background:#5b6270}.tag.ok{background:#2e7d32}
.legend{display:flex;flex-wrap:wrap;gap:2px 12px;margin-top:6px;font-size:12px;color:var(--mute)}.sw{white-space:nowrap}.sw i{display:inline-block;width:12px;height:9px;margin-right:4px;vertical-align:-1px;opacity:.8}
.sw i.ln{background:none;border:2px solid;opacity:1}.sw i.pale{background:#8a93a3;opacity:.3}.sw i.redl{height:0;border-top:2px dashed #e00000;vertical-align:3px;opacity:1}
.warn{background:#fff4e0;border:1px solid #f0c37a;border-radius:6px;padding:1px 8px;font-size:12px;display:inline-block;margin:6px 6px 0 0}.warn b{font-weight:600}.sumt{display:table;width:100%%;border-collapse:collapse;background:var(--card);border:1px solid var(--line);margin:0 0 8px;font-size:12px}.sumt th{background:#eef0f4;padding:4px 8px;white-space:nowrap}.sumt td{padding:3px 8px;border-top:1px solid var(--line);white-space:normal;vertical-align:top}.sumt td.num{white-space:nowrap}.sumt .of{color:var(--mute)}.sumt td.bn{font-weight:600;overflow-wrap:anywhere}.sumt td.id{font-family:ui-monospace,Menlo,monospace;color:var(--mute)}.sumt td.an{min-width:220px;width:26%%;background:#fbfcfe}.sumt td.an:empty::after{content:'\\2014';color:#c3c8d2}.sumt .st{font-style:normal;font-weight:700;color:#16181d;background:#e9edf5;border-radius:4px;padding:0 6px;white-space:nowrap}.sumt .ow{font-style:normal;font-weight:600;color:#1f55c0;white-space:nowrap}.sumt tr.blk{cursor:pointer}.sumt tr.blk:hover td{background:#f3f6fd}.sumt tr.blk.on td{background:#e6eefc}.js .sumt tr.extra{display:none}.js .sumt.all tr.extra{display:table-row}.js #mend:not(.all) tr.xr{display:none}.js .tiles:not(.all) .xr{display:none}.morerows{grid-column:1/-1}.sumt th .fon{display:none;color:#c62828;font-weight:700;margin-left:4px}.sumt th.act .fon{display:inline}.clr{display:none;margin-left:10px;color:#1f55c0;cursor:pointer;text-decoration:underline}.filtered .clr{display:inline}.morerows{display:none}.js .morerows{display:block}details.causes{margin:0 0 8px}.over{display:flex;gap:16px;align-items:flex-start;background:var(--card);border:1px solid var(--line);border-radius:10px;padding:10px 12px;margin:0 0 8px}.mapbox{flex:0 0 46%%;max-width:640px;min-width:0}svg.map{display:block;width:100%%;height:auto;max-height:76vh;border:1px solid var(--line);border-radius:6px;background:#fff}ul.say{margin:0;padding-left:18px;flex:1;min-width:0}ul.say li{margin:0 0 7px}.hs{fill:#d32f2f}.ho{fill:#ef8a00}.hn{fill:#8a93a3}.mb{fill:none;stroke:#9aa3b2;stroke-width:1;vector-effect:non-scaling-stroke;pointer-events:all;cursor:pointer}.mb.has{stroke:#1f55c0;stroke-width:1.6}.mb.on{stroke:#111;stroke-width:3;fill:rgba(31,85,192,.08)}.mt{font-family:sans-serif;font-weight:600;fill:#16181d;paint-order:stroke;stroke:#fff;stroke-width:4px;pointer-events:none}.mn{font-family:sans-serif;fill:#1f55c0;paint-order:stroke;stroke:#fff;stroke-width:4px;pointer-events:none}.bk{display:block}.fcount{display:none;margin:0 0 4px}.js .fcount{display:block}th.fh{position:relative}.flt{display:inline-block;margin-left:6px;font-weight:400}.flt>summary{cursor:pointer;color:#1f55c0;list-style:none;display:inline}.flt>summary::-webkit-details-marker{display:none}.flt .box{position:absolute;z-index:5;left:0;top:100%%;background:#fff;border:1px solid var(--line);border-radius:6px;box-shadow:0 6px 18px rgba(0,0,0,.12);padding:6px 10px;max-height:340px;overflow:auto;min-width:230px;text-align:left}.flt label{display:block;white-space:nowrap;padding:1px 0;cursor:pointer}.flt .lk{color:#1f55c0;cursor:pointer;margin-right:10px;font-size:11px}details.causes>summary{cursor:pointer;font-weight:600;font-size:13px;padding:2px 0 4px}a.go{font-size:11px}.note{color:var(--mute);font-size:12px}
.tools{display:none;gap:6px;margin:8px 0 0;flex-wrap:wrap}.js .tools{display:flex}
.tools button{font:inherit;font-size:12px;padding:2px 10px;border:1px solid var(--line);border-radius:14px;background:#fff;color:var(--ink);cursor:pointer}.tools button.on{background:var(--ink);color:#fff;border-color:var(--ink)}
.tiles{display:grid;grid-template-columns:repeat(auto-fill,minmax(300px,1fr));gap:6px;margin:8px 0 10px}
.tile{display:flex;gap:8px;align-items:center;background:var(--card);border:1px solid var(--line);border-radius:8px;padding:5px 8px;color:inherit;text-decoration:none;min-width:0}.tile:hover{border-color:#1f55c0}.tile.on{border-color:#1f55c0;box-shadow:0 0 0 1px #1f55c0}.js details.card:not([open]){display:none}
.thumb{flex:0 0 76px;height:50px;display:flex;align-items:center;justify-content:center;background:#fafbfc;border:1px solid var(--line);border-radius:4px;overflow:hidden}
svg.th{width:100%%;height:100%%}.tx{min-width:0;font-size:12px;line-height:1.35}.tx b{display:block;font-size:13px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}.tx .ln{display:block;color:var(--mute);overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.cnt{color:#1f55c0}
details.card{background:var(--card);border:1px solid var(--line);border-radius:8px;margin:0 0 6px}details.card>summary{cursor:pointer;padding:7px 12px;list-style-position:inside}details.card>summary .sum{color:var(--mute);font-size:12px;margin-left:10px}
details.card[open]>summary{border-bottom:1px solid var(--line)}details.card[open]>summary .sum{display:none}
.body{padding:8px 12px 10px;display:grid;grid-template-columns:repeat(auto-fill,minmax(330px,1fr));gap:4px 16px;align-items:start}.body>p,.body>details{grid-column:1/-1}
details.labs summary{cursor:pointer;color:var(--mute);font-size:12px}
table{border-collapse:collapse;margin:4px 0;font-size:12px;display:block;overflow-x:auto;max-width:100%%}th,td{text-align:left;padding:1px 12px 1px 0;white-space:nowrap}th{color:var(--mute);font-weight:600}
.item{border-top:1px solid var(--line);padding-top:6px;min-width:0}ol.chain{margin:2px 0;padding-left:22px;font-size:12px}
.pic{margin:6px 0 2px}svg.big{display:block;width:100%%;height:auto;border:1px solid var(--line);border-radius:6px;background:#fff;touch-action:pan-y;cursor:zoom-in}
.pic.wide{grid-column:1/-1}.pic.wide svg.big{max-width:none!important;max-height:78vh!important;cursor:zoom-out}.item.wide{grid-column:1/-1}
.bg{fill:#fff}.o{fill-opacity:.16;stroke:none}.n{fill-opacity:.62;stroke-width:1.6;vector-effect:non-scaling-stroke}
.chain{fill:none;stroke:#e00000;stroke-width:3;vector-effect:non-scaling-stroke}
.gap{stroke:#e00000;stroke-width:2;stroke-dasharray:6 4;vector-effect:non-scaling-stroke}.dot{fill:#e00000}.ring{fill:none;stroke:#e00000;stroke-width:2;vector-effect:non-scaling-stroke}
.lab{font-family:sans-serif;font-weight:600;fill:#b00000;paint-order:stroke;stroke:#fff;stroke-width:7px}.name{font-family:sans-serif;fill:#16181d;paint-order:stroke;stroke:#fff;stroke-width:6px}.cross{stroke:#16181d;stroke-width:2.5;fill:none}
.cap,.pos{font-size:11px;color:var(--mute);margin:2px 0 0}.bar{margin:4px 0 0;display:flex;gap:4px}.bar button{font:inherit;font-size:12px;padding:0 10px;border:1px solid var(--line);border-radius:6px;background:#fff;color:var(--ink)}
.hide,.hideb{display:none!important}
</style></head><body><main>
<input type="checkbox" id="un">
<div class="head %(cls)s"><h1><span class="verdict">%(verdict)s</span>%(headline)s</h1>
<span class="meta">%(title)s. Top cell %(top)s; %(unit)s. Findings on this page: %(nfind)d; pictures: %(ndrawn)d.</span>%(switch)s
<div class="legend">%(legend)s</div>%(notes)s
<div class="tools" id="tools"></div></div>
<svg width="0" height="0" style="position:absolute" aria-hidden="true"><defs>%(defs)s</defs></svg>
%(summ)s
<nav class="tiles">%(tiles)s</nav>
%(cards)s
</main><script type="application/json" id="notes0">%(notesjson)s</script><script>
(function(){
  document.documentElement.className+=' js';
  var cards=[].slice.call(document.querySelectorAll('details.card')),tiles=[].slice.call(document.querySelectorAll('.tile')),tools=document.getElementById('tools');
  function btn(t,f){var b=document.createElement('button');b.type='button';b.textContent=t;b.addEventListener('click',function(){f(b);});tools.appendChild(b);return b;}
  var kinds=document.getElementById('mend')?[]:[['all',''],['short','short'],['open','open'],['floating','float']],fb=[];
  kinds.forEach(function(k){var n=k[1]?tiles.filter(function(t){return (' '+t.dataset.k+' ').indexOf(' '+k[1]+' ')>=0;}).length:tiles.length;if(k[1]&&!n)return;
    fb.push(btn(k[0]+' '+n,function(b){fb.forEach(function(x){x.className='';});b.className='on';
      tiles.concat(cards).forEach(function(e){e.classList.toggle('hide',!!k[1]&&(' '+e.dataset.k+' ').indexOf(' '+k[1]+' ')<0);});}));});
  if(fb.length)fb[0].className='on';
  btn('open every card',function(){cards.forEach(function(c){c.open=true;});});btn('close every card',function(){cards.forEach(function(c){c.open=false;});});
  var N0={};try{N0=JSON.parse(document.getElementById('notes0').textContent)||{};}catch(e){}
  var LSK='nets-notes:'+location.pathname,ED={};try{ED=JSON.parse(localStorage.getItem(LSK))||{};}catch(e){}
  var ans=[].slice.call(document.querySelectorAll('td.an[data-id]')),saveb=null,savemsg=null,F3=['status','owner','note'];
  function sv(x){return x===null||x===undefined?'':String(x);}
  function base(id){var a=N0[id]||{},v={};F3.forEach(function(k){v[k]=sv(a[k]);});return v;}
  function same(a,b){return !!a&&!!b&&F3.every(function(k){return sv(a[k])===sv(b[k]);});}
  function store(){try{localStorage.setItem(LSK,JSON.stringify(ED));}catch(e){}}
  (function(){var here={};ans.forEach(function(td){here[td.dataset.id]=1;});if(typeof ED!=='object'||ED===null)ED={};
    Object.keys(ED).forEach(function(id){var e=ED[id];if(!here[id]||!e||!same(e.base,base(id))||same(e,base(id)))delete ED[id];});store();})();
  function cur(id){return ED[id]?{status:sv(ED[id].status),owner:sv(ED[id].owner),note:sv(ED[id].note)}:base(id);}
  function paint(td){var v=cur(td.dataset.id);td.textContent='';
    [['status','st'],['owner','ow']].forEach(function(k){if(v[k[0]]){var i=document.createElement('i');i.className=k[1];i.textContent=v[k[0]];td.appendChild(i);td.appendChild(document.createTextNode(' '));}});
    td.appendChild(document.createTextNode(v.note));
    var b=document.createElement('button');b.type='button';b.className='ed';b.textContent=(v.status||v.owner||v.note)?'edit':'write';b.title='write the analysis of this row: status, owner, what you found';b.addEventListener('click',function(){form(td);});td.appendChild(b);
    td.classList.toggle('changed',!!ED[td.dataset.id]);}
  function paintAll(id){ans.forEach(function(td){if(!id||td.dataset.id===id)paint(td);});}
  function state(){var n=Object.keys(ED).length;saveb.textContent=n?'save notes.json ('+n+' changed)':'save notes.json';saveb.className=n?'on':'';
    if(n)savemsg.textContent=n+' changed, kept in this browser only until you save the file.';else if(savemsg.textContent.indexOf('changed, kept')>0)savemsg.textContent='';}
  function form(td){var id=td.dataset.id,v=cur(id);td.textContent='';var f=document.createElement('form');f.className='nf';
    function inp(name,ph){var i=document.createElement('input');i.name=name;i.value=v[name];i.placeholder=ph;f.appendChild(i);return i;}
    var s=inp('status','status'),o=inp('owner','owner'),n=inp('note','what you found');s.setAttribute('list','stl');n.className='wide';
    var ok=document.createElement('button');ok.type='submit';ok.textContent='keep';f.appendChild(ok);
    var no=document.createElement('button');no.type='button';no.textContent='cancel';no.addEventListener('click',function(){paintAll(id);});f.appendChild(no);
    f.addEventListener('submit',function(e){e.preventDefault();var a=base(id),w={status:s.value.trim(),owner:o.value.trim(),note:n.value.trim()};
      if(same(w,a))delete ED[id];else{w.base=a;ED[id]=w;}
      store();paintAll(id);state();});
    td.appendChild(f);s.focus();}
  function notesFile(){var out=JSON.parse(JSON.stringify(N0));ans.forEach(function(td){var id=td.dataset.id,o=out[id]||(out[id]={});if(ED[id]||!N0[id]){var v=cur(id);o.status=v.status;o.owner=v.owner;o.note=v.note;}});
    var keys=Object.keys(out).sort(),sorted={};keys.forEach(function(k){sorted[k]=out[k];});return JSON.stringify(sorted,null,1)+'\\n';}
  if(ans.length){var dl=document.createElement('datalist');dl.id='stl';['to fix','same net, not a fault','not a fault','not sure'].forEach(function(x){var o=document.createElement('option');o.value=x;dl.appendChild(o);});document.body.appendChild(dl);
    saveb=btn('save notes.json',function(){var a=document.createElement('a');a.href=URL.createObjectURL(new Blob([notesFile()],{type:'application/json'}));a.download='notes.json';document.body.appendChild(a);a.click();a.remove();
      savemsg.textContent='notes.json is in your downloads: put it in place of the notes.json of this run and make the page again, and what you wrote is on the page for every reader. Until then it is kept in this browser only.';});
    saveb.title='the Analysis column of both tables as a file; write into it with the small button in each row';
    savemsg=document.createElement('span');savemsg.id='savemsg';tools.appendChild(savemsg);paintAll();state();}
  var brow=[].slice.call(document.querySelectorAll('tr.blk')),mrows=[].slice.call(document.querySelectorAll('#mend tbody tr')),sel={k:null,b:null},boxes={k:[],b:[]},fc=document.getElementById('fcount');
  var KN={short:'SHORT',open:'OPEN',alias:'SEVERAL NAMES',local:'NAME OF A CELL'};
  function vals(e,f){return f==='k'?[e.dataset.k]:(e.dataset.b||'').split('\x1f');}
  function ok(e,f){if(!sel[f])return true;var v=vals(e,f);for(var i=0;i<v.length;i++)if(sel[f][v[i]])return true;return false;}
  var mend=document.getElementById('mend'),tnav=document.querySelector('.tiles'),showall=false;
  function tk(t,f){if(!sel[f])return true;var d=f==='k'?t.dataset.k:t.dataset.b;if(!d)return true;var v=f==='k'?d.split(' '):d.split('\x1f');for(var i=0;i<v.length;i++)if(sel[f][v[i]])return true;return false;}
  function apply(){var n=0,on=!!(sel.k||sel.b);mrows.forEach(function(r){var s=ok(r,'k')&&ok(r,'b');r.classList.toggle('hideb',!s);if(s)n++;});
    if(mend){mend.classList.toggle('all',on||showall);if(tnav)tnav.classList.toggle('all',on||showall);var mm=document.getElementById('morem'),mt=document.getElementById('moret');if(mm)mm.style.display=on||showall?'none':'';if(mt)mt.style.display=on||showall?'none':'';}
    if(fc){fc.textContent=on?'Filtered: '+n+' of the '+mrows.length+' listed are shown.':'Tick kind and block in the heads of the table, or click a block in the picture or in the table above, to keep some of the '+mrows.length+' listed.';
      fc.classList.toggle('filtered',on);var c=document.createElement('span');c.className='clr';c.textContent='clear the filter';c.addEventListener('click',function(){setall('k',true);setall('b',true);});fc.appendChild(c);}
    ['k','b'].forEach(function(f){var th=document.querySelector('th.fh[data-f="'+f+'"]');if(th)th.classList.toggle('act',!!sel[f]);});
    var one=sel.b?Object.keys(sel.b):[];brow.forEach(function(r){r.classList.toggle('on',one.length===1&&one[0]===r.dataset.b);});[].slice.call(document.querySelectorAll('.mb')).forEach(function(r){r.classList.toggle('on',one.length===1&&one[0]===r.dataset.b);});
    tiles.forEach(function(t){var s=tk(t,'k')&&tk(t,'b');t.classList.toggle('hideb',!s);var c=document.getElementById(t.getAttribute('href').slice(1));if(c&&!s)c.open=false;});}
  function read(f){var all=true,m={};boxes[f].forEach(function(b){if(b.checked)m[b.value]=1;else all=false;});sel[f]=all?null:m;apply();}
  function setall(f,on,only){boxes[f].forEach(function(b){b.checked=only?b.value===only:on;});read(f);}
  [].slice.call(document.querySelectorAll('th.fh')).forEach(function(th){var f=th.dataset.f,cnt={},keys=[];
    mrows.forEach(function(r){vals(r,f).forEach(function(v){if(!(v in cnt)){cnt[v]=0;keys.push(v);}cnt[v]++;});});
    if(f==='b')keys.sort(function(a,b){return cnt[b]-cnt[a]||(a<b?-1:1);});
    var d=document.createElement('details');d.className='flt';var sm=document.createElement('summary');sm.textContent='filter';d.appendChild(sm);var fo=document.createElement('span');fo.className='fon';fo.textContent='(on)';th.appendChild(fo);var box=document.createElement('div');box.className='box';d.appendChild(box);
    [['all',true],['none',false]].forEach(function(a){var l=document.createElement('span');l.className='lk';l.textContent=a[0];l.addEventListener('click',function(){setall(f,a[1]);});box.appendChild(l);});
    keys.forEach(function(v){var l=document.createElement('label'),c=document.createElement('input');c.type='checkbox';c.checked=true;c.value=v;c.addEventListener('change',function(){read(f);});boxes[f].push(c);
      l.appendChild(c);l.appendChild(document.createTextNode(' '+(f==='k'?KN[v]||v:v)+' ('+cnt[v]+')'));box.appendChild(l);});
    th.appendChild(d);});
  document.addEventListener('click',function(e){[].slice.call(document.querySelectorAll('details.flt[open]')).forEach(function(d){if(!d.contains(e.target))d.open=false;});});
  function keep(b){var one=sel.b?Object.keys(sel.b):[];if(one.length===1&&one[0]===b){setall('b',true);return;}
    if(boxes.b.some(function(x){return x.value===b;}))setall('b',false,b);else{boxes.b.forEach(function(x){x.checked=false;});sel.b={};sel.b[b]=1;apply();}}
  brow.forEach(function(r){r.addEventListener('click',function(){keep(r.dataset.b);});});
  [].slice.call(document.querySelectorAll('.mb')).forEach(function(m){m.addEventListener('click',function(){keep(m.dataset.b);});});
  apply();
  ['allmend','alltiles'].forEach(function(i){var a=document.getElementById(i);if(a)a.addEventListener('click',function(e){e.preventDefault();showall=true;apply();});});
  var ar=document.getElementById('allrows');if(ar)ar.addEventListener('click',function(e){e.preventDefault();[].slice.call(document.querySelectorAll('.sumt')).forEach(function(t){t.classList.add('all');});ar.parentNode.style.display='none';});
  [].slice.call(document.querySelectorAll('a.go')).forEach(function(a){a.addEventListener('click',function(e){e.preventDefault();show(a.getAttribute('href').slice(1));});});
  function mark(){tiles.forEach(function(t){var c=document.getElementById(t.getAttribute('href').slice(1));t.classList.toggle('on',!!c&&c.open);});}
  function show(id,flip){var c=document.getElementById(id);if(c&&c.tagName==='DETAILS'){c.open=flip?!c.open:true;if(c.open)c.scrollIntoView({block:'nearest'});}mark();}
  cards.forEach(function(c){c.addEventListener('toggle',mark);});
  tiles.forEach(function(t){t.addEventListener('click',function(e){e.preventDefault();show(t.getAttribute('href').slice(1),true);history.replaceState(null,'',t.getAttribute('href'));});});
  if(location.hash)show(location.hash.slice(1));else if(cards.length===1)cards[0].open=true;mark();
  var pics=document.querySelectorAll('.pic');
  for(var i=0;i<pics.length;i++)(function(pic){
    var svg=pic.querySelector('svg'),pos=pic.querySelector('.pos'),vb=svg.getAttribute('viewBox').split(' ').map(Number),home=vb.slice();
    var x0=+svg.dataset.x0,y1=+svg.dataset.y1,sx=+svg.dataset.sx,sy=+svg.dataset.sy,moved=false;
    function set(){svg.setAttribute('viewBox',vb.join(' '));}
    function at(e){var r=svg.getBoundingClientRect();return [vb[0]+(e.clientX-r.left)/r.width*vb[2],vb[1]+(e.clientY-r.top)/r.height*vb[3]];}
    function zoom(f,c){c=c||[vb[0]+vb[2]/2,vb[1]+vb[3]/2];var w=vb[2]*f;if(w>home[2]*4||w<home[2]/400)return;vb=[c[0]-(c[0]-vb[0])*f,c[1]-(c[1]-vb[1])*f,w,vb[3]*f];set();}
    function wide(){pic.classList.toggle('wide');var it=pic.parentNode;if(it.classList.contains('item'))it.classList.toggle('wide');}
    svg.addEventListener('wheel',function(e){if(!pic.classList.contains('wide'))return;e.preventDefault();zoom(e.deltaY<0?0.8:1.25,at(e));},{passive:false});
    var drag=null;
    svg.addEventListener('pointerdown',function(e){moved=false;if(e.pointerType==='touch')return;drag=[e.clientX,e.clientY,vb[0],vb[1]];svg.setPointerCapture(e.pointerId);});
    svg.addEventListener('pointermove',function(e){var p=at(e);pos.textContent='pointer at ('+Math.round(x0+p[0]/sx)+', '+Math.round(y1-p[1]/sy)+')';
      if(!drag)return;if(Math.abs(e.clientX-drag[0])+Math.abs(e.clientY-drag[1])<4)return;moved=true;var r=svg.getBoundingClientRect();vb[0]=drag[2]-(e.clientX-drag[0])/r.width*vb[2];vb[1]=drag[3]-(e.clientY-drag[1])/r.height*vb[3];set();});
    svg.addEventListener('pointerup',function(){drag=null;});svg.addEventListener('pointercancel',function(){drag=null;});
    svg.addEventListener('click',function(){if(!moved)wide();});
    var bar=document.createElement('div');bar.className='bar';
    [['larger',wide],['+',function(){zoom(0.6);}],['\\u2212',function(){zoom(1/0.6);}],['reset',function(){vb=home.slice();set();}]].forEach(function(b){var t=document.createElement('button');t.type='button';t.textContent=b[0];t.addEventListener('click',b[1]);bar.appendChild(t);});
    pic.insertBefore(bar,pic.querySelector('.cap'));
  })(pics[i]);
})();
</script></body></html>
"""


LAST = {'hint': ''}       # what the last page had to say about names that belong to cells (check prints it too)


def plain(msg):
    """the message of another program without its own 'error: '"""
    return re.sub(r'^(error: )+', '', msg)


class LineArgs(argparse.ArgumentParser):
    def convert_arg_line_to_args(self, line):
        return re.sub(r'(^|\s)#.*$', '', line).split()          # a remark: from a # at the start of the line or after a blank


def build_programs(here, bindir, cc):
    """nets and table in bindir, compiled when they are not there or older than their source. Returns (nets, table)"""
    nets_c = os.path.join(here, 'nets.c'); table_c = os.path.join(here, 'table.c')
    if not os.path.exists(nets_c):
        raise Bad('nets.c is not next to nets.py (%s)' % here)
    cc = cc or os.environ.get('CC') or next((c for c in ('cc', 'gcc') if shutil.which(c)), None)
    if not cc or not shutil.which(cc):
        raise Bad('no C compiler found (tried %s): install one, or name it with --cc' % (cc or 'cc, gcc'))
    one = not os.path.exists(table_c)          # the one-file form holds both programs
    jobs = [('nets', [nets_c], []), ('table', [nets_c] if one else [table_c], ['-DBUILD_TABLE'] if one else [])]
    srcs = [nets_c] + ([] if one else [table_c]); newest = max(os.path.getmtime(x) for x in srcs)
    try:
        os.makedirs(bindir, exist_ok=True)
    except OSError as e:
        raise Bad('cannot make %s: %s' % (bindir, e))
    out = []
    for name, src, flags in jobs:
        exe = os.path.join(bindir, name); out.append(exe)
        if os.path.exists(exe) and os.path.getmtime(exe) >= newest:
            continue
        r = subprocess.run([cc, '-O2', '-w'] + flags + ['-o', exe] + src + ['-lz', '-lpthread'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
        if r.returncode:
            r2 = subprocess.run([cc, '-O2', '-w', '-DNO_ZLIB'] + flags + ['-o', exe] + src + ['-lpthread'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
            if r2.returncode:
                raise Bad('%s could not be compiled with %s: %s' % (name, cc, r.stdout.strip()[-600:]))
            sys.stderr.write('warning: %s was compiled without zlib (%s): a layout with compressed parts cannot be read. Install the zlib headers to have it whole.\n' % (name, r.stdout.strip().splitlines()[-1][:160] if r.stdout.strip() else 'the link failed'))
    return out


def check_main(argv):
    ap = LineArgs(prog='nets.py check', fromfile_prefix_chars='@', description='Compile nets, build the index of LAYOUT, check it and write the page; options not named here go to nets.')
    ap.add_argument('layout'); ap.add_argument('--out', required=True, metavar='DIR')
    ap.add_argument('--cc', default=''); ap.add_argument('--title', default=''); ap.add_argument('--top', default='', help='the top cell, when the layout has more than one cell that no other cell places')
    ap.add_argument('--max-views', type=int, default=300); ap.add_argument('--per-finding', type=int, default=4); ap.add_argument('--max-causes', type=int, default=300)
    a, rest = ap.parse_known_args(argv)
    t0 = time.time()
    try:
        for bad in ('--report', '--texts', '--brief'):
            if bad in rest:
                raise Bad('%s cannot be given to check (%s)' % (bad, 'it writes DIR/found.txt itself' if bad == '--report' else 'run nets itself for that: DIR/bin/nets DIR/layout.odb %s' % bad))
        layers = []
        for k, x in enumerate(rest):
            if x in ('--metal', '--via') and k + 1 < len(rest):
                v = rest[k + 1].partition('=')[2].split(':')[0]
                if not re.match(r'^\d+[/.]\d+$', v):
                    raise Bad('%s %s: expected NAME=LAYER/DATATYPE%s' % (x, rest[k + 1], ':LOWER:UPPER' if x == '--via' else ''))
                if v not in layers:
                    layers.append(v)
        if not any(x == '--metal' for x in rest):
            raise Bad('give the layers: --metal NAME=LAYER/DATATYPE ... --via NAME=LAYER/DATATYPE:LOWER:UPPER ... (or @FILE with them)')
        if not os.path.isfile(a.layout):
            raise Bad('cannot read the layout %s' % a.layout)
        npath = os.path.join(a.out, 'notes.json')
        if os.path.exists(npath):          # read it before the work is done, not after
            try:
                with open(npath, encoding='utf-8') as f:
                    nt = json.load(f)
                if not isinstance(nt, dict) or not all(isinstance(v, dict) for v in nt.values()):
                    raise ValueError('it must be an object of objects')
            except (OSError, ValueError) as e:
                raise Bad('cannot read the notes in %s: %s. Fix the file or delete it (it is written anew), then run again' % (npath, e))
        nets, table = build_programs(os.path.dirname(os.path.abspath(__file__)), os.path.join(a.out, 'bin'), a.cc)
        odb = os.path.join(a.out, 'layout.odb'); stamp = odb + '.from'; want = '%s\n%d\n%s\n%s\n' % (os.path.abspath(a.layout), os.path.getmtime(a.layout), ','.join(layers), a.top); warn = odb + '.remarks'
        fresh = os.path.exists(odb) and os.path.exists(stamp) and open(stamp).read() == want and os.path.getmtime(odb) >= os.path.getmtime(table)
        if not fresh:
            r = subprocess.run([table, 'build', a.layout, odb, '--shapes', ','.join(layers)] + (['--top', a.top] if a.top else []), stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
            if r.returncode:
                msg = plain((r.stderr or r.stdout).strip()[-600:])
                raise Bad('the index could not be built: %s%s' % (msg, ' (LAYOUT must be an OASIS file: convert other formats first)' if 'OASIS' in msg else ''))
            with open(warn, 'w') as f:        # what the builder had to say (a top cell it chose among several, placements it left out): shown with every run
                f.write(''.join(l.strip().lstrip('!').strip().replace('give --top to choose', 'give --top NAME to choose') + '\n' for l in (r.stdout + r.stderr).splitlines() if l.strip().startswith('!') and ('not placed by any other cell' in l or 'left out' in l)))
            with open(stamp, 'w') as f:
                f.write(want)
        t1 = time.time()
        whole = '--net' not in rest; tag = '' if whole else '.net'          # single nets get files of their own: the page of the whole layout stays
        found = os.path.join(a.out, 'found%s.txt' % tag); report = os.path.join(a.out, 'report%s.txt' % tag); page_path = os.path.join(a.out, 'page%s.html' % tag); notes = os.path.join(a.out, 'notes.json')
        if not any(x in ('--label', '--labels') for x in rest):
            t = subprocess.run([nets, odb, '--texts'], stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
            raise Bad('no names were given, so nothing can be reported as short or open. Say which text names which metal with --label LAYER/TYPE=METAL (and how deep with --label-depth N), or give a file with --labels. The text in this layout:\n%s' % (t.stdout.strip() or t.stderr.strip() or '(none)'))
        r = subprocess.run([nets, odb, '--report', found] + rest, stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
        if r.returncode == 2 and r.stdout.startswith('NOT CHECKED'):
            t = subprocess.run([nets, odb, '--texts'], stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
            if '--label-skip' in rest:
                for x in (report, page_path, found):          # nothing of an earlier run may pass for this one
                    if os.path.exists(x):
                        os.remove(x)
                raise Bad('no label is left, so nothing was checked (this is not a pass): --label-skip left out all the text there was. %s\nThe text in this layout:\n%s' % (' '.join(l[2:] for l in r.stdout.splitlines() if l.startswith('! --label-skip')), t.stdout.strip() or plain(t.stderr.strip()) or '(none)'))
            raise Bad('no label was found on the text layers given, so nothing was checked (this is not a pass). The text in this layout:\n%s' % (t.stdout.strip() or plain(t.stderr.strip()) or '(none)'))
        if r.returncode not in (0, 1):
            raise Bad('the check did not run: %s' % plain((r.stderr or r.stdout).strip()[-600:]))
        with open(report, 'w', encoding='utf-8') as f:
            f.write(r.stdout)
        if r.stderr.strip():
            sys.stderr.write(r.stderr)
        t2 = time.time()
        page_args = [found, page_path, '--max-views', str(a.max_views), '--per-finding', str(a.per_finding), '--max-causes', str(a.max_causes)] + (['--title', a.title] if a.title else [])
        if any(l.startswith('! no labels') for l in r.stdout.splitlines()):
            t = subprocess.run([nets, odb, '--texts'], stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
            raise Bad('no label was found on the text layers given, so nothing was checked (this is not a pass). The text in this layout:\n%s' % (t.stdout.strip() or t.stderr.strip() or '(none)'))
        rc = page_main(page_args + (['--notes', notes] if whole else []), quiet=True)
        if rc:
            return rc
    except Bad as e:
        sys.stderr.write('error: %s\n' % e); return 2
    except OSError as e:
        sys.stderr.write('error: %s\n' % e); return 2
    lines = r.stdout.splitlines()
    print(lines[0] if lines else '(nets printed nothing)')
    for ln in lines[1:]:
        if ln.startswith('!'):
            print(ln)
        m = re.match(r'top cell: .*?   shapes: (.*)$', ln)
        if m:
            empty = [x.rsplit(' ', 1)[0] for x in m.group(1).split(', ') if x.endswith(' 0')]
            if empty:
                print('! no shapes at all on %s: is the layer number right?' % ', '.join(empty))
    if os.path.exists(warn):
        for ln in open(warn).read().splitlines():
            print('! ' + ln)
    if LAST['hint']:
        print('! ' + LAST['hint'])
        print('! the cells with the most text: %s %s --texts' % (nets, odb))
    print('index %s%.1fs, check %.1fs, page %.1fs' % ('(kept) ' if fresh else '', t1 - t0, t2 - t1, time.time() - t2))
    print('report  %s' % report); print('page    %s' % page_path)
    if whole:
        print('notes   %s   (write what you find into "note", "owner", "status" and run again: it shows on the page)' % notes)
    return r.returncode


def main():
    if sys.argv[1:2] in (['-h'], ['--help']) or len(sys.argv) == 1:
        print(__doc__.strip()); return 0 if len(sys.argv) > 1 else 2
    if sys.argv[1:2] == ['check']:
        return check_main(sys.argv[2:])
    return page_main(sys.argv[1:])


def page_main(argv, quiet=False):
    ap = argparse.ArgumentParser(description='Draw the findings of nets (written with --report) as one page.')
    ap.add_argument('report'); ap.add_argument('page')
    ap.add_argument('--title', default='')
    ap.add_argument('--max-views', type=int, default=300, help='draw at most this many pictures (300)')
    ap.add_argument('--notes', default='', help='a JSON file with what was found out about a block or a thing to fix, by its id; written with every id when it is not there, kept and completed when it is')
    ap.add_argument('--max-causes', type=int, default=300, help='list at most this many different things to fix (300)')
    ap.add_argument('--per-finding', type=int, default=4, help='draw at most this many pictures in one finding, the places to look at first (4)')
    a = ap.parse_args(argv)
    try:
        if a.max_views < 0 or a.per_finding < 0:
            raise Bad('--max-views and --per-finding must be 0 or more')
        rep = read_report(a.report)
        page = Page(rep, a.max_views, a.per_finding); page.max_causes = a.max_causes
        notes = {}
        if a.notes and os.path.exists(a.notes):
            try:
                with open(a.notes, encoding='utf-8') as f:
                    notes = json.load(f)
                if not isinstance(notes, dict) or not all(isinstance(v, dict) for v in notes.values()):
                    raise ValueError('it must be an object of objects')
            except (OSError, ValueError) as e:
                raise Bad('cannot read the notes in %s: %s' % (a.notes, e))
        try:
            text = page.render(a.title or 'nets: %s' % rep['top'], notes)
        except (IndexError, ValueError, TypeError, KeyError) as e:
            raise Bad('%s is damaged (%s)' % (a.report, e))
        try:
            with open(a.page, 'w', encoding='utf-8') as f:
                f.write(text)
        except OSError as e:
            raise Bad('cannot write %s: %s' % (a.page, e))
        if a.notes:      # every id of this run, for whoever looks into them: what it is, and room for what was found out
            out = {}
            rows = {}
            for o in rep['own']:
                for row in rowsof(o):
                    rows[row] = rows.get(row, 0) + 1
            for row in page.blockrows:
                out['block:' + row] = {'what': '%s: %s' % (row, pl(rows[row], 'finding'))}
            for c in page.causes[:a.max_causes]:
                o = c['ex']
                src = c.get('vo') or o; x, y = (src['two']['x'], src['two']['y']) if src['two'] else (src['x'], src['y'])
                kind = {'short': 'short', 'open': 'open', 'local': 'open of a name that belongs to a cell (the same text placed many times)', 'alias': 'names of different cells on one piece of metal (or two that differ in case only)'}[c['cls']]
                out[c['id']] = {'what': '%s; %s; names %s; %s; for example at (%d, %d) in %s' % (kind, 'cell %s' % c['cell'] if c['cls'] in ('short', 'open') or c.get('case') else 'several cells', ' + '.join(c['names']), pl(c['count'], 'finding'), x, y, src['two']['path'] if src['two'] else src['path'])}
            for k, v in out.items():
                old = notes.get(k, {}); v['note'] = old.get('note', ''); v['owner'] = old.get('owner', ''); v['status'] = old.get('status', ''); v['in_this_run'] = True
            here = set(c['id'] for c in page.causes) | set('block:' + x for x in rows)
            for k, old in notes.items():
                if k not in out:
                    old = dict(old); old['in_this_run'] = k in here; out[k] = old
            try:
                with open(a.notes, 'w', encoding='utf-8') as f:
                    json.dump(out, f, indent=1, sort_keys=True, ensure_ascii=False); f.write('\n')
            except OSError as e:
                raise Bad('cannot write %s: %s' % (a.notes, e))
    except Bad as e:
        sys.stderr.write('error: %s\n' % e); return 2
    ns, no, nf = rep['summary']
    if not quiet:
        print('%s: findings %d, pictures %d%s (%d short, %d open, %d floating label)' % (a.page, len(rep['findings']), page.drawn, ', %d places without a picture' % (page.skipped + page.capped + page.left_out) if page.skipped + page.capped + page.left_out else '', ns, no, nf))
    return 0


if __name__ == '__main__':
    sys.exit(main())
