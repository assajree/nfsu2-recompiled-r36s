/*
 * native_scene.c - native versions of the hottest lifted scene functions on the game thread (R36S).
 *
 * A VM profile of driving (2026-10-22) has no hot simulation function: the simulation tree spreads over
 * hundreds of small functions. The hottest self-contained lifted code is the scene work below. These ports do
 * the same reads, writes and calls in the same order; lifted helpers are called through the guest stack as in
 * the original. The lifted definitions are renamed *_orig (build_guest_vm.sh wrap list).
 *   NFSU2_NATIVE_SCENE=0  lifted functions
 *                      1  native (default)
 *                      2  verify: run both and compare ([NFSU2 SCENE])
 *
 *   sub_00440EA0  bPool allocation (cdecl: pool): free-list head, use counters, optional clearing. An empty
 *                 pool (the grow path) runs the lifted function.
 *   sub_005CE860  queue one render item (cdecl, 9 arguments): when the material's current group has another
 *                 shader, a new group from pool [0x870918] is linked into its bucket (0x870D30 / 0x8712F0 +
 *                 (layer * 23 + shader type) * 8); the item from pool [0x87091C] goes at the group's tail.
 *   sub_005C5600  submit one model (thiscall, 5 arguments): texture swaps on, per solid the frustum test,
 *                 texture and shader choice, sub_005CE860; texture swaps off.
 *   sub_005D6700  walk the scenery tree for one view (thiscall: view): box tests down the nodes (stack of
 *                 nodes with their visibility), sub_005D62C0 for each object of a visible node.
 *   sub_005D62C0  scenery object setup (thiscall, 3 arguments: objIdx, view, vis): precull bitmap, view flags,
 *                 AABB frustum test, apparent pixel-size / LOD selection (sub_005D6220), static and placed
 *                 instance matrix unpack (sub_00401EA0 / sub_005D5F90 / sub_005D5F60) into [view+0x4C].
 *                 Rare animated-rotation or light-flare objects fall back to sub_005D62C0_orig.
 * Verify mode: sub_00440EA0 / sub_005CE860 / sub_005D62C0 write natively with an undo log, undo, run the lifted
 * function and compare every logged address and the registers; sub_005C5600 / sub_005D6700 compute their calls
 * without making them (the texture swap calls are made, then undone by the lifted run's own pair) and compare
 * them with the calls the lifted function makes.
 */
#include "recomp_types.h"
#include "nfs_exe_addr.h"   /* v10 addresses -> the lifted exe's (config/exe_functions.txt) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

extern void sub_00440EA0_orig(void);
extern void sub_005CE860_orig(void);
extern void sub_005C5600_orig(void);
extern void sub_005D6700_orig(void);
extern void sub_005D62C0_orig(void);
extern void sub_005BC010(void);   /* frustum test (native_math.c) */
extern int nfs_frustum_direct(uint32_t self, uint32_t A, uint32_t B, uint32_t Mx, uint32_t* out);
extern void sub_00490560(void);   /* texture swaps on */
extern void sub_00488DD0(void);   /* texture swaps off */
extern uint32_t getD3D9PresentCount(void);
extern float nfs_effective_draw_dist(void);
#define M8(a) (*(uint8_t*)ADDR(a))
#define M16(a) (*(uint16_t*)ADDR(a))
#define M32(a) (*(uint32_t*)ADDR(a))
#define MF(a) (*(float*)ADDR(a))

static int g_mode = -1;
static inline int mode(void) {
    if (g_mode < 0) { const char* e = getenv("NFSU2_NATIVE_SCENE"); g_mode = e ? atoi(e) : 1; }
    return g_mode;
}
static int g_potato = -1;
static float g_potato_near_override = -2.0f;  /* -2 uninit, -1 auto (0.60 * effDist), >=0 env override */
static float g_potato_near_dist = 80.0f;
static inline int potatoLevel(void) {
    if (g_potato < 0) {
        const char* e = getenv("NFSU2_POTATO");
        g_potato = e ? atoi(e) : 0;
        if (g_potato < 0) g_potato = 0;
        if (g_potato > 3) g_potato = 3;
    }
    return g_potato;
}
static inline void updatePotatoNearDist(int potato) {
    if (potato <= 0) return;
    if (g_potato_near_override < -1.5f) {
        const char* e = getenv("NFSU2_POTATO_NEAR_DIST");
        if (e && e[0]) {
            const float v = (float)atof(e);
            g_potato_near_override = v >= 0.0f ? v : -1.0f;
        } else {
            g_potato_near_override = -1.0f;
        }
    }
    if (g_potato_near_override >= 0.0f) {
        g_potato_near_dist = g_potato_near_override;
        return;
    }
    const float eff = nfs_effective_draw_dist();
    if (eff > 0.0f) {
        g_potato_near_dist = eff * 0.60f;
    } else {
        static const float kFallback[4] = {0.0f, 80.0f, 55.0f, 35.0f};
        g_potato_near_dist = kFallback[potato];
    }
}
/* NFSU2_SCENE_TIMING=1: time per call of sub_005C5600 and sub_005D6700 (callees included), lifted or native,
 * with the generic timer; printed every 600 frames ([NFSU2 SCENE] timing) */
static int g_timing = -1;
static uint64_t tTicks[2], tCalls[2];
static inline uint64_t ticks(void) { uint64_t v; __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v)); return v; }
static inline int timing(void) {
    if (g_timing < 0) { const char* e = getenv("NFSU2_SCENE_TIMING"); g_timing = e && e[0] == '1'; }
    return g_timing;
}
static void timingReport(void) {
    static uint32_t f;
    const uint32_t now = getD3D9PresentCount();
    if (now == f) return;
    f = now;
    if (now % 600 || !tCalls[0]) return;
    uint64_t freq; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    printf("[NFSU2 SCENE] timing (%s): model %llu calls %.3f us/call, walk %llu calls %.3f us/call\n", mode() ? "native" : "lifted",
           (unsigned long long)tCalls[0], tTicks[0] * 1e6 / freq / tCalls[0], (unsigned long long)tCalls[1], tCalls[1] ? tTicks[1] * 1e6 / freq / tCalls[1] : 0.0);
}

/* ---- guest calls ---- */
static inline void push32(uint32_t v) { g_esp -= 4; M32(g_esp) = v; }
/* thiscall / stdcall: the callee pops its arguments */
static inline uint32_t calleePops(void (*fn)(void), uint32_t self, int n, const uint32_t* a) {
    for (int i = n - 1; i >= 0; --i) push32(a[i]);
    push32(RECOMP_RETADDR);
    g_ecx = self;
    fn();
    return g_eax;
}
static inline uint32_t frustum(uint32_t self, uint32_t mn, uint32_t mx, uint32_t xform) {
    uint32_t r;
    if (nfs_frustum_direct(self, mn, mx, xform, &r)) return r;
    const uint32_t a[3] = {mn, mx, xform};
    return calleePops(sub_005BC010, self, 3, a);
}

/* ---- verify support ---- */
static uint32_t vCalls[5], vBad[5];
static const char* const vName[5] = {"pool", "item", "model", "walk", "obj"};
static void verifyReport(void) {
    static uint32_t f;
    const uint32_t now = getD3D9PresentCount();
    if (now == f) return;
    f = now;
    if (now % 600 == 0)
        printf("[NFSU2 SCENE] verify: pool %u/%u bad, item %u/%u, model %u/%u, walk %u/%u, obj %u/%u\n",
               vCalls[0], vBad[0], vCalls[1], vBad[1], vCalls[2], vBad[2], vCalls[3], vBad[3], vCalls[4], vBad[4]);
}
static void bad(int k, const char* what, uint32_t a, uint32_t native, uint32_t lifted) {
    if (vBad[k]++ < 12) printf("[NFSU2 SCENE] %s mismatch: %s %08x native %08x lifted %08x\n", vName[k], what, a, native, lifted);
}
/* write log (verify): native writes, then undone before the lifted run */
#define WLOG_MAX 16384
static struct { uint32_t a, old, val; } wlog[WLOG_MAX];
static int nlog = -1;   /* -1: not logging */
static inline void W32(uint32_t a, uint32_t v) {
    if (__builtin_expect(nlog >= 0, 0) && nlog < WLOG_MAX) { wlog[nlog].a = a; wlog[nlog].old = M32(a); wlog[nlog].val = v; ++nlog; }
    M32(a) = v;
}
static void undoLog(void) { for (int i = nlog - 1; i >= 0; --i) M32(wlog[i].a) = wlog[i].old; }
static void checkLog(int k, int nl) {
    if (nl >= WLOG_MAX) { bad(k, "write log full", 0, 0, 0); return; }
    /* the last native write of each address against the lifted function's result */
    for (int i = 0; i < nl; ++i) {
        int last = 1;
        for (int j = i + 1; j < nl; ++j) if (wlog[j].a == wlog[i].a) { last = 0; break; }
        if (last && M32(wlog[i].a) != wlog[i].val) bad(k, "write", wlog[i].a, wlog[i].val, M32(wlog[i].a));
    }
}

/* ---- bPool ---- */
static inline uint32_t poolAlloc(uint32_t pool) {   /* the free list is not empty */
    const uint32_t blk = M32(pool + 0x10);
    const uint32_t next = M32(blk);
    const uint32_t cnt = M32(pool + 0x18) + 1;
    if ((int32_t)cnt > (int32_t)M32(pool + 0x1C)) W32(pool + 0x1C, cnt);
    W32(pool + 0x18, cnt);
    W32(pool + 0x10, next);
    if (M8(pool + 0x14) & 2) {
        const int32_t n = (int32_t)M32(pool + 0x28) >> 2;
        for (int32_t i = 0; i < n; ++i) W32(blk + 4u * (uint32_t)i, 0);
    }
    return blk;
}
/* ecx as the original leaves it: the next block, or the clearing loop's count */
static inline uint32_t poolEcx(uint32_t pool, uint32_t next) {
    if (!(M8(pool + 0x14) & 2)) return next;
    const int32_t n = (int32_t)M32(pool + 0x28) >> 2;
    return n > 0 ? 0 : (uint32_t)n;
}
void sub_00440EA0(void) {
    const int m = mode();
    const uint32_t pool = M32(g_esp + 4);
    if (m == 0 || !M32(pool + 0x10)) { sub_00440EA0_orig(); return; }
    const uint32_t next = M32(M32(pool + 0x10));
    if (m == 2) {
        nlog = 0;
        const uint32_t blk = poolAlloc(pool);
        const uint32_t ecx = poolEcx(pool, next);
        const int nl = nlog;
        undoLog();
        nlog = -1;
        sub_00440EA0_orig();
        ++vCalls[0];
        checkLog(0, nl);
        if (g_eax != blk) bad(0, "eax", pool, blk, g_eax);
        if (g_ecx != ecx) bad(0, "ecx", pool, ecx, g_ecx);
        verifyReport();
        return;
    }
    const uint32_t blk = poolAlloc(pool);
    g_eax = blk; g_edx = blk; g_ecx = poolEcx(pool, next);
    g_esp += 4;
}

/* ---- render items ---- */
#define CAP_MAX 1024
static int capItems = 0;   /* verify of sub_005C5600: record the item calls */
static uint32_t capList[CAP_MAX][9]; static int capN;
static uint32_t capDbg[CAP_MAX][3];   /* verify diagnostics: blend/type/flag/k, sel, s before the last rules */
extern volatile int g_nfsInCarQueue;
static struct { uint32_t it; uint32_t gen; } g_carItems[2048];
static uint32_t g_carItemGen = 1u;
static inline uint32_t carItemHash(uint32_t it) {
    return ((it * 2654435761u) >> 21) & 2047u;
}
void nfs_car_items_reset(void) {
    if (++g_carItemGen == 0u) {
        memset(g_carItems, 0, sizeof g_carItems);
        g_carItemGen = 1u;
    }
}
static inline void markCarItem(uint32_t it) {
    const uint32_t g = g_carItemGen;
    const uint32_t h = carItemHash(it);
    for (int i = 0; i < 16; ++i) {
        const uint32_t slot = (h + (uint32_t)i) & 2047u;
        if (g_carItems[slot].gen != g || g_carItems[slot].it == it) {
            g_carItems[slot].it = it;
            g_carItems[slot].gen = g;
            return;
        }
    }
}
static inline void unmarkCarItem(uint32_t it) {
    const uint32_t g = g_carItemGen;
    const uint32_t h = carItemHash(it);
    for (int i = 0; i < 16; ++i) {
        const uint32_t slot = (h + (uint32_t)i) & 2047u;
        if (g_carItems[slot].gen == g && g_carItems[slot].it == it) {
            g_carItems[slot].gen = 0u;
            return;
        }
    }
}
int nfs_is_car_item(uint32_t it) {
    const uint32_t g = g_carItemGen;
    const uint32_t h = carItemHash(it);
    for (int i = 0; i < 16; ++i) {
        const uint32_t slot = (h + (uint32_t)i) & 2047u;
        if (g_carItems[slot].gen == g && g_carItems[slot].it == it) return 1;
    }
    return 0;
}

static void addItemNative(const uint32_t* a) {
    const uint32_t solid = a[0], shader = a[3], mat = a[4];
    const uint32_t matData = M32(mat);
    const uint32_t cur = M32(matData + 0x1C);
    if (!cur || M32(cur + 0x14) != shader) {
        const uint32_t g = poolAlloc(M32(0x870918));
        W32(g + 0x18, g + 0x18); W32(g + 0x1C, g + 0x18);
        W32(g + 0x10, mat); W32(g + 8, 0); W32(g + 0xC, 0);
        W32(matData + 0x1C, g);
        const uint32_t idx = (uint32_t)((int32_t)(int8_t)M8(mat + 0x51) * 0x17) + M32(shader + 4);
        const uint32_t bucket = idx * 8 + (M8(mat + 0x54) ? 0x8712F0u : 0x870D30u);
        const uint32_t tail = M32(bucket + 4);
        W32(tail, g); W32(bucket + 4, g); W32(g + 4, tail); W32(g, bucket);
        W32(0x87094C, M32(0x87094C) + 1);
    }
    const uint32_t grp = M32(matData + 0x1C);
    const uint32_t it = poolAlloc(M32(0x87091C));
    if (g_nfsInCarQueue > 0) markCarItem(it);
    else unmarkCarItem(it);
    W32(it + 0x10, a[1]); W32(it + 0x14, a[2]); W32(it + 0x1C, a[6]); W32(it + 0x20, a[7]);
    W32(it + 8, solid); W32(it + 0xC, 0); W32(it + 0x24, a[5]); W32(it + 0x18, shader); W32(it + 0x28, a[8]);
    const uint32_t tail = M32(grp + 0x1C);
    W32(tail, it); W32(grp + 0x1C, it); W32(it, grp + 0x18); W32(it + 4, tail);
    const uint32_t cnt = M32(grp + 8) + 1, acc = M32(grp + 0xC);
    W32(grp + 0x14, shader); W32(grp + 8, cnt);
    const uint32_t add = M32(solid + 0xC);
    W32(grp + 0xC, acc + add);
    g_eax = acc + add; g_ecx = cnt; g_edx = add;
}
void sub_005CE860(void) {
    const int m = mode();
    uint32_t a[9];
    for (int i = 0; i < 9; ++i) a[i] = M32(g_esp + 4 + 4u * (uint32_t)i);
    if (capItems && capN < CAP_MAX) memcpy(capList[capN++], a, sizeof a);
    if (m == 0) { sub_005CE860_orig(); return; }
    /* an empty pool (grow path), or one pool for both: the lifted function */
    const uint32_t matData = M32(a[4]), cur = M32(matData + 0x1C);
    const int needGroup = !cur || M32(cur + 0x14) != a[3];
    const uint32_t poolG = M32(0x870918), poolI = M32(0x87091C);
    if ((needGroup && (!M32(poolG + 0x10) || poolG == poolI)) || !M32(poolI + 0x10)) {
        sub_005CE860_orig();
        if (g_nfsInCarQueue > 0) {
            const uint32_t grp = M32(M32(a[4]) + 0x1C);
            if (grp) {
                const uint32_t tailIt = M32(grp + 0x1C);
                if (tailIt && tailIt != grp + 0x18) markCarItem(tailIt);
            }
        }
        return;
    }
    if (m == 2) {
        nlog = 0;
        addItemNative(a);
        const uint32_t eax = g_eax, ecx = g_ecx, edx = g_edx;
        const int nl = nlog;
        undoLog();
        nlog = -1;
        sub_005CE860_orig();
        ++vCalls[1];
        checkLog(1, nl);
        if (g_eax != eax || g_ecx != ecx || g_edx != edx) bad(1, "registers", a[0], eax ^ ecx ^ edx, g_eax ^ g_ecx ^ g_edx);
        verifyReport();
        return;
    }
    addItemNative(a);
    g_esp += 4;   /* ret (cdecl) */
}

/* ---- sub_005C5600: submit one model ---- */
static uint32_t jumpShader[4];   /* the switch at 0x5C57D7 (shader type 0..3 -> shader slot) */
static void initJumpShader(void) {
    if (jumpShader[0]) return;
    for (uint32_t k = 0; k < 4; ++k) {
        const uint32_t t = M32(NFS_VA(0x005C58B8) + 4 * k);
        jumpShader[k] = t == NFS_VA(0x005C57DE) ? 0x86EB4C : t == NFS_VA(0x005C57E6) ? 0x86EB50 :
                        t == NFS_VA(0x005C5813) ? 0x86EB58 : t == NFS_VA(0x005C581B) ? 0x86EB54 : 0;
    }
}
extern int nfs_car_detail_active(void);
extern int nfs_car_detail_filter_model(uint32_t model, uint32_t* flags, uint32_t solidCount);

/* dry: no item calls (recorded into capList) and no write of [M+0x38]; returns 0 when the model had nothing */
static int modelSubmit(uint32_t self, uint32_t sp, int dry, uint32_t* m38Out) {
    /* arguments: a0 the model instance, a1 its matrix, a2 the light context, a3 flags (its slot then holds the
     * chosen shader), a4 passed on to every item */
    const uint32_t a0 = M32(sp + 4), a1 = M32(sp + 8), a2 = M32(sp + 0xC), a4 = M32(sp + 0x14);
    uint32_t flags = M32(sp + 0x10);
    const uint32_t P = M32(a0 + 0xC);
    if (!P) return 0;
    const uint32_t M = M32(P);
    if (!dry && nfs_car_detail_active() > 0) {
        if (nfs_car_detail_filter_model(a0, &flags, M32(M + 0x10))) {
            *m38Out = 0;
            return 1;
        }
    }
    const uint32_t typ = M32(M32(M + 0x3C) + 4);
    uint32_t m38 = M32(M + 0x38);
    if ((flags & 0x200) && M32(0x870CC4)) m38 = M32(0x870CD4) ? 0x7FF090u : 0x7FF0B4u;
    else if (!M32(0x870CD4)) m38 = 0x7FF0D8u;
    if (!dry) M32(M + 0x38) = m38;
    const int flagX = M8(0x8707CD) && M32(M32(0x870848)) == 0;
    uint32_t sel = M32(M + 0x3C);
    if (m38) {
        const uint32_t e = M32(m38 + typ * 4);
        if (e != 0xFFFFFFFFu) sel = M32(0x86EB28 + e * 4);
        m38 = 0;
        if (!dry) M32(M + 0x38) = 0;
    }
    *m38Out = m38;
    if (M32(a0 + 0x10)) calleePops(sub_00490560, a0, 0, NULL);
    if (M32(a0 + 8) == 0xBE43EDBBu && M32(0x8A1C8C) == 4 && M32(0x870D14)) sel = M32(0x86EB78);   /* sub_0060FB70 */
    if (M32(sel + 0x10) == 0) goto done;
    if (M32(M32(0x870848)) && M32(sel + 4) != 5) sel = M32(0x86EB44);
    if ((int32_t)M32(M + 0x10) <= 0) goto done;
    initJumpShader();
    uint32_t light = a2;   /* ebx: a2, or [this+0x54] once a type-5 shader comes without one */
    for (int32_t i = 0; i < (int32_t)M32(M + 0x10); ++i) {
        const uint32_t solid = M32(M + 0x14) + (uint32_t)i * 0x3C;
        if (!(flags & 4) && !(M8(solid + 0x38) & 1) && !frustum(self, solid, solid + 0x10, a1)) continue;
        const uint32_t mat = M32(M32(P + 0x2C) + (uint32_t)M8(solid + 0x1C) * 8 + 4);
        if (M32(mat + 0x24) == M32(0x870A18)) continue;
        const uint8_t ti = M8(solid + 0x20);
        const uint32_t tex = ti == 0xFF ? M32(0x7F399C) : M32(M32(P + 0x3C) + (uint32_t)ti * 8 + 4);   /* sub_0048AC20 */
        const uint8_t blend = M8(mat + 0x56);
        uint32_t s = sel;
        if (blend == 2 && (M32(s + 4) == 1 || M32(s + 4) == 0)) s = M32(0x86EB44);
        if (flagX) {
            if (blend != 2 && (typ == 2 || typ == 3)) {
                const uint32_t k = M32(s + 4);
                if (k <= 3 && jumpShader[k]) s = M32(jumpShader[k]);
            } else {
                const uint32_t k = M32(s + 4);
                int tail = blend == 0;   /* 0x5C5808 directly */
                if (!tail) {
                    if (k == 0) s = M32(0x86EB5C);
                    else if (k == 1 || k == 7) s = M32(0x86EB60);
                    else tail = 1;
                }
                if (tail) { if (k == 2) s = M32(0x86EB54); else if (k == 3) s = M32(0x86EB58); }
            }
        }
        if (M32(s + 4) == 5 && !light) light = M32(self + 0x54);
        { const uint32_t h = M32(mat + 0x24); if (h == 0x06D57415u || h == 0xBD3D01A8u) s = M32(0x86EB80); }
        const uint32_t args[9] = {solid, P, M32(solid + 0x38), s, mat, a1, light, tex, a4};
        if (dry) { if (capN < CAP_MAX) { capDbg[capN][0] = (uint32_t)blend << 24 | (typ & 0xFF) << 16 | (uint32_t)flagX << 8 | (M32(sel + 4) & 0xFF); capDbg[capN][1] = sel; capDbg[capN][2] = M32(mat + 0x24); memcpy(capList[capN++], args, sizeof args); } }
        else {
            for (int k = 8; k >= 0; --k) push32(args[k]);
            push32(RECOMP_RETADDR);
            sub_005CE860();
            g_esp += 36;
        }
    }
done:
    calleePops(sub_00488DD0, a0, 0, NULL);
    return 1;
}
static uint32_t verList[CAP_MAX][9], verDbg[CAP_MAX][3];
static void modelEntry(void) {
    const int m = mode();
    if (m == 0) { sub_005C5600_orig(); return; }
    const uint32_t self = g_ecx, sp = g_esp;
    if (m == 2) {
        uint32_t m38 = 0;
        const uint32_t P = M32(M32(sp + 4) + 0xC);
        capN = 0;
        const int had = modelSubmit(self, sp, 1, &m38);
        const int n = capN;
        memcpy(verList, capList, sizeof(capList[0]) * (size_t)n);
        memcpy(verDbg, capDbg, sizeof(capDbg[0]) * (size_t)n);
        g_ecx = self; g_esp = sp;
        capN = 0; capItems = 1;
        sub_005C5600_orig();
        capItems = 0;
        ++vCalls[2];
        if (n != capN) bad(2, "item count", P, (uint32_t)n, (uint32_t)capN);
        else for (int i = 0; i < n; ++i) for (int k = 0; k < 9; ++k)
            if (verList[i][k] != capList[i][k]) {
                if (vBad[2] < 12) printf("[NFSU2 SCENE] model item %d: blend/type/flag/k %08x sel %08x mat+24 %08x\n", i, verDbg[i][0], verDbg[i][1], verDbg[i][2]);
                bad(2, "item argument", (uint32_t)(i * 16 + k), verList[i][k], capList[i][k]); i = n; break; }
        if (had && M32(M32(P) + 0x38) != m38) bad(2, "[M+0x38]", P, m38, M32(M32(P) + 0x38));
        verifyReport();
        return;
    }
    uint32_t m38;
    if (!modelSubmit(self, sp, 0, &m38)) g_eax = 0;
    g_esp = sp + 0x18;   /* ret 0x14 */
}

/* ---- sub_005D62C0: scenery object setup & sub_005D6700: scenery tree walk ---- */
static int capWalk = 0;
static uint32_t walkList[CAP_MAX][4]; static int walkN;
/* sub_005D6220(view, pos, rad): apparent pixel size of a bounding sphere */
static int32_t pixelSize(uint32_t view, uint32_t pos, float rad, double* outD2) {
    const double r = (double)rad;
    const double dx = (double)MF(pos)     - (double)MF(view + 0x60);
    const double dy = (double)MF(pos + 4) - (double)MF(view + 0x64);
    const double dz = (double)MF(pos + 8) - (double)MF(view + 0x68);
    double dot = dz * (double)MF(view + 0x78);
    dot += dy * (double)MF(view + 0x74);
    dot += dx * (double)MF(view + 0x70);
    if (-r > dot) return 0;
    const double d2 = (dx * dx + dz * dz) + dy * dy;
    if (outD2) *outD2 = d2;
    const float dist = (float)(sqrt(d2) - r);
    double s = (double)MF(view + 0x80);
    if ((double)dist > r) {
        s /= (double)dist;
        s *= r;
    }
    if (!(s == s)) return 0;
    if (s >= 9223372036854775808.0) return (int32_t)(uint32_t)INT64_MAX;
    if (s < -9223372036854775808.0) return (int32_t)(uint32_t)INT64_MIN;
    return (int32_t)(uint32_t)(int64_t)s;
}
/* returns 1 if handled natively, 0 if rare animated-rotation / flare path should run sub_005D62C0_orig */
static int sceneObject(uint32_t self, uint32_t objIdx, uint32_t view, uint32_t vis) {
    const uint32_t obj = M32(self + 0x20) + (objIdx << 6);
    const int32_t visIdx = (int32_t)M32(view + 0x84);
    if (visIdx >= 0) {
        const uint32_t byteOff = (M32(obj + 0x1C) << 7) + (uint32_t)(visIdx >> 3);
        if (M8(M32(self + 0x30) + byteOff) & (uint8_t)(1u << (visIdx & 7))) return 1;
    }
    if (M8(view + 0x44) & (uint8_t)(M16(obj + 0x1A) ^ 0x60u)) return 1;
    const uint32_t info = M32(self + 0x18) + (uint32_t)((int32_t)(int16_t)M16(obj + 0x18) * 0x44);
    if (vis == 1) {
        vis = frustum(M32(view + 0x40), obj, obj + 0xC, 0);
        if (!vis) return 1;
    }
    const float rad = (float)(6.0 + (double)MF(info + 0x3C));
    double d2 = 0.0;
    const int potato = potatoLevel();
    const int32_t pix = pixelSize(view, obj + 0x20, rad, potato > 0 ? &d2 : NULL);
    if (pix <= 1) return 1;
    const uint32_t vflags = M32(view + 0x44);
    if (potato >= 3 && (vflags & 0x1800u) && M32(0x00870CB8u) == 0u) return 1;
    uint32_t model = 0;
    if (vflags & 0x1800u) {
        if (pix < 0x20) return 1;
        model = M32(info + ((M8(obj + 0x1B) & 4) ? 0x34u : 0x38u));
    } else if (vflags & 0x20u) {
        if (pix < 0x10) return 1;
        model = M32(info + 0x34);
    } else if ((int32_t)M32(0x8707DC) >= 3) {
        if (pix < 0x17) return 1;
        model = M32(info + 0x34);
    } else if (potato > 0) {
        static const int32_t minPix[4] = {0x11, 24, 30, 36};
        if (pix < minPix[potato]) return 1;
        const double nearD = (double)g_potato_near_dist + (double)rad;
        if (g_potato_near_dist <= 0.0f || d2 <= nearD * nearD) {
            model = M32(info + 0x34);
            if (!model) model = M32(info + 0x38);
            if (!model) {
                model = M32(info + 0x30);
                if (model) {
                    static uint32_t s_lod0Fallback = 0;
                    if (s_lod0Fallback++ < 8)
                        printf("[NFSU2 POTATO] LOD0 fallback (no 0x34/0x38): info=%08x model=%08x rad=%.1f\n", info, model, rad);
                }
            }
        } else {
            model = M32(info + 0x38);
            if (!model) model = M32(info + 0x34);
            if (!model) {
                model = M32(info + 0x30);
                if (model) {
                    static uint32_t s_lod0FallbackFar = 0;
                    if (s_lod0FallbackFar++ < 8)
                        printf("[NFSU2 POTATO] LOD0 far fallback (no 0x38/0x34): info=%08x model=%08x rad=%.1f\n", info, model, rad);
                }
            }
        }
    } else {
        if (pix < 0x11) return 1;
        const uint32_t m0 = M32(info + 0x30);
        double v = 0.0;
        if (m0) {
            const uint32_t c = M32(m0 + 0xC);
            if (c) {
                if ((int16_t)M16(c + 0x14) < 0x28) {
                    v = 4.0;
                } else {
                    const double c94 = (double)MF(c + 0x94);
                    if (c94 > 0.0) {
                        v = (double)MF(c + 0x98);
                        if (v < 6.0) v = 6.0;
                        v = (double)pix / v;
                    }
                }
            }
        }
        const uint32_t cf4 = M32(0x870CF4);
        if (v >= 4.0 && (cf4 == 2 || cf4 == 3)) model = m0;
        else model = M32(info + 0x34);
    }
    if (!model) return 1;
    if (M8(obj + 0x1B) & 1) {
        const uint32_t cur = M32(view + 0x4C);
        if (cur < M32(view + 0x50)) {
            W32(view + 0x4C, cur + 0xC);
            W32(cur, model + vis);
            W32(cur + 4, 0);
            W32(cur + 8, obj);
        }
        return 1;
    }
    const uint32_t p = M32(model + 0xC);
    if ((vflags & 0x4000u) && p && (int8_t)M8(p + 0xE) < 0) return 0;
    const uint32_t v40 = M32(view + 0x40);
    if ((v40 == 0x832E50u || v40 == 0x832EC0u) && p && M32(p + 0x80) && M8(p + 0x1B)) return 0;
    const uint32_t mat = M32(0x82DA5C);
    if (mat + 0x40u >= M32(0x82DA60)) {
        W32(0x82DA6C, 1);
        W32(0x82DA70, M32(0x82DA70) + 0x40u);
        return 1;
    }
    W32(0x82DA5C, mat + 0x40u);
    for (uint32_t r = 0; r < 3; ++r) {
        for (uint32_t c = 0; c < 3; ++c) {
            float fv = (float)((double)(int16_t)M16(obj + 0x2C + r * 6 + c * 2) * 0.0001220703125);
            if (r == 2 && c == 2 && (vflags & 0x800u)) fv = -fv;
            uint32_t bits;
            memcpy(&bits, &fv, 4);
            W32(mat + r * 16 + c * 4, bits);
        }
        W32(mat + r * 16 + 12, 0);
    }
    W32(mat + 0x30, M32(obj + 0x20));
    W32(mat + 0x34, M32(obj + 0x24));
    W32(mat + 0x38, M32(obj + 0x28));
    W32(mat + 0x3C, 0x3F800000u);
    const uint32_t cur = M32(view + 0x4C);
    if (cur >= M32(view + 0x50)) return 1;
    W32(view + 0x4C, cur + 0xC);
    W32(cur, model + vis);
    W32(cur + 4, mat);
    W32(cur + 8, obj);
    return 1;
}
void sub_005D62C0(void) {
    const uint32_t self = g_ecx, sp = g_esp;
    const uint32_t objIdx = M32(sp + 4), view = M32(sp + 8), vis = M32(sp + 12);
    if (capWalk && walkN < CAP_MAX) {
        walkList[walkN][0] = self; walkList[walkN][1] = objIdx; walkList[walkN][2] = view; walkList[walkN][3] = vis;
        ++walkN;
    }
    const int m = mode();
    if (m == 0) { sub_005D62C0_orig(); return; }
    if (m == 2) {
        nlog = 0;
        const int handled = sceneObject(self, objIdx, view, vis);
        const uint32_t v4c = M32(view + 0x4C), da5c = M32(0x82DA5C);
        const int nl = nlog;
        undoLog();
        nlog = -1;
        g_ecx = self; g_esp = sp;
        sub_005D62C0_orig();
        if (handled) {
            ++vCalls[4];
            checkLog(4, nl);
            if (M32(view + 0x4C) != v4c) bad(4, "view+4c", objIdx, v4c, M32(view + 0x4C));
            if (M32(0x82DA5C) != da5c) bad(4, "82da5c", objIdx, da5c, M32(0x82DA5C));
        }
        verifyReport();
        return;
    }
    if (!sceneObject(self, objIdx, view, vis)) {
        g_ecx = self; g_esp = sp;
        sub_005D62C0_orig();
        return;
    }
    g_esp = sp + 16;   /* ret 0xc */
}
#define WALK_MAX 256
extern void nfs_particle_set_cam(float x, float y, float z);

static void sceneWalk(uint32_t self, uint32_t view, int dry) {
    if (!dry && view && M32(view + 0x84u) == 1u) {
        nfs_particle_set_cam(MF(view + 0x60u), MF(view + 0x64u), MF(view + 0x68u));
    }
    updatePotatoNearDist(potatoLevel());
    uint32_t node[WALK_MAX]; uint8_t vis[WALK_MAX];
    int n = 1;
    node[0] = M32(self + 0x28); vis[0] = 1;
    while (n > 0) {
        --n;
        const uint32_t nd = node[n];
        uint32_t v = vis[n];
        if (v == 1) v = frustum(M32(view + 0x40), nd, nd + 0xC, 0) & 0xFF;
        if (!v) continue;
        const int32_t count = (int16_t)M16(nd + 0x18);
        for (int32_t j = 0; j < count; ++j) {
            const int32_t c = (int16_t)M16(nd + 0x1A + 2u * (uint32_t)j);
            if (c >= 0) {
                if (dry) {
                    if (walkN < CAP_MAX) { walkList[walkN][0] = self; walkList[walkN][1] = (uint32_t)c; walkList[walkN][2] = view; walkList[walkN][3] = v; ++walkN; }
                } else if (!sceneObject(self, (uint32_t)c, view, v)) {
                    const uint32_t a[3] = {(uint32_t)c, view, v};
                    calleePops(sub_005D62C0_orig, self, 3, a);
                }
            } else if (n < WALK_MAX) {
                node[n] = M32(self + 0x28) - (uint32_t)(c * 36);
                vis[n] = (uint8_t)v;
                ++n;
            }
        }
    }
}
static uint32_t walkVer[CAP_MAX][4];
static void walkEntry(void) {
    const int m = mode();
    if (m == 0) { sub_005D6700_orig(); return; }
    const uint32_t self = g_ecx, sp = g_esp, view = M32(sp + 4);
    if (m == 2) {
        walkN = 0;
        sceneWalk(self, view, 1);
        const int n = walkN;
        memcpy(walkVer, walkList, sizeof(walkList[0]) * (size_t)n);
        g_ecx = self; g_esp = sp;
        walkN = 0; capWalk = 1;
        sub_005D6700_orig();
        capWalk = 0;
        ++vCalls[3];
        if (n != walkN) bad(3, "object count", self, (uint32_t)n, (uint32_t)walkN);
        else for (int i = 0; i < n; ++i) for (int k = 0; k < 4; ++k)
            if (walkVer[i][k] != walkList[i][k]) { bad(3, "object call", (uint32_t)(i * 16 + k), walkVer[i][k], walkList[i][k]); i = n; break; }
        verifyReport();
        return;
    }
    sceneWalk(self, view, 0);
    g_esp = sp + 8;   /* ret 4 */
}

void sub_005C5600(void) {
    if (!timing()) { modelEntry(); return; }
    const uint64_t t = ticks(); modelEntry(); tTicks[0] += ticks() - t; ++tCalls[0]; timingReport();
}
void sub_005D6700(void) {
    if (!timing()) { walkEntry(); return; }
    const uint64_t t = ticks(); walkEntry(); tTicks[1] += ticks() - t; ++tCalls[1]; timingReport();
}
