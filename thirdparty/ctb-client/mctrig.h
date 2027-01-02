/**
 * mctrig - client for the analog trigger side channels of the forked
 * Mission Control (Bluetooth) and the forked sys-con (USB).
 *
 * Both sysmodules still present controllers to the console as Pro Controllers
 * (ZL/ZR digital, L3/R3 working as normal). This library additionally lets
 * homebrew read the real analog trigger travel:
 *   - Mission Control: "mc" service, commands 100/101, keyed by Bluetooth address.
 *     Only used when the running build string contains "analog_triggers".
 *   - sys-con:         "sctrig" service, command 1, keyed by npad player index.
 *     Present whenever sys-con runs (mode=mitm or hiddbg; not mode=disabled).
 *
 * Values are 0 (released) .. 0xFFFF (fully pressed).
 *
 * Starting out? missys.h is the easy layer: four calls, values 0.0 .. 1.0.
 * Define MCTRIG_PUBLIC_ONLY before including this file to see only the calls meant for other programs; the rest
 * (marked "MisSys-internal") serve MisSys's own settings app and overlay and may change between MisSys versions.
 * Calls marked "Control" make the sysmodules act (a virtual controller, macros): only use them when your program
 * means to press buttons for the player.
 */
#pragma once
#include <switch.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    McTrigSource_None           = 0,
    McTrigSource_MissionControl = 1,  ///< Bluetooth pad through Mission Control.
    McTrigSource_SysCon         = 2,  ///< USB pad through sys-con.
} McTrigSource;

typedef struct {
    u16 left;
    u16 right;
    u8  connected;   ///< 0 when no analog-capable controller matches.
    u8  source;      ///< McTrigSource, filled in by the client.
    u8  reserved[2];
    u64 tick;        ///< armGetSystemTick() value of the last update.
} McTrigState;

/// Tuned values (state) next to the raw trigger travel, for settings/diagnostic apps.
typedef struct {
    McTrigState state;
    u16  raw_left;
    u16  raw_right;
    u8   reserved[4];
    char pad_id[16];   ///< key of this pad's [pad.<id>] section in settings.ini
} McTrigStateEx;

/// DualSense / DualShock 4 touchpad (MisSys-Control builds: sctrig v3, Mission Control cmd 104).
typedef struct {
    u8  connected;    ///< the pad on this slot has a touchpad and is reporting
    u8  active_mask;  ///< bit 0: finger 1 down, bit 1: finger 2 down
    u8  clicked;      ///< touchpad button pressed
    u8  reserved0;
    u16 x[2];         ///< 0 = left edge .. 0xFFFF = right edge
    u16 y[2];         ///< 0 = top .. 0xFFFF = bottom
    u32 reserved1;
    u64 tick;         ///< armGetSystemTick() of the last report
    u64 reserved2;
} McTrigTouchpad;

/// Trackpad mode ([touchpad] mode = trackpad): the pointer sys-con moves with the touchpad.
typedef struct {
    u8 active;    ///< trackpad mode is on
    u8 touching;  ///< the screen is touched at the pointer right now
    u16 reserved0;
    u16 x, y;     ///< 0..0xFFFF across the screen
    u64 tick;     ///< armGetSystemTick() of the last move
} McTrigPointer;

typedef struct {
    BtdrvAddress address;
    u8 reserved[2];
    McTrigState state;
} McTrigEntry;

#ifdef __cplusplus
static_assert(sizeof(McTrigState) == 0x10, "McTrigState size");
static_assert(sizeof(McTrigEntry) == 0x18, "McTrigEntry size");
static_assert(sizeof(McTrigStateEx) == 0x28, "McTrigStateEx size");
static_assert(sizeof(McTrigTouchpad) == 0x20, "McTrigTouchpad size");
static_assert(sizeof(McTrigPointer) == 0x10, "McTrigPointer size");
#else
_Static_assert(sizeof(McTrigState) == 0x10, "McTrigState size");
_Static_assert(sizeof(McTrigEntry) == 0x18, "McTrigEntry size");
_Static_assert(sizeof(McTrigStateEx) == 0x28, "McTrigStateEx size");
_Static_assert(sizeof(McTrigTouchpad) == 0x20, "McTrigTouchpad size");
_Static_assert(sizeof(McTrigPointer) == 0x10, "McTrigPointer size");
#endif

/// Opens whichever trigger sources are running. Succeeds when at least one is
/// usable (forked Mission Control and/or forked sys-con); fails otherwise.
/// Never blocks on a service that isn't registered.
Result mctrigInitialize(void);
void   mctrigExit(void);

/// True when the forked Mission Control (analog_triggers build) is usable.
bool mctrigHasMissionControl(void);
/// True when sys-con's "sctrig" service is usable.
bool mctrigHasSysCon(void);

/// Reads trigger state for the controller assigned to a player slot
/// (HidNpadIdType_No1..No8), from whichever source owns that slot.
/// out->connected is 0 if that slot has no analog-capable controller.
Result mctrigGetForNpad(HidNpadIdType id, McTrigState *out);

/// Like mctrigGetForNpad, plus the raw travel and the pad's settings id.
/// Needs the MisSys-Control builds (sctrig v2 / Mission Control cmd 103).
Result mctrigGetForNpadEx(HidNpadIdType id, McTrigStateEx *out);

/// Touchpad of the controller on a player slot, from whichever sysmodule owns it.
/// out->connected is 0 when that pad has no touchpad (or the sysmodule is an older build).
/// With [touchpad] mode = touchscreen the same touches also drive the console's touch screen.
Result mctrigGetTouchpad(HidNpadIdType id, McTrigTouchpad *out);
/// The touchpad most recently touched with a finger down, on any controller (Mission Control or
/// sys-con): one or two requests instead of one per player. connected = 0 when no finger is down.
Result mctrigGetActiveTouchpad(McTrigTouchpad *out);

/// The screen pointer sys-con moves and touches with (CTB 0.5.10+: also the gyro pointer, and the [kbm] mouse;
/// before: trackpad mode only). out->active is 0 when there is none, or with an older sys-con. Read from shared
/// memory where the sys-con is new enough (no request).
Result mctrigGetPointer(McTrigPointer *out);
/// CTB 0.5.10+: the gyro pointer straight from Mission Control (gyro_mode = pointer on a Bluetooth controller).
/// Fails on an older Mission Control (asked once per connection). Usually mctrigGetPointer is what you want.
Result mctrigGetGyroPointer(McTrigPointer *out);
/// True when this Mission Control has the gyro pointer (CTB 0.5.10+; also means it has "Analog L2/R2 from a stick").
bool mctrigHasGyroPointer(void);

/// CTB 0.5.25+: output to one controller while your homebrew runs - its light bar colour (DualSense / DualShock 4
/// over Bluetooth and USB; the Xbox button's brightness over USB) and the motors in an Xbox One / Series controller's
/// triggers (Bluetooth; USB needs sys-con's mitm mode), 0..100. It ends when another program starts, or when you send
/// flags = 0 (missysExit / mctrigExit don't do it for you - clear what you set before leaving). Nothing is written to
/// the SD card. Fails when neither sysmodule is new enough. Rumble itself: libnx's hidSendVibrationValues as usual.
#define MCTRIG_OUT_LIGHTBAR       1
#define MCTRIG_OUT_TRIGGER_RUMBLE 2
typedef struct {
    u8 flags;                       ///< MCTRIG_OUT_* bits; 0 ends this controller's request
    u8 r, g, b;                     ///< MCTRIG_OUT_LIGHTBAR
    u8 trigger_left, trigger_right; ///< MCTRIG_OUT_TRIGGER_RUMBLE, 0..100
    u8 reserved[2];
} McTrigOutput;
Result mctrigSetOutput(HidNpadIdType id, const McTrigOutput *out);

/// CTB 0.5.25+: asks CTB's overlay to switch to the on-screen controller, the touch reticle or the Inputs viewer, or to
/// close. It acts within about a second, but only while one of CTB's screen overlays is already on (an overlay can't
/// be started from a homebrew: Ultrahand loads them). Needs sys-con v19.
#define MCTRIG_OVERLAY_ONSCREEN 1
#define MCTRIG_OVERLAY_RETICLE  2
#define MCTRIG_OVERLAY_INPUTS   3
#define MCTRIG_OVERLAY_CLOSE    4
/// CTB 0.5.89 (CTB's own app): the on-screen controller reads its settings again (CTB changed them). Without a SD card
/// check every second: the overlay already asks sys-con for requests once a second.
#define MCTRIG_OVERLAY_RELOAD   5
Result mctrigRequestOverlay(u32 mode);

#ifndef MCTRIG_PUBLIC_ONLY // ---- MisSys-internal: settings app and overlay tools
/// CTB 0.5.25: the last overlay request (mode as above) and its sequence number, which changes with every request.
Result mctrigGetOverlayRequest(u32 *mode, u32 *sequence);
/// Tells both sysmodules to re-read sdmc:/config/MisSys-Control/settings.ini
/// (and re-reads this app's own [app.<name>] profile).
Result mctrigReloadSettings(void);
/// Opens Ultrahand as if its swipe-to-open were done on the touch screen (sys-con 9+ plays it; Ultrahand's
/// swipe_to_open must be on). Works with no controller at all.
Result mctrigOpenUltrahand(void);
/// Settings-app preview of DualSense adaptive triggers: while active, every DualSense gets these
/// 11-byte effects (right = R2, left = L2) instead of its profile's. Repeat it at least once a
/// second; the drivers drop it 1.5 s after the last call. active = false ends it at once.
Result mctrigSetTriggerPreview(bool active, const u8 right[11], const u8 left[11]);
/// The same, and raw_sticks: while the preview lasts the sticks reach the Switch as the controllers report
/// them (no calibration, dead zones or sensitivity) - for the settings app's stick calibration.
Result mctrigSetTriggerPreviewEx(bool active, const u8 right[11], const u8 left[11], bool raw_sticks);
/// The same, kept hold_s seconds instead of 1.5 s (drivers from 0.4.61B; older ones keep 1.5 s): for while the app
/// can't send because a system applet (controller pairing, keyboard...) has the screen. Send again with 0 after.
Result mctrigSetTriggerPreviewHold(bool active, const u8 right[11], const u8 left[11], bool raw_sticks, u8 hold_s);
/// CTB 0.5.77 - for the touch reticle overlay: while it is open the drivers report the touchpad's fingers whatever
/// [touchpad] mode says (so it shows them in the HOME Menu too; whether the touchpad touches the screen doesn't
/// change). Ask again at least every second (the lease is ms long, 5000 at most); ms = 0 ends it. flags (may be
/// NULL): what the touchpad does where the console is now, from each driver that answered, ORed -
/// MCTRIG_TOUCH_REPORTED ([touchpad] mode isn't off) and MCTRIG_TOUCH_SCREEN (it is the touch screen). Fails when
/// neither driver knows the request (both older than 0.5.77).
#define MCTRIG_TOUCH_REPORTED 1u
#define MCTRIG_TOUCH_SCREEN   2u
Result mctrigLeaseTouchReport(u32 ms, u32 *flags);
/* CTB 0.6.14: a connected Bluetooth pad's colours (0xRRGGBB body, buttons, left grip, right grip) into Mission Control's
   memory for it (address: 12 hex digits). */
Result mctrigSetControllerColours(const char *address, const u32 colours[4]);
#endif // MCTRIG_PUBLIC_ONLY


/// Before mctrigInitialize: use this settings name instead of the .nro's file name. For emulators whose
/// launcher starts a hidden core .nro ("cemu_core.nro" -> "cemu"), so profiles go with the app people see.
void mctrigSetAppName(const char *name);
/// This app's settings name: the .nro file name without ".nro", lower case ("flycast").
/// Its profile is the [app.<name>] section of settings.ini. Empty when unknown.
const char *mctrigGetAppName(void);
/// True when settings.ini has an [app.<name>] profile for this app; values returned by
/// mctrigGetForNpad / mctrigGetForNpadEx then include it.
bool mctrigHasAppProfile(void);

/// Emulators: the game now running, so [app.<name>/<game id>] and [controls.app.<name>/<game id>]
/// apply on top of the emulator's own profile (both sysmodules, and this library's tuning).
/// game_id: something stable per game, such as the disc serial ("SLUS-20946") or product
/// code, not the file name; characters other than letters, digits, '-', '_' and '.' become
/// '_', and it is cut to 32. title: shown in the settings app's game list (may be NULL).
/// Call with "" (or NULL) when the player is back in the emulator's own menu.
/// Needs a .nro app (the game belongs to its settings name), and not after mctrigSetContext;
/// sysmodules from before 0.4.16 ignore it, and the emulator's own profile keeps working.
Result mctrigSetGame(const char *game_id, const char *title);
/// The game id set with mctrigSetGame, "" when none.
const char *mctrigGetGame(void);

#ifndef MCTRIG_PUBLIC_ONLY // ---- MisSys-internal: tuning details for the settings app
/// Which settings.ini layers set something for a trigger (McTrigTuning.layers).
enum {
    McTrigLayer_Default = 1,
    McTrigLayer_Pad     = 2,
    McTrigLayer_Game    = 4,
    McTrigLayer_App     = 8,
    McTrigLayer_AppGame = 16, ///< [app.<name>/<game id>]
};

typedef struct {
    u8  deadzone;    ///< percent
    u8  max;         ///< percent
    u16 curve_x100;  ///< 100 = linear
    u8  layers;      ///< McTrigLayer_* bits that contributed
    u8  analog;      ///< 0 = analog = off: the trigger reads 0% or 100%
    u8  press;       ///< analog = off: percent of travel that counts as pressed
} McTrigTuning;

/// The tuning in effect for one trigger (side 0 = L2, 1 = R2) of a pad, from settings.ini.
Result mctrigGetTuning(const char *pad_id, int side, McTrigTuning *out);
#endif // MCTRIG_PUBLIC_ONLY


#ifndef MCTRIG_PUBLIC_ONLY // ---- MisSys-internal: overlay context
/// For overlays and other tools that run beside the game: tune for this app name and
/// title instead of the calling process, always apply the tuning client-side, and re-read
/// settings.ini (call again to pick up edits). Call after mctrigInitialize.
/// game_id: the emulator game for [app.<name>/<game id>] ("" or NULL for none). The running
/// app and game are in sdmc:/config/MisSys-Control/running_app.txt (first line the app, second
/// line its game while one runs).
void mctrigSetContext(const char *app_name, const char *game_id, u64 program_id);
#endif // MCTRIG_PUBLIC_ONLY


/// Mission Control only: reads trigger state by Bluetooth address.
Result mctrigGetForAddress(const BtdrvAddress *address, McTrigState *out);

/// Mission Control only: lists every analog-capable Bluetooth controller.
Result mctrigList(McTrigEntry *entries, s32 max_entries, s32 *total_out);

/// Mission Control only: the running build string (e.g. "0.15.2-analog_triggers-f4d887f").
/// Works on any Mission Control version, so it shows which build is actually loaded.
Result mctrigGetBuildVersion(char *out, size_t out_size);

/// sys-con only: the "sctrig" service version (asked once when connecting; no request per call).
Result mctrigGetSysConVersion(u32 *out);

/// Whether trigger and touchpad reads come straight from memory the sysmodules share (no request to them, a few
/// hundred nanoseconds), per source: usb = sys-con (MisSys 0.4.89B+), bluetooth = Mission Control (0.4.99B+).
/// Returns true when every source that runs is read that way; otherwise reads are requests, cached for 4 ms.
/// Either pointer may be NULL.
bool mctrigFastReads(bool *usb, bool *bluetooth);

#ifndef MCTRIG_PUBLIC_ONLY // ---- MisSys-internal: load figures
/// sys-con's own CPU time (all its threads) over about the last second, in thousandths of one core, and whether its
/// helper threads may run on cores 1-3 (settings.ini [performance] helper_cores = spread). sys-con 0.4.88B+ (v15).
Result mctrigGetSysConCpu(u32 *per_mille, bool *helpers_spread);
#endif // MCTRIG_PUBLIC_ONLY

/// A USB controller's motion sensor as sys-con reads it, whatever the console does with it (sys-con's service v17).
typedef struct {
    u8 connected;   ///< a USB pad is on that player
    u8 has_motion;  ///< sys-con reads a sensor from it
    u8 route;       ///< how it reaches the console: 1 mitm, 2 hiddbg
    u8 reserved;
    float accel[3]; ///< G
    float gyro[3];  ///< turns per second
    u32 samples;    ///< counts up with every report
    u64 tick;
} McTrigMotion;
/// An older sys-con answers with an error; out->connected is 0 when the slot is not a sys-con pad.
Result mctrigGetSysConMotion(HidNpadIdType id, McTrigMotion *out);
#ifndef MCTRIG_PUBLIC_ONLY // ---- MisSys-internal: load figures
/// Mission Control's own CPU time (Bluetooth input threads, macros, its MisSys requests) over about the last second,
/// in thousandths of one core. Mission Control 0.4.89B+; older ones answer with an error.
Result mctrigGetMissionControlCpu(u32 *per_mille);
#endif // MCTRIG_PUBLIC_ONLY


/// Control: MisSys recorded macros (Mission Control 0463b01+ cmd 111..114, sctrig v12+ cmd 13..16; the handheld player sctrig v14+): the driver of a
/// controller records what it sends and plays it back on it. Files: sdmc:/config/MisSys-Control/macros/<folder>/.
typedef struct {
    u8   state;        ///< McTrigMacroState
    u8   all;          ///< recording into "all" (every game)
    u8   reserved[2];
    u32  steps;        ///< recorded so far / in the macro playing
    u32  ms;           ///< since it started (recording: after the delay)
    u32  reserved2;
    u64  pad;          ///< the driver's id of the controller
    char name[56];     ///< recording: the name it gets; else the macro playing or last saved ("" none)
    char folder[96];   ///< what runs now: its macros are in sdmc:/config/MisSys-Control/macros/<folder>/
} McTrigMacroStatus;
static_assert(sizeof(McTrigMacroStatus) == 0xB0, "McTrigMacroStatus size");

typedef enum {
    McTrigMacroState_Idle = 0,
    McTrigMacroState_Waiting = 1,   ///< asked to record: starts after the delay
    McTrigMacroState_Recording = 2, ///< Minus + Plus held 1 s (or mctrigMacroStop) ends it
    McTrigMacroState_Playing = 3,
} McTrigMacroState;

/// MisSys R55 controller log (Mission Control): how the last save went.
typedef struct {
    u32  requests;     ///< saves asked for since Mission Control started
    u32  saves;        ///< saves finished
    u32  result;       ///< 0 written, else the SD card error
    u32  bytes;        ///< size of the last file
    u32  ms;           ///< when it finished (ms since start)
    u8   recording;    ///< the in-memory log is on
    u8   pending;      ///< a save is waiting
    u8   reserved[2];
    char name[0x30];   ///< the last file, under sdmc:/config/MisSys-Control/
} McTrigLogStatus;
static_assert(sizeof(McTrigLogStatus) == 0x48, "McTrigLogStatus size");

/// Saves the controller log now, as sdmc:/config/MisSys-Control/logs/<name>.txt (letters, digits, - _ .;
/// "" = controller-log.txt). Returns at once; read mctrigGetControllerLogStatus for the result. Mission Control R55+.
Result mctrigSaveControllerLog(const char *name);
Result mctrigGetControllerLogStatus(McTrigLogStatus *out);
/// CTB 0.5.63 (MisSys-internal): sys-con's input log - which players the console has, their report rates, where the
/// input comes from, the controller screen - as sdmc:/config/MisSys-Control/logs/<name>-input.txt. Recorded only
/// while settings.ini [debug] controller_log = on. *result: 0 saving, 1 the log is off (nearly empty file),
/// 2 a bad name. sys-con IPC v20+.
Result mctrigSaveInputLog(const char *name, u32 *result);
/// Whether Mission Control answers (reconnects if it was dropped, at most once a second).
bool mctrigMissionControlConnected(void);

/// Records the controller on this slot after delay_ms, into this game's folder (or "all").
Result mctrigMacroRecord(HidNpadIdType id, bool all, u32 delay_ms);
/// Plays a recorded macro by name on the controller on this slot.
Result mctrigMacroPlay(HidNpadIdType id, const char *name, bool all);
/// Ends recording (saving it) or playing, in both drivers.
Result mctrigMacroStop(void);
/// What the drivers are doing: the busy one's state, else Mission Control's, else sys-con's.
Result mctrigMacroStatus(McTrigMacroStatus *out);

/// Control: the MisSys overlay's on-screen controller (sctrig v13+, cmd 17): sys-con plays it as a controller of its own.
/// Send it every frame or two while shown (buttons go up 0.3 s after the last call, the controller leaves 3 s
/// after); connected false takes it away at once. *player_out: its player slot (-1 while it is being attached).
Result mctrigTouchGamepad(bool connected, u64 buttons, const s32 sticks[4], s32 *player_out);
/// The same, plus hide_touch: while it keeps arriving, sys-con keeps the touch screen from the game and the HOME Menu
/// (hid:sys EnableAppletToGetTouchScreen); it gives it back at once when hide_touch is false, and on its own 1 s after
/// the last call (an overlay that crashed or closed). triggers (may be NULL): analog L2 / R2, 0..65535, published as
/// the player's analog triggers (what MisSys-aware emulators read; games get ZL / ZR in buttons). motion: the console's
/// own motion sensor (the Joy-Con on the rails / the Lite) as the controller's gyro and accelerometer.
Result mctrigTouchGamepadEx(bool connected, bool hide_touch, bool motion, u64 buttons, const s32 sticks[4], const u16 triggers[2], s32 *player_out);
/// CTB 0.5.74 (sctrig v21, cmd 26): the same, with the controller's motion given here instead of read by sys-con:
/// accel in G and angle in turns (1.0 = 360 degrees), in the handheld player's axes (CTB's overlay reads the console's
/// own sensor - the tablet's - for this). Returns LibnxError_NotFound from an older sys-con (then send without).
Result mctrigTouchGamepadMotion(bool connected, bool hide_touch, u64 buttons, const s32 sticks[4], const u16 triggers[2],
                                const float accel[3], const float angle[3], s32 *player_out);

/// Converts a raw value to 0.0f .. 1.0f.
static inline float mctrigToFloat(u16 value) { return value / 65535.0f; }

#ifdef __cplusplus
}
#endif
