/* nets.c : open / short screening straight from a table index (OUT.odb built with --shapes), without flattening.
 *
 *   cc -O2 -o nets nets.c -lz -lpthread                  this program
 *   cc -O2 -DBUILD_TABLE -o table nets.c -lz -lpthread   the program that builds the index: table build LAYOUT OUT.odb --shapes 68/20,69/20,68/44
 *   (one file: the index builder is the first part of it, this program the second)
 *
 *   The short way, with nets.py next to this file (it compiles, builds the index, checks and writes a page with pictures):
 *        python3 nets.py check LAYOUT --out DIR --metal M1=68/20 --metal M2=69/20 --via VIA1=68/44:M1:M2 --label 68/5=M1
 *
 *   nets OUT.odb --metal M1=68/20 --metal M2=69/20 --via VIA1=68/44:M1:M2 --label 68/5=M1 --label 69/5=M2 [--label-depth N|all] [--label-skip CELL]...
 *                [--labels FILE [--labels-scale N]] [--net NAME]... [--follow-max N] [--limit N|all] [--report FILE] [--brief] [--stats] [--box] [--jobs N]
 *        The first line printed is the answer: "PASS: ..." or "FAIL: a short, b open, c floating label"; the second says what
 *        coordinates are measured in. Exit code 0 = no short and no open, 1 = some, 2 = it could not be worked out.
 *        --label L/T=METAL: the text of layer L, type T names the METAL shape under its point. The text was stored in the index
 *                 by build --shapes; text inside a placed cell counts once for every placement of that cell.
 *                 --label-depth N: only text at most N levels below the top (0 = the top cell alone); all = every level, as without it.
 *                 --label-skip CELL: the text in this cell and in everything it places is not taken (may be repeated; * in CELL
 *                 stands for any run of letters). For cells that carry names of their own inside, such as a memory or a pad:
 *                 their names are not names of the chip and would be reported as shorts and opens of it.
 *        --labels FILE: more labels, one per line, METAL <tab> x <tab> y <tab> NAME (top coordinates; x and y are multiplied by --labels-scale)
 *        --net NAME: only this net (may be repeated). It is followed outward from its labels, shape by shape, and the rest of the
 *                 layout is not worked out; a net with very many shapes (a supply net) is answered from the whole layout instead.
 *                 Reported: the number of separate groups its labels are on (more than one = open) and the other names found on
 *                 its shapes (any = short).
 *                 For an open net the places to look at first are printed, from the top layer down: where a group comes
 *                 nearest to the other groups of the name on each metal, and where it lies over or under them with no via between.
 *                 (The place where metal is missing cannot be read from the layout; these are where it most likely is.)
 *                 With another name on its metal (a short) the chain of shapes between the two names is printed: the join is on it.
 *        --follow-max N: follow a net of up to N shapes (default 500000) instead of working out the whole layout: needed for the chain
 *                 of a short between large nets (supply nets); about 100 bytes and a few microseconds per shape.
 *        --limit N|all: list the first N findings of each kind (20); the numbers in the first line are always those of the whole layout
 *        --report FILE: the findings once more for a program to read, with the shapes around each place and, for the whole layout,
 *                 whose finding each one is (see "--report FILE" and "whose finding is it" below). nets.py draws a page from it.
 *        --brief: the numbers only.  --stats: memory and work done, on stderr.  --box: every shape counts as its box.
 *   nets OUT.odb --texts      what text the index holds, per text layer and type: in the top cell, in cells below, examples;
 *                 then the cells with the most text at and below them. Look at it first to choose --label, --label-depth, --label-skip.
 *
 * Rules (the same as check.c --exact; with --box every shape counts as its box, like check.c without --exact):
 *   same metal layer : two shapes are connected when they overlap or share a piece of edge (longer than a point).
 *   via              : connected to the metal below and above when it overlaps each of them with area.
 *   label            : belongs to the shape of its metal layer that contains the point (edges included).
 *   short = one group carries two or more different names; open = one name sits on two or more groups;
 *   floating label = a text that lies on no shape of its metal (it names nothing: usually the wrong metal or text layer).
 *
 * How (the name in brackets is the fact each step rests on):
 *   Every shape instance has a number inside each cell above it, worked out by arithmetic and never stored:
 *   own shapes first, then for every placement element a block as large as the child's count.
 *   Cells are handled children first. For one cell only the contacts that cross a boundary are looked for:
 *     a  one of its own shapes against anything below the cell that meets the shape's box      [window_ok]
 *     b  two placement elements whose boxes meet: only the shapes inside the common part       [prune_ok, pair_window_ok]
 *   and each contact merges two groups in a small table of that cell                           [unionAll_spec]
 *   What is inside a child is never looked at again: its table, made once, serves every placement
 *   of it                                                                                      [summary_ok, instance_ok]
 *   Labels are looked up from the top; shorts and opens are read from the group numbers        [short_iff, open_iff]
 *
 *   Real outlines: a shape that is not a rectangle is cut once, in its own cell, into rectangles. Two shapes touch
 *   exactly when two of their pieces do, pieces stay rectangles under every placement, and all pieces lie in the
 *   shape's box, so the box still serves as the first filter                                    [shape_prune_ok]
 *   Two children of the same kinds at the same relative position touch in the same way: the contacts of such a pair
 *   are worked out once and kept (as group numbers of the two children)                         [touch_shift, representatives_ok]
 *
 * Memory grows with the number of contacts that cross cell boundaries, not with the flattened shape count.
 *   An outline with slanted edges is cut into triangles instead (corners stay the outline's own points, tests use
 *   whole numbers only).
 *   Two placements that both hold many shapes are not listed: the shapes of one inside the common part are walked and
 *   the other is searched with each, so memory stays small however large the overlap.
 *   When both hold very many shapes the common part is cut into strips that several threads take (a shape belongs
 *   to the strip its lower corner is in), and nothing of that pair is kept for reuse.
 *   Threads: while a cell is handled the threads only read (the index, the finished tables of the children) and
 *   each collects the contacts it finds; one thread then writes them into the table of that cell.
 * Limits: an outline that cannot be cut (it touches itself) is treated as its box (counted and printed). Non-rectangles of
 * one cell with exactly the same layer and box are one row of the index: each gets its own polygon of that row, except when
 * one of them is a path with bends, where the union stands for all of them (they overlap anyway, see g_sub).
 */
#ifndef BUILD_TABLE
#define TABLE_NO_MAIN
#endif
/* ==================== part 1: the index (reader, builder, queries) ==================== */
/* table.c : OASIS layout -> queryable binary index (hierarchy kept, arrays kept unexpanded, no merge step).
 * Plain C (C99 + pthread).
 *
 *   cc -O2 -o table table.c -lz -lpthread                          normal build (system zlib for inflate, fast)
 *   cc -O2 -DNO_ZLIB -o table table.c -lpthread                    no external library at all (built-in inflate, slower)
 *   cc -O2 -DWITH_SQLITE -o table table.c -lz -lpthread -lsqlite3  adds the export command (convert to SQLite)
 *
 *   table build LAYOUT.oas OUT.odb [--boundary 108/0] [--jobs N] [--top NAME]
 *   table at    OUT.odb X Y [--um]        which cell is at this coordinate (same output as: table.py at --plain)
 *   table region OUT.odb X0 Y0 X1 Y1 [--um] [--leaf] [--count] [--limit N]    what touches this rectangle
 *   table flat  OUT.odb [--count] [--limit N]                                every lowest-level instance, box in top coordinates
 *   table build LAYOUT.oas OUT.odb --shapes 68/20,69/20                      also store one box per shape on these layers (16 at most)
 *   table shapes OUT.odb X0 Y0 X1 Y1 [--layer 68/20] [--um] [--count] [--limit N]   shapes of one layer touching this rectangle
 *                                         (same output as: table.py shapes). Only boxes are stored, not vertices; for a path with a
 *                                         slanted segment the box is an outer bound.
 *   table dump  OUT.odb                   every cell box and every placement (arrays expanded; for checking)
 *   table info  OUT.odb
 *   table export OUT.odb OUT.db           convert to SQLite (same tables as table.py --merge, so its "at"
 *                                         can query it and SQL works). Arrays are expanded to one row per element here.
 *                                         Shapes stored with --shapes are exported too (OUT.db.shapes/s_000.db plus the
 *                                         summary tables), so table.py shapes reads the result. Needs -DWITH_SQLITE.
 *
 * How it works:
 *   1 scan    walk the top level once and record every piece of every cell (a compressed block or an uncompressed
 *             range). A compressed block states its length up front, so it is skipped without inflating.
 *   2 names   CELLNAME, PROPNAME, PROPSTRING tables.
 *   3 decode  one task per cell, multi-threaded; very large cells get their compressed blocks inflated in parallel
 *             first. A regular repetition is stored as one record, not expanded.
 *   4 boxes   bottom-up: the box of a cell is the union of its boundary-layer shapes and of what it places.
 *   5 index   each cell gets its own grid index (multi-threaded), laid out straight into the output file.
 *             There is no merge step.
 *
 * Box and name rules are the same as table.py: only rectangles and polygons count on the boundary layer;
 * a cell with neither boundary shapes nor placements falls back to the box of all its rectangles and polygons;
 * the instance name is the second value of S_GDS_PROPERTY; placements with magnification other than 1 or an angle
 * that is not a multiple of 90 are left out and only counted.
 * Differences from the Python version: arrays are not expanded (one placement plus one array record); a cell that
 * is named by a placement but has no content keeps its name.
 */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifndef NO_ZLIB
#include <zlib.h>
#endif
#ifdef WITH_SQLITE
#include <sqlite3.h>
#endif

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t i64;

static void die(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "error: "); vfprintf(stderr, fmt, ap); fprintf(stderr, "\n");
    va_end(ap); exit(2);
}
static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) die("out of memory (%zu bytes)", n); return p; }
static void *xrealloc(void *q, size_t n) { void *p = realloc(q, n ? n : 1); if (!p) die("out of memory (%zu bytes)", n); return p; }
static void *xcalloc(size_t n, size_t m) { void *p = calloc(n ? n : 1, m ? m : 1); if (!p) die("out of memory"); return p; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

/* ---------- reading bytes ---------- */
typedef struct { const u8 *p, *e; } R;
static void trunc_err(void) { die("unexpected end of data while decoding"); }
static inline u64 ru(R *r) {
    u64 v = 0; int s = 0;
    for (;;) {
        if (r->p >= r->e) trunc_err();
        u8 b = *r->p++;
        v |= (u64)(b & 127) << s; s += 7;
        if (b < 128) return v;
        if (s > 63) die("integer too large");
    }
}
static inline i64 rs(R *r) { u64 v = ru(r); return (v & 1) ? -(i64)(v >> 1) : (i64)(v >> 1); }
static inline u8 rb(R *r) { if (r->p >= r->e) trunc_err(); return *r->p++; }
static inline const u8 *rstr(R *r, u64 *n) {
    *n = ru(r);
    if ((u64)(r->e - r->p) < *n) trunc_err();
    const u8 *s = r->p; r->p += *n; return s;
}
static double rreal(R *r) {
    u64 t = ru(r);
    if (t < 4) { double v = (double)ru(r); if (t >= 2) v = 1.0 / v; return (t & 1) ? -v : v; }
    if (t < 6) { double a = (double)ru(r), b = (double)ru(r); return (t & 1) ? -a / b : a / b; }
    if (t == 6) { float f; if (r->e - r->p < 4) trunc_err(); memcpy(&f, r->p, 4); r->p += 4; return f; }
    if (t == 7) { double f; if (r->e - r->p < 8) trunc_err(); memcpy(&f, r->p, 8); r->p += 8; return f; }
    die("real type %llu", (unsigned long long)t); return 0;
}
static const int DIRX[8] = {1, 0, -1, 0, 1, -1, -1, 1}, DIRY[8] = {0, 1, 0, -1, 1, 1, -1, -1};
static inline void gdelta(R *r, i64 *dx, i64 *dy) {
    u64 v = ru(r);
    if (!(v & 1)) { int d = (v >> 1) & 7; i64 m = (i64)(v >> 4); *dx = DIRX[d] * m; *dy = DIRY[d] * m; return; }
    i64 x = (i64)(v >> 2); if (v & 2) x = -x;
    *dx = x; *dy = rs(r);
}

/* ---------- arrays (repetition) ---------- */
typedef struct {
    int kind;                 /* 0 unset, 1 regular (nx, ny, two vectors), 2 list */
    u64 nx, ny; i64 ax, ay, bx, by;
    i64 *xs, *ys; u64 n, cap; /* list: offset of each element from the first (including 0,0 for the first) */
    i64 lx0, ly0, lx1, ly1;   /* range of the offsets */
} Rep;
static void rep_list_reserve(Rep *c, u64 n) {
    if (n > c->cap) { c->cap = n + n / 2 + 16; c->xs = xrealloc(c->xs, c->cap * 8); c->ys = xrealloc(c->ys, c->cap * 8); }
}
static void rep_range(Rep *c) {
    if (c->kind == 1) {
        i64 x[4] = {0, (i64)(c->nx - 1) * c->ax, (i64)(c->ny - 1) * c->bx, 0}, y[4] = {0, (i64)(c->nx - 1) * c->ay, (i64)(c->ny - 1) * c->by, 0};
        x[3] = x[1] + x[2]; y[3] = y[1] + y[2];
        c->lx0 = c->lx1 = 0; c->ly0 = c->ly1 = 0;
        for (int k = 1; k < 4; k++) { if (x[k] < c->lx0) c->lx0 = x[k]; if (x[k] > c->lx1) c->lx1 = x[k]; if (y[k] < c->ly0) c->ly0 = y[k]; if (y[k] > c->ly1) c->ly1 = y[k]; }
    } else {
        c->lx0 = c->lx1 = c->ly0 = c->ly1 = 0;
        for (u64 k = 0; k < c->n; k++) { if (c->xs[k] < c->lx0) c->lx0 = c->xs[k]; if (c->xs[k] > c->lx1) c->lx1 = c->xs[k]; if (c->ys[k] < c->ly0) c->ly0 = c->ys[k]; if (c->ys[k] > c->ly1) c->ly1 = c->ys[k]; }
    }
}
/* Read one repetition. Returns 0 = reuse the previous one (cur unchanged), 1 = new (written to cur). skip = just skip it. */
static int rd_rep(R *r, Rep *cur, int skip) {
    u64 t = ru(r);
    if (t == 0) return 0;
    Rep tmp; Rep *c = skip ? &tmp : cur;
    if (skip) memset(&tmp, 0, sizeof tmp);
    if (t == 1) { u64 a = ru(r), b = ru(r); i64 sx = (i64)ru(r), sy = (i64)ru(r); c->kind = 1; c->nx = a + 2; c->ny = b + 2; c->ax = sx; c->ay = 0; c->bx = 0; c->by = sy; }
    else if (t == 2) { u64 a = ru(r); i64 sx = (i64)ru(r); c->kind = 1; c->nx = a + 2; c->ny = 1; c->ax = sx; c->ay = 0; c->bx = 0; c->by = 0; }
    else if (t == 3) { u64 a = ru(r); i64 sy = (i64)ru(r); c->kind = 1; c->nx = 1; c->ny = a + 2; c->ax = 0; c->ay = 0; c->bx = 0; c->by = sy; }
    else if (t >= 4 && t <= 7) {
        u64 a = ru(r); i64 g = 1; if (t == 5 || t == 7) g = (i64)ru(r);
        if (!skip) { rep_list_reserve(c, a + 2); c->kind = 2; c->n = a + 2; c->xs[0] = c->ys[0] = 0; }
        i64 acc = 0;
        for (u64 k = 0; k <= a; k++) { acc += (i64)ru(r) * g; if (!skip) { if (t < 6) { c->xs[k + 1] = acc; c->ys[k + 1] = 0; } else { c->xs[k + 1] = 0; c->ys[k + 1] = acc; } } }
    }
    else if (t == 8) { u64 a = ru(r), b = ru(r); i64 nx, ny, mx, my; gdelta(r, &nx, &ny); gdelta(r, &mx, &my); c->kind = 1; c->nx = a + 2; c->ny = b + 2; c->ax = nx; c->ay = ny; c->bx = mx; c->by = my; }
    else if (t == 9) { u64 a = ru(r); i64 nx, ny; gdelta(r, &nx, &ny); c->kind = 1; c->nx = a + 2; c->ny = 1; c->ax = nx; c->ay = ny; c->bx = 0; c->by = 0; }
    else if (t == 10 || t == 11) {
        u64 a = ru(r); i64 g = 1; if (t == 11) g = (i64)ru(r);
        if (!skip) { rep_list_reserve(c, a + 2); c->kind = 2; c->n = a + 2; c->xs[0] = c->ys[0] = 0; }
        i64 ax = 0, ay = 0;
        for (u64 k = 0; k <= a; k++) { i64 dx, dy; gdelta(r, &dx, &dy); ax += dx * g; ay += dy * g; if (!skip) { c->xs[k + 1] = ax; c->ys[k + 1] = ay; } }
    }
    else die("repetition type %llu", (unsigned long long)t);
    if (!skip) rep_range(c);
    return 1;
}
/* bounding box of a point list (relative to its first point) */
static void rd_plist(R *r, i64 *b) {
    u64 t = ru(r), n = ru(r);
    i64 x = 0, y = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (t < 2) {
        int horiz = (t == 0);
        for (u64 k = 0; k < n; k++) { i64 v = rs(r); if (horiz) x += v; else y += v; horiz = !horiz; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
    } else if (t < 4) {
        for (u64 k = 0; k < n; k++) {
            u64 v = ru(r); int d; i64 m;
            if (t == 2) { d = v & 3; m = (i64)(v >> 2); } else { d = v & 7; m = (i64)(v >> 3); }
            x += DIRX[d] * m; y += DIRY[d] * m;
            if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
        }
    } else if (t < 6) {
        i64 ddx = 0, ddy = 0;
        for (u64 k = 0; k < n; k++) {
            i64 dx, dy; gdelta(r, &dx, &dy);
            if (t == 5) { ddx += dx; ddy += dy; dx = ddx; dy = ddy; }
            x += dx; y += dy;
            if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
        }
    } else die("point list type %llu", (unsigned long long)t);
    b[0] = x0; b[1] = y0; b[2] = x1; b[3] = y1;
}

/* ---------- properties ---------- */
typedef struct { int kind; u64 ref; const u8 *s; u64 n; i64 iv; double rv; } PVal;   /* kind: 0 none, 1 PROPSTRING reference, 2 string, 3 integer, 4 real */
/* Read a PROPERTY record (id 28). name_kind: 0 reuse, 1 reference number, 2 string. has_vals = 0 means reuse the last value list. v2 = second value. */
static void rd_prop(R *r, int *name_kind, u64 *name_ref, const u8 **name_s, u64 *name_n, int *has_vals, PVal *v2) {
    u8 info = rb(r);
    *name_kind = 0;
    if (info & 4) {
        if (info & 2) { *name_kind = 1; *name_ref = ru(r); }
        else { *name_kind = 2; *name_s = rstr(r, name_n); }
    }
    *has_vals = 0;
    if (!(info & 8)) {
        u64 n = info >> 4; if (n == 15) n = ru(r);
        *has_vals = 1; v2->kind = 0;
        for (u64 k = 0; k < n; k++) {
            u8 t = rb(r); PVal v; memset(&v, 0, sizeof v);
            if (t <= 7) { r->p--; v.kind = 4; v.rv = rreal(r); }
            else if (t == 8) { v.kind = 3; v.iv = (i64)ru(r); }
            else if (t == 9) { v.kind = 3; v.iv = rs(r); }
            else if (t <= 12) { v.kind = 2; v.s = rstr(r, &v.n); }
            else if (t <= 15) { v.kind = 1; v.ref = ru(r); }
            else die("property value type %d", t);
            if (k == 1) *v2 = v;
        }
    }
}

/* ---------- inflate ---------- */
#ifndef NO_ZLIB
/* Returns the number of bytes produced; outcap may be smaller than the real length (used to peek at the first bytes). */
static u64 inflate_raw(const u8 *in, u64 inlen, u8 *out, u64 outcap, int partial) {
    z_stream z; memset(&z, 0, sizeof z);
    if (inflateInit2(&z, -15) != Z_OK) die("inflateInit2 failed");
    u64 ip = 0, op = 0; int rc = Z_OK;
    while (rc != Z_STREAM_END && op < outcap) {
        u64 ci = inlen - ip, co = outcap - op;
        if (ci > (1u << 30)) ci = 1u << 30;
        if (co > (1u << 30)) co = 1u << 30;
        z.next_in = (Bytef *)(in + ip); z.avail_in = (uInt)ci; z.next_out = out + op; z.avail_out = (uInt)co;
        rc = inflate(&z, Z_NO_FLUSH);
        ip += ci - z.avail_in; op += co - z.avail_out;
        if (rc != Z_OK && rc != Z_STREAM_END) { if (partial && rc == Z_BUF_ERROR) break; die("compressed block is damaged (zlib %d)", rc); }
        if (ci == z.avail_in && co == z.avail_out) break;
    }
    inflateEnd(&z);
    if (!partial && rc != Z_STREAM_END) die("compressed block is shorter than declared");
    return op;
}
#else
/* Built-in deflate decoder (bit-by-bit Huffman decoding: simple but slow). */
typedef struct { const u8 *in; u64 inlen, ip; u32 bitbuf; int bitcnt; u8 *out; u64 outcap, op; int stop; } Inf;
typedef struct { short count[16], symbol[288]; } Huf;
static int inf_bits(Inf *s, int need) {
    u32 v = s->bitbuf;
    while (s->bitcnt < need) { if (s->ip >= s->inlen) die("compressed block is truncated"); v |= (u32)s->in[s->ip++] << s->bitcnt; s->bitcnt += 8; }
    s->bitbuf = v >> need; s->bitcnt -= need;
    return (int)(v & ((1u << need) - 1));
}
static int inf_decode(Inf *s, const Huf *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        code |= inf_bits(s, 1);
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
    }
    die("compressed block is damaged (bad code)"); return -1;
}
static void inf_construct(Huf *h, const short *length, int n) {
    short offs[16];
    for (int len = 0; len <= 15; len++) h->count[len] = 0;
    for (int sym = 0; sym < n; sym++) h->count[length[sym]]++;
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = offs[len] + h->count[len];
    for (int sym = 0; sym < n; sym++) if (length[sym] != 0) h->symbol[offs[length[sym]]++] = (short)sym;
}
static void inf_codes(Inf *s, const Huf *lencode, const Huf *distcode) {
    static const short lens[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const short dists[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const short dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        int sym = inf_decode(s, lencode);
        if (sym < 256) { if (s->op >= s->outcap) { s->stop = 1; return; } s->out[s->op++] = (u8)sym; }
        else if (sym == 256) return;
        else {
            sym -= 257; if (sym >= 29) die("compressed block is damaged (length)");
            int len = lens[sym] + inf_bits(s, lext[sym]);
            sym = inf_decode(s, distcode); if (sym >= 30) die("compressed block is damaged (distance)");
            u64 dist = (u64)dists[sym] + (u64)inf_bits(s, dext[sym]);
            if (dist > s->op) die("compressed block is damaged (distance too far)");
            while (len--) { if (s->op >= s->outcap) { s->stop = 1; return; } s->out[s->op] = s->out[s->op - dist]; s->op++; }
        }
    }
}
static u64 inflate_raw(const u8 *in, u64 inlen, u8 *out, u64 outcap, int partial) {
    static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    Inf s; memset(&s, 0, sizeof s); s.in = in; s.inlen = inlen; s.out = out; s.outcap = outcap;
    int last;
    do {
        last = inf_bits(&s, 1);
        int type = inf_bits(&s, 2);
        if (type == 0) {
            s.bitbuf = 0; s.bitcnt = 0;
            if (s.ip + 4 > s.inlen) die("compressed block is truncated");
            u32 len = s.in[s.ip] | (s.in[s.ip + 1] << 8); s.ip += 4;
            if (s.ip + len > s.inlen) die("compressed block is truncated");
            for (u32 k = 0; k < len; k++) { if (s.op >= s.outcap) { s.stop = 1; break; } s.out[s.op++] = s.in[s.ip++]; }
        } else if (type == 1 || type == 2) {
            Huf lc, dc; short lengths[320];
            if (type == 1) {
                int sym = 0;
                for (; sym < 144; sym++) lengths[sym] = 8;
                for (; sym < 256; sym++) lengths[sym] = 9;
                for (; sym < 280; sym++) lengths[sym] = 7;
                for (; sym < 288; sym++) lengths[sym] = 8;
                inf_construct(&lc, lengths, 288);
                for (sym = 0; sym < 30; sym++) lengths[sym] = 5;
                inf_construct(&dc, lengths, 30);
            } else {
                int nlen = inf_bits(&s, 5) + 257, ndist = inf_bits(&s, 5) + 1, ncode = inf_bits(&s, 4) + 4, idx;
                if (nlen > 286 || ndist > 30) die("compressed block is damaged (counts)");
                for (idx = 0; idx < ncode; idx++) lengths[order[idx]] = (short)inf_bits(&s, 3);
                for (; idx < 19; idx++) lengths[order[idx]] = 0;
                inf_construct(&lc, lengths, 19);
                idx = 0;
                while (idx < nlen + ndist) {
                    int sym = inf_decode(&s, &lc);
                    if (sym < 16) lengths[idx++] = (short)sym;
                    else {
                        int len = 0, rpt;
                        if (sym == 16) { if (idx == 0) die("compressed block is damaged (repeat)"); len = lengths[idx - 1]; rpt = 3 + inf_bits(&s, 2); }
                        else if (sym == 17) rpt = 3 + inf_bits(&s, 3);
                        else rpt = 11 + inf_bits(&s, 7);
                        if (idx + rpt > nlen + ndist) die("compressed block is damaged (too many lengths)");
                        while (rpt--) lengths[idx++] = (short)len;
                    }
                }
                inf_construct(&lc, lengths, nlen);
                inf_construct(&dc, lengths + nlen, ndist);
            }
            inf_codes(&s, &lc, &dc);
        } else die("compressed block is damaged (block type)");
        if (s.stop) break;
    } while (!last);
    if (!partial && s.stop && s.op < outcap) die("compressed block is damaged");
    return s.op;
}
#endif

/* ---------- parallel loop ---------- */
typedef void (*TaskFn)(void *ctx, u64 i, int tid);
typedef struct { TaskFn fn; void *ctx; u64 n; u64 next; pthread_mutex_t mu; int tid; } Par;
typedef struct { Par *p; int tid; } ParArg;
static void *par_worker(void *a) {
    ParArg *pa = a; Par *p = pa->p;
    for (;;) {
        pthread_mutex_lock(&p->mu); u64 i = p->next++; pthread_mutex_unlock(&p->mu);
        if (i >= p->n) break;
        p->fn(p->ctx, i, pa->tid);
    }
    return NULL;
}
static int g_jobs = 1;
static void par_for(u64 n, TaskFn fn, void *ctx) {
    if (n == 0) return;
    int nt = g_jobs; if ((u64)nt > n) nt = (int)n;
    Par p; p.fn = fn; p.ctx = ctx; p.n = n; p.next = 0; pthread_mutex_init(&p.mu, NULL);
    if (nt <= 1) { ParArg a = {&p, 0}; par_worker(&a); return; }
    pthread_t *th = xmalloc(sizeof(pthread_t) * nt); ParArg *args = xmalloc(sizeof(ParArg) * nt);
    for (int t = 0; t < nt; t++) { args[t].p = &p; args[t].tid = t; if (pthread_create(&th[t], NULL, par_worker, &args[t])) die("cannot start thread"); }
    for (int t = 0; t < nt; t++) pthread_join(th[t], NULL);
    free(th); free(args); pthread_mutex_destroy(&p.mu);
}

/* ---------- data ---------- */
#define NOCELL 0xFFFFFFFFu
typedef struct { u32 child; u8 ori; u8 pad[3]; u64 name; u64 rep; i64 x, y; } Place;   /* 40 bytes. rep, name: 0 = none; while reading index + 1, in the file name = string-table offset, rep = array record + 1 */
typedef struct { u64 nx, ny; i64 ax, ay, bx, by; } RepRec;                              /* 48 bytes */
typedef struct { int kind; u64 off, clen, ulen; } Seg;                                  /* kind 0 uncompressed, 1 compressed block */
/* shapes: one box per shape on the layers given with --shapes */
#define MAXSHL 16
typedef struct { i64 b[4]; u32 li, pad; } ShRaw;
/* per (cell, layer): n boxes starting at s0; the first nbig are larger than 4 tiles, the rest are sorted by the bucket of their lower-left corner.
   own = box of the cell's own shapes; sub = own plus everything below; margin = how far a child's sub box sticks out of the child's cell box. */
typedef struct { u64 s0, n, nbig, goff; i64 ox, oy, tile; i64 own[4], sub[4], margin; u32 gnx, gny, has_own, has_sub; } ShCell;
typedef struct { u64 nlayer, nshape, ngoff, approx, off_lay, off_cell, off_box, off_goff; } ShHead;
/* a shape whose box is not its outline: shapes sh[sh0 .. sh0+cnt) of the cell share one outline of np polygons (first polygon p0, first vertex v0);
   vertices are relative to the record origin, and the origin of shape k is (sh[k].b[0] - bx0, sh[k].b[1] - by0). np = 0: only the box is known. */
typedef struct { u64 sh0, cnt, v0; i64 bx0, by0; u32 p0, np; } OddRec;
typedef struct { i64 x, y; u64 ref; char *s; u32 layer, type; int kind; } TextRec;
/* one row of the outline table: the box (cell coordinates) of one or more shapes that are not their box, and their outline as text
   "[[[x,y],...],...]" at soff in the string area (slen = 0: only the box is known) */
typedef struct { u64 cell, li; i64 b[4]; u64 soff, slen; } OddRow;   /* kind 1: TEXTSTRING number in ref, 2: the string itself in s */
/* one text of the layout, as stored in the index file (build --shapes): its cell, text layer and type, the point in cell coordinates, the string at soff in the text strings */
typedef struct { u64 cell; u32 layer, type; i64 x, y; u64 soff; } TextRow;
typedef struct { int kind; u64 ref; char *s; u64 n; } NameVal;                          /* instance name: 1 PROPSTRING reference, 2 string */
typedef struct {
    int key_kind; u64 key_ref; char *name;     /* CELL record: 1 by reference number, 2 by name. name = the final name */
    Seg *segs; u32 nseg; u64 usize; int ghost;
    u8 *buf; u64 buflen; int owns;             /* inflated content */
    Place *pl; u64 npl, cpl;
    RepRec *reps; u64 nrep, crep;
    NameVal *nv; u64 nnv, cnv;
    char **strs; u32 *strlen_; u32 nstr, cstr; /* child cells referenced by name */
    u8 *ckind;                                 /* per placement: child is a reference number (0) or an index into strs (1) */
    int has_bb, has_ab; i64 bb[4], ab[4];
    u64 skipped, nflat;
    i64 ext[4]; int src;
    /* index */
    i64 gx0, gy0, tile; u32 gnx, gny; u64 *goff; u32 *gent; u64 ngent; u32 *big; u64 nbig;
    ShRaw *sh; u64 nsh, csh, approx; ShCell *shc; i64 *shb; u64 *shgo; u64 nshgo;
    OddRec *odd; u64 nodd, codd; i64 *gv; u64 ngv, cgv; u32 *gpn; u64 ngp, cgp;   /* outlines (only with want_geo) */
    TextRec *txt; u64 ntxt, ctxt;
    OddRow *orow; u64 norow; char *ostr; u64 nostr, costr;                          /* outline rows for the index file (build --shapes) */                                                   /* text records (only with want_text) */
    int state;
} Cell;
typedef struct { const u8 *s; u64 n; } Str;
typedef struct {
    const u8 *d; u64 n; double unit;
    Cell *cells; u32 ncell, ccell;
    Seg *tabs; u32 ntab, ctab;
    Str *cellname; u64 ncellname;      /* reference number -> name */
    Str *propstr; u64 npropstr;
    u8 *prop_target; u64 nprop_target;  /* is this PROPNAME reference S_GDS_PROPERTY */
    int layer, dtype;
    int nshl; u64 shl[MAXSHL][2];
    int want_geo, want_text; Str *textstr; u64 ntextstr;   /* TEXTSTRING number -> string */
    u32 *byref; u64 nbyref;             /* CELLNAME reference number -> cell index */
    u32 *hash; u64 hmask;               /* name -> cell index */
    u8 **keep; u32 nkeep, ckeep;        /* inflated name-table buffers; strings point into them, so they must stay alive */
    pthread_mutex_t mu;
} Ctx;

/* Skip one record (an uncompressed top-level record, or a record inside a cell that we do not need). */
static void skip_record(R *r, u8 rid) {
    u64 n;
    switch (rid) {
    case 0: case 15: case 16: break;
    case 3: case 5: case 7: case 9: rstr(r, &n); break;
    case 4: case 6: case 8: case 10: rstr(r, &n); ru(r); break;
    case 11: case 12:
        rstr(r, &n);
        for (int k = 0; k < 2; k++) { u64 t = ru(r); if (t >= 1 && t <= 3) ru(r); else if (t == 4) { ru(r); ru(r); } }
        break;
    case 13: ru(r); break;
    case 14: rstr(r, &n); break;
    case 30: ru(r); rstr(r, &n); break;
    case 31: ru(r); rstr(r, &n); ru(r); break;
    case 28: { int nk, hv; u64 nr, nn; const u8 *ns; PVal v; rd_prop(r, &nk, &nr, &ns, &nn, &hv, &v); break; }
    case 29: break;
    case 17: case 18: {
        u8 info = rb(r);
        if (info & 128) { if (info & 64) ru(r); else rstr(r, &n); }
        if (rid == 18) { if (info & 4) rreal(r); if (info & 2) rreal(r); }
        if (info & 32) ru(r);
        if (info & 16) ru(r);
        if (info & 8) rd_rep(r, NULL, 1);
        break; }
    case 19: {
        u8 info = rb(r);
        if (info & 64) { if (info & 32) ru(r); else rstr(r, &n); }
        if (info & 1) ru(r); if (info & 2) ru(r); if (info & 16) ru(r); if (info & 8) ru(r);
        if (info & 4) rd_rep(r, NULL, 1);
        break; }
    case 20: {
        u8 info = rb(r);
        if (info & 1) ru(r); if (info & 2) ru(r); if (info & 64) ru(r); if ((info & 32) && !(info & 128)) ru(r);
        if (info & 16) ru(r); if (info & 8) ru(r);
        if (info & 4) rd_rep(r, NULL, 1);
        break; }
    case 21: {
        u8 info = rb(r); i64 b[4];
        if (info & 1) ru(r); if (info & 2) ru(r); if (info & 32) rd_plist(r, b);
        if (info & 16) ru(r); if (info & 8) ru(r);
        if (info & 4) rd_rep(r, NULL, 1);
        break; }
    case 22: {
        u8 info = rb(r); i64 b[4];
        if (info & 1) ru(r); if (info & 2) ru(r); if (info & 64) ru(r);
        if (info & 128) { u8 e = rb(r); if ((e & 12) == 12) ru(r); if ((e & 3) == 3) ru(r); }
        if (info & 32) rd_plist(r, b);
        if (info & 16) ru(r); if (info & 8) ru(r);
        if (info & 4) rd_rep(r, NULL, 1);
        break; }
    case 23: case 24: case 25: case 26: case 27: {
        u8 info = rb(r);
        if (info & 1) ru(r); if (info & 2) ru(r);
        if (rid == 27) { if (info & 32) ru(r); }
        else {
            if (rid == 26 && (info & 128)) ru(r);
            if (info & 64) ru(r); if (info & 32) ru(r);
            if (rid == 23) { ru(r); ru(r); } else if (rid != 26) ru(r);
        }
        if (info & 16) ru(r); if (info & 8) ru(r);
        if (info & 4) rd_rep(r, NULL, 1);
        break; }
    case 32: ru(r); rstr(r, &n); break;
    case 33: {
        u8 info = rb(r); ru(r);
        if (info & 1) ru(r); if (info & 2) ru(r);
        rstr(r, &n);
        if (info & 16) ru(r); if (info & 8) ru(r);
        if (info & 4) rd_rep(r, NULL, 1);
        break; }
    default: die("unknown record %d", rid);
    }
}
static int is_table_rid(u8 rid) { return (rid >= 3 && rid <= 12) || rid == 30 || rid == 31; }

/* ---------- 1 scan ---------- */
static Cell *new_cell(Ctx *c) {
    if (c->ncell == c->ccell) { c->ccell = c->ccell ? c->ccell * 2 : 1024; c->cells = xrealloc(c->cells, sizeof(Cell) * c->ccell); }
    Cell *x = &c->cells[c->ncell++]; memset(x, 0, sizeof *x); return x;
}
static void add_seg(Seg **v, u32 *n, int kind, u64 off, u64 clen, u64 ulen) {
    if ((*n & (*n + 1)) == 0) *v = xrealloc(*v, sizeof(Seg) * ((size_t)(*n + 1) * 2));
    Seg s = {kind, off, clen, ulen}; (*v)[(*n)++] = s;
}
static void scan_top(Ctx *c) {
    R r = {c->d, c->d + c->n};
    if (c->n < 14 || memcmp(c->d, "%SEMI-OASIS\r\n", 13)) die("not an OASIS file");
    r.p += 13;
    if (rb(&r) != 1) die("START record expected");
    u64 n; rstr(&r, &n);
    c->unit = rreal(&r);
    if (ru(&r) == 0) for (int k = 0; k < 12; k++) ru(&r);
    long cur = -1; u64 run = 0; int inrun = 0; long runowner = -2;
#define FLUSH(endp) do { if (inrun && (u64)(endp) > run) { if (runowner < 0) add_seg(&c->tabs, &c->ntab, 0, run, (u64)(endp) - run, (u64)(endp) - run); \
        else { Cell *q = &c->cells[runowner]; add_seg(&q->segs, &q->nseg, 0, run, (u64)(endp) - run, (u64)(endp) - run); q->usize += (u64)(endp) - run; } } inrun = 0; } while (0)
    while (r.p < r.e) {
        u64 s = (u64)(r.p - c->d);
        u8 rid = rb(&r);
        if (rid == 34) {
            FLUSH(s);
            u64 ct = ru(&r), un = ru(&r), cn = ru(&r);
            if (ct != 0) die("CBLOCK compression type %llu not supported", (unsigned long long)ct);
            if ((u64)(r.e - r.p) < cn) trunc_err();
            long owner = cur;
            if (cur >= 0) {
                u8 first; u64 take = cn < 4096 ? cn : 4096;
                if (inflate_raw(r.p, take, &first, 1, 1) == 1 && is_table_rid(first)) owner = cur = -1;
            }
            u64 off = (u64)(r.p - c->d);
            if (owner < 0) add_seg(&c->tabs, &c->ntab, 1, off, cn, un);
            else { Cell *q = &c->cells[owner]; add_seg(&q->segs, &q->nseg, 1, off, cn, un); q->usize += un; }
            r.p += cn;
        } else if (rid == 13 || rid == 14) {
            FLUSH(s);
            Cell *q = new_cell(c);
            if (rid == 13) { q->key_kind = 1; q->key_ref = ru(&r); }
            else { u64 ln; const u8 *nm = rstr(&r, &ln); q->key_kind = 2; q->name = xmalloc(ln + 1); memcpy(q->name, nm, ln); q->name[ln] = 0; }
            cur = (long)c->ncell - 1;
        } else if (rid == 2) { FLUSH(s); break; }
        else if (rid == 1) die("unexpected START record");
        else {
            if (is_table_rid(rid) && cur >= 0) { FLUSH(s); cur = -1; }
            if (!inrun || runowner != cur) { FLUSH(s); inrun = 1; run = s; runowner = cur; }
            skip_record(&r, rid);
        }
    }
#undef FLUSH
}

/* ---------- 2 name tables ---------- */
static void grow_str(Str **v, u64 *n, u64 need) {
    if (need > *n) { u64 old = *n, nn = need + need / 2 + 64; *v = xrealloc(*v, sizeof(Str) * nn); memset(*v + old, 0, sizeof(Str) * (nn - old)); *n = nn; }
}
static void read_tables(Ctx *c) {
    u64 nx_cell = 0, nx_prop = 0, nx_pstr = 0, hi_cell = 0, hi_pstr = 0;
    u64 cap_cell = 0, cap_pstr = 0, cap_pn = 0, nx_text = 0, cap_text = 0;
    for (u32 t = 0; t < c->ntab; t++) {
        Seg *sg = &c->tabs[t]; const u8 *b; u64 bn;
        if (sg->kind == 1) {
            u8 *buf = xmalloc(sg->ulen);
            bn = inflate_raw(c->d + sg->off, sg->clen, buf, sg->ulen, 0); b = buf;
            if (c->nkeep == c->ckeep) { c->ckeep = c->ckeep ? c->ckeep * 2 : 16; c->keep = xrealloc(c->keep, sizeof(u8 *) * c->ckeep); }
            c->keep[c->nkeep++] = buf;
        } else { b = c->d + sg->off; bn = sg->clen; }
        R r = {b, b + bn};
        while (r.p < r.e) {
            u8 rid = rb(&r); u64 ln; const u8 *s;
            if (rid == 3 || rid == 4) {
                s = rstr(&r, &ln); u64 ref = (rid == 4) ? ru(&r) : nx_cell++;
                grow_str(&c->cellname, &cap_cell, ref + 1); c->cellname[ref].s = s; c->cellname[ref].n = ln; if (ref + 1 > hi_cell) hi_cell = ref + 1;
            } else if (rid == 7 || rid == 8) {
                s = rstr(&r, &ln); u64 ref = (rid == 8) ? ru(&r) : nx_prop++;
                if (ref + 1 > cap_pn) { u64 nn = ref + ref / 2 + 64; c->prop_target = xrealloc(c->prop_target, nn); memset(c->prop_target + cap_pn, 0, nn - cap_pn); cap_pn = nn; }
                c->prop_target[ref] = (ln == 14 && !memcmp(s, "S_GDS_PROPERTY", 14));
                if (ref + 1 > c->nprop_target) c->nprop_target = ref + 1;
            } else if (rid == 9 || rid == 10) {
                s = rstr(&r, &ln); u64 ref = (rid == 10) ? ru(&r) : nx_pstr++;
                grow_str(&c->propstr, &cap_pstr, ref + 1); c->propstr[ref].s = s; c->propstr[ref].n = ln; if (ref + 1 > hi_pstr) hi_pstr = ref + 1;
            } else if (rid == 5 || rid == 6) {
                s = rstr(&r, &ln); u64 ref = (rid == 6) ? ru(&r) : nx_text++;
                grow_str(&c->textstr, &cap_text, ref + 1); c->textstr[ref].s = s; c->textstr[ref].n = ln; if (ref + 1 > c->ntextstr) c->ntextstr = ref + 1;
            } else skip_record(&r, rid);
        }
    }
    c->ncellname = hi_cell; c->npropstr = hi_pstr;
}

/* ---------- 3 decode ---------- */
static void cell_reserve_pl(Cell *q, u64 need) {
    if (q->npl + need > q->cpl) {
        u64 nc = q->cpl ? q->cpl * 2 : 64; while (nc < q->npl + need) nc *= 2;
        q->pl = xrealloc(q->pl, sizeof(Place) * nc); q->ckind = xrealloc(q->ckind, nc); q->cpl = nc;
    }
}
static u32 cell_str(Cell *q, const u8 *s, u64 n) {
    for (u32 k = q->nstr; k-- > 0;) if (q->strlen_[k] == n && !memcmp(q->strs[k], s, n)) return k;
    if (q->nstr == q->cstr) { q->cstr = q->cstr ? q->cstr * 2 : 8; q->strs = xrealloc(q->strs, sizeof(char *) * q->cstr); q->strlen_ = xrealloc(q->strlen_, sizeof(u32) * q->cstr); }
    q->strs[q->nstr] = xmalloc(n + 1); memcpy(q->strs[q->nstr], s, n); q->strs[q->nstr][n] = 0; q->strlen_[q->nstr] = (u32)n;
    return q->nstr++;
}
static inline void box_add(int *has, i64 *b, i64 x0, i64 y0, i64 x1, i64 y1) {
    if (!*has) { b[0] = x0; b[1] = y0; b[2] = x1; b[3] = y1; *has = 1; }
    else { if (x0 < b[0]) b[0] = x0; if (y0 < b[1]) b[1] = y0; if (x1 > b[2]) b[2] = x1; if (y1 > b[3]) b[3] = y1; }
}
static inline int sh_li(const Ctx *c, u64 gl, u64 gd) { for (int k = 0; k < c->nshl; k++) if (c->shl[k][0] == gl && c->shl[k][1] == gd) return k; return -1; }
static inline void sh_push(Cell *q, int li, i64 x0, i64 y0, i64 x1, i64 y1) {
    if (q->nsh == q->csh) { q->csh = q->csh ? q->csh * 2 : 64; q->sh = xrealloc(q->sh, sizeof(ShRaw) * q->csh); }
    ShRaw *s = &q->sh[q->nsh++]; s->b[0] = x0; s->b[1] = y0; s->b[2] = x1; s->b[3] = y1; s->li = (u32)li; s->pad = 0;
}
/* b = box relative to the record's x, y; rp = repetition or NULL */
static void sh_emit(Cell *q, int li, const i64 *b, i64 gx, i64 gy, const Rep *rp) {
    if (!rp || rp->kind == 0) { sh_push(q, li, gx + b[0], gy + b[1], gx + b[2], gy + b[3]); return; }
    if (rp->kind == 1) {
        for (u64 j = 0; j < rp->ny; j++) for (u64 i = 0; i < rp->nx; i++) {
            i64 x = gx + (i64)i * rp->ax + (i64)j * rp->bx, y = gy + (i64)i * rp->ay + (i64)j * rp->by;
            sh_push(q, li, x + b[0], y + b[1], x + b[2], y + b[3]);
        }
    } else for (u64 k = 0; k < rp->n; k++) sh_push(q, li, gx + rp->xs[k] + b[0], gy + rp->ys[k] + b[1], gx + rp->xs[k] + b[2], gy + rp->ys[k] + b[3]);
}
/* point list -> the points themselves (relative to the first point, which is not stored) */
static void rd_plist_pts(R *r, i64 **px, i64 **py, u64 *pn, u64 *pcap) {
    u64 t = ru(r), n = ru(r); i64 x = 0, y = 0;
    if (n > (u64)(r->e - r->p)) trunc_err();
    if (n > *pcap) { *pcap = n + 16; *px = xrealloc(*px, *pcap * 8); *py = xrealloc(*py, *pcap * 8); }
    *pn = n;
    if (t < 2) {
        int horiz = (t == 0);
        for (u64 k = 0; k < n; k++) { i64 v = rs(r); if (horiz) x += v; else y += v; horiz = !horiz; (*px)[k] = x; (*py)[k] = y; }
    } else if (t < 4) {
        for (u64 k = 0; k < n; k++) {
            u64 v = ru(r); int d; i64 m;
            if (t == 2) { d = v & 3; m = (i64)(v >> 2); } else { d = v & 7; m = (i64)(v >> 3); }
            x += DIRX[d] * m; y += DIRY[d] * m; (*px)[k] = x; (*py)[k] = y;
        }
    } else if (t < 6) {
        i64 ddx = 0, ddy = 0;
        for (u64 k = 0; k < n; k++) {
            i64 dx, dy; gdelta(r, &dx, &dy);
            if (t == 5) { ddx += dx; ddy += dy; dx = ddx; dy = ddy; }
            x += dx; y += dy; (*px)[k] = x; (*py)[k] = y;
        }
    } else die("point list type %llu", (unsigned long long)t);
}
/* box of a path relative to its first point. hw = half width, es / ee = extension at the start / end.
   Returns 1 when exact (every segment horizontal or vertical); with a slanted segment the box is an outer bound and 0 is returned. */
static int path_box(const i64 *px, const i64 *py, u64 n, i64 hw, i64 es, i64 ee, i64 *o) {
    u64 nseg = 0; int slant = 0; i64 qx = 0, qy = 0;
    for (u64 k = 0; k < n; k++) { if (px[k] != qx || py[k] != qy) { nseg++; if (px[k] != qx && py[k] != qy) slant = 1; } qx = px[k]; qy = py[k]; }
    if (!nseg) { o[0] = -(hw > es ? hw : es); o[1] = -hw; o[2] = hw > ee ? hw : ee; o[3] = hw; return 1; }
    if (slant) {
        i64 m = es > ee ? es : ee; if (m < 0) m = 0; m += 3 * hw;    /* a slanted end reaches (extension + half width); the tip of a corner at multiples of 45 degrees reaches about 2.6 half widths */
        i64 x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        for (u64 k = 0; k < n; k++) { if (px[k] < x0) x0 = px[k]; if (px[k] > x1) x1 = px[k]; if (py[k] < y0) y0 = py[k]; if (py[k] > y1) y1 = py[k]; }
        o[0] = x0 - m; o[1] = y0 - m; o[2] = x1 + m; o[3] = y1 + m; return 0;
    }
    int has = 0; u64 si = 0; qx = qy = 0;
    for (u64 k = 0; k < n; k++) {
        i64 x = px[k], y = py[k];
        if (x == qx && y == qy) continue;
        i64 a = si == 0 ? es : hw, b = si == nseg - 1 ? ee : hw;     /* an inner corner is a square joint: each segment reaches half a width further */
        if (y == qy) { if (x > qx) box_add(&has, o, qx - a, qy - hw, x + b, qy + hw); else box_add(&has, o, x - b, qy - hw, qx + a, qy + hw); }
        else { if (y > qy) box_add(&has, o, qx - hw, qy - a, qx + hw, y + b); else box_add(&has, o, qx - hw, y - b, qx + hw, qy + a); }
        si++; qx = x; qy = y;
    }
    return 1;
}
/* ---------- real outlines and text (used by the connectivity check) ---------- */
static void gv_push(Cell *q, i64 x, i64 y) {
    if (q->ngv + 2 > q->cgv) { q->cgv = q->cgv ? q->cgv * 2 : 64; q->gv = xrealloc(q->gv, 8 * q->cgv); }
    q->gv[q->ngv++] = x; q->gv[q->ngv++] = y;
}
/* the shapes pushed since sh0 are not their box; b = their box relative to the record origin */
static OddRec *odd_new(Cell *q, u64 sh0, const i64 *b) {
    if (q->nodd == q->codd) { q->codd = q->codd ? q->codd * 2 : 16; q->odd = xrealloc(q->odd, sizeof(OddRec) * q->codd); }
    OddRec *o = &q->odd[q->nodd++]; o->sh0 = sh0; o->cnt = q->nsh - sh0; o->v0 = q->ngv / 2; o->p0 = (u32)q->ngp; o->np = 0; o->bx0 = b[0]; o->by0 = b[1];
    return o;
}
static void odd_poly(Cell *q, OddRec *o, const i64 *vx, const i64 *vy, u32 n) {
    for (u32 k = 0; k < n; k++) gv_push(q, vx[k], vy[k]);
    if (q->ngp == q->cgp) { q->cgp = q->cgp ? q->cgp * 2 : 16; q->gpn = xrealloc(q->gpn, 4 * q->cgp); }
    q->gpn[q->ngp++] = n; o->np++;
}
/* four vertices that are exactly the four corners of the box: the box is the outline */
static int poly_is_box(const i64 *vx, const i64 *vy, u64 n, const i64 *b) {
    if (n != 4) return 0;
    int seen = 0;
    for (int k = 0; k < 4; k++) {
        int cx = vx[k] == b[0] ? 0 : vx[k] == b[2] ? 1 : -1, cy = vy[k] == b[1] ? 0 : vy[k] == b[3] ? 1 : -1;
        if (cx < 0 || cy < 0) return 0;
        seen |= 1 << (cx * 2 + cy);
        if (b[0] == b[2] || b[1] == b[3]) return 0;
    }
    return seen == 15;
}
/* polygon point list -> every vertex, starting with (0,0). The two all-manhattan forms leave out the last vertex; it is added here. */
static void rd_plist_poly(R *r, i64 **px, i64 **py, u64 *pn, u64 *pcap) {
    u64 t = r->p < r->e ? *r->p : 9;
    rd_plist_pts(r, px, py, pn, pcap);
    u64 n = *pn;
    if (n + 2 > *pcap) { *pcap = n + 16; *px = xrealloc(*px, *pcap * 8); *py = xrealloc(*py, *pcap * 8); }
    memmove(*px + 1, *px, n * 8); memmove(*py + 1, *py, n * 8); (*px)[0] = 0; (*py)[0] = 0; n++;
    if (t < 2 && n > 1) {
        int last_vertical = (((n - 1) % 2 == 0) == (t == 0));
        if (last_vertical) { (*px)[n] = 0; (*py)[n] = (*py)[n - 1]; } else { (*px)[n] = (*px)[n - 1]; (*py)[n] = 0; }
        n++;
    }
    *pn = n;
}
/* a path whose segments are all horizontal or vertical -> one rectangle per segment (same arithmetic as path_box). Nothing is added for a slanted path. */
static void path_polys(Cell *q, OddRec *o, const i64 *px, const i64 *py, u64 n, i64 hw, i64 es, i64 ee) {
    u64 nseg = 0; i64 qx = 0, qy = 0;
    for (u64 k = 0; k < n; k++) { if (px[k] != qx || py[k] != qy) { nseg++; if (px[k] != qx && py[k] != qy) return; } qx = px[k]; qy = py[k]; }
    if (!nseg) return;
    u64 si = 0; qx = qy = 0;
    for (u64 k = 0; k < n; k++) {
        i64 x = px[k], y = py[k], b[4];
        if (x == qx && y == qy) continue;
        i64 a = si == 0 ? es : hw, e = si == nseg - 1 ? ee : hw;
        if (y == qy) { if (x > qx) { b[0] = qx - a; b[2] = x + e; } else { b[0] = x - e; b[2] = qx + a; } b[1] = qy - hw; b[3] = qy + hw; }
        else { if (y > qy) { b[1] = qy - a; b[3] = y + e; } else { b[1] = y - e; b[3] = qy + a; } b[0] = qx - hw; b[2] = qx + hw; }
        i64 vx[4] = {b[0], b[2], b[2], b[0]}, vy[4] = {b[1], b[1], b[3], b[3]};
        odd_poly(q, o, vx, vy, 4);
        si++; qx = x; qy = y;
    }
}
/* vertices of a CTRAPEZOID of type t (w, h already completed); 0 when the type is a plain rectangle */
static u32 ctrap_poly(u64 t, i64 w, i64 h, i64 *vx, i64 *vy) {
    u32 n = 0;
    switch (t) {
    case 0: n = 4; vx[0] = 0; vy[0] = 0; vx[1] = 0; vy[1] = h; vx[2] = w - h; vy[2] = h; vx[3] = w; vy[3] = 0; break;
    case 1: n = 4; vx[0] = 0; vy[0] = 0; vx[1] = 0; vy[1] = h; vx[2] = w; vy[2] = h; vx[3] = w - h; vy[3] = 0; break;
    case 2: n = 4; vx[0] = 0; vy[0] = 0; vx[1] = h; vy[1] = h; vx[2] = w; vy[2] = h; vx[3] = w; vy[3] = 0; break;
    case 3: n = 4; vx[0] = h; vy[0] = 0; vx[1] = 0; vy[1] = h; vx[2] = w; vy[2] = h; vx[3] = w; vy[3] = 0; break;
    case 4: n = 4; vx[0] = 0; vy[0] = 0; vx[1] = h; vy[1] = h; vx[2] = w - h; vy[2] = h; vx[3] = w; vy[3] = 0; break;
    case 5: n = 4; vx[0] = h; vy[0] = 0; vx[1] = 0; vy[1] = h; vx[2] = w; vy[2] = h; vx[3] = w - h; vy[3] = 0; break;
    case 6: n = 4; vx[0] = 0; vy[0] = 0; vx[1] = h; vy[1] = h; vx[2] = w; vy[2] = h; vx[3] = w - h; vy[3] = 0; break;
    case 7: n = 4; vx[0] = h; vy[0] = 0; vx[1] = 0; vy[1] = h; vx[2] = w - h; vy[2] = h; vx[3] = w; vy[3] = 0; break;
    case 8: n = 4; vx[0] = 0; vy[0] = 0; vx[1] = 0; vy[1] = h; vx[2] = w; vy[2] = h - w; vx[3] = w; vy[3] = 0; break;
    case 9: n = 4; vx[0] = 0; vy[0] = 0; vx[1] = 0; vy[1] = h - w; vx[2] = w; vy[2] = h; vx[3] = w; vy[3] = 0; break;
    case 10: n = 4; vx[0] = 0; vy[0] = 0; vx[1] = 0; vy[1] = h; vx[2] = w; vy[2] = h; vx[3] = w; vy[3] = w; break;
    case 11: n = 4; vx[0] = 0; vy[0] = w; vx[1] = 0; vy[1] = h; vx[2] = w; vy[2] = h; vx[3] = w; vy[3] = 0; break;
    case 12: n = 4; vx[0] = 0; vy[0] = 0; vx[1] = 0; vy[1] = h; vx[2] = w; vy[2] = h - w; vx[3] = w; vy[3] = w; break;
    case 13: n = 4; vx[0] = 0; vy[0] = w; vx[1] = 0; vy[1] = h - w; vx[2] = w; vy[2] = h; vx[3] = w; vy[3] = 0; break;
    case 14: n = 4; vx[0] = 0; vy[0] = 0; vx[1] = 0; vy[1] = h - w; vx[2] = w; vy[2] = h; vx[3] = w; vy[3] = w; break;
    case 15: n = 4; vx[0] = 0; vy[0] = w; vx[1] = 0; vy[1] = h; vx[2] = w; vy[2] = h - w; vx[3] = w; vy[3] = 0; break;
    case 16: n = 3; vx[0] = 0; vy[0] = 0; vx[1] = 0; vy[1] = w; vx[2] = w; vy[2] = 0; break;
    case 17: n = 3; vx[0] = 0; vy[0] = 0; vx[1] = 0; vy[1] = w; vx[2] = w; vy[2] = w; break;
    case 18: n = 3; vx[0] = 0; vy[0] = 0; vx[1] = w; vy[1] = w; vx[2] = w; vy[2] = 0; break;
    case 19: n = 3; vx[0] = 0; vy[0] = w; vx[1] = w; vy[1] = w; vx[2] = w; vy[2] = 0; break;
    case 20: n = 3; vx[0] = 0; vy[0] = 0; vx[1] = h; vy[1] = h; vx[2] = 2 * h; vy[2] = 0; break;
    case 21: n = 3; vx[0] = 0; vy[0] = h; vx[1] = 2 * h; vy[1] = h; vx[2] = h; vy[2] = 0; break;
    case 22: n = 3; vx[0] = 0; vy[0] = 0; vx[1] = 0; vy[1] = 2 * w; vx[2] = w; vy[2] = w; break;
    case 23: n = 3; vx[0] = 0; vy[0] = w; vx[1] = w; vy[1] = 2 * w; vx[2] = w; vy[2] = 0; break;
    default: break;
    }
    return n;
}
/* vertices of a TRAPEZOID; da, db = the two signed offsets */
static u32 trap_poly(int vertical, i64 w, i64 h, i64 da, i64 db, i64 *vx, i64 *vy) {
    i64 a0 = da > 0 ? da : 0, a1 = da < 0 ? da : 0, b0 = db > 0 ? db : 0, b1 = db < 0 ? db : 0;
    if (vertical) { vx[0] = 0; vy[0] = a0; vx[1] = 0; vy[1] = h + b1; vx[2] = w; vy[2] = h - b0; vx[3] = w; vy[3] = -a1; }
    else { vx[0] = a0; vy[0] = h; vx[1] = w + b1; vy[1] = h; vx[2] = w - b0; vy[2] = 0; vx[3] = -a1; vy[3] = 0; }
    return 4;
}
static void txt_push(Cell *q, int kind, u64 ref, const u8 *s, u64 n, u64 l, u64 t, i64 x, i64 y) {
    if (q->ntxt == q->ctxt) { q->ctxt = q->ctxt ? q->ctxt * 2 : 8; q->txt = xrealloc(q->txt, sizeof(TextRec) * q->ctxt); }
    TextRec *e = &q->txt[q->ntxt++]; memset(e, 0, sizeof *e); e->kind = kind; e->ref = ref; e->layer = (u32)l; e->type = (u32)t; e->x = x; e->y = y;
    if (kind == 2) { e->s = xmalloc(n + 1); memcpy(e->s, s, n); e->s[n] = 0; }
}
static void txt_emit(Cell *q, int kind, u64 ref, const u8 *s, u64 n, u64 l, u64 t, i64 x, i64 y, const Rep *rp) {
    if (!rp || rp->kind == 0) { txt_push(q, kind, ref, s, n, l, t, x, y); return; }
    if (rp->kind == 1) { for (u64 j = 0; j < rp->ny; j++) for (u64 i = 0; i < rp->nx; i++) txt_push(q, kind, ref, s, n, l, t, x + (i64)i * rp->ax + (i64)j * rp->bx, y + (i64)i * rp->ay + (i64)j * rp->by); }
    else for (u64 k = 0; k < rp->n; k++) txt_push(q, kind, ref, s, n, l, t, x + rp->xs[k], y + rp->ys[k]);
}
static void parse_cell(Ctx *c, Cell *q, const u8 *buf, u64 n) {
    R r = {buf, buf + n};
    int cell_kind = -1; u64 cell_ref = 0; u32 cell_str_i = 0;   /* cell of the current placement: -1 unset, 0 reference number, 1 string */
    i64 px = 0, py = 0; int rel = 0;
    Rep cur; memset(&cur, 0, sizeof cur);
    int pname_target = 1;                 /* before any property name is seen, treat it as matching (same as the Python version) */
    PVal pval; memset(&pval, 0, sizeof pval); int pval_set = 0;
    u64 last_a = 0, last_b = 0; int have_last = 0;
    u64 gl = (u64)-1, gd = (u64)-1; i64 gx = 0, gy = 0, gw = 0, gh = 0, tx = 0, ty = 0; i64 gpl[4] = {0, 0, 0, 0}; int have_gpl = 0;
    u64 L = (u64)c->layer, Dt = (u64)c->dtype;
    i64 hw = 0, es = 0, ee = 0, rad = 0; u64 ctype = 0; i64 *ptx = NULL, *pty = NULL; u64 pn = 0, pcap = 0; int have_pts = 0;
    i64 *gpx = NULL, *gpy = NULL; u64 gpn = 0, gpcap = 0;             /* polygon vertices (want_geo) */
    int tkind = 0; u64 tref = 0, tl = 0, tt = 0, tsn = 0; u8 *tsp = NULL; /* text string (number or copy), text layer and type: each is remembered */
    while (r.p < r.e) {
        u8 rid = rb(&r);
        if (rid == 17 || rid == 18) {
            u8 info = rb(&r); u64 ln;
            if (info & 128) {
                if (info & 64) { cell_kind = 0; cell_ref = ru(&r); }
                else { const u8 *s = rstr(&r, &ln); cell_kind = 1; cell_str_i = cell_str(q, s, ln); }
            }
            int ok = 1; u8 ori;
            if (rid == 17) ori = (u8)(((info >> 1) & 3) | ((info & 1) << 2));
            else {
                double mag = 1.0, ang = 0.0;
                if (info & 4) mag = rreal(&r);
                if (info & 2) ang = rreal(&r);
                double qv = ang / 90.0; i64 qi = (i64)qv;
                ok = (mag == 1.0 && qv == (double)qi);
                ori = (u8)((((qi % 4) + 4) % 4) | ((info & 1) << 2));
            }
            if (info & 32) { i64 v = rs(&r); if (rel) px += v; else px = v; }
            if (info & 16) { i64 v = rs(&r); if (rel) py += v; else py = v; }
            u64 a = q->npl;
            u32 child = (cell_kind == 1) ? cell_str_i : (u32)cell_ref; u8 ck = (u8)(cell_kind == 1);
            if (cell_kind == 0 && cell_ref >= NOCELL) die("cell reference number too large");
            if (cell_kind < 0) { child = NOCELL; ck = 2; }
            if (info & 8) {
                rd_rep(&r, &cur, 0);
                if (cur.kind == 0) { cur.kind = 1; cur.nx = cur.ny = 1; cur.ax = cur.ay = cur.bx = cur.by = 0; rep_range(&cur); }
                if (ok) {
                    if (cur.kind == 1) {
                        cell_reserve_pl(q, 1);
                        Place *p = &q->pl[q->npl]; memset(p, 0, sizeof *p); p->child = child; p->ori = ori; p->x = px; p->y = py;
                        if (cur.nx * cur.ny > 1) {
                            if (q->nrep == q->crep) { q->crep = q->crep ? q->crep * 2 : 8; q->reps = xrealloc(q->reps, sizeof(RepRec) * q->crep); }
                            RepRec rr = {cur.nx, cur.ny, cur.ax, cur.ay, cur.bx, cur.by}; q->reps[q->nrep++] = rr; p->rep = q->nrep;
                        }
                        q->ckind[q->npl++] = ck; q->nflat += cur.nx * cur.ny;
                    } else {
                        cell_reserve_pl(q, cur.n);
                        for (u64 k = 0; k < cur.n; k++) { Place *p = &q->pl[q->npl]; memset(p, 0, sizeof *p); p->child = child; p->ori = ori; p->x = px + cur.xs[k]; p->y = py + cur.ys[k]; q->ckind[q->npl++] = ck; }
                        q->nflat += cur.n;
                    }
                }
            } else if (ok) {
                cell_reserve_pl(q, 1);
                Place *p = &q->pl[q->npl]; memset(p, 0, sizeof *p); p->child = child; p->ori = ori; p->x = px; p->y = py; q->ckind[q->npl++] = ck; q->nflat++;
            }
            if (!ok) q->skipped++;
            last_a = a; last_b = q->npl; have_last = 1;
            continue;
        }
        if (rid == 28 || rid == 29) {
            if (rid == 28) {
                int nk, hv; u64 nr = 0, nn = 0; const u8 *ns = NULL; PVal v2; memset(&v2, 0, sizeof v2);
                rd_prop(&r, &nk, &nr, &ns, &nn, &hv, &v2);
                if (nk == 1) pname_target = (nr < c->nprop_target && c->prop_target[nr]);
                else if (nk == 2) pname_target = (nn == 14 && !memcmp(ns, "S_GDS_PROPERTY", 14));
                if (hv) { pval = v2; pval_set = 1; }
            }
            if (have_last && last_b > last_a && pname_target && pval_set && pval.kind) {
                if (q->nnv == q->cnv) { q->cnv = q->cnv ? q->cnv * 2 : 64; q->nv = xrealloc(q->nv, sizeof(NameVal) * q->cnv); }
                NameVal *nv = &q->nv[q->nnv]; memset(nv, 0, sizeof *nv);
                if (pval.kind == 1) { nv->kind = 1; nv->ref = pval.ref; }
                else {
                    char tmp[64]; const char *s; u64 ln;
                    if (pval.kind == 2) { s = (const char *)pval.s; ln = pval.n; }
                    else if (pval.kind == 3) { ln = (u64)snprintf(tmp, sizeof tmp, "%lld", (long long)pval.iv); s = tmp; }
                    else { ln = (u64)snprintf(tmp, sizeof tmp, "%.17g", pval.rv); s = tmp; }
                    nv->kind = 2; nv->s = xmalloc(ln + 1); memcpy(nv->s, s, ln); nv->s[ln] = 0; nv->n = ln;
                }
                q->nnv++;
                for (u64 k = last_a; k < last_b; k++) q->pl[k].name = q->nnv;
            }
            continue;
        }
        have_last = 0;
        if (rid == 20) {
            u8 info = rb(&r);
            if (info & 1) gl = ru(&r); if (info & 2) gd = ru(&r);
            if (info & 64) gw = (i64)ru(&r);
            if (info & 128) gh = gw; else if (info & 32) gh = (i64)ru(&r);
            if (info & 16) { i64 v = rs(&r); gx = rel ? gx + v : v; }
            if (info & 8) { i64 v = rs(&r); gy = rel ? gy + v : v; }
            int hasrep = 0;
            if (info & 4) { rd_rep(&r, &cur, 0); hasrep = (cur.kind != 0); }
            box_add(&q->has_ab, q->ab, gx, gy, gx + gw, gy + gh);
            if (c->nshl) { int li = sh_li(c, gl, gd); if (li >= 0) { i64 b[4] = {0, 0, gw, gh}; sh_emit(q, li, b, gx, gy, hasrep ? &cur : NULL); } }
            if (gl == L && gd == Dt) {
                if (hasrep) box_add(&q->has_bb, q->bb, gx + cur.lx0, gy + cur.ly0, gx + cur.lx1 + gw, gy + cur.ly1 + gh);
                else box_add(&q->has_bb, q->bb, gx, gy, gx + gw, gy + gh);
            }
        } else if (rid == 21) {
            u8 info = rb(&r);
            if (info & 1) gl = ru(&r); if (info & 2) gd = ru(&r);
            if (info & 32) {
                if (c->want_geo) {
                    rd_plist_poly(&r, &gpx, &gpy, &gpn, &gpcap);
                    gpl[0] = gpl[1] = gpl[2] = gpl[3] = 0;
                    for (u64 k = 0; k < gpn; k++) { if (gpx[k] < gpl[0]) gpl[0] = gpx[k]; if (gpx[k] > gpl[2]) gpl[2] = gpx[k]; if (gpy[k] < gpl[1]) gpl[1] = gpy[k]; if (gpy[k] > gpl[3]) gpl[3] = gpy[k]; }
                } else rd_plist(&r, gpl);
                have_gpl = 1;
            }
            if (info & 16) { i64 v = rs(&r); gx = rel ? gx + v : v; }
            if (info & 8) { i64 v = rs(&r); gy = rel ? gy + v : v; }
            int hasrep = 0;
            if (info & 4) { rd_rep(&r, &cur, 0); hasrep = (cur.kind != 0); }
            if (have_gpl) {
                box_add(&q->has_ab, q->ab, gx + gpl[0], gy + gpl[1], gx + gpl[2], gy + gpl[3]);
                if (c->nshl) {
                    int li = sh_li(c, gl, gd);
                    if (li >= 0) {
                        u64 s0 = q->nsh; sh_emit(q, li, gpl, gx, gy, hasrep ? &cur : NULL);
                        if (c->want_geo && !poly_is_box(gpx, gpy, gpn, gpl)) { OddRec *o = odd_new(q, s0, gpl); odd_poly(q, o, gpx, gpy, (u32)gpn); }
                    }
                }
                if (gl == L && gd == Dt) {
                    if (hasrep) box_add(&q->has_bb, q->bb, gx + cur.lx0 + gpl[0], gy + cur.ly0 + gpl[1], gx + cur.lx1 + gpl[2], gy + cur.ly1 + gpl[3]);
                    else box_add(&q->has_bb, q->bb, gx + gpl[0], gy + gpl[1], gx + gpl[2], gy + gpl[3]);
                }
            }
        } else if (rid == 22) {
            u8 info = rb(&r); i64 b[4];
            if (info & 1) gl = ru(&r); if (info & 2) gd = ru(&r);
            if (info & 64) hw = (i64)ru(&r);
            if (info & 128) {
                u8 e = rb(&r); int ss = (e >> 2) & 3, se = e & 3;
                if (ss == 1) es = 0; else if (ss == 2) es = hw; else if (ss == 3) es = rs(&r);
                if (se == 1) ee = 0; else if (se == 2) ee = hw; else if (se == 3) ee = rs(&r);
            }
            if (info & 32) { rd_plist_pts(&r, &ptx, &pty, &pn, &pcap); have_pts = 1; }
            if (info & 16) { i64 v = rs(&r); gx = rel ? gx + v : v; }
            if (info & 8) { i64 v = rs(&r); gy = rel ? gy + v : v; }
            int hasrep = 0;
            if (info & 4) { rd_rep(&r, &cur, 0); hasrep = (cur.kind != 0); }
            if (c->nshl && have_pts) {
                int li = sh_li(c, gl, gd);
                if (li >= 0) {
                    if (!path_box(ptx, pty, pn, hw, es, ee, b)) q->approx++;
                    u64 s0 = q->nsh; sh_emit(q, li, b, gx, gy, hasrep ? &cur : NULL);
                    if (c->want_geo && pn > 1) { OddRec *o = odd_new(q, s0, b); path_polys(q, o, ptx, pty, pn, hw, es, ee); }
                }
            }
        } else if (rid >= 23 && rid <= 27) {
            u8 info = rb(&r); i64 tda = 0, tdb = 0;
            if (info & 1) gl = ru(&r); if (info & 2) gd = ru(&r);
            if (rid == 27) { if (info & 32) rad = (i64)ru(&r); }
            else {
                if (rid == 26 && (info & 128)) ctype = ru(&r);
                if (info & 64) gw = (i64)ru(&r);
                if (info & 32) gh = (i64)ru(&r);
                if (rid == 23) { tda = rs(&r); tdb = rs(&r); } else if (rid == 24) tda = rs(&r); else if (rid == 25) tdb = rs(&r);
                /* these types give one side only; the other follows from the type and also becomes the remembered width / height */
                if (rid == 26 && ctype >= 16 && ctype != 24) { if (ctype == 20 || ctype == 21) gw = 2 * gh; else if (ctype == 22 || ctype == 23) gh = 2 * gw; else gh = gw; }
            }
            if (info & 16) { i64 v = rs(&r); gx = rel ? gx + v : v; }
            if (info & 8) { i64 v = rs(&r); gy = rel ? gy + v : v; }
            int hasrep = 0;
            if (info & 4) { rd_rep(&r, &cur, 0); hasrep = (cur.kind != 0); }
            if (c->nshl && (rid != 27 || rad > 0)) {
                int li = sh_li(c, gl, gd);
                if (li >= 0) {
                    i64 b[4] = {0, 0, gw, gh}; if (rid == 27) { b[0] = b[1] = -rad; b[2] = b[3] = rad; }
                    u64 s0 = q->nsh; sh_emit(q, li, b, gx, gy, hasrep ? &cur : NULL);
                    if (c->want_geo && rid != 27) {
                        i64 vx[4], vy[4]; u32 nv = rid == 26 ? ctrap_poly(ctype, gw, gh, vx, vy) : trap_poly((info & 128) != 0, gw, gh, tda, tdb, vx, vy);
                        if (nv && !poly_is_box(vx, vy, nv, b)) { OddRec *o = odd_new(q, s0, b); odd_poly(q, o, vx, vy, nv); }
                    }
                }
            }
        } else if (rid == 19) {
            u8 info = rb(&r); u64 ln;
            if (info & 64) {
                if (info & 32) { tkind = 1; tref = ru(&r); }
                else { const u8 *ts = rstr(&r, &ln); tkind = 2; if (c->want_text) { tsp = xrealloc(tsp, ln + 1); memcpy(tsp, ts, ln); tsn = ln; } }
            }
            if (info & 1) tl = ru(&r); if (info & 2) tt = ru(&r);
            if (info & 16) { i64 v = rs(&r); tx = rel ? tx + v : v; }
            if (info & 8) { i64 v = rs(&r); ty = rel ? ty + v : v; }
            int hasrep = 0;
            if (info & 4) { rd_rep(&r, &cur, 0); hasrep = (cur.kind != 0); }
            if (c->want_text && tkind) txt_emit(q, tkind, tref, tsp, tsn, tl, tt, tx, ty, hasrep ? &cur : NULL);
        } else if (rid == 15) rel = 0;
        else if (rid == 16) rel = 1;
        else if (rid == 0) { }
        else if (rid == 32) { u64 ln; ru(&r); rstr(&r, &ln); }
        else if (rid == 33) {
            u8 info = rb(&r); u64 ln; ru(&r);
            if (info & 1) gl = ru(&r); if (info & 2) gd = ru(&r);
            rstr(&r, &ln);
            if (info & 16) { i64 v = rs(&r); gx = rel ? gx + v : v; }
            if (info & 8) { i64 v = rs(&r); gy = rel ? gy + v : v; }
            if (info & 4) rd_rep(&r, &cur, 0);
        } else die("record %d inside cell content", rid);
    }
    (void)tx; (void)ty;
    free(cur.xs); free(cur.ys); free(ptx); free(pty); free(gpx); free(gpy); free(tsp);
}
#define BIG_CELL (32u << 20)
typedef struct { Ctx *c; u32 *order; struct { u32 cell, seg; } *blk; } Work;
static u64 seg_out_off(Cell *q, u32 si) { u64 o = 0; for (u32 k = 0; k < si; k++) o += q->segs[k].ulen; return o; }
static void task_inflate(void *vp, u64 i, int tid) {
    (void)tid; Work *w = vp; Cell *q = &w->c->cells[w->blk[i].cell]; Seg *s = &q->segs[w->blk[i].seg];
    u8 *dst = q->buf + seg_out_off(q, w->blk[i].seg);
    if (s->kind == 1) { if (inflate_raw(w->c->d + s->off, s->clen, dst, s->ulen, 0) != s->ulen) die("compressed block has the wrong length"); }
    else memcpy(dst, w->c->d + s->off, s->ulen);
}
static void task_cell(void *vp, u64 i, int tid) {
    (void)tid; Work *w = vp; Ctx *c = w->c; Cell *q = &c->cells[w->order[i]];
    if (q->nseg == 0) return;
    if (!q->buf) {
        if (q->nseg == 1 && q->segs[0].kind == 0) { parse_cell(c, q, c->d + q->segs[0].off, q->segs[0].ulen); return; }
        q->buf = xmalloc(q->usize); q->owns = 1;
        u64 o = 0;
        for (u32 k = 0; k < q->nseg; k++) {
            Seg *s = &q->segs[k];
            if (s->kind == 1) { if (inflate_raw(c->d + s->off, s->clen, q->buf + o, s->ulen, 0) != s->ulen) die("compressed block has the wrong length"); }
            else memcpy(q->buf + o, c->d + s->off, s->ulen);
            o += s->ulen;
        }
    }
    parse_cell(c, q, q->buf, q->usize);
    if (q->owns) { free(q->buf); q->buf = NULL; q->owns = 0; }
}
static Ctx *g_sort_ctx;
static int cmp_cell_desc(const void *a, const void *b) {
    u64 x = g_sort_ctx->cells[*(const u32 *)a].usize, y = g_sort_ctx->cells[*(const u32 *)b].usize;
    return x < y ? 1 : x > y ? -1 : 0;
}

/* ---------- link: turn references into cell indexes ---------- */
static u64 fnv(const char *s, u64 n) { u64 h = 1469598103934665603ull; for (u64 k = 0; k < n; k++) { h ^= (u8)s[k]; h *= 1099511628211ull; } return h; }
static u32 hash_find(Ctx *c, const char *s, u64 n) {
    u64 h = fnv(s, n) & c->hmask;
    for (;;) { u32 v = c->hash[h]; if (v == NOCELL) return NOCELL; if (strlen(c->cells[v].name) == n && !memcmp(c->cells[v].name, s, n)) return v; h = (h + 1) & c->hmask; }
}
static void hash_put(Ctx *c, u32 idx) {
    const char *s = c->cells[idx].name; u64 n = strlen(s), h = fnv(s, n) & c->hmask;
    for (;;) { u32 v = c->hash[h]; if (v == NOCELL) { c->hash[h] = idx; return; } if (!strcmp(c->cells[v].name, s)) return; h = (h + 1) & c->hmask; }
}
static void hash_build(Ctx *c, u64 want) {
    u64 cap = 64; while (cap < want * 2 + 16) cap *= 2;
    free(c->hash); c->hash = xmalloc(sizeof(u32) * cap); c->hmask = cap - 1;
    for (u64 k = 0; k < cap; k++) c->hash[k] = NOCELL;
    for (u32 k = 0; k < c->ncell; k++) hash_put(c, k);
}
static u32 ghost_cell(Ctx *c, const char *s, u64 n) {
    Cell *q = new_cell(c); q->ghost = 1; q->key_kind = 2; q->name = xmalloc(n + 1); memcpy(q->name, s, n); q->name[n] = 0;
    return c->ncell - 1;
}
static void link_cells(Ctx *c) {
    u32 real = c->ncell;
    /* name of every cell */
    for (u32 k = 0; k < real; k++) {
        Cell *q = &c->cells[k];
        if (q->key_kind == 1) {
            if (q->key_ref < c->ncellname && c->cellname[q->key_ref].s) { Str s = c->cellname[q->key_ref]; q->name = xmalloc(s.n + 1); memcpy(q->name, s.s, s.n); q->name[s.n] = 0; }
            else { char tmp[32]; snprintf(tmp, sizeof tmp, "#%llu", (unsigned long long)q->key_ref); q->name = strdup(tmp); }
        }
    }
    hash_build(c, (u64)real + c->ncellname + 1024);
    /* reference number -> cell: numbers in the name table are looked up by name; cells defined by number count too */
    c->nbyref = c->ncellname;
    for (u32 k = 0; k < real; k++) if (c->cells[k].key_kind == 1 && c->cells[k].key_ref + 1 > c->nbyref) c->nbyref = c->cells[k].key_ref + 1;
    c->byref = xmalloc(sizeof(u32) * (c->nbyref ? c->nbyref : 1));
    for (u64 k = 0; k < c->nbyref; k++) c->byref[k] = NOCELL;
    for (u32 k = 0; k < real; k++) if (c->cells[k].key_kind == 1 && c->byref[c->cells[k].key_ref] == NOCELL) c->byref[c->cells[k].key_ref] = k;
    for (u64 k = 0; k < c->ncellname; k++) if (c->byref[k] == NOCELL && c->cellname[k].s) c->byref[k] = hash_find(c, (const char *)c->cellname[k].s, c->cellname[k].n);
    /* placements */
    for (u32 k = 0; k < real; k++) {
        Cell *q = &c->cells[k];
        u32 *smap = NULL;
        if (q->nstr) { smap = xmalloc(sizeof(u32) * q->nstr); for (u32 s = 0; s < q->nstr; s++) smap[s] = NOCELL - 1; }
        for (u64 p = 0; p < q->npl; p++) {
            Place *pl = &q->pl[p]; u32 tgt = NOCELL;
            if (q->ckind[p] == 0) {
                u64 ref = pl->child;
                if (ref < c->nbyref) tgt = c->byref[ref];
                if (tgt == NOCELL) {
                    /* a cell without content: keep an empty cell under its name and reuse it for the same number */
                    char tmp[32]; const char *s; u64 n;
                    if (ref < c->ncellname && c->cellname[ref].s) { s = (const char *)c->cellname[ref].s; n = c->cellname[ref].n; }
                    else { n = (u64)snprintf(tmp, sizeof tmp, "#%llu", (unsigned long long)ref); s = tmp; }
                    tgt = hash_find(c, s, n);
                    if (tgt == NOCELL) { tgt = ghost_cell(c, s, n); q = &c->cells[k]; pl = &q->pl[p]; if ((u64)c->ncell * 2 > c->hmask) hash_build(c, (u64)c->ncell * 2); else hash_put(c, tgt); }
                    if (ref < c->nbyref) c->byref[ref] = tgt;
                }
            } else if (q->ckind[p] == 1) {
                u32 si = pl->child;
                if (smap[si] == NOCELL - 1) {
                    u32 t = hash_find(c, q->strs[si], q->strlen_[si]);
                    if (t == NOCELL) { t = ghost_cell(c, q->strs[si], q->strlen_[si]); q = &c->cells[k]; pl = &q->pl[p]; if ((u64)c->ncell * 2 > c->hmask) hash_build(c, (u64)c->ncell * 2); else hash_put(c, t); }
                    smap[si] = t;
                }
                tgt = smap[si];
            }
            pl->child = tgt;
        }
        free(smap); free(q->ckind); q->ckind = NULL;
    }
}

/* ---------- 4 boxes ---------- */
static void box_fwd(const i64 *b, i64 x, i64 y, int ori, i64 *o) {
    i64 a = b[0], bb = b[1], cc = b[2], d = b[3], t;
    if (ori & 4) { t = bb; bb = -d; d = -t; }
    int r = ori & 3;
    if (r == 1) { i64 na = -d, nb = a, nc = -bb, nd = cc; a = na; bb = nb; cc = nc; d = nd; }
    else if (r == 2) { i64 na = -cc, nb = -d, nc = -a, nd = -bb; a = na; bb = nb; cc = nc; d = nd; }
    else if (r == 3) { i64 na = bb, nb = -cc, nc = d, nd = -a; a = na; bb = nb; cc = nc; d = nd; }
    o[0] = a + x; o[1] = bb + y; o[2] = cc + x; o[3] = d + y;
}
static void pt_inv(i64 px, i64 py, i64 x, i64 y, int ori, i64 *ox, i64 *oy) {
    i64 dx = px - x, dy = py - y, t; int r = ori & 3;
    if (r == 1) { t = dx; dx = dy; dy = -t; }
    else if (r == 2) { dx = -dx; dy = -dy; }
    else if (r == 3) { t = dx; dx = -dy; dy = t; }
    if (ori & 4) dy = -dy;
    *ox = dx; *oy = dy;
}
/* box of one placement (including its array) in the parent cell coordinates */
static void place_box(Ctx *c, Cell *q, Place *p, i64 *o) {
    static const i64 zero[4] = {0, 0, 0, 0};
    const i64 *cb = (p->child == NOCELL) ? zero : c->cells[p->child].ext;
    box_fwd(cb, p->x, p->y, p->ori, o);
    if (p->rep) {
        RepRec *r = &q->reps[p->rep - 1];
        i64 x1 = (i64)(r->nx - 1) * r->ax, y1 = (i64)(r->nx - 1) * r->ay, x2 = (i64)(r->ny - 1) * r->bx, y2 = (i64)(r->ny - 1) * r->by;
        i64 lx0 = 0, lx1 = 0, ly0 = 0, ly1 = 0, xs[3] = {x1, x2, x1 + x2}, ys[3] = {y1, y2, y1 + y2};
        for (int k = 0; k < 3; k++) { if (xs[k] < lx0) lx0 = xs[k]; if (xs[k] > lx1) lx1 = xs[k]; if (ys[k] < ly0) ly0 = ys[k]; if (ys[k] > ly1) ly1 = ys[k]; }
        o[0] += lx0; o[1] += ly0; o[2] += lx1; o[3] += ly1;
    }
}
/* like place_box, for any box cb given in the child's coordinates */
static void place_box_of(Cell *q, Place *p, const i64 *cb, i64 *o) {
    box_fwd(cb, p->x, p->y, p->ori, o);
    if (p->rep) {
        RepRec *r = &q->reps[p->rep - 1];
        i64 x1 = (i64)(r->nx - 1) * r->ax, y1 = (i64)(r->nx - 1) * r->ay, x2 = (i64)(r->ny - 1) * r->bx, y2 = (i64)(r->ny - 1) * r->by;
        i64 lx0 = 0, lx1 = 0, ly0 = 0, ly1 = 0, xs[3] = {x1, x2, x1 + x2}, ys[3] = {y1, y2, y1 + y2};
        for (int k = 0; k < 3; k++) { if (xs[k] < lx0) lx0 = xs[k]; if (xs[k] > lx1) lx1 = xs[k]; if (ys[k] < ly0) ly0 = ys[k]; if (ys[k] > ly1) ly1 = ys[k]; }
        o[0] += lx0; o[1] += ly0; o[2] += lx1; o[3] += ly1;
    }
}
/* one cell: sort its shape boxes by layer and bucket */
/* Outline rows of one cell, in the order the shapes were written. A shape with a plain rectangle on exactly the same box is left out
   (together they are that box); several shapes with the same box become one row. */
typedef struct { u32 li, rec; u64 seq; i64 b[4], ox, oy; } OddE;
typedef struct { u32 li; i64 b[4]; } PlainB;
static int cmp_plainb(const void *a, const void *b) {
    const PlainB *x = a, *y = b; if (x->li != y->li) return x->li < y->li ? -1 : 1;
    for (int k = 0; k < 4; k++) if (x->b[k] != y->b[k]) return x->b[k] < y->b[k] ? -1 : 1;
    return 0;
}
static int cmp_odde(const void *a, const void *b) {
    const OddE *x = a, *y = b; if (x->li != y->li) return x->li < y->li ? -1 : 1;
    for (int k = 0; k < 4; k++) if (x->b[k] != y->b[k]) return x->b[k] < y->b[k] ? -1 : 1;
    return x->seq < y->seq ? -1 : x->seq > y->seq;
}
static int cmp_oddrow_first(const void *a, const void *b) { u64 x = ((const OddRow *)a)->cell, y = ((const OddRow *)b)->cell; return x < y ? -1 : x > y; }
static void ostr_add(Cell *q, const char *t, u64 n) {
    if (q->nostr + n + 1 > q->costr) { q->costr = (q->nostr + n + 1) * 2 + 64; q->ostr = xrealloc(q->ostr, q->costr); }
    memcpy(q->ostr + q->nostr, t, n); q->nostr += n;
}
static void odd_pack(Cell *q, u64 cellidx) {
    if (!q->nodd) return;
    u64 ne = 0; for (u64 k = 0; k < q->nodd; k++) ne += q->odd[k].cnt;
    if (!ne) return;
    OddE *e = xmalloc(sizeof(OddE) * ne); u8 haslay[MAXSHL]; memset(haslay, 0, sizeof haslay); u8 *isodd = xcalloc(q->nsh, 1); u64 n = 0;
    for (u64 k = 0; k < q->nodd; k++) for (u64 j = 0; j < q->odd[k].cnt; j++) {
        ShRaw *sh = &q->sh[q->odd[k].sh0 + j]; OddE *x = &e[n];
        x->li = sh->li; x->rec = (u32)k; x->seq = n; memcpy(x->b, sh->b, sizeof x->b); x->ox = sh->b[0] - q->odd[k].bx0; x->oy = sh->b[1] - q->odd[k].by0;
        haslay[sh->li] = 1; isodd[q->odd[k].sh0 + j] = 1; n++;
    }
    u64 np = 0; for (u64 k = 0; k < q->nsh; k++) if (!isodd[k] && haslay[q->sh[k].li]) np++;
    PlainB *pb = xmalloc(sizeof(PlainB) * (np ? np : 1)); np = 0;
    for (u64 k = 0; k < q->nsh; k++) if (!isodd[k] && haslay[q->sh[k].li]) { pb[np].li = q->sh[k].li; memcpy(pb[np].b, q->sh[k].b, sizeof pb[np].b); np++; }
    qsort(pb, np, sizeof(PlainB), cmp_plainb);
    u64 m = 0;
    for (u64 k = 0; k < ne; k++) { PlainB key; key.li = e[k].li; memcpy(key.b, e[k].b, sizeof key.b); if (!bsearch(&key, pb, np, sizeof(PlainB), cmp_plainb)) e[m++] = e[k]; }
    qsort(e, m, sizeof(OddE), cmp_odde);
    q->orow = xmalloc(sizeof(OddRow) * (m ? m : 1)); q->norow = 0;
    for (u64 k = 0; k < m;) {
        u64 j = k; int known = 1;
        while (j < m && e[j].li == e[k].li && !memcmp(e[j].b, e[k].b, sizeof e[k].b)) { if (q->odd[e[j].rec].np == 0) known = 0; j++; }
        OddRow *r = &q->orow[q->norow++]; r->cell = e[k].seq; r->li = e[k].li; memcpy(r->b, e[k].b, sizeof r->b); r->soff = q->nostr; r->slen = 0;     /* cell holds the order for now */
        if (known) {
            char tmp[64]; int first = 1; ostr_add(q, "[", 1);
            for (u64 z = k; z < j; z++) {
                OddRec *o = &q->odd[e[z].rec]; u64 v = o->v0;
                for (u32 p = 0; p < o->np; p++) {
                    u32 nv = q->gpn[o->p0 + p]; ostr_add(q, first ? "[" : ",[", first ? 1 : 2); first = 0;
                    for (u32 t = 0; t < nv; t++) { int w = snprintf(tmp, sizeof tmp, "%s[%lld,%lld]", t ? "," : "", (long long)(q->gv[2 * (v + t)] + e[z].ox), (long long)(q->gv[2 * (v + t) + 1] + e[z].oy)); ostr_add(q, tmp, (u64)w); }
                    ostr_add(q, "]", 1); v += nv;
                }
            }
            ostr_add(q, "]", 1); r->slen = q->nostr - r->soff;
        }
        k = j;
    }
    qsort(q->orow, q->norow, sizeof(OddRow), cmp_oddrow_first);
    for (u64 k = 0; k < q->norow; k++) q->orow[k].cell = cellidx;
    free(e); free(pb); free(isodd);
}
static void task_shidx(void *vp, u64 i, int tid) {
    (void)tid; Ctx *c = vp; Cell *q = &c->cells[i]; int nl = c->nshl;
    q->shc = xcalloc((size_t)nl, sizeof(ShCell));
    if (!q->nsh) return;
    odd_pack(q, i);
    i64 sum[MAXSHL]; memset(sum, 0, sizeof sum);
    for (u64 k = 0; k < q->nsh; k++) {
        ShRaw *s = &q->sh[k]; ShCell *x = &q->shc[s->li]; int has = (int)x->has_own;
        box_add(&has, x->own, s->b[0], s->b[1], s->b[2], s->b[3]); x->has_own = 1; x->n++;
        i64 w = s->b[2] - s->b[0], h = s->b[3] - s->b[1]; sum[s->li] += w > h ? w : h;
    }
    u64 s0 = 0, ngo = 0; u64 *cnt[MAXSHL], bigat[MAXSHL];
    for (int l = 0; l < nl; l++) {
        ShCell *x = &q->shc[l]; cnt[l] = NULL; bigat[l] = 0;
        if (!x->n) continue;
        u64 g = 1; while (g * g * 2 < x->n && g < 4096) g++;
        i64 w = x->own[2] - x->own[0] + 1, h = x->own[3] - x->own[1] + 1, side = w > h ? w : h;
        i64 tile = side / (i64)g + 1, avg = sum[l] / (i64)x->n; if (tile < avg) tile = avg;
        x->tile = tile; x->ox = x->own[0]; x->oy = x->own[1]; x->gnx = (u32)(w / tile + 1); x->gny = (u32)(h / tile + 1);
        x->s0 = s0; s0 += x->n; x->goff = ngo; ngo += (u64)x->gnx * x->gny + 1;
        cnt[l] = xcalloc((u64)x->gnx * x->gny + 1, sizeof(u64));
    }
    for (u64 k = 0; k < q->nsh; k++) {
        ShRaw *s = &q->sh[k]; ShCell *x = &q->shc[s->li];
        if (s->b[2] - s->b[0] > 4 * x->tile || s->b[3] - s->b[1] > 4 * x->tile) { x->nbig++; continue; }
        cnt[s->li][(u64)((s->b[1] - x->oy) / x->tile) * x->gnx + (u64)((s->b[0] - x->ox) / x->tile) + 1]++;
    }
    q->shb = xmalloc(sizeof(i64) * 4 * q->nsh); q->shgo = xmalloc(sizeof(u64) * ngo); q->nshgo = ngo;
    u64 *fill[MAXSHL];
    for (int l = 0; l < nl; l++) {
        ShCell *x = &q->shc[l]; fill[l] = NULL; if (!x->n) continue;
        u64 nb = (u64)x->gnx * x->gny;
        for (u64 k = 0; k < nb; k++) cnt[l][k + 1] += cnt[l][k];
        memcpy(q->shgo + x->goff, cnt[l], sizeof(u64) * (nb + 1));
        fill[l] = xmalloc(sizeof(u64) * (nb ? nb : 1)); memcpy(fill[l], cnt[l], sizeof(u64) * nb);
    }
    for (u64 k = 0; k < q->nsh; k++) {
        ShRaw *s = &q->sh[k]; ShCell *x = &q->shc[s->li]; u64 at;
        if (s->b[2] - s->b[0] > 4 * x->tile || s->b[3] - s->b[1] > 4 * x->tile) at = x->s0 + bigat[s->li]++;
        else at = x->s0 + x->nbig + fill[s->li][(u64)((s->b[1] - x->oy) / x->tile) * x->gnx + (u64)((s->b[0] - x->ox) / x->tile)]++;
        memcpy(q->shb + 4 * at, s->b, sizeof(i64) * 4);
    }
    for (int l = 0; l < nl; l++) { free(cnt[l]); free(fill[l]); }
    free(q->sh); q->sh = NULL;
}
/* bottom-up (children first): per layer, the box of everything in and below each cell, and the margin its children need */
static void shape_sub(Ctx *c, const u32 *order) {
    for (u32 k = 0; k < c->ncell; k++) {
        Cell *q = &c->cells[order[k]];
        for (int l = 0; l < c->nshl; l++) {
            ShCell *x = &q->shc[l]; int has = 0;
            if (x->has_own) { memcpy(x->sub, x->own, sizeof x->sub); has = 1; }
            for (u64 p = 0; p < q->npl; p++) {
                Place *pl = &q->pl[p]; if (pl->child == NOCELL) continue;
                Cell *ch = &c->cells[pl->child]; ShCell *cs = &ch->shc[l]; if (!cs->has_sub) continue;
                i64 b[4]; place_box_of(q, pl, cs->sub, b); box_add(&has, x->sub, b[0], b[1], b[2], b[3]);
                i64 m = ch->ext[0] - cs->sub[0]; if (ch->ext[1] - cs->sub[1] > m) m = ch->ext[1] - cs->sub[1];
                if (cs->sub[2] - ch->ext[2] > m) m = cs->sub[2] - ch->ext[2]; if (cs->sub[3] - ch->ext[3] > m) m = cs->sub[3] - ch->ext[3];
                if (m > x->margin) x->margin = m;
            }
            x->has_sub = (u32)has;
        }
    }
}
static void cell_extent(Ctx *c, Cell *q) {
    int hk = 0; i64 kid[4] = {0, 0, 0, 0};
    for (u64 p = 0; p < q->npl; p++) { i64 b[4]; place_box(c, q, &q->pl[p], b); box_add(&hk, kid, b[0], b[1], b[2], b[3]); }
    if (q->has_bb && hk) { q->ext[0] = q->bb[0] < kid[0] ? q->bb[0] : kid[0]; q->ext[1] = q->bb[1] < kid[1] ? q->bb[1] : kid[1]; q->ext[2] = q->bb[2] > kid[2] ? q->bb[2] : kid[2]; q->ext[3] = q->bb[3] > kid[3] ? q->bb[3] : kid[3]; q->src = 1; }
    else if (q->has_bb) { memcpy(q->ext, q->bb, sizeof q->ext); q->src = 1; }
    else if (hk) { memcpy(q->ext, kid, sizeof q->ext); q->src = 2; }
    else if (q->has_ab) { memcpy(q->ext, q->ab, sizeof q->ext); q->src = 3; }
    else { memset(q->ext, 0, sizeof q->ext); q->src = 0; }
}
/* Bottom-up order (children first). A cycle is an error. */
static u32 *topo_order(Ctx *c) {
    u32 n = c->ncell, no = 0;
    u32 *order = xmalloc(sizeof(u32) * (n ? n : 1)), *stack = xmalloc(sizeof(u32) * (n ? n : 1)); u64 *pos = xcalloc(n ? n : 1, sizeof(u64));
    for (u32 k = 0; k < n; k++) c->cells[k].state = 0;
    for (u32 s0 = 0; s0 < n; s0++) {
        if (c->cells[s0].state) continue;
        u32 sp = 0; stack[sp++] = s0; c->cells[s0].state = 1;
        while (sp) {
            u32 k = stack[sp - 1]; Cell *q = &c->cells[k]; int pushed = 0;
            while (pos[k] < q->npl) {
                u32 ch = q->pl[pos[k]++].child;
                if (ch == NOCELL) continue;
                if (c->cells[ch].state == 1) die("reference cycle through cell %s", c->cells[ch].name);
                if (c->cells[ch].state == 0) { c->cells[ch].state = 1; stack[sp++] = ch; pushed = 1; break; }
            }
            if (!pushed) { q->state = 2; order[no++] = k; sp--; }
        }
    }
    free(stack); free(pos);
    return order;
}

/* ---------- 5 index ---------- */
#define GRID_MIN 16
#define SPAN_MAX 16
static inline i64 fdiv(i64 a, i64 b) { i64 q = a / b; if ((a % b != 0) && ((a < 0) != (b < 0))) q--; return q; }
static void task_index(void *vp, u64 i, int tid) {
    (void)tid; Ctx *c = vp; Cell *q = &c->cells[i];
    if (q->npl < GRID_MIN) return;
    int hk = 0; i64 kb[4] = {0, 0, 0, 0};
    i64 *bx = xmalloc(sizeof(i64) * 4 * q->npl);
    for (u64 p = 0; p < q->npl; p++) { place_box(c, q, &q->pl[p], bx + 4 * p); box_add(&hk, kb, bx[4 * p], bx[4 * p + 1], bx[4 * p + 2], bx[4 * p + 3]); }
    u64 g = 1; while (g * g * 2 < q->npl && g < 8192) g++;
    i64 w = kb[2] - kb[0] + 1, h = kb[3] - kb[1] + 1, side = w > h ? w : h;
    i64 tile = side / (i64)g + 1;
    u32 gnx = (u32)(w / tile + 1), gny = (u32)(h / tile + 1);
    u64 nb = (u64)gnx * gny;
    u64 *cnt = xcalloc(nb + 1, sizeof(u64)); u64 nbig = 0;
    for (u64 p = 0; p < q->npl; p++) {
        i64 *b = bx + 4 * p; i64 cx0 = (b[0] - kb[0]) / tile, cy0 = (b[1] - kb[1]) / tile, cx1 = (b[2] - kb[0]) / tile, cy1 = (b[3] - kb[1]) / tile;
        if ((cx1 - cx0 + 1) * (cy1 - cy0 + 1) > SPAN_MAX) { nbig++; continue; }
        for (i64 yy = cy0; yy <= cy1; yy++) for (i64 xx = cx0; xx <= cx1; xx++) cnt[(u64)yy * gnx + (u64)xx + 1]++;
    }
    for (u64 k = 0; k < nb; k++) cnt[k + 1] += cnt[k];
    u64 tot = cnt[nb];
    u32 *ent = xmalloc(sizeof(u32) * (tot ? tot : 1)); u32 *big = xmalloc(sizeof(u32) * (nbig ? nbig : 1)); u64 *fill = xmalloc(sizeof(u64) * (nb ? nb : 1));
    memcpy(fill, cnt, sizeof(u64) * nb);
    u64 bi = 0;
    for (u64 p = 0; p < q->npl; p++) {
        i64 *b = bx + 4 * p; i64 cx0 = (b[0] - kb[0]) / tile, cy0 = (b[1] - kb[1]) / tile, cx1 = (b[2] - kb[0]) / tile, cy1 = (b[3] - kb[1]) / tile;
        if ((cx1 - cx0 + 1) * (cy1 - cy0 + 1) > SPAN_MAX) { big[bi++] = (u32)p; continue; }
        for (i64 yy = cy0; yy <= cy1; yy++) for (i64 xx = cx0; xx <= cx1; xx++) ent[fill[(u64)yy * gnx + (u64)xx]++] = (u32)p;
    }
    free(fill); free(bx);
    q->gx0 = kb[0]; q->gy0 = kb[1]; q->tile = tile; q->gnx = gnx; q->gny = gny; q->goff = cnt; q->gent = ent; q->ngent = tot; q->big = big; q->nbig = nbig;
}

/* ---------- output file ---------- */
#define MAGIC "TBLIDX\0\2"
typedef struct {
    char magic[8]; double unit; u64 ncell, nplace, nrep, top, nflat, skipped;
    u64 off_cell, off_place, off_rep, off_goff, off_gent, off_big, off_str, len_str, n_goff, n_gent, n_big;
    i64 layer, dtype; u64 reserved[8];
} Header;
typedef struct {
    u64 name; i64 x0, y0, x1, y1; u64 p0, np, nflat; i64 gx0, gy0, tile; u64 goff, gent, boff, nbig, r0; u32 gnx, gny, src, flags;
} CellRec;
static void wr(FILE *f, const void *p, size_t n) { if (n && fwrite(p, 1, n, f) != n) die("write failed: %s", strerror(errno)); }

typedef struct { char *s; u64 n, cap; } SBuf;
static u64 sb_add(SBuf *b, const char *s, u64 n) {
    if (b->n + n + 1 > b->cap) { b->cap = (b->n + n + 1) * 2 + 4096; b->s = xrealloc(b->s, b->cap); }
    u64 o = b->n; memcpy(b->s + o, s, n); b->s[o + n] = 0; b->n += n + 1; return o;
}

static int cmd_build(int argc, char **argv) {
    const char *in = NULL, *out = NULL, *top = NULL; int layer = 108, dtype = 0, jobs = 0;
    u64 shl[MAXSHL][2]; int nshl = 0; memset(shl, 0, sizeof shl);
    for (int k = 0; k < argc; k++) {
        if (!strcmp(argv[k], "--boundary") && k + 1 < argc) { char *e; layer = (int)strtol(argv[++k], &e, 10); dtype = 0; if (*e == '/' || *e == '.') dtype = (int)strtol(e + 1, &e, 10); if (*e) die("--boundary must look like 108/0"); }
        else if (!strcmp(argv[k], "--jobs") && k + 1 < argc) jobs = atoi(argv[++k]);
        else if (!strcmp(argv[k], "--top") && k + 1 < argc) top = argv[++k];
        else if (!strcmp(argv[k], "--shapes") && k + 1 < argc) {
            const char *t = argv[++k];
            while (*t) {
                char *e; if (*t < '0' || *t > '9') die("--shapes must look like 68/20,69/20");
                u64 l = strtoull(t, &e, 10), d = 0; if (*e == '/' || *e == '.') { if (e[1] < '0' || e[1] > '9') die("--shapes must look like 68/20,69/20"); d = strtoull(e + 1, &e, 10); }
                if (*e && *e != ',') die("--shapes must look like 68/20,69/20");
                int dup = 0; for (int j = 0; j < nshl; j++) if (shl[j][0] == l && shl[j][1] == d) dup = 1;
                if (!dup) { if (nshl == MAXSHL) die("--shapes takes at most %d layers", MAXSHL); shl[nshl][0] = l; shl[nshl][1] = d; nshl++; }
                t = *e ? e + 1 : e;
            }
        }
        else if (argv[k][0] == '-' && argv[k][1] == '-') die("unknown option %s", argv[k]);
        else if (!in) in = argv[k]; else if (!out) out = argv[k]; else die("too many arguments");
    }
    if (!in || !out) die("usage: table build LAYOUT.oas OUT.odb [--boundary 108/0] [--jobs N] [--top NAME] [--shapes 68/20,69/20]");
    if (jobs <= 0) { long nc = sysconf(_SC_NPROCESSORS_ONLN); jobs = nc > 0 ? (int)nc : 1; }
    g_jobs = jobs;
    double t0 = now();
    int fd = open(in, O_RDONLY); if (fd < 0) die("cannot open %s: %s", in, strerror(errno));
    struct stat sb; if (fstat(fd, &sb)) die("cannot stat %s", in);
    Ctx c; memset(&c, 0, sizeof c); c.n = (u64)sb.st_size; c.layer = layer; c.dtype = dtype;
    c.nshl = nshl; memcpy(c.shl, shl, sizeof shl); c.want_geo = nshl > 0; c.want_text = nshl > 0;
    c.d = mmap(NULL, c.n ? c.n : 1, PROT_READ, MAP_PRIVATE, fd, 0); if (c.d == MAP_FAILED) die("cannot map %s: %s", in, strerror(errno));
    pthread_mutex_init(&c.mu, NULL);
    printf("+-- OASIS -> index (C, hierarchy kept, arrays kept, no merge) --\n| input    : %s (%.1f MB)\n| output   : %s\n| boundary : layer %d/%d\n| threads  : %d\n+--\n", in, c.n / 1e6, out, layer, dtype, jobs); fflush(stdout);
    scan_top(&c);
    double t1 = now(); printf(" [1/5] scan    %8.2fs   %u cells\n", t1 - t0, c.ncell); fflush(stdout);
    if (c.ncell == 0) die("no cells in file");
    read_tables(&c);
    double t2 = now(); printf(" [2/5] names   %8.2fs   %llu cell names, %llu strings\n", t2 - t1, (unsigned long long)c.ncellname, (unsigned long long)c.npropstr); fflush(stdout);
    /* decode: inflate the blocks of large cells in parallel first, then one task per cell */
    Work w; w.c = &c; u32 nreal = c.ncell;
    w.order = xmalloc(sizeof(u32) * nreal); for (u32 k = 0; k < nreal; k++) w.order[k] = k;
    g_sort_ctx = &c; qsort(w.order, nreal, sizeof(u32), cmp_cell_desc);
    u64 nblk = 0, total = 0, biggest = 0;
    for (u32 k = 0; k < nreal; k++) { Cell *q = &c.cells[k]; total += q->usize; if (q->usize > biggest) biggest = q->usize; if (q->usize >= BIG_CELL && q->nseg > 1) nblk += q->nseg; }
    w.blk = xmalloc((nblk ? nblk : 1) * sizeof *w.blk); nblk = 0;
    for (u32 k = 0; k < nreal; k++) { Cell *q = &c.cells[k]; if (q->usize >= BIG_CELL && q->nseg > 1) { q->buf = xmalloc(q->usize); q->owns = 1; for (u32 s = 0; s < q->nseg; s++) { w.blk[nblk].cell = k; w.blk[nblk].seg = s; nblk++; } } }
    par_for(nblk, task_inflate, &w);
    par_for(nreal, task_cell, &w);
    u64 nrec = 0, nflat_all = 0, skipped = 0;
    for (u32 k = 0; k < nreal; k++) { nrec += c.cells[k].npl; nflat_all += c.cells[k].nflat; skipped += c.cells[k].skipped; }
    double t3 = now(); printf(" [3/5] decode  %8.2fs   %.1f MB uncompressed (largest cell %.1f MB), %llu placement records\n", t3 - t2, total / 1e6, biggest / 1e6, (unsigned long long)nrec); fflush(stdout);
    link_cells(&c);
    u32 *order = topo_order(&c);
    for (u32 k = 0; k < c.ncell; k++) cell_extent(&c, &c.cells[order[k]]);
    /* top: the largest cell that no other cell places */
    u8 *used = xcalloc(c.ncell, 1);
    for (u32 k = 0; k < c.ncell; k++) for (u64 p = 0; p < c.cells[k].npl; p++) if (c.cells[k].pl[p].child != NOCELL) used[c.cells[k].pl[p].child] = 1;
    u32 topi = NOCELL, nroot = 0;
    if (top) { for (u32 k = 0; k < c.ncell; k++) if (!strcmp(c.cells[k].name, top)) { topi = k; break; } if (topi == NOCELL) die("top cell '%s' not found", top); }
    else { for (u32 k = 0; k < c.ncell; k++) if (!used[k] && !c.cells[k].ghost) { nroot++; if (topi == NOCELL || c.cells[k].usize > c.cells[topi].usize) topi = k; } if (topi == NOCELL) die("every cell is placed by another cell"); }
    /* number of instances if flattened */
    u64 *leaf = xcalloc(c.ncell, sizeof(u64));
    for (u32 k = 0; k < c.ncell; k++) {
        Cell *q = &c.cells[order[k]]; u64 s = 0;
        if (q->npl == 0) { leaf[order[k]] = 1; continue; }
        for (u64 p = 0; p < q->npl; p++) { Place *pl = &q->pl[p]; u64 m = pl->rep ? q->reps[pl->rep - 1].nx * q->reps[pl->rep - 1].ny : 1; s += m * (pl->child == NOCELL ? 1 : leaf[pl->child]); }
        leaf[order[k]] = s;
    }
    double t4 = now(); printf(" [4/5] boxes   %8.2fs   %u cells (%u without content)\n", t4 - t3, c.ncell, c.ncell - nreal); fflush(stdout);
    par_for(c.ncell, task_index, &c);
    ShHead sh; memset(&sh, 0, sizeof sh); u64 sh_off = 0, sh_bytes = 0, odd_rows = 0, odd_str = 0; u64 sh_per[MAXSHL]; memset(sh_per, 0, sizeof sh_per); double tsh = 0;
    if (c.nshl) {
        double ta = now();
        par_for(c.ncell, task_shidx, &c);
        shape_sub(&c, order);
        sh.nlayer = (u64)c.nshl;
        for (u32 k = 0; k < c.ncell; k++) {
            Cell *q = &c.cells[k]; sh.approx += q->approx;
            for (int l = 0; l < c.nshl; l++) { ShCell *x = &q->shc[l]; sh_per[l] += x->n; x->s0 += sh.nshape; x->goff += sh.ngoff; }
            sh.nshape += q->nsh; sh.ngoff += q->nshgo;
        }
        tsh = now() - ta;
    }
    /* write the file */
    FILE *f = fopen(out, "wb"); if (!f) die("cannot write %s: %s", out, strerror(errno));
    static char iobuf[1 << 22]; setvbuf(f, iobuf, _IOFBF, sizeof iobuf);
    Header h; memset(&h, 0, sizeof h); memcpy(h.magic, MAGIC, 8); h.unit = c.unit; h.ncell = c.ncell; h.top = topi; h.layer = layer; h.dtype = dtype; h.skipped = skipped; h.nflat = leaf[topi];
    SBuf sbuf; memset(&sbuf, 0, sizeof sbuf); sb_add(&sbuf, "", 0);
    { const char *e = getenv("TABLE_STR_PAD"); u64 pad = e ? strtoull(e, NULL, 10) : 0;      /* for tests: empty bytes at the start of the string table */
      if (pad) { sbuf.cap = pad + 4096; free(sbuf.s); sbuf.s = xcalloc(sbuf.cap, 1); sbuf.n = pad; } }
    u64 *pstr_off = xcalloc(c.npropstr ? c.npropstr : 1, sizeof(u64));
    CellRec *cr = xcalloc(c.ncell, sizeof(CellRec));
    u64 np = 0, nr = 0, ngo = 0, nge = 0, nbg = 0;
    for (u32 k = 0; k < c.ncell; k++) {
        Cell *q = &c.cells[k]; CellRec *x = &cr[k];
        x->name = sb_add(&sbuf, q->name, strlen(q->name)); x->x0 = q->ext[0]; x->y0 = q->ext[1]; x->x1 = q->ext[2]; x->y1 = q->ext[3];
        x->p0 = np; x->np = q->npl; x->nflat = q->nflat; x->r0 = nr; x->src = (u32)q->src; x->flags = q->ghost ? 1 : 0;
        x->gx0 = q->gx0; x->gy0 = q->gy0; x->tile = q->tile; x->gnx = q->gnx; x->gny = q->gny; x->goff = ngo; x->gent = nge; x->boff = nbg; x->nbig = q->nbig;
        np += q->npl; nr += q->nrep; if (q->gnx) { ngo += (u64)q->gnx * q->gny + 1; nge += q->ngent; nbg += q->nbig; }
        /* turn names into string-table offsets and array numbers into global ones */
        for (u64 p = 0; p < q->npl; p++) {
            Place *pl = &q->pl[p];
            if (pl->rep) pl->rep = x->r0 + pl->rep;
        }
        for (u64 v = 0; v < q->nnv; v++) {
            NameVal *nv = &q->nv[v]; u64 off = 0;
            if (nv->kind == 1) { if (nv->ref < c.npropstr && c.propstr[nv->ref].s) { if (!pstr_off[nv->ref]) pstr_off[nv->ref] = sb_add(&sbuf, (const char *)c.propstr[nv->ref].s, c.propstr[nv->ref].n); off = pstr_off[nv->ref]; } }
            else off = sb_add(&sbuf, nv->s, nv->n);
            nv->ref = off;
        }
        for (u64 p = 0; p < q->npl; p++) { Place *pl = &q->pl[p]; if (pl->name) { u64 off = q->nv[pl->name - 1].ref; pl->name = off; } }
    }
    h.nplace = np; h.nrep = nr; h.n_goff = ngo; h.n_gent = nge; h.n_big = nbg;
    h.off_cell = sizeof(Header); h.off_place = h.off_cell + sizeof(CellRec) * (u64)c.ncell; h.off_rep = h.off_place + sizeof(Place) * np;
    h.off_goff = h.off_rep + sizeof(RepRec) * nr; h.off_gent = h.off_goff + 8 * ngo; h.off_big = h.off_gent + 4 * nge; h.off_str = h.off_big + 4 * nbg; h.len_str = sbuf.n;
    if (c.nshl) {
        u64 end = h.off_str + h.len_str; sh_off = (end + 7) & ~7ull;
        sh.off_lay = sh_off + sizeof(ShHead); sh.off_cell = sh.off_lay + 16 * sh.nlayer; sh.off_box = sh.off_cell + sizeof(ShCell) * (u64)c.ncell * sh.nlayer; sh.off_goff = sh.off_box + 32 * sh.nshape;
        sh_bytes = sh.off_goff + 8 * sh.ngoff - end; h.reserved[0] = sh_off;
        for (u32 k = 0; k < c.ncell; k++) { odd_rows += c.cells[k].norow; odd_str += c.cells[k].nostr; }
        h.reserved[1] = sh.off_goff + 8 * sh.ngoff; sh_bytes += 16 + sizeof(OddRow) * odd_rows + odd_str;      /* outline rows: count, string bytes, rows, strings */
    }
    /* text: every text record of every cell, after the outlines (reserved[2] = where; 0 = none) */
    u64 n_text = 0, txt_off = 0, txt_end = 0; SBuf tbuf; memset(&tbuf, 0, sizeof tbuf); TextRow *trow = NULL;
    if (c.nshl) for (u32 k = 0; k < c.ncell; k++) n_text += c.cells[k].ntxt;
    if (n_text) {
        trow = xmalloc(sizeof(TextRow) * (size_t)n_text); u64 *roff = xcalloc(c.ntextstr ? c.ntextstr : 1, sizeof(u64)); u64 j = 0; sb_add(&tbuf, "", 0);
        for (u32 k = 0; k < c.ncell; k++) for (u64 i = 0; i < c.cells[k].ntxt; i++) {
            TextRec *e = &c.cells[k].txt[i]; TextRow *x = &trow[j++]; memset(x, 0, sizeof *x); x->cell = k; x->layer = e->layer; x->type = e->type; x->x = e->x; x->y = e->y;
            if (e->kind == 2) x->soff = sb_add(&tbuf, e->s, strlen(e->s));
            else if (e->ref < c.ntextstr && c.textstr[e->ref].s) { if (!roff[e->ref]) roff[e->ref] = sb_add(&tbuf, (const char *)c.textstr[e->ref].s, c.textstr[e->ref].n); x->soff = roff[e->ref]; }
            else { char tmp[32]; snprintf(tmp, sizeof tmp, "#%llu", (unsigned long long)e->ref); x->soff = sb_add(&tbuf, tmp, strlen(tmp)); }
        }
        free(roff); txt_end = h.reserved[1] + 16 + sizeof(OddRow) * odd_rows + odd_str; txt_off = (txt_end + 7) & ~7ull; h.reserved[2] = txt_off;
        sh_bytes += (txt_off - txt_end) + 16 + sizeof(TextRow) * n_text + tbuf.n;
    }
    wr(f, &h, sizeof h); wr(f, cr, sizeof(CellRec) * (size_t)c.ncell);
    for (u32 k = 0; k < c.ncell; k++) wr(f, c.cells[k].pl, sizeof(Place) * c.cells[k].npl);
    for (u32 k = 0; k < c.ncell; k++) wr(f, c.cells[k].reps, sizeof(RepRec) * c.cells[k].nrep);
    for (u32 k = 0; k < c.ncell; k++) if (c.cells[k].gnx) wr(f, c.cells[k].goff, 8 * ((size_t)c.cells[k].gnx * c.cells[k].gny + 1));
    for (u32 k = 0; k < c.ncell; k++) if (c.cells[k].gnx) wr(f, c.cells[k].gent, 4 * c.cells[k].ngent);
    for (u32 k = 0; k < c.ncell; k++) if (c.cells[k].gnx) wr(f, c.cells[k].big, 4 * c.cells[k].nbig);
    wr(f, sbuf.s, sbuf.n);
    if (c.nshl) {
        static const char zero8[8] = {0}; wr(f, zero8, (size_t)(sh_off - (h.off_str + h.len_str)));
        wr(f, &sh, sizeof sh); wr(f, c.shl, 16 * (size_t)sh.nlayer);
        for (u32 k = 0; k < c.ncell; k++) wr(f, c.cells[k].shc, sizeof(ShCell) * (size_t)sh.nlayer);
        for (u32 k = 0; k < c.ncell; k++) wr(f, c.cells[k].shb, 32 * (size_t)c.cells[k].nsh);
        for (u32 k = 0; k < c.ncell; k++) wr(f, c.cells[k].shgo, 8 * (size_t)c.cells[k].nshgo);
        wr(f, &odd_rows, 8); wr(f, &odd_str, 8);
        u64 so = 0;
        for (u32 k = 0; k < c.ncell; k++) { Cell *q = &c.cells[k]; for (u64 j = 0; j < q->norow; j++) q->orow[j].soff += so; wr(f, q->orow, sizeof(OddRow) * (size_t)q->norow); so += q->nostr; }
        for (u32 k = 0; k < c.ncell; k++) wr(f, c.cells[k].ostr, (size_t)c.cells[k].nostr);
        if (n_text) { wr(f, zero8, (size_t)(txt_off - txt_end)); wr(f, &n_text, 8); wr(f, &tbuf.n, 8); wr(f, trow, sizeof(TextRow) * (size_t)n_text); wr(f, tbuf.s, (size_t)tbuf.n); }
    }
    if (fclose(f)) die("write failed: %s", strerror(errno));
    double t5 = now(); u64 osz = h.off_str + h.len_str + sh_bytes;
    printf(" [5/5] index   %8.2fs   wrote %.1f MB\n", t5 - t4, osz / 1e6);
    u32 nsrc[4] = {0, 0, 0, 0}; for (u32 k = 0; k < nreal; k++) nsrc[c.cells[k].src]++;
    printf("+-- done --\n| top cell          : %s\n| cells             : %u\n| placement records : %llu  (arrays kept as one record: %llu)\n| expanded rows     : %llu\n| if flattened      : %llu instances\n| output            : %s (%.1f MB)\n| time              : %.2fs total  (scan %.2f, names %.2f, decode %.2f, boxes %.2f, index+write %.2f)\n+--\n",
           c.cells[topi].name, c.ncell, (unsigned long long)np, (unsigned long long)nr, (unsigned long long)nflat_all, (unsigned long long)leaf[topi], out, osz / 1e6, t5 - t0, t1 - t0, t2 - t1, t3 - t2, t4 - t3, t5 - t4);
    if (c.nshl) {
        printf(" shapes stored (one box per shape), %.2fs to sort them:\n", tsh);
        for (int l = 0; l < c.nshl; l++) printf("   layer %llu/%llu : %llu shapes\n", (unsigned long long)c.shl[l][0], (unsigned long long)c.shl[l][1], (unsigned long long)sh_per[l]);
        if (sh.approx) printf(" ! %llu paths have a slanted segment: their box is the outer bound, not exact\n", (unsigned long long)sh.approx);
    }
    if (n_text) printf(" text stored: %llu\n", (unsigned long long)n_text);
    if (nroot > 1) printf(" ! %u cells are not placed by any other cell; using %s as top (give --top to choose)\n", nroot, c.cells[topi].name);
    if (skipped) printf(" ! %llu placements with magnification or non-90-degree angle were left out\n", (unsigned long long)skipped);
    if (nsrc[3] || nsrc[0]) printf(" ! %u cells have neither a shape on layer %d/%d nor placements: %u use the box of all their rectangles and polygons, %u are a point\n", nsrc[3] + nsrc[0], layer, dtype, nsrc[3], nsrc[0]);
    if (c.ncell > nreal) printf(" ! %u cells are named by placements but have no content in this file\n", c.ncell - nreal);
    return 0;
}

/* ---------- reading the output file ---------- */
typedef struct { const u8 *d; u64 n; const Header *h; const CellRec *cell; const Place *pl; const RepRec *rep; const u64 *goff; const u32 *gent, *big; const char *str; const ShHead *sh; const u64 *shlay; const ShCell *shc; const i64 *shbox; const u64 *shgoff; const TextRow *txt; u64 ntxt; const char *tstr; u64 ntstr; } Db;
static void db_open(Db *db, const char *path) {
    int fd = open(path, O_RDONLY); if (fd < 0) die("database not found: %s (run build first)", path);
    struct stat sb; if (fstat(fd, &sb)) die("cannot stat %s", path);
    db->n = (u64)sb.st_size; if (db->n < sizeof(Header)) die("%s is not a table index", path);
    db->d = mmap(NULL, db->n, PROT_READ, MAP_PRIVATE, fd, 0); if (db->d == MAP_FAILED) die("cannot map %s", path);
    db->h = (const Header *)db->d; if (memcmp(db->h->magic, MAGIC, 8)) die("%s is not a table index (or was written by another version)", path);
    if (db->h->off_str + db->h->len_str > db->n) die("%s is truncated", path);
    db->cell = (const CellRec *)(db->d + db->h->off_cell); db->pl = (const Place *)(db->d + db->h->off_place); db->rep = (const RepRec *)(db->d + db->h->off_rep);
    db->goff = (const u64 *)(db->d + db->h->off_goff); db->gent = (const u32 *)(db->d + db->h->off_gent); db->big = (const u32 *)(db->d + db->h->off_big); db->str = (const char *)(db->d + db->h->off_str);
    db->sh = NULL;
    db->txt = NULL; db->ntxt = 0; db->tstr = NULL; db->ntstr = 0;
    if (db->h->reserved[0]) {
        u64 o = db->h->reserved[0]; if (o + sizeof(ShHead) > db->n) die("%s is truncated", path);
        db->sh = (const ShHead *)(db->d + o);
        if (db->sh->off_goff + 8 * db->sh->ngoff > db->n) die("%s is truncated", path);
        db->shlay = (const u64 *)(db->d + db->sh->off_lay); db->shc = (const ShCell *)(db->d + db->sh->off_cell);
        db->shbox = (const i64 *)(db->d + db->sh->off_box); db->shgoff = (const u64 *)(db->d + db->sh->off_goff);
    }
    if (db->h->reserved[2]) {      /* text */
        u64 o = db->h->reserved[2], nt, nb; if (o > db->n || db->n - o < 16) die("%s is truncated", path);
        memcpy(&nt, db->d + o, 8); memcpy(&nb, db->d + o + 8, 8);
        if (nt > (db->n - o - 16) / sizeof(TextRow) || !nb || nb > db->n - o - 16 - nt * sizeof(TextRow) || db->d[o + 16 + nt * sizeof(TextRow) + nb - 1]) die("%s is truncated", path);
        db->txt = (const TextRow *)(db->d + o + 16); db->ntxt = nt; db->tstr = (const char *)(db->txt + nt); db->ntstr = nb;
    }
}
typedef struct { u32 child; int ori; i64 x, y; u64 name, pi, ei; } Link;   /* pi = placement record, ei = element of its array */
typedef struct { Db *db; Link chain[80]; int depth; u64 hits, limit; int only_leaf, stop; u64 *count; int shmode; u64 li; i64 rst[81][4]; u64 ei; void (*shape_cb)(void *q, u32 ci, const i64 *bx); void (*place_cb)(void *q, const Place *p, i64 ex, i64 ey); void *arg; } Q;
static void q_emit(Q *q, int leaf) {
    Db *db = q->db; Link *last = &q->chain[q->depth - 1];
    if (q->only_leaf && !leaf) return;
    if (q->limit && q->hits >= q->limit) { q->stop = 1; return; }
    q->hits++;
    if (q->count) { if (last->child != NOCELL) q->count[last->child]++; return; }
    static const i64 zero[4] = {0, 0, 0, 0}; i64 b[4], t[4];
    const CellRec *cc = last->child == NOCELL ? NULL : &db->cell[last->child];
    if (cc) { b[0] = cc->x0; b[1] = cc->y0; b[2] = cc->x1; b[3] = cc->y1; } else memcpy(b, zero, sizeof b);
    for (int k = q->depth - 1; k >= 0; k--) { box_fwd(b, q->chain[k].x, q->chain[k].y, q->chain[k].ori, t); memcpy(b, t, sizeof b); }
    for (int k = 0; k < q->depth; k++) { Link *l = &q->chain[k]; const char *cn = l->child == NOCELL ? "?" : db->str + db->cell[l->child].name; if (k) putchar('/'); if (l->name) fputs(db->str + l->name, stdout); else printf("<%s>", cn); }
    putchar('\t');
    for (int k = 0; k < q->depth; k++) { Link *l = &q->chain[k]; if (k) putchar('/'); fputs(l->child == NOCELL ? "?" : db->str + db->cell[l->child].name, stdout); }
    printf("\t%s\t%lld\t%lld\t%lld\t%lld\n", leaf ? "leaf" : "not-leaf", (long long)b[0], (long long)b[1], (long long)b[2], (long long)b[3]);
}
/* Queries work on a rectangle r = {x0, y0, x1, y1} in the coordinates of the current cell; a point is a rectangle of size 0. */
static u64 q_rec(Q *q, u32 ci, const i64 *r);
static void sh_hit(Q *q, const Place *p, i64 ex, i64 ey);
static void q_hit(Q *q, const Place *p, i64 ex, i64 ey, u64 *n, const i64 *r) {
    Db *db = q->db; (*n)++;
    if (q->depth >= 79 || q->stop) return;
    if (q->place_cb) { q->place_cb(q, p, ex, ey); return; }
    if (q->shmode) { sh_hit(q, p, ex, ey); return; }
    Link *l = &q->chain[q->depth++]; l->child = p->child; l->ori = p->ori; l->x = ex; l->y = ey; l->name = p->name;
    u64 deeper = 0; int haskids = (p->child != NOCELL && db->cell[p->child].np > 0);
    if (haskids) {
        i64 ax, ay, bx, by, cr[4];
        pt_inv(r[0], r[1], ex, ey, p->ori, &ax, &ay); pt_inv(r[2], r[3], ex, ey, p->ori, &bx, &by);
        cr[0] = ax < bx ? ax : bx; cr[1] = ay < by ? ay : by; cr[2] = ax > bx ? ax : bx; cr[3] = ay > by ? ay : by;
        deeper = q_rec(q, p->child, cr);
    }
    if (!deeper) q_emit(q, !haskids);
    q->depth--;
}
static void child_obox(Db *db, const Place *p, i64 *ob) {
    static const i64 zero[4] = {0, 0, 0, 0}; i64 cb[4];
    if (p->child == NOCELL) memcpy(cb, zero, sizeof cb); else { const CellRec *cc = &db->cell[p->child]; cb[0] = cc->x0; cb[1] = cc->y0; cb[2] = cc->x1; cb[3] = cc->y1; }
    box_fwd(cb, 0, 0, p->ori, ob);
}
static void q_place(Q *q, const Place *p, const i64 *r, u64 *n) {
    Db *db = q->db; i64 ob[4];
    if (q->stop) return;
    child_obox(db, p, ob);
    if (!p->rep) { if (r[2] >= p->x + ob[0] && r[0] <= p->x + ob[2] && r[3] >= p->y + ob[1] && r[1] <= p->y + ob[3]) { q->ei = 0; q_hit(q, p, p->x, p->y, n, r); } return; }
    const RepRec *rp = &db->rep[p->rep - 1];
    if (rp->ay == 0 && rp->bx == 0) {
        /* the two directions are independent: compute directly which elements can touch the rectangle */
        i64 i0 = 0, i1 = (i64)rp->nx - 1, j0 = 0, j1 = (i64)rp->ny - 1;
        i64 lo = r[0] - p->x - ob[2], hi = r[2] - p->x - ob[0];
        if (rp->ax > 0) { i64 a = -fdiv(-lo, rp->ax), b = fdiv(hi, rp->ax); if (a > i0) i0 = a; if (b < i1) i1 = b; }
        else if (rp->ax < 0) { i64 a = -fdiv(-hi, rp->ax), b = fdiv(lo, rp->ax); if (a > i0) i0 = a; if (b < i1) i1 = b; }
        else if (lo > 0 || hi < 0) return;
        lo = r[1] - p->y - ob[3]; hi = r[3] - p->y - ob[1];
        if (rp->by > 0) { i64 a = -fdiv(-lo, rp->by), b = fdiv(hi, rp->by); if (a > j0) j0 = a; if (b < j1) j1 = b; }
        else if (rp->by < 0) { i64 a = -fdiv(-hi, rp->by), b = fdiv(lo, rp->by); if (a > j0) j0 = a; if (b < j1) j1 = b; }
        else if (lo > 0 || hi < 0) return;
        for (i64 j = j0; j <= j1 && !q->stop; j++) for (i64 i = i0; i <= i1 && !q->stop; i++) { q->ei = (u64)j * rp->nx + (u64)i; q_hit(q, p, p->x + i * rp->ax, p->y + j * rp->by, n, r); }
    } else {
        if (rp->nx * rp->ny > 50000000ull) { fprintf(stderr, "warning: a skewed array with %llu elements was not searched\n", (unsigned long long)(rp->nx * rp->ny)); return; }
        for (u64 j = 0; j < rp->ny && !q->stop; j++) for (u64 i = 0; i < rp->nx && !q->stop; i++) {
            i64 ex = p->x + (i64)i * rp->ax + (i64)j * rp->bx, ey = p->y + (i64)i * rp->ay + (i64)j * rp->by;
            if (r[2] >= ex + ob[0] && r[0] <= ex + ob[2] && r[3] >= ey + ob[1] && r[1] <= ey + ob[3]) { q->ei = j * rp->nx + i; q_hit(q, p, ex, ey, n, r); }
        }
    }
}
static u64 q_rec(Q *q, u32 ci, const i64 *r) {
    Db *db = q->db; const CellRec *c = &db->cell[ci]; const Place *base = db->pl + c->p0; u64 n = 0;
    if (!c->gnx) { for (u64 k = 0; k < c->np && !q->stop; k++) q_place(q, base + k, r, &n); return n; }
    /* bucket range touched by the rectangle */
    i64 a0 = r[0] - c->gx0, b0 = r[1] - c->gy0, a1 = r[2] - c->gx0, b1 = r[3] - c->gy0;
    i64 gx0 = a0 < 0 ? 0 : a0 / c->tile, gy0 = b0 < 0 ? 0 : b0 / c->tile, gx1 = a1 < 0 ? -1 : a1 / c->tile, gy1 = b1 < 0 ? -1 : b1 / c->tile;
    if (gx1 >= (i64)c->gnx) gx1 = (i64)c->gnx - 1;
    if (gy1 >= (i64)c->gny) gy1 = (i64)c->gny - 1;
    u64 nb = (gx1 >= gx0 && gy1 >= gy0) ? (u64)(gx1 - gx0 + 1) * (u64)(gy1 - gy0 + 1) : 0;
    if (nb > c->np / 4 + 1) { for (u64 k = 0; k < c->np && !q->stop; k++) q_place(q, base + k, r, &n); return n; }   /* most of the cell: a plain scan is cheaper */
    for (u64 k = 0; k < c->nbig && !q->stop; k++) q_place(q, base + db->big[c->boff + k], r, &n);
    for (i64 gy = gy0; gy <= gy1 && !q->stop; gy++) for (i64 gx = gx0; gx <= gx1 && !q->stop; gx++) {
        const u64 *go = db->goff + c->goff + (u64)gy * c->gnx + (u64)gx;
        for (u64 k = go[0]; k < go[1] && !q->stop; k++) {
            const Place *p = base + db->gent[c->gent + k];
            if (nb > 1) {
                /* a placement listed in several buckets is taken only in the first bucket of its overlap with the query */
                i64 ob[4], x0, y0; child_obox(db, p, ob); x0 = p->x + ob[0]; y0 = p->y + ob[1];
                if (p->rep) { const RepRec *rp = &db->rep[p->rep - 1]; i64 xs[3] = {(i64)(rp->nx - 1) * rp->ax, (i64)(rp->ny - 1) * rp->bx, 0}, ys[3] = {(i64)(rp->nx - 1) * rp->ay, (i64)(rp->ny - 1) * rp->by, 0}, lx = 0, ly = 0; xs[2] = xs[0] + xs[1]; ys[2] = ys[0] + ys[1]; for (int t = 0; t < 3; t++) { if (xs[t] < lx) lx = xs[t]; if (ys[t] < ly) ly = ys[t]; } x0 += lx; y0 += ly; }
                i64 px0 = (x0 - c->gx0) / c->tile, py0 = (y0 - c->gy0) / c->tile;
                if (gx != (px0 > gx0 ? px0 : gx0) || gy != (py0 > gy0 ? py0 : gy0)) continue;
            }
            q_place(q, p, r, &n);
        }
    }
    return n;
}
/* ---------- shapes of one layer that touch a rectangle ---------- */
static i64 to_grid(double v, double unit, int um);
static void sh_rec(Q *q, u32 ci, const i64 *r);
/* a placement whose cell box touches the widened rectangle: go down only if the child's shapes can touch the real one */
static void sh_hit(Q *q, const Place *p, i64 ex, i64 ey) {
    Db *db = q->db; if (p->child == NOCELL) return;
    const ShCell *cs = &db->shc[(u64)p->child * db->sh->nlayer + q->li]; if (!cs->has_sub) return;
    const i64 *r = q->rst[q->depth]; i64 ax, ay, bx, by, cr[4];
    pt_inv(r[0], r[1], ex, ey, p->ori, &ax, &ay); pt_inv(r[2], r[3], ex, ey, p->ori, &bx, &by);
    cr[0] = ax < bx ? ax : bx; cr[1] = ay < by ? ay : by; cr[2] = ax > bx ? ax : bx; cr[3] = ay > by ? ay : by;
    if (cr[0] > cs->sub[2] || cr[2] < cs->sub[0] || cr[1] > cs->sub[3] || cr[3] < cs->sub[1]) return;
    Link *l = &q->chain[q->depth++]; l->child = p->child; l->ori = p->ori; l->x = ex; l->y = ey; l->name = p->name; l->pi = (u64)(p - db->pl); l->ei = q->ei;
    sh_rec(q, p->child, cr);
    q->depth--;
}
static void sh_out(Q *q, u32 ci, const i64 *bx) {
    Db *db = q->db;
    if (q->shape_cb) { q->shape_cb(q, ci, bx); return; }
    if (q->limit && q->hits >= q->limit) { q->stop = 1; return; }
    q->hits++;
    if (q->count) { q->count[ci]++; return; }
    i64 b[4], t[4]; memcpy(b, bx, sizeof b);
    for (int k = q->depth - 1; k >= 0; k--) { box_fwd(b, q->chain[k].x, q->chain[k].y, q->chain[k].ori, t); memcpy(b, t, sizeof b); }
    printf("%llu/%llu\t%lld\t%lld\t%lld\t%lld\t%s\t", (unsigned long long)db->shlay[2 * q->li], (unsigned long long)db->shlay[2 * q->li + 1], (long long)b[0], (long long)b[1], (long long)b[2], (long long)b[3], db->str + db->cell[ci].name);
    for (int k = 0; k < q->depth; k++) { Link *l = &q->chain[k]; if (k) putchar('/'); if (l->name) fputs(db->str + l->name, stdout); else printf("<%s>", db->str + db->cell[l->child].name); }
    putchar('\n');
}
static void sh_rec(Q *q, u32 ci, const i64 *r) {
    Db *db = q->db; const ShCell *s = &db->shc[(u64)ci * db->sh->nlayer + q->li];
    memcpy(q->rst[q->depth], r, sizeof(i64) * 4);
    if (s->n && !(r[0] > s->own[2] || r[2] < s->own[0] || r[1] > s->own[3] || r[3] < s->own[1])) {
        const i64 *bx = db->shbox + 4 * s->s0;
        for (u64 k = 0; k < s->nbig && !q->stop; k++) { const i64 *b = bx + 4 * k; if (b[0] <= r[2] && b[2] >= r[0] && b[1] <= r[3] && b[3] >= r[1]) sh_out(q, ci, b); }
        const i64 *sb = bx + 4 * s->nbig; const u64 *go = db->shgoff + s->goff;
        /* a bucketed box is at most 4 tiles wide and is filed under its lower-left corner: look 4 buckets further left and down */
        i64 gx0 = fdiv(r[0] - s->ox, s->tile) - 4, gy0 = fdiv(r[1] - s->oy, s->tile) - 4, gx1 = fdiv(r[2] - s->ox, s->tile), gy1 = fdiv(r[3] - s->oy, s->tile);
        if (gx0 < 0) gx0 = 0; if (gy0 < 0) gy0 = 0; if (gx1 >= (i64)s->gnx) gx1 = (i64)s->gnx - 1; if (gy1 >= (i64)s->gny) gy1 = (i64)s->gny - 1;
        for (i64 gy = gy0; gy <= gy1 && !q->stop; gy++) {
            const u64 *row = go + (u64)gy * s->gnx;
            for (u64 k = row[gx0]; k < row[gx1 + 1] && !q->stop; k++) { const i64 *b = sb + 4 * k; if (b[0] <= r[2] && b[2] >= r[0] && b[1] <= r[3] && b[3] >= r[1]) sh_out(q, ci, b); }
        }
    }
    if (!s->has_sub || q->stop || !db->cell[ci].np) return;
    i64 w[4] = {r[0] - s->margin, r[1] - s->margin, r[2] + s->margin, r[3] + s->margin};    /* a child's shapes may reach outside its cell box */
    q_rec(q, ci, w);
}
static void print_counts(Q *q);
/* shapes OUT X0 Y0 X1 Y1 [--layer L/D] [--um] [--count] [--limit N] */
static int cmd_shapes(int argc, char **argv) {
    const char *path = NULL, *lay = NULL; double v[4] = {0, 0, 0, 0}; int um = 0, na = 0, count = 0; u64 limit = 0;
    for (int k = 0; k < argc; k++) {
        if (!strcmp(argv[k], "--um")) um = 1; else if (!strcmp(argv[k], "--count")) count = 1;
        else if (!strcmp(argv[k], "--limit") && k + 1 < argc) limit = strtoull(argv[++k], NULL, 10);
        else if (!strcmp(argv[k], "--layer") && k + 1 < argc) lay = argv[++k];
        else if (!path) path = argv[k]; else if (na < 4) v[na++] = atof(argv[k]); else die("too many arguments");
    }
    if (!path || na != 4) die("usage: shapes OUT X0 Y0 X1 Y1 [--layer L/D] [--um] [--count] [--limit N]");
    Db db; db_open(&db, path);
    if (!db.sh) die("%s has no shapes: build it with --shapes LAYER/DATATYPE", path);
    u64 li = 0;
    if (lay) {
        char *e; u64 l = strtoull(lay, &e, 10), d = 0; if (*e == '/' || *e == '.') d = strtoull(e + 1, &e, 10);
        if (*e || lay[0] < '0' || lay[0] > '9') die("--layer must look like 68/20");
        for (li = 0; li < db.sh->nlayer; li++) if (db.shlay[2 * li] == l && db.shlay[2 * li + 1] == d) break;
        if (li == db.sh->nlayer) die("layer %llu/%llu was not stored in %s", (unsigned long long)l, (unsigned long long)d, path);
    } else if (db.sh->nlayer != 1) die("several layers are stored: pick one with --layer");
    static char obuf[1 << 20]; setvbuf(stdout, obuf, _IOFBF, sizeof obuf);
    i64 r[4], a = to_grid(v[0], db.h->unit, um), b = to_grid(v[1], db.h->unit, um), c = to_grid(v[2], db.h->unit, um), d = to_grid(v[3], db.h->unit, um);
    r[0] = a < c ? a : c; r[1] = b < d ? b : d; r[2] = a > c ? a : c; r[3] = b > d ? b : d;
    Q *q = xcalloc(1, sizeof(Q)); q->db = &db; q->limit = limit; q->shmode = 1; q->li = li;
    if (count) q->count = xcalloc(db.h->ncell ? db.h->ncell : 1, sizeof(u64));
    sh_rec(q, (u32)db.h->top, r);
    if (count) print_counts(q);
    return 0;
}
static i64 to_grid(double v, double unit, int um) { if (!um) return (i64)v; double a = v * unit; return (i64)(a < 0 ? a - 0.5 : a + 0.5); }
static void print_counts(Q *q) {
    Db *db = q->db; u64 tot = 0;
    for (u64 k = 0; k < db->h->ncell; k++) if (q->count[k]) { printf("%llu\t%s\n", (unsigned long long)q->count[k], db->str + db->cell[k].name); tot += q->count[k]; }
    printf("%llu\t(total)\n", (unsigned long long)tot);
}
/* at X Y; region X0 Y0 X1 Y1; flat. Options: --um, --count (counts per cell instead of one line per hit), --limit N, --leaf */
static int cmd_query(int argc, char **argv, int kind) {
    const char *path = NULL; double v[4] = {0, 0, 0, 0}; int um = 0, na = 0, count = 0, leaf = (kind == 2); u64 limit = 0; int need = kind == 0 ? 2 : kind == 1 ? 4 : 0;
    for (int k = 0; k < argc; k++) {
        if (!strcmp(argv[k], "--um")) um = 1; else if (!strcmp(argv[k], "--plain")) { } else if (!strcmp(argv[k], "--count")) count = 1; else if (!strcmp(argv[k], "--leaf")) leaf = 1;
        else if (!strcmp(argv[k], "--limit") && k + 1 < argc) limit = strtoull(argv[++k], NULL, 10);
        else if (!path) path = argv[k]; else if (na < need) v[na++] = atof(argv[k]); else die("too many arguments");
    }
    if (!path || na != need) die(kind == 0 ? "usage: table at OUT.odb X Y [--um]" : kind == 1 ? "usage: table region OUT.odb X0 Y0 X1 Y1 [--um] [--leaf] [--count] [--limit N]" : "usage: table flat OUT.odb [--count] [--limit N]");
    Db db; db_open(&db, path);
    static char obuf[1 << 20]; setvbuf(stdout, obuf, _IOFBF, sizeof obuf);
    i64 r[4]; const CellRec *t = &db.cell[db.h->top];
    if (kind == 0) { r[0] = r[2] = to_grid(v[0], db.h->unit, um); r[1] = r[3] = to_grid(v[1], db.h->unit, um); }
    else if (kind == 1) { i64 a = to_grid(v[0], db.h->unit, um), b = to_grid(v[1], db.h->unit, um), c = to_grid(v[2], db.h->unit, um), d = to_grid(v[3], db.h->unit, um); r[0] = a < c ? a : c; r[1] = b < d ? b : d; r[2] = a > c ? a : c; r[3] = b > d ? b : d; }
    else { r[0] = t->x0; r[1] = t->y0; r[2] = t->x1; r[3] = t->y1; }
    Q q; memset(&q, 0, sizeof q); q.db = &db; q.limit = limit; q.only_leaf = leaf;
    if (count) q.count = xcalloc(db.h->ncell ? db.h->ncell : 1, sizeof(u64));
    q_rec(&q, (u32)db.h->top, r);
    if (count) print_counts(&q);
    return 0;
}
static int cmd_dump(int argc, char **argv) {
    if (argc < 1) die("usage: table dump OUT.odb");
    Db db; db_open(&db, argv[0]);
    static char obuf[1 << 22]; setvbuf(stdout, obuf, _IOFBF, sizeof obuf);
    printf("TOP\t%s\n", db.str + db.cell[db.h->top].name);
    for (u64 k = 0; k < db.h->ncell; k++) {
        const CellRec *c = &db.cell[k]; const char *pn = db.str + c->name;
        printf("C\t%s\t%lld,%lld,%lld,%lld\t%u\t%llu\n", pn, (long long)c->x0, (long long)c->y0, (long long)c->x1, (long long)c->y1, c->src, (unsigned long long)c->nflat);
        for (u64 p = 0; p < c->np; p++) {
            const Place *pl = &db.pl[c->p0 + p]; const char *cn = pl->child == NOCELL ? "?" : db.str + db.cell[pl->child].name; const char *nm = pl->name ? db.str + pl->name : "";
            if (!pl->rep) printf("P\t%s\t%s\t%lld\t%lld\t%d\t%s\n", pn, cn, (long long)pl->x, (long long)pl->y, pl->ori, nm);
            else { const RepRec *r = &db.rep[pl->rep - 1]; for (u64 j = 0; j < r->ny; j++) for (u64 i = 0; i < r->nx; i++) printf("P\t%s\t%s\t%lld\t%lld\t%d\t%s\n", pn, cn, (long long)(pl->x + (i64)i * r->ax + (i64)j * r->bx), (long long)(pl->y + (i64)i * r->ay + (i64)j * r->by), pl->ori, nm); }
        }
    }
    return 0;
}
static int cmd_info(int argc, char **argv) {
    if (argc < 1) die("usage: table info OUT.odb");
    Db db; db_open(&db, argv[0]); const Header *h = db.h;
    printf("top %s\ncells %llu\nplacement_records %llu\narray_records %llu\nflat_instances %llu\nskipped %llu\ngrid_per_um %g\nboundary %lld/%lld\nbytes %llu\n", db.str + db.cell[h->top].name, (unsigned long long)h->ncell, (unsigned long long)h->nplace, (unsigned long long)h->nrep,
           (unsigned long long)h->nflat, (unsigned long long)h->skipped, h->unit, (long long)h->layer, (long long)h->dtype, (unsigned long long)db.n);
    if (db.sh) { printf("shapes"); for (u64 l = 0; l < db.sh->nlayer; l++) printf(" %llu/%llu", (unsigned long long)db.shlay[2 * l], (unsigned long long)db.shlay[2 * l + 1]); printf("\nshape_boxes %llu\n", (unsigned long long)db.sh->nshape); }
    return 0;
}
/* ---------- convert to SQLite (same tables as table.py in merge mode) ---------- */
#ifdef WITH_SQLITE
static void sq(sqlite3 *d, const char *sql) { char *e = NULL; if (sqlite3_exec(d, sql, NULL, NULL, &e) != SQLITE_OK) die("sqlite: %s", e ? e : "?"); }
static int cmp_i64(const void *a, const void *b) { i64 x = *(const i64 *)a, y = *(const i64 *)b; return x < y ? -1 : x > y ? 1 : 0; }
typedef struct { i64 dim; u32 child; } DimC;
static int cmp_dim(const void *a, const void *b) { i64 x = ((const DimC *)a)->dim, y = ((const DimC *)b)->dim; return x < y ? -1 : x > y ? 1 : 0; }
static int cmd_export(int argc, char **argv) {
    if (argc < 2) die("usage: table export OUT.odb OUT.db");
    double t0 = now();
    Db db; db_open(&db, argv[0]); const Header *h = db.h;
    remove(argv[1]);
    sqlite3 *d; if (sqlite3_open(argv[1], &d) != SQLITE_OK) die("cannot create %s", argv[1]);
    sq(d, "pragma journal_mode=off; pragma synchronous=off; pragma page_size=65536; pragma cache_size=-1000000;"
          "create table cell(id integer primary key, name text, x0 int, y0 int, x1 int, y1 int, box_src int, n_place int, tile int, ox int, oy int);"
          "create table place(id integer primary key, parent int, child int, x int, y int, ori int, name text, x0 int, y0 int, x1 int, y1 int, tile int);"
          "create table meta(key text primary key, value); begin");
    sqlite3_stmt *ic, *ip;
    if (sqlite3_prepare_v2(d, "insert into cell values(?,?,?,?,?,?,?,?,?,?,?)", -1, &ic, NULL) != SQLITE_OK) die("sqlite: %s", sqlite3_errmsg(d));
    if (sqlite3_prepare_v2(d, "insert into place(parent,child,x,y,ori,name,x0,y0,x1,y1,tile) values(?,?,?,?,?,?,?,?,?,?,?)", -1, &ip, NULL) != SQLITE_OK) die("sqlite: %s", sqlite3_errmsg(d));
    u64 nc = h->ncell, rows = 0;
    u64 *cnt = xcalloc(nc ? nc : 1, sizeof(u64)); DimC *touched = xmalloc(sizeof(DimC) * (nc ? nc : 1));
    static const i64 zero[4] = {0, 0, 0, 0};
    for (u64 k = 0; k < nc; k++) {
        const CellRec *c = &db.cell[k]; const Place *base = db.pl + c->p0;
        /* tile size and origin: same algorithm as the Python version (covers 99.9% of the rows), so its "at" can query this file directly */
        i64 T = 256, ox = 0, oy = 0;
        if (c->np) {
            u64 nt = 0, total = 0; int he = 0; i64 e[4] = {0, 0, 0, 0}, maxdim = 0;
            for (u64 p = 0; p < c->np; p++) {
                const Place *pl = &base[p]; u64 m = 1; i64 lx0 = 0, ly0 = 0, lx1 = 0, ly1 = 0;
                if (pl->rep) {
                    const RepRec *r = &db.rep[pl->rep - 1]; m = r->nx * r->ny;
                    i64 xs[3] = {(i64)(r->nx - 1) * r->ax, (i64)(r->ny - 1) * r->bx, 0}, ys[3] = {(i64)(r->nx - 1) * r->ay, (i64)(r->ny - 1) * r->by, 0}; xs[2] = xs[0] + xs[1]; ys[2] = ys[0] + ys[1];
                    for (int q = 0; q < 3; q++) { if (xs[q] < lx0) lx0 = xs[q]; if (xs[q] > lx1) lx1 = xs[q]; if (ys[q] < ly0) ly0 = ys[q]; if (ys[q] > ly1) ly1 = ys[q]; }
                }
                box_add(&he, e, pl->x + lx0, pl->y + ly0, pl->x + lx1, pl->y + ly1);
                total += m;
                if (pl->child != NOCELL) { if (!cnt[pl->child]) touched[nt++].child = pl->child; cnt[pl->child] += m; }
            }
            for (u64 q = 0; q < nt; q++) { const CellRec *cc = &db.cell[touched[q].child]; i64 w = cc->x1 - cc->x0, hh = cc->y1 - cc->y0; touched[q].dim = w > hh ? w : hh; if (touched[q].dim > maxdim) maxdim = touched[q].dim; }
            qsort(touched, nt, sizeof(DimC), cmp_dim);
            u64 acc = 0;
            for (u64 q = 0; q < nt; q++) {
                if (total && (double)acc >= 0.999 * (double)total) break;
                acc += cnt[touched[q].child];
                while (T < touched[q].dim) T *= 2;
            }
            for (u64 q = 0; q < nt; q++) cnt[touched[q].child] = 0;
            ox = e[0] - maxdim - T; oy = e[1] - maxdim - T;
        }
        sqlite3_bind_int64(ic, 1, (i64)k + 1); sqlite3_bind_text(ic, 2, db.str + c->name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(ic, 3, c->x0); sqlite3_bind_int64(ic, 4, c->y0); sqlite3_bind_int64(ic, 5, c->x1); sqlite3_bind_int64(ic, 6, c->y1);
        sqlite3_bind_int64(ic, 7, c->src); sqlite3_bind_int64(ic, 8, (i64)c->nflat); sqlite3_bind_int64(ic, 9, T); sqlite3_bind_int64(ic, 10, ox); sqlite3_bind_int64(ic, 11, oy);
        if (sqlite3_step(ic) != SQLITE_DONE) die("sqlite: %s", sqlite3_errmsg(d));
        sqlite3_reset(ic);
        for (u64 p = 0; p < c->np; p++) {
            const Place *pl = &base[p]; i64 cb[4], ob[4];
            if (pl->child == NOCELL) memcpy(cb, zero, sizeof cb); else { const CellRec *cc = &db.cell[pl->child]; cb[0] = cc->x0; cb[1] = cc->y0; cb[2] = cc->x1; cb[3] = cc->y1; }
            box_fwd(cb, 0, 0, pl->ori, ob);
            i64 w = ob[2] - ob[0], hh = ob[3] - ob[1]; int big = (w > hh ? w : hh) > T;
            u64 nx = 1, ny = 1; i64 ax = 0, ay = 0, bx = 0, by = 0;
            if (pl->rep) { const RepRec *r = &db.rep[pl->rep - 1]; nx = r->nx; ny = r->ny; ax = r->ax; ay = r->ay; bx = r->bx; by = r->by; }
            sqlite3_bind_int64(ip, 1, (i64)k + 1);
            if (pl->child == NOCELL) sqlite3_bind_null(ip, 2); else sqlite3_bind_int64(ip, 2, (i64)pl->child + 1);
            sqlite3_bind_int64(ip, 5, pl->ori);
            if (pl->name) sqlite3_bind_text(ip, 6, db.str + pl->name, -1, SQLITE_STATIC); else sqlite3_bind_null(ip, 6);
            for (u64 j = 0; j < ny; j++) for (u64 i = 0; i < nx; i++) {
                i64 x = pl->x + (i64)i * ax + (i64)j * bx, y = pl->y + (i64)i * ay + (i64)j * by;
                sqlite3_bind_int64(ip, 3, x); sqlite3_bind_int64(ip, 4, y);
                sqlite3_bind_int64(ip, 7, x + ob[0]); sqlite3_bind_int64(ip, 8, y + ob[1]); sqlite3_bind_int64(ip, 9, x + ob[2]); sqlite3_bind_int64(ip, 10, y + ob[3]);
                if (big) sqlite3_bind_null(ip, 11); else sqlite3_bind_int64(ip, 11, ((x + ob[0] - ox) / T) * 16777216 + (y + ob[1] - oy) / T);
                if (sqlite3_step(ip) != SQLITE_DONE) die("sqlite: %s", sqlite3_errmsg(d));
                sqlite3_reset(ip); rows++;
            }
        }
    }
    sqlite3_finalize(ic); sqlite3_finalize(ip);
    double t1 = now();
    sq(d, "commit; create index place_pt on place(parent, tile)");
    double t2 = now();
    char *m = sqlite3_mprintf("insert into meta values('mode','hier'),('top',%Q),('top_id',%lld),('grid_per_um',%.17g),('boundary','%lld/%lld'),('cells',%lld),('placements',%lld),('flat_instances',%lld),('source','table export'),('warnings','')",
                              db.str + db.cell[h->top].name, (long long)h->top + 1, h->unit, (long long)h->layer, (long long)h->dtype, (long long)nc, (long long)rows, (long long)h->nflat);
    sq(d, m); sqlite3_free(m);
    /* shapes: the same tables and the same tile rule as the Python tool, so its "shapes" command reads this output too.
       The boxes go to OUT.db.shapes/s_000.db; shapecell, shapeext, shapeparts and three meta rows go to OUT.db. */
    u64 nshape = 0;
    {
        size_t pl = strlen(argv[1]); char *dir = xmalloc(pl + 32), *fn = xmalloc(pl + 64);
        snprintf(dir, pl + 32, "%s.shapes", argv[1]);
        for (int k = 0; k < 1024; k++) { snprintf(fn, pl + 64, "%s/s_%03d.db", dir, k); if (remove(fn) && k > 16) break; }      /* files of an earlier export */
        rmdir(dir);
        if (db.sh) {
            const ShHead *sh = db.sh; u64 nl = sh->nlayer;
            if (mkdir(dir, 0777) && errno != EEXIST) die("cannot create %s: %s", dir, strerror(errno));
            snprintf(fn, pl + 64, "%s/s_000.db", dir);
            sqlite3 *sd; if (sqlite3_open(fn, &sd) != SQLITE_OK) die("cannot create %s", fn);
            sq(sd, "pragma journal_mode=off; pragma synchronous=off; pragma page_size=65536; pragma cache_size=-200000;"
                   "create table shape(id integer primary key, cell int, layer int, dtype int, x0 int, y0 int, x1 int, y1 int, tile int); begin");
            sq(d, "create table shapecell(cell int, layer int, dtype int, n int, x0 int, y0 int, x1 int, y1 int, tile int, ox int, oy int, part int, primary key(cell, layer, dtype)) without rowid;"
                  "create table shapeext(cell int, layer int, dtype int, x0 int, y0 int, x1 int, y1 int, margin int, primary key(cell, layer, dtype)) without rowid;"
                  "create table shapeparts(id integer primary key, file text); insert into shapeparts values(0, 's_000.db'); begin");
            sqlite3_stmt *is, *isc, *ie;
            if (sqlite3_prepare_v2(sd, "insert into shape(cell,layer,dtype,x0,y0,x1,y1,tile) values(?,?,?,?,?,?,?,?)", -1, &is, NULL) != SQLITE_OK) die("sqlite: %s", sqlite3_errmsg(sd));
            if (sqlite3_prepare_v2(d, "insert into shapecell values(?,?,?,?,?,?,?,?,?,?,?,0)", -1, &isc, NULL) != SQLITE_OK) die("sqlite: %s", sqlite3_errmsg(d));
            if (sqlite3_prepare_v2(d, "insert into shapeext values(?,?,?,?,?,?,?,?)", -1, &ie, NULL) != SQLITE_OK) die("sqlite: %s", sqlite3_errmsg(d));
            i64 *dims = NULL; u64 cdims = 0;
            for (u64 k = 0; k < nc; k++) for (u64 l = 0; l < nl; l++) {
                const ShCell *x = &db.shc[k * nl + l]; i64 L = (i64)db.shlay[2 * l], D = (i64)db.shlay[2 * l + 1];
                if (x->has_sub) {
                    sqlite3_bind_int64(ie, 1, (i64)k + 1); sqlite3_bind_int64(ie, 2, L); sqlite3_bind_int64(ie, 3, D);
                    for (int q = 0; q < 4; q++) sqlite3_bind_int64(ie, 4 + q, x->sub[q]);
                    sqlite3_bind_int64(ie, 8, x->margin);
                    if (sqlite3_step(ie) != SQLITE_DONE) die("sqlite: %s", sqlite3_errmsg(d));
                    sqlite3_reset(ie);
                }
                if (!x->n) continue;
                const i64 *bx = db.shbox + 4 * x->s0;
                if (x->n > cdims) { cdims = x->n + x->n / 2 + 16; dims = xrealloc(dims, cdims * 8); }
                for (u64 q = 0; q < x->n; q++) { i64 w = bx[4 * q + 2] - bx[4 * q], hh = bx[4 * q + 3] - bx[4 * q + 1]; dims[q] = w > hh ? w : hh; }
                qsort(dims, x->n, sizeof(i64), cmp_i64);
                u64 at = x->n * 99 / 100; if (at > x->n - 1) at = x->n - 1;
                i64 T = dims[at] > 1 ? dims[at] : 1, ew = x->own[2] - x->own[0], eh = x->own[3] - x->own[1], lim = ((ew > eh ? ew : eh) >> 22) + 1;      /* tile = side of the 99th percentile shape; its number must fit in 24 bits */
                if (T < lim) T = lim;
                sqlite3_bind_int64(isc, 1, (i64)k + 1); sqlite3_bind_int64(isc, 2, L); sqlite3_bind_int64(isc, 3, D); sqlite3_bind_int64(isc, 4, (i64)x->n);
                for (int q = 0; q < 4; q++) sqlite3_bind_int64(isc, 5 + q, x->own[q]);
                sqlite3_bind_int64(isc, 9, T); sqlite3_bind_int64(isc, 10, x->own[0]); sqlite3_bind_int64(isc, 11, x->own[1]);
                if (sqlite3_step(isc) != SQLITE_DONE) die("sqlite: %s", sqlite3_errmsg(d));
                sqlite3_reset(isc);
                sqlite3_bind_int64(is, 1, (i64)k + 1); sqlite3_bind_int64(is, 2, L); sqlite3_bind_int64(is, 3, D);
                for (u64 q = 0; q < x->n; q++) {
                    const i64 *b = bx + 4 * q; i64 w = b[2] - b[0], hh = b[3] - b[1];
                    for (int t = 0; t < 4; t++) sqlite3_bind_int64(is, 4 + t, b[t]);
                    if ((w > hh ? w : hh) > T) sqlite3_bind_null(is, 8); else sqlite3_bind_int64(is, 8, ((b[0] - x->own[0]) / T) * 16777216 + (b[1] - x->own[1]) / T);
                    if (sqlite3_step(is) != SQLITE_DONE) die("sqlite: %s", sqlite3_errmsg(sd));
                    sqlite3_reset(is); nshape++;
                }
            }
            free(dims); sqlite3_finalize(is); sqlite3_finalize(isc); sqlite3_finalize(ie);
            /* shapes whose box is not their outline, with the outline: the same table as table.py writes */
            sq(sd, "create table odd(cell int, layer int, dtype int, x0 int, y0 int, x1 int, y1 int, geo text)");
            if (db.h->reserved[1]) {
                u64 oo = db.h->reserved[1]; if (oo + 16 > db.n) die("%s is truncated", argv[0]);
                u64 nrow = *(const u64 *)(db.d + oo), nstr = *(const u64 *)(db.d + oo + 8);
                if (oo + 16 + sizeof(OddRow) * nrow + nstr > db.n) die("%s is truncated", argv[0]);
                const OddRow *orow = (const OddRow *)(db.d + oo + 16); const char *ostr = (const char *)(db.d + oo + 16 + sizeof(OddRow) * nrow);
                sqlite3_stmt *io;
                if (sqlite3_prepare_v2(sd, "insert into odd values(?,?,?,?,?,?,?,?)", -1, &io, NULL) != SQLITE_OK) die("sqlite: %s", sqlite3_errmsg(sd));
                for (u64 k = 0; k < nrow; k++) {
                    const OddRow *r = &orow[k];
                    if (r->li >= nl || r->soff + r->slen > nstr) die("%s is damaged", argv[0]);
                    sqlite3_bind_int64(io, 1, (i64)r->cell + 1); sqlite3_bind_int64(io, 2, (i64)db.shlay[2 * r->li]); sqlite3_bind_int64(io, 3, (i64)db.shlay[2 * r->li + 1]);
                    for (int t = 0; t < 4; t++) sqlite3_bind_int64(io, 4 + t, r->b[t]);
                    if (r->slen) sqlite3_bind_text(io, 8, ostr + r->soff, (int)r->slen, SQLITE_STATIC); else sqlite3_bind_null(io, 8);
                    if (sqlite3_step(io) != SQLITE_DONE) die("sqlite: %s", sqlite3_errmsg(sd));
                    sqlite3_reset(io);
                }
                sqlite3_finalize(io);
            }
            sq(sd, "commit; create index shape_ct on shape(cell, layer, dtype, tile)"); sqlite3_close(sd);
            SBuf lb; memset(&lb, 0, sizeof lb);
            for (u64 l = 0; l < nl; l++) { char t[64]; int n = snprintf(t, sizeof t, "%s%llu/%llu", l ? "," : "", (unsigned long long)db.shlay[2 * l], (unsigned long long)db.shlay[2 * l + 1]); sb_add(&lb, t, (u64)n); lb.n--; }
            char *q = sqlite3_mprintf("commit; insert into meta values('shapes',%Q),('shapes_count',%lld),('shapes_approx',%lld)", lb.s ? lb.s : "", (long long)nshape, (long long)sh->approx);
            sq(d, q); sqlite3_free(q); free(lb.s);
            printf("exported %llu shape boxes to %s\n", (unsigned long long)nshape, fn);
        }
        free(dir); free(fn);
    }
    sqlite3_close(d);
    struct stat sb; stat(argv[1], &sb);
    printf("exported %llu cells, %llu placement rows to %s (%.1f MB): rows %.2fs, index %.2fs, total %.2fs\n", (unsigned long long)nc, (unsigned long long)rows, argv[1], sb.st_size / 1e6, t1 - t0, t2 - t1, now() - t0);
    return 0;
}
#else
static int cmd_export(int argc, char **argv) { (void)argc; (void)argv; die("this build has no SQLite support: compile with -DWITH_SQLITE and -lsqlite3"); return 2; }
#endif

#ifndef TABLE_NO_MAIN
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: table build|at|region|flat|shapes|dump|info|export ...\n"); return 2; }
    if (!strcmp(argv[1], "build")) return cmd_build(argc - 2, argv + 2);
    if (!strcmp(argv[1], "at")) return cmd_query(argc - 2, argv + 2, 0);
    if (!strcmp(argv[1], "region")) return cmd_query(argc - 2, argv + 2, 1);
    if (!strcmp(argv[1], "flat")) return cmd_query(argc - 2, argv + 2, 2);
    if (!strcmp(argv[1], "shapes")) return cmd_shapes(argc - 2, argv + 2);
    if (!strcmp(argv[1], "dump")) return cmd_dump(argc - 2, argv + 2);
    if (!strcmp(argv[1], "info")) return cmd_info(argc - 2, argv + 2);
    if (!strcmp(argv[1], "export")) return cmd_export(argc - 2, argv + 2);
    die("unknown command %s", argv[1]); return 2;
}
#endif
/* ==================== part 2: opens and shorts on the index ==================== */
#ifndef BUILD_TABLE
#include <strings.h>
/* below these sizes the plain way is used; the tests build with all of them at 0 so that small cases take the other paths too */
#define COORD_MAX ((i64)1 << 61)      /* every coordinate used stays inside this, so sums and differences of two fit 64 bits */
#ifndef JOIN_MIN
#define JOIN_MIN 16384.0    /* two lists of shapes: product of their lengths from which a grid is used */
#endif
#ifndef PAR_MIN
#define PAR_MIN 4096        /* work in a cell from which threads are started */
#endif
#ifndef BIG_MIN
#define BIG_MIN 64          /* large shapes of a cell and layer from which they get their own grid */
#endif
#ifndef LSPAN_MAX
#define LSPAN_MAX 64        /* buckets a placement record may cover before it goes to the list read by every search */
#endif
#ifndef BSPAN_MAX
#define BSPAN_MAX 2048      /* the same for a large shape */
#endif
#ifndef LIST_MAX
#define LIST_MAX 2048       /* shapes below a placement up to which a pair is handled with two lists; above, shape by shape */
#endif
#ifndef STRIP_MIN
#define STRIP_MIN 200000    /* shapes below both placements from which their pair is cut into strips that several threads take */
#endif
#ifndef STRIP_Q_MAX
#define STRIP_Q_MAX 4096    /* strips that may wait for a thread; a further one is done by the thread that made it */
#endif
#ifndef JSPAN_MAX
#define JSPAN_MAX 256       /* the same for a shape in the grid of two lists */
#endif

typedef struct { char name[48]; int isvia, lo, hi; u64 li; } NLay;      /* li = layer number inside the index */
static NLay g_lay[MAXSHL]; static int g_nlay;
static Db g_db;
static u64 *g_own;      /* per cell, g_nlay + 1 numbers: first own number of each layer; the last is the count of own shapes */
static u64 *g_size;     /* per cell: how many numbers its subtree uses */
static u64 *g_comp;     /* per cell: how many groups its subtree has */
static u64 *g_pbase;    /* per placement record: first number of its first element, inside the parent */
typedef struct { u64 *key, *val; u64 cap, n; } Map;                     /* number -> the number it was merged into */
static Map *g_map;      /* per cell */
#define NOKEY 0xFFFFFFFFFFFFFFFFull
static u32 g_active = NOCELL;       /* the large cell whose table the merging thread is writing */
static __thread u32 t_active = NOCELL;      /* the cell whose table THIS thread is writing right now; every other table is only read */
static u64 *g_nun;                  /* per cell: merges that joined two groups */
#define NBUILD 64
static pthread_mutex_t g_build_mu[NBUILD];      /* building a grid of a cell and layer: one lock per bucket of (cell, layer), so different cells and the layers of one cell do not wait for each other */
static int g_box_mode;

/* ---- real outlines: rows of the index -> rectangles in the cell's own coordinates, made on first use ---- */
typedef struct { u64 p0; u32 np; u8 state; } Out;      /* state 0 not made yet, 1 pieces, 2 only the box is usable */
static const OddRow *g_orow; static const char *g_ostr; static u64 g_norow;
static Out *g_out; static i64 *g_piece; static u64 g_npiece, g_cpiece;
static u64 *g_rowtab, g_rowmask;                        /* (cell, layer, box) -> row + 1 */
static u8 *g_oddbit;                                    /* per stored shape: it has a row */
/* Several shapes of one cell with the same layer and box have one row, with the polygons of all of them. When the row has exactly one polygon
   per shape, every shape gets its own (which of them gets which does not matter: nothing else tells them apart); the row is then 'split':
   state 3, p0 = first of its outlines in g_sub, and g_subtab says which one a stored shape has. Otherwise one of the shapes is a path with
   bends, cut into rectangles: a right-angled shape that reaches all four sides of the box overlaps every other shape that does [box_cross], so the
   shapes of the row are joined anyway and the union is their outline. */
static Out *g_sub; static u64 g_nsub; static u64 *g_subtab, g_submask;      /* stored shape + 1 -> index in g_sub + 1 (two words per slot) */
static inline u64 row_hash(u64 cell, u64 li, const i64 *b) { u64 h = cell * 0x9e3779b97f4a7c15ull + li; for (int k = 0; k < 4; k++) h = (h ^ (u64)b[k]) * 0xff51afd7ed558ccdull; return h ^ (h >> 31); }
static u64 row_of(u64 cell, u64 li, const i64 *b) {
    for (u64 h = row_hash(cell, li, b) & g_rowmask;; h = (h + 1) & g_rowmask) {
        u64 v = g_rowtab[h]; if (!v) return NOKEY;
        const OddRow *r = &g_orow[v - 1]; if (r->cell == cell && r->li == li && !memcmp(r->b, b, sizeof r->b)) return v - 1;
    }
}
/* a piece is a convex shape with four corners, 8 numbers; a triangle repeats its last corner */
static void quad_push(i64 ax, i64 ay, i64 bx, i64 by, i64 cx, i64 cy, i64 dx, i64 dy) {
    if (g_npiece == g_cpiece) { g_cpiece = g_cpiece ? g_cpiece * 2 : 1024; g_piece = xrealloc(g_piece, 64 * g_cpiece); }
    i64 *q = g_piece + 8 * g_npiece++; q[0] = ax; q[1] = ay; q[2] = bx; q[3] = by; q[4] = cx; q[5] = cy; q[6] = dx; q[7] = dy;
}
static void piece_push(i64 x0, i64 y0, i64 x1, i64 y1) { quad_push(x0, y0, x1, y0, x1, y1, x0, y1); }
typedef __int128 i128;
static inline int quad_area(const i64 *p, const i64 *q);
static inline i128 cross3(const i64 *a, const i64 *b, const i64 *c) { return ((i128)b[0] - a[0]) * ((i128)c[1] - a[1]) - ((i128)b[1] - a[1]) * ((i128)c[0] - a[0]); }
/* a polygon with slanted edges -> triangles, by cutting ears; corners stay the polygon's own points, so nothing is rounded.
   Returns 0 when it cannot (a polygon that touches itself, or too many points): the caller then keeps only the box. */
static int poly_tris(const i64 *vin, u64 n) {
    i64 *v = xmalloc(16 * n); u64 m = 0;
    for (u64 k = 0; k < n; k++) { if (m && v[2 * m - 2] == vin[2 * k] && v[2 * m - 1] == vin[2 * k + 1]) continue; v[2 * m] = vin[2 * k]; v[2 * m + 1] = vin[2 * k + 1]; m++; }
    while (m > 1 && v[0] == v[2 * m - 2] && v[1] == v[2 * m - 1]) m--;
    i128 area = 0; for (u64 k = 0; k < m; k++) { const i64 *a = v + 2 * k, *b = v + 2 * ((k + 1) % m); area += (i128)a[0] * b[1] - (i128)a[1] * b[0]; }
    for (int again = 1; again && m >= 3;) {      /* points on a straight run add nothing */
        again = 0;
        for (u64 i = 0; i < m && m >= 3; i++) { const i64 *a = v + 2 * ((i + m - 1) % m), *b = v + 2 * i, *c = v + 2 * ((i + 1) % m); if (cross3(a, b, c) == 0 && ((a[0] <= b[0] && b[0] <= c[0]) || (a[0] >= b[0] && b[0] >= c[0])) && ((a[1] <= b[1] && b[1] <= c[1]) || (a[1] >= b[1] && b[1] >= c[1]))) { memmove(v + 2 * i, v + 2 * i + 2, 16 * (m - i - 1)); m--; i--; again = 1; } }
    }
    if (m < 3 || area == 0 || m > 20000) { free(v); return 0; }
    int sg = area > 0 ? 1 : -1; u64 first = g_npiece, guard = 0; i128 want = area * sg;
    while (m > 3) {
        int cut = 0;
        for (u64 i = 0; i < m && !cut; i++) {
            const i64 *a = v + 2 * ((i + m - 1) % m), *b = v + 2 * i, *c = v + 2 * ((i + 1) % m); i128 cr = cross3(a, b, c);
            if (cr == 0) { memmove(v + 2 * i, v + 2 * i + 2, 16 * (m - i - 1)); m--; cut = 1; break; }      /* a point on a straight run: drop it */
            if ((cr > 0 ? 1 : -1) != sg) continue;
            int clear = 1;
            for (u64 j = 0; j < m && clear; j++) {
                const i64 *p = v + 2 * j; if (p == a || p == b || p == c) continue;
                if ((p[0] == a[0] && p[1] == a[1]) || (p[0] == b[0] && p[1] == b[1]) || (p[0] == c[0] && p[1] == c[1])) continue;
                i128 d1 = cross3(a, b, p) * sg, d2 = cross3(b, c, p) * sg, d3 = cross3(c, a, p) * sg;
                if (d1 >= 0 && d2 >= 0 && d3 >= 0) clear = 0;       /* another corner inside or on this triangle */
            }
            if (!clear) continue;
            quad_push(a[0], a[1], b[0], b[1], c[0], c[1], c[0], c[1]);
            memmove(v + 2 * i, v + 2 * i + 2, 16 * (m - i - 1)); m--; cut = 1;
        }
        if (!cut || ++guard > 3 * n + 8) { g_npiece = first; free(v); return 0; }
    }
    if (m == 3 && cross3(v, v + 2, v + 4) != 0) quad_push(v[0], v[1], v[2], v[3], v[4], v[5], v[4], v[5]);
    free(v);
    /* the triangles must add up to exactly the area of the outline; if not (an outline that crosses or touches itself) the cut is not trusted */
    i128 got = 0; for (u64 z = first; z < g_npiece; z++) { const i64 *q = g_piece + 8 * z; i128 c = cross3(q, q + 2, q + 4); got += c < 0 ? -c : c; }
    if (got != want) { g_npiece = first; return 0; }
    /* ... and no two of them may share area (an outline traced twice passes the sum, but its triangles lie on each other) */
    for (u64 x = first; x < g_npiece; x++) for (u64 y = x + 1; y < g_npiece; y++) if (quad_area(g_piece + 8 * x, g_piece + 8 * y)) { g_npiece = first; return 0; }
    return g_npiece > first;
}
static int cmp_i64(const void *a, const void *b) { i64 x = *(const i64 *)a, y = *(const i64 *)b; return x < y ? -1 : x > y; }
/* one polygon with only horizontal and vertical edges -> rectangles (cut at every y of a vertex; inside = odd number of edges to the left) */
static int poly_rects(const i64 *v, u64 n, u64 first) {
    for (u64 k = 0; k < n; k++) { const i64 *a = v + 2 * k, *b = v + 2 * ((k + 1) % n); if (a[0] != b[0] && a[1] != b[1]) return 0; }
    i64 *ys = xmalloc(8 * n), *xs = xmalloc(8 * n); u64 ny = 0;
    for (u64 k = 0; k < n; k++) ys[k] = v[2 * k + 1];
    qsort(ys, n, 8, cmp_i64); for (u64 k = 0; k < n; k++) if (!ny || ys[ny - 1] != ys[k]) ys[ny++] = ys[k];
    for (u64 j = 0; j + 1 < ny; j++) {
        u64 nx = 0;
        for (u64 k = 0; k < n; k++) {
            const i64 *a = v + 2 * k, *b = v + 2 * ((k + 1) % n); if (a[0] != b[0]) continue;
            i64 lo = a[1] < b[1] ? a[1] : b[1], hi = a[1] < b[1] ? b[1] : a[1];
            if (lo <= ys[j] && hi >= ys[j + 1]) xs[nx++] = a[0];
        }
        qsort(xs, nx, 8, cmp_i64);
        for (u64 k = 0; k + 1 < nx; k += 2) {
            if (xs[k] == xs[k + 1]) continue;
            int merged = 0;     /* the same span right below: make that piece taller */
            for (u64 z = first; z < g_npiece; z++) { i64 *q = g_piece + 8 * z; if (q[0] == xs[k] && q[2] == xs[k + 1] && q[5] == ys[j]) { q[5] = ys[j + 1]; q[7] = ys[j + 1]; merged = 1; break; } }
            if (!merged) piece_push(xs[k], ys[j], xs[k + 1], ys[j + 1]);
        }
    }
    free(ys); free(xs); return 1;
}
static u64 *g_pend; static u64 g_npend, g_cpend;        /* number of pieces after each polygon of the row cut last */
static const Out *row_pieces(u64 row) {
    Out *o = &g_out[row]; if (o->state) return o;
    g_npend = 0;
    const OddRow *r = &g_orow[row]; o->state = 2; if (!r->slen) return o;
    const char *t = g_ostr + r->soff, *end = t + r->slen; u64 first = g_npiece; i64 *v = NULL; u64 nv = 0, cv = 0; int depth = 0, ok = 1;
    while (t < end && ok) {
        if (*t == '[') { depth++; t++; if (depth == 2) nv = 0; }
        else if (*t == ']') {
            if (depth == 2) {
                if (nv < 3 || (!poly_rects(v, nv, g_npiece) && !poly_tris(v, nv))) ok = 0;
                if (g_npend == g_cpend) { g_cpend = g_cpend ? g_cpend * 2 : 16; g_pend = xrealloc(g_pend, 8 * g_cpend); }
                g_pend[g_npend++] = g_npiece;
            }
            depth--; t++;
        }
        else if (*t == ',' || *t == ' ') t++;
        else if (depth == 3) {
            char *e; long long x = strtoll(t, &e, 10); if (e == t || *e != ',') { ok = 0; break; }
            long long y = strtoll(e + 1, &e, 10); t = e;
            if (x > COORD_MAX || x < -COORD_MAX || y > COORD_MAX || y < -COORD_MAX) die("an outline in cell %s has a corner outside the range of coordinates", g_db.str + g_db.cell[r->cell].name);
            if (nv == cv) { cv = cv ? cv * 2 : 64; v = xrealloc(v, 16 * cv); }
            v[2 * nv] = x; v[2 * nv + 1] = y; nv++;
        } else ok = 0;
    }
    free(v);
    if (!ok || g_npiece == first) { g_npiece = first; return o; }
    o->state = 1; o->p0 = first; o->np = (u32)(g_npiece - first); return o;
}
/* the outline of stored shape gi of cell ci (layer index lay): NULL when the shape is its box */
static inline const Out *shape_out(u32 ci, int lay, u64 gi, const i64 *bx) {
    if (!g_oddbit || !(g_oddbit[gi >> 3] & (1 << (gi & 7)))) return NULL;
    u64 row = row_of(ci, g_lay[lay].li, bx); if (row == NOKEY) return NULL;
    const Out *o = &g_out[row]; if (o->state != 3) return o;
    for (u64 h = (gi * 0x9e3779b97f4a7c15ull >> 20) & g_submask;; h = (h + 1) & g_submask) if (g_subtab[2 * h] == gi + 1) return &g_sub[g_subtab[2 * h + 1] - 1];
}

/* ---- contacts of two children at one relative position, kept for the next time the same pair comes up ---- */
typedef struct { u32 a, b; u8 oa, ob, used; i64 dx, dy; u64 off, n; } PKey;
typedef struct { PKey *pk; u64 cap, n; u64 *pv; u64 npv, cpv; } PKeep;    /* one per thread; pv: pairs of group numbers (child a, child b) */
#define PAIR_KEEP_MAX 16000000ull
static u64 g_keep_max = PAIR_KEEP_MAX;
static inline u64 pk_hash(const PKey *k) { u64 h = ((u64)k->a << 32 | k->b) * 0x9e3779b97f4a7c15ull; h = (h ^ (u64)k->dx) * 0xff51afd7ed558ccdull; h = (h ^ (u64)k->dy) * 0xc4ceb9fe1a85ec53ull; h ^= (u64)k->oa * 8 + k->ob; return h ^ (h >> 29); }
static inline int pk_same(const PKey *x, const PKey *y) { return x->a == y->a && x->b == y->b && x->oa == y->oa && x->ob == y->ob && x->dx == y->dx && x->dy == y->dy; }
static PKey *pk_find(const PKeep *c, const PKey *k) {
    if (!c->cap) return NULL;
    for (u64 h = pk_hash(k) & (c->cap - 1);; h = (h + 1) & (c->cap - 1)) { if (!c->pk[h].used) return NULL; if (pk_same(&c->pk[h], k)) return &c->pk[h]; }
}
static void pk_put(PKeep *c, const PKey *k) {
    if ((c->n + 1) * 2 > c->cap) {
        PKey *o = c->pk; u64 oc = c->cap; c->cap = oc ? oc * 2 : 1024; c->pk = xcalloc(c->cap, sizeof(PKey)); c->n = 0;
        for (u64 i = 0; i < oc; i++) if (o[i].used) pk_put(c, &o[i]);
        free(o);
    }
    for (u64 h = pk_hash(k) & (c->cap - 1);; h = (h + 1) & (c->cap - 1)) if (!c->pk[h].used) { c->pk[h] = *k; c->pk[h].used = 1; c->n++; return; }
}

static inline u64 mix64(u64 k) { k ^= k >> 33; k *= 0xff51afd7ed558ccdull; k ^= k >> 33; k *= 0xc4ceb9fe1a85ec53ull; k ^= k >> 33; return k; }
static u64 map_get(const Map *m, u64 k) {
    if (!m->cap) return NOKEY;
    for (u64 h = mix64(k) & (m->cap - 1);; h = (h + 1) & (m->cap - 1)) { if (m->key[h] == NOKEY) return NOKEY; if (m->key[h] == k) return m->val[h]; }
}
static void map_put(Map *m, u64 k, u64 v) {
    if (m->cap) for (u64 h = mix64(k) & (m->cap - 1);; h = (h + 1) & (m->cap - 1)) {
        if (m->key[h] == k) { m->val[h] = v; return; }
        if (m->key[h] == NOKEY) { if ((m->n + 1) * 10 > m->cap * 7) break; m->key[h] = k; m->val[h] = v; m->n++; return; }
    }
    Map o = *m; m->cap = o.cap ? o.cap * 2 : 16; m->n = 0; m->key = xmalloc(8 * m->cap); m->val = xmalloc(8 * m->cap);
    for (u64 i = 0; i < m->cap; i++) m->key[i] = NOKEY;
    for (u64 i = 0; i < o.cap; i++) if (o.key[i] != NOKEY) map_put(m, o.key[i], o.val[i]);
    free(o.key); free(o.val);
    map_put(m, k, v);
}

static int lay_find(const char *name, u64 n) { for (int k = 0; k < g_nlay; k++) if (strlen(g_lay[k].name) == n && !memcmp(g_lay[k].name, name, n)) return k; return -1; }
static u64 db_layer(const char *t, const char *what) {
    char *e; u64 l = strtoull(t, &e, 10), d = 0; if (*e == '/' || *e == '.') d = strtoull(e + 1, &e, 10);
    if (*e || t[0] < '0' || t[0] > '9') die("%s: layer must look like 68/20", what);
    for (u64 k = 0; k < g_db.sh->nlayer; k++) if (g_db.shlay[2 * k] == l && g_db.shlay[2 * k + 1] == d) return k;
    die("layer %llu/%llu is not stored in the index: build it with --shapes", (unsigned long long)l, (unsigned long long)d); return 0;
}
static inline const ShCell *shc(u32 ci, int lay) { return &g_db.shc[(u64)ci * g_db.sh->nlayer + g_lay[lay].li]; }

static u64 canon(u32 ci, u64 id);
/* a number inside cell ci -> the same shape seen through the group its child gave it (reads finished tables only) */
static inline u64 lift(u32 ci, u64 id) {
    const CellRec *c = &g_db.cell[ci]; if (id < g_own[(u64)ci * (g_nlay + 1) + g_nlay]) return id;
    u64 lo = 0, hi = c->np;
    while (hi - lo > 1) { u64 mid = (lo + hi) / 2; if (g_pbase[c->p0 + mid] <= id) lo = mid; else hi = mid; }
    const Place *p = &g_db.pl[c->p0 + lo]; u64 base = g_pbase[c->p0 + lo], sz = g_size[p->child], e = (id - base) / sz;
    return base + e * sz + canon(p->child, (id - base) % sz);
}
/* a lifted number -> the number that stands for its group in cell ci (every value in the table is itself lifted) */
static inline u64 find_own(u32 ci, u64 id) {
    Map *m = &g_map[ci]; u64 first = id, steps = 0, v;
    while ((v = map_get(m, id)) != NOKEY) { id = v; steps++; }
    if (steps > 1 && ci == t_active) map_put(m, first, id);       /* shorten the chain (only in the table being written) */
    return id;
}
/* the number of a shape instance inside cell ci -> the number that stands for its group there */
static u64 canon(u32 ci, u64 id) { return find_own(ci, lift(ci, id)); }
/* merge two lifted numbers */
static void unite(u32 ci, u64 a, u64 b) {
    u64 ra = find_own(ci, a), rb = find_own(ci, b); if (ra == rb) return;
    if (ra < rb) { u64 t = ra; ra = rb; rb = t; }
    map_put(&g_map[ci], ra, rb); g_nun[ci]++;
}

/* same layer: overlap or a piece of edge; via against metal: area */
/* the common part of two boxes is w wide and h high (negative: apart). Coordinates fit 62 bits (checked when the index is opened). */
static inline int rel_touch(const i64 *a, const i64 *b) {
    i64 w = (a[2] < b[2] ? a[2] : b[2]) - (a[0] > b[0] ? a[0] : b[0]), h = (a[3] < b[3] ? a[3] : b[3]) - (a[1] > b[1] ? a[1] : b[1]);
    return w >= 0 && h >= 0 && (w > 0 || h > 0);
}
static inline int rel_area(const i64 *a, const i64 *b) {
    i64 w = (a[2] < b[2] ? a[2] : b[2]) - (a[0] > b[0] ? a[0] : b[0]), h = (a[3] < b[3] ? a[3] : b[3]) - (a[1] > b[1] ? a[1] : b[1]);
    return w > 0 && h > 0;
}
static inline void box_quad(const i64 *b, i64 *q) { q[0] = b[0]; q[1] = b[1]; q[2] = b[2]; q[3] = b[1]; q[4] = b[2]; q[5] = b[3]; q[6] = b[0]; q[7] = b[3]; }
/* does one edge line of p keep q entirely on its other side (touching allowed)? then the two have no common area */
static int quad_split(const i64 *p, const i64 *q) {
    for (int k = 0; k < 4; k++) {
        const i64 *a = p + 2 * k, *b = p + 2 * ((k + 1) & 3); if (a[0] == b[0] && a[1] == b[1]) continue;
        int sp = 0; for (int j = 0; j < 4 && !sp; j++) { i128 c = cross3(a, b, p + 2 * j); if (c) sp = c > 0 ? 1 : -1; }
        if (!sp) continue;
        int out = 1; for (int j = 0; j < 4 && out; j++) { i128 c = cross3(a, b, q + 2 * j); if (c && (c > 0 ? 1 : -1) == sp) out = 0; }
        if (out) return 1;
    }
    return 0;
}
static inline int quad_area(const i64 *p, const i64 *q) { return !quad_split(p, q) && !quad_split(q, p); }
/* two edges on one line that share more than a point */
static int quad_edge(const i64 *p, const i64 *q) {
    for (int k = 0; k < 4; k++) {
        const i64 *a = p + 2 * k, *b = p + 2 * ((k + 1) & 3); if (a[0] == b[0] && a[1] == b[1]) continue;
        int ax = (b[0] > a[0] ? b[0] - a[0] : a[0] - b[0]) >= (b[1] > a[1] ? b[1] - a[1] : a[1] - b[1]) ? 0 : 1;
        for (int j = 0; j < 4; j++) {
            const i64 *c = q + 2 * j, *d = q + 2 * ((j + 1) & 3); if (c[0] == d[0] && c[1] == d[1]) continue;
            if (cross3(a, b, c) != 0 || cross3(a, b, d) != 0) continue;
            i64 lo1 = a[ax] < b[ax] ? a[ax] : b[ax], hi1 = a[ax] < b[ax] ? b[ax] : a[ax], lo2 = c[ax] < d[ax] ? c[ax] : d[ax], hi2 = c[ax] < d[ax] ? d[ax] : c[ax];
            if ((lo1 > lo2 ? lo1 : lo2) < (hi1 < hi2 ? hi1 : hi2)) return 1;
        }
    }
    return 0;
}
/* shapes given as lists of pieces: related when two pieces are */
static inline int rel_pieces(const i64 *a, u64 na, const i64 *b, u64 nb, int area) {
    for (u64 i = 0; i < na; i++) for (u64 j = 0; j < nb; j++) { const i64 *p = a + 8 * i, *q = b + 8 * j; if (quad_area(p, q) || (!area && quad_edge(p, q))) return 1; }
    return 0;
}
static int quad_has_point(const i64 *p, i64 x, i64 y) {
    i64 pt[2] = {x, y}; int pos = 0, neg = 0;
    for (int k = 0; k < 4; k++) { const i64 *a = p + 2 * k, *b = p + 2 * ((k + 1) & 3); if (a[0] == b[0] && a[1] == b[1]) continue; i128 c = cross3(a, b, pt); if (c > 0) pos = 1; else if (c < 0) neg = 1; }
    return !(pos && neg);
}
/* which layers can connect to layer a, and how: fills other[] and area[] */
static int partners(int a, int *other, int *area) {
    int n = 0;
    if (!g_lay[a].isvia) { other[n] = a; area[n++] = 0; for (int v = 0; v < g_nlay; v++) if (g_lay[v].isvia && (g_lay[v].lo == a || g_lay[v].hi == a)) { other[n] = v; area[n++] = 1; } }
    else { other[n] = g_lay[a].lo; area[n++] = 1; if (g_lay[a].hi != g_lay[a].lo) { other[n] = g_lay[a].hi; area[n++] = 1; } }
    return n;
}

/* ---- walking: every shape of one layer below a cell that meets a rectangle, with its number in the starting cell ---- */
typedef struct { u64 id; i64 b[4]; u64 p0; u32 np; } Leaf;                /* np pieces at p0 of the list's own buffer; 0 = the box is the shape */
typedef struct { Leaf *v; u64 n, cap; i64 *pc; u64 npc, cpc; } Leaves;
/* what one thread owns: its place in the hierarchy while it searches, buffers, the contacts it found, counters */
typedef struct Th {
    Q q, q2; i64 *tp, *tp2; u64 ctp, ctp2;      /* q2, tp2: for a search started from inside another search */
    u64 *con; u64 ncon, ccon;                   /* pairs of numbers of the cell being handled that must be merged */
    Leaves la, lb; u64 *found; u64 nfound, cfound; PKeep keep;
    u64 walks, pairs, pair_hit, tests, boxonly, solo_con;
    u32 solo;                                   /* the cell this thread handles alone, or NOCELL */
    u64 *lk, *lv; u64 ln; u32 lcell;            /* the thread's own small record of what it has already handed over as joined (see con_known) */
} Th;
static Th *g_th;
static u64 *g_flat;      /* per cell and layer: shapes in and below it after flattening */
static pthread_mutex_t g_merge_mu = PTHREAD_MUTEX_INITIALIZER; static u64 g_ncon;
#ifndef CON_FLUSH
#define CON_FLUSH 65536     /* contacts a thread collects before it hands them over (at least 1) */
#endif
/* write the contacts a thread has collected into the table of the cell being handled. The searching threads never read
   that table (only the finished ones of the children), so this can go on while they search; one writer at a time. */
static void con_merge(const u64 *con, u64 n) {
    pthread_mutex_lock(&g_merge_mu);
    u32 keep = t_active; t_active = g_active;
    for (u64 z = 0; z < n; z++) unite(g_active, con[2 * z], con[2 * z + 1]);
    g_ncon += n; t_active = keep;
    pthread_mutex_unlock(&g_merge_mu);
}
/* a thread that handles a small cell alone writes that cell's table itself: nobody else touches it */
static void con_flush(Th *th) {
    if (th->solo == NOCELL) con_merge(th->con, th->ncon);
    else { for (u64 z = 0; z < th->ncon; z++) unite(th->solo, th->con[2 * z], th->con[2 * z + 1]); th->solo_con += th->ncon; }
    th->ncon = 0;
}
/* full batches wait here for the merging thread; emptied buffers come back through the same place */
typedef struct { u64 *con; u64 n; } Batch;
static struct { pthread_mutex_t mu; pthread_cond_t cv; Batch *q; u64 n, cap; u64 **spare; u64 nspare, cspare; int on, left; } g_bq = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, NULL, 0, 0, NULL, 0, 0, 0, 0};
#ifndef BQ_MAX
#define BQ_MAX 256          /* batches that may wait; beyond that a searching thread merges its own (the merging thread is behind) */
#endif
/* Most contacts join two shapes that earlier contacts have joined already (a wire and a strap joined by a second via, ...), and
   merging is done by one thread. So every searching thread keeps a small table of its own: which of the numbers it handed over are
   joined to which. A contact between two numbers that are joined there is dropped: the contacts that joined them were handed over,
   so the table of the cell joins them too [unionAll_spec]. The table is emptied when it is full or another cell starts; that only
   lets more contacts through. */
#ifndef LUF_BITS
#define LUF_BITS 18         /* 2^LUF_BITS slots per thread (16 bytes each) */
#endif
static inline u64 luf_find(Th *th, u64 id) {
    u64 mask = ((u64)1 << LUF_BITS) - 1;
    for (;;) { u64 h = mix64(id) & mask; while (th->lk[h] != NOKEY && th->lk[h] != id) h = (h + 1) & mask; if (th->lk[h] == NOKEY) return id; id = th->lv[h]; }
}
static inline int con_known(Th *th, u64 a, u64 b) {
    u64 slots = (u64)1 << LUF_BITS, mask = slots - 1;
    if (!th->lk) { th->lk = xmalloc(8 * slots); th->lv = xmalloc(8 * slots); th->lcell = NOCELL; }
    if (th->lcell != g_active || (th->ln + 1) * 10 > slots * 7) { memset(th->lk, 0xff, 8 * slots); th->ln = 0; th->lcell = g_active; }
    u64 ra = luf_find(th, a), rb = luf_find(th, b); if (ra == rb) return 1;
    if (ra < rb) { u64 t = ra; ra = rb; rb = t; }
    u64 h = mix64(ra) & mask; while (th->lk[h] != NOKEY) h = (h + 1) & mask;
    th->lk[h] = ra; th->lv[h] = rb; th->ln++; return 0;
}
static inline void con_push(Th *th, u64 a, u64 b) {
    if (th->solo == NOCELL && g_bq.on && con_known(th, a, b)) return;
    if (!th->con) th->con = xmalloc(16 * CON_FLUSH);
    th->con[2 * th->ncon] = a; th->con[2 * th->ncon + 1] = b; if (++th->ncon < CON_FLUSH) return;
    if (!g_bq.on || th->solo != NOCELL) { con_flush(th); return; }
    pthread_mutex_lock(&g_bq.mu);
    if (g_bq.n >= BQ_MAX) { pthread_mutex_unlock(&g_bq.mu); con_flush(th); return; }
    if (g_bq.n == g_bq.cap) { g_bq.cap = g_bq.cap ? g_bq.cap * 2 : 64; g_bq.q = xrealloc(g_bq.q, sizeof(Batch) * g_bq.cap); }
    g_bq.q[g_bq.n].con = th->con; g_bq.q[g_bq.n].n = th->ncon; g_bq.n++;
    th->con = g_bq.nspare ? g_bq.spare[--g_bq.nspare] : NULL; th->ncon = 0;
    pthread_cond_signal(&g_bq.cv); pthread_mutex_unlock(&g_bq.mu);
}
typedef struct {
    Th *th; int nest;           /* nest: this search runs inside another one and uses the thread's second set of buffers */
    int lay; u32 root;          /* layer (index into g_lay), cell the numbers are counted in */
    int mode;                   /* 0 collect into out, 1 merge with one shape, 2 label lookup, 3 search the other placement with every shape found */
    int sink, swap; u64 fa, basef; u32 cf;      /* mode 1, sink 1: a contact goes to the thread's found list as (group in one child, group in the other) */
    struct PairS *ps;                           /* mode 3 */
    Leaves *out;
    u64 self; const i64 *sbox; int area; const i64 *sp; u64 snp;       /* mode 1: the shape's own pieces */
    i64 px, py; u64 best;                       /* mode 2 */
} Walk;
typedef struct PairS { int blay, area, swap; u64 basea, basef, fpi, fei; i64 fex, fey; u32 ca, cf; int direct, axis; i64 w0, s0, s1; } PairS;
static void walk_elem(Walk *w, u32 ci, u64 pi, u64 ei, i64 ex, i64 ey, const i64 *r);
#ifndef HEAVY_MIN
#define HEAVY_MIN 65536      /* shapes below a placed cell from which each of its elements is searched as a task of its own */
#endif
#ifndef FOUND_TIDY
#define FOUND_TIDY 1048576  /* entries of the found list from which repeats are removed before it is enlarged */
#endif
static int cmp_u64pair(const void *a, const void *b) { const u64 *x = a, *y = b; if (x[0] != y[0]) return x[0] < y[0] ? -1 : 1; return x[1] < y[1] ? -1 : x[1] > y[1]; }
static inline void found_push(Th *th, u64 a, u64 b) {
    if (th->nfound == th->cfound && th->cfound >= FOUND_TIDY) {     /* many shape pairs, usually few pairs of groups: drop the repeats first */
        u64 *fd = th->found, m = 0; qsort(fd, th->nfound, 16, cmp_u64pair);
        for (u64 z = 0; z < th->nfound; z++) if (!m || fd[2 * z] != fd[2 * m - 2] || fd[2 * z + 1] != fd[2 * m - 1]) { fd[2 * m] = fd[2 * z]; fd[2 * m + 1] = fd[2 * z + 1]; m++; }
        th->nfound = m;
    }
    if (th->nfound * 2 > th->cfound || !th->cfound) { th->cfound = th->cfound ? th->cfound * 2 : 64; th->found = xrealloc(th->found, 16 * th->cfound); }
    th->found[2 * th->nfound] = a; th->found[2 * th->nfound + 1] = b; th->nfound++;
}
static void leaf_cb(Walk *w, u32 ci, const i64 *bx) {
    Th *th = w->th; Q *q = w->nest ? &th->q2 : &th->q; const ShCell *s = shc(ci, w->lay);
    u64 id = g_own[(u64)ci * (g_nlay + 1) + w->lay] + (u64)(bx - (g_db.shbox + 4 * s->s0)) / 4;
    for (int k = q->depth - 1; k >= 0; k--) id = g_pbase[q->chain[k].pi] + q->chain[k].ei * g_size[q->chain[k].child] + id;
    i64 b[4], t[4]; memcpy(b, bx, sizeof b);
    for (int k = q->depth - 1; k >= 0; k--) { box_fwd(b, q->chain[k].x, q->chain[k].y, q->chain[k].ori, t); memcpy(b, t, sizeof b); }
    if (w->mode == 1) {     /* most candidates end here, before any outline is looked at */
        if (id == w->self || (q->depth == 0 && id < w->self)) return;       /* two shapes of the cell itself find each other from both sides: keep one */
        if (!(w->area ? rel_area(w->sbox, b) : rel_touch(w->sbox, b))) return;
    } else if (w->mode == 2) { if (!(b[0] <= w->px && w->px <= b[2] && b[1] <= w->py && w->py <= b[3]) || id >= w->best) return; }
    const Out *out = g_box_mode ? NULL : shape_out(ci, w->lay, (u64)(bx - g_db.shbox) / 4, bx);
    if (out && out->state == 2) { th->boxonly++; out = NULL; }
    i64 **tpp = w->nest ? &th->tp2 : &th->tp, *tp = *tpp; u64 *ctp = w->nest ? &th->ctp2 : &th->ctp;      /* the pieces of this shape in the coordinates of the starting cell */
    u64 np = 0;
    if (out) {
        np = out->np; if (np > *ctp) { *ctp = np * 2; *tpp = xrealloc(*tpp, 64 * *ctp); } tp = *tpp;
        for (u64 z = 0; z < np; z++) for (int v = 0; v < 4; v++) {
            const i64 *src = g_piece + 8 * (out->p0 + z) + 2 * v; i64 c[4] = {src[0], src[1], src[0], src[1]};
            for (int k = q->depth - 1; k >= 0; k--) { box_fwd(c, q->chain[k].x, q->chain[k].y, q->chain[k].ori, t); memcpy(c, t, sizeof c); }
            tp[8 * z + 2 * v] = c[0]; tp[8 * z + 2 * v + 1] = c[1];
        }
    }
    if (w->mode == 1) {
        if (np || w->snp) { i64 qs[8], qb[8]; th->tests++; if (!w->snp) box_quad(w->sbox, qs); if (!np) box_quad(b, qb); if (!rel_pieces(w->snp ? w->sp : qs, w->snp ? w->snp : 1, np ? tp : qb, np ? np : 1, w->area)) return; }
        if (w->sink == 2) con_push(th, w->fa, w->basef + canon(w->cf, id - w->basef));
        else if (!w->sink) con_push(th, w->self, lift(w->root, id));
        else { u64 fb = canon(w->cf, id - w->basef); if (w->swap) found_push(th, fb, w->fa); else found_push(th, w->fa, fb); }
        return;
    }
    if (w->mode == 3) {     /* a shape of one placement: look in the other placement for what it touches */
        const PairS *ps = w->ps;
        if (ps->direct) { i64 v = b[ps->axis]; if (v < ps->w0) v = ps->w0; if (v < ps->s0 || v > ps->s1) return; }      /* a shape belongs to the strip its lower corner is in */
        Walk wb; memset(&wb, 0, sizeof wb); wb.th = th; wb.nest = 1; wb.lay = ps->blay; wb.mode = 1; wb.sink = ps->direct ? 2 : 1; wb.swap = ps->swap;
        wb.self = NOKEY; wb.sbox = b; wb.area = ps->area; if (np) { wb.sp = tp; wb.snp = np; }
        wb.fa = canon(ps->ca, id - ps->basea); if (ps->direct) wb.fa += ps->basea; wb.cf = ps->cf; wb.basef = ps->basef;
        walk_elem(&wb, w->root, ps->fpi, ps->fei, ps->fex, ps->fey, b); return;
    }
    if (w->mode == 2) {
        if (np) { int in = 0; for (u64 z = 0; z < np && !in; z++) in = quad_has_point(tp + 8 * z, w->px, w->py); if (!in) return; }
        w->best = id; return;
    }
    Leaves *o = w->out; if (o->n == o->cap) { o->cap = o->cap ? o->cap * 2 : 64; o->v = xrealloc(o->v, sizeof(Leaf) * o->cap); }
    Leaf *lf = &o->v[o->n++]; lf->id = id; memcpy(lf->b, b, sizeof b); lf->p0 = o->npc; lf->np = (u32)np;
    if (np) {
        if (o->npc + np > o->cpc) { o->cpc = (o->npc + np) * 2; o->pc = xrealloc(o->pc, 64 * o->cpc); }
        memcpy(o->pc + 8 * o->npc, tp, 64 * np); o->npc += np;
    }
}

/* ---- per cell and layer: a grid over the placement records that have shapes of that layer below them, filed by the box
        of those shapes (not by the cell box). A search on one layer then never looks at placements without that layer. ---- */
typedef struct { u8 built; u32 gnx, gny; i64 x0, y0, tile; u64 *off; u32 *ent, *big; u64 nbig; } LIdx;
static LIdx *g_lidx;
static i64 *g_any; static u8 *g_anyhas;     /* per cell: box of the shapes of all the layers in use, in and below it */
/* box of the shapes of layer lay in and below a cell; lay = g_nlay means all the layers in use */
static inline const i64 *sub_box(u32 ci, int lay) { return lay < g_nlay ? shc(ci, lay)->sub : g_any + 4 * (u64)ci; }
static inline int sub_has(u32 ci, int lay) { return lay < g_nlay ? shc(ci, lay)->has_sub != 0 : g_anyhas[ci]; }
/* box of the shapes of layer lay below placement record p (its whole array), in the parent's coordinates */
static void rec_box(const Place *p, int lay, i64 *o) {
    box_fwd(sub_box(p->child, lay), p->x, p->y, p->ori, o);
    if (p->rep) {
        const RepRec *r = &g_db.rep[p->rep - 1];
        i64 x1 = (i64)(r->nx - 1) * r->ax, y1 = (i64)(r->nx - 1) * r->ay, x2 = (i64)(r->ny - 1) * r->bx, y2 = (i64)(r->ny - 1) * r->by;
        i64 lx0 = 0, lx1 = 0, ly0 = 0, ly1 = 0, xs[3] = {x1, x2, x1 + x2}, ys[3] = {y1, y2, y1 + y2};
        for (int k = 0; k < 3; k++) { if (xs[k] < lx0) lx0 = xs[k]; if (xs[k] > lx1) lx1 = xs[k]; if (ys[k] < ly0) ly0 = ys[k]; if (ys[k] > ly1) ly1 = ys[k]; }
        o[0] += lx0; o[1] += ly0; o[2] += lx1; o[3] += ly1;
    }
}
static inline int rec_has(const Place *p, int lay) { return p->child != NOCELL && g_size[p->child] && sub_has(p->child, lay); }
static void lidx_build(u32 ci, int lay, LIdx *x);
static LIdx *lidx_get(u32 ci, int lay) {
    LIdx *pub = &g_lidx[(u64)ci * (g_nlay + 1) + lay]; if (__atomic_load_n(&pub->built, __ATOMIC_ACQUIRE)) return pub;
    pthread_mutex_t *mu = &g_build_mu[((u64)ci * 31 + (u64)lay) % NBUILD]; pthread_mutex_lock(mu);
    if (pub->built) { pthread_mutex_unlock(mu); return pub; }
    lidx_build(ci, lay, pub); __atomic_store_n(&pub->built, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(mu); return pub;
}
static void lidx_build(u32 ci, int lay, LIdx *x) {
    const CellRec *c = &g_db.cell[ci]; const Place *base = g_db.pl + c->p0; u64 n = 0; i64 all[4] = {0, 0, 0, 0}, b[4];
    if (c->np > 0xFFFFFFF0ull) die("a cell has too many placement records");
    for (u64 k = 0; k < c->np; k++) if (rec_has(base + k, lay)) {
        rec_box(base + k, lay, b);
        if (!n++) memcpy(all, b, sizeof all); else { if (b[0] < all[0]) all[0] = b[0]; if (b[1] < all[1]) all[1] = b[1]; if (b[2] > all[2]) all[2] = b[2]; if (b[3] > all[3]) all[3] = b[3]; }
    }
    if (!n) return;
    i64 w = all[2] - all[0] + 1, h = all[3] - all[1] + 1, side = w > h ? w : h; u64 g = 1; while (g * g < n) g++;
    x->x0 = all[0]; x->y0 = all[1]; x->tile = side / (i64)g + 1; x->gnx = (u32)(w / x->tile + 1); x->gny = (u32)(h / x->tile + 1);
    u64 nb = (u64)x->gnx * x->gny; x->off = xcalloc(nb + 1, 8);
    u64 *fill = NULL;
    for (int pass = 0; pass < 2; pass++) {
        u64 bi = 0;
        for (u64 k = 0; k < c->np; k++) if (rec_has(base + k, lay)) {
            rec_box(base + k, lay, b);
            i64 cx0 = (b[0] - x->x0) / x->tile, cy0 = (b[1] - x->y0) / x->tile, cx1 = (b[2] - x->x0) / x->tile, cy1 = (b[3] - x->y0) / x->tile;
            if ((cx1 - cx0 + 1) * (cy1 - cy0 + 1) > LSPAN_MAX) { if (pass) x->big[bi] = (u32)k; bi++; continue; }
            for (i64 yy = cy0; yy <= cy1; yy++) for (i64 xx = cx0; xx <= cx1; xx++) { u64 cell = (u64)yy * x->gnx + (u64)xx; if (pass) x->ent[fill[cell]++] = (u32)k; else x->off[cell + 1]++; }
        }
        if (!pass) {        /* counts -> first entry of every bucket */
            for (u64 k = 0; k < nb; k++) x->off[k + 1] += x->off[k];
            x->ent = xmalloc(4 * (x->off[nb] ? x->off[nb] : 1)); x->nbig = bi; x->big = xmalloc(4 * (bi ? bi : 1));
            fill = xmalloc(8 * nb); memcpy(fill, x->off, 8 * nb);
        }
    }
    free(fill);
}
/* ---- per cell and layer: a coarser grid over the large shapes (the index keeps them as one plain list; long wires make
        that list long, and every search would read all of it). A large shape is filed in every bucket it covers. ---- */
typedef struct { u8 built; u32 gnx, gny; i64 x0, y0, tile; u64 *off; u32 *ent, *huge; u64 nhuge; } BIdx;
static BIdx *g_bidx;
static void bidx_build(u32 ci, int lay, BIdx *x);
static BIdx *bidx_get(u32 ci, int lay) {
    BIdx *pub = &g_bidx[(u64)ci * g_nlay + lay]; if (__atomic_load_n(&pub->built, __ATOMIC_ACQUIRE)) return pub;
    pthread_mutex_t *mu = &g_build_mu[((u64)ci * 31 + (u64)lay) % NBUILD]; pthread_mutex_lock(mu);
    if (pub->built) { pthread_mutex_unlock(mu); return pub; }
    bidx_build(ci, lay, pub); __atomic_store_n(&pub->built, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(mu); return pub;
}
static void bidx_build(u32 ci, int lay, BIdx *x) {
    const ShCell *s = shc(ci, lay); const i64 *bx = g_db.shbox + 4 * s->s0;
    if (s->nbig < BIG_MIN) return;          /* a short list is read as it is */
    if (s->nbig > 0xFFFFFFF0ull) die("a cell has too many large shapes");
    i64 all[4]; memcpy(all, bx, sizeof all);
    for (u64 k = 1; k < s->nbig; k++) { const i64 *b = bx + 4 * k; if (b[0] < all[0]) all[0] = b[0]; if (b[1] < all[1]) all[1] = b[1]; if (b[2] > all[2]) all[2] = b[2]; if (b[3] > all[3]) all[3] = b[3]; }
    i64 w = all[2] - all[0] + 1, h = all[3] - all[1] + 1; x->x0 = all[0]; x->y0 = all[1]; x->tile = (s->tile > 0 ? s->tile : 1) * 8;
    while ((w / x->tile + 1) * (h / x->tile + 1) > (i64)(4 * s->nbig + 1024)) x->tile *= 2;
    x->gnx = (u32)(w / x->tile + 1); x->gny = (u32)(h / x->tile + 1);
    u64 nb = (u64)x->gnx * x->gny, *fill = NULL; x->off = xcalloc(nb + 1, 8);
    for (int pass = 0; pass < 2; pass++) {
        u64 hi = 0;
        for (u64 k = 0; k < s->nbig; k++) {
            const i64 *b = bx + 4 * k; i64 cx0 = (b[0] - x->x0) / x->tile, cy0 = (b[1] - x->y0) / x->tile, cx1 = (b[2] - x->x0) / x->tile, cy1 = (b[3] - x->y0) / x->tile;
            if ((cx1 - cx0 + 1) * (cy1 - cy0 + 1) > BSPAN_MAX) { if (pass) x->huge[hi] = (u32)k; hi++; continue; }
            for (i64 yy = cy0; yy <= cy1; yy++) for (i64 xx = cx0; xx <= cx1; xx++) { u64 cell = (u64)yy * x->gnx + (u64)xx; if (pass) x->ent[fill[cell]++] = (u32)k; else x->off[cell + 1]++; }
        }
        if (!pass) {
            for (u64 k = 0; k < nb; k++) x->off[k + 1] += x->off[k];
            x->ent = xmalloc(4 * (x->off[nb] ? x->off[nb] : 1)); x->nhuge = hi; x->huge = xmalloc(4 * (hi ? hi : 1));
            fill = xmalloc(8 * nb); memcpy(fill, x->off, 8 * nb);
        }
    }
    free(fill);
}
static void walk_rec(Walk *w, u32 ci, const i64 *r);
/* one placement element: go down when the shapes of the layer below it can meet r */
static void walk_down(void *vw, const Place *p, u64 ei, i64 ex, i64 ey, const i64 *r) {
    Walk *w = vw; Q *q = w->nest ? &w->th->q2 : &w->th->q; const ShCell *cs = shc(p->child, w->lay); if (q->depth >= 79) die("the hierarchy is deeper than 79 levels");
    i64 ax, ay, bx, by, cr[4];
    pt_inv(r[0], r[1], ex, ey, p->ori, &ax, &ay); pt_inv(r[2], r[3], ex, ey, p->ori, &bx, &by);
    cr[0] = ax < bx ? ax : bx; cr[1] = ay < by ? ay : by; cr[2] = ax > bx ? ax : bx; cr[3] = ay > by ? ay : by;
    if (cr[0] > cs->sub[2] || cr[2] < cs->sub[0] || cr[1] > cs->sub[3] || cr[3] < cs->sub[1]) return;
    Link *l = &q->chain[q->depth++]; l->child = p->child; l->ori = p->ori; l->x = ex; l->y = ey; l->name = 0; l->pi = (u64)(p - g_db.pl); l->ei = ei;
    walk_rec(w, p->child, cr);
    q->depth--;
}
typedef void (*ElemFn)(void *ctx, const Place *p, u64 ei, i64 ex, i64 ey, const i64 *r);
/* the elements of one placement record whose shapes of layer lay can meet r */
static void place_elems(const Place *p, int lay, const i64 *r, ElemFn fn, void *ctx) {
    if (!p->rep) { fn(ctx, p, 0, p->x, p->y, r); return; }
    const RepRec *rp = &g_db.rep[p->rep - 1]; i64 ob[4]; box_fwd(sub_box(p->child, lay), 0, 0, p->ori, ob);
    if (rp->ay == 0 && rp->bx == 0) {       /* the two directions are independent: which elements can meet r follows directly */
        i64 i0 = 0, i1 = (i64)rp->nx - 1, j0 = 0, j1 = (i64)rp->ny - 1;
        i64 lo = r[0] - p->x - ob[2], hi = r[2] - p->x - ob[0];
        if (rp->ax > 0) { i64 a = -fdiv(-lo, rp->ax), b = fdiv(hi, rp->ax); if (a > i0) i0 = a; if (b < i1) i1 = b; }
        else if (rp->ax < 0) { i64 a = -fdiv(-hi, rp->ax), b = fdiv(lo, rp->ax); if (a > i0) i0 = a; if (b < i1) i1 = b; }
        else if (lo > 0 || hi < 0) return;
        lo = r[1] - p->y - ob[3]; hi = r[3] - p->y - ob[1];
        if (rp->by > 0) { i64 a = -fdiv(-lo, rp->by), b = fdiv(hi, rp->by); if (a > j0) j0 = a; if (b < j1) j1 = b; }
        else if (rp->by < 0) { i64 a = -fdiv(-hi, rp->by), b = fdiv(lo, rp->by); if (a > j0) j0 = a; if (b < j1) j1 = b; }
        else if (lo > 0 || hi < 0) return;
        for (i64 j = j0; j <= j1; j++) for (i64 i = i0; i <= i1; i++) fn(ctx, p, (u64)j * rp->nx + (u64)i, p->x + i * rp->ax, p->y + j * rp->by, r);
    } else
        for (u64 j = 0; j < rp->ny; j++) for (u64 i = 0; i < rp->nx; i++) fn(ctx, p, j * rp->nx + i, p->x + (i64)i * rp->ax + (i64)j * rp->bx, p->y + (i64)i * rp->ay + (i64)j * rp->by, r);
}
/* the placement elements of ci whose shapes of layer lay can meet r */
static void idx_query(u32 ci, int lay, const i64 *r, ElemFn fn, void *ctx) {
    if (!g_db.cell[ci].np) return;
    LIdx *x = lidx_get(ci, lay); if (!x->off) return;
    const Place *base = g_db.pl + g_db.cell[ci].p0;
    for (u64 k = 0; k < x->nbig; k++) place_elems(base + x->big[k], lay, r, fn, ctx);
    i64 a0 = r[0] - x->x0, b0 = r[1] - x->y0, a1 = r[2] - x->x0, b1 = r[3] - x->y0;
    i64 gx0 = a0 < 0 ? 0 : a0 / x->tile, gy0 = b0 < 0 ? 0 : b0 / x->tile, gx1 = a1 < 0 ? -1 : a1 / x->tile, gy1 = b1 < 0 ? -1 : b1 / x->tile;
    if (gx1 >= (i64)x->gnx) gx1 = (i64)x->gnx - 1; if (gy1 >= (i64)x->gny) gy1 = (i64)x->gny - 1;
    int many = gx1 > gx0 || gy1 > gy0;
    for (i64 gy = gy0; gy <= gy1; gy++) for (i64 gx = gx0; gx <= gx1; gx++) {
        const u64 *go = x->off + (u64)gy * x->gnx + (u64)gx;
        for (u64 k = go[0]; k < go[1]; k++) {
            const Place *p = base + x->ent[k];
            if (many) {     /* a record filed in several buckets is taken only in the first bucket of its overlap with the search */
                i64 b[4]; rec_box(p, lay, b); i64 px0 = (b[0] - x->x0) / x->tile, py0 = (b[1] - x->y0) / x->tile;
                if (gx != (px0 > gx0 ? px0 : gx0) || gy != (py0 > gy0 ? py0 : gy0)) continue;
            }
            place_elems(p, lay, r, fn, ctx);
        }
    }
}
/* every shape of layer w->lay in and below ci that meets r (r in the coordinates of ci) */
static void walk_rec(Walk *w, u32 ci, const i64 *r) {
    const ShCell *s = shc(ci, w->lay);
    if (s->n && !(r[0] > s->own[2] || r[2] < s->own[0] || r[1] > s->own[3] || r[3] < s->own[1])) {
        const i64 *bx = g_db.shbox + 4 * s->s0;
        BIdx *bi = s->nbig ? bidx_get(ci, w->lay) : NULL;
        if (!bi || !bi->off) { for (u64 k = 0; k < s->nbig; k++) { const i64 *b = bx + 4 * k; if (b[0] <= r[2] && b[2] >= r[0] && b[1] <= r[3] && b[3] >= r[1]) leaf_cb(w, ci, b); } }
        else {
            for (u64 k = 0; k < bi->nhuge; k++) { const i64 *b = bx + 4 * (u64)bi->huge[k]; if (b[0] <= r[2] && b[2] >= r[0] && b[1] <= r[3] && b[3] >= r[1]) leaf_cb(w, ci, b); }
            i64 a0 = r[0] - bi->x0, b0 = r[1] - bi->y0, a1 = r[2] - bi->x0, b1 = r[3] - bi->y0;
            i64 hx0 = a0 < 0 ? 0 : a0 / bi->tile, hy0 = b0 < 0 ? 0 : b0 / bi->tile, hx1 = a1 < 0 ? -1 : a1 / bi->tile, hy1 = b1 < 0 ? -1 : b1 / bi->tile;
            if (hx1 >= (i64)bi->gnx) hx1 = (i64)bi->gnx - 1; if (hy1 >= (i64)bi->gny) hy1 = (i64)bi->gny - 1;
            for (i64 gy = hy0; gy <= hy1; gy++) for (i64 gx = hx0; gx <= hx1; gx++) {
                const u64 *go = bi->off + (u64)gy * bi->gnx + (u64)gx;
                for (u64 k = go[0]; k < go[1]; k++) {
                    const i64 *b = bx + 4 * (u64)bi->ent[k]; if (!(b[0] <= r[2] && b[2] >= r[0] && b[1] <= r[3] && b[3] >= r[1])) continue;
                    /* filed in several buckets: taken only in the first bucket of its overlap with the search */
                    i64 px0 = (b[0] - bi->x0) / bi->tile, py0 = (b[1] - bi->y0) / bi->tile;
                    if (gx != (px0 > hx0 ? px0 : hx0) || gy != (py0 > hy0 ? py0 : hy0)) continue;
                    leaf_cb(w, ci, b);
                }
            }
        }
        const i64 *sb = bx + 4 * s->nbig; const u64 *go = g_db.shgoff + s->goff;
        /* a bucketed box is at most 4 tiles wide and is filed under its lower-left corner: look 4 buckets further left and down */
        i64 gx0 = fdiv(r[0] - s->ox, s->tile) - 4, gy0 = fdiv(r[1] - s->oy, s->tile) - 4, gx1 = fdiv(r[2] - s->ox, s->tile), gy1 = fdiv(r[3] - s->oy, s->tile);
        if (gx0 < 0) gx0 = 0; if (gy0 < 0) gy0 = 0; if (gx1 >= (i64)s->gnx) gx1 = (i64)s->gnx - 1; if (gy1 >= (i64)s->gny) gy1 = (i64)s->gny - 1;
        for (i64 gy = gy0; gy <= gy1; gy++) {
            const u64 *row = go + (u64)gy * s->gnx;
            for (u64 k = row[gx0]; k < row[gx1 + 1]; k++) { const i64 *b = sb + 4 * k; if (b[0] <= r[2] && b[2] >= r[0] && b[1] <= r[3] && b[3] >= r[1]) leaf_cb(w, ci, b); }
        }
    }
    if (s->has_sub) idx_query(ci, w->lay, r, walk_down, w);
}
static void walk_cell(Walk *w, u32 ci, const i64 *r) { (w->nest ? &w->th->q2 : &w->th->q)->depth = 0; w->root = ci; w->th->walks++; walk_rec(w, ci, r); }
/* the same below one placement element of ci (element ei of placement record pi, placed at ex, ey) */
static void walk_elem(Walk *w, u32 ci, u64 pi, u64 ei, i64 ex, i64 ey, const i64 *r) {
    const Place *p = &g_db.pl[pi]; if (!shc(p->child, w->lay)->has_sub) return;
    (w->nest ? &w->th->q2 : &w->th->q)->depth = 0; w->root = ci; w->th->walks++; walk_down(w, p, ei, ex, ey, r);
}

/* ---- step b: pairs of placement elements ---- */
typedef struct { Th *th; u32 ci; u64 pi, ei; i64 ex, ey; i64 box[MAXSHL][4]; u8 has[MAXSHL]; i64 all[4]; } Pair;
/* one strip of the common part of two placements that both hold very many shapes (layers a and b) */
typedef struct { u32 ci; u64 pi, ei, fpi, fei; i64 ex, ey, fex, fey; int a, b, area, axis; i64 w[4], s0, s1; } Strip;
static void strip_run(Th *th, const Strip *st) {
    const Place *pe = &g_db.pl[st->pi], *pf = &g_db.pl[st->fpi];
    u64 base_e = g_pbase[st->pi] + st->ei * g_size[pe->child], base_f = g_pbase[st->fpi] + st->fei * g_size[pf->child];
    u64 ne = g_flat[(u64)pe->child * g_nlay + st->a], nf = g_flat[(u64)pf->child * g_nlay + st->b];
    PairS ps; memset(&ps, 0, sizeof ps); ps.area = st->area; ps.direct = 1; ps.axis = st->axis; ps.w0 = st->w[st->axis]; ps.s0 = st->s0; ps.s1 = st->s1;
    i64 r[4]; memcpy(r, st->w, sizeof r); r[st->axis] = st->s0; r[st->axis + 2] = st->s1;
    Walk wp; memset(&wp, 0, sizeof wp); wp.th = th; wp.mode = 3; wp.ps = &ps;
    if (ne <= nf) { ps.blay = st->b; ps.basea = base_e; ps.ca = pe->child; ps.basef = base_f; ps.cf = pf->child; ps.fpi = st->fpi; ps.fei = st->fei; ps.fex = st->fex; ps.fey = st->fey; wp.lay = st->a; walk_elem(&wp, st->ci, st->pi, st->ei, st->ex, st->ey, r); }
    else { ps.blay = st->a; ps.basea = base_f; ps.ca = pf->child; ps.basef = base_e; ps.cf = pe->child; ps.fpi = st->pi; ps.fei = st->ei; ps.fex = st->ex; ps.fey = st->ey; wp.lay = st->b; walk_elem(&wp, st->ci, st->fpi, st->fei, st->fex, st->fey, r); }
}
static void strip_add(Th *th, const Strip *st);     /* hands the strip to the threads, or runs it at once when there are none */
static void elem_boxes(const Place *p, i64 ex, i64 ey, i64 box[MAXSHL][4], u8 *has, i64 *all, int *any) {
    *any = 0;
    for (int l = 0; l < g_nlay; l++) {
        const ShCell *cs = shc(p->child, l); has[l] = (u8)(cs->has_sub != 0); if (!has[l]) continue;
        box_fwd(cs->sub, ex, ey, p->ori, box[l]);
        if (!*any) { memcpy(all, box[l], sizeof(i64) * 4); *any = 1; }
        else { if (box[l][0] < all[0]) all[0] = box[l][0]; if (box[l][1] < all[1]) all[1] = box[l][1]; if (box[l][2] > all[2]) all[2] = box[l][2]; if (box[l][3] > all[3]) all[3] = box[l][3]; }
    }
}
static int cmp_leaf_x(const void *a, const void *b) { i64 x = ((const Leaf *)a)->b[0], y = ((const Leaf *)b)->b[0]; return x < y ? -1 : x > y; }
static void pair_cb(void *ve, const Place *p, u64 ei, i64 ex, i64 ey, const i64 *r) {
    Pair *e = ve; Th *th = e->th; u64 pi = (u64)(p - g_db.pl); (void)r;
    if (p->child == NOCELL || !g_size[p->child]) return;
    if (pi < e->pi || (pi == e->pi && ei <= e->ei)) return;      /* every pair once, from its first member */
    { i64 fa[4]; box_fwd(g_any + 4 * (u64)p->child, ex, ey, p->ori, fa); if (fa[0] > e->all[2] || fa[2] < e->all[0] || fa[1] > e->all[3] || fa[3] < e->all[1]) return; }
    const Place *pe = &g_db.pl[e->pi]; u64 base_e = g_pbase[e->pi] + e->ei * g_size[pe->child], base_f = g_pbase[pi] + ei * g_size[p->child];
    PKey key; memset(&key, 0, sizeof key); key.a = pe->child; key.b = p->child; key.oa = (u8)pe->ori; key.ob = (u8)p->ori; key.dx = ex - e->ex; key.dy = ey - e->ey;
    PKeep *kc = &th->keep; PKey *hit = pk_find(kc, &key);
    if (hit) { th->pair_hit++; for (u64 z = 0; z < hit->n; z++) con_push(th, base_e + kc->pv[hit->off + 2 * z], base_f + kc->pv[hit->off + 2 * z + 1]); return; }
    i64 fb[MAXSHL][4], all[4]; u8 fh[MAXSHL]; int any; elem_boxes(p, ex, ey, fb, fh, all, &any); if (!any) return;
    th->nfound = 0; int keep = 1;
    for (int a = 0; a < g_nlay; a++) {
        if (!e->has[a]) continue;
        int other[MAXSHL], area[MAXSHL], n = partners(a, other, area);
        for (int t = 0; t < n; t++) {
            int b = other[t]; if (!fh[b]) continue;
            i64 w[4] = {e->box[a][0] > fb[b][0] ? e->box[a][0] : fb[b][0], e->box[a][1] > fb[b][1] ? e->box[a][1] : fb[b][1],
                        e->box[a][2] < fb[b][2] ? e->box[a][2] : fb[b][2], e->box[a][3] < fb[b][3] ? e->box[a][3] : fb[b][3]};
            if (w[0] > w[2] || w[1] > w[3]) continue;
            th->pairs++;
            u64 ne = g_flat[(u64)pe->child * g_nlay + a], nf = g_flat[(u64)p->child * g_nlay + b];
            if (ne >= STRIP_MIN && nf >= STRIP_MIN) {
                /* both hold very many shapes: nothing of this pair is kept for reuse; the common part is cut into strips for the threads */
                Strip st; memset(&st, 0, sizeof st); st.ci = e->ci; st.pi = e->pi; st.ei = e->ei; st.ex = e->ex; st.ey = e->ey; st.fpi = pi; st.fei = ei; st.fex = ex; st.fey = ey;
                st.a = a; st.b = b; st.area = area[t]; memcpy(st.w, w, sizeof w); st.axis = (w[2] - w[0]) >= (w[3] - w[1]) ? 0 : 1;
                i64 lo = w[st.axis], hi = w[st.axis + 2], len = hi - lo + 1, parts = 8 * (i64)g_jobs; if (parts > len) parts = len;
                for (i64 z = 0; z < parts; z++) { st.s0 = lo + (i64)((i128)len * z / parts); st.s1 = lo + (i64)((i128)len * (z + 1) / parts) - 1; if (st.s1 >= st.s0) strip_add(th, &st); }
                keep = 0;       /* the contacts of the strips go straight to the table: the list below would be incomplete */
                continue;
            }
            if (ne > LIST_MAX || nf > LIST_MAX) {
                /* a placement with many shapes: no lists. Walk the side with fewer shapes inside the common part and search the other with each */
                PairS ps; memset(&ps, 0, sizeof ps); ps.area = area[t]; Walk wp; memset(&wp, 0, sizeof wp); wp.th = th; wp.mode = 3; wp.ps = &ps;
                if (ne <= nf) { ps.swap = 0; ps.blay = b; ps.basea = base_e; ps.ca = pe->child; ps.basef = base_f; ps.cf = p->child; ps.fpi = pi; ps.fei = ei; ps.fex = ex; ps.fey = ey; wp.lay = a; walk_elem(&wp, e->ci, e->pi, e->ei, e->ex, e->ey, w); }
                else { ps.swap = 1; ps.blay = a; ps.basea = base_f; ps.ca = p->child; ps.basef = base_e; ps.cf = pe->child; ps.fpi = e->pi; ps.fei = e->ei; ps.fex = e->ex; ps.fey = e->ey; wp.lay = b; walk_elem(&wp, e->ci, pi, ei, ex, ey, w); }
                continue;
            }
            Walk wa; memset(&wa, 0, sizeof wa); wa.th = th; wa.lay = a; wa.out = &th->la; th->la.n = 0; th->la.npc = 0; walk_elem(&wa, e->ci, e->pi, e->ei, e->ex, e->ey, w);
            if (th->la.n) {
                Walk wb; memset(&wb, 0, sizeof wb); wb.th = th; wb.lay = b; wb.out = &th->lb; th->lb.n = 0; th->lb.npc = 0; walk_elem(&wb, e->ci, pi, ei, ex, ey, w);
                if (th->lb.n) {
                    if ((double)th->la.n * (double)th->lb.n <= JOIN_MIN) {
                        for (u64 i = 0; i < th->la.n; i++) {
                            const Leaf *x = &th->la.v[i];
                            for (u64 j = 0; j < th->lb.n; j++) {
                                const Leaf *y = &th->lb.v[j];
                                if (!(area[t] ? rel_area(x->b, y->b) : rel_touch(x->b, y->b))) continue;
                                if (x->np || y->np) { i64 qx[8], qy[8]; if (!x->np) box_quad(x->b, qx); if (!y->np) box_quad(y->b, qy); th->tests++; if (!rel_pieces(x->np ? th->la.pc + 8 * x->p0 : qx, x->np ? x->np : 1, y->np ? th->lb.pc + 8 * y->p0 : qy, y->np ? y->np : 1, area[t])) continue; }
                                if (th->nfound == th->cfound) { th->cfound = th->cfound ? th->cfound * 2 : 64; th->found = xrealloc(th->found, 16 * th->cfound); }
                                th->found[2 * th->nfound] = canon(pe->child, x->id - base_e); th->found[2 * th->nfound + 1] = canon(p->child, y->id - base_f); th->nfound++;
                            }
                        }
                    } else {
                        /* two long lists: file the second in a grid over the common part w, then look up each of the first.
                           Boxes are cut to w for the filing only (a contact lies inside w), and a pair filed in several
                           buckets is tested only in the first bucket the two share. */
                        u64 nb2 = th->lb.n, g = 1; while (g * g < nb2) g++;
                        i64 ww = w[2] - w[0] + 1, wh = w[3] - w[1] + 1, side = ww > wh ? ww : wh, tile = side / (i64)g + 1;
                        u64 gnx = (u64)(ww / tile + 1), gny = (u64)(wh / tile + 1), nbk = gnx * gny;
                        u64 *off = xcalloc(nbk + 1, 8), *fill = xmalloc(8 * nbk), nbigb = 0; u32 *ent, *bigb;
#define CLAMPX(v) ((((v) < w[0] ? w[0] : (v) > w[2] ? w[2] : (v)) - w[0]) / tile)
#define CLAMPY(v) ((((v) < w[1] ? w[1] : (v) > w[3] ? w[3] : (v)) - w[1]) / tile)
                        if (nb2 > 0xFFFFFFF0ull) die("too many shapes in the common part of two placements");
                        for (u64 j = 0; j < nb2; j++) { const i64 *b2 = th->lb.v[j].b; i64 cx0 = CLAMPX(b2[0]), cy0 = CLAMPY(b2[1]), cx1 = CLAMPX(b2[2]), cy1 = CLAMPY(b2[3]); if ((cx1 - cx0 + 1) * (cy1 - cy0 + 1) > JSPAN_MAX) { nbigb++; continue; } for (i64 yy = cy0; yy <= cy1; yy++) for (i64 xx = cx0; xx <= cx1; xx++) off[(u64)yy * gnx + (u64)xx + 1]++; }
                        for (u64 k = 0; k < nbk; k++) off[k + 1] += off[k];
                        ent = xmalloc(4 * (off[nbk] ? off[nbk] : 1)); bigb = xmalloc(4 * (nbigb ? nbigb : 1)); memcpy(fill, off, 8 * nbk); nbigb = 0;
                        for (u64 j = 0; j < nb2; j++) { const i64 *b2 = th->lb.v[j].b; i64 cx0 = CLAMPX(b2[0]), cy0 = CLAMPY(b2[1]), cx1 = CLAMPX(b2[2]), cy1 = CLAMPY(b2[3]); if ((cx1 - cx0 + 1) * (cy1 - cy0 + 1) > JSPAN_MAX) { bigb[nbigb++] = (u32)j; continue; } for (i64 yy = cy0; yy <= cy1; yy++) for (i64 xx = cx0; xx <= cx1; xx++) ent[fill[(u64)yy * gnx + (u64)xx]++] = (u32)j; }
                        for (u64 i = 0; i < th->la.n; i++) {
                            const Leaf *x = &th->la.v[i]; i64 ax0 = CLAMPX(x->b[0]), ay0 = CLAMPY(x->b[1]), ax1 = CLAMPX(x->b[2]), ay1 = CLAMPY(x->b[3]);
                            for (u64 z = 0; z < nbigb; z++) {
                                const Leaf *y = &th->lb.v[bigb[z]];
                                if (!(area[t] ? rel_area(x->b, y->b) : rel_touch(x->b, y->b))) continue;
                                if (x->np || y->np) { i64 qx[8], qy[8]; if (!x->np) box_quad(x->b, qx); if (!y->np) box_quad(y->b, qy); th->tests++; if (!rel_pieces(x->np ? th->la.pc + 8 * x->p0 : qx, x->np ? x->np : 1, y->np ? th->lb.pc + 8 * y->p0 : qy, y->np ? y->np : 1, area[t])) continue; }
                                if (th->nfound == th->cfound) { th->cfound = th->cfound ? th->cfound * 2 : 64; th->found = xrealloc(th->found, 16 * th->cfound); }
                                th->found[2 * th->nfound] = canon(pe->child, x->id - base_e); th->found[2 * th->nfound + 1] = canon(p->child, y->id - base_f); th->nfound++;
                            }
                            for (i64 gy = ay0; gy <= ay1; gy++) for (i64 gx = ax0; gx <= ax1; gx++) for (u64 z = off[(u64)gy * gnx + (u64)gx]; z < off[(u64)gy * gnx + (u64)gx + 1]; z++) {
                                const Leaf *y = &th->lb.v[ent[z]]; i64 bx0 = CLAMPX(y->b[0]), by0 = CLAMPY(y->b[1]);
                                if (gx != (bx0 > ax0 ? bx0 : ax0) || gy != (by0 > ay0 ? by0 : ay0)) continue;
                                if (!(area[t] ? rel_area(x->b, y->b) : rel_touch(x->b, y->b))) continue;
                                if (x->np || y->np) { i64 qx[8], qy[8]; if (!x->np) box_quad(x->b, qx); if (!y->np) box_quad(y->b, qy); th->tests++; if (!rel_pieces(x->np ? th->la.pc + 8 * x->p0 : qx, x->np ? x->np : 1, y->np ? th->lb.pc + 8 * y->p0 : qy, y->np ? y->np : 1, area[t])) continue; }
                                if (th->nfound == th->cfound) { th->cfound = th->cfound ? th->cfound * 2 : 64; th->found = xrealloc(th->found, 16 * th->cfound); }
                                th->found[2 * th->nfound] = canon(pe->child, x->id - base_e); th->found[2 * th->nfound + 1] = canon(p->child, y->id - base_f); th->nfound++;
                            }
                        }
                        free(off); free(fill); free(ent); free(bigb);
                    }
                }
            }
        }
    }
    /* one contact per pair of groups is enough; keep the list for the next pair of this kind */
    u64 *fd = th->found; qsort(fd, th->nfound, 16, cmp_u64pair); u64 m = 0;
    for (u64 z = 0; z < th->nfound; z++) if (!m || fd[2 * z] != fd[2 * m - 2] || fd[2 * z + 1] != fd[2 * m - 1]) { fd[2 * m] = fd[2 * z]; fd[2 * m + 1] = fd[2 * z + 1]; m++; }
    if (keep && kc->n < g_keep_max) {
        if (kc->npv + 2 * m > kc->cpv) { kc->cpv = (kc->npv + 2 * m) * 2 + 1024; kc->pv = xrealloc(kc->pv, 8 * kc->cpv); }
        key.off = kc->npv; key.n = m; if (m) memcpy(kc->pv + kc->npv, fd, 16 * m);
        kc->npv += 2 * m; pk_put(kc, &key);
    }
    for (u64 z = 0; z < m; z++) con_push(th, base_e + fd[2 * z], base_f + fd[2 * z + 1]);
}

typedef struct { int kind, a; u64 k0, k1, e0, e1; } Task;       /* kind 0: own shapes k0..k1 of layer a; kind 1: placement records k0..k1 (elements e0..e1 when it is one record) */
typedef struct CellJob { u32 ci; Task *t; } CellJob;
static void cell_task(void *vj, u64 ti, int tid) {
    CellJob *job = vj; Task *t = &job->t[ti]; Th *th = &g_th[tid]; u32 ci = job->ci; const CellRec *c = &g_db.cell[ci];
    if (t->kind == 0) {     /* a: own shapes against everything in and below this cell */
        int a = t->a; const ShCell *s = shc(ci, a); int other[MAXSHL], area[MAXSHL], n = partners(a, other, area);
        for (u64 k = t->k0; k < t->k1; k++) {
            const i64 *sb = g_db.shbox + 4 * (s->s0 + k);
            const Out *so = g_box_mode ? NULL : shape_out(ci, a, s->s0 + k, sb); if (so && so->state == 2) { th->boxonly++; so = NULL; }
            for (int x = 0; x < n; x++) {
                Walk w; memset(&w, 0, sizeof w); w.th = th; w.lay = other[x]; w.mode = 1; w.self = g_own[(u64)ci * (g_nlay + 1) + a] + k; w.sbox = sb; w.area = area[x];
                if (so) { w.sp = g_piece + 8 * so->p0; w.snp = so->np; }
                walk_cell(&w, ci, sb);
            }
        }
        return;
    }
    /* b: placement elements against each other */
    Pair e; memset(&e, 0, sizeof e); e.ci = ci; e.th = th;
    for (u64 k = t->k0; k < t->k1; k++) {
        const Place *p = &g_db.pl[c->p0 + k]; if (p->child == NOCELL || !g_size[p->child]) continue;
        u64 nx = 1, ny = 1; i64 ax = 0, ay = 0, bx = 0, by = 0;
        if (p->rep) { const RepRec *r = &g_db.rep[p->rep - 1]; nx = r->nx; ny = r->ny; ax = r->ax; ay = r->ay; bx = r->bx; by = r->by; }
        u64 z0 = 0, z1 = nx * ny; if (t->e1) { z0 = t->e0; z1 = t->e1; }
        for (u64 z = z0; z < z1; z++) {
            u64 i = z % nx, j = z / nx;
            e.pi = c->p0 + k; e.ei = z; e.ex = p->x + (i64)i * ax + (i64)j * bx; e.ey = p->y + (i64)i * ay + (i64)j * by;
            i64 all[4]; int any; elem_boxes(p, e.ex, e.ey, e.box, e.has, all, &any); if (!any) continue;
            memcpy(e.all, all, sizeof all); idx_query(ci, g_nlay, all, pair_cb, &e);
        }
    }
}
#define CHUNK 512
static double g_t_search, g_t_small, g_t_merge;
/* the searching threads take the tasks; this (the main) thread merges the batches they hand over */
struct CellJob;
typedef struct { struct CellJob *job; u64 nt, next; pthread_mutex_t mu; pthread_cond_t cv; Strip *xq; u64 nxq, cxq; int busy; } Run;
static Run *g_run;      /* the run in progress, NULL when a cell is handled by one thread */
static void strip_add(Th *th, const Strip *st) {
    Run *r = g_run; if (!r || th->solo != NOCELL) { strip_run(th, st); return; }
    pthread_mutex_lock(&r->mu);
    if (r->nxq >= STRIP_Q_MAX) { pthread_mutex_unlock(&r->mu); strip_run(th, st); return; }       /* enough are waiting: do this one here */
    if (r->nxq == r->cxq) { r->cxq = r->cxq ? r->cxq * 2 : 64; r->xq = xrealloc(r->xq, sizeof(Strip) * r->cxq); }
    r->xq[r->nxq++] = *st; pthread_cond_signal(&r->cv);
    pthread_mutex_unlock(&r->mu);
}
typedef struct { Run *r; int tid; } RunArg;
static void cell_task(void *vj, u64 ti, int tid);
static void *run_worker(void *va) {
    RunArg *a = va; Run *r = a->r;
    for (;;) {
        Strip st; int kind = 0; u64 i = 0;       /* 1 a fixed task, 2 a strip added meanwhile */
        pthread_mutex_lock(&r->mu);
        for (;;) {
            if (r->nxq && (r->nxq >= STRIP_Q_MAX / 2 || r->next >= r->nt)) { st = r->xq[--r->nxq]; kind = 2; break; }      /* strips first once many wait */
            if (r->next < r->nt) { i = r->next++; kind = 1; break; }
            if (!r->busy) break;                 /* nothing left and nobody who could still add a strip */
            pthread_cond_wait(&r->cv, &r->mu);
        }
        if (kind) r->busy++; else pthread_cond_broadcast(&r->cv);
        pthread_mutex_unlock(&r->mu);
        if (!kind) break;
        if (kind == 1) cell_task(r->job, i, a->tid); else strip_run(&g_th[a->tid], &st);
        pthread_mutex_lock(&r->mu); if (!--r->busy) pthread_cond_broadcast(&r->cv); pthread_mutex_unlock(&r->mu);
    }
    pthread_mutex_lock(&g_bq.mu); g_bq.left--; pthread_cond_signal(&g_bq.cv); pthread_mutex_unlock(&g_bq.mu);
    return NULL;
}
static void search_and_merge(u64 nt, struct CellJob *job) {
    int n = g_jobs; if ((u64)n > nt) n = (int)nt;
    Run r; memset(&r, 0, sizeof r); r.job = job; r.nt = nt; pthread_mutex_init(&r.mu, NULL); pthread_cond_init(&r.cv, NULL); g_run = &r;
    n = g_jobs;         /* strips may come later, so all threads are started */
    pthread_t *th = xmalloc(sizeof(pthread_t) * (size_t)n); RunArg *args = xmalloc(sizeof(RunArg) * (size_t)n);
    g_bq.on = 1; g_bq.left = n;
    for (int t = 0; t < n; t++) { args[t].r = &r; args[t].tid = t; if (pthread_create(&th[t], NULL, run_worker, &args[t])) die("cannot start thread"); }
    for (;;) {
        pthread_mutex_lock(&g_bq.mu);
        while (!g_bq.n && g_bq.left) pthread_cond_wait(&g_bq.cv, &g_bq.mu);
        if (!g_bq.n) { pthread_mutex_unlock(&g_bq.mu); break; }
        Batch b = g_bq.q[--g_bq.n];
        pthread_mutex_unlock(&g_bq.mu);
        con_merge(b.con, b.n);
        pthread_mutex_lock(&g_bq.mu);
        if (g_bq.nspare == g_bq.cspare) { g_bq.cspare = g_bq.cspare ? g_bq.cspare * 2 : 64; g_bq.spare = xrealloc(g_bq.spare, sizeof(u64 *) * g_bq.cspare); }
        g_bq.spare[g_bq.nspare++] = b.con;
        pthread_mutex_unlock(&g_bq.mu);
    }
    for (int t = 0; t < n; t++) pthread_join(th[t], NULL);
    g_bq.on = 0; g_run = NULL; free(th); free(args); free(r.xq); pthread_mutex_destroy(&r.mu); pthread_cond_destroy(&r.cv);
}
static u64 cell_work(u32 ci) {
    const CellRec *c = &g_db.cell[ci]; u64 work = 0;
    for (int a = 0; a < g_nlay; a++) work += shc(ci, a)->n;
    for (u64 k = 0; k < c->np; k++) { const Place *p = &g_db.pl[c->p0 + k]; if (p->child == NOCELL || !g_size[p->child]) continue; work += p->rep ? g_db.rep[p->rep - 1].nx * g_db.rep[p->rep - 1].ny : 1; }
    return work;
}
/* solo: the thread that handles this (small) cell alone, several such cells at a time; NULL: all threads work on this one cell */
/* after a cell is done every entry of its table is pointed straight at its group. For a large table the threads work this out side by
   side: they only read the table and write the answers into a second array, which then takes the place of the first */
#ifndef FLAT_PAR_MIN
#define FLAT_PAR_MIN 65536
#endif
#define FLAT_CHUNK 16384
typedef struct { const Map *m; u64 *nv; } FlatJob;
static void flat_task(void *vj, u64 chunk, int tid) {
    FlatJob *j = vj; const Map *m = j->m; u64 a = chunk * FLAT_CHUNK, b = a + FLAT_CHUNK < m->cap ? a + FLAT_CHUNK : m->cap; (void)tid;
    for (u64 h = a; h < b; h++) { u64 r = m->val[h], v; if (m->key[h] != NOKEY) while ((v = map_get(m, r)) != NOKEY) r = v; j->nv[h] = r; }
}
/* the grids of a large cell, one per layer, are made before the search and side by side: left to the search, the first thread that
   needs one makes it while the others wait for it, layer after layer */
static void grid_task(void *vc, u64 k, int tid) {
    u32 ci = *(const u32 *)vc; (void)tid;
    if (k <= (u64)g_nlay) { if (g_db.cell[ci].np) lidx_get(ci, (int)k); }
    else { int l = (int)(k - (u64)g_nlay - 1); if (shc(ci, l)->nbig) bidx_get(ci, l); }
}
static void do_cell(u32 ci, Th *solo) {
    const CellRec *c = &g_db.cell[ci]; u64 nt = 0, ct = 0, work = 0; Task *t = NULL;
#define TASK(K, A, K0, K1, E0, E1) do { if (nt == ct) { ct = ct ? ct * 2 : 64; t = xrealloc(t, sizeof(Task) * ct); } t[nt].kind = K; t[nt].a = A; t[nt].k0 = K0; t[nt].k1 = K1; t[nt].e0 = E0; t[nt].e1 = E1; nt++; } while (0)
    /* pieces of about equal work: the large shapes come first in a layer and each of them searches a wide area, so they go in small pieces */
    for (int a = 0; a < g_nlay; a++) {
        const ShCell *sc = shc(ci, a); u64 n = sc->n, k = 0; work += n;
        for (; k < sc->nbig; k += 16) TASK(0, a, k, k + 16 < sc->nbig ? k + 16 : sc->nbig, 0, 0);
        for (k = sc->nbig; k < n; k += CHUNK) TASK(0, a, k, k + CHUNK < n ? k + CHUNK : n, 0, 0);
    }
    /* placement records: a large array is cut into runs of elements, small records are taken together */
    for (u64 k = 0, k0 = 0, acc = 0; k <= c->np; k++) {
        u64 m = 0;
        if (k < c->np) { const Place *p = &g_db.pl[c->p0 + k]; m = 1; if (p->rep) { const RepRec *r = &g_db.rep[p->rep - 1]; m = r->nx * r->ny; } if (p->child == NOCELL || !g_size[p->child]) m = 0; work += m; }
        u64 step = 2 * CHUNK; int heavy = 0;       /* a child with very many shapes: every element is a task of its own, or one thread would do all of them one after the other */
        if (k < c->np && m && g_size[g_db.pl[c->p0 + k].child] >= HEAVY_MIN) { heavy = 1; step = m / 65536 + 1; }
        if (k == c->np || m > 2 * CHUNK || heavy) {
            if (k > k0) TASK(1, 0, k0, k, 0, 0);
            if (k < c->np) for (u64 z = 0; z < m; z += step) TASK(1, 0, k, k + 1, z, z + step < m ? z + step : m);
            k0 = k + 1; acc = 0; continue;
        }
        acc += m; if (acc >= CHUNK) { TASK(1, 0, k0, k + 1, 0, 0); k0 = k + 1; acc = 0; }
    }
    if (!nt) { free(t); return; }
    CellJob job = {ci, t}; double ta = now(), tb; (void)work;
    if (solo) {
        solo->solo = ci; t_active = ci;
        for (u64 k = 0; k < nt; k++) cell_task(&job, k, (int)(solo - g_th));
        con_flush(solo); free(t); tb = now();
    } else {
        g_active = ci; t_active = ci;       /* until the end of this function the table of ci is the one being written, by this thread unless it says otherwise */
        if (g_jobs <= 1) for (u64 k = 0; k < nt; k++) cell_task(&job, k, 0); else { u32 cc = ci; par_for((u64)(2 * g_nlay + 1), grid_task, &cc); search_and_merge(nt, &job); }
        g_t_search += now() - ta; free(t); tb = now();
        for (int k = 0; k < g_jobs; k++) con_flush(&g_th[k]);
    }
    Map *m = &g_map[ci];        /* point every entry straight at its group, so that reading it later takes one step and never writes */
    if (!solo && g_jobs > 1 && m->cap >= FLAT_PAR_MIN) { FlatJob fj = {m, xmalloc(8 * m->cap)}; par_for((m->cap + FLAT_CHUNK - 1) / FLAT_CHUNK, flat_task, &fj); free(m->val); m->val = fj.nv; }
    else for (u64 h = 0; h < m->cap; h++) if (m->key[h] != NOKEY) { u64 r = m->val[h], v; while ((v = map_get(m, r)) != NOKEY) r = v; m->val[h] = r; }
    t_active = NOCELL;
    if (solo) solo->solo = NOCELL; else { g_active = NOCELL; g_t_merge += now() - tb; }
}
typedef struct { u32 *cells; u64 n; } Small;
static void small_task(void *vs, u64 chunk, int tid) { Small *sm = vs; for (u64 k = chunk * 8; k < (chunk + 1) * 8 && k < sm->n; k++) do_cell(sm->cells[k], &g_th[tid]); }

typedef struct { const char *name; int metal; i64 x, y; u64 root; int hit; u32 depth; u64 path, txt; } Label;      /* depth, path: where its cell is placed (g_path[path ..]: placement and element, one pair per level; 0 levels = the top cell); txt: the text row it was made from (a label of a file: a number of its own) */
static u64 *g_path, g_npath, g_cpath;
static u64 g_nlabel;
/* labels from the text stored in the index: every text of a wanted layer, once for every placement of its cell */
typedef struct { u64 l, t, found; int metal; } TextLay;
static TextLay g_tl[MAXSHL]; static int g_ntl; static long g_label_depth = -1;
static u64 *g_t0;                 /* the text rows of cell k are g_t0[k] .. g_t0[k + 1] */
static u8 *g_tneed;               /* per cell: 0 not looked at yet, 1 no wanted text at or below it, 2 some */
#define MAXSKIP 1024
static const char *g_skip[MAXSKIP]; static int g_nskip; static u64 g_skipn[MAXSKIP], g_skiph[MAXSKIP];      /* --label-skip: the patterns, how many cells each one names, and at how many of them wanted text was in fact cut off */
static u8 *g_tneed0, *g_thit;     /* per cell: as g_tneed, with nothing left out; 1 = the walk stopped here and there was wanted text at or below */
static u8 *g_tskip;               /* per cell: 1 = its text and the text of everything it places is not taken */
static int glob_is(const char *p, const char *s) {      /* does the name s fit the pattern p? only * is special: any run of characters, none too */
    for (; *p; p++, s++) {
        if (*p == '*') { while (*p == '*') p++; if (!*p) return 1; for (; *s; s++) if (glob_is(p, s)) return 1; return 0; }
        if (*p != *s) return 0;
    }
    return !*s;
}
static Label *g_tlb; static u64 g_ntlb, g_ctlb;
static int text_lay(const TextRow *t) { for (int j = 0; j < g_ntl; j++) if (g_tl[j].l == t->layer && g_tl[j].t == t->type) return j; return -1; }
static int text_need0(u32 ci, int depth) {
    if (g_tneed0[ci]) return g_tneed0[ci] == 2;
    g_tneed0[ci] = 1; int need = 0; const CellRec *c = &g_db.cell[ci];
    for (u64 k = g_t0[ci]; k < g_t0[ci + 1] && !need; k++) if (text_lay(&g_db.txt[k]) >= 0) need = 1;
    if (depth < 64) for (u64 k = 0; k < c->np; k++) { const Place *p = &g_db.pl[c->p0 + k]; if (p->child != NOCELL && text_need0(p->child, depth + 1)) need = 1; }
    if (need) g_tneed0[ci] = 2;
    return need;
}
static int text_need(u32 ci, int depth) {
    if (g_tneed[ci]) return g_tneed[ci] == 2;
    g_tneed[ci] = 1; int need = 0; const CellRec *c = &g_db.cell[ci];
    if (g_tskip && g_tskip[ci]) { if (text_need0(ci, depth)) g_thit[ci] = 1; return 0; }
    for (u64 k = g_t0[ci]; k < g_t0[ci + 1] && !need; k++) if (text_lay(&g_db.txt[k]) >= 0) need = 1;
    if (depth < 64) for (u64 k = 0; k < c->np; k++) { const Place *p = &g_db.pl[c->p0 + k]; if (p->child != NOCELL && text_need(p->child, depth + 1)) need = 1; }
    if (need) g_tneed[ci] = 2;
    return need;
}
/* st[d] = the placement (x, y, turn) that leads from level d to level d + 1; a point of this cell goes up through them one by one */
static u64 g_pst[65][2];          /* the placement and the element of it taken at each level on the way down */
static void text_walk(u32 ci, int depth, i64 (*st)[3]) {
    const CellRec *c = &g_db.cell[ci]; u64 poff = NOKEY;
    if (g_label_depth < 0 || depth <= g_label_depth)
        for (u64 k = g_t0[ci]; k < g_t0[ci + 1]; k++) {
            const TextRow *t = &g_db.txt[k]; int j = text_lay(t); if (j < 0) continue;
            if (t->soff >= g_db.ntstr) die("the text in the index is damaged");
            i64 b[4] = {t->x, t->y, t->x, t->y}, o[4];
            for (int d = depth - 1; d >= 0; d--) {
                if (b[0] > COORD_MAX || b[0] < -COORD_MAX || b[1] > COORD_MAX || b[1] < -COORD_MAX || st[d][0] > COORD_MAX || st[d][0] < -COORD_MAX || st[d][1] > COORD_MAX || st[d][1] < -COORD_MAX) die("a text is outside the range of coordinates");
                box_fwd(b, st[d][0], st[d][1], (int)st[d][2], o); memcpy(b, o, sizeof b);
            }
            if (b[0] > COORD_MAX || b[0] < -COORD_MAX || b[1] > COORD_MAX || b[1] < -COORD_MAX) die("a text is outside the range of coordinates");
            if (g_ntlb == g_ctlb) { g_ctlb = g_ctlb ? g_ctlb * 2 : 64; g_tlb = xrealloc(g_tlb, sizeof(Label) * g_ctlb); }
            if (poff == NOKEY) { poff = g_npath; if (g_npath + 2 * (u64)depth > g_cpath) { g_cpath = (g_npath + 2 * (u64)depth) * 2 + 64; g_path = xrealloc(g_path, 8 * g_cpath); } for (int d = 0; d < depth; d++) { g_path[g_npath++] = g_pst[d][0]; g_path[g_npath++] = g_pst[d][1]; } }
            Label *l = &g_tlb[g_ntlb++]; memset(l, 0, sizeof *l); l->name = g_db.tstr + t->soff; l->metal = g_tl[j].metal; l->x = b[0]; l->y = b[1]; l->depth = (u32)depth; l->path = poff; l->txt = k; g_tl[j].found++;
        }
    if (depth >= 64 || (g_label_depth >= 0 && depth >= g_label_depth)) return;
    for (u64 k = 0; k < c->np; k++) {
        const Place *p = &g_db.pl[c->p0 + k]; if (p->child == NOCELL || g_tneed[p->child] != 2) continue;
        u64 nx = 1, ny = 1; i64 ax = 0, ay = 0, bx = 0, by = 0;
        if (p->rep) { const RepRec *r = &g_db.rep[p->rep - 1]; nx = r->nx; ny = r->ny; ax = r->ax; ay = r->ay; bx = r->bx; by = r->by; }
        for (u64 j = 0; j < ny; j++) for (u64 i = 0; i < nx; i++) {
            i128 x = (i128)p->x + (i128)i * ax + (i128)j * bx, y = (i128)p->y + (i128)i * ay + (i128)j * by;
            if (x > COORD_MAX || x < -COORD_MAX || y > COORD_MAX || y < -COORD_MAX) die("a placement is outside the range of coordinates");
            st[depth][0] = (i64)x; st[depth][1] = (i64)y; st[depth][2] = p->ori; g_pst[depth][0] = c->p0 + k; g_pst[depth][1] = j * nx + i; text_walk(p->child, depth + 1, st);
        }
    }
}
static void label_task(void *vl, u64 chunk, int tid) {
    Label *lb = vl; u32 top = (u32)g_db.h->top;
    for (u64 i = chunk * CHUNK; i < (chunk + 1) * CHUNK && i < g_nlabel; i++) {
    Walk w; memset(&w, 0, sizeof w); w.th = &g_th[tid]; w.lay = lb[i].metal; w.mode = 2; w.px = lb[i].x; w.py = lb[i].y; w.best = NOKEY;
    i64 r[4] = {lb[i].x, lb[i].y, lb[i].x, lb[i].y}; walk_cell(&w, top, r);
    if (w.best == NOKEY) lb[i].hit = 0; else { lb[i].hit = 1; lb[i].root = canon(top, w.best); }
    }
}
/* ---- one net alone: from its labels outward, shape by shape, without the tables of the cells ---- */
#ifndef FOLLOW_MAX
#define FOLLOW_MAX 500000    /* shapes of one asked net after which the whole layout is worked out instead (a supply net: following it would cost more) */
#endif
static u64 g_follow_max = FOLLOW_MAX;      /* --follow-max N: follow a larger net all the same (slow and large: about 100 bytes and a few microseconds per shape) */
typedef struct { u64 id; int lay; u32 np; i64 b[4]; u64 p0, par; } FShape;  /* a shape of the net, in top coordinates; np pieces at p0 (0 = the box is the shape); par = the shape it was reached from (NOKEY: the first of its group) */
typedef struct { u64 *key; u32 *grp; u64 cap, n; FShape *q; u64 nq, cq; i64 *pc; u64 npc, cpc; i64 bb[MAXSHL][4]; u8 hasbb[MAXSHL]; u64 *gs; u64 ng, cg; } Follow;      /* gs: per group reached: first shape, end, 1 = not all of it was fetched, its number */
typedef struct { const char *name; u64 groups, nfloat, nlabel; const char **other; u64 nother, cother; char *gap; u64 ngap, cgap; char *rep; u64 nrep, crep; } NetRes;
static u32 fset_get(const Follow *f, u64 id) {      /* 0 = not reached, else group + 1 */
    if (!f->cap) return 0;
    for (u64 h = mix64(id) & (f->cap - 1);; h = (h + 1) & (f->cap - 1)) { if (!f->key[h]) return 0; if (f->key[h] == id + 1) return f->grp[h]; }
}
static void fset_put(Follow *f, u64 id, u32 g) {
    if ((f->n + 1) * 10 > f->cap * 7) {
        u64 oc = f->cap, *ok = f->key; u32 *og = f->grp; f->cap = oc ? oc * 2 : 1024; f->key = xcalloc(f->cap, 8); f->grp = xcalloc(f->cap, 4);
        for (u64 k = 0; k < oc; k++) if (ok[k]) { u64 h = mix64(ok[k] - 1) & (f->cap - 1); while (f->key[h]) h = (h + 1) & (f->cap - 1); f->key[h] = ok[k]; f->grp[h] = og[k]; }
        free(ok); free(og);
    }
    u64 h = mix64(id) & (f->cap - 1); while (f->key[h]) h = (h + 1) & (f->cap - 1);
    f->key[h] = id + 1; f->grp[h] = g; f->n++;
}
static void follow_add(Follow *f, const Leaf *lf, const i64 *pc, int lay, u32 g) {
    fset_put(f, lf->id, g);
    if (f->nq == f->cq) { f->cq = f->cq ? f->cq * 2 : 256; f->q = xrealloc(f->q, sizeof(FShape) * f->cq); }
    FShape *s = &f->q[f->nq++]; s->id = lf->id; s->lay = lay; s->np = lf->np; memcpy(s->b, lf->b, sizeof s->b); s->p0 = f->npc; s->par = NOKEY;
    if (lf->np) { if (f->npc + lf->np > f->cpc) { f->cpc = (f->npc + lf->np) * 2; f->pc = xrealloc(f->pc, 64 * f->cpc); } memcpy(f->pc + 8 * f->npc, pc + 8 * lf->p0, 64 * (u64)lf->np); f->npc += lf->np; }
    i64 *bb = f->bb[lay];
    if (!f->hasbb[lay]) { memcpy(bb, lf->b, 32); f->hasbb[lay] = 1; }
    else { if (lf->b[0] < bb[0]) bb[0] = lf->b[0]; if (lf->b[1] < bb[1]) bb[1] = lf->b[1]; if (lf->b[2] > bb[2]) bb[2] = lf->b[2]; if (lf->b[3] > bb[3]) bb[3] = lf->b[3]; }
}
/* the number of the shape a label names: the same rule as label_task (the smallest number among the shapes that hold the point) */
static u64 point_id(Th *th, u32 top, int lay, i64 x, i64 y) {
    Walk w; memset(&w, 0, sizeof w); w.th = th; w.lay = lay; w.mode = 2; w.px = x; w.py = y; w.best = NOKEY;
    i64 r[4] = {x, y, x, y}; walk_cell(&w, top, r); return w.best;
}
/* everything joined to the shapes q[from ..]: each one looks on its own layer and on the layers it connects to for what it touches */
static int follow_flood(Follow *f, Th *th, u32 top, u64 from, u32 g, u64 lim) {
    for (u64 h = from; h < f->nq; h++) {
        FShape s = f->q[h]; int other[MAXSHL], area[MAXSHL], n = partners(s.lay, other, area);
        for (int k = 0; k < n; k++) {
            Walk w; memset(&w, 0, sizeof w); w.th = th; w.lay = other[k]; w.mode = 0; w.out = &th->la; th->la.n = 0; th->la.npc = 0; walk_cell(&w, top, s.b);
            for (u64 z = 0; z < th->la.n; z++) {
                const Leaf *l = &th->la.v[z]; if (l->id == s.id || fset_get(f, l->id)) continue;
                if (!(area[k] ? rel_area(s.b, l->b) : rel_touch(s.b, l->b))) continue;
                if (l->np || s.np) { i64 qs[8], qb[8]; th->tests++; if (!s.np) box_quad(s.b, qs); if (!l->np) box_quad(l->b, qb); if (!rel_pieces(s.np ? f->pc + 8 * s.p0 : qs, s.np ? s.np : 1, l->np ? th->la.pc + 8 * l->p0 : qb, l->np ? l->np : 1, area[k])) continue; }
                follow_add(f, l, th->la.pc, other[k], g); f->q[f->nq - 1].par = h;
                if (f->nq > lim) return 0;
            }
        }
    }
    return 1;
}
/* the labels of each metal in a grid of buckets, so that the labels inside a shape are found without looking at all of them */
typedef struct { i64 x0, y0, tile; u32 gnx, gny; u64 *off; u64 *ent; } LGrid;
static LGrid g_lg[MAXSHL];
static void lgrid_build(const Label *lb, u64 nlb) {
    for (int m = 0; m < g_nlay; m++) {
        LGrid *g = &g_lg[m]; u64 n = 0; i64 bb[4] = {0, 0, 0, 0};
        for (u64 k = 0; k < nlb; k++) if (lb[k].metal == m) { if (!n++) { bb[0] = bb[2] = lb[k].x; bb[1] = bb[3] = lb[k].y; } else { if (lb[k].x < bb[0]) bb[0] = lb[k].x; if (lb[k].x > bb[2]) bb[2] = lb[k].x; if (lb[k].y < bb[1]) bb[1] = lb[k].y; if (lb[k].y > bb[3]) bb[3] = lb[k].y; } }
        if (!n) continue;
        u64 side = 1; while (side * side < n && side < 4096) side *= 2;
        i128 wx = (i128)bb[2] - bb[0] + 1, wy = (i128)bb[3] - bb[1] + 1, w = wx > wy ? wx : wy; i64 tile = (i64)(w / (i128)side) + 1;
        g->x0 = bb[0]; g->y0 = bb[1]; g->tile = tile; g->gnx = (u32)((wx - 1) / tile + 1); g->gny = (u32)((wy - 1) / tile + 1);
        u64 nb = (u64)g->gnx * g->gny; g->off = xcalloc(nb + 1, 8); g->ent = xmalloc(8 * n);
        for (u64 k = 0; k < nlb; k++) if (lb[k].metal == m) g->off[(u64)((lb[k].y - g->y0) / tile) * g->gnx + (u64)((lb[k].x - g->x0) / tile) + 1]++;
        for (u64 k = 0; k < nb; k++) g->off[k + 1] += g->off[k];
        u64 *fill = xmalloc(8 * (nb ? nb : 1)); memcpy(fill, g->off, 8 * nb);
        for (u64 k = 0; k < nlb; k++) if (lb[k].metal == m) g->ent[fill[(u64)((lb[k].y - g->y0) / tile) * g->gnx + (u64)((lb[k].x - g->x0) / tile)]++] = k;
        free(fill);
    }
}
static int cmp_str(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
static void res_other(NetRes *r, const char *name) { if (r->nother == r->cother) { r->cother = r->cother ? r->cother * 2 : 8; r->other = xrealloc(r->other, sizeof(char *) * r->cother); } r->other[r->nother++] = name; }
static void res_tidy(NetRes *r) { u64 m = 0; qsort(r->other, r->nother, sizeof(char *), cmp_str); for (u64 k = 0; k < r->nother; k++) if (!m || strcmp(r->other[k], r->other[m - 1])) r->other[m++] = r->other[k]; r->nother = m; }
/* the shape with number id at the point of a label becomes the first shape of group g; returns where the group starts in q */
static u64 follow_seed(Follow *f, Th *th, u32 top, const Label *l, u64 id, u32 g) {
    Walk w; memset(&w, 0, sizeof w); w.th = th; w.lay = l->metal; w.mode = 0; w.out = &th->la; th->la.n = 0; th->la.npc = 0;
    i64 pr[4] = {l->x, l->y, l->x, l->y}; walk_cell(&w, top, pr);
    u64 from = f->nq, z; for (z = 0; z < th->la.n; z++) if (th->la.v[z].id == id) break;
    if (z == th->la.n) die("a labelled shape was not found again");
    follow_add(f, &th->la.v[z], th->la.pc, l->metal, g); return from;
}
static void grp_note(Follow *f, u64 from, int part, u32 g) {
    if (f->ng == f->cg) { f->cg = f->cg ? f->cg * 2 : 8; f->gs = xrealloc(f->gs, 32 * f->cg); }
    u64 *x = f->gs + 4 * f->ng++; x[0] = from; x[1] = f->nq; x[2] = (u64)part; x[3] = g;
}

/* ---- an open net: where its groups come nearest to each other ----
   The place where the metal is missing cannot be read from the layout: nothing is drawn there. What can be found is where a group comes
   nearest to the other groups of the same name, layer by layer from the top one down (a supply net is fed from the top), and where it lies
   over or under them on the next metal with no via between: these are the places to look at first.
   Distances are measured between the rectangles of the pieces (a slanted piece counts as its box), across and up; the nearer of two
   candidates is the one whose larger distance is smaller. The search around a shape widens from the width of the widest wire of the group
   on that layer, doubling GAP_STEPS times. At most GAP_GROUPS groups are searched from; when all the groups of the net are known in full,
   the largest is left out (it is what the others are measured against).
   A group known in full (followed from its labels) is searched from on every layer. When the whole layout was worked out instead, a group
   is fetched up to GAP_MAX shapes; a larger one (a supply net) is searched from layer by layer with the shapes of the whole layer, as far
   down as layers hold at most GAP_LAYER_MAX shapes. More than GAP_SRC_MAX shapes of one group on one layer are not searched from. */
#ifndef GAP_MAX
#define GAP_MAX 2000
#endif
#ifndef GAP_GROUPS
#define GAP_GROUPS 8
#endif
#ifndef GAP_STEPS
#define GAP_STEPS 6
#endif
#ifndef GAP_LAYER_MAX
#define GAP_LAYER_MAX 1000000
#endif
#ifndef GAP_NETS
#define GAP_NETS 10        /* open names of the usual report that get their nearest places (ask for any other with --net) */
#endif
#ifndef GAP_SRC_MAX
#define GAP_SRC_MAX 50000
#endif
typedef struct { int mode; Follow *f; const u64 *roots; u64 nroot; u32 top; } GapCtx;     /* mode 0: the groups are those of f; 1: those of the whole layout (roots, sorted) */
static u32 gap_group(const GapCtx *c, u64 id) {       /* 0 = not of this net, else the number of its group */
    if (!c->mode) return fset_get(c->f, id);
    u64 r = canon(c->top, id), lo = 0, hi = c->nroot; while (lo < hi) { u64 mid = (lo + hi) / 2; if (c->roots[mid] < r) lo = mid + 1; else hi = mid; }
    return lo < c->nroot && c->roots[lo] == r ? (u32)lo + 1 : 0;
}
static void buf_add(char **b, u64 *nb, u64 *cb, const char *t, int n) {
    if (*nb + (u64)n + 1 > *cb) { *cb = (*nb + (u64)n + 1) * 2; *b = xrealloc(*b, *cb); }
    memcpy(*b + *nb, t, (size_t)n); *nb += (u64)n; (*b)[*nb] = 0;
}
static void res_printf(NetRes *r, const char *fmt, ...) {
    char tmp[512], *big = NULL; va_list ap; va_start(ap, fmt); int n = vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof tmp) { big = xmalloc((size_t)n + 1); va_start(ap, fmt); vsnprintf(big, (size_t)n + 1, fmt, ap); va_end(ap); }      /* a long name: the line is kept whole */
    buf_add(&r->gap, &r->ngap, &r->cgap, big ? big : tmp, n); free(big);
}
/* ---- --report FILE: the findings once more for a program to read (nets.py draws them) ----
   One record per line, fields separated by tabs, the kind of record first. The records of a finding follow each other in the order
   of the printed report. A "view" is a window around a place with the shapes found in it (of a shape cut into pieces, the pieces that reach into it): r = a rectangle, p = a piece with four
   corners (a slanted shape is cut into such pieces; a triangle repeats a corner); each carries the number of its layer (the order of
   the "layer" records) and the group of the net it belongs to (0 = not of this net). The shapes of the net come first; at most
   VIEW_MAX shapes are written per view ("viewend" says how many of how many) and at most VIEW_TOTAL views per run ("noview" after). */
#ifndef VIEW_MAX
#define VIEW_MAX 3000
#endif
#ifndef VIEW_TOTAL
#define VIEW_TOTAL 400
#endif
static FILE *g_rep; static u64 g_nview, g_view_cap = VIEW_TOTAL;
static void piece_box(const i64 *q, i64 *o);
static void rep_printf(NetRes *r, const char *fmt, ...) {
    if (!g_rep) return;
    char tmp[512], *big = NULL; va_list ap; va_start(ap, fmt); int n = vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof tmp) { big = xmalloc((size_t)n + 1); va_start(ap, fmt); vsnprintf(big, (size_t)n + 1, fmt, ap); va_end(ap); }
    buf_add(&r->rep, &r->nrep, &r->crep, big ? big : tmp, n); free(big);
}
static void rep_piece(NetRes *r, const char *kind, int lay, u32 g, const i64 *q) {
    rep_printf(r, "%s\t%d\t%u\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld\n", kind, lay, g, (long long)q[0], (long long)q[1], (long long)q[2], (long long)q[3], (long long)q[4], (long long)q[5], (long long)q[6], (long long)q[7]);
}
static void rep_view(const GapCtx *c, Th *th, NetRes *r, const i64 *win) {
    if (!g_rep) return;
    if (g_nview >= g_view_cap) { rep_printf(r, "noview\t%llu\n", (unsigned long long)g_view_cap); return; }
    g_nview++; u64 total = 0, shown = 0;
    rep_printf(r, "view\t%lld\t%lld\t%lld\t%lld\n", (long long)win[0], (long long)win[1], (long long)win[2], (long long)win[3]);
    for (int pass = 0; pass < 2; pass++) for (int l = 0; l < g_nlay; l++) {       /* the shapes of the net first: the picture is about them */
        Walk w; memset(&w, 0, sizeof w); w.th = th; w.lay = l; w.mode = 0; w.out = &th->la; th->la.n = 0; th->la.npc = 0; walk_cell(&w, c->top, win);
        for (u64 z = 0; z < th->la.n; z++) {
            const Leaf *lf = &th->la.v[z]; u32 g = gap_group(c, lf->id); if ((g != 0) != (pass == 0)) continue;
            total++; if (shown >= (u64)VIEW_MAX) continue; shown++;
            if (!lf->np) rep_printf(r, "r\t%d\t%u\t%lld\t%lld\t%lld\t%lld\n", l, g, (long long)lf->b[0], (long long)lf->b[1], (long long)lf->b[2], (long long)lf->b[3]);
            else for (u32 j = 0; j < lf->np; j++) { i64 pb[4]; piece_box(th->la.pc + 8 * (lf->p0 + j), pb); if (pb[0] <= win[2] && pb[2] >= win[0] && pb[1] <= win[3] && pb[3] >= win[1]) rep_piece(r, "p", l, g, th->la.pc + 8 * (lf->p0 + j)); }
        }
    }
    rep_printf(r, "viewend\t%llu\t%llu\n", (unsigned long long)shown, (unsigned long long)total);
}
static void win_around(i64 *w, const i64 *a, const i64 *b, i64 pad) {
    w[0] = (a[0] < b[0] ? a[0] : b[0]) - pad; w[1] = (a[1] < b[1] ? a[1] : b[1]) - pad; w[2] = (a[0] > b[0] ? a[0] : b[0]) + pad; w[3] = (a[1] > b[1] ? a[1] : b[1]) + pad;
}
static void piece_box(const i64 *q, i64 *o) {
    o[0] = o[2] = q[0]; o[1] = o[3] = q[1];
    for (int k = 1; k < 4; k++) { i64 x = q[2 * k], y = q[2 * k + 1]; if (x < o[0]) o[0] = x; if (x > o[2]) o[2] = x; if (y < o[1]) o[1] = y; if (y > o[3]) o[3] = y; }
}
/* how far two boxes are apart across (d[0]) and up (d[1]), 0 where their spans meet, and the point of each that is nearest to the other */
static void box_apart(const i64 *a, const i64 *b, i64 *d, i64 *pa, i64 *pb) {
    for (int k = 0; k < 2; k++) {
        i64 a0 = a[k], a1 = a[k + 2], b0 = b[k], b1 = b[k + 2];
        if (a1 < b0) { d[k] = b0 - a1; pa[k] = a1; pb[k] = b0; }
        else if (b1 < a0) { d[k] = a0 - b1; pa[k] = a0; pb[k] = b1; }
        else { i64 lo = a0 > b0 ? a0 : b0, hi = a1 < b1 ? a1 : b1; d[k] = 0; pa[k] = pb[k] = lo + (hi - lo) / 2; }
    }
}
typedef struct { int found, boxed; i64 d[2], pa[2], pb[2]; } Near;      /* boxed: one of the two pieces is slanted and was measured by its box */
static int piece_is_box(const i64 *q, const i64 *o) {       /* its corners are the four corners of its box */
    int seen = 0; for (int k = 0; k < 4; k++) { i64 x = q[2 * k], y = q[2 * k + 1]; if ((x != o[0] && x != o[2]) || (y != o[1] && y != o[3])) return 0; seen |= 1 << ((x == o[2]) + 2 * (y == o[3])); }
    return seen == 15 || o[0] == o[2] || o[1] == o[3];
}
static inline i64 near_far(const i64 *d) { return d[0] > d[1] ? d[0] : d[1]; }
/* the shapes src (all on metal m, of group g, pieces in pc) against the other groups of the net on the same metal. found: 1 a nearest place, 0 none within *reach */
static void gap_layer(const GapCtx *c, Th *th, const FShape *src, u64 nsrc, const i64 *pc, u32 g, int m, Near *best, i64 *reach) {
    i64 wire = 1;
    for (u64 h = 0; h < nsrc; h++) { const FShape *s = &src[h]; i64 w = s->b[2] - s->b[0] < s->b[3] - s->b[1] ? s->b[2] - s->b[0] : s->b[3] - s->b[1]; if (w > wire) wire = w; }
    best->found = 0; *reach = 0;
    i64 d = wire;
    for (int step = 0; step <= GAP_STEPS; step++) {
        for (u64 h = 0; h < nsrc; h++) {
            const FShape *s = &src[h];
            i64 win[4] = {s->b[0] - d, s->b[1] - d, s->b[2] + d, s->b[3] + d};
            Walk w; memset(&w, 0, sizeof w); w.th = th; w.lay = m; w.mode = 0; w.out = &th->la; th->la.n = 0; th->la.npc = 0; walk_cell(&w, c->top, win);
            for (u64 z = 0; z < th->la.n; z++) {
                const Leaf *l = &th->la.v[z]; u32 og = gap_group(c, l->id); if (!og || og == g) continue;
                u32 na = s->np ? s->np : 1, nb = l->np ? l->np : 1;
                for (u32 i = 0; i < na; i++) for (u32 j = 0; j < nb; j++) {
                    i64 ba[4], bb[4], dd[2], pa[2], pb[2]; int boxed = 0;
                    if (s->np) { piece_box(pc + 8 * (s->p0 + i), ba); boxed |= !piece_is_box(pc + 8 * (s->p0 + i), ba); } else memcpy(ba, s->b, 32);
                    if (l->np) { piece_box(th->la.pc + 8 * (l->p0 + j), bb); boxed |= !piece_is_box(th->la.pc + 8 * (l->p0 + j), bb); } else memcpy(bb, l->b, 32);
                    box_apart(ba, bb, dd, pa, pb);
                    if (!best->found || near_far(dd) < near_far(best->d) || (near_far(dd) == near_far(best->d) && dd[0] + dd[1] < best->d[0] + best->d[1])) { best->found = 1; best->boxed = boxed; memcpy(best->d, dd, 16); memcpy(best->pa, pa, 16); memcpy(best->pb, pb, 16); }
                }
            }
        }
        *reach = d;
        if (best->found && near_far(best->d) <= d) return;      /* everything within d of the group was seen: nothing is nearer */
        if (d > COORD_MAX / 4) break;
        d *= 2;
    }
    best->found = 0;
}
/* how many separate places a list of rectangles (4 numbers each) covers: rectangles that overlap or touch are one place. at = the middle of the first one */
static int cmp_rect(const void *a, const void *b) { const i64 *x = a, *y = b; for (int k = 0; k < 4; k++) if (x[k] != y[k]) return x[k] < y[k] ? -1 : 1; return 0; }
static u64 rect_places(i64 *r, u64 n, i64 *at) {
    if (!n) return 0;
    qsort(r, n, 32, cmp_rect); at[0] = r[0] + (r[2] - r[0]) / 2; at[1] = r[1] + (r[3] - r[1]) / 2;
    u64 *par = xmalloc(8 * n), places = n; for (u64 k = 0; k < n; k++) par[k] = k;
    for (u64 i = 0; i < n; i++) for (u64 j = i + 1; j < n && r[4 * j] <= r[4 * i + 2]; j++) {
        if (r[4 * j + 1] > r[4 * i + 3] || r[4 * i + 1] > r[4 * j + 3]) continue;
        u64 a = i, b = j; while (par[a] != a) a = par[a] = par[par[a]]; while (par[b] != b) b = par[b] = par[par[b]];
        if (a != b) { par[a] = b; places--; }
    }
    free(par); return places;
}
/* the shapes src (all on metal m, of group g) that lie over or under another group of the net on metal other: no via joins them there.
   Counted as places: where several shapes are stacked on the same spot, that is one place to look at. */
static void gap_via(const GapCtx *c, Th *th, const FShape *src, u64 nsrc, const i64 *pc, u32 g, int other, u64 *cnt, i64 *at) {
    i64 *r = NULL; u64 nr = 0, cr = 0;
    for (u64 h = 0; h < nsrc; h++) {
        const FShape *s = &src[h];
        Walk w; memset(&w, 0, sizeof w); w.th = th; w.lay = other; w.mode = 0; w.out = &th->la; th->la.n = 0; th->la.npc = 0; walk_cell(&w, c->top, s->b);
        for (u64 z = 0; z < th->la.n; z++) {
            const Leaf *l = &th->la.v[z]; u32 og = gap_group(c, l->id); if (!og || og == g) continue;
            u32 na = s->np ? s->np : 1, nb = l->np ? l->np : 1;
            for (u32 i = 0; i < na; i++) for (u32 j = 0; j < nb; j++) {
                i64 ba[4], bb[4];
                if (s->np) piece_box(pc + 8 * (s->p0 + i), ba); else memcpy(ba, s->b, 32);
                if (l->np) piece_box(th->la.pc + 8 * (l->p0 + j), bb); else memcpy(bb, l->b, 32);
                i64 x0 = ba[0] > bb[0] ? ba[0] : bb[0], y0 = ba[1] > bb[1] ? ba[1] : bb[1], x1 = ba[2] < bb[2] ? ba[2] : bb[2], y1 = ba[3] < bb[3] ? ba[3] : bb[3];
                if (x0 < x1 && y0 < y1) { if (nr == cr) { cr = cr ? cr * 2 : 64; r = xrealloc(r, 32 * cr); } i64 *o = r + 4 * nr++; o[0] = x0; o[1] = y0; o[2] = x1; o[3] = y1; }
            }
        }
    }
    *cnt = rect_places(r, nr, at); free(r);
}
/* the metals from the top one down: a metal is above the metals its vias go down to; metals no via orders keep the order they were given in */
static int metals_top_down(int *ord) {
    int lev[MAXSHL], n = 0; memset(lev, 0, sizeof lev);
    for (int pass = 0; pass < g_nlay; pass++) for (int v = 0; v < g_nlay; v++) if (g_lay[v].isvia && lev[g_lay[v].hi] < lev[g_lay[v].lo] + 1) lev[g_lay[v].hi] = lev[g_lay[v].lo] + 1;
    for (int m = 0; m < g_nlay; m++) if (!g_lay[m].isvia) ord[n++] = m;
    for (int i = 1; i < n; i++) { int x = ord[i], j = i; while (j > 0 && (lev[ord[j - 1]] < lev[x] || (lev[ord[j - 1]] == lev[x] && ord[j - 1] < x))) { ord[j] = ord[j - 1]; j--; } ord[j] = x; }
    return n;
}
/* every shape of the net on metal m, from one walk over the whole layer (only when the whole layout was worked out: the groups are known for every shape) */
static void gap_fetch_layer(const GapCtx *c, Th *th, int m, Follow *lf) {
    if (!g_anyhas[c->top]) return;
    Walk w; memset(&w, 0, sizeof w); w.th = th; w.lay = m; w.mode = 0; w.out = &th->la; th->la.n = 0; th->la.npc = 0; walk_cell(&w, c->top, g_any + 4 * (u64)c->top);
    for (u64 z = 0; z < th->la.n; z++) { const Leaf *l = &th->la.v[z]; u32 og = gap_group(c, l->id); if (og && !fset_get(lf, l->id)) follow_add(lf, l, th->la.pc, m, og); }
}
static void gap_report(const GapCtx *c, Th *th, NetRes *r) {
    Follow *f = c->f; if (f->ng < 1 || r->groups < 2) return;
    int ord[MAXSHL], nord = metals_top_down(ord); u64 largest = 0, done = 0; int all = f->ng == r->groups;
    for (u64 k = 0; k < f->ng; k++) { const u64 *gr = f->gs + 4 * k; if (gr[2]) all = 0; if (gr[1] - gr[0] > f->gs[4 * largest + 1] - f->gs[4 * largest]) largest = k; }
    Follow *lay = xcalloc(MAXSHL, sizeof(Follow)); u8 *layhas = xcalloc(MAXSHL, 1); FShape *src = NULL; u64 csrc = 0;
    for (u64 k = 0; k < f->ng && done < (u64)GAP_GROUPS; k++) {
        const u64 *gr = f->gs + 4 * k; u32 g = (u32)gr[3]; int part = gr[2] != 0;
        if (all && k == largest) continue;            /* every group is known in full: the largest one is what the others are measured against */
        done++;
        const FShape *s0 = &f->q[gr[0]]; u64 ns = gr[1] - gr[0];
        if (part) res_printf(r, "  group of more than %llu shapes", (unsigned long long)GAP_MAX); else res_printf(r, "  group of %llu shape%s", (unsigned long long)ns, ns == 1 ? "" : "s");
        res_printf(r, " (one on %s at (%lld, %lld)); nearest other group of %s on each layer, top layer first:\n", g_lay[s0->lay].name,
                   (long long)(s0->b[0] + (s0->b[2] - s0->b[0]) / 2), (long long)(s0->b[1] + (s0->b[3] - s0->b[1]) / 2), r->name);
        rep_printf(r, "group\t%s\t%llu\t%s\t%lld\t%lld\t%u\n", part ? "more" : "all", (unsigned long long)(part ? (u64)GAP_MAX : ns), g_lay[s0->lay].name,
                   (long long)(s0->b[0] + (s0->b[2] - s0->b[0]) / 2), (long long)(s0->b[1] + (s0->b[3] - s0->b[1]) / 2), g);
        int lines = 0;
        for (int i = 0; i < nord; i++) {
            int m = ord[i]; u64 nsrc = 0; const i64 *pc = f->pc;
            if (part) {       /* the shapes of this group on m, out of the shapes of the net on the whole layer */
                u64 nl = g_flat[(u64)c->top * g_nlay + m];
                if (nl > (u64)GAP_LAYER_MAX) { lines++; res_printf(r, "    %s: not searched (%llu shapes on this layer; a group this large is searched on layers of at most %llu)\n", g_lay[m].name, (unsigned long long)nl, (unsigned long long)GAP_LAYER_MAX); rep_printf(r, "skip\t%s\tlayer\t%llu\n", g_lay[m].name, (unsigned long long)nl); continue; }
                if (!layhas[m]) { gap_fetch_layer(c, th, m, &lay[m]); layhas[m] = 1; }
                if (lay[m].nq > csrc) { csrc = lay[m].nq * 2; src = xrealloc(src, sizeof(FShape) * csrc); }
                for (u64 h = 0; h < lay[m].nq; h++) if (fset_get(&lay[m], lay[m].q[h].id) == g) src[nsrc++] = lay[m].q[h];
                pc = lay[m].pc;
            } else {
                if (ns > csrc) { csrc = ns * 2; src = xrealloc(src, sizeof(FShape) * csrc); }
                for (u64 h = gr[0]; h < gr[1]; h++) if (f->q[h].lay == m) src[nsrc++] = f->q[h];
            }
            if (!nsrc) continue;
            if (nsrc > (u64)GAP_SRC_MAX) { lines++; res_printf(r, "    %s: not searched (%llu shapes of the group on this layer, more than %llu)\n", g_lay[m].name, (unsigned long long)nsrc, (unsigned long long)GAP_SRC_MAX); rep_printf(r, "skip\t%s\tgroup\t%llu\n", g_lay[m].name, (unsigned long long)nsrc); continue; }
            Near nr; memset(&nr, 0, sizeof nr); i64 reach, wire = 1, win[4]; gap_layer(c, th, src, nsrc, pc, g, m, &nr, &reach); lines++;
            for (u64 h = 0; h < nsrc; h++) { i64 w = src[h].b[2] - src[h].b[0] < src[h].b[3] - src[h].b[1] ? src[h].b[2] - src[h].b[0] : src[h].b[3] - src[h].b[1]; if (w > wire) wire = w; }
            if (nr.found && !nr.d[0] && !nr.d[1]) {
                res_printf(r, nr.boxed ? "    %s: the boxes of slanted pieces of this and another group meet (the metal itself may be apart), at (%lld, %lld)\n" : "    %s: touches another group in one point only, at (%lld, %lld)\n", g_lay[m].name, (long long)nr.pa[0], (long long)nr.pa[1]);
                rep_printf(r, "touch\t%s\t%lld\t%lld\t%d\n", g_lay[m].name, (long long)nr.pa[0], (long long)nr.pa[1], nr.boxed); win_around(win, nr.pa, nr.pa, wire + wire / 2 + 1); rep_view(c, th, r, win);
            } else if (nr.found) {
                res_printf(r, "    %s: gap of ", g_lay[m].name);
                if (nr.d[0]) res_printf(r, "%lld across", (long long)nr.d[0]);
                if (nr.d[0] && nr.d[1]) res_printf(r, " and ");
                if (nr.d[1]) res_printf(r, "%lld up", (long long)nr.d[1]);
                res_printf(r, ", between (%lld, %lld) and (%lld, %lld)%s\n", (long long)nr.pa[0], (long long)nr.pa[1], (long long)nr.pb[0], (long long)nr.pb[1], nr.boxed ? " (a slanted piece measured by its box)" : "");
                rep_printf(r, "gap\t%s\t%lld\t%lld\t%lld\t%lld\t%lld\t%lld\t%d\n", g_lay[m].name, (long long)nr.d[0], (long long)nr.d[1], (long long)nr.pa[0], (long long)nr.pa[1], (long long)nr.pb[0], (long long)nr.pb[1], nr.boxed);
                win_around(win, nr.pa, nr.pb, (near_far(nr.d) / 2 > wire ? near_far(nr.d) / 2 : wire) + 1); rep_view(c, th, r, win);
            } else { res_printf(r, "    %s: no other group within %lld\n", g_lay[m].name, (long long)reach); rep_printf(r, "nogap\t%s\t%lld\n", g_lay[m].name, (long long)reach); }
            for (int up = 0; up < 2; up++) for (int v = 0; v < g_nlay; v++) {       /* first the metal above, then the metal below */
                if (!g_lay[v].isvia || (up ? g_lay[v].lo : g_lay[v].hi) != m) continue;
                int other = up ? g_lay[v].hi : g_lay[v].lo; u64 cnt; i64 at[2]; gap_via(c, th, src, nsrc, pc, g, other, &cnt, at);
                if (cnt) {
                    lines++; res_printf(r, "    %s %s %s of another group, no %s between: %llu place%s, first at (%lld, %lld)\n", g_lay[m].name, up ? "under" : "over", g_lay[other].name, g_lay[v].name, (unsigned long long)cnt, cnt == 1 ? "" : "s", (long long)at[0], (long long)at[1]);
                    rep_printf(r, "novia\t%s\t%s\t%s\t%s\t%llu\t%lld\t%lld\n", g_lay[m].name, up ? "under" : "over", g_lay[other].name, g_lay[v].name, (unsigned long long)cnt, (long long)at[0], (long long)at[1]);
                    win_around(win, at, at, wire + wire / 2 + 1); rep_view(c, th, r, win);
                }
            }
        }
        if (!lines) res_printf(r, "    (nothing to report)\n");
    }
    u64 left = r->groups - (all ? 1 : 0) - done;
    if (left) { res_printf(r, "  %llu more group%s of %s not searched from (at most %d are)\n", (unsigned long long)left, left == 1 ? "" : "s", r->name, GAP_GROUPS); rep_printf(r, "moregroups\t%llu\n", (unsigned long long)left); }
    for (int m = 0; m < MAXSHL; m++) { free(lay[m].key); free(lay[m].grp); free(lay[m].q); free(lay[m].pc); }
    free(lay); free(layhas); free(src);
}

/* ---- a short: the way from one name to the other ----
   Which shape is the wrong one cannot be read from the layout: every shape on the way is drawn metal. What can be told is where to look.
   The shapes of a group were reached one from another, starting at the first label of the asked name: each remembers the shape it was
   reached from, so every shape has a way back to that label. The labels of the asked name span a part of the group that surely is its
   own metal (the ways from each of them back to the first one); the labels of the other name do the same around the place where their
   ways meet. The chain printed runs from the asked name's part to that meeting place: the join is on it. With one label each it is
   simply the whole way between the two labels. (A net joined in several places has several such chains: one is shown.) */
#ifndef SHORT_LIST
#define SHORT_LIST 12
#endif
#ifndef SHORT_LABELS
#define SHORT_LABELS 40       /* labels listed under one SHORT of the usual report */
#endif
#ifndef SHORT_NAMES
#define SHORT_NAMES 8
#endif
typedef struct { const char *name; u64 qi; u64 lab; } OLab;      /* a label of another name on shape q[qi] of the net */
static void short_trace(Follow *f, Th *th, u32 top, const Label *lb, NetRes *r, const u64 *aqi, const u64 *alab, u64 na, const OLab *ol, u64 nol) {
    u8 *ina = xcalloc(f->nq ? f->nq : 1, 1); u32 *cnt = xcalloc(f->nq ? f->nq : 1, 4); u64 *mine = xmalloc(8 * (nol ? nol : 1)), *chain = NULL, cchain = 0;
    for (u64 z = 0; z < r->nother && z < (u64)SHORT_NAMES; z++) {
        const char *o = r->other[z]; u64 first = NOKEY;
        for (u64 k = 0; k < nol; k++) if (!strcmp(ol[k].name, o)) { first = k; break; }
        if (first == NOKEY) continue;
        u32 g = fset_get(f, f->q[ol[first].qi].id); const u64 *gr = NULL; for (u64 k = 0; k < f->ng; k++) if ((u32)f->gs[4 * k + 3] == g) gr = f->gs + 4 * k;
        if (!gr) continue;
        u64 root = gr[0], seedlab = NOKEY, nm = 0;
        for (u64 k = 0; k < na; k++) if (aqi[k] >= gr[0] && aqi[k] < gr[1]) { if (aqi[k] == root && seedlab == NOKEY) seedlab = alab[k]; for (u64 v = aqi[k]; v != NOKEY && !ina[v]; v = f->q[v].par) ina[v] = 1; }
        for (u64 k = 0; k < nol; k++) if (!strcmp(ol[k].name, o) && ol[k].qi >= gr[0] && ol[k].qi < gr[1]) { u64 d; for (d = 0; d < nm; d++) if (mine[d] == ol[k].qi) break; if (d == nm) mine[nm++] = ol[k].qi; }
        for (u64 k = 0; k < nm; k++) for (u64 v = mine[k]; v != NOKEY; v = f->q[v].par) cnt[v]++;
        u64 meet = mine[0]; while (cnt[meet] < nm) meet = f->q[meet].par;          /* where the ways of the other name's labels come together */
        u64 n = 0; for (u64 v = meet;; v = f->q[v].par) { if (n == cchain) { cchain = cchain ? cchain * 2 : 64; chain = xrealloc(chain, 8 * cchain); } chain[n++] = v; if (ina[v]) break; }
        const Label *la = seedlab == NOKEY ? NULL : &lb[seedlab], *lo = &lb[ol[first].lab];
        res_printf(r, "  short with %s:", o);
        if (la) res_printf(r, " %s is labelled on %s at (%lld, %lld),", r->name, g_lay[la->metal].name, (long long)la->x, (long long)la->y);
        res_printf(r, " %s on %s at (%lld, %lld); the join is on this chain of %llu shape%s, %s side first\n", o, g_lay[lo->metal].name, (long long)lo->x, (long long)lo->y, (unsigned long long)n, n == 1 ? "" : "s", r->name);
        if (g_rep) {
            if (la) rep_printf(r, "shortwith\t%s\t%s\t%lld\t%lld\t%s\t%lld\t%lld\t%llu\n", o, g_lay[la->metal].name, (long long)la->x, (long long)la->y, g_lay[lo->metal].name, (long long)lo->x, (long long)lo->y, (unsigned long long)n);
            else rep_printf(r, "shortwith\t%s\t-\t0\t0\t%s\t%lld\t%lld\t%llu\n", o, g_lay[lo->metal].name, (long long)lo->x, (long long)lo->y, (unsigned long long)n);
            i64 win[4] = {0, 0, 0, 0}; u64 put = 0;
            for (u64 k = n; k-- > 0; put++) {
                const FShape *q = &f->q[chain[k]];
                if (put == 0) memcpy(win, q->b, 32); else { if (q->b[0] < win[0]) win[0] = q->b[0]; if (q->b[1] < win[1]) win[1] = q->b[1]; if (q->b[2] > win[2]) win[2] = q->b[2]; if (q->b[3] > win[3]) win[3] = q->b[3]; }
                if (put >= 500) continue;
                rep_printf(r, "chain\t%d\t%lld\t%lld\t%lld\t%lld\n", q->lay, (long long)q->b[0], (long long)q->b[1], (long long)q->b[2], (long long)q->b[3]);
                for (u32 j = 0; j < q->np; j++) rep_piece(r, "cp", q->lay, 0, f->pc + 8 * (q->p0 + j));
            }
            if (n > 500) rep_printf(r, "chainmore\t%llu\n", (unsigned long long)(n - 500));
            for (int e = 0; e < 2; e++) { const Label *l = e ? lo : la; if (!l) continue; if (l->x < win[0]) win[0] = l->x; if (l->x > win[2]) win[2] = l->x; if (l->y < win[1]) win[1] = l->y; if (l->y > win[3]) win[3] = l->y; }
            i64 side = win[2] - win[0] > win[3] - win[1] ? win[2] - win[0] : win[3] - win[1], pad = side / 10 + 1;
            win[0] -= pad; win[1] -= pad; win[2] += pad; win[3] += pad;
            GapCtx vc = {0, f, NULL, 0, top}; rep_view(&vc, th, r, win);
        }
        for (u64 k = n; k-- > 0;) {
            u64 pos = n - 1 - k;
            if (n > (u64)SHORT_LIST && pos == (u64)SHORT_LIST / 2) { res_printf(r, "    ... %llu more ...\n", (unsigned long long)(n - (u64)SHORT_LIST)); k = (u64)SHORT_LIST / 2; continue; }
            const FShape *q = &f->q[chain[k]];
            res_printf(r, "    %s (%lld, %lld)-(%lld, %lld)\n", g_lay[q->lay].name, (long long)q->b[0], (long long)q->b[1], (long long)q->b[2], (long long)q->b[3]);
        }
        if (n == 1) res_printf(r, "    (this one shape carries labels of both names, or sits where their metal is one and the same: look at it first; it cannot be narrowed down further)\n");
        for (u64 k = 0; k < nm; k++) for (u64 v = mine[k]; v != NOKEY; v = f->q[v].par) cnt[v] = 0;
        for (u64 k = 0; k < na; k++) if (aqi[k] >= gr[0] && aqi[k] < gr[1]) for (u64 v = aqi[k]; v != NOKEY && ina[v]; v = f->q[v].par) ina[v] = 0;
    }
    free(ina); free(cnt); free(mine); free(chain);
}
typedef struct { u64 id, qi; } IdQ;
static int cmp_idq(const void *a, const void *b) { u64 x = ((const IdQ *)a)->id, y = ((const IdQ *)b)->id; return x < y ? -1 : x > y; }
static u64 idq_find(const IdQ *t, u64 n, u64 id) { u64 lo = 0, hi = n; while (lo < hi) { u64 mid = (lo + hi) / 2; if (t[mid].id < id) lo = mid + 1; else hi = mid; } return lo < n && t[lo].id == id ? t[lo].qi : NOKEY; }

/* 1 = answered; 0 = the net is too large to follow */
static int follow_net(Label *lb, u64 nlb, u32 top, NetRes *r, u64 *nshape) {
    Follow f; memset(&f, 0, sizeof f); Th *th = &g_th[0]; int ok = 1;
    u64 *aid = NULL, *alab = NULL, na = 0, ca = 0; OLab *ol = NULL; u64 nol = 0, col = 0, *oid = NULL;
    for (u64 k = 0; k < nlb && ok; k++) {
        if (strcmp(lb[k].name, r->name)) continue;
        r->nlabel++; u64 id = point_id(th, top, lb[k].metal, lb[k].x, lb[k].y);
        if (r->nlabel <= 200) rep_printf(r, "label\t%s\t%s\t%lld\t%lld\t%d\n", lb[k].name, g_lay[lb[k].metal].name, (long long)lb[k].x, (long long)lb[k].y, id != NOKEY);
        if (id == NOKEY) { r->nfloat++; continue; }
        if (na == ca) { ca = ca ? ca * 2 : 16; aid = xrealloc(aid, 8 * ca); alab = xrealloc(alab, 8 * ca); } aid[na] = id; alab[na++] = k;
        if (fset_get(&f, id)) continue;
        /* a new group: fetch the shape itself (box and pieces), then everything joined to it */
        r->groups++; u64 from = follow_seed(&f, th, top, &lb[k], id, (u32)r->groups);
        ok = follow_flood(&f, th, top, from, (u32)r->groups, g_follow_max); grp_note(&f, from, !ok, (u32)r->groups);
    }
    /* other names on the shapes of this net: the labels inside the box of each reached metal shape; such a label belongs to the net
       when the shape it names (the same rule as everywhere: point_id) is one of the reached shapes */
    if (ok) for (u64 h = 0; h < f.nq; h++) {
        const FShape *s = &f.q[h]; const LGrid *g = &g_lg[s->lay]; if (g_lay[s->lay].isvia || !g->off) continue;
        i64 x1 = g->x0 + (i64)g->gnx * g->tile - 1, y1 = g->y0 + (i64)g->gny * g->tile - 1;
        if (s->b[2] < g->x0 || s->b[0] > x1 || s->b[3] < g->y0 || s->b[1] > y1) continue;
        u64 cx0 = (u64)(((s->b[0] < g->x0 ? g->x0 : s->b[0]) - g->x0) / g->tile), cx1 = (u64)(((s->b[2] > x1 ? x1 : s->b[2]) - g->x0) / g->tile);
        u64 cy0 = (u64)(((s->b[1] < g->y0 ? g->y0 : s->b[1]) - g->y0) / g->tile), cy1 = (u64)(((s->b[3] > y1 ? y1 : s->b[3]) - g->y0) / g->tile);
        for (u64 cy = cy0; cy <= cy1; cy++) for (u64 e = g->off[cy * g->gnx + cx0]; e < g->off[cy * g->gnx + cx1 + 1]; e++) {
            const Label *l = &lb[g->ent[e]];
            if (l->x < s->b[0] || l->x > s->b[2] || l->y < s->b[1] || l->y > s->b[3] || !strcmp(l->name, r->name)) continue;
            u64 id = point_id(th, top, l->metal, l->x, l->y); if (id == NOKEY || !fset_get(&f, id)) continue;
            res_other(r, l->name);
            if (nol == col) { col = col ? col * 2 : 16; ol = xrealloc(ol, sizeof(OLab) * col); oid = xrealloc(oid, 8 * col); } ol[nol].name = l->name; ol[nol].lab = g->ent[e]; oid[nol++] = id;
        }
    }
    res_tidy(r);
    if (ok && r->nother) {       /* the way from this name to each of the others */
        IdQ *t = xmalloc(sizeof(IdQ) * (f.nq ? f.nq : 1)); for (u64 h = 0; h < f.nq; h++) { t[h].id = f.q[h].id; t[h].qi = h; }
        qsort(t, f.nq, sizeof(IdQ), cmp_idq);
        for (u64 k = 0; k < na; k++) aid[k] = idq_find(t, f.nq, aid[k]);
        for (u64 k = 0; k < nol; k++) ol[k].qi = idq_find(t, f.nq, oid[k]);
        free(t); short_trace(&f, th, top, lb, r, aid, alab, na, ol, nol);
    }
    if (ok && r->groups > 1) { GapCtx c = {0, &f, NULL, 0, top}; gap_report(&c, th, r); }
    *nshape += f.nq; free(f.key); free(f.grp); free(f.q); free(f.pc); free(f.gs); free(aid); free(alab); free(ol); free(oid);
    return ok;
}
/* the same answer from the groups of the whole layout (lb[].root and lb[].hit are set) */
static int cmp_u64(const void *a, const void *b) { u64 x = *(const u64 *)a, y = *(const u64 *)b; return x < y ? -1 : x > y; }
static void filter_net(const Label *lb, u64 nlb, NetRes *r, u32 top) {
    u64 *roots = NULL, nr = 0, cr = 0;
    for (u64 k = 0; k < nlb; k++) {
        if (strcmp(lb[k].name, r->name)) continue;
        r->nlabel++; if (r->nlabel <= 200) rep_printf(r, "label\t%s\t%s\t%lld\t%lld\t%d\n", lb[k].name, g_lay[lb[k].metal].name, (long long)lb[k].x, (long long)lb[k].y, lb[k].hit);
        if (!lb[k].hit) { r->nfloat++; continue; }
        if (nr == cr) { cr = cr ? cr * 2 : 16; roots = xrealloc(roots, 8 * cr); } roots[nr++] = lb[k].root;
    }
    u64 m = 0; qsort(roots, nr, 8, cmp_u64); for (u64 k = 0; k < nr; k++) if (!m || roots[k] != roots[m - 1]) roots[m++] = roots[k];
    r->groups = m;
    for (u64 k = 0; k < nlb && m; k++) {
        if (!lb[k].hit || !strcmp(lb[k].name, r->name)) continue;
        u64 lo = 0, hi = m; while (lo < hi) { u64 mid = (lo + hi) / 2; if (roots[mid] < lb[k].root) lo = mid + 1; else hi = mid; }
        if (lo < m && roots[lo] == lb[k].root) res_other(r, lb[k].name);
    }
    if (m > 1) {       /* an open net: fetch the first groups one by one, each up to GAP_MAX shapes */
        Follow f; memset(&f, 0, sizeof f); Th *th = &g_th[0]; u8 *seen = xcalloc(m, 1); u64 tried = 0;
        for (u64 k = 0; k < nlb && tried <= (u64)GAP_GROUPS; k++) {
            if (!lb[k].hit || strcmp(lb[k].name, r->name)) continue;
            u64 lo = 0, hi = m; while (lo < hi) { u64 mid = (lo + hi) / 2; if (roots[mid] < lb[k].root) lo = mid + 1; else hi = mid; }
            if (seen[lo]) continue;
            seen[lo] = 1; tried++;
            u64 id = point_id(th, top, lb[k].metal, lb[k].x, lb[k].y); if (id == NOKEY || fset_get(&f, id)) continue;
            u64 from = follow_seed(&f, th, top, &lb[k], id, (u32)lo + 1);
            int whole = follow_flood(&f, th, top, from, (u32)lo + 1, from + (u64)GAP_MAX); grp_note(&f, from, !whole, (u32)lo + 1);
        }
        GapCtx c = {1, &f, roots, m, top}; gap_report(&c, th, r);
        free(seen); free(f.key); free(f.grp); free(f.q); free(f.pc); free(f.gs);
    }
    free(roots); res_tidy(r);
    for (u64 z = 0; z < r->nother && z < (u64)SHORT_NAMES; z++) { res_printf(r, "  short with %s: the way is not traced (the whole layout was worked out because a net asked for is too large to follow; --follow-max N follows it all the same)\n", r->other[z]); rep_printf(r, "shortwith\t%s\t-\t0\t0\t-\t0\t0\t0\n", r->other[z]); }
}
/* ---- whose finding is it ----
   Every label knows the way down to the cell its text is in. The lowest cell that holds all the labels of a finding is its owner:
   what is wrong was put together there (inside it, or between the cells it places). Written for every finding, also those the
   list leaves out:  own, kind, labels, groups, different texts, owner cell, its depth, the way to it, a label of the finding in
   the coordinates of the owner and of the top cell with its metal; then two labels of one and the same placement of a cell that
   should not be as they are: for a short two different names on this piece of metal (two that differ in more than upper and
   lower case when there are such), for an open the name on two separate pieces: that cell, its depth, the way to it, and each
   of the two with its name and its point in the cell ("-" and zeros when no placement has such two: for a short every name
   comes from another cell, so it may be one net seen from several cells). The highest such placement is taken, and in it the
   labels that come first by their point in the cell, so every placement of the cell gives the same two. Then
   the blocks the labels are in (at most OWN_BLOCKS, "(top)" = above the blocks), then the names (at most OWN_NAMES).
   Blocks are the placements of the first cell, from the top down, below which the labels are in more than one placement (a top
   cell that only wraps one cell is passed through): "blocklevel" says which cell that is, and a "block" record for each of its
   placements gives the box of that block's shapes in top coordinates.
   The first finding of each such two labels (the same cell, points and names; not two names that differ in case only) is followed
   by "two" with the point of the second label in top coordinates and by a view of the shapes around both, at most OWN_VIEWS. */
#ifndef OWN_VIEWS
#define OWN_VIEWS 600
#endif
static u64 *g_ownseen, g_nownseen, g_cownseen, g_ownviews;
static int own_first(u64 h) {       /* 1 = this key was not seen before */
    if (!h) h = 1;
    if (2 * (g_nownseen + 1) > g_cownseen) {
        u64 nc = g_cownseen ? g_cownseen * 2 : 1024, *nt = xcalloc(nc, 8);
        for (u64 k = 0; k < g_cownseen; k++) if (g_ownseen[k]) { u64 i = g_ownseen[k] & (nc - 1); while (nt[i]) i = (i + 1) & (nc - 1); nt[i] = g_ownseen[k]; }
        free(g_ownseen); g_ownseen = nt; g_cownseen = nc;
    }
    u64 i = h & (g_cownseen - 1); while (g_ownseen[i]) { if (g_ownseen[i] == h) return 0; i = (i + 1) & (g_cownseen - 1); }
    g_ownseen[i] = h; g_nownseen++; return 1;
}
static u64 own_mix(u64 h, const void *p, u64 n) { const u8 *b = p; for (u64 k = 0; k < n; k++) { h ^= b[k]; h *= 0x100000001b3ull; } return h; }
/* The same cell with the same two points and names in many placements is one thing to mend. */
#ifndef BLOCK_BOXES
#define BLOCK_BOXES 4000
#endif
static u32 g_bdepth;       /* the level of the blocks: 0 = the placements of the top cell */
#ifndef OWN_BLOCKS
#define OWN_BLOCKS 6
#endif
#ifndef OWN_NAMES
#define OWN_NAMES 8
#endif
static void own_inst(FILE *f, u64 pi, u64 ei) {
    const Place *p = &g_db.pl[pi];
    if (p->name) { for (const char *c = g_db.str + p->name; *c; c++) fputc((unsigned char)*c < 32 ? '?' : *c, f); }
    else fprintf(f, "@%lld,%lld", (long long)p->x, (long long)p->y);       /* no name: where it is placed in its parent, which stays the same from run to run */
    if (p->rep) { const RepRec *r = &g_db.rep[p->rep - 1]; fprintf(f, "[%llu,%llu]", (unsigned long long)(ei % r->nx), (unsigned long long)(ei / r->nx)); }
}
static int cmp_u64v(const void *a, const void *b) { u64 x = *(const u64 *)a, y = *(const u64 *)b; return x < y ? -1 : x > y; }
static const Label *g_ownlb, *g_own_a, *g_own_c; static u64 g_own_h;
static void own_local(const Label *l, i64 *x, i64 *y);
static int cmp_own_inst(const void *a, const void *b) {       /* by placement (the top cell first), then by the point in the cell, then by name: the same in every placement of the cell */
    const Label *x = &g_ownlb[*(const u64 *)a], *y = &g_ownlb[*(const u64 *)b];
    if (x->depth != y->depth) return x->depth < y->depth ? -1 : 1;
    if (x->depth && x->path != y->path) return x->path < y->path ? -1 : 1;
    i64 ax, ay, bx, by; own_local(x, &ax, &ay); own_local(y, &bx, &by);
    if (ax != bx) return ax < bx ? -1 : 1;
    if (ay != by) return ay < by ? -1 : 1;
    int c = strcmp(x->name, y->name); if (c) return c;
    return *(const u64 *)a < *(const u64 *)b ? -1 : *(const u64 *)a > *(const u64 *)b;
}
static void own_local(const Label *l, i64 *x, i64 *y) { if (l->depth && l->txt < g_db.ntxt) { *x = g_db.txt[l->txt].x; *y = g_db.txt[l->txt].y; } else { *x = l->x; *y = l->y; } }
/* lb[0..n): the labels of one finding (all on shapes). names: its names in order, nn of them */
static void own_write(const char *kind, const Label *lb, u64 n, u64 groups, const char **names, u64 nn) {
    if (!g_rep || !n) return;
    u32 depth = lb[0].depth; const u64 *p0 = lb[0].depth ? g_path + lb[0].path : NULL;
    u64 blk[OWN_BLOCKS][2]; int nblk = 0, more = 0;
    u64 *tx = xmalloc(8 * n);
    for (u64 k = 0; k < n; k++) {
        const u64 *pk = lb[k].depth ? g_path + lb[k].path : NULL; u32 d = 0;
        while (d < depth && d < lb[k].depth && pk[2 * d] == p0[2 * d] && pk[2 * d + 1] == p0[2 * d + 1]) d++;
        depth = d; tx[k] = lb[k].txt;
        u64 b0 = lb[k].depth > g_bdepth ? pk[2 * g_bdepth] : NOKEY, b1 = lb[k].depth > g_bdepth ? pk[2 * g_bdepth + 1] : 0; int z;
        for (z = 0; z < nblk; z++) if (blk[z][0] == b0 && blk[z][1] == b1) break;
        if (z == nblk) { if (nblk < OWN_BLOCKS) { blk[nblk][0] = b0; blk[nblk][1] = b1; nblk++; } else more = 1; }
    }
    qsort(tx, n, 8, cmp_u64v); u64 ndist = 0; for (u64 k = 0; k < n; k++) if (!k || tx[k] != tx[k - 1]) ndist++;
    free(tx);
    /* the first label in the coordinates of the owner: from its own cell up through the placements below the owner */
    i64 b[4], o[4]; u32 ocell = (u32)g_db.h->top;
    if (lb[0].txt < g_db.ntxt && lb[0].depth) { const TextRow *t = &g_db.txt[lb[0].txt]; b[0] = b[2] = t->x; b[1] = b[3] = t->y; } else { b[0] = b[2] = lb[0].x; b[1] = b[3] = lb[0].y; }
    for (u32 d = lb[0].depth; d-- > depth;) {
        const Place *p = &g_db.pl[p0[2 * d]]; i128 x = p->x, y = p->y;
        if (p->rep) { const RepRec *r = &g_db.rep[p->rep - 1]; u64 i = p0[2 * d + 1] % r->nx, j = p0[2 * d + 1] / r->nx; x += (i128)i * r->ax + (i128)j * r->bx; y += (i128)i * r->ay + (i128)j * r->by; }
        box_fwd(b, (i64)x, (i64)y, p->ori, o); memcpy(b, o, sizeof b);
    }
    if (depth) ocell = g_db.pl[p0[2 * (depth - 1)]].child;
    fprintf(g_rep, "own\t%s\t%llu\t%llu\t%llu\t%s\t%u\t", kind, (unsigned long long)n, (unsigned long long)groups, (unsigned long long)ndist, g_db.str + g_db.cell[ocell].name, depth);
    if (!depth) fputs("(top)", g_rep); else for (u32 d = 0; d < depth; d++) { if (d) fputc('/', g_rep); own_inst(g_rep, p0[2 * d], p0[2 * d + 1]); }
    fprintf(g_rep, "\t%lld\t%lld\t%lld\t%lld\t%s", (long long)b[0], (long long)b[1], (long long)lb[0].x, (long long)lb[0].y, g_lay[lb[0].metal].name);
    {   /* two labels of one placement that should not be as they are: the highest such placement */
        const Label *la = NULL, *lc = NULL; int isshort = !strcmp(kind, "short");
        u64 *ix = xmalloc(8 * n); for (u64 k = 0; k < n; k++) ix[k] = k;
        g_ownlb = lb; qsort(ix, n, 8, cmp_own_inst);
        for (int pass = 0; pass < (isshort ? 2 : 1) && !la; pass++)        /* a short: first two names that differ in more than case */
            for (u64 s0 = 0; s0 < n && !la;) {
                u64 e = s0 + 1; const Label *x = &lb[ix[s0]];
                while (e < n && lb[ix[e]].depth == x->depth && (!x->depth || lb[ix[e]].path == x->path)) e++;
                for (u64 k = s0 + 1; k < e && !la; k++) {
                    const Label *y = &lb[ix[k]];
                    int differ = isshort ? (pass ? strcmp(x->name, y->name) != 0 : strcasecmp(x->name, y->name) != 0) : x->root != y->root;
                    if (differ) { la = x; lc = y; }
                }
                s0 = e;
            }
        free(ix);
        g_own_a = la; g_own_c = lc;
        if (la) {
            const u64 *pa = la->depth ? g_path + la->path : NULL; i64 ax, ay, cx, cy; own_local(la, &ax, &ay); own_local(lc, &cx, &cy);
            u32 oc = la->depth ? g_db.pl[pa[2 * (la->depth - 1)]].child : (u32)g_db.h->top;
            u64 h = 0xcbf29ce484222325ull; h = own_mix(h, kind, 1); h = own_mix(h, &oc, 4); h = own_mix(h, &ax, 8); h = own_mix(h, &ay, 8); h = own_mix(h, &cx, 8); h = own_mix(h, &cy, 8);
            h = own_mix(h, la->name, strlen(la->name) + 1); h = own_mix(h, lc->name, strlen(lc->name) + 1); g_own_h = h;
            fprintf(g_rep, "\t%s\t%u\t", g_db.str + g_db.cell[la->depth ? g_db.pl[pa[2 * (la->depth - 1)]].child : (u32)g_db.h->top].name, la->depth);
            if (!la->depth) fputs("(top)", g_rep); else for (u32 d = 0; d < la->depth; d++) { if (d) fputc('/', g_rep); own_inst(g_rep, pa[2 * d], pa[2 * d + 1]); }
            fprintf(g_rep, "\t%s\t%lld\t%lld\t%s\t%lld\t%lld\t%lld\t%lld", la->name, (long long)ax, (long long)ay, lc->name, (long long)cx, (long long)cy, (long long)la->x, (long long)la->y);
        } else fputs("\t-\t0\t-\t-\t0\t0\t-\t0\t0\t0\t0", g_rep);
    }
    fprintf(g_rep, "\t%d%s", nblk, more ? "+" : "");
    for (int z = 0; z < nblk; z++) {
        fputc('\t', g_rep);
if (blk[z][0] == NOKEY) fputs("(top)", g_rep); else { own_inst(g_rep, blk[z][0], blk[z][1]); fprintf(g_rep, " (%s)", g_db.str + g_db.cell[g_db.pl[blk[z][0]].child].name); }
    }
    fprintf(g_rep, "\t%llu", (unsigned long long)nn);
    for (u64 z = 0; z < nn && z < (u64)OWN_NAMES; z++) fprintf(g_rep, "\t%s", names[z]);
    fputc('\n', g_rep);
    if (g_own_a && (strcmp(kind, "short") || strcasecmp(g_own_a->name, g_own_c->name)) && own_first(g_own_h)) {      /* the first of its kind: the shapes around the two labels */
        const Label *la = g_own_a, *lc = g_own_c; i64 a[2] = {la->x, la->y}, c2[2] = {lc->x, lc->y}, win[4], dx = a[0] > c2[0] ? a[0] - c2[0] : c2[0] - a[0], dy = a[1] > c2[1] ? a[1] - c2[1] : c2[1] - a[1];
        const i64 *ab = g_any + 4 * (u64)g_db.h->top; i64 side = g_anyhas[g_db.h->top] ? (ab[2] - ab[0] > ab[3] - ab[1] ? ab[2] - ab[0] : ab[3] - ab[1]) : 0, pad = (dx > dy ? dx : dy) / 2;
        if (pad < side / 4000) pad = side / 4000; if (pad < 1) pad = 1;
        win_around(win, a, c2, pad);
        fprintf(g_rep, "two\t%lld\t%lld\t%s\t%s\n", (long long)lc->x, (long long)lc->y, g_lay[la->metal].name, g_lay[lc->metal].name);
        u64 roots[2] = {la->root < lc->root ? la->root : lc->root, la->root < lc->root ? lc->root : la->root}; GapCtx gc = {1, NULL, roots, la->root == lc->root ? 1 : 2, (u32)g_db.h->top};
        NetRes tmp; memset(&tmp, 0, sizeof tmp); u64 keep = g_nview, cap = g_view_cap; g_nview = g_ownviews; g_view_cap = OWN_VIEWS;
        rep_view(&gc, &g_th[0], &tmp, win); g_ownviews = g_nview; g_nview = keep; g_view_cap = cap;
        if (tmp.rep) fputs(tmp.rep, g_rep); free(tmp.rep);
    }
}
/* the first line of every report: the answer, then what the numbers in it are measured in */
static u64 g_nlb_all = 1;       /* how many labels there are in all: with none, nothing is checked and nothing passes */
static const void *g_lbp; static int g_hits_known;
static void verdict(u64 ns, u64 no, u64 nf) {
    if (!g_nlb_all) printf("NOT CHECKED: there are no labels, so nothing can be reported as short or open (see the lines with ! below)\n");
    else printf("%s: %llu short, %llu open, %llu floating label\n", (ns || no) ? "FAIL" : "PASS", (unsigned long long)ns, (unsigned long long)no, (unsigned long long)nf);
    printf("coordinates and distances are in layout units, %g to 1 um\n", g_db.h->unit);
}
static void rep_done(u64 ns, u64 no, u64 nf) {
    if (!g_rep) return;
    if (g_tskip) for (int k = 0; k < g_nskip; k++) { fputs("leftout\t", g_rep); for (const char *c = g_skip[k]; *c; c++) fputc((unsigned char)*c < 32 ? '?' : *c, g_rep); fprintf(g_rep, "\t%llu\t%llu\n", (unsigned long long)g_skiph[k], (unsigned long long)g_skipn[k]); }
    if (!g_nlb_all) fprintf(g_rep, "nolabels\n");
    fprintf(g_rep, "summary\t%llu\t%llu\t%llu\n", (unsigned long long)ns, (unsigned long long)no, (unsigned long long)nf);
    if (fclose(g_rep)) die("the report file could not be written: %s", strerror(errno));
    g_rep = NULL;
}
/* the usual report is printed while it is worked out, but its first line is the answer: what is printed is kept in a file of its own
   until the answer is known */
static int g_hold_fd = -1; static FILE *g_hold;
static void out_hold(void) {
    fflush(stdout); g_hold = tmpfile(); if (!g_hold) return;
    g_hold_fd = dup(1); if (g_hold_fd < 0 || dup2(fileno(g_hold), 1) < 0) { if (g_hold_fd >= 0) close(g_hold_fd); g_hold_fd = -1; fclose(g_hold); g_hold = NULL; }
}
static void out_release(u64 ns, u64 no, u64 nf) {
    fflush(stdout);
    if (g_hold) { dup2(g_hold_fd, 1); close(g_hold_fd); }
    verdict(ns, no, nf);
    if (g_hold) {
        fflush(stdout); char buf[1 << 16]; ssize_t n; int fd = fileno(g_hold);
        if (lseek(fd, 0, SEEK_SET) == 0) while ((n = read(fd, buf, sizeof buf)) > 0) { ssize_t o = 0; while (o < n) { ssize_t w = write(1, buf + o, (size_t)(n - o)); if (w <= 0) die("the report could not be written: %s", strerror(errno)); o += w; } }
        fclose(g_hold); g_hold = NULL;
    }
}
static void remarks(u64 nlb) {
    u64 n_box = 0; for (int k = 0; k < g_jobs; k++) n_box += g_th[k].boxonly;
    if (g_db.h->skipped) printf("! %llu placements with a transform that is not a quarter turn or a mirror were left out when the index was built: what they hold is not checked\n", (unsigned long long)g_db.h->skipped);
    for (int k = 0; k < g_ntl; k++) if (!g_tl[k].found) printf("! no text on layer %llu/%llu%s: --label %llu/%llu=%s names nothing\n", (unsigned long long)g_tl[k].l, (unsigned long long)g_tl[k].t, !g_db.txt ? " (this index holds no text at all)" : g_nskip ? " outside the cells left out with --label-skip" : "", (unsigned long long)g_tl[k].l, (unsigned long long)g_tl[k].t, g_lay[g_tl[k].metal].name);
    if (g_nskip && !g_tskip) printf("! --label-skip changes nothing: it leaves out text of the layout, and none was asked for with --label\n");
    else for (int k = 0; k < g_nskip; k++) {
        if (!g_skiph[k]) printf("! --label-skip %s changes nothing: no text of a --label layer is reached through the %llu cell%s of this name (not placed under the top cell, no such text, or inside another cell left out)\n", g_skip[k], (unsigned long long)g_skipn[k], g_skipn[k] == 1 ? "" : "s");
        else { printf("! --label-skip %s: the text in %llu cell%s and in what %s was not taken as names", g_skip[k], (unsigned long long)g_skiph[k], g_skiph[k] == 1 ? "" : "s", g_skiph[k] == 1 ? "it places" : "they place"); if (g_skipn[k] != g_skiph[k]) printf(" (the name fits %llu cells)", (unsigned long long)g_skipn[k]); printf("\n"); }
    }
    if (!nlb) printf("! no labels: without names nothing can be reported as short or open\n");
    if (g_ntl && g_db.txt) {       /* text of the layout that no --label names */
        u64 seen[64][3]; int ns = 0, more = 0;
        for (u64 k = 0; k < g_db.ntxt; k++) {
            const TextRow *t = &g_db.txt[k]; int z, named = 0;
            for (int j = 0; j < g_ntl; j++) if (g_tl[j].l == t->layer && g_tl[j].t == t->type) named = 1;
            if (named) continue;
            for (z = 0; z < ns; z++) if (seen[z][0] == t->layer && seen[z][1] == t->type) { seen[z][2]++; break; }
            if (z == ns) { if (ns < 64) { seen[ns][0] = t->layer; seen[ns][1] = t->type; seen[ns][2] = 1; ns++; } else more = 1; }
        }
        for (int a = 1; a < ns; a++) for (int b = a; b > 0 && seen[b][2] > seen[b - 1][2]; b--) for (int q = 0; q < 3; q++) { u64 t = seen[b][q]; seen[b][q] = seen[b - 1][q]; seen[b - 1][q] = t; }      /* the layers with the most text first */
        if (ns == 1 && !more) printf("! text on %llu/%llu (%llu in the cells) is not named by any --label: if it names nets, add --label %llu/%llu=METAL\n", (unsigned long long)seen[0][0], (unsigned long long)seen[0][1], (unsigned long long)seen[0][2], (unsigned long long)seen[0][0], (unsigned long long)seen[0][1]);
        else if (ns) {
            printf("! text on %d%s layers is not named by any --label:", ns, more ? " or more" : "");
            for (int z = 0; z < ns && z < 5; z++) printf("%s %llu/%llu (%llu)", z ? "," : "", (unsigned long long)seen[z][0], (unsigned long long)seen[z][1], (unsigned long long)seen[z][2]);
            printf("%s; if one of them names nets, add --label LAYER/TYPE=METAL (nets OUT.odb --texts shows what is on each)\n", ns > 5 ? ", ..." : "");
        }
    }
    {   /* a metal no via reaches, when there is more than one metal */
        int nm = 0; for (int l = 0; l < g_nlay; l++) if (!g_lay[l].isvia) nm++;
        if (nm > 1) for (int l = 0; l < g_nlay; l++) {
            if (g_lay[l].isvia) continue;
            int reached = 0; for (int v = 0; v < g_nlay; v++) if (g_lay[v].isvia && (g_lay[v].lo == l || g_lay[v].hi == l)) reached = 1;
            if (!reached) printf("! no --via joins %s to another metal: it is checked on its own\n", g_lay[l].name);
        }
    }
    if (g_hits_known && g_lbp) {       /* most labels of a metal on no shape of it: the wrong metal for that text? */
        const Label *lb = g_lbp;
        for (int l = 0; l < g_nlay; l++) {
            if (g_lay[l].isvia) continue;
            u64 all = 0, fl = 0; for (u64 k = 0; k < nlb; k++) if (lb[k].metal == l) { all++; if (!lb[k].hit) fl++; }
            if (all >= 4 && fl * 10 >= all * 9) printf("! %llu of the %llu labels for %s are on no %s shape (floating): is %s the right metal for that text?\n", (unsigned long long)fl, (unsigned long long)all, g_lay[l].name, g_lay[l].name, g_lay[l].name);
        }
    }
    if (n_box) printf("! %llu times an outline that could not be cut (it crosses or touches itself, or has too many corners) was taken as its box: contacts found through it may be false\n", (unsigned long long)n_box);
}
static int nets_report(NetRes *res, int nnet, u64 nlb) {
    u64 ns = 0, no = 0, nf = 0;
    for (int k = 0; k < nnet; k++) { ns += res[k].nother > 0; no += res[k].groups > 1; nf += res[k].nfloat; }
    verdict(ns, no, nf); remarks(nlb);
    for (int k = 0; k < nnet; k++) {
        NetRes *r = &res[k];
        if (g_rep) {
            fprintf(g_rep, "net\t%s\t%llu\t%llu\t%llu\t", r->name, (unsigned long long)r->nlabel, (unsigned long long)r->groups, (unsigned long long)r->nfloat);
fprintf(g_rep, "%llu", (unsigned long long)r->nother);
            for (u64 z = 0; z < r->nother; z++) fprintf(g_rep, "\t%s", r->other[z]);
            fprintf(g_rep, "\n"); if (r->rep) fputs(r->rep, g_rep);
        }
        printf("net %s: %llu label%s on %llu group%s", r->name, (unsigned long long)r->nlabel, r->nlabel == 1 ? "" : "s", (unsigned long long)r->groups, r->groups == 1 ? "" : "s");
        if (r->groups > 1) printf(", OPEN");
        if (r->nother) { printf(", SHORT with "); for (u64 z = 0; z < r->nother && z < 8; z++) printf("%s%s", z ? "+" : "", r->other[z]); if (r->nother > 8) printf(" and %llu more", (unsigned long long)(r->nother - 8)); }
        if (r->nfloat) printf(", %llu floating label%s", (unsigned long long)r->nfloat, r->nfloat == 1 ? "" : "s");
        if (r->groups <= 1 && !r->nother) printf(r->groups ? ", ok" : ", not on any shape");
        printf("\n"); if (r->gap) fputs(r->gap, stdout);
    }
    printf("found: %llu short, %llu open, %llu floating label\n", (unsigned long long)ns, (unsigned long long)no, (unsigned long long)nf);
    rep_done(ns, no, nf);
    return !g_nlb_all ? 2 : (ns || no) ? 1 : 0;
}
static int cmp_lab_root(const void *a, const void *b) {
    const Label *x = a, *y = b; if (x->hit != y->hit) return y->hit - x->hit;
    if (x->root != y->root) return x->root < y->root ? -1 : 1;
    int c = strcmp(x->name, y->name); if (c) return c;
    if (x->x != y->x) return x->x < y->x ? -1 : 1; if (x->y != y->y) return x->y < y->y ? -1 : 1;
    return x->metal - y->metal;
}
static int cmp_lab_name(const void *a, const void *b) {
    const Label *x = a, *y = b; int c = strcmp(x->name, y->name); if (c) return c;
    if (x->root != y->root) return x->root < y->root ? -1 : 1;
    if (x->x != y->x) return x->x < y->x ? -1 : 1; if (x->y != y->y) return x->y < y->y ? -1 : 1;      /* a full order: what is printed must not depend on how the library sorts equal keys */
    return x->metal - y->metal;
}

/* --texts: what text the index holds, per text layer and type: how much of it sits in the top cell and how much in cells below
   (so that --label and --label-depth can be chosen without opening the layout) */
static int list_texts(const char *in) {
    db_open(&g_db, in);
    if (!g_db.txt || !g_db.ntxt) { printf("no text in %s (an index built with --shapes holds the text of the layout)\n", in); return 0; }
    u64 nc = g_db.h->ncell; u32 top = (u32)g_db.h->top;
    double *inst = xcalloc(nc ? nc : 1, sizeof(double)); u32 *lev = xmalloc(4 * (nc ? nc : 1)), *deep = xcalloc(nc ? nc : 1, 4), *indeg = xcalloc(nc ? nc : 1, 4), *q = xmalloc(4 * (nc ? nc : 1)); u8 *seen = xcalloc(nc ? nc : 1, 1);
    u64 nq = 0, h = 0; q[nq++] = top; seen[top] = 1;
    for (; h < nq; h++) { const CellRec *c = &g_db.cell[q[h]]; for (u64 j = 0; j < c->np; j++) { u32 ch = g_db.pl[c->p0 + j].child; if (ch == NOCELL) continue; indeg[ch]++; if (!seen[ch]) { seen[ch] = 1; q[nq++] = ch; } } }
    for (u64 k = 0; k < nc; k++) lev[k] = 0xffffffffu;
    nq = 0; h = 0; q[nq++] = top; inst[top] = 1; lev[top] = 0;
    for (; h < nq; h++) {         /* parents before children: how often a cell is placed in all, and how many levels below the top at least (lev) and at most (deep) */
        u32 ci = q[h]; const CellRec *c = &g_db.cell[ci];
        for (u64 j = 0; j < c->np; j++) {
            const Place *p = &g_db.pl[c->p0 + j]; if (p->child == NOCELL) continue;
            double m = p->rep ? (double)g_db.rep[p->rep - 1].nx * (double)g_db.rep[p->rep - 1].ny : 1.0;
            inst[p->child] += inst[ci] * m; if (lev[ci] + 1 < lev[p->child]) lev[p->child] = lev[ci] + 1; if (deep[ci] + 1 > deep[p->child]) deep[p->child] = deep[ci] + 1;
            if (!--indeg[p->child]) q[nq++] = p->child;
        }
    }
    typedef struct { u32 l, t; u64 ntop, nrec, ncell, last; double placed; u32 near, far; const char *ex[3]; int nex; } TL;
    TL *tl = NULL; u64 ntl = 0, ctl = 0, unplaced = 0;
    for (u64 k = 0; k < g_db.ntxt; k++) {
        const TextRow *r = &g_db.txt[k]; if (r->cell >= nc) die("the text in the index is damaged");
        if (!seen[r->cell]) { unplaced++; continue; }
        u64 z; for (z = 0; z < ntl; z++) if (tl[z].l == r->layer && tl[z].t == r->type) break;
        if (z == ntl) { if (ntl == ctl) { ctl = ctl ? ctl * 2 : 16; tl = xrealloc(tl, sizeof(TL) * ctl); } memset(&tl[ntl], 0, sizeof(TL)); tl[ntl].l = r->layer; tl[ntl].t = r->type; tl[ntl].near = 0xffffffffu; tl[ntl].last = NOKEY; ntl++; }
        TL *x = &tl[z]; const char *str = g_db.tstr + r->soff; int dup = 0;
        for (int e = 0; e < x->nex; e++) if (!strcmp(x->ex[e], str)) dup = 1;
        if (!dup && x->nex < 3) x->ex[x->nex++] = str;
        if (r->cell == top) { x->ntop++; continue; }
        x->nrec++; x->placed += inst[r->cell]; if (r->cell != x->last) { x->ncell++; x->last = r->cell; }
        if (lev[r->cell] < x->near) x->near = lev[r->cell]; if (deep[r->cell] > x->far) x->far = deep[r->cell];
    }
    printf("text in %s, by text layer/type (give one to nets as --label LAYER/TYPE=METAL):\n", in);
    for (u64 z = 0; z < ntl; z++) {
        const TL *x = &tl[z]; printf("  %u/%u: %llu in the top cell", x->l, x->t, (unsigned long long)x->ntop);
        if (x->nrec) printf("; %llu in %llu cell%s below, %.0f after every placement, %u to %u level%s down", (unsigned long long)x->nrec, (unsigned long long)x->ncell, x->ncell == 1 ? "" : "s", x->placed, x->near, x->far, x->far == 1 ? "" : "s");
        else printf("; none below");
        printf("; for example"); for (int e = 0; e < x->nex; e++) printf("%s %s", e ? "," : "", x->ex[e]); printf("\n");
    }
    if (unplaced) printf("  (%llu more in cells that are not placed under the top cell)\n", (unsigned long long)unplaced);
    printf("--label-depth 0 takes only what is in the top cell; N takes what is at most N levels down; without it everything is taken.\n");
    {   /* the cells with the most text at and below them (children before parents: q holds parents first) */
        double *own = xcalloc(nc ? nc : 1, sizeof(double)), *sub = xcalloc(nc ? nc : 1, sizeof(double)); u32 best[8]; int nb = 0;
        for (u64 k = 0; k < g_db.ntxt; k++) own[g_db.txt[k].cell] += 1;
        for (u64 z = nq; z-- > 0;) {
            u32 ci = q[z]; const CellRec *c = &g_db.cell[ci]; sub[ci] = own[ci];
            for (u64 j = 0; j < c->np; j++) { const Place *p = &g_db.pl[c->p0 + j]; if (p->child == NOCELL) continue; sub[ci] += sub[p->child] * (p->rep ? (double)g_db.rep[p->rep - 1].nx * (double)g_db.rep[p->rep - 1].ny : 1.0); }
        }
        for (u64 z = 0; z < nq; z++) {
            u32 ci = q[z]; if (ci == top || sub[ci] <= 0) continue; int at = nb;
            while (at > 0) { double a = sub[ci] * inst[ci], b = sub[best[at - 1]] * inst[best[at - 1]]; if (a > b || (a == b && strcmp(g_db.str + g_db.cell[ci].name, g_db.str + g_db.cell[best[at - 1]].name) < 0)) at--; else break; }
            if (at >= 8) continue;
            for (int m = nb < 8 ? nb : 7; m > at; m--) best[m] = best[m - 1];
            best[at] = ci; if (nb < 8) nb++;
        }
        if (nb) printf("cells with the most text at and below them, after every placement (--label-skip CELL leaves out the text of a cell and of all it places; * in CELL = any run of letters):\n");
        for (int m = 0; m < nb; m++) { u32 ci = best[m]; printf("  %s: %.0f (%.0f in the cell itself, placed %.0f time%s)\n", g_db.str + g_db.cell[ci].name, sub[ci] * inst[ci], own[ci], inst[ci], inst[ci] == 1 ? "" : "s"); }
        free(own); free(sub);
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *in = NULL, *labfile = NULL, *metals[MAXSHL], *vias[MAXSHL], *labs[MAXSHL], *asked[64], *repfile = NULL; int nmetal = 0, nvia = 0, nlabarg = 0, nnet = 0, brief = 0, jobs = 0, texts = 0, stats = 0; long labscale = 1; u64 limit = 20;
    for (int k = 1; k < argc; k++) {
        const char *a = argv[k];
        if (!strcmp(a, "--metal") && k + 1 < argc) { if (nmetal == MAXSHL) die("too many --metal"); metals[nmetal++] = argv[++k]; }
        else if (!strcmp(a, "--via") && k + 1 < argc) { if (nvia == MAXSHL) die("too many --via"); vias[nvia++] = argv[++k]; }
        else if (!strcmp(a, "--label") && k + 1 < argc) { if (nlabarg == MAXSHL) die("too many --label"); labs[nlabarg++] = argv[++k]; }
        else if (!strcmp(a, "--label-depth") && k + 1 < argc) { char *e; k++; if (!strcmp(argv[k], "all")) g_label_depth = -1; else { g_label_depth = strtol(argv[k], &e, 10); if (*e || e == argv[k] || g_label_depth < 0) die("--label-depth must be a whole number, 0 or more, or all"); } }
        else if (!strcmp(a, "--label-skip") && k + 1 < argc) { if (g_nskip == MAXSKIP) die("too many --label-skip (at most %d; a * in the name takes many cells at once)", MAXSKIP); if (!argv[k + 1][0]) die("--label-skip needs the name of a cell"); g_skip[g_nskip++] = argv[++k]; }
        else if (!strcmp(a, "--net") && k + 1 < argc) { if (nnet == 64) die("too many --net"); asked[nnet++] = argv[++k]; }
        else if (!strcmp(a, "--labels") && k + 1 < argc) labfile = argv[++k];
        else if (!strcmp(a, "--labels-scale") && k + 1 < argc) { labscale = atol(argv[++k]); if (labscale < 1) die("--labels-scale must be a positive whole number"); }
        else if (!strcmp(a, "--brief")) brief = 1;
        else if (!strcmp(a, "--stats")) stats = 1;
        else if (!strcmp(a, "--report") && k + 1 < argc) repfile = argv[++k];
        else if (!strcmp(a, "--limit") && k + 1 < argc) { char *e; k++; if (!strcmp(argv[k], "all")) limit = ~0ull; else { limit = strtoull(argv[k], &e, 10); if (*e || e == argv[k] || argv[k][0] == '-') die("--limit must be a whole number, 0 or more, or all"); } }
        else if (!strcmp(a, "--follow-max") && k + 1 < argc) { char *e; g_follow_max = strtoull(argv[++k], &e, 10); if (*e || e == argv[k]) die("--follow-max must be a whole number"); }
        else if (!strcmp(a, "--texts")) texts = 1;
        else if (!strcmp(a, "--box")) g_box_mode = 1;
        else if (!strcmp(a, "--jobs") && k + 1 < argc) jobs = atoi(argv[++k]);
        else if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            printf("nets OUT.odb --metal NAME=L/D ... --via NAME=L/D:LOWER:UPPER ... --label L/T=METAL ... [--label-depth N|all] [--label-skip CELL]... [--labels FILE [--labels-scale N]]\n"
                   "     [--net NAME]... [--follow-max N] [--limit N|all] [--report FILE] [--brief] [--stats] [--box] [--jobs N]\n"
                   "nets OUT.odb --texts      the text the index holds, and the cells with the most of it\n"
                   "--label-skip CELL: the text in this cell and in everything it places is not taken as names (* = any run of letters).\n"
                   "The first line printed is the answer: PASS, FAIL with the numbers, or NOT CHECKED. Exit code 0, 1, 2.\n"
                   "short = two names on one piece of connected metal; open = one name on separate pieces; floating label = a text on no shape of its metal.\n"
                   "The comment at the top of nets.c says more; python3 nets.py check LAYOUT --out DIR ... does every step and draws a page.\n");
            return 0;
        }
        else if (a[0] == '-' && a[1] == '-') {
            static const char *const val[] = {"--metal", "--via", "--label", "--label-depth", "--label-skip", "--net", "--labels", "--labels-scale", "--report", "--limit", "--follow-max", "--jobs", NULL};
            for (int z = 0; val[z]; z++) if (!strcmp(a, val[z])) die("%s needs a value after it", a);
            die("unknown option %s (--help lists them)", a);
        }
        else if (!in) in = a; else die("too many arguments");
    }
    if (in && texts) return list_texts(in);
    if (!in || !nmetal) die("usage: nets OUT.odb --texts | nets OUT.odb --metal NAME=L/D ... --via NAME=L/D:LOWER:UPPER ... --label L/T=METAL ... [--label-depth N|all] [--label-skip CELL]... [--labels FILE [--labels-scale N]] [--net NAME]... [--follow-max N] [--limit N|all] [--report FILE] [--brief] [--stats] [--box] [--jobs N]");
    if (jobs <= 0) { long ncpu = sysconf(_SC_NPROCESSORS_ONLN); jobs = ncpu > 0 ? (int)ncpu : 1; }
    g_jobs = jobs; g_keep_max = PAIR_KEEP_MAX / (u64)jobs; g_th = xcalloc((size_t)jobs, sizeof(Th)); for (int k = 0; k < jobs; k++) { g_th[k].q.db = &g_db; g_th[k].solo = NOCELL; }
    double t0 = now();
    db_open(&g_db, in); if (!g_db.sh) die("%s has no shapes: build it with --shapes LAYER/DATATYPE,...", in);
    for (int k = 0; k < nmetal; k++) {
        const char *t = metals[k], *eq = strchr(t, '='); if (!eq || eq == t || eq - t >= 48) die("--metal must look like M1=68/20");
        if (g_nlay == MAXSHL) die("at most %d layers", MAXSHL);
        NLay *l = &g_lay[g_nlay]; memset(l, 0, sizeof *l); memcpy(l->name, t, (size_t)(eq - t)); l->li = db_layer(eq + 1, "--metal"); g_nlay++;
    }
    for (int k = 0; k < nvia; k++) {
        const char *t = vias[k], *eq = strchr(t, '='), *c1 = eq ? strchr(eq, ':') : NULL, *c2 = c1 ? strchr(c1 + 1, ':') : NULL; char ld[64];
        if (!eq || eq == t || eq - t >= 48 || !c2 || c1 - eq - 1 >= 64) die("--via must look like VIA1=68/44:M1:M2");
        if (g_nlay == MAXSHL) die("at most %d layers", MAXSHL);
        NLay *l = &g_lay[g_nlay]; memset(l, 0, sizeof *l); memcpy(l->name, t, (size_t)(eq - t)); l->isvia = 1;
        memcpy(ld, eq + 1, (size_t)(c1 - eq - 1)); ld[c1 - eq - 1] = 0; l->li = db_layer(ld, "--via");
        l->lo = lay_find(c1 + 1, (u64)(c2 - c1 - 1)); l->hi = lay_find(c2 + 1, strlen(c2 + 1));
        if (l->lo < 0 || l->hi < 0 || g_lay[l->lo].isvia || g_lay[l->hi].isvia) die("--via %s names a metal that was not given with --metal", t);
        g_nlay++;
    }
    for (int a = 0; a < g_nlay; a++) for (int b = a + 1; b < g_nlay; b++) if (g_lay[a].li == g_lay[b].li) die("a layer is given twice");

    /* real outlines: which stored shapes have one */
    if (!g_box_mode && g_db.h->reserved[1]) {
        u64 oo = g_db.h->reserved[1]; if (oo + 16 > g_db.n) die("%s is truncated", in);
        g_norow = *(const u64 *)(g_db.d + oo); u64 nstr = *(const u64 *)(g_db.d + oo + 8);
        if (oo + 16 + sizeof(OddRow) * g_norow + nstr > g_db.n) die("%s is truncated", in);
        g_orow = (const OddRow *)(g_db.d + oo + 16); g_ostr = (const char *)(g_db.d + oo + 16 + sizeof(OddRow) * g_norow);
        if (g_norow) {
            u64 cap = 16; while (cap < g_norow * 2) cap *= 2;
            g_rowtab = xcalloc(cap, 8); g_rowmask = cap - 1; g_out = xcalloc(g_norow, sizeof(Out)); g_oddbit = xcalloc(g_db.sh->nshape / 8 + 1, 1);
            u8 *cellhas = xcalloc(g_db.h->ncell ? g_db.h->ncell : 1, 1);
            for (u64 k = 0; k < g_norow; k++) {
                const OddRow *r = &g_orow[k]; if (r->cell >= g_db.h->ncell || r->li >= g_db.sh->nlayer || r->soff + r->slen > nstr) die("%s is damaged", in);
                u64 h = row_hash(r->cell, r->li, r->b) & g_rowmask; while (g_rowtab[h]) h = (h + 1) & g_rowmask;
                g_rowtab[h] = k + 1; cellhas[r->cell] = 1;
            }
            for (u64 ci = 0; ci < g_db.h->ncell; ci++) if (cellhas[ci]) for (int l = 0; l < g_nlay; l++) {
                const ShCell *s = shc((u32)ci, l);
                for (u64 k = 0; k < s->n; k++) if (row_of(ci, g_lay[l].li, g_db.shbox + 4 * (s->s0 + k)) != NOKEY) g_oddbit[(s->s0 + k) >> 3] |= (u8)(1 << ((s->s0 + k) & 7));
            }
            /* cut every outline now (the threads only read them), and give the shapes that share a row an outline each where that can be done */
            u32 *nsh = xcalloc(g_norow, 4);
            for (u64 ci = 0; ci < g_db.h->ncell; ci++) if (cellhas[ci]) for (int l = 0; l < g_nlay; l++) {
                const ShCell *s = shc((u32)ci, l);
                for (u64 k = 0; k < s->n; k++) { u64 row = row_of(ci, g_lay[l].li, g_db.shbox + 4 * (s->s0 + k)); if (row != NOKEY) nsh[row]++; }
            }
            for (u64 k = 0; k < g_norow; k++) {
                Out *o = (Out *)row_pieces(k);
                if (nsh[k] > 1 && o->state == 1 && g_npend == nsh[k]) {
                    g_sub = xrealloc(g_sub, sizeof(Out) * (g_nsub + nsh[k])); u64 from = o->p0;
                    for (u64 j = 0; j < nsh[k]; j++) { Out *x = &g_sub[g_nsub + j]; x->state = 1; x->p0 = from; x->np = (u32)(g_pend[j] - from); from = g_pend[j]; }
                    o->state = 3; o->p0 = g_nsub; g_nsub += nsh[k];
                }
            }
            if (g_nsub) {
                u64 cap = 16; while (cap < g_nsub * 2) cap *= 2;
                g_subtab = xcalloc(cap, 16); g_submask = cap - 1; memset(nsh, 0, 4 * g_norow);
                for (u64 ci = 0; ci < g_db.h->ncell; ci++) if (cellhas[ci]) for (int l = 0; l < g_nlay; l++) {
                    const ShCell *s = shc((u32)ci, l);
                    for (u64 k = 0; k < s->n; k++) {
                        u64 gi = s->s0 + k, row = row_of(ci, g_lay[l].li, g_db.shbox + 4 * gi); if (row == NOKEY || g_out[row].state != 3) continue;
                        u64 h = (gi * 0x9e3779b97f4a7c15ull >> 20) & g_submask; while (g_subtab[2 * h]) h = (h + 1) & g_submask;
                        g_subtab[2 * h] = gi + 1; g_subtab[2 * h + 1] = g_out[row].p0 + nsh[row]++ + 1;
                    }
                }
            }
            free(nsh); free(cellhas);
        }
    }

    /* children before parents */
    u64 nc = g_db.h->ncell, np = g_db.h->nplace; u32 top = (u32)g_db.h->top;
    u32 *order = xmalloc(4 * (nc ? nc : 1)), *stack = xmalloc(4 * (nc ? nc : 1)); u64 *pos = xcalloc(nc ? nc : 1, 8); u8 *state = xcalloc(nc ? nc : 1, 1); u64 no = 0, sp = 0;
    stack[sp++] = top; state[top] = 1;
    while (sp) {
        u32 ci = stack[sp - 1]; const CellRec *c = &g_db.cell[ci]; int pushed = 0;
        while (pos[ci] < c->np) { u32 ch = g_db.pl[c->p0 + pos[ci]++].child; if (ch != NOCELL && !state[ch]) { state[ch] = 1; stack[sp++] = ch; pushed = 1; break; } }
        if (!pushed) { order[no++] = ci; sp--; }
    }
    g_own = xcalloc((nc ? nc : 1) * (u64)(g_nlay + 1), 8); g_size = xcalloc(nc ? nc : 1, 8); g_comp = xcalloc(nc ? nc : 1, 8);
    g_pbase = xcalloc(np ? np : 1, 8); g_map = xcalloc(nc ? nc : 1, sizeof(Map)); g_lidx = xcalloc((nc ? nc : 1) * (u64)(g_nlay + 1), sizeof(LIdx)); g_bidx = xcalloc((nc ? nc : 1) * (u64)g_nlay, sizeof(BIdx)); g_nun = xcalloc(nc ? nc : 1, 8); for (int k = 0; k < NBUILD; k++) pthread_mutex_init(&g_build_mu[k], NULL); g_any = xcalloc(nc ? nc : 1, 32); g_anyhas = xcalloc(nc ? nc : 1, 1);
    u64 *flat = g_flat = xcalloc((nc ? nc : 1) * (u64)g_nlay, 8);
    for (u64 k = 0; k < no; k++) {
        u32 ci = order[k]; const CellRec *c = &g_db.cell[ci]; u64 *ob = g_own + (u64)ci * (g_nlay + 1), n = 0;
        for (int l = 0; l < g_nlay; l++) { ob[l] = n; n += shc(ci, l)->n; flat[(u64)ci * g_nlay + l] = shc(ci, l)->n; }
        ob[g_nlay] = n; u64 comp = n;
        for (u64 j = 0; j < c->np; j++) {
            const Place *p = &g_db.pl[c->p0 + j]; g_pbase[c->p0 + j] = n; if (p->child == NOCELL) continue;
            u64 m = 1;
            if (p->rep) {
                const RepRec *r = &g_db.rep[p->rep - 1]; if (__builtin_mul_overflow(r->nx, r->ny, &m)) die("an array is too large");
                if ((r->ay || r->bx) && m > 50000000ull && g_size[p->child]) die("a skewed array with %llu elements cannot be searched", (unsigned long long)m);
            }
            u64 add, addc;
            if (__builtin_mul_overflow(m, g_size[p->child], &add) || __builtin_add_overflow(n, add, &n)) die("more than 2^64 shape instances");
            (void)addc;
            for (int l = 0; l < g_nlay; l++) flat[(u64)ci * g_nlay + l] += m * flat[(u64)p->child * g_nlay + l];
        }
        g_size[ci] = n;
        for (int l = 0; l < g_nlay; l++) {
            const ShCell *sc = shc(ci, l); if (!sc->has_sub) continue; i64 *ab = g_any + 4 * (u64)ci;
            if (!g_anyhas[ci]) { memcpy(ab, sc->sub, 32); g_anyhas[ci] = 1; }
            else { if (sc->sub[0] < ab[0]) ab[0] = sc->sub[0]; if (sc->sub[1] < ab[1]) ab[1] = sc->sub[1]; if (sc->sub[2] > ab[2]) ab[2] = sc->sub[2]; if (sc->sub[3] > ab[3]) ab[3] = sc->sub[3]; }
        }
        if (g_anyhas[ci]) { const i64 *ab = g_any + 4 * (u64)ci; if (ab[0] < -COORD_MAX || ab[1] < -COORD_MAX || ab[2] > COORD_MAX || ab[3] > COORD_MAX) die("coordinates in cell %s are outside the range this program handles (2^61)", g_db.str + g_db.cell[ci].name); }
        g_comp[ci] = comp;      /* without the merges of this cell and below: taken off after the search */
    }
    if (repfile) {
        g_rep = fopen(repfile, "w"); if (!g_rep) die("cannot write %s: %s", repfile, strerror(errno));
        fprintf(g_rep, "nets-report\t1\nunit\t%.17g\ntop\t%s\n", g_db.h->unit, g_db.str + g_db.cell[top].name);
        for (int l = 0; l < g_nlay; l++) {
            fprintf(g_rep, "layer\t%d\t%s\t%llu\t%llu\t%s", l, g_lay[l].name, (unsigned long long)g_db.shlay[2 * g_lay[l].li], (unsigned long long)g_db.shlay[2 * g_lay[l].li + 1], g_lay[l].isvia ? "via" : "metal");
            if (g_lay[l].isvia) fprintf(g_rep, "\t%s\t%s", g_lay[g_lay[l].lo].name, g_lay[g_lay[l].hi].name);
            fprintf(g_rep, "\n");
        }
        i64 *ab = g_any + 4 * (u64)top; if (g_anyhas[top]) fprintf(g_rep, "extent\t%lld\t%lld\t%lld\t%lld\n", (long long)ab[0], (long long)ab[1], (long long)ab[2], (long long)ab[3]);
    }
    double tc0 = now();
    /* labels */
    Label *lb = NULL; u64 nlb = 0, clb = 0, nfloat = 0;
    if (labfile) {
        FILE *lf = fopen(labfile, "r"); if (!lf) die("cannot open %s: %s", labfile, strerror(errno));
        char *line = NULL; size_t cap = 0; long lineno = 0; ssize_t got;
        while ((got = getline(&line, &cap, lf)) >= 0) {
            lineno++;
            while (got > 0 && (line[got - 1] == '\n' || line[got - 1] == '\r')) line[--got] = 0;
            if (!got || line[0] == '#') continue;
            char *t1_ = strchr(line, '\t'), *t2 = t1_ ? strchr(t1_ + 1, '\t') : NULL, *t3 = t2 ? strchr(t2 + 1, '\t') : NULL, *e1, *e2;
            if (!t3 || !t3[1]) die("%s line %ld: expected METAL, x, y, NAME separated by tabs", labfile, lineno);
            if (strchr(t3 + 1, '\t')) die("%s line %ld: a name cannot hold a tab", labfile, lineno);
            int m = lay_find(line, (u64)(t1_ - line)); if (m < 0 || g_lay[m].isvia) die("%s line %ld: metal '%.*s' was not given with --metal", labfile, lineno, (int)(t1_ - line), line);
            long long x = strtoll(t1_ + 1, &e1, 10), y = strtoll(t2 + 1, &e2, 10);
            if (e1 != t2 || e2 != t3 || e1 == t1_ + 1 || e2 == t2 + 1) die("%s line %ld: x and y must be whole numbers", labfile, lineno);
            if (nlb == clb) { clb = clb ? clb * 2 : 64; lb = xrealloc(lb, sizeof(Label) * clb); }
            Label *l = &lb[nlb++]; memset(l, 0, sizeof *l); l->name = strdup(t3 + 1); l->metal = m; l->txt = ~(u64)nlb; if (__builtin_mul_overflow((i64)x, (i64)labscale, &l->x) || __builtin_mul_overflow((i64)y, (i64)labscale, &l->y) || l->x > COORD_MAX || l->x < -COORD_MAX || l->y > COORD_MAX || l->y < -COORD_MAX) die("%s line %ld: the point is outside the range of coordinates", labfile, lineno);
        }
        free(line); fclose(lf);
    }
    if (nlabarg) {      /* labels from the text of the layout */
        for (int k = 0; k < nlabarg; k++) {
            const char *s = labs[k], *eq = strchr(s, '='); char *e;
            if (!eq || !eq[1] || *s < '0' || *s > '9') die("--label must look like 68/5=M1");
            u64 l = strtoull(s, &e, 10), ty = 0; if (*e == '/' || *e == '.') { if (e[1] < '0' || e[1] > '9') die("--label must look like 68/5=M1"); ty = strtoull(e + 1, &e, 10); }
            if (e != eq) die("--label must look like 68/5=M1");
            int m = lay_find(eq + 1, strlen(eq + 1)); if (m < 0 || g_lay[m].isvia) die("--label %s: metal '%s' was not given with --metal", s, eq + 1);
            for (int j = 0; j < g_ntl; j++) if (g_tl[j].l == l && g_tl[j].t == ty) die("--label %s: this text layer was given twice", s);
            g_tl[g_ntl].l = l; g_tl[g_ntl].t = ty; g_tl[g_ntl].metal = m; g_tl[g_ntl].found = 0; g_ntl++;
        }
        u64 ncell = g_db.h->ncell; g_t0 = xcalloc(ncell + 1, sizeof(u64)); g_tneed = xcalloc(ncell ? ncell : 1, 1);
        for (u64 k = 0; k < g_db.ntxt; k++) { if (g_db.txt[k].cell >= ncell || (k && g_db.txt[k].cell < g_db.txt[k - 1].cell)) die("the text in the index is damaged"); g_t0[g_db.txt[k].cell + 1]++; }
        for (u64 k = 0; k < ncell; k++) g_t0[k + 1] += g_t0[k];
        if (g_nskip) {
            g_tskip = xcalloc(ncell ? ncell : 1, 1); g_tneed0 = xcalloc(ncell ? ncell : 1, 1); g_thit = xcalloc(ncell ? ncell : 1, 1);
            for (u64 k = 0; k < ncell; k++) { const char *nm = g_db.str + g_db.cell[k].name; for (int j = 0; j < g_nskip; j++) if (glob_is(g_skip[j], nm)) { g_tskip[k] = 1; g_skipn[j]++; } }
            for (int j = 0; j < g_nskip; j++) if (!g_skipn[j]) die("--label-skip %s: no cell has this name (nets OUT.odb --texts lists the cells with the most text; * stands for any run of letters)", g_skip[j]);
        }
        static i64 st[65][3];
        if (text_need((u32)g_db.h->top, 0)) text_walk((u32)g_db.h->top, 0, st);
        if (g_nskip) for (u64 k = 0; k < ncell; k++) if (g_thit[k]) { const char *nm = g_db.str + g_db.cell[k].name; for (int j = 0; j < g_nskip; j++) if (glob_is(g_skip[j], nm)) g_skiph[j]++; }
        if (g_ntlb) { if (nlb + g_ntlb > clb) { clb = nlb + g_ntlb; lb = xrealloc(lb, sizeof(Label) * clb); } memcpy(lb + nlb, g_tlb, sizeof(Label) * g_ntlb); nlb += g_ntlb; free(g_tlb); }
    }
    if (g_rep) {      /* the level of the blocks: below the cells that all the labels under them have in common (a top cell that wraps one cell is passed through) */
        u32 bcell = top; g_bdepth = 0;
        for (;;) {
            u64 first = NOKEY; int same = 1;
            for (u64 k = 0; k < nlb && same; k++) { if (lb[k].depth <= g_bdepth) continue; const u64 *pk = g_path + lb[k].path + 2 * g_bdepth; if (first == NOKEY) first = k; else { const u64 *pf = g_path + lb[first].path + 2 * g_bdepth; if (pk[0] != pf[0] || pk[1] != pf[1]) same = 0; } }
            if (first == NOKEY || !same) break;
            bcell = g_db.pl[g_path[lb[first].path + 2 * g_bdepth]].child; g_bdepth++;
        }
        fprintf(g_rep, "blocklevel\t%u\t%s\n", g_bdepth, g_db.str + g_db.cell[bcell].name);
        /* where every block is: the box of its shapes on the given layers, in top coordinates (at most BLOCK_BOXES of them) */
        u64 way[65][2], nb = 0; for (u64 k = 0; k < nlb; k++) if (lb[k].depth >= g_bdepth && g_bdepth) { for (u32 d = 0; d < g_bdepth; d++) { way[d][0] = g_path[lb[k].path + 2 * d]; way[d][1] = g_path[lb[k].path + 2 * d + 1]; } break; }
        const CellRec *bc = &g_db.cell[bcell];
        for (u64 k = 0; k < bc->np && nb < (u64)BLOCK_BOXES; k++) {
            const Place *p = &g_db.pl[bc->p0 + k]; if (p->child == NOCELL || !g_anyhas[p->child]) continue;
            u64 nx = 1, ny = 1; if (p->rep) { nx = g_db.rep[p->rep - 1].nx; ny = g_db.rep[p->rep - 1].ny; }
            for (u64 e = 0; e < nx * ny && nb < (u64)BLOCK_BOXES; e++, nb++) {
                i64 b[4], o[4]; memcpy(b, g_any + 4 * (u64)p->child, 32);
                for (u32 d = g_bdepth + 1; d-- > 0;) {
                    u64 pi = d == g_bdepth ? bc->p0 + k : way[d][0], ei = d == g_bdepth ? e : way[d][1]; const Place *q = &g_db.pl[pi]; i128 x = q->x, y = q->y;
                    if (q->rep) { const RepRec *r = &g_db.rep[q->rep - 1]; x += (i128)(ei % r->nx) * r->ax + (i128)(ei / r->nx) * r->bx; y += (i128)(ei % r->nx) * r->ay + (i128)(ei / r->nx) * r->by; }
                    box_fwd(b, (i64)x, (i64)y, q->ori, o); memcpy(b, o, sizeof b);
                }
                fputs("block\t", g_rep); own_inst(g_rep, bc->p0 + k, e);
                fprintf(g_rep, " (%s)\t%lld\t%lld\t%lld\t%lld\n", g_db.str + g_db.cell[p->child].name, (long long)b[0], (long long)b[1], (long long)b[2], (long long)b[3]);
            }
        }
    }
    g_nlb_all = nlb;
    double t_collect = now() - tc0;
    NetRes *res = NULL;
    if (nnet) {       /* only the asked nets: follow each from its labels; the whole layout only when one of them is too large for that */
        res = xcalloc((size_t)nnet, sizeof(NetRes)); u64 nshape = 0; int ok = 1; double tf = now();
        for (int k = 0; k < nnet; k++) {
            res[k].name = asked[k]; u64 z; for (z = 0; z < nlb; z++) if (!strcmp(lb[z].name, asked[k])) break;
            if (z == nlb) {
                const char *near = NULL; for (u64 q = 0; q < nlb && !near; q++) if (!strcasecmp(lb[q].name, asked[k])) near = lb[q].name;
                if (near) die("--net %s: no label has this name (there is %s: names are told apart by upper and lower case)", asked[k], near);
                die("--net %s: no label has this name (nets OUT.odb --texts shows the text there is; --label and --label-depth decide what is taken as a name)", asked[k]);
            }
            for (int j = 0; j < k; j++) if (!strcmp(asked[j], asked[k])) die("--net %s was given twice", asked[k]);
        }
        g_nlb_all = nlb; lgrid_build(lb, nlb);
        for (int k = 0; k < nnet && ok; k++) ok = follow_net(lb, nlb, top, &res[k], &nshape);
        if (ok) {
            int code = nets_report(res, nnet, nlb);
            if (stats) fprintf(stderr, "work: %d net%s followed from the labels, %llu shapes reached, %llu searches; time: setup %.2fs, labels %.2fs, following %.2fs\n", nnet, nnet == 1 ? "" : "s", (unsigned long long)nshape, (unsigned long long)g_th[0].walks, tc0 - t0, t_collect, now() - tf);
            return code;
        }
        fprintf(stderr, "a net asked for holds more than %llu shapes: the whole layout is worked out instead (%.2fs spent following)\n", (unsigned long long)FOLLOW_MAX, now() - tf);
        for (int k = 0; k < nnet; k++) { free(res[k].other); free(res[k].gap); free(res[k].rep); memset(&res[k], 0, sizeof res[k]); res[k].name = asked[k]; }
        g_nview = 0;
    }
    /* cells whose children are all done can be handled at the same time: go up level by level. Small cells of a level are
       shared out among the threads, one thread per cell; a large cell gets all the threads. */
    u32 *level = xcalloc(nc ? nc : 1, 4), maxlev = 0;
    for (u64 k = 0; k < no; k++) { u32 ci = order[k]; const CellRec *c = &g_db.cell[ci]; u32 lv = 0; for (u64 j = 0; j < c->np; j++) { u32 ch = g_db.pl[c->p0 + j].child; if (ch != NOCELL && level[ch] + 1 > lv) lv = level[ch] + 1; } level[ci] = lv; if (lv > maxlev) maxlev = lv; }
    u32 *small = xmalloc(4 * (no ? no : 1)), *large = xmalloc(4 * (no ? no : 1));
    for (u32 lv = 0; lv <= maxlev; lv++) {
        u64 ns = 0, nl2 = 0;
        for (u64 k = 0; k < no; k++) { u32 ci = order[k]; if (level[ci] != lv) continue; if (cell_work(ci) < PAR_MIN && g_jobs > 1) small[ns++] = ci; else large[nl2++] = ci; }
        if (ns) { Small sm = {small, ns}; double ta = now(); par_for((ns + 7) / 8, small_task, &sm); g_t_small += now() - ta; }
        for (u64 k = 0; k < nl2; k++) do_cell(large[k], NULL);
    }
    free(level); free(small); free(large);
    for (int k = 0; k < g_jobs; k++) g_ncon += g_th[k].solo_con;
    for (u64 k = 0; k < no; k++) {      /* groups: own shapes + groups of the children - merges, children first */
        u32 ci = order[k]; const CellRec *c = &g_db.cell[ci]; u64 comp = g_own[(u64)ci * (g_nlay + 1) + g_nlay];
        for (u64 j = 0; j < c->np; j++) { const Place *p = &g_db.pl[c->p0 + j]; if (p->child == NOCELL) continue; u64 m = p->rep ? g_db.rep[p->rep - 1].nx * g_db.rep[p->rep - 1].ny : 1; comp += m * g_comp[p->child]; }
        g_comp[ci] = comp - g_nun[ci];
    }
    double t1 = now();

    g_nlabel = nlb; par_for((nlb + CHUNK - 1) / CHUNK, label_task, lb); g_lbp = lb; g_hits_known = 1;
    for (u64 k = 0; k < nlb; k++) if (!lb[k].hit) nfloat++;
    if (nnet) { for (int k = 0; k < nnet; k++) filter_net(lb, nlb, &res[k], (u32)g_db.h->top); return nets_report(res, nnet, nlb); }
    qsort(lb, nlb, sizeof(Label), cmp_lab_root);
    u64 nhit = nlb - nfloat, ng = 0, nshort = 0, nopen = 0;
    double t2 = now();
    out_hold();
    if (!brief) {
        printf("top cell: %s   shapes: ", g_db.str + g_db.cell[top].name);
        for (int l = 0; l < g_nlay; l++) printf("%s%s %llu", l ? ", " : "", g_lay[l].name, (unsigned long long)flat[(u64)top * g_nlay + l]);
        printf("\n");
    }
    remarks(nlb);
    for (u64 i = 0; i < nhit;) {
        u64 j = i, names = 0; while (j < nhit && lb[j].root == lb[i].root) { if (j == i || strcmp(lb[j].name, lb[j - 1].name)) names++; j++; }
        ng++;
        if (names > 1) {
            nshort++;
            if (g_rep) {
                const char **nm = xmalloc(sizeof(char *) * (size_t)names); u64 q = 0; for (u64 z = i; z < j; z++) if (z == i || strcmp(lb[z].name, lb[z - 1].name)) nm[q++] = lb[z].name;
                own_write("short", lb + i, j - i, 1, nm, q); free(nm);
            }
            if (g_rep && nshort <= limit) {
                fprintf(g_rep, "short"); for (u64 z = i; z < j; z++) if (z == i || strcmp(lb[z].name, lb[z - 1].name)) fprintf(g_rep, "\t%s", lb[z].name);
                fprintf(g_rep, "\n"); for (u64 z = i; z < j && z < i + 200; z++) fprintf(g_rep, "label\t%s\t%s\t%lld\t%lld\t1\n", lb[z].name, g_lay[lb[z].metal].name, (long long)lb[z].x, (long long)lb[z].y);
            }
            if (!brief && nshort <= limit) {
                printf("SHORT ");
                for (u64 z = i, f = 1; z < j; z++) if (z == i || strcmp(lb[z].name, lb[z - 1].name)) { printf("%s%s", f ? "" : "+", lb[z].name); f = 0; }
                printf("\n");
                for (u64 z = i; z < j && z < i + (u64)SHORT_LABELS; z++) printf("        label %-6s on %-4s at (%lld, %lld)\n", lb[z].name, g_lay[lb[z].metal].name, (long long)lb[z].x, (long long)lb[z].y);
                if (j - i > (u64)SHORT_LABELS) printf("        (%llu more labels on this piece of metal)\n", (unsigned long long)(j - i - (u64)SHORT_LABELS));
            }
        }
        i = j;
    }
    Label *byname = xmalloc(sizeof(Label) * (nhit ? nhit : 1)); memcpy(byname, lb, sizeof(Label) * nhit); qsort(byname, nhit, sizeof(Label), cmp_lab_name);
    for (u64 i = 0; i < nhit;) {
        u64 j = i, groups = 0; while (j < nhit && !strcmp(byname[j].name, byname[i].name)) { if (j == i || byname[j].root != byname[j - 1].root) groups++; j++; }
        if (groups > 1) {
            nopen++;
            if (g_rep) { const char *nm = byname[i].name; own_write("open", byname + i, j - i, groups, &nm, 1); }
            if (g_rep && nopen <= limit) fprintf(g_rep, "open\t%s\t%llu\n", byname[i].name, (unsigned long long)groups);
            if ((!brief || g_rep) && nopen <= limit) {
                if (!brief) printf("OPEN  %s: %llu separate groups, labels at", byname[i].name, (unsigned long long)groups);
                for (u64 z = i, shown = 0; z < j && shown < 4 && !brief; z++) if (z == i || byname[z].root != byname[z - 1].root) { printf(" (%lld, %lld)", (long long)byname[z].x, (long long)byname[z].y); shown++; }
                if (!brief) printf("\n");
                if (nopen <= (u64)GAP_NETS) {      /* where its groups come nearest to each other: only the labels of this name are handed over */
                    NetRes rr; memset(&rr, 0, sizeof rr); rr.name = byname[i].name; filter_net(byname + i, j - i, &rr, (u32)g_db.h->top);
                    if (rr.gap && !brief) fputs(rr.gap, stdout); if (rr.rep && g_rep) fputs(rr.rep, g_rep); free(rr.gap); free(rr.rep); free(rr.other);
                } else if (g_rep) {
                    for (u64 z = i; z < j && z < i + 200; z++) fprintf(g_rep, "label\t%s\t%s\t%lld\t%lld\t1\n", byname[z].name, g_lay[byname[z].metal].name, (long long)byname[z].x, (long long)byname[z].y);
                }
            }
        }
        i = j;
    }
    if (!brief && nopen > (u64)GAP_NETS && limit > (u64)GAP_NETS) printf("(nearest places are given for the first %d open names; for another one: --net NAME)\n", GAP_NETS);
    for (u64 k = nhit; k < nlb && k - nhit < limit; k++) {
        if (!brief) printf("FLOAT label %s for %s at (%lld, %lld) is not on any %s shape\n", lb[k].name, g_lay[lb[k].metal].name, (long long)lb[k].x, (long long)lb[k].y, g_lay[lb[k].metal].name);
        if (g_rep) fprintf(g_rep, "float\t%s\t%s\t%lld\t%lld\n", lb[k].name, g_lay[lb[k].metal].name, (long long)lb[k].x, (long long)lb[k].y);
    }
    if (nshort > limit || nopen > limit || nfloat > limit) {
        if (!brief) printf("(not listed: %llu more short, %llu more open, %llu more floating label; --limit all lists every one)\n", (unsigned long long)(nshort > limit ? nshort - limit : 0), (unsigned long long)(nopen > limit ? nopen - limit : 0), (unsigned long long)(nfloat > limit ? nfloat - limit : 0));
        if (g_rep) fprintf(g_rep, "more\t%llu\t%llu\t%llu\n", (unsigned long long)(nshort > limit ? nshort - limit : 0), (unsigned long long)(nopen > limit ? nopen - limit : 0), (unsigned long long)(nfloat > limit ? nfloat - limit : 0));
    }
    if (!brief) printf("groups with a label: %llu\n", (unsigned long long)ng);
    if (brief) {
        printf("shapes: ");
        for (int l = 0; l < g_nlay; l++) printf("%s%s %llu", l ? ", " : "", g_lay[l].name, (unsigned long long)flat[(u64)top * g_nlay + l]);
        printf("   labels used: %llu   groups: %llu (with a label: %llu)\n", (unsigned long long)nlb, (unsigned long long)g_comp[top], (unsigned long long)ng);
    }
    u64 kept = 0; for (u64 k = 0; k < nc; k++) kept += g_map[k].n;
    u64 g_walks = 0, g_pairs = 0, g_pair_hit = 0, g_exact_tests = 0, g_boxonly = 0;
    u64 g_pkn = 0; for (int k = 0; k < g_jobs; k++) g_pkn += g_th[k].keep.n;
    {   /* where the memory went */
        double mt = 0, mg = 0, mk = 0, ml = 0, mn = (double)(nc * (u64)(g_nlay + 1) * 8 + nc * 16 + np * 8 + nc * (u64)(g_nlay + 1) * sizeof(LIdx) + nc * (u64)g_nlay * sizeof(BIdx));
        for (u64 k = 0; k < nc; k++) mt += 16.0 * (double)g_map[k].cap;
        for (u64 k = 0; k < nc * (u64)(g_nlay + 1); k++) { LIdx *x = &g_lidx[k]; if (x->off) { u64 nb = (u64)x->gnx * x->gny; mg += 8.0 * (double)(nb + 1) + 4.0 * (double)x->off[nb] + 4.0 * (double)x->nbig; } }
        for (u64 k = 0; k < nc * (u64)g_nlay; k++) { BIdx *x = &g_bidx[k]; if (x->off) { u64 nb = (u64)x->gnx * x->gny; mg += 8.0 * (double)(nb + 1) + 4.0 * (double)x->off[nb] + 4.0 * (double)x->nhuge; } }
        for (int k = 0; k < g_jobs; k++) { Th *th = &g_th[k]; mk += (double)th->keep.cap * sizeof(PKey) + 8.0 * (double)th->keep.cpv; ml += (double)(th->la.cap + th->lb.cap) * sizeof(Leaf) + 64.0 * (double)(th->la.cpc + th->lb.cpc) + 16.0 * (double)th->cfound + (th->con ? 16.0 * CON_FLUSH : 0); }
        if (stats) fprintf(stderr, "memory (MB): tables of merges %.0f, placement and large-shape grids %.0f, kept pairs %.0f, lists of the threads %.0f, numbering %.0f, outlines %.0f, the index file itself %.0f\n",
                mt / 1e6, mg / 1e6, mk / 1e6, ml / 1e6, mn / 1e6, (64.0 * (double)g_cpiece + (double)g_norow * sizeof(Out) + 8.0 * (double)(g_rowmask + 1)) / 1e6, (double)g_db.n / 1e6);
    }
    for (int k = 0; k < g_jobs; k++) { g_walks += g_th[k].walks; g_pairs += g_th[k].pairs; g_pair_hit += g_th[k].pair_hit; g_exact_tests += g_th[k].tests; g_boxonly += g_th[k].boxonly; }
    out_release(nshort, nopen, nfloat);
    printf("%s: %llu short, %llu open, %llu floating label\n", brief ? "found" : "summary", (unsigned long long)nshort, (unsigned long long)nopen, (unsigned long long)nfloat);
    rep_done(nshort, nopen, nfloat);
    if (stats) fprintf(stderr, "work: %llu cells, %llu merges kept in the tables, %llu searches, %llu layer pairs searched, %llu element pairs taken from %llu kept kinds; outlines: %llu rows, %llu pieces, %llu tests, %llu uses of a box for an outline that could not be cut; time: connect %.2fs (search with threads %.2fs, small cells (one thread each, side by side) %.2fs, merge %.2fs for %llu contacts), labels %.2fs\n",
            (unsigned long long)no, (unsigned long long)kept, (unsigned long long)g_walks, (unsigned long long)g_pairs, (unsigned long long)g_pair_hit, (unsigned long long)g_pkn,
            (unsigned long long)g_norow, (unsigned long long)g_npiece, (unsigned long long)g_exact_tests, (unsigned long long)g_boxonly, t1 - t0 - t_collect, g_t_search, g_t_small, g_t_merge, (unsigned long long)g_ncon, t2 - t1 + t_collect);
    return !g_nlb_all ? 2 : (nshort || nopen) ? 1 : 0;
}
#endif
