/*
 * frank-carma: BRender's rasteriser on both of the RP2350's cores.
 *
 * softrend (core 0) transforms, lights, clips and culls; the primitives it
 * hands to this library are queued instead of drawn: the block's render
 * function was moved to _reserved0 and FrankPrimEnqueue put in its place
 * (FrankPrimInstall, at renderBegin). Core 1 takes them off the queue and
 * runs the real function (triangle setup and spans) while core 0 goes on
 * with the geometry. Whenever core 0 would otherwise wait (the queue full,
 * the end of a scene, the start of a frame) the two share the triangles
 * core 1 takes, after frank-quake2's split of the world spans: both set the
 * triangle up, core 1 draws its even rows, core 0 its odd ones
 * (frank_row_filter in the span loops), and core 1 waits for core 0 before
 * the next one. The order stays the queue's, and no pixel is drawn by both.
 *
 * Each core has its own copy of the rasteriser's globals (work, workspace,
 * the x86emu "registers"): core 1 runs pentprim as built, core 0 a copy of
 * its objects with every symbol prefixed c0_ (made at link time by
 * tools/hot_link.sh, with the table frank_c0_map from a function to its
 * copy). The state side (match.c, core 0) builds its prim_work in
 * work_state; snapshots of it go into a few slots, each primitive names
 * its slot, and a core loads the slot into its work before drawing.
 *
 * A finished frame (FrankPrimPresent) and a job (FrankPrimJob: the depth
 * fog) are barriers: core 1 runs them once everything before is drawn.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <string.h>

#include "drv.h"
#include "match.h"
#include "work.h"

#ifdef FRANK_CARMA

#include "frank_queue.h"

#define QUEUE_BYTES (8 * 1024) /* power of 2; while it is full, core 0 helps */
#define WORK_SLOTS_MAX 12 /* from the SRAM heap; 4 static ones if it is short */

enum {
    ENTRY_PRIM = 2,    /* a primitive: block, vertex count, vertices */
    ENTRY_SKIP = 3,    /* the rest of the ring until its end */
    ENTRY_PRESENT = 4, /* a finished frame, copied to the screen */
    ENTRY_JOB = 5,     /* a function on core 1, in order (the depth fog) */
};

enum {
    STATE_PENDING = 0,
    STATE_CLAIMED = 1,
    STATE_DONE = 2,
};

typedef struct {
    uint8_t type;
    volatile uint8_t state;
    uint8_t slot;   /* the work snapshot (primitives) */
    uint8_t nverts;
    uint16_t size;  /* the whole entry, a multiple of 4 */
    int16_t ymin, ymax; /* the rows it may touch (primitives) */
    uint16_t pad;
} entry_header;

typedef struct {
    entry_header h;
    brp_block *block;
    brp_vertex v[3];
} prim_entry;

typedef struct {
    entry_header h;
    const void *src;
} present_entry;

typedef void frank_job_fn(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, int, int);
typedef struct {
    entry_header h; /* h.nverts: 1 if its rows can be shared (first, step) */
    frank_job_fn *fn;
    uintptr_t a[6];
} job_entry;

extern struct prim_work work_state;
/* src/rp2350/cg_video.c */
extern int cg_video_copy_window(void);
extern void cg_video_show(const void *src);
extern uint32_t cg_time_us(void);

/* core 0's copy of the rasteriser (tools/hot_link.sh): its work, and the
 * copy of each render function; none in a build without it */
typedef struct {
    void *orig;
    void *c0;
} frank_c0_pair;
extern struct prim_work c0_work __attribute__((weak));
extern const frank_c0_pair frank_c0_map[] __attribute__((weak));
extern const int frank_c0_count __attribute__((weak));

static uint8_t queue[QUEUE_BYTES] __attribute__((aligned(8)));
/* byte counters, free running: written up to q_write (core 0), claimed up
 * to q_claim, all done before q_read */
static volatile uint32_t q_write, q_claim, q_read;
static volatile uint32_t lock_word;

/* the work snapshots: core 0 waits for a free one, so enough that it can
 * run ahead of the drawing over several state changes */
static struct prim_work slots_static[4];
static struct prim_work *slots = slots_static;
static int nslots = 4;
static int nslots_used = WORK_SLOTS_MAX; /* "slots N": at most N of them (a test) */
static volatile uint32_t slot_refs[WORK_SLOTS_MAX], slot_seq[WORK_SLOTS_MAX];
extern void *cg_sram_malloc(size_t n);
static int cur_slot = -1;
static uint32_t work_gen, work_gen_queued;
static int enabled;
int frank_prim_c0_enabled = 1; /* "c0help": core 0 shares triangles while it waits */

/* the pair: core 1 publishes a triangle (pair_seq), core 0 draws its odd
 * rows and says so (pair_done); only while core 0 waits (c0_available) */
static volatile int c0_available;
static volatile uint32_t pair_seq, pair_done;
static prim_entry *volatile pair_prim;
extern int frank_row_filter;
extern int c0_frank_row_filter __attribute__((weak));

/* what each core draws now: its rows (none: inflight_active 0) */
static volatile int inflight_active[2];
static volatile int16_t inflight_ymin[2], inflight_ymax[2];
static volatile int present_inflight;
/* the work snapshot each core has loaded */
static uint32_t loaded_slot[2] = {~0u, ~0u}, loaded_seq[2];

volatile int frank_prim_skip; /* "noraster": primitives dropped (a test) */
volatile uint32_t frank_prim_waits; /* core 0 found the queue full */
/* timing (the console's fps line): core 0 waiting, core 1 drawing, in us */
volatile uint32_t frank_prim_wait_us, frank_prim_busy_us, frank_prim_frame_wait_us;
volatile uint32_t frank_prim_c0_prims, frank_prim_c1_prims;
/* core 0's waits by site: queue full, a work slot, the scene's end */
volatile uint32_t frank_wait_reserve_us, frank_wait_slot_us, frank_wait_drain_us;

/* core 0 waits for the last frame to be on screen: core 1 shows it at once,
 * not in the scanout's window (it may tear, but the game does not stall on
 * the 60 Hz) */
static volatile int frame_waiting;

static inline void dmb(void) {
    __asm volatile("dmb" ::: "memory");
}

static inline void lock(void) {
    uint32_t expected;
    do {
        expected = 0;
    } while (!__atomic_compare_exchange_n(&lock_word, &expected, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED));
}

static inline void unlock(void) {
    __atomic_store_n(&lock_word, 0, __ATOMIC_RELEASE);
    __asm volatile("sev");
}

static inline entry_header *entry_at(uint32_t pos) {
    return (entry_header *)(queue + (pos & (QUEUE_BYTES - 1)));
}

static inline uint32_t entry_size(uint32_t pos, entry_header *h) {
    return h->type == ENTRY_SKIP ? QUEUE_BYTES - (pos & (QUEUE_BYTES - 1)) : h->size;
}

/* core 0's copy of a render function, NULL if there is none; `core`: the
 * calling core (each has its own one-entry cache) */
static void *c0_function(void *orig, int core) {
    static void *last_orig[2], *last_c0[2];
    if (orig == last_orig[core])
        return last_c0[core];
    if (!frank_c0_map || !&c0_work || !&frank_c0_count)
        return NULL;
    for (int i = 0; i < frank_c0_count; i++)
        if (frank_c0_map[i].orig == orig) {
            last_c0[core] = frank_c0_map[i].c0;
            last_orig[core] = orig;
            return last_c0[core];
        }
    return NULL;
}

/* under the lock: q_read past the done entries (and the ring's end) */
static void advance_read(void) {
    uint32_t r = q_read;
    while (r != q_claim) {
        entry_header *e = entry_at(r);
        if (e->type != ENTRY_SKIP && e->state != STATE_DONE)
            break;
        r += entry_size(r, e);
    }
    q_read = r;
}

/* claim the next entry for core `core`; NULL if there is none it may take */
static entry_header *claim(int core) {
    entry_header *got = NULL;
    lock();
    for (;;) {
        uint32_t pos = q_claim;
        if (pos == q_write || present_inflight)
            break;
        entry_header *h = entry_at(pos);
        if (h->type == ENTRY_SKIP) {
            q_claim = pos + entry_size(pos, h);
            continue;
        }
        if (h->type == ENTRY_PRESENT || h->type == ENTRY_JOB) {
            /* core 1's, once all before it is drawn; nothing after it is
             * claimed until it is done */
            if (core != 1)
                break;
            advance_read(); /* past a ring end skipped just now */
            if (q_read != pos)
                break;
            present_inflight = 1;
        } else {
            if (core == 0 && !c0_function(((prim_entry *)h)->block->_reserved0, 0))
                break;
            int other = core ^ 1;
            if (inflight_active[other] && h->ymin <= inflight_ymax[other] && inflight_ymin[other] <= h->ymax)
                break; /* it may touch what the other core draws now */
            inflight_ymin[core] = h->ymin;
            inflight_ymax[core] = h->ymax;
            inflight_active[core] = 1;
        }
        h->state = STATE_CLAIMED;
        q_claim = pos + h->size;
        got = h;
        break;
    }
    unlock();
    return got;
}

static void finish(int core, entry_header *h) {
    lock();
    h->state = STATE_DONE;
    if (h->type == ENTRY_PRESENT || h->type == ENTRY_JOB)
        present_inflight = 0;
    else {
        inflight_active[core] = 0;
        __atomic_fetch_sub(&slot_refs[h->slot], 1, __ATOMIC_RELEASE);
    }
    advance_read();
    unlock();
}

/* draw a claimed primitive on core `core` */
static void draw(int core, prim_entry *pe) {
    int s = pe->h.slot;
    if (loaded_slot[core] != (uint32_t)s || loaded_seq[core] != slot_seq[s]) {
        if (core)
            work = slots[s];
        else
            c0_work = slots[s];
        loaded_slot[core] = s;
        loaded_seq[core] = slot_seq[s];
    }
    brp_render_fn *fn = (brp_render_fn *)pe->block->_reserved0;
    if (!core)
        fn = (brp_render_fn *)c0_function((void *)fn, 0);
    if (!frank_prim_skip)
        fn(pe->block, &pe->v[0], pe->h.nverts > 1 ? &pe->v[1] : NULL, pe->h.nverts > 2 ? &pe->v[2] : NULL, NULL,
           NULL, NULL, NULL);
}

/* the render functions whose spans honour frank_row_filter: the textured
 * z-buffered ones of power-of-2 maps, perspective or not (fti8pizp.c,
 * zb8p2lit.c, zb8p2unl.c) */
#define PAIRABLE(X) X(TriangleRender_ZPT_I8_D16_32) X(TriangleRender_ZPT_I8_D16_64) X(TriangleRender_ZPT_I8_D16_128) \
    X(TriangleRender_ZPT_I8_D16_256) X(TriangleRender_ZT_I8_D16_8) X(TriangleRender_ZT_I8_D16_16)                        \
    X(TriangleRender_ZT_I8_D16_32) X(TriangleRender_ZT_I8_D16_64) X(TriangleRender_ZT_I8_D16_128)                       \
    X(TriangleRender_ZT_I8_D16_256) X(TriangleRender_ZTI_I8_D16_8) X(TriangleRender_ZTI_I8_D16_16)                      \
    X(TriangleRender_ZTI_I8_D16_32) X(TriangleRender_ZTI_I8_D16_64) X(TriangleRender_ZTI_I8_D16_128)                    \
    X(TriangleRender_ZTI_I8_D16_256)
#define ENTRY(f) (void *)f,
static void *const pairable_fns[] = {PAIRABLE(ENTRY)};
#undef ENTRY

static int pairable(void *fn) {
    for (unsigned i = 0; i < sizeof(pairable_fns) / sizeof(pairable_fns[0]); i++)
        if (pairable_fns[i] == fn)
            return &c0_frank_row_filter != NULL && c0_function(fn, 1) != NULL;
    return 0;
}

/* core 0: the odd rows of the triangle core 1 shares, if there is one */
static int pair_draw(void) {
    if (pair_done == pair_seq)
        return 0;
    dmb();
    if (pair_prim->h.type == ENTRY_JOB) {
        job_entry *je = (job_entry *)pair_prim;
        je->fn(je->a[0], je->a[1], je->a[2], je->a[3], je->a[4], je->a[5], 1, 2);
    } else {
        c0_frank_row_filter = 1;
        draw(0, pair_prim);
        c0_frank_row_filter = -1;
    }
    frank_prim_c0_prims++;
    dmb();
    pair_done = pair_seq;
    __asm volatile("sev");
    return 1;
}

/* core 0, in a wait: share core 1's triangles; non-zero if it drew */
static int help(void) {
    if (!frank_prim_c0_enabled)
        return c0_available ? pair_draw() : 0; /* one shared before "c0help" */
    c0_available = 1;
    return pair_draw();
}

/* core 0, out of a wait: no more triangles, after the one shared already
 * (core 1 publishes only under the lock, while c0_available) */
static void help_end(void) {
    if (!c0_available)
        return;
    lock();
    c0_available = 0;
    unlock();
    pair_draw();
}

/* core 1: draw a primitive, with core 0 if it waits */
volatile uint32_t frank_prim_pairable, frank_prim_c0_free;

static void draw_core1(prim_entry *pe) {
    int paired = 0;
    int p = pairable(pe->block->_reserved0);
    frank_prim_pairable += p;
    frank_prim_c0_free += c0_available;
    if (c0_available && p) {
        lock();
        if (c0_available) {
            pair_prim = pe;
            dmb();
            pair_seq++;
            paired = 1;
        }
        unlock(); /* (sev) */
    }
    if (paired) {
        frank_row_filter = 0;
        draw(1, pe);
        frank_row_filter = -1;
        while (pair_done != pair_seq)
            __asm volatile("wfe");
    } else {
        draw(1, pe);
    }
}

/* core 0: room for n bytes, contiguous; returns the entry's address */
static void *reserve(uint32_t n) {
    for (;;) {
        uint32_t w = q_write, r = q_read;
        uint32_t off = w & (QUEUE_BYTES - 1);
        uint32_t to_end = QUEUE_BYTES - off;
        uint32_t need = n <= to_end ? n : to_end + n;
        if (QUEUE_BYTES - (w - r) >= need + 4) {
            if (n > to_end) {
                entry_header *skip = (entry_header *)(queue + off);
                skip->type = ENTRY_SKIP;
                skip->state = STATE_DONE;
                skip->size = 0;
                dmb();
                q_write = w + to_end;
                off = 0;
            }
            help_end();
            return queue + off;
        }
        frank_prim_waits++;
        uint32_t t0 = cg_time_us();
        if (!help())
            __asm volatile("wfe");
        uint32_t dt = cg_time_us() - t0;
        frank_prim_wait_us += dt;
        frank_wait_reserve_us += dt;
    }
}

static void commit(uint32_t n) {
    dmb();
    q_write += n;
    __asm volatile("sev");
}

/* core 0, at the end of renderBegin: the next primitive needs a new copy */
void FrankPrimWorkChanged(void) {
    work_gen++;
}

/* core 0: a snapshot of work_state for the primitives from now on */
static void new_slot(void) {
    if (cur_slot < 0 && slots == slots_static) {
        for (int n = WORK_SLOTS_MAX; n > 4; n -= 2) {
            struct prim_work *p = cg_sram_malloc(sizeof(struct prim_work) * n);
            if (p) {
                slots = p;
                nslots = n;
                break;
            }
        }
    }
    int n = nslots < nslots_used ? nslots : nslots_used;
    int s = (cur_slot + 1) % n;
    while (__atomic_load_n(&slot_refs[s], __ATOMIC_ACQUIRE) != 0) {
        uint32_t t0 = cg_time_us();
        if (!help())
            __asm volatile("wfe");
        uint32_t dt = cg_time_us() - t0;
        frank_prim_wait_us += dt;
        frank_wait_slot_us += dt;
    }
    help_end();
    slots[s] = work_state;
    slot_seq[s]++;
    dmb();
    cur_slot = s;
}

static inline int16_t clamp_row(float y, int up) {
    if (!(y > -1000.0f && y < 1000.0f)) /* NaN, or nonsense: all rows */
        return up ? 32767 : -32768;
    int i = (int)y;
    return (int16_t)(up ? i + 2 : i - 2);
}

/* core 0: a primitive for the cores */
static void BR_ASM_CALL FrankPrimEnqueue(struct brp_block *block, brp_vertex *v0, brp_vertex *v1, brp_vertex *v2,
                                         br_uint_16 *fp_vertices, br_uint_16 *fp_edges, br_vector4 *fp_eqn,
                                         struct temp_face *tfp) {
    if (work_gen != work_gen_queued || cur_slot < 0) {
        new_slot();
        work_gen_queued = work_gen;
    }
    uint32_t nv = v2 ? 3 : v1 ? 2 : 1;
    uint32_t size = (uint32_t)(sizeof(prim_entry) - sizeof(brp_vertex) * (3 - nv));
    prim_entry *pe = reserve(size);
    pe->h.type = ENTRY_PRIM;
    pe->h.state = STATE_PENDING;
    pe->h.slot = (uint8_t)cur_slot;
    pe->h.nverts = (uint8_t)nv;
    pe->h.size = (uint16_t)size;
    pe->block = block;
    pe->v[0] = *v0;
    float ylo = v0->comp_f[C_SY], yhi = ylo;
    if (nv > 1) {
        pe->v[1] = *v1;
        float y = v1->comp_f[C_SY];
        ylo = y < ylo ? y : ylo;
        yhi = y > yhi ? y : yhi;
    }
    if (nv > 2) {
        pe->v[2] = *v2;
        float y = v2->comp_f[C_SY];
        ylo = y < ylo ? y : ylo;
        yhi = y > yhi ? y : yhi;
    }
    pe->h.ymin = clamp_row(ylo, 0);
    pe->h.ymax = clamp_row(yhi, 1);
    __atomic_fetch_add(&slot_refs[cur_slot], 1, __ATOMIC_RELAXED);
    commit(size);
}

/* core 0: the frame in src (the game's back buffer) goes to the screen, in
 * order: after the primitives drawn into it, before the next ones */
void FrankPrimPresent(const void *src) {
    present_entry *pe = reserve(sizeof(present_entry));
    pe->h.type = ENTRY_PRESENT;
    pe->h.state = STATE_PENDING;
    pe->h.size = sizeof(present_entry);
    pe->src = src;
    commit(sizeof(present_entry));
}

/* core 0: fn(a0..a5) on core 1, after everything queued before it, before
 * anything queued after it; non-zero if queued (else the caller runs it).
 * (A plain job is called with 2 more arguments it does not take: harmless
 * in the AAPCS.) */
static int job(void *fn, int rows, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5) {
    if (!enabled)
        return 0;
    job_entry *je = reserve(sizeof(job_entry));
    je->h.nverts = (uint8_t)rows;
    je->h.type = ENTRY_JOB;
    je->h.state = STATE_PENDING;
    je->h.size = sizeof(job_entry);
    je->fn = (frank_job_fn *)fn;
    je->a[0] = a0;
    je->a[1] = a1;
    je->a[2] = a2;
    je->a[3] = a3;
    je->a[4] = a4;
    je->a[5] = a5;
    commit(sizeof(job_entry));
    return 1;
}

int FrankPrimJob(void *fn, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5) {
    return job(fn, 0, a0, a1, a2, a3, a4, a5);
}

/* the same for fn(a0..a5, first row, row step): its rows shared with core 0 */
int FrankPrimJobRows(void *fn, uintptr_t a0, uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4, uintptr_t a5) {
    return job(fn, 1, a0, a1, a2, a3, a4, a5);
}

/* core 0, renderBegin: the block goes through the queue from now on */
void FrankPrimInstall(struct brp_block *block) {
    if (!enabled || block->render == (brp_render_fn *)FrankPrimEnqueue)
        return;
    block->_reserved0 = (void *)block->render;
    block->render = (brp_render_fn *)FrankPrimEnqueue;
}

/* core 0: until everything queued is done, drawing what it may */
static void drain(void) {
    while (q_read != q_write)
        if (!help())
            __asm volatile("wfe");
    help_end();
}

/* core 0, the start of a race frame: the last frame is on screen */
void FrankPrimDrainFrame(void) {
    uint32_t t0 = cg_time_us();
    frame_waiting = 1;
    __asm volatile("sev");
    drain();
    frame_waiting = 0;
    frank_prim_frame_wait_us += cg_time_us() - t0;
}

/* core 0, the library's flush (end of a scene): everything drawn */
volatile int frank_defer_flush;

void FrankPrimDrain(void) {
    uint32_t t0 = cg_time_us();
    drain();
    uint32_t dt = cg_time_us() - t0;
    frank_prim_wait_us += dt;
    frank_wait_drain_us += dt;
}

int frank_prim_slots(void) {
    return nslots;
}

void frank_prim_use_slots(int n) {
    nslots_used = n < 1 ? 1 : n;
}

void FrankPrimEnable(int on) {
    enabled = on;
}

/* core 1: runs what is queued; returns non-zero if it did anything. At
 * most `budget` primitives, so that the caller's other work (the sound
 * mix) is not held up. */
int FrankPrimService(int budget) {
    int did = 0;
    uint32_t t0 = cg_time_us();
    while (budget > 0) {
        uint32_t pos = q_claim;
        if (pos == q_write)
            break;
        /* a frame to show: in the scanout's window, unless core 0 waits */
        entry_header *next = entry_at(pos);
        if (next->type == ENTRY_PRESENT && !frame_waiting && !cg_video_copy_window())
            break;
        entry_header *h = claim(1);
        if (!h)
            break;
        if (h->type == ENTRY_PRESENT) {
            cg_video_show(((present_entry *)h)->src);
        } else if (h->type == ENTRY_JOB) {
            job_entry *je = (job_entry *)h;
            int paired = 0;
            if (je->h.nverts && c0_available) {
                lock();
                if (c0_available) {
                    pair_prim = (prim_entry *)h;
                    dmb();
                    pair_seq++;
                    paired = 1;
                }
                unlock();
            }
            je->fn(je->a[0], je->a[1], je->a[2], je->a[3], je->a[4], je->a[5], 0, paired ? 2 : 1);
            if (paired)
                while (pair_done != pair_seq)
                    __asm volatile("wfe");
        } else {
            draw_core1((prim_entry *)h);
            frank_prim_c1_prims++;
            budget--;
        }
        finish(1, h);
        did = 1;
    }
    if (did)
        frank_prim_busy_us += cg_time_us() - t0;
    return did;
}

#endif
