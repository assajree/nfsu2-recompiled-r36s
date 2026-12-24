/*
 * hud_half.c - draw the front-end/HUD renderer at half rate while driving (R36S).
 *
 * sub_005361B0 (called from sub_00537550, the FEng render) draws the HUD: ~200 textured quads, ~8% of
 * the game thread in a race. While driving it runs every other frame; on the frames in between, the
 * D3D9 calls it made last time are replayed natively (d3d9_render_thread.inc, hudRecordBegin, hudReplay), so
 * the HUD is still drawn every frame but its contents update at 15 Hz. Menus are not affected.
 * NFSU2_HUD_HALF=0 turns it off.
 */
#include "recomp_types.h"
#include "nfs_exe_addr.h"   /* v10 addresses -> the lifted exe's (config/exe_functions.txt) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern void sub_005361B0_orig(void);
extern void nfsHudRecordBegin(void);
extern void nfsHudRecordEnd(void);
extern int nfsHudReplay(void);
extern int nfsGuestDriving(void);
extern uint32_t getD3D9PresentCount(void);

/*
 * ---- Lazy effect passes in the HUD (NFSU2_HUD_LAZY: 1 default, 0 off, 2 verify) ----
 * Every HUD quad (sub_005C4CF0) does CommitChanges, BeginPass(0), DrawPrimitiveUP, EndPass on the same
 * D3DX effect; BeginPass re-emits every state and constant of the pass (~2/3 of the HUD's time). While the
 * HUD runs, EndPass is deferred, and a following BeginPass of the same effect and pass becomes a
 * CommitChanges inside the still-open pass, unless a device state that the pass sets was changed in
 * between (the bridge watches them: nfsPassWatch) or anything else happened (another effect, Begin/End,
 * synchronous calls, Present). Verify (2): after each such CommitChanges the pass is re-begun and its device
 * calls must all be redundant (counted otherwise). Outside the HUD the overrides call the D3DX methods.
 */
extern void sub_006644A6(void); extern void sub_0066A9F6(void); extern void sub_0066A93B(void);
extern void sub_0065AAEC(void); extern void sub_0065AA06(void);
extern int nfs_fx_setup_mode(void);
extern int nfs_fx_commit_changes(uint32_t fx);
__attribute__((weak)) void nfsPassWatch(int mode) { (void)mode; }   /* d3d9_render_thread.inc */
__attribute__((weak)) int nfsPassConflict(void) { return 1; }
extern uint64_t nfsD3dPushedCount(void);
static int lazyMode = -1, lazyActive;
static uint32_t pFx, pPass; static int pOpen, pPending;
static uint32_t stLazyCommits, stLazyReal, stLazyConflicts, stLazyChecked, stLazyMissed;
int nfs_fx_lazy_enabled(void) {
    if (lazyMode < 0) { const char* e = getenv("NFSU2_HUD_LAZY"); lazyMode = e ? atoi(e) : 1; }
    return lazyMode != 0;
}
static inline void push32h(uint32_t v) { g_esp -= 4; *(uint32_t*)ADDR(g_esp) = v; }
static void realEndPass(uint32_t fx) { push32h(fx); push32h(RECOMP_RETADDR); sub_0065AAEC(); }
static void flushPending(void) {
    if (pPending) { pPending = 0; nfsPassWatch(0); realEndPass(pFx); }
    pOpen = 0;
}
void nfs_fx_lazy_begin_pass(void) {
    const uint32_t fx = *(const uint32_t*)ADDR(g_esp + 4), pass = *(const uint32_t*)ADDR(g_esp + 8);
    if (lazyActive && pPending && fx == pFx && pass == pPass) {
        pPending = 0;
        const int conflict = nfsPassConflict();
        nfsPassWatch(0);
        if (!conflict) {
            if (nfs_fx_setup_mode() != 1 || !nfs_fx_commit_changes(fx)) {
                push32h(fx); push32h(RECOMP_RETADDR); sub_0066A93B();          /* CommitChanges */
            }
            if (lazyMode == 2) {
                realEndPass(fx);
                const uint64_t p0 = nfsD3dPushedCount();
                push32h(pass); push32h(fx); push32h(RECOMP_RETADDR); sub_0066A9F6();
                const uint32_t missed = (uint32_t)(nfsD3dPushedCount() - p0);
                ++stLazyChecked; stLazyMissed += missed;
                if (missed) { static int shown; if (shown++ < 10) printf("[NFSU2 HUD] lazy pass: BeginPass after CommitChanges still changed %u device states\n", missed); }
            }
            ++stLazyCommits;
            g_eax = 0; g_esp += 12; return;
        }
        ++stLazyConflicts;
        realEndPass(pFx); pOpen = 0;
    } else if (pPending) flushPending();
    if (!lazyActive) { sub_0066A9F6(); return; }
    nfsPassWatch(1);
    sub_0066A9F6();
    nfsPassWatch(0);
    ++stLazyReal;
    pFx = fx; pPass = pass; pOpen = g_eax == 0;
}
void nfs_fx_lazy_end_pass(void) {
    const uint32_t fx = *(const uint32_t*)ADDR(g_esp + 4);
    if (lazyActive && pOpen && !pPending && fx == pFx) { pPending = 1; nfsPassWatch(2); g_eax = 0; g_esp += 8; return; }
    if (pPending) flushPending();
    pOpen = 0;
    sub_0065AAEC();
}
void nfs_fx_lazy_commit(void) {
    /* inside the deferred pass: the effect's own device calls are not conflicts */
    const uint32_t fx = *(const uint32_t*)ADDR(g_esp + 4);
    if (pPending) {
        nfsPassWatch(0);
        if (nfs_fx_setup_mode() == 1 && nfs_fx_commit_changes(fx)) { g_eax = 0; g_esp += 8; nfsPassWatch(3); return; }
        sub_0066A93B();
        nfsPassWatch(3);
        return;
    }
    if (nfs_fx_setup_mode() == 1 && nfs_fx_commit_changes(fx)) { g_eax = 0; g_esp += 8; return; }
    sub_0066A93B();
}
void nfs_fx_lazy_begin(void) { if (pPending || pOpen) flushPending(); sub_006644A6(); }
void nfs_fx_lazy_end(void) { if (pPending || pOpen) flushPending(); sub_0065AA06(); }
static void lazyRegion(int on) {
    if (on) { lazyActive = lazyMode > 0; return; }
    if (pPending || pOpen) flushPending();
    lazyActive = 0;
    static uint32_t n;
    if (++n % 240 == 0 && lazyMode > 0) {
        printf("[NFSU2 HUD] lazy passes per HUD run: committed %.1f, real %.1f (conflicts %.1f)", stLazyCommits / 240.0, stLazyReal / 240.0, stLazyConflicts / 240.0);
        if (lazyMode == 2) printf("; verified %u, missed device states %u", stLazyChecked, stLazyMissed);
        printf("\n");
        stLazyCommits = stLazyReal = stLazyConflicts = 0;
    }
}
static void hudOrig(void) { nfs_fx_lazy_enabled(); lazyRegion(1); sub_005361B0_orig(); lazyRegion(0); }

static uint32_t lastFrame = 0xffffffffu, lastRecorded = 0xffffffffu, replays, runs;
void sub_005361B0(void) {
    static int mode = -1;
    if (mode < 0) { const char* e = getenv("NFSU2_HUD_HALF"); mode = e ? atoi(e) : 1; }
    const uint32_t frame = getD3D9PresentCount();
    const int firstCallThisFrame = frame != lastFrame;
    lastFrame = frame;
    if (!mode || !nfsGuestDriving() || !firstCallThisFrame) { hudOrig(); return; }
    if (frame == lastRecorded + 1 && nfsHudReplay()) {
        ++replays;
        g_esp += 4; return;  /* ret */
    }
    nfsHudRecordBegin();
    hudOrig();
    nfsHudRecordEnd();
    lastRecorded = frame;
    if (++runs % 120 == 0) printf("[NFSU2 HUD] half rate: %u runs, %u replays\n", runs, replays);
}

/*
 * ---- Throttled Car Environment Reflection Map (Backlog #13) & Crowd/Particles (Backlog #15) ----
 * sub_005C363B schedules cubemap face updates (views 0x10..0x15) using the divisor table at 0x7FEE90
 * ({?, 6, 4, 1} for g_CarEnvironmentMapEnable = 1..3) and the 3x6x6 face-enable table at 0x7FEEA0.
 * NFSU2_HALF_REFLECT=0 off (default), 1 or 2 = update every 2nd driving frame, N = every Nth frame.
 * On skipped driving frames all active rows for the current level are zeroed so sub_005C363B sets
 * view->active = 0 (skipping both sub_005B9940 scenery walks and sub_005CA7A0 cubemap draws) while
 * g_CarEnvironmentMapEnable stays enabled so cars keep sampling the previous cubemap. On update
 * frames all active rows hold origTbl[row0 + (step % div)] so every cubemap face rotates evenly.
 * NFSU2_CROWD=0|1 and NFSU2_PARTICLES=0|1 optionally override g_CrowdEnable (0x870CD0) and
 * g_ParticleSystemEnable (0x870CEC) at runtime.
 */
/* Forward declaration for per-frame particle budget reset. */
#if defined(NFS_R36S) && (NFS_EXE_VARIANT == NFS_EXE_V10)
void nfs_particles_on_present(void);
#endif

static int reflTableMatch(uint32_t base) {
    static const uint32_t row0[6] = {1, 0, 0, 0, 0, 0};
    static const uint32_t row1[6] = {0, 1, 0, 0, 0, 0};
    static const uint32_t row6[6] = {1, 1, 0, 0, 1, 0};
    static const uint32_t row12[6] = {1, 1, 1, 1, 1, 1};
    const uint32_t* d = (const uint32_t*)ADDR(base);
    if (d[1] != 6u || d[2] != 4u || d[3] != 1u) return 0;
    const uint32_t* t = (const uint32_t*)ADDR(base + 0x10u);
    return !memcmp(t + 0 * 6, row0, 24) && !memcmp(t + 1 * 6, row1, 24) &&
           !memcmp(t + 6 * 6, row6, 24) && !memcmp(t + 12 * 6, row12, 24);
}

void nfs_reflect_on_present(void) {
    static int init = 0, rate = 0, crowdOvr = -1, partOvr = -1;
    static uint32_t tblAddr = 0;
    static uint32_t origTbl[13][6];
    static int dirty = 0;
    static uint32_t reflFrame = 0, reflStep = 0, stUpd = 0, stSkip = 0;

    if (!init) {
        init = 1;
        const char* e = getenv("NFSU2_HALF_REFLECT");
        if (e && *e) {
            if (strcmp(e, "static") == 0 || strcmp(e, "-1") == 0) {
                rate = -1;
            } else {
                int v = atoi(e);
                if (v == 1) v = 2;
                if (v > 16) v = 16;
                rate = v >= 2 ? v : 0;
            }
        }
        const char* ec = getenv("NFSU2_CROWD");
        if (ec && *ec) crowdOvr = atoi(ec) ? 1 : 0;
        const char* ep = getenv("NFSU2_PARTICLES");
        if (ep && *ep) partOvr = atoi(ep) ? 1 : 0;
        if (rate >= 2 || rate < 0) {
            uint32_t found = 0;
            if (reflTableMatch(0x007FEE90u)) {
                found = 0x007FEE90u;
            } else {
                for (uint32_t va = 0x007F0000u; va < 0x00810000u; va += 4u) {
                    if (reflTableMatch(va)) { found = va; break; }
                }
            }
            if (found) {
                tblAddr = found + 0x10u;
                memcpy(origTbl, (const void*)ADDR(tblAddr), sizeof origTbl);
                if (rate < 0) {
                    printf("[NFSU2 REFLECT] enabled: static (no updates), schedule table @ 0x%08x\n", tblAddr);
                } else {
                    printf("[NFSU2 REFLECT] enabled: rate 1/%d, schedule table @ 0x%08x\n", rate, tblAddr);
                }
            } else {
                printf("[NFSU2 REFLECT] schedule table signature not found; disabled\n");
                rate = 0;
            }
        }
        if (crowdOvr >= 0 || partOvr >= 0) {
            printf("[NFSU2 FX] overrides: crowd=%d particles=%d\n", crowdOvr, partOvr);
        }
    }

    if (crowdOvr >= 0) *(uint32_t*)ADDR(0x00870CD0u) = (uint32_t)crowdOvr;
    if (partOvr >= 0)  *(uint32_t*)ADDR(0x00870CECu) = (uint32_t)partOvr;

#if defined(NFS_R36S) && (NFS_EXE_VARIANT == NFS_EXE_V10)
    nfs_particles_on_present();
#endif

    if ((rate >= 0 && rate < 2) || !tblAddr) return;

    const int driving = nfsGuestDriving();
    const uint32_t lvl = *(const uint32_t*)ADDR(0x00870CB8u);
    if (!driving || lvl < 1u || lvl > 3u) {
        if (dirty) {
            memcpy((void*)ADDR(tblAddr), origTbl, sizeof origTbl);
            dirty = 0;
        }
        reflFrame = 0;
        return;
    }

    const uint32_t div = lvl == 1u ? 6u : (lvl == 2u ? 4u : 1u);
    const uint32_t row0 = (lvl * 3u - 3u) * 2u;
    uint32_t* dst = (uint32_t*)ADDR(tblAddr + row0 * 24u);
    if (rate < 0) {
        memset(dst, 0, div * 24u);
        ++stSkip;
    } else {
        const int doUpdate = (reflFrame++ % (uint32_t)rate) == 0u;
        if (doUpdate) {
            const uint32_t* src = origTbl[row0 + (reflStep++ % div)];
            for (uint32_t i = 0; i < div; ++i) memcpy(dst + i * 6u, src, 24u);
            ++stUpd;
        } else {
            memset(dst, 0, div * 24u);
            ++stSkip;
        }
    }
    dirty = 1;

    if ((stUpd + stSkip) % 300u == 0u) {
        printf("[NFSU2 REFLECT] rate 1/%d (lvl=%u): %u updated, %u skipped\n", rate, lvl, stUpd, stSkip);
    }
}

/*
 * ---- Distant AI Car Physics & Controller Throttling (Backlog #14) ----
 * NFSU2_DISTANT_AI_RATE=0 off (default), 1 or 2 = 1/2 rate, 3 = 1/3 rate, 4 = 1/4 rate.
 * NFSU2_DISTANT_AI_DIST=45 (metres from human player car; cars within this radius stay full rate).
 *
 * DriverClass at [Car + 0x24]: 1 = RealController (human player, NEVER throttled),
 * 2 = DragController (sub_0042DF50), 3 = RaceCarController (sub_0042C100),
 * 4 = TrafficController (sub_00429DD0). RigidBody* is at [Car + 0x20] / [PhysicsMover + 0x20],
 * with world (x, y, z) at [RigidBody + 0x20..0x28].
 *
 * For distant AI cars (dist > threshold):
 *   1. PhysicsMover::Update (sub_005B6FF0) runs an internal substep loop of
 *      floor(dt / [0x7FC070]) + 1 steps ([0x7FC070] = 0.0044s = 227 Hz -> 8 substeps/frame at 30 FPS).
 *      Temporarily scaling [0x7FC070] by rate (capped at 0.015s >= 66 Hz) cuts distant AI physics
 *      substeps (e.g. 8 -> 4 or 3) while integrating the exact same dt every frame (zero slowdown/jitter).
 *   2. AI controllers (Drag/Race/Traffic) skip updates on staggered frames ((frame + hash) % rate != 0),
 *      holding last frame's steering/throttle/brake for 33ms.
 */
#if defined(NFS_R36S) && NFS_EXE_VARIANT == NFS_EXE_V10
extern void sub_005B6FF0(void);
extern void sub_0042DF50(void);
extern void sub_0042C100(void);
extern void sub_00429DD0(void);

static int aiRate = -1;
static float aiDist2 = 45.0f * 45.0f, aiDistM = 45.0f;
static float aiPlayerPos[3];
static uint32_t aiPlayerFrame = 0xffffffffu;
static uint32_t stAiPhysTot, stAiPhysScaled, stAiCtrlTot, stAiCtrlSkipped, stAiLogFrame;

static int aiValidGuest(uint32_t va) { return va >= 0x400000u && va < 0x30000000u; }

int nfs_distant_ai_rate(void) {
    if (aiRate < 0) {
        const char* e = getenv("NFSU2_DISTANT_AI_RATE");
        int v = (e && *e) ? atoi(e) : 0;
        if (v == 1) v = 2;
        if (v > 4) v = 4;
        aiRate = v >= 2 ? v : 0;
        const char* ed = getenv("NFSU2_DISTANT_AI_DIST");
        if (ed && *ed) {
            float d = (float)atof(ed);
            if (d >= 10.0f && d <= 500.0f) { aiDistM = d; aiDist2 = d * d; }
        }
        if (aiRate >= 2) {
            printf("[NFSU2 AI] distant car throttle enabled: rate 1/%d beyond %.0fm\n", aiRate, aiDistM);
        }
    }
    return aiRate;
}

static int aiCarIsDistant(uint32_t rb, uint32_t frame) {
    if (aiPlayerFrame == 0xffffffffu || frame - aiPlayerFrame > 4u) return 0;
    const float* p = (const float*)ADDR(rb + 0x20u);
    const float dx = p[0] - aiPlayerPos[0];
    const float dy = p[1] - aiPlayerPos[1];
    const float dz = p[2] - aiPlayerPos[2];
    return (dx * dx + dy * dy + dz * dz) > aiDist2;
}

static void aiMaybeLog(uint32_t frame) {
    if (frame != stAiLogFrame && frame > 0u && (frame % 300u) == 0u && (stAiPhysTot || stAiCtrlTot)) {
        stAiLogFrame = frame;
        printf("[NFSU2 AI] rate 1/%d >%.0fm: phys %u/%u scaled, ctrl %u/%u skipped\n",
               aiRate, aiDistM, stAiPhysScaled, stAiPhysTot, stAiCtrlSkipped, stAiCtrlTot);
        stAiPhysScaled = stAiPhysTot = stAiCtrlSkipped = stAiCtrlTot = 0;
    }
}

#define MAX_BOT_TRACK 24
static struct { uint32_t car; uint32_t frame; float pos[3]; } g_botTrack[MAX_BOT_TRACK];
static void recordBotPos(uint32_t car, uint32_t frame, const float* p) {
    int freeIdx = -1, oldIdx = 0;
    uint32_t oldAge = 0;
    for (int i = 0; i < MAX_BOT_TRACK; ++i) {
        if (g_botTrack[i].car == car) {
            g_botTrack[i].frame = frame;
            g_botTrack[i].pos[0] = p[0]; g_botTrack[i].pos[1] = p[1]; g_botTrack[i].pos[2] = p[2];
            return;
        }
        uint32_t age = frame - g_botTrack[i].frame;
        if (g_botTrack[i].car == 0u || age > 30u) freeIdx = i;
        else if (age > oldAge) { oldAge = age; oldIdx = i; }
    }
    int idx = (freeIdx >= 0) ? freeIdx : oldIdx;
    g_botTrack[idx].car = car;
    g_botTrack[idx].frame = frame;
    g_botTrack[idx].pos[0] = p[0]; g_botTrack[idx].pos[1] = p[1]; g_botTrack[idx].pos[2] = p[2];
}

void nfs_ov_physics_update(void) {
    const uint32_t pm = g_ecx;
    const uint32_t frame = getD3D9PresentCount();
    aiMaybeLog(frame);
    if (aiValidGuest(pm)) {
        const uint32_t car = *(const uint32_t*)ADDR(pm + 0x5Cu);
        const uint32_t rb  = *(const uint32_t*)ADDR(pm + 0x20u);
        if (aiValidGuest(car) && aiValidGuest(rb)) {
            const uint32_t cls = *(const uint32_t*)ADDR(car + 0x24u);
            if (cls == 1u) {
                const float* p = (const float*)ADDR(rb + 0x20u);
                aiPlayerPos[0] = p[0]; aiPlayerPos[1] = p[1]; aiPlayerPos[2] = p[2];
                aiPlayerFrame = frame;
                sub_005B6FF0();
                return;
            }
            if (cls >= 2u && cls <= 4u) {
                recordBotPos(car, frame, (const float*)ADDR(rb + 0x20u));
            }
            if (aiRate >= 2 && cls >= 2u && cls <= 4u) {
                ++stAiPhysTot;
                if (aiCarIsDistant(rb, frame)) {
                    float* stepPtr = (float*)ADDR(0x007FC070u);
                    const float origStep = *stepPtr;
                    if (origStep > 0.001f && origStep < 0.01f) {
                        float scaled = origStep * (float)aiRate;
                        if (scaled > 0.015f) scaled = 0.015f;
                        *stepPtr = scaled;
                        ++stAiPhysScaled;
                        sub_005B6FF0();
                        *stepPtr = origStep;
                        return;
                    }
                }
            }
        }
    }
    sub_005B6FF0();
}

static int aiShouldSkipCtrl(uint32_t ctrl) {
    if (!aiValidGuest(ctrl)) return 0;
    const uint32_t car = *(const uint32_t*)ADDR(ctrl + 0x4u);
    if (!aiValidGuest(car)) return 0;
    const uint32_t cls = *(const uint32_t*)ADDR(car + 0x24u);
    if (cls < 2u || cls > 4u) return 0;
    const uint32_t rb = *(const uint32_t*)ADDR(car + 0x20u);
    if (!aiValidGuest(rb)) return 0;
    const uint32_t frame = getD3D9PresentCount();
    ++stAiCtrlTot;
    if (aiCarIsDistant(rb, frame) && ((frame + (ctrl >> 4)) % (uint32_t)aiRate) != 0u) {
        ++stAiCtrlSkipped;
        return 1;
    }
    return 0;
}

void nfs_ov_ai_drag(void)    { if (aiShouldSkipCtrl(g_ecx)) { g_esp += 8; return; } sub_0042DF50(); }
void nfs_ov_ai_race(void)    { if (aiShouldSkipCtrl(g_ecx)) { g_esp += 8; return; } sub_0042C100(); }
void nfs_ov_ai_traffic(void) { if (aiShouldSkipCtrl(g_ecx)) { g_esp += 8; return; } sub_00429DD0(); }

/*
 * ---- Non-Player Car Detail Reduction (NFSU2_AI_CAR_DETAIL / NFSU2_TRAFFIC_DETAIL: 0..3) ----
 * Reduces rendering detail ONLY for AI Racer (Drag/Race) and Traffic cars while leaving the
 * human Player car at full detail. Fail-safe: unknown DriverClass, Garage/Frontend
 * (GameFlowState 0x8654A4 != 6), or non-driving state always renders at level 0.
 *
 *   0 = Off / Default (normal preset rendering)
 *   1 = Effects Off (disable CarShadow, EnvMap, CarLighting, model flags & 0x200)
 *   2 = Low LOD + No Extras (level 1 + force g_CarLodLevel=0, disable Headlights, skip additive/extra parts)
 *   3 = Extreme / Potato (level 2 + keep only the main body model, skip wheels/spoilers/decals/sub-parts)
 */
extern void sub_00620860_orig(void);
extern void sub_00616060_orig(void);
extern void sub_0048AC80_orig(void);

static int g_aiDetail = -1, g_trafDetail = -1, g_cdDebug = -1;
static int g_aiMaxModels = 0, g_trafMaxModels = 0, g_aiLodPx = 0, g_playerLodPx = 0;
static int g_aiHiLodCount = -1;      /* -1=off, >=0: max nearest AI cars within dist allowed g_aiLodPx */
static float g_aiHiLodDist = 10.0f;  /* metres from player car */
static float g_aiHiLodDistSq = 100.0f;
static int g_aiFarLodPx = 15;        /* LOD px for AI cars beyond count or distance */
static uint32_t g_curCarRi = 0;
#define MAX_AI_DIST_TRACK 16
static struct { uint32_t ri; uint32_t frame; float d2; } g_aiDistTrack[MAX_AI_DIST_TRACK];
static int g_aiShadowOvr = -1, g_aiReflectOvr = -1; /* -1=auto(follow level), 0=off, 1=keep, 2=low(<=1) */
static int g_inPlayerCarRender = 0;
static int g_curCarDetail = 0;       /* 0..3 for the car currently being rendered */
static int g_curCarIsTraffic = 0;    /* 0 = AI Racer, 1 = Traffic */
static int g_curCarModelIdx = 0;     /* sub_005C5600 call counter within current car render */
static int g_curCarKeptBody = 0;     /* whether we kept the primary opaque body model at level 3 */
static uint32_t g_stCdAiCars = 0, g_stCdTrafCars = 0, g_stCdPlayerCars = 0, g_stCdSkippedModels = 0, g_stCdKeptModels = 0;
static uint32_t g_stCdLogFrame = 0;

static void cdInit(void) {
    if (g_aiDetail >= 0) return;
    const char* ea = getenv("NFSU2_AI_CAR_DETAIL");
    const char* et = getenv("NFSU2_TRAFFIC_DETAIL");
    const char* eam = getenv("NFSU2_AI_MAX_MODELS");
    const char* etm = getenv("NFSU2_TRAFFIC_MAX_MODELS");
    const char* elp = getenv("NFSU2_AI_LOD_PX");
    const char* epp = getenv("NFSU2_PLAYER_LOD_PX");
    const char* ehic = getenv("NFSU2_AI_HI_LOD_COUNT");
    const char* ehid = getenv("NFSU2_AI_HI_LOD_DIST");
    const char* efar = getenv("NFSU2_AI_FAR_LOD_PX");
    const char* eash = getenv("NFSU2_AI_SHADOW");
    const char* earf = getenv("NFSU2_AI_REFLECT");
    const char* ed = getenv("NFSU2_CAR_DETAIL_DEBUG");
    int va = (ea && *ea) ? atoi(ea) : 0;
    int vt = (et && *et) ? atoi(et) : 0;
    int vam = (eam && *eam) ? atoi(eam) : 0;
    int vtm = (etm && *etm) ? atoi(etm) : 0;
    int vlp = (elp && *elp) ? atoi(elp) : 0;
    int vpp = (epp && *epp) ? atoi(epp) : 0;
    if (va < 0) va = 0;
    if (va > 3) va = 3;
    if (vt < 0) vt = 0;
    if (vt > 3) vt = 3;
    if (vam < 0) vam = 0;
    if (vam > 64) vam = 64;
    if (vtm < 0) vtm = 0;
    if (vtm > 64) vtm = 64;
    if (vlp < 0) vlp = 0;
    if (vlp > 400) vlp = 400;
    if (vpp < 0) vpp = 0;
    if (vpp > 400) vpp = 400;
    g_aiMaxModels = vam;
    g_trafMaxModels = vtm;
    g_aiLodPx = vlp;
    g_playerLodPx = vpp;
    if (ehic && *ehic) {
        int v = atoi(ehic);
        if (v < 0) v = 0;
        if (v > 16) v = 16;
        g_aiHiLodCount = v;
    }
    if (ehid && *ehid) {
        float d = (float)atof(ehid);
        if (d < 0.0f) d = 0.0f;
        if (d > 200.0f) d = 200.0f;
        g_aiHiLodDist = d;
        g_aiHiLodDistSq = d * d;
    }
    if (efar && *efar) {
        int v = atoi(efar);
        if (v < 0) v = 0;
        if (v > 400) v = 400;
        g_aiFarLodPx = v;
    }
    g_aiDetail = (vam > 0 || vlp > 0 || g_aiHiLodCount >= 0) ? (va > 0 ? va : 1) : va;
    g_trafDetail = (vtm > 0) ? 2 : vt;
    if (eash && *eash) g_aiShadowOvr = atoi(eash) ? 1 : 0;
    if (earf && *earf) {
        if (strcmp(earf, "low") == 0 || strcmp(earf, "2") == 0) g_aiReflectOvr = 2;
        else g_aiReflectOvr = atoi(earf) ? 1 : 0;
    }
    g_cdDebug = (ed && ed[0] == '1') ? 1 : 0;
    if (g_aiDetail > 0 || g_trafDetail > 0 || g_playerLodPx > 0 || g_aiHiLodCount >= 0 || g_aiShadowOvr >= 0 || g_aiReflectOvr >= 0 || g_cdDebug) {
        printf("[NFSU2 CAR_DETAIL] enabled: plrLodPx=%d ai=%d(max=%d,lodPx=%d,hiCnt=%d,hiDist=%.1fm,farPx=%d,shadow=%d,reflect=%d) traffic=%d(max=%d) debug=%d\n",
               g_playerLodPx, g_aiDetail, g_aiMaxModels, g_aiLodPx, g_aiHiLodCount, g_aiHiLodDist, g_aiFarLodPx, g_aiShadowOvr, g_aiReflectOvr, g_trafDetail, g_trafMaxModels, g_cdDebug);
    }
}

/* Classify CarRenderInfo* via the CarRenderConn doubly-linked list at 0x00890080.
 * Returns: 0 = player or unknown (NEVER reduce), 1 = AI racer, 2 = Traffic. */
static int cdClassifyCar(uint32_t carRenderInfo, int fromTrafficRenderer) {
    /* Fail-safe: only apply during In-Game/Racing (GameFlowState == 6) and while driving. */
    const uint32_t flow = *(const uint32_t*)ADDR(0x008654A4u);
    if (flow != 6u || !nfsGuestDriving()) return 0;

    const uint32_t head = 0x00890080u;
    uint32_t node = *(const uint32_t*)ADDR(head);
    uint32_t matched = 0;
    for (int i = 0; i < 64 && aiValidGuest(node) && node != head; ++i) {
        if (*(const uint32_t*)ADDR(node + 0x554u) == carRenderInfo) {
            matched = node;
            break;
        }
        node = *(const uint32_t*)ADDR(node);
    }
    if (!matched) {
        if (fromTrafficRenderer) return 2;
        return 0; /* fail-safe */
    }

    const uint32_t pTypeInfo = *(const uint32_t*)ADDR(matched + 0x14u);
    const uint32_t typeId = aiValidGuest(pTypeInfo) ? *(const uint32_t*)ADDR(pTypeInfo + 0x4u) : 0xFFFFFFFFu;
    const uint32_t p18 = *(const uint32_t*)ADDR(matched + 0x18u); /* Player*/
    const uint32_t p1c = *(const uint32_t*)ADDR(matched + 0x1Cu); /* Car / PhysicsMover link */
    const uint32_t p1 = *(const uint32_t*)ADDR(0x008900B4u);
    const uint32_t p2 = *(const uint32_t*)ADDR(0x008900B8u);

    /* Never touch Player 1 or Player 2 car! */
    if (aiValidGuest(p18) && ((p1 && p18 == p1) || (p2 && p18 == p2))) {
        return 0;
    }

    /* Check DriverClass if p1c points to a valid Car object. */
    uint32_t cls1c = 0;
    if (aiValidGuest(p1c)) {
        cls1c = *(const uint32_t*)ADDR(p1c + 0x24u);
    }

    if (g_cdDebug) {
        static uint32_t seenRace[16]; static int seenRaceN = 0;
        static uint32_t seenTraf[6];  static int seenTrafN = 0;
        if (!fromTrafficRenderer) {
            int found = 0;
            for (int k = 0; k < seenRaceN; ++k) if (seenRace[k] == matched) { found = 1; break; }
            if (!found && seenRaceN < 16) {
                seenRace[seenRaceN++] = matched;
                const uint32_t ri2d44 = aiValidGuest(carRenderInfo) ? *(const uint32_t*)ADDR(carRenderInfo + 0x2D44u) : 0u;
                const uint32_t p18_04 = aiValidGuest(p18) ? *(const uint32_t*)ADDR(p18 + 0x04u) : 0u;
                const uint32_t p18_18 = aiValidGuest(p18) ? *(const uint32_t*)ADDR(p18 + 0x18u) : 0u;
                const uint32_t p1c_04 = aiValidGuest(p1c) ? *(const uint32_t*)ADDR(p1c + 0x04u) : 0u;
                const uint32_t p1c_10 = aiValidGuest(p1c) ? *(const uint32_t*)ADDR(p1c + 0x10u) : 0u;
                printf("[NFSU2 CAR_DETAIL] dbg race[%d]: conn=0x%08x ri=0x%08x typeId=%u p18=0x%08x(04=%x,18=%x) p1=0x%08x p2=0x%08x p1c=0x%08x(04=%x,10=%x,24=%u) ri2d44=0x%08x\n",
                       seenRaceN - 1, matched, carRenderInfo, typeId, p18, p18_04, p18_18, p1, p2, p1c, p1c_04, p1c_10, cls1c, ri2d44);
            }
        } else {
            int found = 0;
            for (int k = 0; k < seenTrafN; ++k) if (seenTraf[k] == matched) { found = 1; break; }
            if (!found && seenTrafN < 6) {
                seenTraf[seenTrafN++] = matched;
                printf("[NFSU2 CAR_DETAIL] dbg traf[%d]: conn=0x%08x ri=0x%08x typeId=%u\n",
                       seenTrafN - 1, matched, carRenderInfo, typeId);
            }
        }
    }

    if (cls1c == 1u) return 0; /* human player */
    if (fromTrafficRenderer || typeId == 3u || cls1c == 4u) return 2; /* Traffic */
    if (cls1c == 2u || cls1c == 3u) return 1; /* Drag / Race AI */
    /* Verified on R36H: Player 1/2 always matched p18 == p1/p2 above.
     * Both Outrun/free-roam AI racers (p18=0, p1c=0) and URL/Circuit AI racers (p18=0, p1c!=0)
     * have typeId == 2 and p18 == 0 when flow == 6. */
    if (p1 && typeId == 2u && p18 != p1 && (!p2 || p18 != p2)) return 1;
    if (aiValidGuest(p18) && p1 && p18 != p1 && (!p2 || p18 != p2)) return 1;
    return 0; /* fail-safe: treat unknown as player */
}

static void cdMaybeLog(void) {
    const uint32_t frame = getD3D9PresentCount();
    if (frame != g_stCdLogFrame && frame > 0u && (frame % 300u) == 0u &&
        (g_stCdAiCars || g_stCdTrafCars || g_stCdPlayerCars)) {
        g_stCdLogFrame = frame;
        printf("[NFSU2 CAR_DETAIL] cfg(ai=%d,traf=%d) cars(plr=%u,ai=%u,traf=%u) models(kept=%u,skip=%u)\n",
               g_aiDetail, g_trafDetail, g_stCdPlayerCars, g_stCdAiCars, g_stCdTrafCars,
               g_stCdKeptModels, g_stCdSkippedModels);
        g_stCdPlayerCars = g_stCdAiCars = g_stCdTrafCars = g_stCdKeptModels = g_stCdSkippedModels = 0;
    }
}

int nfs_car_detail_active(void) { return g_curCarDetail; }

/* Called from native_scene.c modelSubmit() when g_curCarDetail > 0.
 * Returns 1 to skip submitting this model, 0 to draw it (possibly with modified *flags). */
int nfs_car_detail_filter_model(uint32_t model, uint32_t* flags, uint32_t solidCount) {
    const int d = g_curCarDetail;
    if (d <= 0) return 0;

    const int idx = g_curCarModelIdx++;
    const uint32_t hash = *(const uint32_t*)ADDR(model + 0x8u);

    if (g_cdDebug && idx < 32) {
        static int dbgTrafCount = 0;
        static int dbgAiSeenCar = 0;
        static uint32_t dbgAiHashes[32];
        static int dbgAiHashN = 0;
        if (g_curCarIsTraffic) {
            if (dbgTrafCount < 20) {
                ++dbgTrafCount;
                printf("[NFSU2 CAR_DETAIL]   model traf=1 d=%d idx=%d hash=0x%08x flags=0x%08x solids=%u\n",
                       d, idx, hash, *flags, solidCount);
            }
        } else if (dbgAiSeenCar < 40) {
            int seen = 0;
            for (int k = 0; k < dbgAiHashN; ++k) if (dbgAiHashes[k] == hash) { seen = 1; break; }
            if (!seen && dbgAiHashN < 32) {
                dbgAiHashes[dbgAiHashN++] = hash;
                ++dbgAiSeenCar;
                printf("[NFSU2 CAR_DETAIL]   model traf=0 d=%d idx=%d hash=0x%08x flags=0x%08x solids=%u\n",
                       d, idx, hash, *flags, solidCount);
            }
        }
    }

    /* Level 1+: strip headlight/lighting flag (0x200) */
    if (d >= 1) {
        *flags &= ~0x200u;
    }

    /* Direct user-configured maxModels override (NFSU2_AI_MAX_MODELS / NFSU2_TRAFFIC_MAX_MODELS). */
    const int customMax = g_curCarIsTraffic ? g_trafMaxModels : g_aiMaxModels;
    if (customMax > 0) {
        if (idx >= customMax) {
            ++g_stCdSkippedModels;
            return 1;
        }
        ++g_stCdKeptModels;
        return 0;
    }

    /* Level 3 (Body Only / No Wheels):
     *   - Traffic: idx=0 is the full body shell (wheels are idx>=1).
     *   - AI Racers: at close range (LOD A), idx=0 is BASE/roof pillars/interior and
     *     the exterior body panels (BODY, bumpers, hood) follow at idx=1..4; keeping
     *     idx < 5 shows the complete body shell at BOTH near and far distances while
     *     skipping wheels, calipers, spoilers, decals, and extra sub-parts (~80% cut). */
    if (d >= 3) {
        const int maxModels = g_curCarIsTraffic ? 1 : 9;
        if (idx >= maxModels) {
            ++g_stCdSkippedModels;
            return 1;
        }
        ++g_stCdKeptModels;
        return 0;
    }

    /* Level 2 (Low LOD + Wheels / No Extras): keep core body + skirts + all 4 wheels while skipping
     * extra cosmetic attachments/lights/decals/spoilers/neon. */
    if (d >= 2) {
        const int maxModels = g_curCarIsTraffic ? 6 : 14;
        if (idx >= maxModels) {
            ++g_stCdSkippedModels;
            return 1;
        }
    }

    ++g_stCdKeptModels;
    return 0;
}

static void cdRunCarRender(int fromTraffic) {
    cdInit();
    if (g_aiDetail == 0 && g_trafDetail == 0 && g_playerLodPx == 0 && !g_cdDebug) {
        if (fromTraffic) sub_00616060_orig();
        else sub_00620860_orig();
        return;
    }

    cdMaybeLog();
    const int cls = cdClassifyCar(g_ecx, fromTraffic);
    int level = 0;
    if (cls == 0) {
        ++g_stCdPlayerCars;
        if (!fromTraffic && g_playerLodPx > 0 &&
            *(const uint32_t*)ADDR(0x008654A4u) == 6u && nfsGuestDriving()) {
            const int prevPlr = g_inPlayerCarRender;
            g_inPlayerCarRender = 1;
            sub_00620860_orig();
            g_inPlayerCarRender = prevPlr;
            return;
        }
    } else if (cls == 1) {
        ++g_stCdAiCars;
        level = g_aiDetail;
    } else {
        ++g_stCdTrafCars;
        level = g_trafDetail;
    }

    if (level <= 0) {
        if (fromTraffic) sub_00616060_orig();
        else sub_00620860_orig();
        return;
    }

    const uint32_t origShadow  = *(const uint32_t*)ADDR(0x00870CC0u);
    const uint32_t origEnvMap  = *(const uint32_t*)ADDR(0x00870CB8u);
    const uint32_t origLight   = *(const uint32_t*)ADDR(0x00870CC8u);
    const uint32_t origHeadlt  = *(const uint32_t*)ADDR(0x00870CC4u);
    const uint32_t origCarLod  = *(const uint32_t*)ADDR(0x00870CF8u);

    const int prevDetail = g_curCarDetail;
    const int prevTraf   = g_curCarIsTraffic;
    const int prevIdx    = g_curCarModelIdx;
    const int prevBody   = g_curCarKeptBody;
    const uint32_t prevRi = g_curCarRi;

    g_curCarDetail    = level;
    g_curCarIsTraffic = (cls == 2);
    g_curCarModelIdx  = 0;
    g_curCarKeptBody  = 0;
    g_curCarRi        = g_ecx;

    if (level >= 1) {
        if (cls == 1) {
            if (g_aiShadowOvr == 0 || g_aiShadowOvr < 0) *(uint32_t*)ADDR(0x00870CC0u) = 0u; /* g_CarShadowEnable */
            if (g_aiReflectOvr == 0 || g_aiReflectOvr < 0) *(uint32_t*)ADDR(0x00870CB8u) = 0u; /* g_CarEnvironmentMapEnable */
            else if (g_aiReflectOvr == 2 && origEnvMap > 1u) *(uint32_t*)ADDR(0x00870CB8u) = 1u;
        } else {
            *(uint32_t*)ADDR(0x00870CC0u) = 0u; /* g_CarShadowEnable */
            *(uint32_t*)ADDR(0x00870CB8u) = 0u; /* g_CarEnvironmentMapEnable */
        }
        *(uint32_t*)ADDR(0x00870CC8u) = 0u; /* g_CarLightingEnable */
    }
    if (level >= 2) {
        *(uint32_t*)ADDR(0x00870CC4u) = 0u; /* g_CarHeadlightEnable */
        *(uint32_t*)ADDR(0x00870CF8u) = 0u; /* g_CarLodLevel (lowest) */
    }

    if (fromTraffic) sub_00616060_orig();
    else sub_00620860_orig();

    *(uint32_t*)ADDR(0x00870CC0u) = origShadow;
    *(uint32_t*)ADDR(0x00870CB8u) = origEnvMap;
    *(uint32_t*)ADDR(0x00870CC8u) = origLight;
    *(uint32_t*)ADDR(0x00870CC4u) = origHeadlt;
    *(uint32_t*)ADDR(0x00870CF8u) = origCarLod;

    g_curCarDetail    = prevDetail;
    g_curCarIsTraffic = prevTraf;
    g_curCarModelIdx  = prevIdx;
    g_curCarKeptBody  = prevBody;
    g_curCarRi        = prevRi;
}

void sub_00620860(void) { cdRunCarRender(0); }
void sub_00616060(void) { cdRunCarRender(1); }

/* Cycle BOTH Player Car LOD and AI Racer LOD pixel clamp at runtime (Select + X hotkey on R36H).
 * Order: 0 (FULL) -> 60 -> 30 -> 15 -> 0 (FULL). Returns the new value. */
int nfs_cycle_player_lod_px(void) {
    cdInit();
    int cur = __atomic_load_n(&g_playerLodPx, __ATOMIC_RELAXED);
    int next = (cur == 0) ? 60 : (cur == 60) ? 30 : (cur == 30) ? 15 : 0;
    __atomic_store_n(&g_playerLodPx, next, __ATOMIC_RELAXED);
    __atomic_store_n(&g_aiLodPx, next, __ATOMIC_RELAXED);
    if (next > 0 && g_aiDetail == 0) g_aiDetail = 1;
    printf("[NFSU2 CAR_DETAIL] player+ai LOD toggled: %s (%d px)\n", next ? "CLAMP" : "FULL", next);
    return next;
}

/* Rank active AI cars by squared distance to the player car.
 * Returns 1 if this AI car is within g_aiHiLodDist AND among the nearest g_aiHiLodCount cars. */
static int aiQualifiesForHiLod(uint32_t ri, float d2, int inFront, uint32_t curFrame) {
    if (g_aiHiLodCount <= 0) return 0;
    int freeIdx = -1, oldIdx = 0;
    uint32_t oldAge = 0;
    int foundIdx = -1;
    for (int i = 0; i < MAX_AI_DIST_TRACK; ++i) {
        if (g_aiDistTrack[i].ri == ri) { foundIdx = i; break; }
        uint32_t age = curFrame - g_aiDistTrack[i].frame;
        if (g_aiDistTrack[i].ri == 0u || age > 4u) freeIdx = i;
        else if (age > oldAge) { oldAge = age; oldIdx = i; }
    }
    int slot = (foundIdx >= 0) ? foundIdx : (freeIdx >= 0 ? freeIdx : oldIdx);
    g_aiDistTrack[slot].ri = ri;
    g_aiDistTrack[slot].frame = curFrame;
    /* Cars behind the player get a sentinel distance so they never consume top-N slots. */
    g_aiDistTrack[slot].d2 = inFront ? d2 : 1e30f;

    if (!inFront || d2 > g_aiHiLodDistSq) return 0;

    int rank = 0;
    for (int i = 0; i < MAX_AI_DIST_TRACK; ++i) {
        if (i == slot || g_aiDistTrack[i].ri == 0u) continue;
        if (curFrame - g_aiDistTrack[i].frame > 2u) continue;
        if (g_aiDistTrack[i].d2 < d2 || (g_aiDistTrack[i].d2 == d2 && g_aiDistTrack[i].ri < ri)) {
            ++rank;
        }
    }
    return rank < g_aiHiLodCount;
}

/* Clamp eView::GetPixelSize for Player/AI cars when NFSU2_PLAYER_LOD_PX / NFSU2_AI_LOD_PX > 0
 * so sub_00620860 selects the car's own low-poly LOD mesh (complete body + all 4 wheels).
 * When NFSU2_AI_HI_LOD_COUNT >= 0, only the nearest N AI cars IN FRONT of the player and
 * within NFSU2_AI_HI_LOD_DIST metres receive g_aiLodPx; all other AI cars (including any car
 * behind the player regardless of distance) receive g_aiFarLodPx (default 15 px). */
void sub_0048AC80(void) {
    const int useNearest = (g_aiHiLodCount >= 0 && !g_inPlayerCarRender && g_curCarDetail > 0 && !g_curCarIsTraffic && g_curCarRi);
    int hasD2 = 0, inFront = 0;
    float d2 = 0.0f;
    uint32_t curFrame = 0u;
    if (useNearest) {
        curFrame = getD3D9PresentCount();
        if (aiPlayerFrame != 0xffffffffu && curFrame - aiPlayerFrame <= 4u) {
            const uint32_t posPtr = *(const uint32_t*)ADDR(g_esp + 4u);
            if (aiValidGuest(posPtr)) {
                const float* p = (const float*)ADDR(posPtr);
                const float dx = p[0] - aiPlayerPos[0];
                const float dy = p[1] - aiPlayerPos[1];
                const float dz = p[2] - aiPlayerPos[2];
                d2 = dx * dx + dy * dy + dz * dz;
                hasD2 = 1;
                /* Project (car - player) onto camera forward vector [viewMat + 0x50..0x58]
                 * so cars between the chase camera and the player are still treated as behind. */
                if (aiValidGuest(g_ecx)) {
                    const uint32_t vm = *(const uint32_t*)ADDR(g_ecx + 0x40u);
                    if (aiValidGuest(vm)) {
                        const float fx = *(const float*)ADDR(vm + 0x50u);
                        const float fy = *(const float*)ADDR(vm + 0x54u);
                        const float fz = *(const float*)ADDR(vm + 0x58u);
                        const float fwdDot = dx * fx + dy * fy + dz * fz;
                        inFront = (fwdDot > 0.0f);
                    }
                }
            }
        }
    }
    sub_0048AC80_orig();
    const int plrPx = __atomic_load_n(&g_playerLodPx, __ATOMIC_RELAXED);
    int aiPx = __atomic_load_n(&g_aiLodPx, __ATOMIC_RELAXED);
    if (useNearest && g_eax != 0u) {
        if (hasD2 && aiQualifiesForHiLod(g_curCarRi, d2, inFront, curFrame)) {
            aiPx = __atomic_load_n(&g_aiLodPx, __ATOMIC_RELAXED);
        } else {
            aiPx = g_aiFarLodPx;
        }
    }
    if (g_inPlayerCarRender && plrPx > 0 && (int32_t)g_eax > plrPx) {
        g_eax = (uint32_t)plrPx;
    } else if (aiPx > 0 && g_curCarDetail > 0 && !g_curCarIsTraffic && (int32_t)g_eax > aiPx) {
        g_eax = (uint32_t)aiPx;
    }
}
/* ---- Granular Particle System Control (v10: sub_00491E10 emitter + sub_0061EEA0 rain + sub_005C0AE0/sub_005CDE20 quad batcher) ---- */
extern void sub_00491E10_orig(void);
extern void sub_0061EEA0_orig(void);
extern void sub_0061F880_orig(void);
extern void sub_005C0AE0_orig(void);
static int g_inWheelEmitter = 0;
static uint32_t g_curWheelObj = 0;
static uint32_t g_partDbgCount = 0;
extern void sub_005CDE20_orig(void);

static int g_partInit = 0;
static int g_partDensity = 100;     /* 0..100 (% of emitters kept via deterministic accumulator) */
static int g_partMaxFrame = 0;      /* 0 = unlimited, >0 = max emitters/frame */
static int g_partMaxQuads = 0;      /* 0 = unlimited, >0 = max sub_005C0AE0 quad calls/frame (Option A) */
static int g_partBatchMode = 0;     /* 0=passthrough, 1=adjacent coalesce, 2=sort+merge (Option B) */
static int g_partScalePct = 100;    /* 50..300 (% quad width/height scale in sub_005C0AE0) */
static float g_partScale = 1.0f;
static int g_partAiMode = 1;        /* 0=off (drop bot/AI emitters), 1=on (default), 2=half (50%) */
static float g_partAiDist = 0.0f;   /* 0..200 m (drop non-player emitters beyond this distance) */
static float g_partAiDistSq = 0.0f;
static int g_partAiToggle = 0;
static uint32_t g_partStatSkipAi = 0;
static int g_partAlphaPct = 100;    /* 50..300 (% alpha boost on [q+0x2C] in 0..255 range, clamped to 255.0) */
static float g_partAlpha = 1.0f;
static float g_partNearCull = 0.0f; /* 0..15 m (cull quads closer than this to player camera) */
static float g_partNearCullSq = 0.0f;
static float g_partCamX = 0.0f, g_partCamY = 0.0f, g_partCamZ = 0.0f;
static int g_partHasCam = 0;

void nfs_particle_set_cam(float x, float y, float z) {
    g_partCamX = x;
    g_partCamY = y;
    g_partCamZ = z;
    g_partHasCam = 1;
}
static int g_partRain = 1;          /* 0|1: sub_0061EEA0 */
static int g_forceRain = 0;         /* 0|1: NFSU2_FORCE_RAIN (force rain intensity for testing) */
static int g_rainDensity = 100;     /* 0..100: NFSU2_RAIN_DENSITY (% of 400 rain drops via 0x803968 / intensity) */
static int g_rainLogCalls = 0;
static uint32_t g_rainLastPtr = 0;
static uint32_t g_rainOrig7FAA50 = 0, g_rainOrig8A1D38 = 0, g_rainOrig803968 = 0, g_rainOrigCaptured = 0;
static int g_partMaxPrio = 3;       /* 0..3: max EmitterSpec+0x1F value allowed */
static int g_partAlwaysOn = 1;      /* 0|1: let EmitterSpec+0x21 bypass off/thinning */
static int g_partLog = 0;           /* 0|1: diagnostic stats every 120 frames */
static int g_partForceEnable = -1;  /* -1 = leave game setting, 0|1 = override g_ParticleSystemEnable */
static int g_partFrameCount = 0;
static int g_partFrameKept = 0;
static int g_partQuadKept = 0;
static int g_partAccum = 0;
static uint32_t g_partStatFrames = 0, g_partStatCalls = 0, g_partStatKept = 0;
static uint32_t g_partStatSkipDens = 0, g_partStatSkipCap = 0, g_partStatSkipPrio = 0, g_partStatRainSkip = 0;
static uint32_t g_quadStatCalls = 0, g_quadStatKept = 0, g_quadStatSkip = 0, g_quadStatFlushes = 0;
static uint32_t g_quadStatAdjSame = 0, g_quadStatUniqSum = 0;
static uint32_t g_quadLastTex = 0, g_quadLastFx = 0;
static int g_quadHasLast = 0;
static uint64_t g_quadUniqKeys[64];
static int g_quadUniqCount = 0;
static int g_quadReplayGuard = 0;

/* Per-(tex, fx) per-frame counters so NFSU2_PARTICLES_MAX_QUADS caps only high-volume
 * square smoke bursts without starving floating race icons, ground rings, or nitro/sparks. */
#define NFSU2_QCAP_SLOTS 32
static struct {
    uint64_t key;
    int count;
} g_qcapSlots[NFSU2_QCAP_SLOTS];
static int g_qcapN = 0;

/* Diagnostic histogram for identifying smoke vs race icons / ground rings (active only when NFSU2_PARTICLES_LOG=1). */
#define NFSU2_QHIST_MAX 32
static struct {
    uint32_t texId;
    uint32_t fx;
    uint32_t q08;
    uint32_t count;
    float sxSum;
    float sySum;
    float aSum;
} g_qhist[NFSU2_QHIST_MAX];
static int g_qhistN = 0;

/* Option B sort/merge queue (stores raw 0x58-byte ParticleQuad snapshot + original guest ptr). */
#define NFSU2_QBUF_MAX 512
struct PQuadEntry {
    uint32_t tex;
    uint32_t fx;
    uint32_t origOrder;
    uint8_t data[0x58];
};
static struct PQuadEntry g_qbuf[NFSU2_QBUF_MAX];
static int g_qbufCount = 0;
static uint32_t g_qbufScratchAddr = 0;

static void partApplyPreset(const char* p) {
    if (!p || !*p) return;
    if (strcmp(p, "off") == 0) {
        g_partForceEnable = 0; g_partDensity = 0; g_partMaxFrame = 0; g_partMaxQuads = 0; g_partRain = 0; g_partMaxPrio = 0; g_partAlwaysOn = 0;
    } else if (strcmp(p, "low") == 0) {
        g_partForceEnable = 1; g_partDensity = 35; g_partMaxFrame = 8; g_partMaxQuads = 0; g_partRain = 0; g_partMaxPrio = 2; g_partAlwaysOn = 1;
    } else if (strcmp(p, "medium") == 0) {
        g_partForceEnable = 1; g_partDensity = 60; g_partMaxFrame = 16; g_partMaxQuads = 0; g_partRain = 0; g_partMaxPrio = 3; g_partAlwaysOn = 1;
    } else if (strcmp(p, "high") == 0) {
        g_partForceEnable = 1; g_partDensity = 80; g_partMaxFrame = 32; g_partMaxQuads = 0; g_partRain = 1; g_partMaxPrio = 3; g_partAlwaysOn = 1;
    } else if (strcmp(p, "full") == 0) {
        g_partForceEnable = 1; g_partDensity = 100; g_partMaxFrame = 0; g_partMaxQuads = 0; g_partRain = 1; g_partMaxPrio = 3; g_partAlwaysOn = 1;
    }
}

static void partInit(void) {
    if (g_partInit) return;
    g_partInit = 1;
    const char* preset = getenv("NFSU2_PARTICLES_PRESET");
    if (preset && *preset) partApplyPreset(preset);

    const char* e;
    if ((e = getenv("NFSU2_PARTICLES_DENSITY")) && *e) {
        int v = atoi(e); if (v < 0) v = 0; if (v > 100) v = 100;
        g_partDensity = v;
    }
    if ((e = getenv("NFSU2_PARTICLES_MAX_FRAME")) && *e) {
        int v = atoi(e); if (v < 0) v = 0; if (v > 256) v = 256;
        g_partMaxFrame = v;
    }
    if ((e = getenv("NFSU2_PARTICLES_MAX_QUADS")) && *e) {
        int v = atoi(e); if (v < 0) v = 0; if (v > 512) v = 512;
        g_partMaxQuads = v;
    }
    if ((e = getenv("NFSU2_PARTICLES_BATCH")) && *e) {
        int v = atoi(e); if (v < 0) v = 0; if (v > 2) v = 2;
        g_partBatchMode = v;
    }
    if ((e = getenv("NFSU2_PARTICLES_SCALE")) && *e) {
        int v = atoi(e); if (v < 50) v = 50; if (v > 300) v = 300;
        g_partScalePct = v;
        g_partScale = (float)v / 100.0f;
    }
    if ((e = getenv("NFSU2_PARTICLES_ALPHA")) && *e) {
        int v = atoi(e); if (v < 50) v = 50; if (v > 300) v = 300;
        g_partAlphaPct = v;
        g_partAlpha = (float)v / 100.0f;
    }
    if ((e = getenv("NFSU2_PARTICLES_NEAR_CULL")) && *e) {
        float v = (float)atof(e); if (v < 0.0f) v = 0.0f; if (v > 15.0f) v = 15.0f;
        g_partNearCull = v;
        g_partNearCullSq = v * v;
    }
    if ((e = getenv("NFSU2_PARTICLES_AI")) && *e) {
        if (strcmp(e, "off") == 0 || strcmp(e, "0") == 0) g_partAiMode = 0;
        else if (strcmp(e, "half") == 0 || strcmp(e, "2") == 0) g_partAiMode = 2;
        else g_partAiMode = 1;
    }
    if ((e = getenv("NFSU2_PARTICLES_AI_DIST")) && *e) {
        float v = (float)atof(e); if (v < 0.0f) v = 0.0f; if (v > 200.0f) v = 200.0f;
        g_partAiDist = v;
        g_partAiDistSq = v * v;
    }
    if ((e = getenv("NFSU2_PARTICLES_RAIN")) && *e) g_partRain = atoi(e) ? 1 : 0;
    if ((e = getenv("NFSU2_FORCE_RAIN")) && *e) g_forceRain = atoi(e) ? 1 : 0;
    if ((e = getenv("NFSU2_RAIN_DENSITY")) && *e) {
        int v = atoi(e); if (v < 0) v = 0; if (v > 100) v = 100;
        g_rainDensity = v;
    }
    if ((e = getenv("NFSU2_PARTICLES_PRIORITY")) && *e) {
        int v = atoi(e); if (v < 0) v = 0; if (v > 3) v = 3;
        g_partMaxPrio = v;
    }
    if ((e = getenv("NFSU2_PARTICLES_ALWAYSON")) && *e) g_partAlwaysOn = atoi(e) ? 1 : 0;
    if ((e = getenv("NFSU2_PARTICLES_LOG")) && *e) g_partLog = atoi(e) ? 1 : 0;

    if ((preset && *preset) || g_partDensity != 100 || g_partMaxFrame != 0 || g_partMaxQuads != 0 ||
        g_partBatchMode != 0 || g_partScalePct != 100 || g_partAlphaPct != 100 || g_partNearCull > 0.0f ||
        g_partAiMode != 1 || g_partAiDist > 0.0f ||
        !g_partRain || g_forceRain || g_rainDensity != 100 || g_partMaxPrio != 3 || !g_partAlwaysOn || g_partLog) {
        printf("[NFSU2 PARTICLE] preset=%s enable=%d density=%d%% max_frame=%d max_quads=%d batch=%d scale=%d%% alpha=%d%% near_cull=%.1fm ai=%d ai_dist=%.0fm rain=%d force_rain=%d rain_dens=%d%% max_prio=%d alwayson=%d log=%d\n",
               (preset && *preset) ? preset : "auto", g_partForceEnable, g_partDensity,
               g_partMaxFrame, g_partMaxQuads, g_partBatchMode, g_partScalePct, g_partAlphaPct, g_partNearCull,
               g_partAiMode, g_partAiDist, g_partRain, g_forceRain, g_rainDensity, g_partMaxPrio, g_partAlwaysOn, g_partLog);
    }
}

static int pquadCmp(const void* a, const void* b) {
    const struct PQuadEntry* pa = (const struct PQuadEntry*)a;
    const struct PQuadEntry* pb = (const struct PQuadEntry*)b;
    if (pa->fx != pb->fx) return (pa->fx < pb->fx) ? -1 : 1;
    if (pa->tex != pb->tex) return (pa->tex < pb->tex) ? -1 : 1;
    return (pa->origOrder < pb->origOrder) ? -1 : (pa->origOrder > pb->origOrder);
}

static void partFlushQuadBuf(void) {
    if (g_qbufCount <= 0) return;
    if (g_partBatchMode >= 2 && g_qbufCount > 1) {
        qsort(g_qbuf, (size_t)g_qbufCount, sizeof(g_qbuf[0]), pquadCmp);
    }
    const uint32_t savedEax = g_eax, savedEbx = g_ebx, savedEcx = g_ecx, savedEdx = g_edx;
    const uint32_t savedEsi = g_esi, savedEdi = g_edi, savedEbp = g_ebp, savedEsp = g_esp;
    const uint32_t scratchPtr = savedEsp - 0x80u; /* safe below current guest ESP */
    g_quadReplayGuard = 1;
    uint32_t curTex = 0, curFx = 0;
    int open = 0;
    for (int i = 0; i < g_qbufCount; ++i) {
        if (open && (g_qbuf[i].tex != curTex || g_qbuf[i].fx != curFx)) {
            g_esp = scratchPtr - 4u;
            *(uint32_t*)ADDR(g_esp) = 0u;
            sub_005CDE20_orig();
            ++g_quadStatFlushes;
            open = 0;
        }
        memcpy((void*)ADDR(scratchPtr), g_qbuf[i].data, sizeof(g_qbuf[i].data));
        g_esp = scratchPtr - 8u;
        *(uint32_t*)ADDR(g_esp) = 0u;
        *(uint32_t*)ADDR(g_esp + 4u) = scratchPtr;
        sub_005C0AE0_orig();
        curTex = g_qbuf[i].tex;
        curFx = g_qbuf[i].fx;
        open = 1;
    }
    if (open) {
        g_esp = scratchPtr - 4u;
        *(uint32_t*)ADDR(g_esp) = 0u;
        sub_005CDE20_orig();
        ++g_quadStatFlushes;
    }
    g_quadReplayGuard = 0;
    g_eax = savedEax; g_ebx = savedEbx; g_ecx = savedEcx; g_edx = savedEdx;
    g_esi = savedEsi; g_edi = savedEdi; g_ebp = savedEbp; g_esp = savedEsp;
    g_qbufCount = 0;
}

void nfs_particles_flush_deferred(void) {
    if (!g_quadReplayGuard && g_qbufCount > 0) {
        partFlushQuadBuf();
    }
}

void nfs_particles_on_present(void) {
    partInit();
    if (g_partForceEnable >= 0) {
        *(uint32_t*)ADDR(0x00870CECu) = (uint32_t)g_partForceEnable;
    }
    g_quadStatUniqSum += (uint32_t)g_quadUniqCount;
    if (g_partLog && ++g_partStatFrames >= 120u) {
        printf("[NFSU2 PARTICLE] avg/f: calls=%.1f kept=%.1f skip_dens=%.1f skip_cap=%.1f skip_prio=%.1f skip_ai=%.1f rain_skip=%.1f | quads: calls=%.1f kept=%.1f skip=%.1f flushes=%.1f adj_same=%.1f uniq_texfx=%.1f\n",
               (double)g_partStatCalls / g_partStatFrames,
               (double)g_partStatKept / g_partStatFrames,
               (double)g_partStatSkipDens / g_partStatFrames,
               (double)g_partStatSkipCap / g_partStatFrames,
               (double)g_partStatSkipPrio / g_partStatFrames,
               (double)g_partStatSkipAi / g_partStatFrames,
               (double)g_partStatRainSkip / g_partStatFrames,
               (double)g_quadStatCalls / g_partStatFrames,
               (double)g_quadStatKept / g_partStatFrames,
               (double)g_quadStatSkip / g_partStatFrames,
               (double)g_quadStatFlushes / g_partStatFrames,
               (double)g_quadStatAdjSame / g_partStatFrames,
               (double)g_quadStatUniqSum / g_partStatFrames);
        for (int i = 0; i < g_qhistN; ++i) {
            const float n = (g_qhist[i].count > 0u) ? (float)g_qhist[i].count : 1.0f;
            printf("[NFSU2 PARTICLE TEX] texId=0x%08x fx=0x%08x q08=0x%08x cnt=%u (%.1f/f) avgSz=(%.2f,%.2f) avgA=%.1f\n",
                   g_qhist[i].texId, g_qhist[i].fx, g_qhist[i].q08, g_qhist[i].count,
                   (double)g_qhist[i].count / g_partStatFrames,
                   g_qhist[i].sxSum / n, g_qhist[i].sySum / n, g_qhist[i].aSum / n);
        }
        if (g_partLog && g_rainLastPtr && aiValidGuest(g_rainLastPtr)) {
            const uint32_t r = g_rainLastPtr;
            printf("[NFSU2 RAIN] calls/f=%.1f orig(7FAA50=%u,8A1D38=0x%x) cur(7FAA50=%u,8A1D38=0x%x,803A60=%u,8A1D48=%u,8A1F34=%u,870CEC=%u) int=%.2f tgt=%.2f drops=%u layers=(%u,%u,%u) force=%d\n",
                   (double)g_rainLogCalls / g_partStatFrames,
                   g_rainOrig7FAA50, g_rainOrig8A1D38,
                   *(const uint32_t*)ADDR(0x007FAA50u),
                   *(const uint32_t*)ADDR(0x008A1D38u),
                   *(const uint32_t*)ADDR(0x00803A60u),
                   *(const uint32_t*)ADDR(0x008A1D48u),
                   *(const uint32_t*)ADDR(0x008A1F34u),
                   *(const uint32_t*)ADDR(0x00870CECu),
                   *(const float*)ADDR(r + 0x1F0u),
                   *(const float*)ADDR(r + 0x5094u),
                   *(const uint32_t*)ADDR(r + 0x1F4u),
                   *(const uint32_t*)ADDR(r + 0x4D1Cu),
                   *(const uint32_t*)ADDR(r + 0x4D20u),
                   *(const uint32_t*)ADDR(r + 0x4D24u),
                   g_forceRain);
            g_rainLogCalls = 0;
        }
        g_qhistN = 0;
        g_partStatFrames = g_partStatCalls = g_partStatKept = 0;
        g_partStatSkipDens = g_partStatSkipCap = g_partStatSkipPrio = g_partStatSkipAi = g_partStatRainSkip = 0;
        g_quadStatCalls = g_quadStatKept = g_quadStatSkip = g_quadStatFlushes = 0;
        g_quadStatAdjSame = g_quadStatUniqSum = 0;
        g_partDbgCount = 0;
    }
    g_partFrameCount = 0;
    g_partFrameKept = 0;
    g_partQuadKept = 0;
    g_quadHasLast = 0;
    g_quadUniqCount = 0;
    g_qbufCount = 0;
    g_qcapN = 0;
}

void sub_0061F880(void) {
    const int prevIn = g_inWheelEmitter;
    const uint32_t prevObj = g_curWheelObj;
    g_inWheelEmitter = 1;
    g_curWheelObj = g_ecx;
    sub_0061F880_orig();
    g_inWheelEmitter = prevIn;
    g_curWheelObj = prevObj;
}

void sub_00491E10(void) {
    partInit();
    /* Only apply filtering while actively driving in-game (GameFlowState == 6). */
    const uint32_t state = *(const uint32_t*)ADDR(0x008654A4u);
    if (state == 6u && (g_partDensity < 100 || g_partMaxFrame > 0 || g_partMaxPrio < 3 || !g_partAlwaysOn || g_partAiMode != 1 || g_partAiDistSq > 0.0f || g_partLog)) {
        ++g_partStatCalls;
        ++g_partFrameCount;
        const uint32_t emitter = *(const uint32_t*)ADDR(g_esp + 4u);
        const uint32_t spec = emitter ? *(const uint32_t*)ADDR(emitter + 0x1Cu) : 0u;
        const int alwaysOn = spec ? (*(const uint8_t*)ADDR(spec + 0x21u) != 0) : 0;
        int prio = spec ? (int)(int8_t)*(const uint8_t*)ADDR(spec + 0x1Fu) : 0;
        if (prio < 0 || prio > 3) prio = 0;

        if (!(g_partAlwaysOn && alwaysOn)) {
            /* AI/Bot & distant emitter culling: only filter wheel emitters (sub_0061F880)
             * so world/event icons, ground rings, and non-car alwaysOn effects are never culled. */
            if (emitter && g_inWheelEmitter && (g_partAiMode != 1 || g_partAiDistSq > 0.0f || g_partLog)) {
                const uint32_t curFrame = getD3D9PresentCount();
                const int usePlr = (aiPlayerFrame != 0xffffffffu && curFrame - aiPlayerFrame <= 4u);
                if (usePlr || g_partHasCam) {
                    const float refX = usePlr ? aiPlayerPos[0] : g_partCamX;
                    const float refY = usePlr ? aiPlayerPos[1] : g_partCamY;
                    const float refZ = usePlr ? aiPlayerPos[2] : g_partCamZ;
                    const float plrRadiusSq = usePlr ? (3.0f * 3.0f) : (9.0f * 9.0f);
                    const float ex = *(const float*)ADDR(emitter + 0x70u);
                    const float ey = *(const float*)ADDR(emitter + 0x74u);
                    const float ez = *(const float*)ADDR(emitter + 0x78u);
                    const float dx = ex - refX, dy = ey - refY, dz = ez - refZ;
                    const float d2 = dx * dx + dy * dy + dz * dz;
                    if (g_partLog && g_partDbgCount < 8u) {
                        ++g_partDbgCount;
                        printf("[NFSU2 PARTICLE DBG] wheel=1 obj=0x%x spec=0x%x always=%d em=(%.1f,%.1f,%.1f) ref=(%.1f,%.1f,%.1f) d2=%.1f usePlr=%d\n",
                               g_curWheelObj, spec, alwaysOn, ex, ey, ez, refX, refY, refZ, d2, usePlr);
                    }
                    int isBot = (d2 > plrRadiusSq);
                    if (!isBot && usePlr) {
                        /* Voronoi nearest-car test: catches bots parked/rubbing side-by-side inside plrRadius. */
                        for (int i = 0; i < MAX_BOT_TRACK; ++i) {
                            if (g_botTrack[i].car && (curFrame - g_botTrack[i].frame) <= 4u) {
                                const float bx = ex - g_botTrack[i].pos[0];
                                const float by = ey - g_botTrack[i].pos[1];
                                const float bz = ez - g_botTrack[i].pos[2];
                                const float bd2 = bx * bx + by * by + bz * bz;
                                if (bd2 < d2) {
                                    isBot = 1;
                                    break;
                                }
                            }
                        }
                    }
                    if (isBot) {
                        if (g_partAiDistSq > 0.0f && d2 > g_partAiDistSq) {
                            ++g_partStatSkipAi;
                            g_esp += 16u; /* ret 0xc */
                            return;
                        }
                        if (g_partAiMode == 0) {
                            ++g_partStatSkipAi;
                            g_esp += 16u;
                            return;
                        }
                        if (g_partAiMode == 2 && ((g_partAiToggle ^= 1) == 0)) {
                            ++g_partStatSkipAi;
                            g_esp += 16u;
                            return;
                        }
                    }
                }
            } else if (g_partLog && emitter && !g_inWheelEmitter && g_partDbgCount < 8u) {
                ++g_partDbgCount;
                const float ex = *(const float*)ADDR(emitter + 0x70u);
                const float ey = *(const float*)ADDR(emitter + 0x74u);
                const float ez = *(const float*)ADDR(emitter + 0x78u);
                printf("[NFSU2 PARTICLE DBG] wheel=0 obj=0x%x spec=0x%x always=%d em=(%.1f,%.1f,%.1f) plr=(%.1f,%.1f,%.1f)\n",
                       0u, spec, alwaysOn, ex, ey, ez, aiPlayerPos[0], aiPlayerPos[1], aiPlayerPos[2]);
            }

            if (g_partDensity <= 0) {
                ++g_partStatSkipDens;
                g_esp += 16u; /* ret 0xc */
                return;
            }
            if (prio > g_partMaxPrio) {
                ++g_partStatSkipPrio;
                g_esp += 16u;
                return;
            }
            if (g_partMaxFrame > 0 && g_partFrameKept >= g_partMaxFrame) {
                ++g_partStatSkipCap;
                g_esp += 16u;
                return;
            }
            if (g_partDensity < 100) {
                g_partAccum += g_partDensity;
                if (g_partAccum < 100) {
                    ++g_partStatSkipDens;
                    g_esp += 16u;
                    return;
                }
                g_partAccum -= 100;
            }
        }
        ++g_partFrameKept;
        ++g_partStatKept;
    } else if (g_partLog) {
        ++g_partStatCalls;
        ++g_partStatKept;
    }
    sub_00491E10_orig();
}

void sub_0061EEA0(void) {
    partInit();
    if (!g_partRain || g_rainDensity <= 0) {
        ++g_partStatRainSkip;
        g_esp += 4u; /* ret */
        return;
    }
    const uint32_t rainObj = g_ecx;
    if (!g_rainOrigCaptured) {
        g_rainOrigCaptured = 1;
        g_rainOrig7FAA50 = *(const uint32_t*)ADDR(0x007FAA50u);
        g_rainOrig8A1D38 = *(const uint32_t*)ADDR(0x008A1D38u);
        g_rainOrig803968 = *(const uint32_t*)ADDR(0x00803968u);
    }
    if (aiValidGuest(rainObj)) {
        g_rainLastPtr = rainObj;
        ++g_rainLogCalls;
        if (*(const uint32_t*)ADDR(0x008654A4u) == 6u) {
            const float dens = (float)g_rainDensity / 100.0f;
            if (g_forceRain) {
                *(uint32_t*)ADDR(0x007FAA50u) = 1u;
                *(float*)ADDR(0x00803968u) = dens;
                *(float*)ADDR(0x008A1D38u) = dens; /* non-zero triggers 0x803968 override in sub_00613730 */
                *(float*)ADDR(rainObj + 0x5094u) = dens;
                *(float*)ADDR(rainObj + 0x1F0u) = dens;
            } else if (g_rainDensity < 100) {
                /* Cap natural rain intensity/drop count without forcing rain when weather is dry. */
                const float curTgt = *(const float*)ADDR(rainObj + 0x5094u);
                const float curInt = *(const float*)ADDR(rainObj + 0x1F0u);
                if (curTgt > dens) *(float*)ADDR(rainObj + 0x5094u) = dens;
                if (curInt > dens) *(float*)ADDR(rainObj + 0x1F0u) = dens;
                if (curInt > 0.001f || curTgt > 0.001f) {
                    *(float*)ADDR(0x00803968u) = dens;
                    *(float*)ADDR(0x008A1D38u) = (curInt > dens) ? dens : curInt;
                } else {
                    *(uint32_t*)ADDR(0x008A1D38u) = g_rainOrig8A1D38;
                    *(uint32_t*)ADDR(0x00803968u) = g_rainOrig803968;
                }
            }
        }
    }
    sub_0061EEA0_orig();
}

void sub_005C0AE0(void) {
    if (g_quadReplayGuard) {
        sub_005C0AE0_orig();
        return;
    }
    partInit();
    const uint32_t q = *(const uint32_t*)ADDR(g_esp + 4u);
    const uint32_t tex = q ? *(const uint32_t*)ADDR(q) : 0u;
    const uint32_t fx  = q ? *(const uint32_t*)ADDR(q + 4u) : 0u;
    const uint32_t state = *(const uint32_t*)ADDR(0x008654A4u);

    if (g_partLog && state == 6u) {
        ++g_quadStatCalls;
        if (g_quadHasLast && tex == g_quadLastTex && fx == g_quadLastFx) {
            ++g_quadStatAdjSame;
        }
        g_quadLastTex = tex;
        g_quadLastFx = fx;
        g_quadHasLast = 1;
        const uint64_t key = ((uint64_t)fx << 32) | (uint64_t)tex;
        int found = 0;
        for (int i = 0; i < g_quadUniqCount; ++i) {
            if (g_quadUniqKeys[i] == key) { found = 1; break; }
        }
        if (!found && g_quadUniqCount < 64) g_quadUniqKeys[g_quadUniqCount++] = key;
        const uint32_t texId = tex ? *(const uint32_t*)ADDR(tex + 4u) : 0u;
        const uint32_t q08   = q ? *(const uint32_t*)ADDR(q + 8u) : 0u;
        const float sx = q ? *(const float*)ADDR(q + 0x30u) : 0.0f;
        const float sy = q ? *(const float*)ADDR(q + 0x34u) : 0.0f;
        const float qa = q ? *(const float*)ADDR(q + 0x2Cu) : 0.0f;
        int hi = -1;
        for (int i = 0; i < g_qhistN; ++i) {
            if (g_qhist[i].texId == texId && g_qhist[i].fx == fx && g_qhist[i].q08 == q08) { hi = i; break; }
        }
        if (hi < 0 && g_qhistN < NFSU2_QHIST_MAX) {
            hi = g_qhistN++;
            g_qhist[hi].texId = texId;
            g_qhist[hi].fx = fx;
            g_qhist[hi].q08 = q08;
            g_qhist[hi].count = 0;
            g_qhist[hi].sxSum = g_qhist[hi].sySum = g_qhist[hi].aSum = 0.0f;
        }
        if (hi >= 0) {
            ++g_qhist[hi].count;
            g_qhist[hi].sxSum += sx;
            g_qhist[hi].sySum += sy;
            g_qhist[hi].aSum += qa;
        }
    }

    /* Near-camera cull: drop smoke/particle quads slammed right into the camera lens. */
    if (state == 6u && q && g_partNearCullSq > 0.0f && g_partHasCam) {
        const float px = *(const float*)ADDR(q + 0x10u);
        const float py = *(const float*)ADDR(q + 0x14u);
        const float pz = *(const float*)ADDR(q + 0x18u);
        const float dx = px - g_partCamX, dy = py - g_partCamY, dz = pz - g_partCamZ;
        if (dx * dx + dy * dy + dz * dz < g_partNearCullSq) {
            ++g_quadStatSkip;
            g_eax = 1u;
            g_esp += 4u;
            return;
        }
    }

    /* Option A: per-(tex, fx) cap for square particle bursts (e.g. tire/launch smoke).
     * Non-square billboards (e.g. 2:1 floating race icons) are never capped, and each
     * (tex, fx) group gets its own budget so smoke cannot starve icons or ground rings. */
    if (state == 6u && g_partMaxQuads > 0 && q) {
        const float qsx = *(const float*)ADDR(q + 0x30u);
        const float qsy = *(const float*)ADDR(q + 0x34u);
        const float ax = qsx < 0.0f ? -qsx : qsx;
        const float ay = qsy < 0.0f ? -qsy : qsy;
        const float diff = ax > ay ? (ax - ay) : (ay - ax);
        const float maxA = ax > ay ? ax : ay;
        const int isNonSquareIcon = (maxA > 0.01f && diff > 0.05f * maxA);
        if (!isNonSquareIcon) {
            const uint64_t key = ((uint64_t)fx << 32) | (uint64_t)tex;
            int si = -1;
            for (int i = 0; i < g_qcapN; ++i) {
                if (g_qcapSlots[i].key == key) { si = i; break; }
            }
            if (si < 0 && g_qcapN < NFSU2_QCAP_SLOTS) {
                si = g_qcapN++;
                g_qcapSlots[si].key = key;
                g_qcapSlots[si].count = 0;
            }
            if (si >= 0) {
                if (g_qcapSlots[si].count >= g_partMaxQuads) {
                    ++g_quadStatSkip;
                    g_eax = 1u;
                    g_esp += 4u; /* cdecl ret */
                    return;
                }
                ++g_qcapSlots[si].count;
            }
        }
    }
    ++g_partQuadKept;
    ++g_quadStatKept;

    /* Option B: coalesce/sort quads inside batch window before flushing in sub_005CDE20. */
    if (state == 6u && g_partBatchMode >= 1 && q && g_qbufCount < NFSU2_QBUF_MAX) {
        struct PQuadEntry* e = &g_qbuf[g_qbufCount];
        e->tex = tex;
        e->fx = fx;
        e->origOrder = (uint32_t)g_qbufCount;
        memcpy(e->data, (const void*)ADDR(q), sizeof(e->data));
        if (g_partScalePct != 100) {
            float sx, sy;
            memcpy(&sx, e->data + 0x30, sizeof(float));
            memcpy(&sy, e->data + 0x34, sizeof(float));
            sx *= g_partScale;
            sy *= g_partScale;
            memcpy(e->data + 0x30, &sx, sizeof(float));
            memcpy(e->data + 0x34, &sy, sizeof(float));
        }
        if (g_partAlphaPct != 100) {
            float a;
            memcpy(&a, e->data + 0x2C, sizeof(float));
            a *= g_partAlpha;
            if (a > 255.0f) a = 255.0f;
            memcpy(e->data + 0x2C, &a, sizeof(float));
        }
        ++g_qbufCount;
        g_eax = 1u;
        g_esp += 4u;
        return;
    }

    if (state == 6u && q && g_partScalePct != 100) {
        *(float*)ADDR(q + 0x30u) *= g_partScale;
        *(float*)ADDR(q + 0x34u) *= g_partScale;
    }
    if (state == 6u && q && g_partAlphaPct != 100) {
        float a = *(float*)ADDR(q + 0x2Cu) * g_partAlpha;
        *(float*)ADDR(q + 0x2Cu) = (a > 255.0f) ? 255.0f : a;
    }
    sub_005C0AE0_orig();
}

void sub_005CDE20(void) {
    if (g_quadReplayGuard) {
        sub_005CDE20_orig();
        return;
    }
    if (g_qbufCount > 0) {
        partFlushQuadBuf();
        g_eax = 1u;
        g_esp += 4u;
        return;
    }
    if (g_partLog && *(const uint32_t*)ADDR(0x0087074Cu) != 0u) {
        ++g_quadStatFlushes;
    }
    sub_005CDE20_orig();
}
#else
void nfs_particle_set_cam(float x, float y, float z) { (void)x; (void)y; (void)z; }
int nfs_distant_ai_rate(void) { return 0; }
int nfs_car_detail_active(void) { return 0; }
int nfs_car_detail_filter_model(uint32_t model, uint32_t* flags, uint32_t solidCount) {
    (void)model; (void)flags; (void)solidCount; return 0;
}
#endif
