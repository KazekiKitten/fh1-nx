/* This file builds as gnu99 / c99 in Model 2 and YabaSanshiro; libnx's service.h uses C11 static_assert and
   typeof, which those modes lack under these names. */
#include <assert.h>
#if !defined(__cplusplus) && (!defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L)
#ifndef static_assert
#define static_assert(e, ...) _Static_assert(e, #e)
#endif
#ifndef typeof
#define typeof __typeof__
#endif
#endif
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include "mctrig.h"

#define MCTRIG_MC_CMD_GET_BUILD     1
#define MCTRIG_MC_CMD_GET_STATE     100
#define MCTRIG_MC_CMD_LIST          101
#define MCTRIG_MC_CMD_RELOAD        102
#define MCTRIG_MC_CMD_GET_STATE_EX  103
#define MCTRIG_MC_CMD_GET_TOUCHPAD  104
#define MCTRIG_SC_CMD_GET_VERSION   0
#define MCTRIG_SC_CMD_GET_STATE     1
#define MCTRIG_SC_CMD_RELOAD        2
#define MCTRIG_SC_CMD_GET_STATE_EX  3
#define MCTRIG_SC_CMD_SET_APP       5
#define MCTRIG_SC_CMD_GET_POINTER   6
#define MCTRIG_MC_CMD_SET_APP       106
#define MCTRIG_MC_CMD_SET_GAME      107
#define MCTRIG_SC_CMD_SET_GAME      7
#define MCTRIG_SC_CMD_GET_TOUCHPAD  4
#define MCTRIG_MC_CMD_SET_PREVIEW   108
#define MCTRIG_SC_CMD_SET_PREVIEW   8
#define MCTRIG_SC_CMD_GET_ACTIVE_TOUCHPAD 9
#define MCTRIG_SC_CMD_OPEN_ULTRAHAND 10
#define MCTRIG_MC_CMD_GET_ACTIVE_TOUCHPAD 105
#define MCTRIG_MC_CMD_MACRO_RECORD  111
#define MCTRIG_MC_CMD_MACRO_STOP    112
#define MCTRIG_MC_CMD_MACRO_PLAY    113
#define MCTRIG_MC_CMD_MACRO_STATUS  114
#define MCTRIG_MC_CMD_GET_CPU_LOAD  115
#define MCTRIG_MC_CMD_SAVE_LOG      117 /* MisSys R55: save the controller log (name) */
#define MCTRIG_MC_CMD_LOG_STATUS    118 /* MisSys R55: how the last save went */
#define MCTRIG_MC_CMD_GYRO_POINTER  119 /* CTB 0.5.10: the gyro pointer (gyro_mode = pointer) */
#define MCTRIG_MC_CMD_GET_SHARED_STATE 116 /* MisSys Mission Control 0.4.99B: McTrigMcShared below */
#define MCTRIG_SC_CMD_MACRO_RECORD  13
#define MCTRIG_SC_CMD_MACRO_STOP    14
#define MCTRIG_SC_CMD_MACRO_PLAY    15
#define MCTRIG_SC_CMD_MACRO_STATUS  16
#define MCTRIG_SC_CMD_TOUCH_GAMEPAD 17
#define MCTRIG_SC_CMD_GET_CPU_LOAD 18
#define MCTRIG_SC_CMD_GET_MOTION 20 /* sctrig v17 */
#define MCTRIG_SC_CMD_SET_OUTPUT 22          /* sctrig v19 (CTB 0.5.25) */
#define MCTRIG_SC_CMD_SET_OVERLAY_REQUEST 23 /* sctrig v19 */
#define MCTRIG_SC_CMD_GET_OVERLAY_REQUEST 24 /* sctrig v19 */
#define MCTRIG_SC_CMD_SAVE_INPUT_LOG 25      /* sctrig v20 (CTB 0.5.63) */
#define MCTRIG_SC_CMD_TOUCH_GAMEPAD_MOTION 26 /* sctrig v21 (CTB 0.5.74) */
#define MCTRIG_SC_CMD_LEASE_TOUCH_REPORT 27   /* sctrig v22 (CTB 0.5.77) */
#define MCTRIG_MC_CMD_LEASE_TOUCH_REPORT 123  /* CTB 0.5.77 Mission Control */
#define MCTRIG_MC_CMD_SET_COLOURS 124         /* CTB 0.6.14 Mission Control */
#define MCTRIG_MC_CMD_SET_OUTPUT 120         /* CTB 0.5.25 Mission Control */
#define MCTRIG_SC_CMD_GET_SHARED_STATE 19 /* sctrig v16: the read-only shared state below */

/* sctrig v16: every player's state in a 4 KB shared memory sys-con writes (AnalogTriggerServer.cpp's SharedState -
 * keep the two the same). Mapped once; reading it is a memory read: no request, nothing woken in sys-con. */
#define MCTRIG_SHARED_MAGIC 0x5354434Du /* "MCTS" */
typedef struct {
    u32 seq;            /* odd while sys-con writes the slot */
    u32 reserved;
    McTrigStateEx state;
    McTrigTouchpad touch;
} McTrigSharedSlot;
typedef struct {
    u32 magic;
    u32 version;
    u32 player_count;
    u32 pointer_seq;
    McTrigPointer pointer;
    u64 heartbeat;      /* sys-con writes it about once a second */
    McTrigSharedSlot slot[8];
} McTrigShared;
_Static_assert(sizeof(McTrigSharedSlot) == 0x50, "McTrigSharedSlot");
_Static_assert(sizeof(McTrigShared) <= 0x1000, "McTrigShared");

/* Mission Control's shared state (command 116; analog_trigger_registry.hpp's SharedPadState - keep the two the same).
 * Its slots are by Bluetooth address, as Mission Control knows pads; the npad slot's address comes from hid:sys as before. */
#define MCTRIG_MC_SHARED_MAGIC 0x534D434Du /* "MCMS" */
typedef struct {
    u32 seq;            /* odd while Mission Control writes the slot */
    u32 in_use;
    BtdrvAddress address;
    u8  reserved[2];
    McTrigStateEx state;
    McTrigTouchpad touch;   /* no fingers while [touchpad] mode = off */
} McTrigMcSharedSlot;
typedef struct {
    u32 magic;
    u32 version;
    u32 slot_count;
    u32 reserved;
    u64 heartbeat;      /* Mission Control's last write or request */
    u64 reserved2;
    McTrigMcSharedSlot slot[8];
} McTrigMcShared;
_Static_assert(sizeof(McTrigMcSharedSlot) == 0x58, "McTrigMcSharedSlot");
_Static_assert(sizeof(McTrigMcShared) <= 0x1000, "McTrigMcShared");
#define MCTRIG_SM_AMS_HAS_SERVICE   65100
#define MCTRIG_NPAD_SLOTS           8

static Service g_mcSrv;
static int g_gyroSupport = -1; /* CTB 0.5.14: Mission Control has the gyro pointer: -1 not asked yet, 0 no, 1 yes */
static Service g_scSrv;
static bool    g_mcAnalog;
static bool    g_hidsysOpen;
static u32     g_scVersion;

static SharedMemory g_scShm;
static const McTrigShared *g_scShared; /* NULL: requests as before */

/* sys-con still writes it: its heartbeat is under 3 s old (a sys-con that stopped leaves the memory frozen). */
static bool sharedAlive(void) {
    if (!g_scShared)
        return false;
    const u64 hb = __atomic_load_n(&g_scShared->heartbeat, __ATOMIC_ACQUIRE), now = armGetSystemTick();
    return now < hb || now - hb < armGetSystemTickFreq() * 3;
}

/* One slot, copied while sys-con isn't halfway through writing it (a few tries; false: ask the old way). */
static bool sharedSlot(u32 idx, McTrigStateEx *state, McTrigTouchpad *touch) {
    if (!g_scShared || idx >= 8 || !sharedAlive())
        return false;
    const McTrigSharedSlot *sl = &g_scShared->slot[idx];
    for (int tries = 0; tries < 8; tries++) {
        const u32 a = __atomic_load_n(&sl->seq, __ATOMIC_ACQUIRE);
        if (a & 1)
            continue;
        McTrigStateEx st;
        McTrigTouchpad tp;
        memcpy(&st, (const void *)&sl->state, sizeof(st));
        memcpy(&tp, (const void *)&sl->touch, sizeof(tp));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&sl->seq, __ATOMIC_RELAXED) != a)
            continue;
        if (state)
            *state = st;
        if (touch)
            *touch = tp;
        return true;
    }
    return false;
}

static bool sharedPointer(McTrigPointer *out) {
    if (!g_scShared || !sharedAlive())
        return false;
    for (int tries = 0; tries < 8; tries++) {
        const u32 a = __atomic_load_n(&g_scShared->pointer_seq, __ATOMIC_ACQUIRE);
        if (a & 1)
            continue;
        McTrigPointer p;
        memcpy(&p, (const void *)&g_scShared->pointer, sizeof(p));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&g_scShared->pointer_seq, __ATOMIC_RELAXED) != a)
            continue;
        *out = p;
        return true;
    }
    return false;
}

/* Maps sys-con's shared state (sctrig v16); without it everything goes by request as before. */
static void openShared(void) {
    if (g_scShared || g_scVersion < 16)
        return;
    Handle h = INVALID_HANDLE;
    if (R_FAILED(serviceDispatch(&g_scSrv, MCTRIG_SC_CMD_GET_SHARED_STATE,
            .out_handle_attrs = { SfOutHandleAttr_HipcCopy },
            .out_handles = &h)))
        return;
    shmemLoadRemote(&g_scShm, h, 0x1000, Perm_R);
    if (R_FAILED(shmemMap(&g_scShm))) {
        shmemClose(&g_scShm);
        return;
    }
    const McTrigShared *sh = (const McTrigShared *)shmemGetAddr(&g_scShm);
    if (__atomic_load_n(&sh->magic, __ATOMIC_ACQUIRE) != MCTRIG_SHARED_MAGIC || sh->version < 1) {
        shmemClose(&g_scShm);
        return;
    }
    g_scShared = sh;
}

static SharedMemory g_mcShm;
static const McTrigMcShared *g_mcShared; /* NULL: requests as before */

/* Mission Control wrote it, or answered a request, in the last 3 s. A pad that only reports when something changes
 * (and no request since) lets it go stale: then one request goes out, which brings the heartbeat back. */
static bool mcSharedAlive(void) {
    if (!g_mcShared)
        return false;
    const u64 hb = __atomic_load_n(&g_mcShared->heartbeat, __ATOMIC_ACQUIRE), now = armGetSystemTick();
    return now < hb || now - hb < armGetSystemTickFreq() * 3;
}

static bool sameAddress(const BtdrvAddress *a, const BtdrvAddress *b) {
    return memcmp(a, b, sizeof(*a)) == 0;
}

/* The slot with this pad, copied while Mission Control isn't halfway through it. True: answered (found or not);
 * false: ask Mission Control instead. */
static bool mcSharedFind(const BtdrvAddress *addr, McTrigStateEx *state, McTrigTouchpad *touch) {
    if (!mcSharedAlive())
        return false;
    for (u32 i = 0; i < 8; i++) {
        const McTrigMcSharedSlot *sl = &g_mcShared->slot[i];
        for (int tries = 0;; tries++) {
            if (tries == 8)
                return false;
            const u32 a = __atomic_load_n(&sl->seq, __ATOMIC_ACQUIRE);
            if (a & 1)
                continue;
            McTrigMcSharedSlot copy;
            memcpy(&copy, (const void *)sl, sizeof(copy));
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if (__atomic_load_n(&sl->seq, __ATOMIC_RELAXED) != a)
                continue;
            if (copy.in_use && sameAddress(&copy.address, addr)) {
                if (state)
                    *state = copy.state;
                if (touch)
                    *touch = copy.touch;
                return true;
            }
            break;
        }
    }
    if (state)
        memset(state, 0, sizeof(*state));
    if (touch)
        memset(touch, 0, sizeof(*touch));
    return true;
}

/* Maps Mission Control's shared state; an older Mission Control has no command 116 and everything goes by request. */
static void openMcShared(void) {
    if (g_mcShared)
        return;
    Handle h = INVALID_HANDLE;
    if (R_FAILED(serviceDispatch(&g_mcSrv, MCTRIG_MC_CMD_GET_SHARED_STATE,
            .out_handle_attrs = { SfOutHandleAttr_HipcCopy },
            .out_handles = &h)) || h == INVALID_HANDLE)
        return;
    shmemLoadRemote(&g_mcShm, h, 0x1000, Perm_R);
    if (R_FAILED(shmemMap(&g_mcShm))) {
        shmemClose(&g_mcShm);
        return;
    }
    const McTrigMcShared *sh = (const McTrigMcShared *)shmemGetAddr(&g_mcShm);
    if (__atomic_load_n(&sh->magic, __ATOMIC_ACQUIRE) != MCTRIG_MC_SHARED_MAGIC || sh->version < 1) {
        shmemClose(&g_mcShm);
        return;
    }
    g_mcShared = sh;
}

static void closeMcShared(void) {
    if (g_mcShared) {
        g_mcShared = NULL;
        shmemClose(&g_mcShm);
    }
}

static void closeShared(void) {
    if (g_scShared) {
        g_scShared = NULL;
        shmemClose(&g_scShm);
    }
}

// Cached npad slot -> Bluetooth address, so we don't hit hid:sys every frame.
static BtdrvAddress g_npadAddr[MCTRIG_NPAD_SLOTS];
static bool         g_npadAddrValid[MCTRIG_NPAD_SLOTS];
/* R39: the slot's second controller (a Joy-Con pair: the other half), all zero when there is none; looked up
 * again every second (the first one is checked by its state, the second only by this). */
static BtdrvAddress g_npadAddr2[MCTRIG_NPAD_SLOTS];
static u64          g_npadAddr2Tick[MCTRIG_NPAD_SLOTS];
// A slot whose controller isn't one of Mission Control's (Joy-Con, a USB pad...): when we last found that out.
// Asked again only a second later - otherwise every query re-read hid:sys twice and asked Mission Control twice,
// every frame, for every such slot (system services on core 3).
static u64          g_npadMissTick[MCTRIG_NPAD_SLOTS];
// The same for sys-con: a slot whose controller isn't sys-con's is asked again only after 250 ms. A pad plugged in
// is still picked up within a quarter second, and a Joy-Con / Bluetooth slot no longer costs a sys-con request
// every frame.
static u64          g_scMissTick[MCTRIG_NPAD_SLOTS];
static u64          g_scTouchMissTick[MCTRIG_NPAD_SLOTS]; // the same for "no touchpad on this slot"
// The last answer for each slot: asked again within 4 ms (the same frame - pFBNeo asks once for L2 and once for
// R2, other emulators from more than one place), the answer is reused instead of asking the sysmodules again.
static McTrigState   g_lastState[MCTRIG_NPAD_SLOTS];
static u64           g_lastStateTick[MCTRIG_NPAD_SLOTS];
static McTrigStateEx g_lastEx[MCTRIG_NPAD_SLOTS];
static u64           g_lastExTick[MCTRIG_NPAD_SLOTS];
// The trackpad pointer: off is asked again only after 250 ms (it turns on with the touchpad mode, not with a
// touch). Mission Control without the active-touchpad command (an older build) is not asked again.
static u64          g_pointerOffTick;
static bool         g_mcNoActiveTouch;

static bool recentTick(u64 tick, u64 per_second_div) {
    return tick != 0 && armGetSystemTick() - tick < armGetSystemTickFreq() / per_second_div;
}

static u64 nowTick(void) {
    u64 t = armGetSystemTick();
    return t ? t : 1;
}

static void resetQueryCaches(void) {
    memset(g_npadAddrValid, 0, sizeof(g_npadAddrValid));
    memset(g_npadMissTick, 0, sizeof(g_npadMissTick));
    memset(g_scMissTick, 0, sizeof(g_scMissTick));
    memset(g_scTouchMissTick, 0, sizeof(g_scTouchMissTick));
    memset(g_lastStateTick, 0, sizeof(g_lastStateTick));
    memset(g_lastExTick, 0, sizeof(g_lastExTick));
    g_pointerOffTick = 0;
    g_mcNoActiveTouch = false;
}

// smGetService on a name nobody registered waits until someone does, so ask
// Atmosphere's sm first whether the service exists.
static bool serviceRegistered(const char *name) {
    u8 has = 0;
    SmServiceName sn = smEncodeName(name);
    Result rc = tipcDispatchInOut(smGetServiceSessionTipc(), MCTRIG_SM_AMS_HAS_SERVICE, sn, has);
    return R_SUCCEEDED(rc) && (has & 1);
}

static Result openIfRegistered(Service *srv, const char *name) {
    if (serviceIsActive(srv))
        return 0;
    if (!serviceRegistered(name))
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    return smGetService(srv, name);
}

static Result readBuild(Service *srv, char *out, size_t out_size) {
    struct { char version[64]; } tmp;
    memset(&tmp, 0, sizeof(tmp));
    Result rc = serviceDispatchOut(srv, MCTRIG_MC_CMD_GET_BUILD, tmp);
    if (R_SUCCEEDED(rc) && out_size > 0) {
        tmp.version[sizeof(tmp.version) - 1] = '\0';
        strncpy(out, tmp.version, out_size - 1);
        out[out_size - 1] = '\0';
    }
    return rc;
}


/* ------------------------------------------------------------------------------------------
 * Per-app tuning ([app.<name>] in settings.ini).
 *
 * Every Homebrew Menu app runs under the same title, so the sysmodules can't tell Flycast from
 * ARMSX2. This library knows which .nro it is linked into (argv[0]), so when settings.ini has
 * an [app.<nro name>] section it re-applies the tuning itself from the raw values:
 * [default] -> [pad.<id>] -> [game.<title id>] -> [app.<name>], each game / app section followed by
 * its one-controller twin "...@<pad id>" ([app.flycast@a1b2c3d4e5f6]), as in the sysmodules.
 * Without such a section nothing changes: the sysmodules' tuned values are passed through.
 * ---------------------------------------------------------------------------------------- */

#define MCTRIG_SETTINGS_PATH "sdmc:/config/MisSys-Control/settings.ini"
#define MCTRIG_MAX_PADS      16
#define MCTRIG_SET_DZ        1
#define MCTRIG_SET_MAX       2
#define MCTRIG_SET_CURVE     4
#define MCTRIG_SET_ANALOG    8
#define MCTRIG_SET_PRESS     16

typedef struct {
    u8  deadzone, max, set, digital, press;
    u16 curve_x100;
} McTrigSide;

typedef struct {
    McTrigSide side[2];
} McTrigLayer;

#define MCTRIG_RUNNING_APP_PATH  "sdmc:/config/MisSys-Control/running_app.txt"
#define MCTRIG_RECENT_GAMES_PATH "sdmc:/config/MisSys-Control/recent_games.txt"
#define MCTRIG_RECENT_GAMES_MAX  100
#define MCTRIG_GAME_ID_MAX       32

typedef struct {
    char        id[17];
    McTrigLayer layer;
} McTrigPadLayer;

#define MCTRIG_MAX_PAD_PROFILES 8
enum { McTrigScope_Game, McTrigScope_App, McTrigScope_AppGame };

typedef struct {
    u8          scope;
    char        id[17];
    McTrigLayer layer;
} McTrigPadProfile;

static char           g_appName[64];
static char           g_gameId[MCTRIG_GAME_ID_MAX + 1];
static bool           g_appActive;
static bool           g_contextSet;   /* mctrigSetContext: overlay/diagnostic use */
static bool           g_forceTuning;  /* always tune client-side (overlay) */
static u64            g_contextProgramId;
static McTrigLayer    g_layerDefault, g_layerGame, g_layerApp, g_layerAppGame;
static McTrigPadLayer g_layerPads[MCTRIG_MAX_PADS];
static int            g_layerPadCount;
static McTrigPadProfile g_layerPadProfiles[MCTRIG_MAX_PAD_PROFILES];
static int              g_layerPadProfileCount;

static McTrigLayer *padProfile(u8 scope, const char *pad_id) {
    const size_t n = strlen(pad_id);
    if (n == 0 || n > 16)
        return NULL;
    for (int i = 0; i < g_layerPadProfileCount; i++)
        if (g_layerPadProfiles[i].scope == scope && strcasecmp(g_layerPadProfiles[i].id, pad_id) == 0)
            return &g_layerPadProfiles[i].layer;
    if (g_layerPadProfileCount == MCTRIG_MAX_PAD_PROFILES)
        return NULL;
    McTrigPadProfile *p = &g_layerPadProfiles[g_layerPadProfileCount++];
    memset(p, 0, sizeof(*p));
    p->scope = scope;
    memcpy(p->id, pad_id, n + 1);
    return &p->layer;
}

static bool padProfileSet(u8 scope) {
    for (int i = 0; i < g_layerPadProfileCount; i++)
        if (g_layerPadProfiles[i].scope == scope && (g_layerPadProfiles[i].layer.side[0].set || g_layerPadProfiles[i].layer.side[1].set))
            return true;
    return false;
}

extern int    __system_argc;
extern char **__system_argv;

static char g_appNameOverride[64];

void mctrigSetAppName(const char *name) {
    size_t n = 0;
    for (const char *c = name ? name : ""; *c && n + 1 < sizeof(g_appNameOverride); c++)
        g_appNameOverride[n++] = (char)tolower((unsigned char)*c);
    g_appNameOverride[n] = '\0';
}

static void detectAppName(void) {
    g_appName[0] = '\0';
    if (g_appNameOverride[0] != '\0') {
        strcpy(g_appName, g_appNameOverride);
        return;
    }
    if (__system_argc < 1 || __system_argv == NULL || __system_argv[0] == NULL)
        return;
    const char *path = __system_argv[0];
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t n = 0;
    for (const char *c = base; *c && n + 1 < sizeof(g_appName); c++)
        g_appName[n++] = (char)tolower((unsigned char)*c);
    g_appName[n] = '\0';
    char *dot = strrchr(g_appName, '.');
    if (dot && strcmp(dot, ".nro") == 0)
        *dot = '\0';
}

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t')
        s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
        *--e = '\0';
    return s;
}

static bool setKey(McTrigSide *side, const char *key, const char *value) {
    char *end = NULL;
    if (strcasecmp(key, "deadzone") == 0) {
        long v = strtol(value, &end, 10);
        if (end == value || v < 0 || v > 50) return false;
        side->deadzone = (u8)v; side->set |= MCTRIG_SET_DZ;
        return true;
    }
    if (strcasecmp(key, "max") == 0) {
        long v = strtol(value, &end, 10);
        if (end == value || v < 50 || v > 100) return false;
        side->max = (u8)v; side->set |= MCTRIG_SET_MAX;
        return true;
    }
    if (strcasecmp(key, "curve") == 0) {
        float f = strtof(value, &end);
        if (end == value || !(f >= 0.25f && f <= 4.0f)) return false; /* CTB 0.5.39: "nan" fails here too */
        side->curve_x100 = (u16)(f * 100.0f + 0.5f); side->set |= MCTRIG_SET_CURVE;
        return true;
    }
    if (strcasecmp(key, "press") == 0) {
        long v = strtol(value, &end, 10);
        if (end == value || v < 5 || v > 95) return false;
        side->press = (u8)v; side->set |= MCTRIG_SET_PRESS;
        return true;
    }
    if (strcasecmp(key, "analog") == 0) {
        static const char *const on[] = {"on", "true", "yes", "1"}, *const off[] = {"off", "false", "no", "0"};
        for (int i = 0; i < 4; i++) {
            if (strcasecmp(value, on[i]) == 0)  { side->digital = 0; side->set |= MCTRIG_SET_ANALOG; return true; }
            if (strcasecmp(value, off[i]) == 0) { side->digital = 1; side->set |= MCTRIG_SET_ANALOG; return true; }
        }
        return false;
    }
    return false;
}

static void handleKey(McTrigLayer *layer, const char *key, const char *value) {
    if (strncasecmp(key, "l_", 2) == 0)
        setKey(&layer->side[0], key + 2, value);
    else if (strncasecmp(key, "r_", 2) == 0)
        setKey(&layer->side[1], key + 2, value);
    else {
        setKey(&layer->side[0], key, value);
        setKey(&layer->side[1], key, value);
    }
}

static void loadAppTuning(void) {
    memset(&g_layerDefault, 0, sizeof(g_layerDefault));
    memset(&g_layerGame, 0, sizeof(g_layerGame));
    memset(&g_layerApp, 0, sizeof(g_layerApp));
    memset(&g_layerAppGame, 0, sizeof(g_layerAppGame));
    memset(g_layerPads, 0, sizeof(g_layerPads));
    g_layerPadCount = 0;
    memset(g_layerPadProfiles, 0, sizeof(g_layerPadProfiles));
    g_layerPadProfileCount = 0;
    g_appActive = false;
    if (g_appName[0] == '\0' && !g_forceTuning)
        return;

    u64 program_id = 0;
    if (g_contextSet)
        program_id = g_contextProgramId;
    else
        svcGetInfo(&program_id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);

    FILE *f = fopen(MCTRIG_SETTINGS_PATH, "r");
    if (f == NULL)
        return;

    char line[256];
    McTrigLayer *layer = NULL;
    while (fgets(line, sizeof(line), f)) {
        char *t = trim(line);
        if (*t == '\0' || *t == ';' || *t == '#')
            continue;
        if (*t == '[') {
            char *close = strchr(t, ']');
            layer = NULL;
            if (close == NULL)
                continue;
            *close = '\0';
            char *sec = trim(t + 1);
            /* "<section>@<pad id>": one controller's twin of a game / app section */
            char *at = strrchr(sec, '@');
            const char *pad = NULL;
            if (at != NULL && (strncasecmp(sec, "app.", 4) == 0 || strncasecmp(sec, "game.", 5) == 0)) {
                *at = '\0';
                pad = at + 1;
            }
            if (strcasecmp(sec, "default") == 0)
                layer = &g_layerDefault;
            else if (strncasecmp(sec, "app.", 4) == 0 && strcasecmp(sec + 4, g_appName) == 0)
                layer = pad ? padProfile(McTrigScope_App, pad) : &g_layerApp;
            else if (strncasecmp(sec, "app.", 4) == 0 && g_appName[0] != '\0' && g_gameId[0] != '\0') {
                const size_t n = strlen(g_appName);
                if (strncasecmp(sec + 4, g_appName, n) == 0 && sec[4 + n] == '/' && strcasecmp(sec + 5 + n, g_gameId) == 0)
                    layer = pad ? padProfile(McTrigScope_AppGame, pad) : &g_layerAppGame;
            }
            else if (strncasecmp(sec, "game.", 5) == 0) {
                char *end = NULL;
                unsigned long long tid = strtoull(sec + 5, &end, 16);
                if (end != sec + 5 && *end == '\0' && tid != 0 && tid == program_id)
                    layer = pad ? padProfile(McTrigScope_Game, pad) : &g_layerGame;
            } else if (strncasecmp(sec, "pad.", 4) == 0 && strlen(sec + 4) > 0 && strlen(sec + 4) <= 16) {
                for (int i = 0; i < g_layerPadCount && layer == NULL; i++)
                    if (strcasecmp(g_layerPads[i].id, sec + 4) == 0)
                        layer = &g_layerPads[i].layer;
                if (layer == NULL && g_layerPadCount < MCTRIG_MAX_PADS) {
                    strncpy(g_layerPads[g_layerPadCount].id, sec + 4, 16);
                    layer = &g_layerPads[g_layerPadCount++].layer;
                }
            }
            continue;
        }
        if (layer == NULL)
            continue;
        char *eq = strchr(t, '=');
        if (eq == NULL)
            continue;
        *eq = '\0';
        char *value = trim(eq + 1);
        char *sc = strchr(value, ';');
        if (sc)
            *sc = '\0';
        handleKey(layer, trim(t), trim(value));
    }
    fclose(f);

    g_appActive = g_forceTuning || g_layerApp.side[0].set != 0 || g_layerApp.side[1].set != 0 ||
                  g_layerAppGame.side[0].set != 0 || g_layerAppGame.side[1].set != 0 ||
                  padProfileSet(McTrigScope_App) || padProfileSet(McTrigScope_AppGame);
}

static void overlay(McTrigSide *out, const McTrigSide *in) {
    if (in->set & MCTRIG_SET_DZ)    out->deadzone = in->deadzone;
    if (in->set & MCTRIG_SET_MAX)   out->max = in->max;
    if (in->set & MCTRIG_SET_CURVE) out->curve_x100 = in->curve_x100;
    if (in->set & MCTRIG_SET_ANALOG) out->digital = in->digital;
    if (in->set & MCTRIG_SET_PRESS)  out->press = in->press;
}

/* t^e for t in (0,1], e in [0.25, 4] without libm, so apps that don't link -lm still build.
 * exp(e * ln t); accurate to ~1e-6, far below one step of the 16-bit trigger value. */
static float mctrigPow(float t, float e) {
    if (t <= 0.0f)
        return 0.0f;
    union { float f; u32 u; } v = { t };
    int k = (int)((v.u >> 23) & 0xFF) - 127;          /* t = m * 2^k, m in [1,2) */
    v.u = (v.u & 0x007FFFFF) | 0x3F800000;
    const float m = v.f;
    const float z = (m - 1.0f) / (m + 1.0f), z2 = z * z;  /* ln m = 2 atanh z */
    const float ln_m = 2.0f * z * (1.0f + z2 * (1.0f / 3 + z2 * (1.0f / 5 + z2 * (1.0f / 7 + z2 * (1.0f / 9)))));
    float x = e * (ln_m + k * 0.69314718f);           /* x <= 0 */
    if (x < -87.0f)
        return 0.0f;
    const int n = (int)(x * 1.44269504f) - 1;         /* e^x = 2^n * e^r, r in [0, ln2) */
    const float r = x - n * 0.69314718f;
    float er = 1.0f, term = 1.0f;
    for (int i = 1; i < 12; i++) {
        term *= r / i;
        er += term;
    }
    union { float f; u32 u; } p2;
    p2.u = (u32)(n + 127) << 23;
    return er * p2.f;
}

/* Same maths as missys::Apply in the sysmodules. */
static u16 applyCurve(const McTrigSide *c, u16 raw) {
    if (c->digital)
        return raw >= (u32)c->press * 65535u / 100u ? 65535 : 0;
    const float x = raw / 65535.0f;
    const float lo = c->deadzone / 100.0f;
    const float hi = c->max / 100.0f;
    if (x <= lo)
        return 0;
    if (x >= hi || hi <= lo)
        return 65535;
    float t = (x - lo) / (hi - lo);
    if (c->curve_x100 != 100)
        t = mctrigPow(t, c->curve_x100 / 100.0f);
    return (u16)(t * 65535.0f + 0.5f);
}

static void overlayPadProfile(McTrigSide *out, u8 scope, const char *pad_id, int side, u8 *seen, u8 flag) {
    for (int i = 0; pad_id != NULL && i < g_layerPadProfileCount; i++)
        if (g_layerPadProfiles[i].scope == scope && strcasecmp(g_layerPadProfiles[i].id, pad_id) == 0) {
            if (g_layerPadProfiles[i].layer.side[side].set) *seen |= flag;
            overlay(out, &g_layerPadProfiles[i].layer.side[side]);
        }
}

/* Resolves [default] -> [pad.<id>] -> [game.<title id>] -> [app.<name>] -> [app.<name>/<game id>]
 * for one trigger, each game / app layer followed by its "@<pad id>" twin. */
static McTrigSide resolveSide(const char *pad_id, int side, u8 *layers) {
    McTrigSide c;
    c.deadzone = 0; c.max = 100; c.curve_x100 = 100; c.set = 0; c.digital = 0; c.press = 50;
    u8 seen = 0;
    if (g_layerDefault.side[side].set) seen |= McTrigLayer_Default;
    overlay(&c, &g_layerDefault.side[side]);
    for (int i = 0; pad_id != NULL && i < g_layerPadCount; i++)
        if (strcasecmp(g_layerPads[i].id, pad_id) == 0) {
            if (g_layerPads[i].layer.side[side].set) seen |= McTrigLayer_Pad;
            overlay(&c, &g_layerPads[i].layer.side[side]);
        }
    if (g_layerGame.side[side].set) seen |= McTrigLayer_Game;
    overlay(&c, &g_layerGame.side[side]);
    overlayPadProfile(&c, McTrigScope_Game, pad_id, side, &seen, McTrigLayer_Game);
    if (g_layerApp.side[side].set) seen |= McTrigLayer_App;
    overlay(&c, &g_layerApp.side[side]);
    overlayPadProfile(&c, McTrigScope_App, pad_id, side, &seen, McTrigLayer_App);
    if (g_layerAppGame.side[side].set) seen |= McTrigLayer_AppGame;
    overlay(&c, &g_layerAppGame.side[side]);
    overlayPadProfile(&c, McTrigScope_AppGame, pad_id, side, &seen, McTrigLayer_AppGame);
    if (layers)
        *layers = seen;
    return c;
}

static u16 applyAppTuning(const char *pad_id, int side, u16 raw) {
    McTrigSide c = resolveSide(pad_id, side, NULL);
    return applyCurve(&c, raw);
}

Result mctrigGetTuning(const char *pad_id, int side, McTrigTuning *out) {
    u8 layers = 0;
    McTrigSide c = resolveSide(pad_id, side ? 1 : 0, &layers);
    out->deadzone = c.deadzone;
    out->max = c.max;
    out->curve_x100 = c.curve_x100;
    out->layers = layers;
    out->analog = c.digital ? 0 : 1;
    out->press = c.press;
    return 0;
}

static void sanitizeGameId(const char *in, char *out);

void mctrigSetContext(const char *app_name, const char *game_id, u64 program_id) {
    char app[sizeof(g_appName)];
    size_t n = 0;
    for (const char *c = app_name ? app_name : ""; *c && n + 1 < sizeof(app); c++)
        app[n++] = (char)tolower((unsigned char)*c);
    app[n] = '\0';
    char game[MCTRIG_GAME_ID_MAX + 1];
    sanitizeGameId(game_id, game);

    // Overlays call this every second: settings.ini is parsed again only when it or the context changed (reading it
    // each time kept the file service busy while an overlay was open).
    // (Every 10 s anyway: the SD card keeps times to 2 s, so a same-size save right after another could look the same.)
    static bool s_loaded;
    static off_t s_size;
    static time_t s_mtime;
    static u64 s_tick;
    struct stat st;
    const bool have = stat(MCTRIG_SETTINGS_PATH, &st) == 0;
    const u64 now = armGetSystemTick();
    if (s_loaded && g_contextSet && program_id == g_contextProgramId && strcmp(app, g_appName) == 0 &&
        strcmp(game, g_gameId) == 0 && have && st.st_size == s_size && st.st_mtime == s_mtime &&
        now - s_tick < 10 * armGetSystemTickFreq())
        return;
    s_tick = now;
    s_loaded = have;
    s_size = have ? st.st_size : 0;
    s_mtime = have ? st.st_mtime : 0;

    g_contextSet = true;
    g_forceTuning = true;
    g_contextProgramId = program_id;
    memcpy(g_appName, app, sizeof(app));
    memcpy(g_gameId, game, sizeof(game));
    loadAppTuning();
}

/* Tells Mission Control and sys-con which app runs ([controls.app.<name>]) or which game the
 * emulator runs ([controls.app.<name>/<game id>]); "" when it ends. Builds from before a
 * command just answer with an error, which is ignored. */
static void sendToSysmodules(u32 mc_cmd, u32 sc_cmd, u32 sc_version, const char *text) {
    struct { char text[0x40]; } in;
    memset(&in, 0, sizeof(in));
    strncpy(in.text, text, sizeof(in.text) - 1);
    if (g_mcAnalog)
        serviceDispatchIn(&g_mcSrv, mc_cmd, in);
    if (serviceIsActive(&g_scSrv) && g_scVersion >= sc_version)
        serviceDispatchIn(&g_scSrv, sc_cmd, in);
}

static void sendRunningApp(const char *name) {
    sendToSysmodules(MCTRIG_MC_CMD_SET_APP, MCTRIG_SC_CMD_SET_APP, 4, name);
}

/* Next to running_app.txt: the process that wrote it. An app closed from the Home Menu never gets to remove
 * running_app.txt; with this the overlay can tell that the file is about a process that is gone. */
#define MCTRIG_RUNNING_PID_PATH MCTRIG_RUNNING_APP_PATH ".pid"

static void writeRunningApp(void) {
    /* CTB 0.5.56: not written again when it already says this (each start of the same app rewrote it); the .pid
     * below is still written each time, so it is never older than the file. */
    char want[200];
    snprintf(want, sizeof(want), "%s\n%s%s", g_appName, g_gameId, g_gameId[0] != '\0' ? "\n" : "");
    char have[200] = {0};
    FILE *f = fopen(MCTRIG_RUNNING_APP_PATH, "r");
    if (f != NULL) {
        const size_t got = fread(have, 1, sizeof(have) - 1, f);
        have[got] = '\0';
        fclose(f);
    }
    if (strcmp(have, want) != 0) {
        f = fopen(MCTRIG_RUNNING_APP_PATH, "w");
        if (f == NULL)
            return;
        fputs(want, f);
        fclose(f);
    }
    /* Every time, right after the file above: the overlay only believes a .pid that isn't older than
     * running_app.txt (an app built with an older client rewrites that file and leaves the .pid alone). */
    u64 pid = 0;
    if (R_SUCCEEDED(svcGetProcessId(&pid, CUR_PROCESS_HANDLE)) && (f = fopen(MCTRIG_RUNNING_PID_PATH, "w")) != NULL) {
        fprintf(f, "%llu\n", (unsigned long long)pid);
        fclose(f);
    }
}

/* Lets the overlay see which Homebrew Menu app is running (only .nro apps write it). */
static bool g_published = false;

static void publishRunningApp(void) {
    if (g_contextSet || g_appName[0] == '\0' || __system_argc < 1 || __system_argv == NULL || __system_argv[0] == NULL)
        return;
    const char *path = __system_argv[0];
    size_t len = strlen(path);
    if (len < 4 || strcasecmp(path + len - 4, ".nro") != 0 || strcmp(g_appName, "missys-control") == 0)
        return;
    writeRunningApp();
    sendRunningApp(g_appName);
    g_published = true;
}

static void sanitizeGameId(const char *in, char *out) {
    size_t n = 0;
    for (const char *c = in ? in : ""; *c && n < MCTRIG_GAME_ID_MAX; c++) {
        const unsigned char ch = (unsigned char)*c;
        out[n++] = (isalnum(ch) || ch == '-' || ch == '_' || ch == '.') ? (char)ch : '_';
    }
    out[n] = '\0';
}

/* recent_games.txt: "<app>/<game id>\t<title>" per line, most recent first, for the settings app. */
static void rememberGame(const char *title) {
    char key[sizeof(g_appName) + MCTRIG_GAME_ID_MAX + 2];
    snprintf(key, sizeof(key), "%s/%s", g_appName, g_gameId);
    char clean_title[96];
    size_t n = 0;
    for (const char *c = title ? title : ""; *c && n + 1 < sizeof(clean_title); c++)
        clean_title[n++] = (*c == '\t' || *c == '\r' || *c == '\n') ? ' ' : *c;
    clean_title[n] = '\0';

    static char kept[MCTRIG_RECENT_GAMES_MAX][224]; /* key (<= 97) + tab + title (<= 95) + line end fits */
    int count = 0;
    char first_wanted[224];
    snprintf(first_wanted, sizeof(first_wanted), "%s\t%s", key, clean_title);
    bool first_line = true;
    FILE *f = fopen(MCTRIG_RECENT_GAMES_PATH, "r");
    if (f) {
        char line[224];
        while (count < MCTRIG_RECENT_GAMES_MAX - 1 && fgets(line, sizeof(line), f)) {
            char *nl = strpbrk(line, "\r\n");
            if (nl)
                *nl = '\0';
            /* CTB 0.5.56: this game is already at the top, under this name: nothing to write */
            if (first_line && strcmp(line, first_wanted) == 0) {
                fclose(f);
                return;
            }
            first_line = false;
            const size_t klen = strlen(key);
            if (line[0] == '\0' || (strncasecmp(line, key, klen) == 0 && (line[klen] == '\t' || line[klen] == '\0')))
                continue;
            strcpy(kept[count++], line);
        }
        fclose(f);
    }
    /* Written next to the list and swapped in, so a power loss mid-save can't leave it cut off (the SD file
     * system won't rename onto an existing file: the old one goes first). In place when that can't be done. */
    static const char tmp[] = MCTRIG_RECENT_GAMES_PATH ".tmp";
    f = fopen(tmp, "w");
    const bool swap = f != NULL;
    if (f == NULL)
        f = fopen(MCTRIG_RECENT_GAMES_PATH, "w");
    if (f == NULL)
        return;
    fprintf(f, "%s\t%s\n", key, clean_title);
    for (int i = 0; i < count; i++)
        fprintf(f, "%s\n", kept[i]);
    const bool wrote = ferror(f) == 0;
    const bool closed = fclose(f) == 0;
    if (!swap)
        return;
    if (!wrote || !closed) {
        remove(tmp);
        return;
    }
    remove(MCTRIG_RECENT_GAMES_PATH);
    if (rename(tmp, MCTRIG_RECENT_GAMES_PATH) != 0) {
        /* couldn't swap: as before */
        remove(tmp);
        f = fopen(MCTRIG_RECENT_GAMES_PATH, "w");
        if (f == NULL)
            return;
        fprintf(f, "%s\t%s\n", key, clean_title);
        for (int i = 0; i < count; i++)
            fprintf(f, "%s\n", kept[i]);
        fclose(f);
    }
}

Result mctrigSetGame(const char *game_id, const char *title) {
    char id[MCTRIG_GAME_ID_MAX + 1];
    sanitizeGameId(game_id, id);
    if (!g_published)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    if (strcmp(id, g_gameId) == 0)
        return 0;
    strcpy(g_gameId, id);
    sendToSysmodules(MCTRIG_MC_CMD_SET_GAME, MCTRIG_SC_CMD_SET_GAME, 6, g_gameId);
    writeRunningApp();
    if (g_gameId[0] != '\0')
        rememberGame(title);
    loadAppTuning();
    return 0;
}

const char *mctrigGetGame(void) { return g_gameId; }

/* Only the app that announced itself may clear it: an overlay closing over a running .nro must not. */
static void clearRunningApp(void) {
    if (!g_published)
        return;
    g_published = false;
    g_gameId[0] = '\0';
    sendRunningApp("");
    FILE *f = fopen(MCTRIG_RUNNING_APP_PATH, "r");
    if (f == NULL)
        return;
    char line[64] = {0};
    if (fgets(line, sizeof(line), f) == NULL)
        line[0] = '\0';
    fclose(f);
    char *nl = strchr(line, '\n');
    if (nl)
        *nl = '\0';
    if (strcmp(line, g_appName) == 0) {
        remove(MCTRIG_RUNNING_APP_PATH);
        remove(MCTRIG_RUNNING_PID_PATH);
    }
}

const char *mctrigGetAppName(void)  { return g_appName; }
bool        mctrigHasAppProfile(void) { return g_appActive; }

/* A driver that was there and went away - restarted or switched off and on from MisSys-Control while this app
 * stays open - is looked for again every few seconds, and told the app and game again when it is back. Before,
 * analog triggers and the game's profile stayed off until the app was closed and started again. */
static bool g_hadSource;
static u64  g_reconnectTick;

static void reconnectIfLost(void) {
    if (!g_hadSource || g_mcAnalog || serviceIsActive(&g_scSrv))
        return;
    if (g_reconnectTick != 0 && armGetSystemTick() - g_reconnectTick < armGetSystemTickFreq() * 3)
        return;
    g_reconnectTick = nowTick();
    if (R_FAILED(mctrigInitialize())) /* announces the app again itself when a driver answers */
        return;
    if (g_published && g_gameId[0] != '\0')
        sendToSysmodules(MCTRIG_MC_CMD_SET_GAME, MCTRIG_SC_CMD_SET_GAME, 6, g_gameId);
}

/* MisSys R55: Mission Control again after it was dropped (a refused connection, or one failed request), at most
 * once a second. Before, nothing reopened it while sys-con was up - and sys-con is always up - so "save log" and
 * "read settings again" stopped reaching Mission Control until the overlay / app was restarted. */
static u64 g_mcRetryTick;
static bool mcReconnect(void) {
    if (g_mcAnalog)
        return true;
    if (recentTick(g_mcRetryTick, 1))
        return false;
    g_mcRetryTick = nowTick();
    g_gyroSupport = -1; /* a new connection: maybe a newer Mission Control */
    if (R_FAILED(openIfRegistered(&g_mcSrv, "mc")))
        return false;
    char build[64] = {0};
    g_mcAnalog = R_SUCCEEDED(readBuild(&g_mcSrv, build, sizeof(build))) && strstr(build, "analog_triggers") != NULL;
    if (!g_mcAnalog) {
        serviceClose(&g_mcSrv);
        return false;
    }
    g_mcNoActiveTouch = false;
    if (!g_hidsysOpen)
        g_hidsysOpen = R_SUCCEEDED(hidsysInitialize());
    resetQueryCaches();
    openMcShared();
    return true;
}

bool mctrigMissionControlConnected(void) {
    return mcReconnect();
}

Result mctrigInitialize(void) {
    if (g_mcAnalog || serviceIsActive(&g_scSrv)) {
        (void)mcReconnect(); /* R55: sys-con being up no longer hides a missing Mission Control */
        return 0;
    }

    g_gyroSupport = -1; /* a new connection: maybe a newer Mission Control */
    if (R_SUCCEEDED(openIfRegistered(&g_mcSrv, "mc"))) {
        char build[64] = {0};
        g_mcAnalog = R_SUCCEEDED(readBuild(&g_mcSrv, build, sizeof(build)))
                  && strstr(build, "analog_triggers") != NULL;
        if (!g_mcAnalog)
            serviceClose(&g_mcSrv);
    }

    if (R_SUCCEEDED(openIfRegistered(&g_scSrv, "sctrig"))) {
        u32 version = 0;
        if (R_FAILED(serviceDispatchOut(&g_scSrv, MCTRIG_SC_CMD_GET_VERSION, version)) || version < 1)
            serviceClose(&g_scSrv);
        else
            g_scVersion = version;
    }
    if (serviceIsActive(&g_scSrv))
        openShared();

    if (!g_mcAnalog && !serviceIsActive(&g_scSrv)) {
        /* Neither sysmodule runs: no analog triggers, but the app is still announced (running_app.txt), so
         * mctrigSetGame keeps filling MisSys-Control's game list (recent_games.txt). */
        if (!g_contextSet && !g_published) { /* once: apps may call this again every so often */
            detectAppName();
            publishRunningApp();
        }
        static bool s_atexitAlone;
        if (g_published && !s_atexitAlone)
            s_atexitAlone = atexit(mctrigExit) == 0;
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }

    if (g_mcAnalog) {
        if (!g_hidsysOpen)
            g_hidsysOpen = R_SUCCEEDED(hidsysInitialize());
        openMcShared();
    }
    resetQueryCaches();
    if (!g_contextSet) {
        detectAppName();
        publishRunningApp();
    }
    /* Quitting from the app's own menu returns to the Homebrew Menu in the same process, so
     * the sysmodules can't tell it ended: clear the app on exit even if the app never calls
     * mctrigExit. (Closed from the Home Menu, the sysmodules notice the process ending.) */
    static bool s_atexit;
    if (!s_atexit)
        s_atexit = atexit(mctrigExit) == 0;
    loadAppTuning();
    g_hadSource = true;
    return 0;
}

void mctrigExit(void) {
    g_hadSource = false;
    clearRunningApp();
    if (g_hidsysOpen) {
        hidsysExit();
        g_hidsysOpen = false;
    }
    closeMcShared();
    serviceClose(&g_mcSrv);
    closeShared();
    serviceClose(&g_scSrv);
    g_mcAnalog = false;
    g_scVersion = 0;
    g_appActive = false;
    resetQueryCaches();
}

bool mctrigHasMissionControl(void) { return g_mcAnalog; }
bool mctrigHasSysCon(void)         { return serviceIsActive(&g_scSrv); }

Result mctrigGetBuildVersion(char *out, size_t out_size) {
    if (serviceIsActive(&g_mcSrv))
        return readBuild(&g_mcSrv, out, out_size);

    // Not initialized (or an old Mission Control): open briefly, so a test
    // app can still show which build is loaded.
    Service tmp;
    memset(&tmp, 0, sizeof(tmp));
    Result rc = openIfRegistered(&tmp, "mc");
    if (R_FAILED(rc))
        return rc;
    rc = readBuild(&tmp, out, out_size);
    serviceClose(&tmp);
    return rc;
}

Result mctrigGetMissionControlCpu(u32 *per_mille) {
    if (!g_mcAnalog)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    u32 v = 0;
    Result rc = serviceDispatchOut(&g_mcSrv, MCTRIG_MC_CMD_GET_CPU_LOAD, v);
    if (R_SUCCEEDED(rc) && per_mille)
        *per_mille = v;
    return rc;
}

Result mctrigGetSysConCpu(u32 *per_mille, bool *helpers_spread) {
    struct { u32 per_mille; u32 flags; } out = {0, 0};
    if (!serviceIsActive(&g_scSrv) || g_scVersion < 15)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    Result rc = serviceDispatchOut(&g_scSrv, MCTRIG_SC_CMD_GET_CPU_LOAD, out);
    if (R_SUCCEEDED(rc)) {
        if (per_mille) *per_mille = out.per_mille;
        if (helpers_spread) *helpers_spread = (out.flags & 1) != 0;
    }
    return rc;
}

_Static_assert(sizeof(McTrigMotion) == 0x28, "McTrigMotion");

Result mctrigGetSysConMotion(HidNpadIdType id, McTrigMotion *out) {
    memset(out, 0, sizeof(*out));
    if (!serviceIsActive(&g_scSrv) || g_scVersion < 17 || (u32)id >= MCTRIG_NPAD_SLOTS)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    const u32 player = (u32)id;
    return serviceDispatchInOut(&g_scSrv, MCTRIG_SC_CMD_GET_MOTION, player, *out);
}

Result mctrigGetSysConVersion(u32 *out) {
    if (!serviceIsActive(&g_scSrv))
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    if (g_scVersion != 0) {
        *out = g_scVersion; // 0.5.05B-R28: asked once when connecting (and again after a reconnect), not per call
        return 0;
    }
    return serviceDispatchOut(&g_scSrv, MCTRIG_SC_CMD_GET_VERSION, *out);
}

bool mctrigFastReads(bool *usb, bool *bluetooth) {
    const bool sc = sharedAlive(), mc = mcSharedAlive();
    if (usb)
        *usb = sc;
    if (bluetooth)
        *bluetooth = mc;
    return (serviceIsActive(&g_scSrv) || g_mcAnalog) && (!serviceIsActive(&g_scSrv) || sc) && (!g_mcAnalog || mc);
}

Result mctrigGetForAddress(const BtdrvAddress *address, McTrigState *out) {
    if (!g_mcAnalog)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    Result rc = serviceDispatchInOut(&g_mcSrv, MCTRIG_MC_CMD_GET_STATE, *address, *out);
    if (R_SUCCEEDED(rc))
        out->source = out->connected ? McTrigSource_MissionControl : McTrigSource_None;
    return rc;
}

Result mctrigList(McTrigEntry *entries, s32 max_entries, s32 *total_out) {
    if (!g_mcAnalog)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    Result rc = serviceDispatchOut(&g_mcSrv, MCTRIG_MC_CMD_LIST, *total_out,
        .buffer_attrs = { SfBufferAttr_HipcMapAlias | SfBufferAttr_Out },
        .buffers      = { { entries, (size_t)max_entries * sizeof(McTrigEntry) } },
    );
    if (R_SUCCEEDED(rc)) {
        s32 n = *total_out < max_entries ? *total_out : max_entries;
        for (s32 i = 0; i < n; i++)
            entries[i].state.source = McTrigSource_MissionControl;
    }
    return rc;
}

static Result getFromSysCon(u32 player_idx, McTrigState *out) {
    McTrigStateEx ex;
    if (sharedSlot(player_idx, &ex, NULL)) {
        *out = ex.state; // the shared state: no request (and no 250 ms back-off needed)
        out->source = out->connected ? McTrigSource_SysCon : McTrigSource_None;
        return 0;
    }
    if (recentTick(g_scMissTick[player_idx], 4))
        return 0; // not sys-con's a moment ago (out is already cleared)
    Result rc = serviceDispatchInOut(&g_scSrv, MCTRIG_SC_CMD_GET_STATE, player_idx, *out);
    if (R_SUCCEEDED(rc)) {
        out->source = out->connected ? McTrigSource_SysCon : McTrigSource_None;
        g_scMissTick[player_idx] = out->connected ? 0 : nowTick();
    }
    return rc;
}

static bool resolveNpadAddress(HidNpadIdType id, BtdrvAddress *out) {
    if (!g_hidsysOpen)
        return false;

    HidsysUniquePadId pads[2];
    s32 total = 0;
    if (R_FAILED(hidsysGetUniquePadsFromNpad(id, pads, 2, &total)) || total <= 0)
        return false;

    if ((u32)id < MCTRIG_NPAD_SLOTS) {
        memset(&g_npadAddr2[id], 0, sizeof(g_npadAddr2[id]));
        if (total > 1 && R_FAILED(hidsysGetUniquePadBluetoothAddress(pads[1], &g_npadAddr2[id])))
            memset(&g_npadAddr2[id], 0, sizeof(g_npadAddr2[id]));
        g_npadAddr2Tick[id] = armGetSystemTick();
    }
    return R_SUCCEEDED(hidsysGetUniquePadBluetoothAddress(pads[0], out));
}

/* R39: a Joy-Con pair is two Bluetooth controllers in one slot, each with one trigger (MisSys's fake analog ZL / ZR):
 * the slot gets the further-pressed value of each side from both. Only Mission Control's shared state is read here. */
static void mergeSecondPad(HidNpadIdType id, u32 cmd, void *out) {
    static const BtdrvAddress none = {0};
    if ((u32)id >= MCTRIG_NPAD_SLOTS)
        return;
    /* The pair may have been split since (a half taken to its own slot): look the second one up again. */
    if (g_hidsysOpen && armGetSystemTick() - g_npadAddr2Tick[id] > armGetSystemTickFreq()) {
        HidsysUniquePadId pads[2];
        s32 total = 0;
        memset(&g_npadAddr2[id], 0, sizeof(g_npadAddr2[id]));
        if (R_SUCCEEDED(hidsysGetUniquePadsFromNpad(id, pads, 2, &total)) && total > 1 &&
            R_FAILED(hidsysGetUniquePadBluetoothAddress(pads[1], &g_npadAddr2[id])))
            memset(&g_npadAddr2[id], 0, sizeof(g_npadAddr2[id]));
        g_npadAddr2Tick[id] = armGetSystemTick();
    }
    if (memcmp(&g_npadAddr2[id], &none, sizeof(none)) == 0)
        return;
    McTrigStateEx other;
    if (!mcSharedFind(&g_npadAddr2[id], &other, NULL) || !other.state.connected)
        return;
    McTrigState *state = (McTrigState *)out;
    if (!state->connected) { /* only the other half has Mission Control's state */
        memcpy(out, cmd == MCTRIG_MC_CMD_GET_STATE_EX ? (const void *)&other : (const void *)&other.state,
               cmd == MCTRIG_MC_CMD_GET_STATE_EX ? sizeof(other) : sizeof(other.state));
        return;
    }
    if (other.state.left > state->left)
        state->left = other.state.left;
    if (other.state.right > state->right)
        state->right = other.state.right;
    if (cmd == MCTRIG_MC_CMD_GET_STATE_EX) {
        McTrigStateEx *ex = (McTrigStateEx *)out;
        if (other.raw_left > ex->raw_left)
            ex->raw_left = other.raw_left;
        if (other.raw_right > ex->raw_right)
            ex->raw_right = other.raw_right;
    }
}

static bool npadMissRecent(HidNpadIdType id) {
    return g_npadMissTick[id] != 0 && armGetSystemTick() - g_npadMissTick[id] < armGetSystemTickFreq();
}

static void npadMiss(HidNpadIdType id) {
    g_npadMissTick[id] = armGetSystemTick();
    if (g_npadMissTick[id] == 0)
        g_npadMissTick[id] = 1;
}

// Asks Mission Control one command about the controller on a slot (by its Bluetooth address). The state at the
// start of `out` (McTrigState, or McTrigStateEx's) says whether Mission Control has that controller; if not, the
// address is looked up again once (another controller took the slot), and then left alone for a second.
static Result mcQueryNpad(HidNpadIdType id, u32 cmd, void *out, size_t out_size) {
    memset(out, 0, out_size);
    if (npadMissRecent(id))
        return 0;
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!g_npadAddrValid[id]) {
            if (!resolveNpadAddress(id, &g_npadAddr[id]))
                break;
            g_npadAddrValid[id] = true;
        }

        McTrigStateEx ex;
        if (mcSharedFind(&g_npadAddr[id], &ex, NULL)) {
            /* The same bytes the request would have answered: McTrigState, or the whole McTrigStateEx. */
            memcpy(out, cmd == MCTRIG_MC_CMD_GET_STATE_EX ? (const void *)&ex : (const void *)&ex.state, out_size);
        } else {
            Result rc = serviceDispatchImpl(&g_mcSrv, cmd,
                &g_npadAddr[id], sizeof(g_npadAddr[id]),
                out, out_size,
                (SfDispatchParams){0});
            if (R_FAILED(rc))
                return rc;
        }
        McTrigState *state = (McTrigState *)out;
        mergeSecondPad(id, cmd, out);
        if (state->connected) {
            state->source = McTrigSource_MissionControl;
            g_npadMissTick[id] = 0;
            return 0;
        }

        g_npadAddrValid[id] = false;
    }
    memset(out, 0, out_size);
    npadMiss(id);
    return 0;
}

static Result getFromMissionControl(HidNpadIdType id, McTrigState *out) {
    return mcQueryNpad(id, MCTRIG_MC_CMD_GET_STATE, out, sizeof(*out));
}

static Result getForNpadUncached(HidNpadIdType id, McTrigState *out);

Result mctrigGetForNpad(HidNpadIdType id, McTrigState *out) {
    if ((u32)id < MCTRIG_NPAD_SLOTS && recentTick(g_lastStateTick[id], 250)) {
        *out = g_lastState[id];
        return 0;
    }
    reconnectIfLost();
    Result rc = getForNpadUncached(id, out);
    if (R_SUCCEEDED(rc) && (u32)id < MCTRIG_NPAD_SLOTS) {
        g_lastState[id] = *out;
        g_lastStateTick[id] = nowTick();
    }
    return rc;
}

static Result getForNpadUncached(HidNpadIdType id, McTrigState *out) {
    if (g_appActive) {
        McTrigStateEx ex;
        Result rc = mctrigGetForNpadEx(id, &ex);
        *out = ex.state;
        return rc;
    }
    memset(out, 0, sizeof(*out));
    if ((u32)id >= MCTRIG_NPAD_SLOTS)
        return 0;

    Result rc = 0;
    if (serviceIsActive(&g_scSrv)) {
        rc = getFromSysCon((u32)id, out);
        if (R_SUCCEEDED(rc) && out->connected)
            return 0;
        if (R_FAILED(rc)) {
            // sys-con went away; keep serving Mission Control pads.
            serviceClose(&g_scSrv);
            memset(out, 0, sizeof(*out));
        }
    }

    if (g_mcAnalog) {
        Result mc_rc = getFromMissionControl(id, out);
        if (R_FAILED(mc_rc)) {
            closeMcShared();
            serviceClose(&g_mcSrv);
            g_mcAnalog = false;
            memset(out, 0, sizeof(*out));
        }
        rc = mc_rc;
    }

    // An error only reaches the caller once no source is left.
    return (g_mcAnalog || serviceIsActive(&g_scSrv)) ? 0 : rc;
}

static Result getExFromSysCon(u32 player_idx, McTrigStateEx *out) {
    if (sharedSlot(player_idx, out, NULL)) {
        out->state.source = out->state.connected ? McTrigSource_SysCon : McTrigSource_None;
        return 0;
    }
    if (recentTick(g_scMissTick[player_idx], 4))
        return 0;
    Result rc = serviceDispatchInOut(&g_scSrv, MCTRIG_SC_CMD_GET_STATE_EX, player_idx, *out);
    if (R_SUCCEEDED(rc)) {
        out->state.source = out->state.connected ? McTrigSource_SysCon : McTrigSource_None;
        g_scMissTick[player_idx] = out->state.connected ? 0 : nowTick();
    }
    return rc;
}

static Result getForNpadExRaw(HidNpadIdType id, McTrigStateEx *out) {
    memset(out, 0, sizeof(*out));
    if ((u32)id >= MCTRIG_NPAD_SLOTS)
        return 0;

    Result rc = 0;
    if (serviceIsActive(&g_scSrv) && g_scVersion >= 2) {
        rc = getExFromSysCon((u32)id, out);
        if (R_SUCCEEDED(rc) && out->state.connected)
            return 0;
        if (R_FAILED(rc)) {
            // sys-con went away; keep serving Mission Control pads (as the simple read does).
            closeShared();
            serviceClose(&g_scSrv);
            memset(out, 0, sizeof(*out));
        }
    }

    if (g_mcAnalog) {
        Result mc_rc = mcQueryNpad(id, MCTRIG_MC_CMD_GET_STATE_EX, out, sizeof(*out));
        if (R_FAILED(mc_rc)) {
            closeMcShared();
            serviceClose(&g_mcSrv);
            g_mcAnalog = false;
            memset(out, 0, sizeof(*out));
        }
        rc = mc_rc;
    }

    // An error only reaches the caller once no source is left.
    return (g_mcAnalog || serviceIsActive(&g_scSrv)) ? 0 : rc;
}

Result mctrigGetForNpadEx(HidNpadIdType id, McTrigStateEx *out) {
    if ((u32)id < MCTRIG_NPAD_SLOTS && recentTick(g_lastExTick[id], 250)) {
        *out = g_lastEx[id];
        return 0;
    }
    reconnectIfLost();
    Result rc = getForNpadExRaw(id, out);
    if (R_SUCCEEDED(rc) && (u32)id < MCTRIG_NPAD_SLOTS) {
        // Kept as the sysmodule answered: the app tuning below is applied again on the reused copy too.
        g_lastEx[id] = *out;
        g_lastExTick[id] = nowTick();
    }
    if (R_SUCCEEDED(rc) && g_appActive && out->state.connected) {
        char pad_id[17];
        memcpy(pad_id, out->pad_id, 16);
        pad_id[16] = '\0';
        /* CTB 0.6.12: the Joy-Con on the console's rails (the handheld player, through Mission Control: a Joy-Con's
           address) take "Joy-Con on console" ([...@rail]), as Mission Control does for their Triggers profile. */
        if (id == HidNpadIdType_Handheld && strlen(pad_id) == 12)
            strcpy(pad_id, "rail");
        out->state.left = applyAppTuning(pad_id, 0, out->raw_left);
        out->state.right = applyAppTuning(pad_id, 1, out->raw_right);
    }
    return rc;
}

/* CTB 0.5.14: Mission Control's gyro pointer straight from it (sys-con's pointer, mctrigGetPointer, carries it too).
   An older Mission Control doesn't know the request: asked once, then not again until it is connected anew. */
Result mctrigGetGyroPointer(McTrigPointer *out) {
    memset(out, 0, sizeof(*out));
    if (!serviceIsActive(&g_mcSrv) || g_gyroSupport == 0)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    const Result rc = serviceDispatchOut(&g_mcSrv, MCTRIG_MC_CMD_GYRO_POINTER, *out);
    g_gyroSupport = R_SUCCEEDED(rc) ? 1 : 0;
    if (R_FAILED(rc))
        memset(out, 0, sizeof(*out));
    return rc;
}

bool mctrigHasGyroPointer(void) {
    McTrigPointer p;
    if (g_gyroSupport < 0)
        mctrigGetGyroPointer(&p);
    return g_gyroSupport == 1 && serviceIsActive(&g_mcSrv);
}

/* CTB 0.5.25: client output. sys-con by player (the slot number), Mission Control by the controller's address. */
Result mctrigSetOutput(HidNpadIdType id, const McTrigOutput *out) {
    _Static_assert(sizeof(McTrigOutput) == 8, "McTrigOutput");
    McTrigOutput o;
    if (out != NULL)
        o = *out;
    else
        memset(&o, 0, sizeof(o));
    bool sent = false;
    reconnectIfLost();
    if ((u32)id < 8 && serviceIsActive(&g_scSrv) && g_scVersion >= 19) {
        struct { u32 player; McTrigOutput out; } in;
        in.player = (u32)id;
        in.out = o;
        sent |= R_SUCCEEDED(serviceDispatchIn(&g_scSrv, MCTRIG_SC_CMD_SET_OUTPUT, in));
    }
    BtdrvAddress addr;
    if (g_mcAnalog && resolveNpadAddress(id, &addr)) {
        struct { u8 address[6]; u8 reserved[2]; McTrigOutput out; } in;
        memset(&in, 0, sizeof(in));
        memcpy(in.address, &addr, sizeof(in.address));
        in.out = o;
        sent |= R_SUCCEEDED(serviceDispatchIn(&g_mcSrv, MCTRIG_MC_CMD_SET_OUTPUT, in));
    }
    return sent ? 0 : MAKERESULT(Module_Libnx, LibnxError_NotFound);
}

Result mctrigRequestOverlay(u32 mode) {
    reconnectIfLost();
    if (!serviceIsActive(&g_scSrv) || g_scVersion < 19)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    return serviceDispatchIn(&g_scSrv, MCTRIG_SC_CMD_SET_OVERLAY_REQUEST, mode);
}

Result mctrigGetOverlayRequest(u32 *mode, u32 *sequence) {
    *mode = 0;
    *sequence = 0;
    if (!serviceIsActive(&g_scSrv) || g_scVersion < 19)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    struct { u32 mode, sequence; } out = {0, 0};
    const Result rc = serviceDispatchOut(&g_scSrv, MCTRIG_SC_CMD_GET_OVERLAY_REQUEST, out);
    if (R_SUCCEEDED(rc)) {
        *mode = out.mode;
        *sequence = out.sequence;
    }
    return rc;
}

Result mctrigGetPointer(McTrigPointer *out) {
    memset(out, 0, sizeof(*out));
    if (sharedPointer(out))
        return 0;
    if (!serviceIsActive(&g_scSrv) || g_scVersion < 5 || recentTick(g_pointerOffTick, 4))
        return 0;
    Result rc = serviceDispatchOut(&g_scSrv, MCTRIG_SC_CMD_GET_POINTER, *out);
    g_pointerOffTick = R_SUCCEEDED(rc) && !out->active ? nowTick() : 0;
    return rc;
}

Result mctrigGetTouchpad(HidNpadIdType id, McTrigTouchpad *out) {
    memset(out, 0, sizeof(*out));
    if ((u32)id >= MCTRIG_NPAD_SLOTS)
        return 0;

    if (sharedSlot((u32)id, NULL, out)) {
        if (out->connected)
            return 0;
        memset(out, 0, sizeof(*out));
    } else if (serviceIsActive(&g_scSrv) && g_scVersion >= 3 && !recentTick(g_scTouchMissTick[id], 4)) {
        u32 player_idx = (u32)id;
        Result rc = serviceDispatchInOut(&g_scSrv, MCTRIG_SC_CMD_GET_TOUCHPAD, player_idx, *out);
        if (R_FAILED(rc) || out->connected)
            return rc;
        g_scTouchMissTick[id] = nowTick();
    }

    if (g_mcAnalog) {
        // The address the state queries keep current; looked up here only when no state query came first.
        if (!g_npadAddrValid[id]) {
            McTrigState plain;
            Result rc = mcQueryNpad(id, MCTRIG_MC_CMD_GET_STATE, &plain, sizeof(plain));
            if (R_FAILED(rc) || !plain.connected)
                return rc;
        }
        if (npadMissRecent(id))
            return 0;
        if (mcSharedFind(&g_npadAddr[id], NULL, out))
            return 0;
        Result rc = serviceDispatchInOut(&g_mcSrv, MCTRIG_MC_CMD_GET_TOUCHPAD, g_npadAddr[id], *out);
        if (R_FAILED(rc)) {
            /* Mission Control from before touchpad support: no touchpad, not an error. */
            memset(out, 0, sizeof(*out));
            return 0;
        }
        return rc;
    }

    return 0;
}

Result mctrigGetActiveTouchpad(McTrigTouchpad *out) {
    memset(out, 0, sizeof(*out));
    McTrigTouchpad t;
    /* Apps that only read the touchpad (a DS / Vita / Wii U screen) never make the state queries that notice a
     * driver going away: a failed request here closes it too, and it is looked for again. */
    reconnectIfLost();
    if (g_scShared && sharedAlive()) {
        // The newest touched slot, as sys-con's GetActiveTouchpad picks it.
        for (u32 i = 0; i < 8; i++)
            if (sharedSlot(i, NULL, &t) && t.active_mask && t.tick > out->tick)
                *out = t;
    } else if (serviceIsActive(&g_scSrv) && g_scVersion >= 8) {
        if (R_FAILED(serviceDispatchOut(&g_scSrv, MCTRIG_SC_CMD_GET_ACTIVE_TOUCHPAD, t))) {
            closeShared(); /* sys-con went away */
            serviceClose(&g_scSrv);
        } else if (t.active_mask)
            *out = t;
    }
    if (g_mcAnalog && mcSharedAlive()) {
        // The newest touched pad, as Mission Control's GetActiveTouchpadState picks it.
        for (u32 i = 0; i < 8; i++) {
            const McTrigMcSharedSlot *sl = &g_mcShared->slot[i];
            for (int tries = 0; tries < 8; tries++) {
                const u32 a = __atomic_load_n(&sl->seq, __ATOMIC_ACQUIRE);
                if (a & 1)
                    continue;
                u32 in_use = sl->in_use;
                memcpy(&t, (const void *)&sl->touch, sizeof(t));
                __atomic_thread_fence(__ATOMIC_ACQUIRE);
                if (__atomic_load_n(&sl->seq, __ATOMIC_RELAXED) != a)
                    continue;
                if (in_use && t.active_mask && (!out->active_mask || t.tick > out->tick))
                    *out = t;
                break;
            }
        }
    } else if (g_mcAnalog && !g_mcNoActiveTouch) {
        if (R_FAILED(serviceDispatchOut(&g_mcSrv, MCTRIG_MC_CMD_GET_ACTIVE_TOUCHPAD, t))) {
            if (g_mcShared) { /* it has the command (newer than the shared state): Mission Control went away */
                closeMcShared();
                serviceClose(&g_mcSrv);
                g_mcAnalog = false;
            } else
                g_mcNoActiveTouch = true; // an older Mission Control: no such command
        }
        else if (t.active_mask && (!out->active_mask || t.tick > out->tick))
            *out = t;
    }
    if (out->active_mask)
        out->connected = 1;
    return 0;
}

Result mctrigSetTriggerPreview(bool active, const u8 right[11], const u8 left[11]) {
    return mctrigSetTriggerPreviewEx(active, right, left, false);
}

Result mctrigSetTriggerPreviewEx(bool active, const u8 right[11], const u8 left[11], bool raw_sticks) {
    return mctrigSetTriggerPreviewHold(active, right, left, raw_sticks, 0);
}

Result mctrigSetTriggerPreviewHold(bool active, const u8 right[11], const u8 left[11], bool raw_sticks, u8 hold_s) {
    struct {
        u8 active;
        u8 raw_sticks;
        u8 hold_s;
        u8 reserved;
        u8 right[11];
        u8 left[11];
        u8 reserved2[6];
    } in;
    _Static_assert(sizeof(in) == 0x20, "preview size");
    memset(&in, 0, sizeof(in));
    in.active = active ? 1 : 0;
    in.raw_sticks = raw_sticks ? 1 : 0;
    in.hold_s = hold_s;
    if (right)
        memcpy(in.right, right, 11);
    if (left)
        memcpy(in.left, left, 11);
    Result rc = 0;
    if (g_mcAnalog) {
        Result r = serviceDispatchIn(&g_mcSrv, MCTRIG_MC_CMD_SET_PREVIEW, in);
        if (R_FAILED(r)) rc = r;
    }
    if (serviceIsActive(&g_scSrv) && g_scVersion >= 7) {
        Result r = serviceDispatchIn(&g_scSrv, MCTRIG_SC_CMD_SET_PREVIEW, in);
        if (R_FAILED(r)) rc = r;
    }
    return rc;
}

Result mctrigLeaseTouchReport(u32 ms, u32 *flags) {
    u32 all = 0;
    bool any = false;
    if (g_mcAnalog) {
        u32 f = 0;
        if (R_SUCCEEDED(serviceDispatchInOut(&g_mcSrv, MCTRIG_MC_CMD_LEASE_TOUCH_REPORT, ms, f))) {
            all |= f;
            any = true;
        }
    }
    if (serviceIsActive(&g_scSrv) && g_scVersion >= 22) {
        u32 f = 0;
        if (R_SUCCEEDED(serviceDispatchInOut(&g_scSrv, MCTRIG_SC_CMD_LEASE_TOUCH_REPORT, ms, f))) {
            all |= f;
            any = true;
        }
    }
    if (flags)
        *flags = all;
    return any ? 0 : MAKERESULT(Module_Libnx, LibnxError_NotFound);
}

Result mctrigOpenUltrahand(void) {
    if (!serviceIsActive(&g_scSrv) || g_scVersion < 9)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    return serviceDispatch(&g_scSrv, MCTRIG_SC_CMD_OPEN_ULTRAHAND);
}

Result mctrigReloadSettings(void) {
    loadAppTuning();
    (void)mcReconnect();
    Result rc = 0;
    if (g_mcAnalog) {
        Result r = serviceDispatch(&g_mcSrv, MCTRIG_MC_CMD_RELOAD);
        if (R_FAILED(r)) rc = r;
    }
    if (serviceIsActive(&g_scSrv) && g_scVersion >= 2) {
        Result r = serviceDispatch(&g_scSrv, MCTRIG_SC_CMD_RELOAD);
        if (R_FAILED(r)) rc = r;
    }
    return rc;
}

/* ---- MisSys R55: controller log ---- */

/* CTB 0.6.14: a Bluetooth pad's colours (0xRRGGBB: body, buttons, left grip, right grip), written by Mission Control
   into the pad's memory. address: 12 hex digits ("a1b2c3d4e5f6"). The pad must be connected; it shows them at its next
   connect. Not found: not connected through Mission Control (or an older Mission Control). */
Result mctrigSetControllerColours(const char *address, const u32 colours[4]) {
    if (!address || strlen(address) != 12 || !colours)
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    if (!mcReconnect())
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    struct { u8 address[6]; u8 colours[12]; u8 reserved[2]; } in;
    memset(&in, 0, sizeof(in));
    for (int i = 0; i < 6; i++) {
        char hex[3] = {address[i * 2], address[i * 2 + 1], 0};
        in.address[i] = (u8)strtoul(hex, NULL, 16);
    }
    for (int i = 0; i < 4; i++) {
        in.colours[i * 3] = (u8)(colours[i] >> 16);
        in.colours[i * 3 + 1] = (u8)(colours[i] >> 8);
        in.colours[i * 3 + 2] = (u8)colours[i];
    }
    return serviceDispatchIn(&g_mcSrv, MCTRIG_MC_CMD_SET_COLOURS, in);
}

Result mctrigSaveControllerLog(const char *name) {
    if (!mcReconnect())
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    struct { char name[0x30]; } in;
    memset(&in, 0, sizeof(in));
    if (name)
        strncpy(in.name, name, sizeof(in.name) - 1);
    return serviceDispatchIn(&g_mcSrv, MCTRIG_MC_CMD_SAVE_LOG, in);
}

Result mctrigSaveInputLog(const char *name, u32 *result) {
    if (result)
        *result = 0;
    reconnectIfLost();
    if (!serviceIsActive(&g_scSrv) || g_scVersion < 20)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    struct { char name[0x20]; } in;
    memset(&in, 0, sizeof(in));
    if (name)
        strncpy(in.name, name, sizeof(in.name) - 1);
    u32 out = 0;
    const Result rc = serviceDispatchInOut(&g_scSrv, MCTRIG_SC_CMD_SAVE_INPUT_LOG, in, out);
    if (R_SUCCEEDED(rc) && result)
        *result = out;
    return rc;
}

Result mctrigGetControllerLogStatus(McTrigLogStatus *out) {
    memset(out, 0, sizeof(*out));
    if (!mcReconnect())
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    return serviceDispatchOut(&g_mcSrv, MCTRIG_MC_CMD_LOG_STATUS, *out);
}

/* ---- MisSys recorded macros ---- */

/* Which driver has the controller on a slot: a Bluetooth controller is Mission Control's (2, *addr), anything else
   sys-con's (1, *player; it ignores a slot that isn't one of its pads). 0: neither is running. */
static int macroDriver(HidNpadIdType id, u32 *player, BtdrvAddress *addr) {
    /* The handheld player (Joy-Con on the rails, the Switch Lite): sys-con plays it through hid:dbg (sctrig v14). */
    if (id == HidNpadIdType_Handheld && serviceIsActive(&g_scSrv)) {
        *player = (u32)HidNpadIdType_Handheld;
        return 1;
    }
    if ((u32)id >= MCTRIG_NPAD_SLOTS)
        return 0;
    if (g_mcAnalog && resolveNpadAddress(id, addr))
        return 2;
    if (serviceIsActive(&g_scSrv)) {
        *player = (u32)id;
        return 1;
    }
    return 0;
}

Result mctrigMacroRecord(HidNpadIdType id, bool all, u32 delay_ms) {
    u32 player = 0;
    BtdrvAddress addr;
    switch (macroDriver(id, &player, &addr)) {
        case 1: {
            const struct { u32 player; u8 all; u8 reserved[3]; u32 delay_ms; } in = {player, all, {0}, delay_ms};
            return serviceDispatchIn(&g_scSrv, MCTRIG_SC_CMD_MACRO_RECORD, in);
        }
        case 2: {
            struct { BtdrvAddress address; u8 all; u8 reserved; u32 delay_ms; } in;
            _Static_assert(sizeof(in) == 0xC, "MC RecordRequest");
            memset(&in, 0, sizeof(in));
            in.address = addr;
            in.all = all;
            in.delay_ms = delay_ms;
            return serviceDispatchIn(&g_mcSrv, MCTRIG_MC_CMD_MACRO_RECORD, in);
        }
        default:
            return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }
}

Result mctrigMacroPlay(HidNpadIdType id, const char *name, bool all) {
    u32 player = 0;
    BtdrvAddress addr;
    switch (macroDriver(id, &player, &addr)) {
        case 1: {
            struct { u32 player; u8 all; u8 reserved[3]; char name[41]; u8 reserved2[7]; } in;
            _Static_assert(sizeof(in) == 0x38, "sctrig MacroPlay");
            memset(&in, 0, sizeof(in));
            in.player = player;
            in.all = all;
            strncpy(in.name, name, sizeof(in.name) - 1);
            return serviceDispatchIn(&g_scSrv, MCTRIG_SC_CMD_MACRO_PLAY, in);
        }
        case 2: {
            struct { BtdrvAddress address; u8 all; u8 reserved; char name[41]; u8 reserved2[3]; } in;
            _Static_assert(sizeof(in) == 0x34, "MC PlayRequest");
            memset(&in, 0, sizeof(in));
            in.address = addr;
            in.all = all;
            strncpy(in.name, name, sizeof(in.name) - 1);
            return serviceDispatchIn(&g_mcSrv, MCTRIG_MC_CMD_MACRO_PLAY, in);
        }
        default:
            return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }
}

Result mctrigMacroStop(void) {
    Result rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    if (g_mcAnalog)
        rc = serviceDispatch(&g_mcSrv, MCTRIG_MC_CMD_MACRO_STOP);
    if (serviceIsActive(&g_scSrv)) {
        const Result sc = serviceDispatch(&g_scSrv, MCTRIG_SC_CMD_MACRO_STOP);
        if (R_FAILED(rc))
            rc = sc;
    }
    return rc;
}

Result mctrigMacroStatus(McTrigMacroStatus *out) {
    memset(out, 0, sizeof(*out));
    McTrigMacroStatus mc, sc;
    memset(&mc, 0, sizeof(mc));
    memset(&sc, 0, sizeof(sc));
    const bool have_mc = g_mcAnalog && R_SUCCEEDED(serviceDispatchOut(&g_mcSrv, MCTRIG_MC_CMD_MACRO_STATUS, mc));
    const bool have_sc = serviceIsActive(&g_scSrv) && R_SUCCEEDED(serviceDispatchOut(&g_scSrv, MCTRIG_SC_CMD_MACRO_STATUS, sc));
    if (!have_mc && !have_sc)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    *out = (have_sc && (sc.state != McTrigMacroState_Idle || !have_mc)) ? sc : mc;
    return 0;
}

Result mctrigTouchGamepad(bool connected, u64 buttons, const s32 sticks[4], s32 *player_out) {
    return mctrigTouchGamepadEx(connected, false, false, buttons, sticks, NULL, player_out);
}

Result mctrigTouchGamepadEx(bool connected, bool hide_touch, bool motion, u64 buttons, const s32 sticks[4], const u16 triggers[2], s32 *player_out) {
    struct { u32 flags; u16 trigger[2]; u64 buttons; s32 stick[4]; } in;
    _Static_assert(sizeof(in) == 0x20, "touchgamepad::Input");
    memset(&in, 0, sizeof(in));
    in.flags = (connected ? 1u : 0u) | 2u | (connected && hide_touch ? 4u : 0u) | (connected && triggers ? 8u : 0u) | (connected && motion ? 16u : 0u);
    if (triggers) {
        in.trigger[0] = triggers[0];
        in.trigger[1] = triggers[1];
    }
    in.buttons = buttons;
    if (sticks)
        memcpy(in.stick, sticks, sizeof(in.stick));
    s32 player = -1;
    if (!serviceIsActive(&g_scSrv))
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    const Result rc = serviceDispatchInOut(&g_scSrv, MCTRIG_SC_CMD_TOUCH_GAMEPAD, in, player);
    if (player_out)
        *player_out = R_SUCCEEDED(rc) ? player : -1;
    return rc;
}

Result mctrigTouchGamepadMotion(bool connected, bool hide_touch, u64 buttons, const s32 sticks[4], const u16 triggers[2],
                                const float accel[3], const float angle[3], s32 *player_out) {
    struct { u32 flags; u16 trigger[2]; u64 buttons; s32 stick[4]; float accel[3]; float angle[3]; } in;
    _Static_assert(sizeof(in) == 0x38, "touchgamepad::Input + Motion");
    if (player_out)
        *player_out = -1;
    if (!serviceIsActive(&g_scSrv) || g_scVersion < 21 || !accel || !angle)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    memset(&in, 0, sizeof(in));
    in.flags = (connected ? 1u : 0u) | 2u | (connected && hide_touch ? 4u : 0u) | (connected && triggers ? 8u : 0u) | (connected ? 32u : 0u);
    if (triggers) {
        in.trigger[0] = triggers[0];
        in.trigger[1] = triggers[1];
    }
    in.buttons = buttons;
    if (sticks)
        memcpy(in.stick, sticks, sizeof(in.stick));
    memcpy(in.accel, accel, sizeof(in.accel));
    memcpy(in.angle, angle, sizeof(in.angle));
    s32 player = -1;
    const Result rc = serviceDispatchInOut(&g_scSrv, MCTRIG_SC_CMD_TOUCH_GAMEPAD_MOTION, in, player);
    if (player_out)
        *player_out = R_SUCCEEDED(rc) ? player : -1;
    return rc;
}
