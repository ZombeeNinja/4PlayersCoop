#include "trainer.hpp"
#include "coop_camera_view.h"
#include "coop_menu.h"
#include "coop_input_bridge.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

extern "C" {
__declspec(dllimport) short __stdcall GetAsyncKeyState(int vKey);
__declspec(dllimport) void* __stdcall LoadLibraryA(const char* lpLibFileName);
__declspec(dllimport) void* __stdcall GetProcAddress(void* hModule, const char* lpProcName);
__declspec(dllimport) int __stdcall SetEnvironmentVariableA(const char* name, const char* value);
__declspec(dllimport) unsigned long __stdcall GetEnvironmentVariableA(const char* name, char* value, unsigned long size);
}

struct XInputGamepad {
    std::uint16_t wButtons;
    std::uint8_t  bLeftTrigger;
    std::uint8_t  bRightTrigger;
    std::int16_t  sThumbLX;
    std::int16_t  sThumbLY;
    std::int16_t  sThumbRX;
    std::int16_t  sThumbRY;
};

struct XInputState {
    std::uint32_t dwPacketNumber;
    XInputGamepad Gamepad;
};

using XInputGetStateFn = std::uint32_t(__stdcall*)(std::uint32_t dwUserIndex, XInputState* pState);

#pragma pack(push, 1)
struct JoyCapsA {
    std::uint16_t wMid;
    std::uint16_t wPid;
    char szPname[32];
    std::uint32_t wXmin, wXmax, wYmin, wYmax, wZmin, wZmax;
    std::uint32_t wNumButtons, wPeriodMin, wPeriodMax;
    std::uint32_t wRmin, wRmax, wUmin, wUmax, wVmin, wVmax;
    std::uint32_t wCaps, wMaxAxes, wNumAxes, wMaxButtons;
    char szRegKey[32];
    char szOEMVxD[260];
};
#pragma pack(pop)

struct JoyInfoEx {
    std::uint32_t dwSize;
    std::uint32_t dwFlags;
    std::uint32_t dwXpos;
    std::uint32_t dwYpos;
    std::uint32_t dwZpos;
    std::uint32_t dwRpos;
    std::uint32_t dwUpos;
    std::uint32_t dwVpos;
    std::uint32_t dwButtons;
    std::uint32_t dwButtonNumber;
    std::uint32_t dwPOV;
    std::uint32_t dwReserved1;
    std::uint32_t dwReserved2;
};

using JoyGetNumDevsFn  = std::uint32_t(__stdcall*)();
using JoyGetPosExFn    = std::uint32_t(__stdcall*)(std::uint32_t uJoyID, JoyInfoEx* pji);
using JoyGetDevCapsAFn = std::uint32_t(__stdcall*)(std::uintptr_t uJoyID, JoyCapsA* pjc, std::uint32_t cbjc);

constexpr std::uint32_t kJoyReturnAll        = 0xFF;
constexpr std::uint16_t kXInputDpadUp        = 0x0001;
constexpr std::uint16_t kXInputDpadDown      = 0x0002;
constexpr std::uint16_t kXInputDpadLeft      = 0x0004;
constexpr std::uint16_t kXInputDpadRight     = 0x0008;
constexpr std::uint16_t kXInputStart         = 0x0010;
constexpr std::uint16_t kXInputBack          = 0x0020;
constexpr std::uint16_t kXInputLeftThumb     = 0x0040;
constexpr std::uint16_t kXInputRightThumb    = 0x0080;
constexpr std::uint16_t kXInputLeftShoulder  = 0x0100;
constexpr std::uint16_t kXInputRightShoulder = 0x0200;
constexpr std::uint16_t kXInputA             = 0x1000;
constexpr std::uint16_t kXInputB             = 0x2000;
constexpr std::uint16_t kXInputX             = 0x4000;
constexpr std::uint16_t kXInputY             = 0x8000;
constexpr std::int16_t  kXInputLeftDeadzone  = 7849;
constexpr std::int16_t  kXInputRightDeadzone = 8689;
constexpr std::uint8_t  kXInputTriggerThresh = 30;
constexpr int           kMaxClones           = 3;
constexpr int           kMaxWinMmPads        = 4;
constexpr float         kPassengerEntryRadius = 7.5f;

constexpr int kVkLButton = 0x01;
constexpr int kVkRButton = 0x02;
constexpr int kVkTab     = 0x09;
constexpr int kVkShift   = 0x10;
constexpr int kVkEscape  = 0x1B;
constexpr int kVkSpace   = 0x20;
constexpr int kVkLShift  = 0xA0;
constexpr int kVkLAlt    = 0xA4;
constexpr int kVkW       = 'W';
constexpr int kVkA       = 'A';
constexpr int kVkS       = 'S';
constexpr int kVkD       = 'D';
constexpr int kVkF       = 'F';
constexpr int kVkC       = 'C';
constexpr int kVkG       = 'G';
constexpr int kVkCtrl    = 0x11;

constexpr float kPi    = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

namespace A = shvi::nativedb::all;
using Vec3 = shvi::nativedb::Vec3;
using Ref = shvi_entity_ref;

namespace {

enum class MoveMode { Anim = 0, Direct = 1 };
enum class InputDevice : int {
    None = 0,
    Keyboard = 1,
    Pad1 = 2,   // XInput slot 1
    Pad2 = 3,   // XInput slot 2
    Pad3 = 4,   // XInput slot 3
    Joy0 = 5,   // WinMM connected pad #0 (e.g. PS4/PS5)
    Joy1 = 6,   // WinMM connected pad #1 (e.g. PS5/PS4)
    Joy2 = 7,   // WinMM connected pad #2
    Joy3 = 8,   // WinMM connected pad #3
    Pad0,       // Primary XInput pad, used by the single-controller demo
    Count
};

constexpr std::array kControllerSlots{InputDevice::Pad0, InputDevice::Pad1,
                                      InputDevice::Pad2, InputDevice::Pad3};

XInputGamepad host_gamepad(const coop_input::Snapshot::Pad& pad) {
    const auto buttons = pad.buttonsAndSticks;
    std::uint16_t mapped = 0;
    constexpr std::pair<std::uint16_t, std::uint16_t> kButtons[] = {
        {0x0001, kXInputStart}, {0x0002, kXInputBack},
        {0x0004, kXInputA}, {0x0008, kXInputB}, {0x0010, kXInputX}, {0x0020, kXInputY},
        {0x0040, kXInputDpadUp}, {0x0080, kXInputDpadDown},
        {0x0100, kXInputDpadLeft}, {0x0200, kXInputDpadRight},
        {0x0400, kXInputLeftShoulder}, {0x0800, kXInputRightShoulder},
        {0x1000, kXInputLeftThumb}, {0x2000, kXInputRightThumb}
    };
    for (const auto& [host, xinput] : kButtons) {
        if (buttons & host) mapped |= xinput;
    }
    return {mapped, static_cast<std::uint8_t>(buttons >> 16), static_cast<std::uint8_t>(buttons >> 24),
            static_cast<std::int16_t>(buttons >> 32), static_cast<std::int16_t>(buttons >> 48),
            static_cast<std::int16_t>(pad.look), static_cast<std::int16_t>(pad.look >> 16)};
}

struct WinMmPadInfo {
    bool connected = false;
    std::uint32_t joyId = 0;
    std::uint16_t vid = 0;
    std::uint16_t pid = 0;
    JoyInfoEx state{};
};

struct WinMmLoader {
    JoyGetNumDevsFn  getNumDevs = nullptr;
    JoyGetPosExFn    getPosEx = nullptr;
    JoyGetDevCapsAFn getDevCaps = nullptr;

    void init() {
        if (void* mod = LoadLibraryA("winmm.dll")) {
            getNumDevs = reinterpret_cast<JoyGetNumDevsFn>(GetProcAddress(mod, "joyGetNumDevs"));
            getPosEx   = reinterpret_cast<JoyGetPosExFn>(GetProcAddress(mod, "joyGetPosEx"));
            getDevCaps = reinterpret_cast<JoyGetDevCapsAFn>(GetProcAddress(mod, "joyGetDevCapsA"));
        }
    }

    int scan(WinMmPadInfo out[kMaxWinMmPads]) const {
        for (int i = 0; i < kMaxWinMmPads; ++i) out[i] = {};
        if (!getNumDevs || !getPosEx) return 0;
        std::uint32_t n = getNumDevs();
        if (n > 16) n = 16;
        int found = 0;
        for (std::uint32_t id = 0; id < n && found < kMaxWinMmPads; ++id) {
            JoyInfoEx ji{};
            ji.dwSize = sizeof(JoyInfoEx);
            ji.dwFlags = kJoyReturnAll;
            if (getPosEx(id, &ji) == 0) {
                WinMmPadInfo info{};
                info.connected = true;
                info.joyId = id;
                info.state = ji;
                if (getDevCaps) {
                    JoyCapsA caps{};
                    if (getDevCaps(id, &caps, sizeof(caps)) == 0) {
                        info.vid = caps.wMid;
                        info.pid = caps.wPid;
                    }
                }
                out[found++] = info;
            }
        }
        return found;
    }

    void poll_all(WinMmPadInfo pads[kMaxWinMmPads]) const {
        if (!getPosEx) return;
        for (int i = 0; i < kMaxWinMmPads; ++i) {
            if (!pads[i].connected) continue;
            JoyInfoEx ji{};
            ji.dwSize = sizeof(JoyInfoEx);
            ji.dwFlags = kJoyReturnAll;
            if (getPosEx(pads[i].joyId, &ji) == 0) {
                pads[i].state = ji;
            } else {
                pads[i].connected = false;
            }
        }
    }
};

const char* device_name(InputDevice dev, const WinMmPadInfo winmm[kMaxWinMmPads] = nullptr) {
    switch (dev) {
        case InputDevice::Keyboard: return "KB";
        case InputDevice::Pad0:     return "XPAD0";
        case InputDevice::Pad1:     return "XPAD1";
        case InputDevice::Pad2:     return "XPAD2";
        case InputDevice::Pad3:     return "XPAD3";
        case InputDevice::Joy0:
        case InputDevice::Joy1:
        case InputDevice::Joy2:
        case InputDevice::Joy3: {
            int j = static_cast<int>(dev) - static_cast<int>(InputDevice::Joy0);
            if (winmm && winmm[j].connected && winmm[j].vid == 0x054C) {
                if (winmm[j].pid == 0x0CE6 || winmm[j].pid == 0x0DF2) return "PS5";
                if (winmm[j].pid == 0x09CC || winmm[j].pid == 0x05C4) return "PS4";
            }
            static const char* kJoyNames[4] = {"JOY0", "JOY1", "JOY2", "JOY3"};
            return kJoyNames[j];
        }
        default: return "OFF";
    }
}

struct XInputLoader {
    XInputGetStateFn getState = nullptr;

    void init() {
        for (const char* dll : {"xinput1_4.dll", "xinput9_1_0.dll", "xinput1_3.dll"}) {
            if (void* mod = LoadLibraryA(dll)) {
                if (void* fn = GetProcAddress(mod, "XInputGetState")) {
                    getState = reinterpret_cast<XInputGetStateFn>(fn);
                    return;
                }
            }
        }
    }

    bool poll(std::uint32_t slot, XInputState& out) const {
        return getState && getState(slot, &out) == 0;
    }
};

// R3 free aim: the right stick swings a laser around the shooter instead of locking a ped.
struct FreeAim {
    Ref onEntity{};              // what the laser ends on
    bool on = false;
    bool picked = false;         // the player chose free aim with R3; otherwise it only lasts until the gun is lowered
    bool aimed = false;          // the line has been pointed somewhere
    float yaw = 0.0f, pitch = 0.0f;
    Ref helped{};                // who the aim help has it on
    Ref car{};                   // the line turns with this car
    float carYaw = 0.0f;
    std::uint64_t carMs = 0;
    bool laser = false;          // draw this frame
    bool assist = true;          // aim help this frame, see assist_for
    std::uint64_t firedMs = 0;
    bool mark = false;           // auto aim with nobody locked: only a crosshair this frame, no laser
    // Auto aim: where the gun pointed last and at whom, and when to look for the next one.
    float lastYaw = 0.0f;
    std::uint64_t lastMs = 0, nextPickMs = 0;
    Ref lastLock{};
    bool lockThreat = false, afterThreat = false;
    void remember(float dx, float dy, Ref lock, std::uint64_t now) {
        if (std::hypot(dx, dy) > 0.5f) { lastYaw = std::atan2(dy, dx); lastMs = now; }
        if (lock.lo || lock.hi) lastLock = lock;
    }
    // The way the gun pointed a moment ago, for raising it again. Not after walking off.
    const float* recall(bool walking, std::uint64_t now) const { return lastMs && !walking && now - lastMs < 3000 ? &lastYaw : nullptr; }
    Vec3 origin{}, hit{};        // hit: where the laser is drawn to; it glides, the shots do not wait for it
    Vec3 helpAt{};               // the spot on helped that the shots go to
    float yawRate = 0.0f, pitchRate = 0.0f;                  // how fast the line turns now
    float shownYaw = 0.0f, shownPitch = 0.0f, shownDist = 0.0f;   // laser: off the line, and how long
    std::uint64_t shownMs = 0;
    void start(float dx, float dy) {
        on = aimed = true;
        car = {};
        helped = {};
        yawRate = pitchRate = 0.0f;
        yaw = std::atan2(dy, dx);
        pitch = 0.0f;
    }
};

// The left stick of somebody riding along, pointing the gun around the car: up is ahead, down is behind.
struct StickPick {
    bool held = false, empty = false;   // empty: nobody to lock onto that way
    float at = 0.0f;
    Ref chosen{};
    static bool pushed(float right, float fwd) { return std::hypot(right, fwd) >= 0.6f; }
    // A fresh push, or one swung round to another side.
    bool turned(float right, float fwd) {
        const float push = std::hypot(right, fwd);
        if (push < 0.6f) {
            if (push < 0.4f) held = empty = false;
            return false;
        }
        const float a = std::atan2(right, fwd);
        if (held && std::fabs(std::remainder(a - at, 6.2831853f)) < 0.6f) return false;
        held = true;
        at = a;
        return true;
    }
};

struct CloneInput {
    float moveFwd = 0.0f;
    float moveRight = 0.0f;
    float aimRight = 0.0f;
    float aimUp = 0.0f;
    float throttle = 0.0f;
    float brake = 0.0f;
    float steer = 0.0f;
    bool walk = false;
    bool sprint = false;
    bool aim = false;
    bool fire = false;
    bool weaponCyclePressed = false;
    bool jumpPressed = false;
    bool vehTogglePressed = false;
    bool interactPressed = false;
    bool crouchPressed = false;    // L3 click (alone)
    bool freeAimPressed = false;   // R3 click (alone)
    bool hornHeld = false;         // L3 held (H on keyboard): sounds the horn of the car the player is in
    bool l1Held = false;           // driving: hold to aim a drive-by
    bool startHeld = false;        // Start / Options
    bool backHeld = false;         // Back / View / Share
    bool r1Held = false;           // driving: fire while L1 is held
    bool dpadLeft = false;         // at a car trunk: previous / next gun
    bool dpadRight = false;
    bool dpadUp = false;           // at a car trunk: previous / next kind of gun
    bool dpadDown = false;
    bool xHeld = false;            // X / Square held (controllers only): the weapon wheel at the wheel of a car
    int manualSwitchDir = 0;
    bool accel = false;
    bool reverse = false;
    bool steerLeft = false;
    bool steerRight = false;
    bool handbrake = false;
    bool boost = false;
};

void reserve_menu_buttons(CloneInput& in) {
    in.sprint = in.handbrake = in.interactPressed = in.weaponCyclePressed = false;
    in.l1Held = in.r1Held = false;
    in.crouchPressed = in.freeAimPressed = in.hornHeld = false;
    in.xHeld = false;
}

// Stick clicks act on release, and not at all when both were held together (L3+R3 opens the menu).
struct StickClicks {
    bool l3 = false, r3 = false, chord = false;
    void update(bool l3Down, bool r3Down, bool& crouch, bool& freeAim) {
        if (l3Down && r3Down) chord = true;
        crouch = l3 && !l3Down && !chord;
        freeAim = r3 && !r3Down && !chord;
        if (!l3Down && !r3Down) chord = false;
        l3 = l3Down;
        r3 = r3Down;
    }
};

// Keep the original aim and muzzle while the engine posts the ammo debit.
struct CloneRay {
    Vec3 from{}, aim{};
    int pellets = 1;
    float spread = 0;
    bool ignoreSelf = false, basic = false;
};

// What the gun in hand says: ready to fire or not, and its own time between shots.
struct GunState { int state = -1, paceMs = 0; };   // state -1: not known

// Keeps the beat when the frame rate and the gun's pace do not divide evenly: what one shot comes late, the
// next one comes early. A fresh pull of the trigger may fire a slow handgun sooner, as tapping does.
struct FireClock {
    std::uint32_t weapon = 0;
    std::uint64_t nextMs = 0, askedMs = 0, lastMs = 0, busyMs = 0;
    // state: the gun's own (see GunState). The game drops a pull made while the gun is not ready, so with
    // the state known an automatic simply fires whenever it is ready, like it does for the game itself.
    bool due(std::uint32_t w, std::uint64_t now, int interval, int state = -1) {
        const bool fresh = now - askedMs > 70;
        askedMs = now;
        if (w != weapon) { weapon = w; nextMs = 0; busyMs = 0; }
        if (state >= 0) {
            if (fresh || !state) busyMs = 0;
            if (state) {
                // Never ready again (empty, jammed): pull anyway now and then, so that gets noticed and sorted out.
                if (!busyMs) busyMs = now;
                return now - busyMs >= static_cast<std::uint64_t>(state == 5 ? 120 : std::max(450, interval * 3));   // 5: empty
            }
            // "Ready" comes a little early on automatics: the gun's own pace still decides, kept on average.
            if (interval < 130) return now + 4 >= nextMs;
            const int least = fresh ? interval * 6 / 10 : interval - 4;
            return now - lastMs >= static_cast<std::uint64_t>(std::max(90, least));
        }
        if (now >= nextMs) return true;
        return fresh && interval >= 130 && interval <= 400 && now - lastMs >= static_cast<std::uint64_t>(std::max(90, interval * 6 / 10));
    }
    void fired(std::uint64_t now, int interval) {
        lastMs = now;
        busyMs = 0;
        nextMs = (now + 4 >= nextMs && now < nextMs + static_cast<std::uint64_t>(interval) / 2 ? nextMs : now) + interval;
    }
};

// An empty magazine, from the last round until there are rounds in it again. See follow_reload.
struct Reload {
    std::uint64_t sinceMs = 0, blockedUntilMs = 0;
    int step = 0;             // 1: asked to reload, 2: given the reload as a task, 3: magazine filled by the mod
    std::uint32_t weapon = 0;
    bool onFoot = false;
    bool aimAgain = false;    // done: the gun has to be raised again
};

struct PendingShot {
    std::uint32_t weapon = 0, type = 0;
    int before = -1, immediate = -1;
    bool infinite = false;
    CloneRay ray{};
    Ref target{};
    int health = -1;
    bool hitBefore = false;
    bool real = false;
    std::uint64_t sinceMs = 0;   // pulled at; kept when the next pull overlaps before it is booked
};

// How fast a clone's car goes along its nose (from v2.1.0).
struct DriverSpeed {
    float forward = 0.0f;
    Vec3 position{};
    std::uint64_t positionMs = 0;
    std::uint64_t stillSinceMs = 0;

    float sample(Vec3 nose, std::optional<Vec3> velocity, std::optional<Vec3> coords, std::uint64_t now);
};

struct CloneSlot {
    Ref actor{};
    std::size_t slotId = 0;
    InputDevice device = InputDevice::None;
    bool usesNpcAppearance = false;
    Ref persChar{};
    std::uint64_t customModelKey = 0;
    std::string characterName = "Default";
    std::uint32_t npcRelationship = 0;
    std::uint32_t npcDefaultRelationship = 0;
    bool npcBlockedEvents = false;
    bool wasMoving = false;
    bool crouched = false;
    std::uint64_t nextDuckMs = 0;
    // B / Circle melee: fists out and fighting one ped until meleeUntilMs.
    std::uint64_t meleeUntilMs = 0;
    std::uint64_t meleeHitAtMs = 0;
    Ref meleeVictim{};
    std::uint32_t meleePrevWeapon = 0;
    std::uint32_t meleeWeapon = 0;        // the bat or knife in hand, 0 for fists
    int meleeStep = 0;                    // 0, 1, 2: the third blow in a row is the hard one
    bool meleeAgain = false, meleeSneak = false, meleeFireHeld = false;
    std::uint64_t meleeLastMs = 0, meleeTaskMs = 0;
    // Grenades and the like.
    bool throwHeld = false;
    std::uint64_t throwNextMs = 0, throwShownMs = 0;
    Vec3 throwFrom{}, throwSpeed{};
    float throwSeconds = 0.0f, throwGroundZ = NAN;
    std::uint64_t throwTryMs = 0, throwPoseMs = 0;   // asked the game to throw; leave its movement alone until
    std::uint32_t throwTryWeapon = 0;
    int throwTryAmmo = -1;
    // Ladders.
    bool ladderNear = false, ladderSeen = false;
    std::uint64_t ladderScanMs = 0, ladderTaskMs = 0, ladderBlockMs = 0;
    // Talking to people, and sitting down, leaning on things and so on.
    Ref talkTo{};
    int talkStep = 0;
    std::uint64_t talkMs = 0, talkReplyMs = 0, spotMs = 0;
    bool spotSeen = false;
    Ref company{};                        // who D-pad right would talk to, shown over their head
    std::uint64_t spot = 0, lookMs = 0;   // the game's bench, wall to lean on... it would use instead
    std::uint32_t spotType = 0;
    Vec3 spotAt{};
    // Pushing the stick without getting anywhere (stopped far from P1).
    Vec3 moveCheckPos{};
    std::uint64_t moveCheckMs = 0;
    std::uint64_t blockedSinceMs = 0;
    bool blockedLogged = false;
    Ref engineStartedVeh{};
    FreeAim freeAim;
    bool wasInVeh = false;
    bool wasAiming = false;
    bool armed = false;
    float lastTaskHdgRad = -10.0f;
    float lastWalkPace = 0.0f;
    float smoothedPace = 0.0f;
    std::uint64_t stopDecelUntilMs = 0;
    int lastDriveAction = -1;
    float currentSteerBias = 0.0f;
    DriverSpeed driveSpeed{};          // forward speed of the car this clone drives
    Ref driveTaskVehicle{};            // the car the drive task was last given for
    std::uint64_t deadSinceMs = 0;
    std::uint64_t nextReviveAttemptMs = 0;
    Ref seatSoonVeh{};                 // put in this seat once the cancelled way in is really over
    int seatSoonSeat = -2;
    std::uint64_t seatSoonMs = 0;
    std::uint64_t resurrectedMs = 0;   // brought back, the rest of the revive follows a moment later
    std::uint64_t reviveGraceUntilMs = 0;
    std::uint64_t enteredVehAtMs = 0;
    std::uint64_t lastWalkTaskMs = 0;
    std::uint64_t lastVehActionMs = 0;
    std::uint64_t lastVehToggleMs = 0;
    std::uint64_t leavePendingUntilMs = 0;
    int leaveTries = 0;                   // orders to get out that did nothing so far
    std::uint64_t leaveTriedMs = 0;
    std::uint64_t lastJumpMs = 0;
    std::uint64_t lastBreakFreeMs = 0;
    std::uint64_t lastAiLockMs = 0;
    bool underCloseAttack = false;
    // Combat & weapon state
    int weaponIdx = -1; // -1 = unarmed
    std::uint32_t lastEquippedWeapon = 0;
    std::uint32_t pendingEquipWeapon = 0;
    std::uint64_t pendingEquipUntilMs = 0;
    std::vector<std::uint32_t> extraWeapons;
    // Post-swap position settle (prevents ambient NPC tasks from pulling a newly borrowed ped back)
    Vec3 settlePos{};
    float settleHeading = 0.0f;
    bool settleHasHeading = false;
    bool settlePosActive = false;
    std::uint64_t settlePosUntilMs = 0;
    std::uint32_t clipWeapon = 0;
    PendingShot pendingShot{};
    FireClock fireClock;
    Reload reload;
    bool rideAiming = false;             // aiming from a car since an earlier tick
    Vec3 rideLockAt{NAN, NAN, NAN};      // where the person locked from the car was last
    StickPick stickPick;
    std::uint64_t equipFixMs = 0;        // in hand is not what was chosen, since when and how often put right
    int equipFixes = 0;
    bool l1Tap = false;        // L1 tapped with a gun on offer: take it (handled with the other pickups)
    bool droppedGuns = false;  // let go of a gun on purpose: an empty inventory is not refilled
    struct { std::uint32_t weapon = 0; std::uint64_t atMs = 0; } dropCheck;   // was the gun really let go of?
    bool breakFreeHint = false;
    int shotsSinceReload = 0;
    int reloadCapacity = 0;
    std::uint64_t reloadUntilMs = 0;
    std::uint64_t lastShotMs = 0;
    std::uint64_t lastAimTaskMs = 0;
    bool aimStickHeld = false;
    std::uint64_t lastPickupCheckMs = 0;
    Vec3 lastAimGo{};
    Vec3 lastAimTarget{};
    bool lastAimWalking = false;
    Ref lastAimLock{};
    Ref targetVeh{};
    int targetSeat = -2;
    std::uint64_t targetVehUntilMs = 0;
    // Keep a short driver reservation across a transient empty seat report.
    Ref recentDriverVeh{};
    std::uint64_t recentDriverUntilMs = 0;
    Ref assignedVeh{};
    int assignedSeat = -2;
    std::uint64_t assignedVehUntilMs = 0;
    bool prevPassengerAccel = false;
    std::uint64_t shuffleUntilMs = 0;
    std::uint64_t aloneInFrontSinceMs = 0;   // front passenger with nobody driving and P1 not aboard
    // Tap A/Cross to run: one tap keeps the clone running while the stick stays pushed.
    bool sprintLatched = false;
    bool prevSprintDown = false;
    // Jump first tries a climb/vault; if the game starts neither, it becomes a plain jump.
    std::uint64_t climbCheckAtMs = 0;
    std::uint32_t lastDeathState = 0;
    float walkHeading = -1.0f;            // smoothed walk direction (straight walk)
    std::uint64_t sprintDownSinceMs = 0;  // A/Cross held this long: sprint
    std::uint64_t coverCheckUntilMs = 0;  // watching whether the game's cover task took
    bool coverSeen = false, coverFallback = false;
    std::uint64_t coverDuckMs = 0;
    Vec3 walkDest{NAN, NAN, NAN};         // where the current straight walk task goes
    bool walkDestFar = false;             // ...and it is the far point, not a spot by an obstacle
    // Cover (R1 / Q): the clone stays in cover until it moves off or presses again.
    bool coverWanted = false;
    bool prevCoverBtn = false;
    Vec3 coverAt{NAN, NAN, NAN};
    std::uint64_t coverAskMs = 0;         // looking for cover since
    float coverDirX = 0.0f, coverDirY = 0.0f;
    std::uint64_t coverTaskMs = 0, coverMoveSinceMs = 0;
    struct GiveTry { std::uint32_t weapon = 0; int count = 0; };
    bool wholeSetTried = false;
    std::vector<GiveTry> giveTries;      // exact weapons handed over this life
    std::uint32_t arrivingWeapon = 0;    // checked a few seconds later, for the log and the card
    std::uint64_t arrivingMs = 0;
    std::uint32_t arrivingBase = 0;
    bool arrivingPickup = false;
    std::uint64_t giveClearedMs = 0;
    std::uint64_t nextGiveMs = 0;
    struct FollowUp { Ref target{}; int health = 0; int damage = 0; std::uint32_t weapon = 0; std::uint64_t dueMs = 0;
                      bool head = false, marked = false; };
    std::vector<FollowUp> followUps;     // real shots whose hit is checked a moment later
    std::uint32_t triggerWeapon = 0;
    int triggerMisses = 0;
    std::uint64_t triggerRetryMs = 0;   // when a gun written off as not firing for real gets another try
    std::vector<std::uint32_t> wheelAll; // every weapon; wheelItems shows one per kind when there are many
    bool wheelPrevR1 = false;
    std::uint32_t arsenalGiven = 0;      // weapon groups handed over to match P1 (bit per group)
    // Weapon on the ground (or on a body) within reach: offered on screen, taken with B / Circle.
    Ref grabObj{}, grabPed{};
    std::uint32_t grabWeapon = 0;
    std::uint64_t grabScanMs = 0;
    Ref lootBody{};                      // a body within reach that can be searched
    std::uint64_t lootScanMs = 0;
    Ref stashCar{};                      // the car whose trunk the bag can go in
    std::uint64_t stashCarMs = 0;
    // Flying a helicopter or plane at the wheel: the mod moves it (see fly_vehicle).
    struct Flight {
        bool on = false;
        bool manual = false;             // switched with B / Circle
        Ref veh{};
        Vec3 vel{};
        float pitch = 0.0f, roll = 0.0f;
        std::uint64_t checkMs = 0;
    } flight;
    Ref bikeVeh{};                       // the bike (or scooter, bicycle) last set up for riding
    bool bikeAssist = false;             // the game's driving did not move it: the mod pushes it along
    std::uint64_t bikeStallMs = 0;
    std::uint64_t entryStillMs = 0;      // standing still beside the vehicle being boarded since
    std::uint32_t grabLogged = 0;
    // P1's guns they do not have yet, while at the trunk of P1's car; grabWeapon is the picked one.
    Ref trunkVeh{};
    std::uint64_t catchUpMs = 0;       // D-pad left held since, to get back to P1
    std::uint64_t catchUpNextMs = 0, ammoGiftMs = 0;
    std::vector<std::array<std::uint64_t, 2>> trunkIds;
    std::vector<std::uint32_t> trunkGuns;
    int trunkPick = 0;
    std::uint32_t trunkLast = 0;         // where the list was left
    std::uint64_t trunkCarMs = 0;
    std::uint64_t dpadRepeatMs = 0;
    bool prevDpad = false;
    std::string toast;                   // "Picked up ..." card
    std::uint32_t toastWeapon = 0;
    std::uint64_t toastUntilMs = 0;
    // Weapon wheel: hold the cycle button to open it, tap it to step to the next weapon.
    std::uint64_t cycleDownSinceMs = 0;
    bool wheelOpen = false;
    int wheelPick = -1;                   // -1 unarmed, else index into wheelItems
    std::vector<std::uint32_t> wheelItems;
    // Controls card: shown for a while after joining, and on Start/Options while on foot.
    std::uint64_t helpUntilMs = 0;
    bool helpShown = false;
    bool prevStart = false, prevBack = false;
};

struct ProtagonistCombatState {
    bool freeAimUp = false;               // the free-aim laser has been up since an earlier tick
    std::uint64_t freeAimUntil = 0;
    bool holdFreeAim(std::uint64_t now) const {
        return wasAiming && now < freeAimUntil;
    }
    Ref aimLock{};
    std::uint64_t lastShotMs = 0;
    bool aimStickHeld = false;
    std::uint64_t lastAimTaskMs = 0;
    Vec3 lastAimGo{};
    Vec3 lastAimTarget{};
    bool lastAimWalking = false;
    bool wasAiming = false;
    bool prevSwitchLeft = false;
    bool prevSwitchRight = false;
    bool usingKeyboard = false;
    bool targetingModeSet = false;
    FreeAim freeAim;
    StickClicks clicks;
};

std::atomic<bool> g_reqSpawn{false};
std::atomic<bool> g_reqBring{false};
std::atomic<bool> g_reqDelete{false};
std::atomic<bool> g_reqToggleCam{false};
std::atomic<bool> g_reqToggleMenu{false};
std::atomic<bool> g_menuAvailable{false};
std::atomic<bool> g_menuOpen{false};
std::atomic<bool> g_appearancePromptOpen{false};
std::atomic<bool> g_appKeyConfirm{false};
std::atomic<bool> g_appKeyCancel{false};
std::atomic<bool> g_appKeyPrev{false};
std::atomic<bool> g_appKeyNext{false};

void clear_appearance_key_events() {
    g_appKeyConfirm.store(false);
    g_appKeyCancel.store(false);
    g_appKeyPrev.store(false);
    g_appKeyNext.store(false);
}

void publish_menu_open(bool open) {
    if (g_menuOpen.exchange(open) != open)
        SetEnvironmentVariableA("LARP_COOP_MENU_OPEN", open ? "1" : "0");
}

bool take_host_request(const char* name) {
    char value[2]{};
    return GetEnvironmentVariableA(name, value, sizeof(value)) == 1 && value[0] == '1' &&
           SetEnvironmentVariableA(name, "0") != 0;
}
shvi::ui::InputQueue g_menuInput(shvi::ui::KeyMap{{}});
std::atomic<bool> g_reqCycleDemo{false};
std::atomic<bool> g_reqCycleDev1{false};
std::atomic<bool> g_reqCycleDev2{false};
std::atomic<bool> g_reqCycleDev3{false};
std::atomic<bool> g_reqStealSkin1{false};
std::atomic<bool> g_reqStealSkin2{false};
std::atomic<bool> g_reqStealSkin3{false};
bool g_keyboardRegistered = false;

constexpr std::uint32_t kVkF8 = 0x77u;

struct CoopHotkey {
    std::uint32_t key;
    std::atomic<bool>& request;
    bool requireCtrl = true;
    std::atomic<bool> armed{false};
    bool held = false;
};
CoopHotkey g_hotkeys[]{
    {'0', g_reqCycleDemo, true},
    {'1', g_reqSpawn, true},
    {'2', g_reqBring, true},
    {'3', g_reqDelete, true},
    {'6', g_reqToggleCam, true},
    {kVkF8, g_reqToggleMenu, false},
    {'7', g_reqCycleDev1, true},
    {'8', g_reqCycleDev2, true},
    {'9', g_reqCycleDev3, true},
    {'Q', g_reqStealSkin1, true},
    {'E', g_reqStealSkin2, true},
    {'R', g_reqStealSkin3, true},
};

std::string g_statusPath;
bool g_overlayDisabled = false;
bool g_demoEnabled = false;
std::size_t g_demoTarget = 0; // Protagonist (0) or the selected clone.

template <typename Clones>
auto find_active_clone(Clones& clones, std::size_t slotId) {
    return std::find_if(clones.begin(), clones.end(), [slotId](const auto& clone) {
        return clone.slotId == slotId;
    });
}

struct ClonePreferences {
    InputDevice device = InputDevice::None;
    bool autoAssignDevice = true;
};

// Stable file values: -1 automatic, 0 unassigned, 1 keyboard, 2-5 controller.
int input_preference_value(InputDevice device, bool automatic) {
    if (automatic) return -1;
    if (device == InputDevice::Keyboard) return 1;
    const auto slot = std::find(kControllerSlots.begin(), kControllerSlots.end(), device);
    return slot == kControllerSlots.end() ? 0 : 2 + static_cast<int>(slot - kControllerSlots.begin());
}

InputDevice input_preference_device(int value) {
    if (value == 1) return InputDevice::Keyboard;
    return value >= 2 && value <= 5 ? kControllerSlots[value - 2] : InputDevice::None;
}

void read_input_preferences(InputDevice& protagonist, std::array<ClonePreferences, kMaxClones>& clones) {
    std::ifstream file(coop_input::PreferencesPath());
    std::string version;
    int main = -1;
    std::array<int, kMaxClones> devices{};
    if (!(file >> version >> main) || version != "coop-input-v1") return;
    for (int& device : devices) {
        if (!(file >> device) || device < -1 || device > 5) return;
    }
    protagonist = input_preference_device(main);
    bool used[static_cast<int>(InputDevice::Count)]{};
    used[static_cast<int>(protagonist)] = protagonist != InputDevice::None;
    for (std::size_t slot = 0; slot < clones.size(); ++slot) {
        const auto device = input_preference_device(devices[slot]);
        const auto id = static_cast<int>(device);
        if (device != InputDevice::None && used[id]) continue;
        clones[slot] = {device, devices[slot] == -1};
        used[id] = device != InputDevice::None;
    }
}

bool save_input_preferences(InputDevice protagonist, const std::array<ClonePreferences, kMaxClones>& clones) {
    auto encode = [](InputDevice device, bool automatic) {
        return std::to_string(input_preference_value(device, automatic)) + "\n";
    };
    std::string contents = "coop-input-v1\n" + encode(protagonist, protagonist == InputDevice::None);
    for (const auto& clone : clones) contents += encode(clone.device, clone.autoAssignDevice);
    return coop_input::SavePreferences(coop_input::PreferencesPath(), contents);
}

bool set_clone_preference(std::array<ClonePreferences, kMaxClones>& preferences, std::size_t slot,
                          ClonePreferences preference, InputDevice protagonist, bool persist) {
    preferences[slot] = preference;
    return !persist || save_input_preferences(protagonist, preferences);
}

std::size_t next_demo_target(std::size_t current, const std::vector<CloneSlot>& clones) {
    for (std::size_t slot = current; slot < kMaxClones; ++slot) {
        if (find_active_clone(clones, slot) != clones.end()) return slot + 1;
    }
    return 0;
}

InputDevice demo_device(std::size_t slotId, std::size_t target, InputDevice primaryPad,
                        const std::vector<CloneSlot>& clones) {
    if (slotId + 1 == target) return primaryPad;
    for (std::size_t slot = 0; slot < kMaxClones; ++slot) {
        if (slot + 1 != target && find_active_clone(clones, slot) != clones.end()) {
            return slot == slotId ? InputDevice::Keyboard : InputDevice::None;
        }
    }
    return InputDevice::None;
}

InputDevice clone_gameplay_device(const CloneSlot& clone, std::size_t testingTarget, InputDevice primary) {
    return testingTarget == clone.slotId + 1 ? primary : clone.device;
}

bool set_demo_target(std::size_t target) {
    if (target == g_demoTarget) return true;
    if (!SetEnvironmentVariableA("LARP_COOP_DEMO_REDIRECT", target ? "1" : "0")) {
        shvi::api()->log("story_probe: demo controller handoff failed");
        return false;
    }
    g_demoTarget = target;
    return true;
}

std::filesystem::path coop_ini_path() {
    const auto* dir = _wgetenv(L"VICTORY_SCRIPTHOOK_DIR");
    return std::filesystem::path(dir && *dir ? dir : L".") / "shvi" / "coop.ini";
}

// Locate the last assignment so saving can leave other keys and inline comments intact.
std::string_view coop_ini_value(std::string_view ini, std::string_view key) {
    if (ini.substr(0, 3) == "\xEF\xBB\xBF") ini.remove_prefix(3);
    constexpr std::string_view whitespace = " \t\r";
    const auto trim = [whitespace](std::string_view value) {
        const auto start = value.find_first_not_of(whitespace);
        if (start == std::string_view::npos) return value.substr(value.size());
        return value.substr(start, value.find_last_not_of(whitespace) - start + 1);
    };
    std::string_view value;
    while (!ini.empty()) {
        const auto end = ini.find('\n');
        auto line = ini.substr(0, end);
        line = line.substr(0, line.find_first_of("#;"));
        const auto equals = line.find('=');
        if (equals != std::string_view::npos && trim(line.substr(0, equals)) == key) {
            value = trim(line.substr(equals + 1));
        }
        if (end == std::string_view::npos) break;
        ini.remove_prefix(end + 1);
    }
    return value;
}

coop_health::Mode load_health_bars(const std::filesystem::path& path) {
    std::ifstream file(path);
    const std::string ini((std::istreambuf_iterator<char>(file)), {});
    return coop_health::parse(coop_ini_value(ini, "health_bars"));
}

std::string load_coop_setting(const std::filesystem::path& path, std::string_view key) {
    std::ifstream file(path);
    const std::string ini((std::istreambuf_iterator<char>(file)), {});
    return std::string(coop_ini_value(ini, key));
}

bool coop_setting_is(const std::filesystem::path& path, std::string_view key, std::string_view value) {
    return load_coop_setting(path, key) == value;
}

std::string hash_setting(std::uint32_t hash) {
    if (!hash) return "default";
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X", hash);
    return buf;
}

std::uint32_t parse_hash_setting(const std::string& text) {
    if (text.empty() || text == "default") return 0;
    return static_cast<std::uint32_t>(std::strtoul(text.c_str(), nullptr, 0));
}

bool save_coop_setting(const std::filesystem::path& path, std::string_view key, std::string_view setting) {
    std::ifstream file(path);
    std::error_code error;
    if (!file && (std::filesystem::exists(path, error) || error)) return false;
    std::string ini((std::istreambuf_iterator<char>(file)), {});
    if (file.bad()) return false;
    file.close();

    const auto value = coop_ini_value(ini, key);
    if (value.data()) {
        ini.replace(value.data() - ini.data(), value.size(), setting);
    } else {
        if (!ini.empty() && ini.back() != '\n') ini += '\n';
        ini += key;
        ini += " = ";
        ini += setting;
        ini += '\n';
    }
    return coop_input::SavePreferences(path, ini);
}

void init_paths() {
    const char* dir = std::getenv("VICTORY_SCRIPTHOOK_DIR");
    std::string base = (dir && dir[0]) ? (std::string(dir) + "\\shvi\\") : std::string("shvi\\");
    g_statusPath = base + "probe_status.txt";
    if (auto* marker = std::fopen((base + "overlay.off").c_str(), "rb")) {
        g_overlayDisabled = true;
        std::fclose(marker);
    }

}

void set_status(const char* text) {
    if (g_statusPath.empty()) return;
    std::FILE* f = std::fopen(g_statusPath.c_str(), "wb");
    if (!f) return;
    std::fputs(text, f);
    std::fclose(f);
}

std::uint64_t now_ms() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

bool valid(Ref ref) { return ref.lo || ref.hi; }
bool same(Ref a, Ref b) { return a.lo == b.lo && a.hi == b.hi; }
bool finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool key_down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

float dist_sq(Vec3 a, Vec3 b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

float wrap_rad(float r) {
    r = std::fmod(r, kTwoPi);
    if (r < 0.0f) r += kTwoPi;
    return r;
}

// Signed angle in (-pi, pi]: use for frame-to-frame deltas (wrap_rad gives 0..2pi, so a small
// turn the other way would read as almost a full circle).
float wrap_pi(float r) {
    r = wrap_rad(r);
    if (r > kPi) r -= kTwoPi;
    return r;
}

float angle_diff_rad(float a, float b) {
    float d = std::fmod(a - b + kPi * 3.0f, kTwoPi) - kPi;
    return std::fabs(d);
}

Vec3 lerp_vec3(Vec3 a, Vec3 b, float t) {
    return Vec3{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

void log_pos(const char* label, Vec3 v) {
    char line[160];
    std::snprintf(line, sizeof(line), "story_probe: %s %.3f %.3f %.3f", label, v.x, v.y, v.z);
    shvi::api()->log(line);
}

bool accepts_hotkey(std::uint32_t key) {
    return key == '6' || key == kVkF8 || !g_menuAvailable.load();
}

void on_key(std::uint32_t vk, int isDown, void*) {
    if (g_menuOpen.load()) {
        shvi::ui::InputQueue::OnKey(vk, isDown, &g_menuInput);
    } else if (isDown && g_appearancePromptOpen.load()) {
        if (vk == shvi::ui::vk::Return) g_appKeyConfirm.store(true);
        else if (vk == shvi::ui::vk::Back) g_appKeyCancel.store(true);
        else if (vk == shvi::ui::vk::Left) g_appKeyPrev.store(true);
        else if (vk == shvi::ui::vk::Right) g_appKeyNext.store(true);
    }
    for (auto& hotkey : g_hotkeys) {
        if (vk != hotkey.key || !accepts_hotkey(vk)) continue;
        if (isDown) hotkey.armed.store(!hotkey.requireCtrl || key_down(kVkCtrl));
        else if (hotkey.armed.exchange(false)) hotkey.request.store(true);
        break;
    }
}

void poll_hotkeys() {
    const bool ctrl = key_down(kVkCtrl);
    for (auto& hotkey : g_hotkeys) {
        if (!accepts_hotkey(hotkey.key)) continue;
        const bool held = (!hotkey.requireCtrl || ctrl) && key_down(static_cast<int>(hotkey.key));
        if (held && !hotkey.held) hotkey.request.store(true);
        hotkey.held = held;
    }
}

struct KeyEdge {
    int vk;
    bool wasDown = false;
    bool pressed() {
        bool down = key_down(vk);
        bool edge = down && !wasDown;
        wasDown = down;
        return edge;
    }
};

Vec3 spot_in_front(Ref player, bool hasForward, float dist) {
    Vec3 pos = A::GET_ENTITY_COORDS(player, true);
    if (!finite(pos)) return pos;
    if (hasForward) {
        Vec3 fwd = A::GET_ENTITY_FORWARD_VECTOR(player);
        float len = std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y);
        if (finite(fwd) && len > 0.001f) {
            pos.x += (fwd.x / len) * dist;
            pos.y += (fwd.y / len) * dist;
            return pos;
        }
    }
    pos.x += dist;
    return pos;
}

bool build_cam_basis_3d(Vec3 camPos, Vec3 lookTarget, Vec3& outFwd, Vec3& outRight, Vec3& outUp);
constexpr auto kPublishCoopView = shvi::sdk::EngineHash("VI_COOP_SCENE_CAMERA");
constexpr auto kPublishMovingCoopView = shvi::sdk::EngineHash("VI_COOP_SCENE_CAMERA_MOVING");
constexpr auto kGetEntityVelocity = shvi::sdk::EngineHash("GET_ENTITY_VELOCITY");
constexpr auto kGetEntitySpeedVector = shvi::sdk::EngineHash("GET_ENTITY_SPEED_VECTOR");
constexpr auto kPhoneState = shvi::sdk::EngineHash("VI_COOP_PHONE_STATE");
constexpr auto kPhoneOverlayMode = shvi::sdk::EngineHash("VI_COOP_PHONE_OVERLAY_MODE");

void release_coop_view() {
    shvi::invoke<std::int32_t>(kPublishCoopView, static_cast<const CoopCameraView*>(nullptr),
                              static_cast<CoopCameraView*>(nullptr));
}

std::optional<Vec3> horizontal_vehicle_forward(Vec3 forward) {
    const float length = std::hypot(forward.x, forward.y);
    if (!std::isfinite(length) || length < 0.001f) return std::nullopt;
    return Vec3{forward.x / length, forward.y / length, 0.0f};
}

struct VehicleChasePose {
    float back, right, height, relativeYaw, lookAhead, lookAheadHeight, roll, fov;

    static std::optional<VehicleChasePose> capture(Vec3 vehicle, Vec3 forward, Vec3 camera, Vec3 rotation, float fov) {
        const auto axis = horizontal_vehicle_forward(forward);
        if (!axis || !finite(vehicle) || !finite(camera) || !finite(rotation) || !(fov >= 30.0f && fov <= 90.0f))
            return std::nullopt;
        const float dx = camera.x - vehicle.x, dy = camera.y - vehicle.y;
        const float ahead = std::hypot(dx, dy);
        // The native camera can start closing in before the phone state changes.
        if (ahead < 3.5f) return std::nullopt;
        return VehicleChasePose{-(dx * axis->x + dy * axis->y), dx * axis->y - dy * axis->x,
            camera.z - vehicle.z, wrap_rad(rotation.z - std::atan2(-axis->x, axis->y)), ahead,
            ahead * std::tan(rotation.x), rotation.y, fov};
    }

    std::optional<CoopCameraView> track(Vec3 vehicle, Vec3 forward) const {
        const auto axis = horizontal_vehicle_forward(forward);
        if (!axis || !finite(vehicle)) return std::nullopt;
        const Vec3 camera{vehicle.x - back * axis->x + right * axis->y,
                          vehicle.y - back * axis->y - right * axis->x, vehicle.z + height};
        const float yaw = std::atan2(-axis->x, axis->y) + relativeYaw;
        const float pitch = std::atan2(lookAheadHeight, lookAhead);
        const Vec3 fwd{-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch)};
        const Vec3 levelRight{std::cos(yaw), std::sin(yaw), 0.0f};
        const Vec3 levelUp{levelRight.y * fwd.z, -levelRight.x * fwd.z, std::cos(pitch)};
        const float cr = std::cos(roll), sr = std::sin(roll);
        return CoopCameraView{{{levelRight.x * cr - levelUp.x * sr, levelRight.y * cr - levelUp.y * sr, -levelUp.z * sr, 0.0f},
                               {fwd.x, fwd.y, fwd.z, 0.0f},
                               {levelUp.x * cr + levelRight.x * sr, levelUp.y * cr + levelRight.y * sr, levelUp.z * cr, 0.0f},
                               {camera.x, camera.y, camera.z, 1.0f}}, fov};
    }
};

// Shared camera for the story player and the clone.
bool dispatched();

// Rays through the world. The immediate kind (START_EXPENSIVE_SYNCHRONOUS_...) runs in the middle of the
// game's own physics work and faulted on things being streamed out, which left the game frozen. These are
// queued for the game's physics step instead: the answer is for the same line a frame or two ago, so it
// is kept as a distance along the line and laid on today's line.
struct RayHit {
    bool known = false, hit = false;
    float dist = 0.0f;
    Vec3 at{}, normal{};
    Ref entity{};
};

struct RaySlot {
    std::int32_t test = 0;
    Vec3 from{}, dir{};            // the line being asked about
    std::uint64_t askedMs = 0, usedMs = 0, doneMs = 0;
    Vec3 doneFrom{}, doneDir{};    // the line the answer is for
    RayHit answer;
};
std::unordered_map<std::uint64_t, RaySlot> g_rays;

enum RaySite : std::uint32_t { kRayFreeAim = 1, kRaySoloSees, kRaySoloAim, kRayTeamLine, kRayRoof, kRayCarExit, kRayWalk,
                               kRayShot, kRaySight, kRayCopFire, kRayThrow, kRayLand,
                               kRayCover = 20, kRayCameraWall = 60 };

RayHit ask_ray(std::uint32_t site, Ref who, Vec3 from, Vec3 to, int flags, Ref ignore, float sameDirection = 0.90f) {
    const std::uint64_t now = now_ms();
    const float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(len > 0.05f) || !std::isfinite(len)) return {};
    const Vec3 dir{dx / len, dy / len, dz / len};
    if (g_rays.size() > 160)
        for (auto it = g_rays.begin(); it != g_rays.end();) it = now - it->second.usedMs > 2000 ? g_rays.erase(it) : std::next(it);
    RaySlot& s = g_rays[(who.lo * 0x9E3779B97F4A7C15ull) ^ (who.hi << 7) ^ (std::uint64_t{site} << 48)];
    s.usedMs = now;
    if (s.test) {
        std::uint32_t hit = 0;
        alignas(16) float point[4]{};
        alignas(16) float normal[4]{};
        Ref entity{};
        const int state = A::GET_SHAPE_TEST_RESULT(s.test, shvi_p2u(&hit), shvi_p2u(point), shvi_p2u(normal),
                                                   shvi_p2u(&entity), false);
        if (state == 2) {
            s.test = 0;
            s.doneMs = now;
            s.doneFrom = s.from;
            s.doneDir = s.dir;
            const Vec3 at{point[0], point[1], point[2]};
            s.answer = {};
            s.answer.known = true;
            s.answer.hit = hit != 0 && finite(at);
            if (s.answer.hit) {
                s.answer.dist = std::max(0.0f, (at.x - s.from.x) * s.dir.x + (at.y - s.from.y) * s.dir.y +
                                                   (at.z - s.from.z) * s.dir.z);
                s.answer.normal = Vec3{normal[0], normal[1], normal[2]};
                s.answer.entity = entity;
            }
        } else if (state != 1 || now - s.askedMs > 500) {
            s.test = 0;   // the game dropped it
        }
    }
    if (!s.test) {
        s.test = A::START_SHAPE_TEST_LOS_PROBE(from, to, flags, ignore, 0);
        if (!dispatched()) s.test = 0;
        s.from = from;
        s.dir = dir;
        s.askedMs = now;
    }
    RayHit r = s.answer;
    const float mx = from.x - s.doneFrom.x, my = from.y - s.doneFrom.y, mz = from.z - s.doneFrom.z;
    if (!r.known || now - s.doneMs > 250 || mx * mx + my * my + mz * mz > 8.0f * 8.0f ||
        dir.x * s.doneDir.x + dir.y * s.doneDir.y + dir.z * s.doneDir.z < sameDirection) return {};
    if (r.hit && r.dist > len) r.hit = false;
    if (r.hit) {
        r.at = Vec3{from.x + dir.x * r.dist, from.y + dir.y * r.dist, from.z + dir.z * r.dist};
        if (valid(r.entity) && !A::DOES_ENTITY_EXIST(r.entity)) r.entity = {};
    }
    return r;
}

// How strong the aim help is, see aim_assist_strength in coop.ini.
struct AssistPower {
    float floor;     // the stick over a person: this much of its speed is left
    float width;     // how far around them it slows down
    float reach;     // how far off the line may be and still hit them
    float drift;     // the line follows them at up to this many radians a second
    float stick;     // while the stick is pushed less than this
};
constexpr AssistPower kAssistPowers[] = {{0.35f, 2.4f, 1.0f, 0.4f, 0.20f}, {0.20f, 3.0f, 1.8f, 1.3f, 0.45f}, {0.12f, 3.8f, 2.6f, 2.5f, 0.60f}};
int g_assistPower = 1;
const AssistPower& assist_power() { return kAssistPowers[g_assistPower]; }

struct CoopCamera {
    bool supported = false;
    bool selected = false;
    bool soloSelected = false;
    bool active = false;
    bool hasPose = false;
    bool pausedForVehicle = false;
    bool pausedForPhone = false;
    std::uint64_t nextAttemptMs = 0;
    float yawRad = 0.0f;
    float fov = 56.0f;
    float currentRadius = 6.3f;
    float currentPitch = 0.40f;
    float userPitchOffset = 0.0f;
    Vec3 camPos{0, 0, 0};
    Vec3 lookAt{0, 0, 0};
    Vec3 groupCenter{0, 0, 0};
    float groupSpread = 0.0f;
    float timeWithoutViewport = 0.0f;
    bool renderConfirmed = false;
    CoopCameraView renderedView{};
    // Orbit input. The game's own camera (turned by P1's right stick) is followed by how much
    // it moved since the last frame, not where it points, so the shared camera can hold still
    // while P1 aims and can take turning from P2-P4 too.
    bool sharedControl = false;     // P2-P4 right sticks turn the camera as well
    bool p1LookFrozen = false;      // P1 is aiming: their stick aims, it does not turn the camera
    bool preferOff = false;         // the player turned the Dynamic camera off (saved)
    bool haveGameRot = false;
    float lastGameYaw = 0.0f, lastGamePitch = 0.0f;
    float pendingYaw = 0.0f, pendingPitch = 0.0f;
    float owedYaw = 0.0f, owedPitch = 0.0f;   // turning asked for and not shown yet, see take_turn
    Vec3 lastDesired{0, 0, 0};                // where follow() was heading last frame
    bool hasDesired = false;
    // Hand-off to the game's own camera (P1 got in a car): glide from the shared view to where
    // the game camera is instead of cutting to it.
    // Indoors the camera sits closer and is pulled in front of walls between it and the team.
    bool indoor = false;
    bool hasProbe = false;
    Ref probeIgnore{};
    float clipDist = -1.0f;
    float blockedFor = 0.0f;       // outdoors: how long something has been in the way
    int zoomLevel = 1;             // 0 close, 1 normal, 2 far (Back / Share on foot, saved)
    Vec3 anchor{0, 0, 0};          // a point known to be in the open, where the wall checks start
    // One player left standing: an ordinary third-person camera and crosshair for them.
    bool solo = false, soloAim = false;
    Vec3 soloAimPoint{0, 0, 0};
    bool soloOnPed = false;
    Ref soloPed{};                 // who that is
    struct SoloTarget { Ref ped{}; Vec3 at{0, 0, 0}; bool hostile = false; };
    std::vector<SoloTarget> soloTargets;   // who could be aimed at, filled in by the caller while aiming
    Ref soloLock{};
    float soloLockAge = 0.0f, soloLockHidden = 0.0f;
    bool soloAssist = true;        // slow the stick down near people
    bool soloHelp = true;          // lock on at all
    float soloRepickIn = -1.0f;    // the one locked onto is gone: somebody else after this long
    float soloRest = 0.0f;         // how long the stick has been let go
    float soloAimAge = 0.0f;       // since the gun went up or down: the view starts moving gently
    // Going between the shared view and the one behind the last player standing: what is on screen glides
    // from where it was, however far apart the two are.
    static constexpr float kGlideSeconds = 0.8f;
    float glideT = -1.0f;
    bool hasShown = false;
    Vec3 shownPos{0, 0, 0}, shownLook{0, 0, 0}, glidePos{0, 0, 0}, glideLook{0, 0, 0};
    float shownFov = 56.0f, glideFov = 56.0f;

    void start_glide() {
        if (!hasShown || !active) return;
        glideT = 0.0f;
        glidePos = shownPos;
        glideLook = shownLook;
        glideFov = shownFov;
    }
    // Turns around the players rather than cutting straight across them.
    void glide(Vec3& pos, Vec3& look, float& f, float dt) {
        if (glideT < 0.0f) return;
        glideT += dt;
        const float u = clampf(glideT / kGlideSeconds, 0.0f, 1.0f), t = u * u * (3.0f - 2.0f * u);
        if (u >= 1.0f || dist_sq(glideLook, look) > 40.0f * 40.0f) { glideT = -1.0f; return; }
        struct Arm { float yaw, pitch, length; };
        const auto arm = [](Vec3 from, Vec3 to) {
            const Vec3 d{to.x - from.x, to.y - from.y, to.z - from.z};
            const float flat = std::hypot(d.x, d.y);
            return Arm{std::atan2(d.y, d.x), std::atan2(d.z, flat), std::hypot(flat, d.z)};
        };
        const Arm a = arm(glideLook, glidePos), b = arm(look, pos);
        const float yaw = a.yaw + wrap_pi(b.yaw - a.yaw) * t, pitch = a.pitch + (b.pitch - a.pitch) * t;
        const float length = a.length + (b.length - a.length) * t, flat = std::cos(pitch) * length;
        look = lerp_vec3(glideLook, look, t);
        pos = Vec3{look.x + std::cos(yaw) * flat, look.y + std::sin(yaw) * flat, look.z + std::sin(pitch) * length};
        f = glideFov + (f - glideFov) * t;
    }

    // Nothing but the person themselves (or the car they sit in) between the shoulder and them.
    bool solo_sees(const SoloTarget& t, Ref self) const {
        if (!hasProbe) return true;
        Vec3 at{};
        Ref what{};
        if (!line_hit(kRaySoloSees, t.ped, lookAt, t.at, -1, self, at, &what)) return true;
        return same(what, t.ped) || dist_sq(at, t.at) < 1.6f * 1.6f;
    }

    // Turns the view from where it points to straight at t: x = yaw, y = pitch, z = distance.
    Vec3 solo_turn_to(const SoloTarget& t) const {
        const float dx = t.at.x - lookAt.x, dy = t.at.y - lookAt.y, dz = t.at.z - lookAt.z;
        const float flat = std::hypot(dx, dy);
        return Vec3{std::remainder(std::atan2(-dx, dy) - yawRad, 2.0f * kPi), -std::atan2(dz, flat) - currentPitch,
                    std::hypot(flat, dz)};
    }

    // Bringing the gun up snaps to whoever is nearest the crosshair and follows them until the stick
    // takes over. Returns how much to slow the stick down near somebody.
    float solo_assist(Ref self, bool pressed, float stick, float dt) {
        if (!soloHelp) { soloLock = {}; return 1.0f; }
        soloRest = stick < 0.15f ? soloRest + dt : 0.0f;
        const bool fight = std::any_of(soloTargets.begin(), soloTargets.end(), [](const SoloTarget& t) { return t.hostile; });
        bool pick = pressed;
        float range = 0.6f;
        if (soloRepickIn >= 0.0f && (soloRepickIn -= dt) < 0.0f && stick < 0.35f && !valid(soloLock)) { pick = true; range = 0.5f; }
        // Let go of the stick right next to somebody while shooting: stay on them.
        if (!pick && soloAssist && !valid(soloLock) && soloRest > 0.12f) { pick = true; range = 0.07f * assist_power().reach; }
        if (pressed) soloRepickIn = -1.0f;
        if (pick) {
            soloLock = {};
            std::vector<std::pair<float, const SoloTarget*>> order;
            for (const auto& t : soloTargets) {
                const Vec3 turn = solo_turn_to(t);
                const float off = std::hypot(turn.x * std::cos(currentPitch), turn.y);
                // Bystanders: only by raising the gun right at one close by, with nobody after the team around.
                if (!t.hostile && (!pressed || fight || turn.z > 25.0f || off > 0.05f)) continue;
                if (off > range || turn.z < 1.0f) continue;
                order.push_back({off + turn.z * 0.003f - (t.hostile ? 0.25f : 0.0f), &t});
            }
            std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (std::size_t i = 0; i < order.size() && i < 4; ++i) {
                if (!solo_sees(*order[i].second, self)) continue;
                soloLock = order[i].second->ped;
                soloLockAge = soloLockHidden = 0.0f;
                break;
            }
        }
        if (valid(soloLock)) {
            soloLockAge += dt;
            const auto it = std::find_if(soloTargets.begin(), soloTargets.end(),
                                         [&](const SoloTarget& t) { return same(t.ped, soloLock); });
            if (it == soloTargets.end() || (soloLockAge > 0.35f && stick > 0.35f)) {
                if (it == soloTargets.end()) soloRepickIn = 0.2f;
                soloLock = {};
            } else {
                soloLockHidden = solo_sees(*it, self) ? 0.0f : soloLockHidden + dt;
                if (soloLockHidden > 0.5f) {
                    soloLock = {};
                    soloRepickIn = 0.0f;
                } else {
                    const Vec3 turn = solo_turn_to(*it);
                    const float k = 1.0f - std::exp(-16.0f * clampf(soloLockAge / 0.2f, 0.1f, 1.0f) * dt);
                    yawRad = wrap_rad(yawRad + turn.x * k);
                    currentPitch = clampf(currentPitch + turn.y * k, -0.75f, 1.0f);
                    return 0.0f;
                }
            }
        }
        if (!soloAssist) return 1.0f;
        float friction = 1.0f;
        const SoloTarget* near = nullptr;
        for (const auto& t : soloTargets) {
            if (fight && !t.hostile) continue;
            const Vec3 turn = solo_turn_to(t);
            const float off = std::hypot(turn.x * std::cos(currentPitch), turn.y);
            if (off > 0.6f) continue;
            const float miss = turn.z * std::sin(off), inner = 0.45f + turn.z * 0.01f, outer = inner * assist_power().width;
            if (miss >= outer) continue;
            const float u = miss <= inner ? 0.0f : (miss - inner) / (outer - inner);
            const float f = assist_power().floor + (1.0f - assist_power().floor) * u * u;
            if (f < friction) { friction = f; near = &t; }
        }
        return near && solo_sees(*near, self) ? friction : 1.0f;
    }

    // Who the last player standing shoots at: whoever the crosshair is on, else somebody right next to it.
    Ref solo_victim(Ref self) const {
        for (const auto& t : soloTargets) if (soloOnPed && same(t.ped, soloPed)) return t.ped;
        if (!soloHelp) return {};
        const SoloTarget* best = nullptr;
        float bestOff = 1e9f;
        for (const auto& t : soloTargets) {
            const Vec3 turn = solo_turn_to(t);
            const float off = std::hypot(turn.x * std::cos(currentPitch), turn.y);
            if (!t.hostile) continue;   // a bystander is only hit by aiming right at them
            const float limit = std::max(0.035f, std::asin(std::min(1.0f, 0.45f / std::max(0.5f, turn.z)))) * assist_power().reach;
            if (off < std::min(limit, 0.5f) && off < bestOff) { bestOff = off; best = &t; }
        }
        return best && solo_sees(*best, self) ? best->ped : Ref{};
    }

    // Frames do not take equally long, and neither does what the stick does in each: spread over a few
    // hundredths of a second the view turns evenly instead of in steps.
    void take_turn(float dt) {
        const float k = 1.0f - std::exp(-24.0f * dt);
        const float y = owedYaw * k, p = owedPitch * k;
        owedYaw -= y;
        owedPitch -= p;
        yawRad = wrap_rad(yawRad + y);
        userPitchOffset = clampf(userPitchOffset + p, -0.30f, 0.55f);
    }

    // Trails the moving team by the same time whatever a frame takes. Simply closing part of the gap each
    // frame trailed by more or less with every long or short frame, and the players shook on screen.
    void follow(Vec3 to, float rate, float dt) {
        if (!hasDesired || dt <= 0.0f || dist_sq(to, lastDesired) > 4.0f * 4.0f) lastDesired = to;
        const float e = std::exp(-rate * dt), s = dt > 0.0f ? (1.0f - e) / (rate * dt) : 0.0f;
        const auto axis = [&](float at, float from, float target) { return target - (target - from) * s + (at - from) * e; };
        lookAt = Vec3{axis(lookAt.x, lastDesired.x, to.x), axis(lookAt.y, lastDesired.y, to.y), axis(lookAt.z, lastDesired.z, to.z)};
        lastDesired = to;
        hasDesired = true;
    }

    float zoom_scale() const { return zoomLevel == 0 ? 0.62f : (zoomLevel == 2 ? 1.45f : 1.0f); }

    static bool line_hit(std::uint32_t site, Ref who, Vec3 from, Vec3 to, int flags, Ref ignore, Vec3& at,
                         Ref* what = nullptr) {
        const RayHit r = ask_ray(site, who, from, to, flags, ignore);
        if (!r.hit) return false;
        at = r.at;
        if (what) *what = r.entity;
        return finite(at);
    }

    // The last player standing: behind their shoulder, right stick looks, L2 moves in to aim.
    void update_solo(Vec3 pos, Ref self, float stickR, float stickU, bool aim, float dt) {
        // Taking over with the gun already up is no reason to turn to somebody.
        const bool pressed = aim && solo && !soloAim;
        if (!solo) {
            currentPitch = clampf(currentPitch, -0.2f, 0.45f);
            start_glide();
            soloAimAge = 1.0f;
        }
        solo = true;
        soloAimAge = aim != soloAim ? 0.0f : soloAimAge + dt;
        soloAim = aim;
        haveGameRot = false;
        pendingYaw = pendingPitch = 0.0f;
        groupCenter = pos;
        groupSpread = 0.0f;
        if (!aim) soloLock = {};
        const float slow = aim ? 0.5f * solo_assist(self, pressed, std::hypot(stickR, stickU), dt) : 1.0f;
        yawRad = wrap_rad(yawRad - stickR * 2.8f * slow * dt);
        currentPitch = clampf(currentPitch - stickU * 1.7f * slow * dt, -0.75f, 1.0f);
        const float side = aim ? 0.50f : 0.30f;
        const Vec3 want{pos.x + std::cos(yawRad) * side, pos.y + std::sin(yawRad) * side, pos.z + 0.68f};
        if (dist_sq(lookAt, want) > 35.0f * 35.0f) { lookAt = want; hasDesired = false; }
        else follow(want, 18.0f, dt);
        owedYaw = owedPitch = 0.0f;
        const float k = 1.0f - std::exp(-9.0f * clampf(soloAimAge / 0.2f, 0.1f, 1.0f) * dt);
        const float wantRadius = aim ? 1.7f : (indoor ? 2.6f : 3.6f * zoom_scale());
        currentRadius += (wantRadius - currentRadius) * k;
        fov += ((aim ? 46.0f : 58.0f) - fov) * k;
        const float cp = std::cos(currentPitch), sp = std::sin(currentPitch);
        const Vec3 dir{-std::sin(yawRad) * cp, std::cos(yawRad) * cp, -sp};
        camPos = Vec3{lookAt.x - dir.x * currentRadius, lookAt.y - dir.y * currentRadius, lookAt.z - dir.z * currentRadius};
        anchor = Vec3{pos.x, pos.y, pos.z + 0.65f};
        pull_in_from_walls(dt);
        // What the middle of the screen is on, starting level with the player so nothing behind counts.
        soloAimPoint = Vec3{lookAt.x + dir.x * 80.0f, lookAt.y + dir.y * 80.0f, lookAt.z + dir.z * 80.0f};
        soloOnPed = false;
        soloPed = {};
        Vec3 at{};
        Ref what{};
        const Vec3 start{lookAt.x + dir.x * 0.5f, lookAt.y + dir.y * 0.5f, lookAt.z + dir.z * 0.5f};
        if (hasProbe && line_hit(kRaySoloAim, self, start, soloAimPoint, -1, self, at, &what)) {
            soloAimPoint = at;
            soloOnPed = valid(what) && A::IS_ENTITY_A_PED(what);
            if (soloOnPed) soloPed = what;
        }
        publish_view(dt);
    }
    bool blendingOut = false;
    float blendT = 0.0f;
    Vec3 blendFromPos{0, 0, 0}, blendFromLook{0, 0, 0};
    float blendFromFov = 56.0f;

    void begin_blend_out() {
        blendingOut = true;
        blendT = 0.0f;
        glideT = -1.0f;
        blendFromPos = camPos;
        blendFromLook = lookAt;
        blendFromFov = fov;
    }

    // Returns true once the glide is done (the caller then releases the view).
    bool blend_out(Vec3 gamePos, Vec3 gameRotRad, float gameFov, float dt) {
        constexpr float kBlendSeconds = 0.6f;
        blendT += dt;
        const float u = clampf(blendT / kBlendSeconds, 0.0f, 1.0f);
        const float t = u * u * (3.0f - 2.0f * u);
        const float cp = std::cos(gameRotRad.x);
        const Vec3 gameLook{gamePos.x - std::sin(gameRotRad.z) * cp * 8.0f,
                            gamePos.y + std::cos(gameRotRad.z) * cp * 8.0f,
                            gamePos.z + std::sin(gameRotRad.x) * 8.0f};
        camPos = lerp_vec3(blendFromPos, gamePos, t);
        lookAt = lerp_vec3(blendFromLook, gameLook, t);
        if (std::isfinite(gameFov)) fov = blendFromFov + (clampf(gameFov, 30.0f, 90.0f) - blendFromFov) * t;
        publish_view(dt);
        return u >= 1.0f || !active;
    }

    void add_look(float stickRight, float stickUp, float dt) {
        pendingYaw -= stickRight * 2.2f * dt;
        pendingPitch -= stickUp * 1.0f * dt;
    }


    void enable(const std::vector<Vec3>& positions, Vec3 gameplayCamPos, float gameplayFov,
                bool hasGameplayRot, Vec3 gameplayRotRad) {
        update_group(positions);
        if (hasGameplayRot && finite(gameplayRotRad)) {
            yawRad = wrap_rad(gameplayRotRad.z);
            userPitchOffset = clampf(-gameplayRotRad.x - 0.20f, -0.30f, 0.55f);
        } else {
            float dx = groupCenter.x - gameplayCamPos.x;
            float dy = groupCenter.y - gameplayCamPos.y;
            yawRad = dx * dx + dy * dy > 0.01f ? wrap_rad(std::atan2(-dx, dy)) : 0.0f;
            userPitchOffset = 0.0f;
        }
        blendingOut = false;
        lookAt = Vec3{groupCenter.x, groupCenter.y, groupCenter.z + 0.65f};
        float dx0 = lookAt.x - gameplayCamPos.x;
        float dy0 = lookAt.y - gameplayCamPos.y;
        float horiz0 = clampf(std::hypot(dx0, dy0), 4.5f, 34.0f);
        float vert0 = clampf(gameplayCamPos.z - lookAt.z, 1.5f, 19.5f);
        currentRadius = std::hypot(horiz0, vert0);
        currentPitch = clampf(std::atan2(vert0, horiz0), 0.10f, 1.15f);
        float fx = -std::sin(yawRad);
        float fy =  std::cos(yawRad);
        float horiz = currentRadius * std::cos(currentPitch);
        float vert  = currentRadius * std::sin(currentPitch);
        camPos = Vec3{
            lookAt.x - fx * horiz,
            lookAt.y - fy * horiz,
            lookAt.z + vert
        };
        fov = std::isfinite(gameplayFov) ? clampf(gameplayFov, 40.0f, 85.0f) : 56.0f;
        hasPose = true;
        haveGameRot = false;
        hasDesired = false;
        pendingYaw = pendingPitch = owedYaw = owedPitch = 0.0f;
        resume();
    }

    void resume() {
        blendingOut = false;
        timeWithoutViewport = 0.0f;
        active = true;
        renderConfirmed = false;
        hasShown = false;
        glideT = -1.0f;
    }

    void disable() {
        release_coop_view();
        active = false;
        blendingOut = false;
        renderConfirmed = false;
        shvi::api()->log("story_probe: coop camera released to gameplay");
    }

    void set_selected(bool enabled) {
        selected = enabled;
        nextAttemptMs = 0;
        if (!enabled) {
            hasPose = false;
            pausedForVehicle = false;
            pausedForPhone = false;
            if (active) disable();
        }
    }

    void update_clone_session(bool hadClones, bool hasClones) {
        if (hadClones == hasClones) return;
        if (hasClones) soloSelected = selected;
        set_selected(supported && !preferOff && (hasClones || soloSelected));
    }

    void update_group(const std::vector<Vec3>& positions) {
        if (positions.empty()) return;
        float minX = positions[0].x, maxX = positions[0].x;
        float minY = positions[0].y, maxY = positions[0].y;
        float minZ = positions[0].z, maxZ = positions[0].z;
        for (std::size_t i = 1; i < positions.size(); ++i) {
            minX = std::min(minX, positions[i].x);
            maxX = std::max(maxX, positions[i].x);
            minY = std::min(minY, positions[i].y);
            maxY = std::max(maxY, positions[i].y);
            minZ = std::min(minZ, positions[i].z);
            maxZ = std::max(maxZ, positions[i].z);
        }
        groupCenter = Vec3{(minX + maxX) * 0.5f, (minY + maxY) * 0.5f, (minZ + maxZ) * 0.5f};
        float maxD2 = 0.0f;
        for (const Vec3& p : positions) {
            maxD2 = std::max(maxD2, dist_sq(groupCenter, p));
        }
        groupSpread = std::sqrt(maxD2);
    }

    // lookActive: the player who owns the game camera is moving their look stick this frame.
    // Only then does the game camera's turn carry over; its own drift (following behind P1,
    // idle nudges) is ignored, which kept the shared camera from stepping on its own.
    void update(const std::vector<Vec3>& positions, float dt,
                bool hasGameplayRot, Vec3 gameplayRotRad, bool lookingBehind, bool lookActive = true) {
        update_group(positions);
        if (solo) {
            solo = soloAim = false;
            userPitchOffset = 0.0f;
            start_glide();
        }
        if (hasGameplayRot && finite(gameplayRotRad) && !lookingBehind) {
            const float gameYaw = wrap_rad(gameplayRotRad.z);
            const float gamePitch = -gameplayRotRad.x - 0.20f;
            if (haveGameRot && !p1LookFrozen && lookActive) {
                const float dYaw = wrap_pi(gameYaw - lastGameYaw);
                const float dPitch = gamePitch - lastGamePitch;
                // A jump of more than ~30 degrees in one frame is the game resetting its camera.
                if (std::fabs(dYaw) < 0.5f) owedYaw += dYaw;
                if (std::fabs(dPitch) < 0.5f) owedPitch += dPitch;
            }
            lastGameYaw = gameYaw;
            lastGamePitch = gamePitch;
            haveGameRot = true;
        }
        if (sharedControl) {
            owedYaw += pendingYaw;
            owedPitch += pendingPitch;
        }
        pendingYaw = pendingPitch = 0.0f;
        take_turn(dt);

        // San Andreas Co-Op style zoom & elevation curve, orbited by the protagonist's camera
        float effSpread = clampf(groupSpread, 0.0f, 24.0f);
        float baseDist   = clampf(5.8f + effSpread * 1.45f, 5.8f, 34.0f);
        float baseHeight = clampf(2.5f + effSpread * 0.72f, 2.5f, 19.5f);
        float targetFov  = clampf(55.0f + effSpread * 0.45f, 55.0f, 68.0f);
        if (indoor) {
            baseDist   = clampf(3.4f + effSpread * 0.8f, 3.4f, 11.0f);
            baseHeight = clampf(1.7f + effSpread * 0.35f, 1.7f, 5.0f);
            targetFov  = clampf(60.0f + effSpread * 0.6f, 60.0f, 72.0f);
        }
        // Closer or farther, but never so close that the team no longer fits.
        if (zoomLevel != 1) {
            const float z = zoom_scale(), keep = effSpread * (indoor ? 0.6f : 1.1f);
            baseDist = std::max(baseDist * z, std::min(baseDist, keep + 2.2f));
            baseHeight = std::max(baseHeight * z, std::min(baseHeight, effSpread * 0.45f + 1.1f));
        }

        float targetRadius = std::hypot(baseDist, baseHeight);
        float basePitch    = std::atan2(baseHeight, baseDist);
        float targetPitch  = clampf(basePitch + userPitchOffset, 0.10f, 1.15f);

        Vec3 desiredLook{groupCenter.x, groupCenter.y, groupCenter.z + 0.65f};
        // Players in different rooms: their middle can be inside a wall. Stay with P1 then.
        anchor = desiredLook;
        if (hasProbe && positions.size() > 1 && finite(positions[0])) {
            const Vec3 lead{positions[0].x, positions[0].y, positions[0].z + 0.65f};
            Vec3 at{};
            if (dist_sq(lead, desiredLook) > 0.25f && line_hit(kRayTeamLine, {}, lead, desiredLook, 1, probeIgnore, at)) {
                anchor = lead;
                if (indoor) {
                    desiredLook = lead;
                    targetRadius = std::min(targetRadius, 4.5f);
                }
            }
        }

        if (dist_sq(lookAt, desiredLook) > 35.0f * 35.0f) {
            lookAt = desiredLook;
            hasDesired = false;
            currentRadius = targetRadius;
            currentPitch = targetPitch;
            fov = targetFov;
        } else {
            float zoomAlpha  = 1.0f - std::exp(-4.5f * dt);
            float pitchAlpha = 1.0f - std::exp(-12.0f * dt);
            follow(desiredLook, 11.0f, dt);
            currentRadius = currentRadius + (targetRadius - currentRadius) * zoomAlpha;
            currentPitch  = currentPitch  + (targetPitch  - currentPitch)  * pitchAlpha;
            fov = fov + (targetFov - fov) * zoomAlpha;
        }

        float fx = -std::sin(yawRad);
        float fy =  std::cos(yawRad);
        float horiz = currentRadius * std::cos(currentPitch);
        float vert  = currentRadius * std::sin(currentPitch);
        camPos = Vec3{
            lookAt.x - fx * horiz,
            lookAt.y - fy * horiz,
            lookAt.z + vert
        };
        pull_in_from_walls(dt);

        publish_view(dt);
    }

    // Keeps the camera on the team's side of walls, ceilings and closed doors. Five lines run from
    // the team to the camera and to points around it (so a wall beside the view counts too), and the
    // camera stops in front of the first thing hit. In at once indoors, back out slowly; outdoors
    // only after a moment, so passing a lamp post does not jolt the view.
    void pull_in_from_walls(float dt) {
        if (!hasProbe) {
            clipDist = -1.0f;
            return;
        }
        const Vec3 d{camPos.x - lookAt.x, camPos.y - lookAt.y, camPos.z - lookAt.z};
        const float full = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (full < 0.4f) return;
        const Vec3 dir{d.x / full, d.y / full, d.z / full};
        const float flat = std::max(0.05f, std::hypot(dir.x, dir.y));
        const Vec3 right{-dir.y / flat, dir.x / flat, 0.0f};
        float want = full;
        std::uint32_t wallRay = kRayCameraWall;
        const auto probe = [&](float side, float lift, int flags, float skip) {
            const std::uint32_t site = wallRay++;
            const Vec3 end{camPos.x + right.x * side + dir.x * 0.3f, camPos.y + right.y * side + dir.y * 0.3f,
                           camPos.z + lift + dir.z * 0.3f};
            Vec3 from = anchor;
            const float ex = end.x - from.x, ey = end.y - from.y, ez = end.z - from.z;
            const float len = std::sqrt(ex * ex + ey * ey + ez * ez);
            if (len < skip + 0.2f) return;
            from = Vec3{from.x + ex / len * skip, from.y + ey / len * skip, from.z + ez / len * skip};
            Vec3 p{};
            if (!line_hit(site, {}, from, end, flags, probeIgnore, p)) return;
            const float along = (p.x - lookAt.x) * dir.x + (p.y - lookAt.y) * dir.y + (p.z - lookAt.z) * dir.z - 0.3f;
            want = std::min(want, std::max(0.45f, along));
        };
        const bool strict = indoor || solo;
        probe(0.0f, 0.0f, 1, 0.0f);   // the building itself, from the team outwards
        if (strict) {
            probe(0.28f, 0.0f, 1, 0.0f);
            probe(-0.28f, 0.0f, 1, 0.0f);
            probe(0.0f, 0.22f, 1, 0.0f);
            probe(0.0f, 0.0f, 16, 0.6f);   // doors and big props; skips the player's own gun
        }
        blockedFor = want < full - 0.05f ? blockedFor + dt : 0.0f;
        if (!strict && blockedFor < 0.35f) want = full;
        if (clipDist < 0.0f) clipDist = strict ? want : full;
        if (want < clipDist) clipDist = strict ? want : clipDist + (want - clipDist) * (1.0f - std::exp(-7.0f * dt));
        else clipDist += (want - clipDist) * (1.0f - std::exp(-2.5f * dt));
        if (clipDist < full) {
            const float k = clipDist / full;
            // Very close: look over the players' heads instead of into their backs.
            const float lift = !solo && clipDist < 2.0f ? (2.0f - clipDist) * 0.16f : 0.0f;
            camPos = Vec3{lookAt.x + d.x * k, lookAt.y + d.y * k, lookAt.z + d.z * k + lift};
            if (!solo && clipDist < 3.0f) fov = std::max(fov, 58.0f + (3.0f - clipDist) * 7.0f);
        }
    }

    void publish_view(float dt) {
        Vec3 forward, right, up, pos = camPos, look = lookAt;
        float f = fov;
        glide(pos, look, f, dt);
        shownPos = pos;
        shownLook = look;
        shownFov = f;
        hasShown = true;
        if (build_cam_basis_3d(pos, look, forward, right, up)) {
            const CoopCameraView view{{{right.x, right.y, right.z, 0.0f},
                                       {forward.x, forward.y, forward.z, 0.0f},
                                       {up.x, up.y, up.z, 0.0f},
                                       {pos.x, pos.y, pos.z, 1.0f}}, f};
            if (shvi::invoke<std::int32_t>(kPublishCoopView, &view, &renderedView) == kCoopViewApplied) {
                if (!renderConfirmed) shvi::api()->log("story_probe: coop gameplay viewport updated");
                renderConfirmed = true;
                timeWithoutViewport = 0.0f;
                return;
            }
        }
        // dt is capped by the script loop; a suspended or stalled frame
        // does not spend the camera's retry window.
        timeWithoutViewport += dt;
        if (timeWithoutViewport >= 1.5f) {
            shvi::api()->log("story_probe: no gameplay viewport accepted the coop view");
            disable();
            set_status("CAM COOP: esperando que vuelva la vista compartida");
        }
    }

    void get_movement_basis(float& fx, float& fy, float& rx, float& ry) const {
        const auto& forward = renderedView.pose[1];
        const float length = std::hypot(forward[0], forward[1]);
        if (length > 0.001f && std::isfinite(length)) {
            fx = forward[0] / length;
            fy = forward[1] / length;
        } else {
            fx = -std::sin(yawRad);
            fy =  std::cos(yawRad);
        }
        rx = fy;
        ry = -fx;
    }
};

// Build exact 3D camera basis from (lookTarget - camPos)
bool build_cam_basis_3d(Vec3 camPos, Vec3 lookTarget, Vec3& outFwd, Vec3& outRight, Vec3& outUp) {
    Vec3 look{lookTarget.x - camPos.x, lookTarget.y - camPos.y, lookTarget.z - camPos.z};
    float len3 = std::sqrt(look.x * look.x + look.y * look.y + look.z * look.z);
    if (len3 < 0.1f) return false;
    outFwd = Vec3{look.x / len3, look.y / len3, look.z / len3};

    float rlen = std::sqrt(outFwd.x * outFwd.x + outFwd.y * outFwd.y);
    if (rlen < 0.001f) return false;
    outRight = Vec3{outFwd.y / rlen, -outFwd.x / rlen, 0.0f};

    outUp = Vec3{
        outRight.y * outFwd.z - outRight.z * outFwd.y,
        outRight.z * outFwd.x - outRight.x * outFwd.z,
        outRight.x * outFwd.y - outRight.y * outFwd.x
    };
    return true;
}

bool get_cam_rot_basis_2d(Vec3 rotRad, float& fx, float& fy, float& rx, float& ry) {
    if (!finite(rotRad)) return false;
    float yaw = rotRad.z;
    fx = -std::sin(yaw);
    fy =  std::cos(yaw);
    rx =  fy;
    ry = -fx;
    return true;
}

void get_screen_2d_basis_from_view(Vec3 camPos, Vec3 lookTarget, Ref player, bool hasForward,
                                   float& fx, float& fy, float& rx, float& ry) {
    if (finite(camPos) && finite(lookTarget)) {
        float dx = lookTarget.x - camPos.x;
        float dy = lookTarget.y - camPos.y;
        float len = std::sqrt(dx * dx + dy * dy);
        if (len > 0.05f) {
            fx = dx / len;
            fy = dy / len;
            rx = fy;
            ry = -fx;
            return;
        }
    }
    if (hasForward) {
        Vec3 fwd = A::GET_ENTITY_FORWARD_VECTOR(player);
        float len = std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y);
        if (finite(fwd) && len > 0.001f) {
            fx = fwd.x / len;
            fy = fwd.y / len;
            rx = fy;
            ry = -fx;
            return;
        }
    }
    fx = 0.0f; fy = 1.0f; rx = 1.0f; ry = 0.0f;
}

bool is_owned_clone(Ref actor, Ref player) {
    return valid(actor) && !same(actor, player) && !same(actor, A::PLAYER_PED_ID()) && A::DOES_ENTITY_EXIST(actor);
}

// Only the serialized script loop touches this queue. World enumeration can
// still return a detached actor, including after a timeout.
enum class Cleanup { Remove, Replace, Reset };
struct Removal {
    explicit Removal(const CloneSlot& c, Cleanup kind, std::uint64_t now)
        : actor(c.actor), persChar(c.persChar), slotId(c.slotId), usesNpcAppearance(c.usesNpcAppearance),
          npcRelationship(c.npcRelationship), npcDefaultRelationship(c.npcDefaultRelationship),
          npcBlockedEvents(c.npcBlockedEvents), wasMoving(c.wasMoving), wasInVeh(c.wasInVeh),
          wasAiming(c.wasAiming), action(kind) { start(now); }

    Ref actor, persChar;
    std::size_t slotId;
    bool usesNpcAppearance;
    std::uint32_t npcRelationship, npcDefaultRelationship;
    bool npcBlockedEvents, wasMoving, wasInVeh, wasAiming;
    std::uint64_t removalDeadlineMs = 0, nextRemovalAttemptMs = 0;
    bool removalFailed = false;
    Cleanup action = Cleanup::Remove;
    std::uint64_t started = 0;
    unsigned attempts = 0, contextMisses = 0, ownerMisses = 0, faults = 0;
    bool prepared = false, claimTried = false, returned = false;
    int mission = -1, owner = -1;
    const char* reason = "queued";

    void start(std::uint64_t now) {
        started = nextRemovalAttemptMs = now;
        mission = owner = -1;
        removalDeadlineMs = now + 5000;
        removalFailed = false;
        attempts = contextMisses = ownerMisses = faults = 0;
        reason = "queued";
    }
};
std::vector<Removal> removals;

bool cleaning(std::size_t slot) {
    return find_active_clone(removals, slot) != removals.end();
}

bool detaching(Ref actor) {
    return std::any_of(removals.begin(), removals.end(),
        [actor](const Removal& r) { return same(actor, r.actor); });
}

struct RemovalSupport {
    bool context, mission, owner, claim, despawn, release;
    bool keep, tasks, secondary, relationship, defaultGroup, blocked, ambient;
};

void log_removal(const Removal& r, const char* event, std::uint64_t now) {
    char line[448];
    std::snprintf(line, sizeof(line),
        "story_probe: cleanup %s P%zu actor=%llX:%llX type=%s action=%s elapsed=%llums attempts=%u "
        "contextMisses=%u ownerMisses=%u dispatchErrors=%u mission=%d owner=%d claimTried=%d vehicle=%d moving=%d aiming=%d last=%s",
        event, r.slotId + 2, r.actor.lo, r.actor.hi,
        r.usesNpcAppearance ? "npc" : valid(r.persChar) ? "persistent" : "clone",
        r.action == Cleanup::Replace ? "replace" : r.action == Cleanup::Reset ? "reset" : "remove",
        now - r.started, r.attempts, r.contextMisses, r.ownerMisses, r.faults, r.mission, r.owner, r.claimTried,
        r.wasInVeh, r.wasMoving, r.wasAiming, r.reason);
    shvi::api()->log(line);
}

bool dispatched() {
    return shvi::api()->native_call_succeeded() != 0;
}

// Compare the original two-cell identity even if a pointer-taking native
// clears its argument. A timeout stops writes, never observation.
bool poll_removal(Removal& r, Ref player, const RemovalSupport& cap, std::uint64_t now) {
    const Ref actor = r.actor;
    const auto ok = [&](const char* failure) {
        if (dispatched()) return true;
        ++r.faults;
        r.reason = failure;
        return false;
    };
    const auto gone = [&] {
        const bool exists = A::DOES_ENTITY_EXIST(actor);
        return ok("existence-query-failed") && !exists;
    };
    const auto released = [&] {
        const bool mission = A::IS_ENTITY_A_MISSION_ENTITY(actor);
        return ok("mission-query-failed") && !mission;
    };
    if (now >= r.removalDeadlineMs) r.removalFailed = true;
    if (!valid(actor)) { r.reason = "invalid-ref"; return false; }
    if (gone()) return true;
    if (!dispatched()) return false;
    const Ref current = A::PLAYER_PED_ID();
    if (!ok("player-query-failed") || !valid(current) || same(actor, player) || same(actor, current)) {
        r.reason = "protected-or-unknown-player";
        return false;
    }
    if (r.returned && cap.mission) {
        if (released()) return true;
        if (!dispatched()) return false;
    }
    if (r.removalFailed || now < r.nextRemovalAttemptMs) return false;
    const bool persistent = valid(r.persChar);
    if (persistent && (!cap.despawn || !A::_IS_PERSISTENT_CHARACTER_VALID(r.persChar) ||
                       !same(A::_GET_PERSCHAR_PED_INDEX(r.persChar), actor))) {
        r.reason = "persistent-unavailable-or-mismatch";
        return false;
    }
    if (r.usesNpcAppearance && (!cap.release || !cap.mission)) {
        r.reason = "return-unavailable";
        return false;
    }
    if (!cap.context || !shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_REQUEST_PED_REMOVAL_CONTEXT"))) {
        ++r.contextMisses;
        r.reason = cap.context ? "waiting-context" : "missing-bridge";
        if (cap.context) ok("context-query-failed");
        return false;
    }
    r.mission = cap.mission ? int(A::IS_ENTITY_A_MISSION_ENTITY(actor)) : -1;
    if (cap.mission && !ok("mission-query-failed")) return false;
    r.owner = cap.owner ? int(A::DOES_ENTITY_BELONG_TO_THIS_SCRIPT(actor)) : -1;
    if (cap.owner && !ok("owner-query-failed")) return false;
    // A non-null mission context can belong to an unrelated script.
    // Do not spend a retry window or mutate that script's mission ped.
    if (!persistent && r.mission == 1 && r.owner != 1) {
        ++r.ownerMisses;
        r.reason = "waiting-mission-owner";
        return false;
    }
    r.nextRemovalAttemptMs = now + 250;
    if (!r.prepared) {
        if (cap.keep) A::SET_PED_KEEP_TASK(actor, false);
        if (cap.keep && !ok("prepare-keep-failed")) return false;
        if (cap.tasks) A::CLEAR_PED_TASKS(actor, false, false);
        if (cap.tasks && !ok("prepare-tasks-failed")) return false;
        if (cap.secondary) A::CLEAR_PED_SECONDARY_TASK(actor);
        if (cap.secondary && !ok("prepare-secondary-failed")) return false;
        if (r.usesNpcAppearance) {
            if (cap.relationship) A::SET_PED_RELATIONSHIP_GROUP_HASH(actor, r.npcRelationship);
            if (cap.relationship && !ok("prepare-relationship-failed")) return false;
            if (cap.defaultGroup) A::SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(actor, r.npcDefaultRelationship);
            if (cap.defaultGroup && !ok("prepare-defaultGroup-failed")) return false;
            if (cap.blocked) A::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(actor, r.npcBlockedEvents);
            if (cap.blocked && !ok("prepare-blocked-failed")) return false;
            if (cap.ambient) A::SET_PED_CAN_PLAY_AMBIENT_ANIMS(actor, true);
            if (cap.ambient && !ok("prepare-ambient-failed")) return false;
        }
        r.prepared = true;
    }
    // A missed context arms extra ticks in the core. Only back off
    // after an actual request, never skip a newly eligible tick.
    ++r.attempts;
    r.nextRemovalAttemptMs = now + (r.attempts == 1 ? 250 : r.attempts == 2 ? 500 : 1000);
    Ref copy = actor;
    if (r.usesNpcAppearance) {
        A::SET_ENTITY_AS_NO_LONGER_NEEDED(shvi_p2u(&copy));
        if (!ok("return-dispatch-failed")) return false;
        r.returned = true;
        r.reason = "return-requested";
        return gone() || (dispatched() && released());
    }
    if (persistent) {
        A::_FORCE_DESPAWN_PERSCHAR(r.persChar);
        if (!ok("despawn-dispatch-failed")) return false;
        r.reason = "despawn-requested";
    } else {
        // Never transfer a mission entity from another script. Only claim
        // a known, non-mission clone once after a direct attempt.
        if (r.attempts > 1 && !r.claimTried && cap.claim && r.mission == 0 && r.owner == 0) {
            r.claimTried = true;
            A::SET_ENTITY_AS_MISSION_ENTITY(actor, true, false);
            if (!ok("claim-dispatch-failed")) return false;
        }
        A::DELETE_PED(shvi_p2u(&copy));
        if (!ok("delete-dispatch-failed")) return false;
        r.reason = valid(copy) ? "delete-ref-kept" : "delete-ref-cleared";
    }
    return gone();
}

// A replacement already has a live successor. Only explicit removal frees
// preferences, and resetting queues a spawn after retiring the old identity.
template<class FreeDevice, class Create>
auto advance_cleanup(std::vector<Removal>::iterator it, Ref player, const RemovalSupport& cap,
                     std::uint64_t now, FreeDevice freeDevice, Create create) {
    const bool failed = it->removalFailed;
    const auto attempts = it->attempts;
    if (poll_removal(*it, player, cap, now)) {
        log_removal(*it, "confirmed", now);
        const auto slot = it->slotId;
        const auto action = it->action;
        const auto next = removals.erase(it);
        if (action == Cleanup::Remove) {
            freeDevice(slot);
            shvi::api()->log("story_probe: clone removal confirmed");
        } else if (action == Cleanup::Reset && !create(slot)) {
            shvi::api()->log("story_probe: reset failed to queue default appearance");
        }
        return next;
    }
    if (it->attempts != attempts) log_removal(*it, "attempt", now);
    if (!failed && it->removalFailed) {
        log_removal(*it, "timeout", now);
        set_status("Actor cleanup timed out - retry in player menu");
    }
    return std::next(it);
}

Ref find_nearest_vehicle(Vec3 pos, float maxDist, bool preferOccupied = false) {
    // preferOccupied: a car with someone at the wheel wins over an empty one up to 3 m nearer,
    // so walking up to a car in traffic jacks it instead of the parked car beside it.
    constexpr float kOccupiedBonus = 3.0f;
    // Size the list from the pool: busy streets hold more than 256 vehicles, and a fixed
    // list missed the car right next to the player.
    const int total = shvi::world_get_all(SHVI_ENTITY_VEHICLE, nullptr, 0);
    std::vector<Ref> vehs(static_cast<std::size_t>(std::clamp(total, 0, 4096)) + 32);
    int n = shvi::world_get_all(SHVI_ENTITY_VEHICLE, vehs.data(), static_cast<int>(vehs.size()));
    Ref best{};
    float bestScore = maxDist;
    for (int i = 0; i < n && i < static_cast<int>(vehs.size()); ++i) {
        if (!valid(vehs[i]) || !A::DOES_ENTITY_EXIST(vehs[i])) continue;
        Vec3 vp = A::GET_ENTITY_COORDS(vehs[i], true);
        if (!finite(vp)) continue;
        const float d2 = dist_sq(pos, vp);
        if (d2 > maxDist * maxDist) continue;
        float score = std::sqrt(d2);
        if (preferOccupied && valid(A::GET_PED_IN_VEHICLE_SEAT(vehs[i], -1)))   // driver seat
            score -= kOccupiedBonus;
        if (score < bestScore) {
            bestScore = score;
            best = vehs[i];
        }
    }
    return best;
}

template <typename CanUse>
Ref find_nearest_skin_source(Vec3 pos, float maxDist, const CanUse& canUse) {
    const auto count = shvi::world_get_all(SHVI_ENTITY_PED, nullptr, 0);
    if (count <= 0) return {};
    std::vector<Ref> peds(static_cast<std::size_t>(count) + 16);
    const int read = shvi::world_get_all(SHVI_ENTITY_PED, peds.data(), static_cast<int>(peds.size()));
    Ref best{};
    float bestD2 = maxDist * maxDist;
    for (int i = 0; i < read && i < static_cast<int>(peds.size()); ++i) {
        const Ref ped = peds[i];
        if (!canUse(ped)) continue;
        const Vec3 position = A::GET_ENTITY_COORDS(ped, true);
        if (!finite(position)) continue;
        const float distance = dist_sq(pos, position);
        if (distance < bestD2) {
            bestD2 = distance;
            best = ped;
        }
    }
    return best;
}

struct PendingSpawn {
    std::unique_ptr<trainer::Trainer> sample;
    std::uint64_t startMs = 0;
    std::uint64_t waitingSinceMs = 0;
    std::size_t slotId = 0;
    int retriesLeft = 3;
    bool slowReported = false;

    coop_menu::SlotState state() const {
        if (sample && sample->SpawnPinLost()) return coop_menu::SlotState::Untracked;
        if (sample && (sample->SpawnUncertain() || slowReported)) return coop_menu::SlotState::Waiting;
        return coop_menu::SlotState::Creating;
    }
    bool queueRetry() {
        if (!endedWithoutActor() || retriesLeft <= 0) return false;
        sample.reset();
        --retriesLeft;
        waitingSinceMs = 0;
        slowReported = false;
        return true;
    }
    bool endedWithoutActor() const {
        return sample && !sample->SpawnUncertain() && !sample->SpawnPending() &&
               !valid(sample->ConfirmedSpawn());
    }
};

auto next_spawn(std::vector<PendingSpawn>& queue) {
    // An uncertain or slow request still owns its slot. Other slots can
    // proceed independently because each accepts only its own task result.
    for (auto& spawn : queue) {
        if (spawn.sample && spawn.state() == coop_menu::SlotState::Creating) return queue.end();
    }
    return std::find_if(queue.begin(), queue.end(), [](const PendingSpawn& spawn) { return !spawn.sample; });
}

Vec3 spot_near_player(Ref player, bool hasForward, int cloneIdx);

// Place each clone in formation in the creation request. Teleporting a newly
// confirmed actor from the script tick can block the game thread on VODKA.
trainer::Trainer::ScriptCall clone_creation(std::size_t slot, trainer::Trainer::ScriptCall call,
                                            std::uint64_t modelOverride = 0,
                                            std::optional<Vec3> fixedPos = std::nullopt) {
    return [slot, call, modelOverride, fixedPos](std::uint32_t program, std::uint32_t offset, const std::uint64_t* args,
                        std::uint32_t count, std::uint64_t* result, std::uint32_t results) -> int {
        // Only the pinned trainer's CreatePed wrapper has this argument layout.
        if (program != 0x48391B87u || offset != 0x18247u)
            return call(program, offset, args, count, result, results);
        std::array<std::uint64_t, 13> request{};
        if (!args || count != request.size() || slot >= kMaxClones) return SHVI_E_INVALID_ARG;
        // Re-read P1 on every refused attempt rather than retaining a stale reference.
        const Ref player = A::PLAYER_PED_ID();
        if (!dispatched() || !valid(player)) return SHVI_E_NOT_READY;
        const Vec3 target = (fixedPos && finite(*fixedPos)) ? *fixedPos : spot_near_player(player, true, static_cast<int>(slot));
        if (!finite(target)) return SHVI_E_NOT_READY;
        std::copy_n(args, count, request.begin());
        if (modelOverride != 0) request[0] = modelOverride;
        request[1] = shvi_f2u(target.x) | (shvi_f2u(target.y) << 32);
        request[2] = shvi_f2u(target.z);
        return call(program, offset, request.data(), count, result, results);
    };
}

// A creation request is held with a strong pin. Dropping the request without giving the pin back left it in
// the game's table for good, and the game stops itself when it unloads the world and finds it there
// (00:20:49, seven swaps in a second; every session that ended this way had lost one). Whoever drops the
// request now gives it back.
struct HeldPin {
    std::uint64_t pin = 0;
    std::function<int(std::uint64_t)> release;
    ~HeldPin() {
        if (!pin) return;
        const int rc = release(pin);
        if (const auto* api = shvi::api())
            api->log(rc == SHVI_OK ? "story_probe: dropped request given back" : "story_probe: dropped request could not be given back");
    }
};

void hold_pins(trainer::Trainer& sample, trainer::Trainer::PinFn pin, trainer::Trainer::UnpinFn unpin) {
    const auto held = std::make_shared<HeldPin>();
    held->release = unpin;
    sample.SetPin([held, pin](std::uint64_t object, std::uint64_t* out) {
                      const int rc = pin(object, out);
                      if (rc == SHVI_OK && out) held->pin = *out;
                      return rc;
                  },
                  [held, unpin](std::uint64_t id) {
                      if (held->pin == id) held->pin = 0;
                      return unpin(id);
                  });
}

// The pause menu and its map. The mod keeps being called there (about every second frame), and used to go
// on as if the game were running: sticks and triggers meant for the map aimed, steered and switched game
// controls off on every other frame. The game's own clock stands still while it is paused.
struct PauseWatch {
    int timer = -1;
    std::uint64_t movedMs = 0;
    bool paused = false;
    bool update(int now, std::uint64_t ms) {
        if (now != timer || !movedMs) {
            timer = now;
            movedMs = ms;
            paused = false;
        } else if (ms - movedMs >= 120) {
            paused = true;
        }
        return paused;
    }
};

bool start_spawn(std::unique_ptr<trainer::Trainer>& sample, Ref player, std::size_t slot, const char* tag,
                 std::uint64_t modelOverride = 0, std::optional<Vec3> fixedPos = std::nullopt) {
    const auto* api = shvi::api();
    if (!SHVI_API_HAS(api, script_object_unpin) || !api->script_object_pin || !api->script_object_unpin) {
        api->log("story_probe: clone creation requires ScriptHook VI task pins");
        return false;
    }
    sample = std::make_unique<trainer::Trainer>();
    sample->SetScriptCall([] { return SHVI_API_HAS(shvi::api(), script_function_call); },
                          clone_creation(slot, shvi::script_function_call, modelOverride, fixedPos));
    hold_pins(*sample, [](std::uint64_t obj, std::uint64_t* pin) { return shvi::script_object_pin(obj, pin); },
              [](std::uint64_t pin) { return shvi::script_object_unpin(pin); });
    sample->settings.requireSpawnTaskResult = true;
    sample->settings.showStatus = false;
    sample->Refresh();
    sample->Tick();
    auto feat = sample->Find("spawn.clone");
    if (!feat || !sample->Activate(*feat)) {
        api->log("story_probe: spawn.clone unavailable");
        sample.reset();
        return false;
    }
    log_pos(tag, A::GET_ENTITY_COORDS(player, true));
    return true;
}

constexpr std::uint32_t kPersCharPlayerJason = 0x072B3FF4u;
constexpr std::uint32_t kPersCharPlayerLucia = 0xD058819Fu;
constexpr std::uint32_t kPersCharStoryLucia  = 0x2FE5AF54u;
constexpr std::uint64_t kModelPlayerLucia    = 0x6B13B6B43F959856ull; // player_story000_00 (Lucia)
constexpr std::uint64_t kModelPlayerJason    = 0xFBF1DAE41545B75Dull; // player_story000_01 (Jason)
constexpr std::uint64_t kPersCharSpawnTimeoutMs = 3000;

struct StorySkinDef {
    std::uint32_t hash;
    const char* name;
    std::uint64_t fallbackModel;
};

constexpr StorySkinDef kStorySkins[] = {
    {kPersCharPlayerJason, "Jason",          kModelPlayerJason},
    {kPersCharPlayerLucia, "Lucia",          kModelPlayerLucia},
    {kPersCharStoryLucia,  "Lucia (Story)",  kModelPlayerLucia},
    {0x89F3B0F2u,          "Chester",        0x979140B54D3C357Bull},
    {0xBF1039AFu,          "Shanese",        0xE4D48E328CA57B92ull},
    {0xE71C90BBu,          "Vicki",          0x63073D1EE4A0783Aull},
    {0x01D27A98u,          "Wyman",          0x76596606902DA9B0ull},
    {0x0C5B75FBu,          "Nate",           0x51BB15FE764813B4ull},
    {0x025ABBB7u,          "Lori",           0x02DF496E0482EB58ull},
    {0x3A0E525Du,          "Marv",           0x514AC8CD0E5A255Bull},
    {0x0F8E1A9Bu,          "Jojo",           0ull},
    {0x05CB9F45u,          "Glasses",        0ull},
    {0x03114189u,          "Cop",            0ull},
    {0x0DAA44C8u,          "Security Guard", 0ull},
    {0x0ABDACB9u,          "Bouncer",        0ull},
    {0x0C5999DFu,          "Bartender",      0ull},
    {0x032E1164u,          "Club Dancer",    0ull},
};

bool is_bare_ambient_body_model(std::uint64_t modelKey) {
    return modelKey == 0x64C136F030398043ull || // ambient_malebody
           modelKey == 0xC9888B65009B33B7ull || // ambient_femalebody
           modelKey == 0xCE84EA910DEF056Bull || // ambient_femalebb
           modelKey == 0x358D8C4361A025E3ull;   // ambient_malexxl
}

bool is_protagonist_character_hash(std::uint32_t hash) {
    return hash == kPersCharPlayerJason || hash == kPersCharPlayerLucia;
}

const char* default_character_name_for_model(std::uint64_t modelKey) {
    if (modelKey == kModelPlayerLucia) return "Lucia";
    if (modelKey == kModelPlayerJason) return "Jason";
    return "Default";
}

const StorySkinDef* find_story_skin_def(std::uint32_t hash) {
    for (const auto& def : kStorySkins) {
        if (def.hash == hash) return &def;
    }
    return nullptr;
}

enum class CharacterSwapMode { PersChar, ModelSpawn };

struct CharacterSwapPlan {
    CharacterSwapMode mode = CharacterSwapMode::ModelSpawn;
    std::uint64_t modelKey = 0;
    std::uint64_t fallbackModelKey = 0;
    Ref persChar{};
};

// Choose how to swap a clone's character:
// - Default (0) and protagonists (Jason/Lucia) spawn an independent ped via their 64-bit ModelKey
//   so they work at any story point without stealing a mission persistent character.
// - Story NPCs try async _FORCE_SPAWN_PERSCHAR first (preserving full story outfits) and fall back
//   to spawning their resolved non-bare 64-bit ModelKey if perschar is busy, unregistered, or times out.
std::optional<CharacterSwapPlan> plan_character_swap(std::uint32_t hash, std::uint64_t protagonistModel,
                                                     bool hasPersChar, bool hasDespawnPers,
                                                     Ref persChar, bool persCharBusy,
                                                     std::uint64_t validModelKey) {
    if (hash == 0u) {
        if (protagonistModel == 0) return std::nullopt;
        return CharacterSwapPlan{CharacterSwapMode::ModelSpawn, protagonistModel, 0, {}};
    }
    const bool usableModel = validModelKey != 0 && !is_bare_ambient_body_model(validModelKey);
    const bool usablePers = hasPersChar && hasDespawnPers && valid(persChar) && !persCharBusy;
    if (is_protagonist_character_hash(hash)) {
        if (usableModel) return CharacterSwapPlan{CharacterSwapMode::ModelSpawn, validModelKey, 0, {}};
        if (usablePers) return CharacterSwapPlan{CharacterSwapMode::PersChar, 0, 0, persChar};
        return std::nullopt;
    }
    if (usablePers) {
        return CharacterSwapPlan{CharacterSwapMode::PersChar, 0, usableModel ? validModelKey : 0, persChar};
    }
    if (usableModel) {
        return CharacterSwapPlan{CharacterSwapMode::ModelSpawn, validModelKey, 0, {}};
    }
    return std::nullopt;
}

struct PendingCharacterSwap {
    std::size_t slotId = 0;
    Ref recipient{};
    std::uint32_t persCharHash = 0;
    Ref persChar{};
    std::uint64_t modelKey = 0;
    std::uint64_t fallbackModelKey = 0;
    std::string name;
    CharacterSwapMode mode = CharacterSwapMode::ModelSpawn;
    bool persCharForced = false;
    std::uint64_t startedAtMs = 0;
    std::uint64_t deadlineMs = 0;
    std::uint64_t waitingSinceMs = 0;
    Vec3 spawnPos{};
    bool hasSpawnPos = false;
    std::unique_ptr<trainer::Trainer> sample;
    int retriesLeft = 3;
    bool slowReported = false;

    bool endedWithoutActor() const {
        return sample && !sample->SpawnUncertain() && !sample->SpawnPending() &&
               !valid(sample->ConfirmedSpawn());
    }
    bool queueRetry() {
        if (!endedWithoutActor() || retriesLeft <= 0) return false;
        sample.reset();
        --retriesLeft;
        waitingSinceMs = 0;
        slowReported = false;
        return true;
    }
};

float normalize_stick(std::int16_t raw, std::int16_t deadzone) {
    float v = static_cast<float>(raw);
    float dz = static_cast<float>(deadzone);
    if (std::fabs(v) <= dz) return 0.0f;
    float sign = v > 0.0f ? 1.0f : -1.0f;
    float norm = (std::fabs(v) - dz) / (32767.0f - dz);
    return clampf(norm, 0.0f, 1.0f) * sign;
}

float normalize_u16_axis(std::uint32_t raw, float deadzone) {
    float v = (static_cast<float>(raw) - 32767.5f) / 32767.5f;
    if (std::fabs(v) <= deadzone) return 0.0f;
    float sign = v > 0.0f ? 1.0f : -1.0f;
    float norm = (std::fabs(v) - deadzone) / (1.0f - deadzone);
    return clampf(norm, 0.0f, 1.0f) * sign;
}

bool device_in_use(const std::vector<CloneSlot>& clones, InputDevice dev, int ignoreIdx = -1) {
    if (dev == InputDevice::None) return false;
    for (int i = 0; i < static_cast<int>(clones.size()); ++i) {
        if (i != ignoreIdx && clones[i].device == dev) return true;
    }
    return false;
}

bool is_device_available(InputDevice dev, const bool padConnected[4], const WinMmPadInfo winmm[kMaxWinMmPads]) {
    switch (dev) {
        case InputDevice::Pad0: return padConnected[0];
        case InputDevice::Pad1: return padConnected[1];
        case InputDevice::Pad2: return padConnected[2];
        case InputDevice::Pad3: return padConnected[3];
        case InputDevice::Joy0: return winmm[0].connected;
        case InputDevice::Joy1: return winmm[1].connected;
        case InputDevice::Joy2: return winmm[2].connected;
        case InputDevice::Joy3: return winmm[3].connected;
        case InputDevice::Keyboard:
        case InputDevice::None: return true;
        default: return false;
    }
}

InputDevice pick_default_device(const std::vector<CloneSlot>& clones, const bool padConnected[4],
                                const WinMmPadInfo winmm[kMaxWinMmPads], InputDevice primary,
                                const std::array<ClonePreferences, kMaxClones>& preferences) {
    constexpr InputDevice kPriority[] = {
        InputDevice::Pad0, InputDevice::Pad1, InputDevice::Pad2, InputDevice::Pad3,
        InputDevice::Joy0, InputDevice::Joy1, InputDevice::Joy2, InputDevice::Joy3,
        InputDevice::Keyboard
    };
    for (InputDevice dev : kPriority) {
        const bool reserved = std::any_of(preferences.begin(), preferences.end(), [dev](const ClonePreferences& preference) {
            return !preference.autoAssignDevice && preference.device == dev;
        });
        if (dev != primary && !reserved && is_device_available(dev, padConnected, winmm) && !device_in_use(clones, dev)) {
            return dev;
        }
    }
    return InputDevice::None;
}

bool can_assign_device(std::size_t slot, InputDevice device, const std::vector<CloneSlot>& clones,
                       const std::array<ClonePreferences, kMaxClones>& preferences,
                       const bool padConnected[4], const WinMmPadInfo winmm[kMaxWinMmPads], InputDevice primary) {
    if (device == InputDevice::None) return true;
    if (device == primary || !is_device_available(device, padConnected, winmm)) return false;
    for (std::size_t other = 0; other < preferences.size(); ++other) {
        if (other == slot) continue;
        const auto actor = find_active_clone(clones, other);
        if ((actor != clones.end() && actor->device == device) ||
            (!preferences[other].autoAssignDevice && preferences[other].device == device)) return false;
    }
    return true;
}

template<class CanAssign>
InputDevice cycle_device_for_clone(const CloneSlot& clone, CanAssign canAssign) {
    constexpr InputDevice kOrder[] = {
        InputDevice::Pad0, InputDevice::Pad1, InputDevice::Pad2, InputDevice::Pad3,
        InputDevice::Joy0, InputDevice::Joy1, InputDevice::Joy2, InputDevice::Joy3,
        InputDevice::Keyboard, InputDevice::None
    };
    constexpr int kCount = static_cast<int>(sizeof(kOrder) / sizeof(kOrder[0]));
    int cur = 0;
    for (int i = 0; i < kCount; ++i) {
        if (kOrder[i] == clone.device) { cur = i; break; }
    }
    for (int step = 1; step <= kCount; ++step) {
        InputDevice cand = kOrder[(cur + step) % kCount];
        if (canAssign(clone.slotId, cand)) return cand;
    }
    return clone.device;
}

struct CloneKeyboardEdges {
    bool qHeld = false, eHeld = false;

    template<class Down>
    CloneInput sample(Down down) {
        // Track physical presses even across aim, shortcut and menu transitions.
        const bool q = down('Q'), e = down('E');
        const bool previous = q && !qHeld, next = e && !eHeld;
        qHeld = q;
        eHeld = e;
        CloneInput in{};
        if (down(kVkCtrl)) return in;
        in.aim = down(kVkRButton) || down(kVkC);
        if (in.aim) in.manualSwitchDir = next ? 1 : previous ? -1 : 0;
        else in.interactPressed = next;
        return in;
    }
};

bool clone_break_free_requested(CloneInput& in, bool underAttack, bool nearby) {
    // Aiming E can escape a grab, but proximity alone must not consume a switch.
    if (underAttack && in.manualSwitchDir == 1) {
        in.manualSwitchDir = 0;
        return true;
    }
    return (underAttack && in.jumpPressed) || (in.interactPressed && (underAttack || nearby));
}

CloneInput read_device_input(InputDevice dev, const XInputState padStates[4], const bool padConnected[4],
                             const WinMmPadInfo winmm[kMaxWinMmPads],
                             bool prevJump[static_cast<int>(InputDevice::Count)],
                             bool prevVehToggle[static_cast<int>(InputDevice::Count)],
                             bool prevWeaponCycle[static_cast<int>(InputDevice::Count)],
                             bool prevInteract[static_cast<int>(InputDevice::Count)] = nullptr,
                             CloneInput keyboard = {}) {
    CloneInput in{};
    int dIdx = static_cast<int>(dev);
    bool jumpDown = false;
    bool vehDown = false;
    bool wpnDown = false;
    bool interactDown = false;
    bool l3Down = false, r3Down = false;

    if (dev == InputDevice::Keyboard) {
        bool w = key_down(kVkW);
        bool s = key_down(kVkS);
        bool a = key_down(kVkA);
        bool d = key_down(kVkD);
        bool sp = key_down(kVkSpace);
        bool sh = key_down(kVkLShift);
        bool al = key_down(kVkLAlt);
        bool ctrl = key_down(kVkCtrl);
        in.moveFwd    = (w ? 1.0f : 0.0f) - (s ? 1.0f : 0.0f);
        in.moveRight  = (d ? 1.0f : 0.0f) - (a ? 1.0f : 0.0f);
        in.throttle   = w ? 1.0f : 0.0f;
        in.brake      = s ? 1.0f : 0.0f;
        in.steer      = in.moveRight;
        in.walk       = al;
        in.sprint     = sh;
        in.aim        = keyboard.aim;
        in.manualSwitchDir = keyboard.manualSwitchDir;
        in.fire       = !ctrl && (key_down(kVkLButton) || key_down(kVkG));
        in.accel      = w;
        in.reverse    = s;
        in.steerLeft  = a;
        in.steerRight = d;
        in.handbrake  = sp;
        in.boost      = sh;
        jumpDown      = sp;
        vehDown       = !ctrl && key_down(kVkF);
        wpnDown       = !ctrl && key_down(kVkTab);
        in.l1Held     = wpnDown;
        in.r1Held     = !ctrl && key_down('Q');   // cover
        in.hornHeld   = !ctrl && key_down('H');
        in.dpadUp     = !ctrl && key_down('T');   // ping
        in.dpadDown   = !ctrl && key_down('K');   // ammo
        in.dpadLeft   = !ctrl && key_down('J');   // catch up
        in.dpadRight  = !ctrl && key_down('L');   // driving: next weapon
    } else if (dev == InputDevice::Pad0 || dev == InputDevice::Pad1 ||
               dev == InputDevice::Pad2 || dev == InputDevice::Pad3) {
        const int slot = dev == InputDevice::Pad0 ? 0 : dIdx - 1;
        if (padConnected[slot]) {
            const auto& gp = padStates[slot].Gamepad;
            float lx = normalize_stick(gp.sThumbLX, kXInputLeftDeadzone);
            float ly = normalize_stick(gp.sThumbLY, kXInputLeftDeadzone);
            float rx = normalize_stick(gp.sThumbRX, kXInputRightDeadzone);
            float ry = normalize_stick(gp.sThumbRY, kXInputRightDeadzone);
            in.moveRight  = lx;
            in.moveFwd    = ly;
            in.aimRight   = rx;
            in.aimUp      = ry;
            in.throttle   = static_cast<float>(gp.bRightTrigger) / 255.0f;
            in.brake      = static_cast<float>(gp.bLeftTrigger) / 255.0f;
            in.steer      = lx;
            in.sprint     = (gp.wButtons & kXInputA) != 0;   // L3 is crouch
            l3Down        = (gp.wButtons & kXInputLeftThumb) != 0;
            r3Down        = (gp.wButtons & kXInputRightThumb) != 0;
            in.aim        = gp.bLeftTrigger > 80;
            in.fire       = gp.bRightTrigger > 120;
            in.accel      = gp.bRightTrigger > kXInputTriggerThresh;
            in.reverse    = gp.bLeftTrigger > kXInputTriggerThresh;
            in.steerLeft  = lx < -0.25f;
            in.steerRight = lx > 0.25f;
            in.handbrake  = (gp.wButtons & (kXInputA | kXInputRightShoulder)) != 0;
            in.boost      = gp.bRightTrigger > 225 && !in.handbrake;
            jumpDown      = (gp.wButtons & kXInputX) != 0;
            vehDown       = (gp.wButtons & kXInputY) != 0;
            wpnDown       = (gp.wButtons & kXInputLeftShoulder) != 0;
            interactDown  = (gp.wButtons & kXInputB) != 0;
            in.l1Held     = wpnDown;
            in.r1Held     = (gp.wButtons & kXInputRightShoulder) != 0;
            in.startHeld  = (gp.wButtons & 0x0010) != 0;   // XINPUT_GAMEPAD_START
            in.backHeld   = (gp.wButtons & 0x0020) != 0;   // XINPUT_GAMEPAD_BACK
            in.dpadLeft   = (gp.wButtons & kXInputDpadLeft) != 0;
            in.dpadRight  = (gp.wButtons & kXInputDpadRight) != 0;
            in.dpadUp     = (gp.wButtons & kXInputDpadUp) != 0;
            in.dpadDown   = (gp.wButtons & kXInputDpadDown) != 0;
        }
    } else if (dev == InputDevice::Joy0 || dev == InputDevice::Joy1 ||
               dev == InputDevice::Joy2 || dev == InputDevice::Joy3) {
        int j = dIdx - static_cast<int>(InputDevice::Joy0);
        if (winmm[j].connected) {
            const auto& ji = winmm[j].state;
            float lx = normalize_u16_axis(ji.dwXpos, 0.22f);
            float ly = -normalize_u16_axis(ji.dwYpos, 0.22f);
            float rx = normalize_u16_axis(ji.dwZpos, 0.22f);
            float ry = -normalize_u16_axis(ji.dwRpos, 0.22f);
            std::uint32_t b = ji.dwButtons;
            // Sony DS4/DualSense HID mapping: bit0=Square, bit1=Cross, bit3=Triangle, bit4=L1, bit5=R1, bit6=L2, bit7=R2, bit10=L3
            in.moveRight  = lx;
            in.moveFwd    = ly;
            in.aimRight   = rx;
            in.aimUp      = ry;
            in.throttle   = (b & (1u << 7)) ? 1.0f : 0.0f;
            in.brake      = (b & (1u << 6)) ? 1.0f : 0.0f;
            in.steer      = lx;
            in.sprint     = (b & (1u << 1)) != 0;   // L3 is crouch
            l3Down        = (b & (1u << 10)) != 0;
            r3Down        = (b & (1u << 11)) != 0;
            in.aim        = (b & (1u << 6)) != 0;
            in.fire       = (b & (1u << 7)) != 0;
            in.accel      = (b & (1u << 7)) != 0;
            in.reverse    = (b & (1u << 6)) != 0;
            in.steerLeft  = lx < -0.25f;
            in.steerRight = lx > 0.25f;
            in.handbrake  = (b & ((1u << 1) | (1u << 5))) != 0;
            in.boost      = in.accel && !in.handbrake;
            jumpDown      = (b & 1u) != 0;
            vehDown       = (b & (1u << 3)) != 0;
            wpnDown       = (b & (1u << 4)) != 0;
            interactDown  = (b & (1u << 2)) != 0;
            in.l1Held     = wpnDown;
            in.r1Held     = (b & (1u << 5)) != 0;
            in.startHeld  = (b & (1u << 9)) != 0;   // Options
            in.backHeld   = (b & (1u << 8)) != 0;   // Share / Create
            in.dpadRight  = ji.dwPOV >= 4500 && ji.dwPOV <= 13500;
            in.dpadLeft   = ji.dwPOV >= 22500 && ji.dwPOV <= 31500;
            in.dpadUp     = ji.dwPOV == 0;
            in.dpadDown   = ji.dwPOV == 18000;
        }
    }

    static StickClicks clicks[static_cast<int>(InputDevice::Count)];
    clicks[dIdx].update(l3Down, r3Down, in.crouchPressed, in.freeAimPressed);
    if (l3Down && !clicks[dIdx].chord) in.hornHeld = true;
    in.jumpPressed        = jumpDown && !prevJump[dIdx];
    in.xHeld              = dev != InputDevice::Keyboard && jumpDown;
    in.vehTogglePressed   = vehDown && !prevVehToggle[dIdx];
    in.weaponCyclePressed = wpnDown && !prevWeaponCycle[dIdx];
    if (dev == InputDevice::Keyboard) {
        in.interactPressed = keyboard.interactPressed;
    } else if (prevInteract) {
        in.interactPressed = interactDown && !prevInteract[dIdx];
        prevInteract[dIdx] = interactDown;
    } else {
        in.interactPressed = interactDown;
    }
    prevJump[dIdx]        = jumpDown;
    prevVehToggle[dIdx]   = vehDown;
    prevWeaponCycle[dIdx] = wpnDown;
    return in;
}

std::uint32_t joaat(const char* s) {
    std::uint32_t h = 0;
    while (s && *s) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        h += static_cast<std::uint8_t>(c);
        h += (h << 10);
        h ^= (h >> 6);
    }
    h += (h << 3);
    h ^= (h >> 11);
    h += (h << 15);
    return h;
}

struct CloneWeaponEntry {
    std::uint32_t hash;
    const char* name;
};

// Verified GTA VI WEAPONSPEC_*_DEFAULT hashes from nativedb/db/1794606036/names/weapons.tsv
constexpr CloneWeaponEntry kKnownCloneWeapons[] = {
    {0x5875B5DCu, "Klose K17 (Pistol)"},
    {0x362C337Eu, "Girardi ES9 (Pistol)"},
    {0x63701876u, "Duke 1922 (Pistol)"},
    {0x29EB8AE0u, "Kalinga .50 (Pistol)"},
    {0xA0F6D6A7u, "Nipper .38 (Pistol)"},
    {0x63900E61u, "Mustang .357 (Revolver)"},
    {0x9B877501u, "Vom Feuer VF5 (SMG)"},
    {0x78F78BADu, "AdB PD-90 (SMG)"},
    {0x241C85A2u, "Wortham W-10 (Micro SMG)"},
    {0xF238661Cu, "Moreland 850 (Shotgun)"},
    {0xA4C51AAEu, "Super400 (Combat Shotgun)"},
    {0x62315124u, "KVGA-12 (Auto Shotgun)"},
    {0x298D4E30u, "Duke 556 (Carbine)"},
    {0x5DD5E66Du, "Kozlov KZ-59 (Assault Rifle)"},
    {0xD20C3144u, "AdB FRA (Battle Rifle)"},
    {0xD1882243u, "AdB M350 (LMG)"},
    {0x13A8DC79u, "Laird 350 (Sniper)"},
    {0xED6E6008u, "Machete"},
};

// Verified GTA VI script-used armed loadouts from nativedb/db/1794606036/names/loadouts.tsv
struct CloneLoadoutEntry {
    std::uint32_t loadoutHash;
    std::uint32_t fallbackWeaponHash;
    const char* name;
};

constexpr CloneLoadoutEntry kCloneLoadouts[] = {
    {0x0541F4BDu, 0x298D4E30u, "Jason Loadout (Rifle + Pistol)"}, // LO_BIL_FINAL_JASON
    {0xC9EF4BC7u, 0x5875B5DCu, "Suppressed Pistol (Jason)"},       // LO_AIR_FINAL_JASON_PISTOL_SUPPRESSED
    {0x80F1D872u, 0x362C337Eu, "Pistol (Paradox)"},                // LO_AG_TSS_PARADOX_PISTOL
    {0xA0C88F2Du, 0x63900E61u, "Magnum Revolver"},                 // LO_AIR_FINAL_KORDELL_MAGNUM
    {0xC0F8999Au, 0x9B877501u, "SMG (Domini)"},                    // LO_AG_TSS_DOMINI_SMG
    {0x301C9F50u, 0xA4C51AAEu, "Combat Shotgun"},                  // LO_AG_TSS_COMBAT_SHOTGUN
    {0x652D94E1u, 0xF238661Cu, "SWAT Shotgun"},                    // LO_BAN_FINAL_SWAT_SHOTGUN
    {0x93FDDD81u, 0x298D4E30u, "SWAT Rifle"},                      // LO_BAN_FINAL_SWAT_RIFLE
    {0xB3D00361u, 0x5DD5E66Du, "Assault Rifle (Lucia)"},           // LO_AIR_FINAL_LUCIA_RIFLE
    {0x2D58B65Eu, 0xD1882243u, "Heavy Weapon (Kordell)"},          // LO_AIR_FINAL_KORDELL_HEAVY
    {0x859497C4u, 0xED6E6008u, "Machete (Melee)"},                 // LO_AG_TSS_MACHETE
};

coop_shortcuts::Buttons shortcut_buttons(std::uint16_t b) {
    return {(b & kXInputLeftShoulder) != 0, (b & kXInputRightShoulder) != 0,
            (b & kXInputLeftThumb) != 0, (b & kXInputRightThumb) != 0,
            (b & kXInputDpadLeft) != 0, (b & kXInputDpadDown) != 0,
            (b & kXInputDpadRight) != 0, (b & kXInputB) != 0, (b & kXInputA) != 0};
}

coop_shortcuts::Buttons shortcut_buttons(const JoyInfoEx& ji) {
    const auto b = ji.dwButtons;
    const auto pov = ji.dwPOV;
    const bool povActive = pov != 0xFFFFu && pov != 65535u;
    return {(b & (1u << 4)) != 0, (b & (1u << 5)) != 0,
            (b & (1u << 10)) != 0, (b & (1u << 11)) != 0,
            povActive && pov >= 22500 && pov <= 31500, povActive && pov >= 13500 && pov <= 22500,
            povActive && pov >= 4500 && pov <= 13500, (b & (1u << 2)) != 0, (b & (1u << 1)) != 0};
}

struct GamepadMenuEvents {
    bool toggleMenu = false;
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool select = false;
    bool back = false;
};

struct GamepadMenuPoller {
    bool prevToggle = false;
    bool prevUp = false;
    bool prevDown = false;
    bool prevLeft = false;
    bool prevRight = false;
    bool prevSelect = false;
    bool prevBack = false;
    std::uint64_t upRepeatAt = 0;
    std::uint64_t downRepeatAt = 0;

    void reset_edges() {
        prevToggle = prevUp = prevDown = prevLeft = prevRight = prevSelect = prevBack = true;
        upRepeatAt = downRepeatAt = 0;
    }

    GamepadMenuEvents poll(const XInputState padStates[4], const bool padConnected[4],
                           const WinMmPadInfo winmm[kMaxWinMmPads], std::uint64_t now,
                           bool dpadOnlyNav = false, coop_shortcuts::Menu shortcut = coop_shortcuts::Menu::RbLeft) {
        bool toggle = false, up = false, down = false, left = false, right = false, select = false, back = false;
        for (int s = 0; s < 4; ++s) {
            if (!padConnected[s]) continue;
            const auto& gp = padStates[s].Gamepad;
            const std::uint16_t b = gp.wButtons;
            const float lx = normalize_stick(gp.sThumbLX, kXInputLeftDeadzone);
            const float ly = normalize_stick(gp.sThumbLY, kXInputLeftDeadzone);
            // Open/close the Co-op menu with the chosen shortcut (never touches Share/Back/Map)
            toggle |= shortcut_buttons(b).menu(shortcut);
            up     |= ((b & kXInputDpadUp) != 0) || (!dpadOnlyNav && ly > 0.55f);
            down   |= ((b & kXInputDpadDown) != 0) || (!dpadOnlyNav && ly < -0.55f);
            left   |= ((b & kXInputDpadLeft) != 0) || ((b & kXInputLeftShoulder) != 0) || (!dpadOnlyNav && lx < -0.55f);
            right  |= ((b & kXInputDpadRight) != 0) || ((b & kXInputRightShoulder) != 0) || (!dpadOnlyNav && lx > 0.55f);
            select |= (b & kXInputA) != 0;
            back   |= (b & kXInputB) != 0;
        }
        for (int j = 0; j < kMaxWinMmPads; ++j) {
            if (!winmm[j].connected) continue;
            const auto& ji = winmm[j].state;
            const std::uint32_t b = ji.dwButtons;
            const float lx = normalize_u16_axis(ji.dwXpos, 0.22f);
            const float ly = -normalize_u16_axis(ji.dwYpos, 0.22f);
            const std::uint32_t pov = ji.dwPOV;
            const bool povActive = pov != 0xFFFFu && pov != 65535u;
            const bool povUp    = povActive && (pov >= 31500 || pov <= 4500);
            const bool povRight = povActive && (pov >= 4500 && pov <= 13500);
            const bool povDown  = povActive && (pov >= 13500 && pov <= 22500);
            const bool povLeft  = povActive && (pov >= 22500 && pov <= 31500);
            // DS4/DualSense: bit1=Cross, bit2=Circle, bit4=L1, bit5=R1, bit10=L3, bit11=R3
            toggle |= shortcut_buttons(ji).menu(shortcut);
            up     |= povUp || (!dpadOnlyNav && ly > 0.55f);
            down   |= povDown || (!dpadOnlyNav && ly < -0.55f);
            left   |= povLeft || ((b & (1u << 4)) != 0) || (!dpadOnlyNav && lx < -0.55f);
            right  |= povRight || ((b & (1u << 5)) != 0) || (!dpadOnlyNav && lx > 0.55f);
            select |= (b & (1u << 1)) != 0;
            back   |= (b & (1u << 2)) != 0;
        }

        GamepadMenuEvents ev{};
        ev.toggleMenu = toggle && !prevToggle;
        if (up) {
            if (!prevUp) { ev.up = true; upRepeatAt = now + 320; }
            else if (now >= upRepeatAt) { ev.up = true; upRepeatAt = now + 130; }
        } else {
            upRepeatAt = 0;
        }
        if (down) {
            if (!prevDown) { ev.down = true; downRepeatAt = now + 320; }
            else if (now >= downRepeatAt) { ev.down = true; downRepeatAt = now + 130; }
        } else {
            downRepeatAt = 0;
        }
        ev.left   = left && !prevLeft;
        ev.right  = right && !prevRight;
        ev.select = select && !prevSelect;
        ev.back   = back && !prevBack;

        prevToggle = toggle;
        prevUp     = up;
        prevDown   = down;
        prevLeft   = left;
        prevRight  = right;
        prevSelect = select;
        prevBack   = back;
        return ev;
    }
};

template <typename IsDown>
bool keyboard_gameplay_active(const IsDown& isDown) {
    if (isDown(kVkCtrl)) return false;
    using namespace shvi::ui::vk;
    constexpr int keys[] = {
        kVkW, kVkA, kVkS, kVkD, kVkSpace, kVkShift, kVkF, kVkLButton, kVkRButton, kVkTab,
        'C', 'E', 'M', 'P', 'Q', 'R', 'V', Return, kVkEscape, Back, Up, Down, Left, Right,
    };
    return std::any_of(std::begin(keys), std::end(keys), isDown);
}

InputDevice protagonist_gameplay_device(InputDevice primary, bool keyboardAvailable, bool usingKeyboard) {
    if (keyboardAvailable && usingKeyboard) return InputDevice::Keyboard;
    if (!keyboardAvailable && primary == InputDevice::Keyboard) return InputDevice::None;
    return primary;
}

coop_input::Route protagonist_route(InputDevice primary, bool soloAutomatic, bool keyboardAvailable,
                                    bool usingKeyboard, bool blocked = false) {
    using coop_input::Route;
    if (blocked) return Route::Muted;
    if (soloAutomatic) return Route::Legacy;
    const auto active = protagonist_gameplay_device(primary, keyboardAvailable, usingKeyboard);
    if (active == InputDevice::Keyboard) return Route::Keyboard;
    const auto slot = std::find(kControllerSlots.begin(), kControllerSlots.end(), active);
    if (slot == kControllerSlots.end()) return Route::Muted;
    return static_cast<Route>(static_cast<std::uint32_t>(Route::Controller1) + (slot - kControllerSlots.begin()));
}

float vehicle_steer_bias(float steer, float speedMps = 0.0f) {
    // SET_VEHICLE_STEER_BIAS writes radians directly to the vehicle steering component (0x74D5E091),
    // unlike internal AI helpers that multiply normalized [-1,1] by GetMaxSteerAngle() (~0.65-0.70 rad).
    // Apply a progressive curve in radians with speed-sensitive attenuation matching RAGE player driving.
    const float mag = clampf(std::fabs(steer), 0.0f, 1.0f);
    if (mag <= 0.02f) return 0.0f;
    constexpr float kMaxSteerRad = 0.68f;
    const float curved = mag * (0.45f + 0.55f * mag);
    const float absSpeed = std::fabs(speedMps);
    const float speedScale = 1.0f / (1.0f + 0.11f * std::max(0.0f, absSpeed - 5.0f));
    return -std::copysign(kMaxSteerRad * curved * speedScale, steer);
}

// Letting go of the accelerator: from full or half throttle to cruise, or to nothing.
bool driver_released_throttle(int previousAction, int action) {
    return (previousAction == 34 && action == 9) ||
           ((previousAction == 9 || previousAction == 34) && action == 0);
}

float DriverSpeed::sample(Vec3 nose, std::optional<Vec3> velocity, std::optional<Vec3> coords, std::uint64_t now) {
    if (velocity) forward = velocity->x * nose.x + velocity->y * nose.y + velocity->z * nose.z;
    if (!coords) {
        stillSinceMs = 0;
        return forward;
    }
    const auto elapsed = now - positionMs;
    if (!velocity && positionMs) {
        if (elapsed < 20) return forward;
        const Vec3 delta{coords->x - position.x, coords->y - position.y, coords->z - position.z};
        if (delta.x == 0.0f && delta.y == 0.0f && delta.z == 0.0f) {
            // The script can sample the same physics frame more than once: only repeated still
            // samples count as stopped (and allow reversing).
            if (!stillSinceMs) stillSinceMs = now;
            if (now - stillSinceMs < 120) return forward;
            forward = 0.0f;
        } else if (elapsed < 500) {
            forward = (delta.x * nose.x + delta.y * nose.y + delta.z * nose.z) * (1000.0f / static_cast<float>(elapsed));
        }
    }
    stillSinceMs = 0;
    position = *coords;
    positionMs = now;
    return forward;
}

float step_vehicle_steer(float currentBias, float targetBias, float dt, bool releasedThrottle = false) {
    // The steering native sets an absolute angle: do not carry a leftover turn into coasting
    // with the stick centred (the car used to keep pulling to one side).
    if (releasedThrottle && targetBias == 0.0f) return 0.0f;
    const bool returning = std::fabs(targetBias) < std::fabs(currentBias) ||
                           (targetBias * currentBias < 0.0f);
    const float rate = returning ? 9.0f : 2.6f;
    const float maxDelta = rate * clampf(dt, 0.001f, 0.1f);
    const float delta = targetBias - currentBias;
    if (std::fabs(delta) <= maxDelta) return targetBias;
    return currentBias + std::copysign(maxDelta, delta);
}

coop_input::Route vehicle_camera_route(bool playerInVeh, bool p1Aiming, InputDevice driverDevice) {
    using coop_input::Route;
    if (!playerInVeh || p1Aiming || driverDevice == InputDevice::None) {
        return Route::Legacy;
    }
    if (driverDevice == InputDevice::Keyboard) return Route::Keyboard;
    const auto slot = std::find(kControllerSlots.begin(), kControllerSlots.end(), driverDevice);
    if (slot == kControllerSlots.end()) return Route::Legacy;
    return static_cast<Route>(static_cast<std::uint32_t>(Route::Controller1) + (slot - kControllerSlots.begin()));
}

bool pad_gameplay_active(InputDevice dev, const XInputState padStates[4], const bool padConnected[4]) {
    if (dev != InputDevice::Pad0 && dev != InputDevice::Pad1 &&
        dev != InputDevice::Pad2 && dev != InputDevice::Pad3) return false;
    const int slot = dev == InputDevice::Pad0 ? 0 : static_cast<int>(dev) - 1;
    if (!padConnected[slot]) return false;
    const auto& gp = padStates[slot].Gamepad;
    return gp.wButtons != 0 || gp.bLeftTrigger > 35 || gp.bRightTrigger > 35 ||
           std::abs(gp.sThumbLX) > kXInputLeftDeadzone || std::abs(gp.sThumbLY) > kXInputLeftDeadzone ||
           std::abs(gp.sThumbRX) > kXInputRightDeadzone || std::abs(gp.sThumbRY) > kXInputRightDeadzone;
}

// Additional verified weapon hashes observed in GTA VI scripts (trainer_data.inc)
constexpr std::uint32_t kExtraKnownWeaponHashes[] = {
    0x5595784Fu, 0x9C7767FEu, 0x9F8BDBF9u, 0x9B877501u, 0x298D4E30u,
    0xEBA4BBDEu, 0xD17E2826u, 0x74FBF8D2u, 0x0555971Du, 0xF238661Cu,
    0x5AAE9333u, 0x13A8DC79u, 0x25EAE03Cu, 0x59AF43D5u, 0xF591E1D5u,
};

const char* weapon_display_name(std::uint32_t hash) {
    const std::uint32_t unarmed = joaat("WEAPON_UNARMED");
    if (hash == 0 || hash == unarmed) return "Unarmed";
    for (const auto& entry : kKnownCloneWeapons) {
        if (entry.hash == hash) return entry.name;
    }
    for (const auto& lo : kCloneLoadouts) {
        if (lo.loadoutHash == hash) return lo.name;
    }
    return "Weapon";
}

// What a ped holds once it has no gun in GTA VI (seen after a clone died and lost its pistol).
constexpr std::uint32_t kGameFistsHash = 0x5595784Fu;

bool is_firearm_weapon(std::uint32_t hash) {
    const std::uint32_t unarmed = joaat("WEAPON_UNARMED");
    return hash != 0 && hash != unarmed && hash != kGameFistsHash;
}

// Kind of weapon (from its weapon group), for names the game table lacks and wheel pictures.
enum class WeaponKind { Unarmed, Pistol, Smg, Rifle, Shotgun, Mg, Sniper, Melee, Thrown, Heavy, Other };

// Every weapon the game names, custom kits included.
struct NamedWeapon {
    std::uint32_t hash;
    const char* name;
    WeaponKind kind;
    bool custom;
};
constexpr NamedWeapon kNamedWeapons[] = {
#include "coop_weapons.inl"
};
std::vector<std::uint32_t> g_seenWeapons;   // unnamed weapons seen in someone's hands (game presets)

const NamedWeapon* named_weapon(std::uint32_t hash) {
    for (const auto& w : kNamedWeapons) if (w.hash == hash) return &w;
    return nullptr;
}

// The host adds this native (coop_weapon_bridge.inl): one exact weapon, keeping the others.
constexpr std::uint32_t kExactLoadout = 0xC00F6A11u;
bool g_exactWeapons = false;

// Returns the weapon to equip (a custom kit is carried as its base gun), or 0. With fromObject the ped
// gets a copy of that loose gun, attachments included. When the gun is refused on its own and keep is
// given, the ped gets the whole set at once (this gun and those), replacing what it has.
// With fromTrunk it is a copy of that gun in P1's storage.
extern std::int32_t g_p1Inventory;
std::uint32_t give_exact_weapon(Ref ped, std::uint32_t weapon, Ref fromObject = {},
                                const std::vector<std::uint32_t>* keep = nullptr,
                                const std::array<std::uint64_t, 2>* fromTrunk = nullptr) {
    if (!g_exactWeapons || !weapon) return 0;
    const auto request = shvi_engine_hash("VI_COOP_WEAPON_ITEM");
    shvi::invoke<std::int32_t>(request, std::int32_t{1}, weapon);
    const auto take_stored = [&] {
        shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_TAKE_STORED"), g_p1Inventory, (*fromTrunk)[0], (*fromTrunk)[1]);
    };
    if (fromTrunk) take_stored();
    else if (valid(fromObject))
        shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_OBJECT_WEAPON"), fromObject.lo, fromObject.hi, std::int32_t{1});
    A::_GIVE_WEAPON_COLLECTION_TO_PED(ped, kExactLoadout, 0x066532DDu);
    auto base = static_cast<std::uint32_t>(shvi::invoke<std::int32_t>(request, std::int32_t{2}, std::uint32_t{0}));
    if (!base && keep) {
        shvi::invoke<std::int32_t>(request, std::int32_t{1}, weapon);
        shvi::invoke<std::int32_t>(request, std::int32_t{3}, std::uint32_t{0});
        for (const std::uint32_t w : *keep)
            if (w != weapon && w != 0xAFEF2A99u) shvi::invoke<std::int32_t>(request, std::int32_t{3}, w);
        if (fromTrunk) take_stored();
        A::_GIVE_WEAPON_COLLECTION_TO_PED(ped, kExactLoadout, 0x066532DDu);
        base = static_cast<std::uint32_t>(shvi::invoke<std::int32_t>(request, std::int32_t{2}, std::uint32_t{0}));
        if (shvi::invoke<std::int32_t>(request, std::int32_t{4}, std::uint32_t{0}) <= 0)   // never leave them with nothing
            A::_GIVE_WEAPON_COLLECTION_TO_PED(ped, 0x0541F4BDu, 0x066532DDu);
    }
    const auto* named = named_weapon(weapon);
    return base && !(named && named->custom) ? weapon : base;
}

WeaponKind weapon_kind(std::uint32_t hash, bool hasWpnGroup) {
    if (!is_firearm_weapon(hash)) return WeaponKind::Unarmed;
    if (const auto* named = named_weapon(hash)) return named->kind;
    if (!hasWpnGroup) return WeaponKind::Other;
    const std::uint32_t g = A::GET_WEAPONTYPE_GROUP(hash);
    if (g == joaat("GROUP_PISTOL")) return WeaponKind::Pistol;
    if (g == joaat("GROUP_SMG")) return WeaponKind::Smg;
    if (g == joaat("GROUP_RIFLE")) return WeaponKind::Rifle;
    if (g == joaat("GROUP_SHOTGUN")) return WeaponKind::Shotgun;
    if (g == joaat("GROUP_MG")) return WeaponKind::Mg;
    if (g == joaat("GROUP_SNIPER")) return WeaponKind::Sniper;
    if (g == joaat("GROUP_MELEE")) return WeaponKind::Melee;
    if (g == joaat("GROUP_THROWN")) return WeaponKind::Thrown;
    if (g == joaat("GROUP_HEAVY")) return WeaponKind::Heavy;
    return WeaponKind::Other;
}

// Swung or thrown: no trigger to pull.
bool hand_held(std::uint32_t hash, bool hasWpnGroup) {
    const WeaponKind k = weapon_kind(hash, hasWpnGroup);
    return k == WeaponKind::Melee || k == WeaponKind::Thrown;
}

const char* weapon_kind_name(WeaponKind k) {
    switch (k) {
    case WeaponKind::Unarmed: return "Unarmed";
    case WeaponKind::Pistol: return "Pistol";
    case WeaponKind::Smg: return "SMG";
    case WeaponKind::Rifle: return "Rifle";
    case WeaponKind::Shotgun: return "Shotgun";
    case WeaponKind::Mg: return "Machine gun";
    case WeaponKind::Sniper: return "Sniper rifle";
    case WeaponKind::Melee: return "Melee";
    case WeaponKind::Thrown: return "Throwable";
    case WeaponKind::Heavy: return "Heavy weapon";
    default: return "Weapon";
    }
}

// The game's name for the weapon when the mod knows it, else its kind ("Shotgun").
std::string weapon_label(std::uint32_t hash, bool hasWpnGroup) {
    const char* name = weapon_display_name(hash);
    if (std::strcmp(name, "Weapon") != 0) return name;
    if (const auto* named = named_weapon(hash)) return named->name;
    return weapon_kind_name(weapon_kind(hash, hasWpnGroup));
}

// Not phones, cameras and other things in hand that the game lists as weapons, which showed up as just "Weapon".
bool real_weapon(std::uint32_t hash, bool hasWpnGroup, bool hasGunCheck) {
    return weapon_kind(hash, hasWpnGroup) != WeaponKind::Other || weapon_label(hash, hasWpnGroup) != "Weapon" ||
        (hasGunCheck && A::IS_WEAPON_A_GUN(hash));
}

// Picture file (runtime/shvi/coop_icons/<name>.tga) per WeaponKind, in enum order.
constexpr std::size_t kWeaponKindCount = static_cast<std::size_t>(WeaponKind::Other) + 1;
constexpr std::array<const char*, kWeaponKindCount> kWeaponIconFiles{
    "unarmed", "pistol", "smg", "rifle", "shotgun", "mg", "sniper", "melee", "thrown", "heavy", "other"};

// A picture of its own for the more particular ones, by a part of the name (custom versions keep the name of the
// gun they are built on). First match counts.
struct WeaponArt { const char* part; const char* file; };
constexpr WeaponArt kWeaponArt[] = {
    {"Nipper", "compact_pistol"},
    {"H&L .38", "revolver"},
    {"Hawk & Little .38", "revolver"},
    {"Morgan", "revolver"},
    {"Mustang", "revolver"},
    {"Kalinga", "heavy_pistol"},
    {"DRX", "heavy_pistol"},
    {"Type 9", "submachine_gun"},
    {"DW-9", "submachine_gun"},
    {"VF5", "submachine_gun"},
    {"DSG", "submachine_gun"},
    {"PD-90", "bullpup_smg"},
    {"W-10", "machine_pistol"},
    {"Vatra", "machine_pistol"},
    {"KZ-59", "ak_rifle"},
    {"Hind", "ak_rifle"},
    {"AdB FRA", "bullpup_rifle"},
    {"Brothers FRA", "bullpup_rifle"},
    {"W-14", "marksman_rifle"},
    {"TMR", "marksman_rifle"},
    {"VF-G1", "marksman_rifle"},
    {"W-22", "classic_rifle"},
    {"Mediator", "classic_rifle"},
    {"Hobo", "sawed_off"},
    {"Shortstraw", "sawed_off"},
    {"Longshot", "double_barrel"},
    {"KVGA-12", "drum_shotgun"},
    {"Comshot", "tactical_shotgun"},
    {"Super400", "tactical_shotgun"},
    {"Verro", "tactical_shotgun"},
    {"AZ1200", "tactical_shotgun"},
    {"FF-50", "anti_materiel"},
    {"Laird", "hunting_rifle"},
    {"SM-69", "hunting_rifle"},
    {"M350", "belt_fed"},
    {"GLR40", "grenade_launcher"},
    {"Flash Grenade", "flash_grenade"},
    {"Molotov", "molotov"},
    {"Sticky Bomb", "sticky_bomb"},
    {"Bat", "bat"},
    {"Knuckles", "knuckles"},
    {"Hammer", "hammer"},
    {"Mallet", "hammer"},
    {"Cleaver", "cleaver"},
    {"Machete", "machete"},
    {"Pipe Wrench", "wrench"},
    {"Wrench", "wrench"},
    {"Pipe", "pipe"},
    {"Pool Cue", "pool_cue"},
    {"Spade", "spade"},
    {"Switchblade", "switchblade"},
    {"EDC Knife", "switchblade"},
};

const char* weapon_art(std::uint32_t hash) {
    const auto* named = named_weapon(hash);
    if (!named) return kWeaponIconFiles[static_cast<std::size_t>(WeaponKind::Other)];
    for (const auto& art : kWeaponArt) {
        // "Baseball Bat", not the maker "Bat..." of something else: only a weapon of the right sort.
        const bool meleeArt = std::string_view(art.part) == "Bat" || std::string_view(art.part) == "Pipe";
        if (meleeArt && named->kind != WeaponKind::Melee) continue;
        if (std::strstr(named->name, art.part)) return art.file;
    }
    return kWeaponIconFiles[static_cast<std::size_t>(named->kind)];
}

// Pictures found on disk, by name without .tga.
std::unordered_map<std::string, std::string> g_weaponArtFiles;

const std::string* weapon_art_file(std::uint32_t hash, WeaponKind kind) {
    if (is_firearm_weapon(hash) && named_weapon(hash))
        if (const auto it = g_weaponArtFiles.find(weapon_art(hash)); it != g_weaponArtFiles.end()) return &it->second;
    const auto it = g_weaponArtFiles.find(kWeaponIconFiles[static_cast<std::size_t>(kind)]);
    return it == g_weaponArtFiles.end() ? nullptr : &it->second;
}

// Put the gun away. WEAPON_UNARMED first; the game's own fists if that does not take.
void equip_fists(Ref ped, bool hasSetWeapon, bool hasGetCurWpn, bool hasHeldWpn);

std::uint32_t clone_current_weapon(Ref ped, bool hasGetCurWpn, bool hasHeldWpn = false,
                                   std::uint32_t* equipped = nullptr) {
    if (!valid(ped)) return 0;
    if (hasGetCurWpn) {
        std::uint32_t w = 0;
        if (A::GET_CURRENT_PED_WEAPON(ped, shvi_p2u(&w), 0, false)) {
            if (equipped && dispatched()) *equipped = w;
            if (is_firearm_weapon(w)) return w;
        }
    }
    if (hasHeldWpn) {
        const std::uint32_t h = A::_GET_PED_CURRENT_HELD_WEAPON(ped);
        if (equipped && !*equipped && dispatched()) *equipped = h;
        if (is_firearm_weapon(h)) return h;
    }
    return 0;
}

void equip_fists(Ref ped, bool hasSetWeapon, bool hasGetCurWpn, bool hasHeldWpn) {
    if (!hasSetWeapon || !valid(ped)) return;
    A::SET_CURRENT_PED_WEAPON(ped, joaat("WEAPON_UNARMED"), true, 0, false, false, 4);
    if (is_firearm_weapon(clone_current_weapon(ped, hasGetCurWpn, hasHeldWpn)))
        A::SET_CURRENT_PED_WEAPON(ped, kGameFistsHash, true, 0, false, false, 4);
}

std::uint32_t clone_effective_weapon(const CloneSlot& c, bool hasGetCurWpn, bool hasHeldWpn = false) {
    if (c.weaponIdx >= 0 && is_firearm_weapon(c.lastEquippedWeapon)) return c.lastEquippedWeapon;
    const std::uint32_t cur = clone_current_weapon(c.actor, hasGetCurWpn, hasHeldWpn);
    if (is_firearm_weapon(cur)) return cur;
    return 0;
}

void push_unique_weapon(std::vector<std::uint32_t>& list, std::uint32_t hash) {
    if (!is_firearm_weapon(hash)) return;
    if (std::find(list.begin(), list.end(), hash) == list.end()) {
        list.push_back(hash);
    }
}

std::vector<std::uint32_t> collect_ped_weapons(Ref ped, bool hasHasWeapon, bool hasGetCurWpn,
                                               bool hasBestWpn, bool hasHeldWpn = false) {
    std::vector<std::uint32_t> weapons;
    if (!valid(ped) || !A::DOES_ENTITY_EXIST(ped)) return weapons;
    push_unique_weapon(weapons, clone_current_weapon(ped, hasGetCurWpn, hasHeldWpn));
    if (hasBestWpn) {
        push_unique_weapon(weapons, A::GET_BEST_PED_WEAPON(ped, false, true));
    }
    if (hasHasWeapon) {
        for (const auto& entry : kKnownCloneWeapons) {
            if (A::HAS_PED_GOT_WEAPON(ped, entry.hash, 0, false)) {
                push_unique_weapon(weapons, entry.hash);
            }
        }
        for (const std::uint32_t hash : kExtraKnownWeaponHashes) {
            if (A::HAS_PED_GOT_WEAPON(ped, hash, 0, false)) {
                push_unique_weapon(weapons, hash);
            }
        }
        for (const auto& named : kNamedWeapons)
            if (A::HAS_PED_GOT_WEAPON(ped, named.hash, 0, false)) push_unique_weapon(weapons, named.hash);
        for (const std::uint32_t hash : g_seenWeapons)
            if (A::HAS_PED_GOT_WEAPON(ped, hash, 0, false)) push_unique_weapon(weapons, hash);
    }
    return weapons;
}

void grant_ammo_to_ped(Ref ped, std::uint32_t weaponHash, bool hasSetAmmoByType, bool hasRecAmmo, bool hasRefill) {
    if (!valid(ped) || !A::DOES_ENTITY_EXIST(ped)) return;
    if (hasSetAmmoByType && hasRecAmmo && is_firearm_weapon(weaponHash)) {
        const std::uint32_t ammoType = A::_GET_AMMO_RECOMMENDED_TYPE_FOR_WEAPON(weaponHash);
        int maximum = 0;
        if (ammoType && dispatched() && A::GET_MAX_AMMO(ped, shvi_p2u(&maximum), weaponHash) &&
            dispatched() && maximum > 0)
            A::SET_PED_AMMO_BY_TYPE(ped, ammoType, maximum, 0);
    }
    if (hasRefill) A::_REFILL_AMMO_IN_CURRENT_PED_WEAPON(ped);
}

void arm_clone(CloneSlot& c, bool hasGiveCollection, std::uint32_t loadoutHash = 0x0541F4BDu) {
    if (!valid(c.actor) || !A::DOES_ENTITY_EXIST(c.actor)) return;
    if (hasGiveCollection) {
        // Apply a verified armed loadout from GTA VI scripts (e.g. LO_BIL_FINAL_JASON).
        A::_GIVE_WEAPON_COLLECTION_TO_PED(c.actor, loadoutHash, 0x066532DDu);
    }
    c.armed = true;
}

std::uint32_t loadout_for_weapon_group(std::uint32_t weaponHash, bool hasWpnGroup) {
    if (hasWpnGroup && is_firearm_weapon(weaponHash)) {
        const std::uint32_t grp = A::GET_WEAPONTYPE_GROUP(weaponHash);
        if (grp == joaat("GROUP_PISTOL")) return 0xC9EF4BC7u;  // LO_AIR_FINAL_JASON_PISTOL_SUPPRESSED
        if (grp == joaat("GROUP_SMG"))    return 0xC0F8999Au;  // LO_AG_TSS_DOMINI_SMG
        if (grp == joaat("GROUP_SHOTGUN"))return 0x301C9F50u;  // LO_AG_TSS_COMBAT_SHOTGUN
        if (grp == joaat("GROUP_RIFLE"))  return 0x93FDDD81u;  // LO_BAN_FINAL_SWAT_RIFLE
        if (grp == joaat("GROUP_MG"))     return 0x2D58B65Eu;  // LO_AIR_FINAL_KORDELL_HEAVY
        if (grp == joaat("GROUP_MELEE"))  return 0x859497C4u;  // LO_AG_TSS_MACHETE
    }
    return 0x0541F4BDu; // LO_BIL_FINAL_JASON
}

void set_clone_weapon(CloneSlot& c, std::uint32_t selectedHash, std::uint64_t now,
                      bool hasGiveCollection, bool hasSetWeapon, bool hasBestWpn,
                      bool hasSetAmmoByType, bool hasRecAmmo, bool hasRefill) {
    if (!valid(c.actor)) return;
    const std::uint32_t unarmed = joaat("WEAPON_UNARMED");
    if (!is_firearm_weapon(selectedHash) || selectedHash == 0xAFEF2A99u) {
        c.weaponIdx = -1;
        c.lastEquippedWeapon = 0;
        c.pendingEquipWeapon = 0;
        c.pendingEquipUntilMs = 0;
        if (hasSetWeapon) A::SET_CURRENT_PED_WEAPON(c.actor, unarmed, true, 0, false, false, 4);
        char msg[96];
        std::snprintf(msg, sizeof(msg), "%s: Unarmed", coop_menu::slot_tag(c.slotId));
        set_status(msg);
        return;
    }

    // If the selection is one of our verified GTA VI armed loadouts, grant that collection to the ped!
    std::uint32_t fallbackWpn = selectedHash;
    const std::string labelText = weapon_label(selectedHash, true);
    const char* label = labelText.c_str();
    const auto* named = named_weapon(selectedHash);
    if (const std::uint32_t equip = named ? give_exact_weapon(c.actor, selectedHash, {}, &c.extraWeapons) : 0) {
        c.armed = true;
        push_unique_weapon(c.extraWeapons, selectedHash);
        c.arrivingWeapon = selectedHash;
        c.arrivingBase = equip;
        c.arrivingMs = now + 3000;
        c.arrivingPickup = true;
        c.weaponIdx = 0;
        c.lastEquippedWeapon = equip;
        c.pendingEquipWeapon = equip;
        c.pendingEquipUntilMs = now + 6000;
        if (hasSetWeapon) A::SET_CURRENT_PED_WEAPON(c.actor, equip, true, 0, false, false, 4);
        grant_ammo_to_ped(c.actor, equip, hasSetAmmoByType, hasRecAmmo, hasRefill);
        set_status((std::string(coop_menu::slot_tag(c.slotId)) + ": " + named->name).c_str());
        return;
    }
    for (const auto& lo : kCloneLoadouts) {
        if (lo.loadoutHash == selectedHash) {
            arm_clone(c, hasGiveCollection, lo.loadoutHash);
            fallbackWpn = lo.fallbackWeaponHash;
            label = lo.name;
            break;
        }
    }
    push_unique_weapon(c.extraWeapons, fallbackWpn);
    c.weaponIdx = 0;
    c.lastEquippedWeapon = fallbackWpn;
    c.pendingEquipWeapon = fallbackWpn;
    c.pendingEquipUntilMs = now + 6000; // Wait up to 6s for async loadout streaming and auto-equip best weapon
    const std::uint32_t immediateWpn = hasBestWpn ? A::GET_BEST_PED_WEAPON(c.actor, false, true) : 0;
    const std::uint32_t equipNow = is_firearm_weapon(immediateWpn) ? immediateWpn : fallbackWpn;
    if (hasSetWeapon) A::SET_CURRENT_PED_WEAPON(c.actor, equipNow, true, 0, false, false, 4);
    grant_ammo_to_ped(c.actor, equipNow, hasSetAmmoByType, hasRecAmmo, hasRefill);
    char msg[96];
    std::snprintf(msg, sizeof(msg), "%s: %s", coop_menu::slot_tag(c.slotId), label);
    set_status(msg);
}

std::vector<coop_menu::WeaponChoice> build_clone_weapon_choices(const CloneSlot&, Ref,
                                                                bool, bool, bool, bool) {
    std::vector<coop_menu::WeaponChoice> choices;
    choices.push_back({joaat("WEAPON_UNARMED"), "Unarmed"});
    if (g_exactWeapons) {
        for (const auto& w : kNamedWeapons)
            choices.push_back({w.hash, std::string(w.custom ? "Custom " : "") + weapon_kind_name(w.kind) + ": " + w.name});
        return choices;
    }
    for (const auto& lo : kCloneLoadouts) {
        choices.push_back({lo.loadoutHash, lo.name});
    }
    return choices;
}

int copy_weapons_from_protagonist(Ref player, CloneSlot& c, std::uint64_t now,
                                  bool hasGiveCollection, bool hasHasWeapon, bool hasSetWeapon,
                                  bool hasGetCurWpn, bool hasBestWpn, bool hasHeldWpn, bool hasWpnGroup,
                                  bool hasSetAmmoByType, bool hasRecAmmo, bool hasRefill) {
    if (!valid(player) || !valid(c.actor) || !A::DOES_ENTITY_EXIST(c.actor)) return 0;
    const auto protWeapons = collect_ped_weapons(player, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn);
    const std::uint32_t primaryWpn = !protWeapons.empty() ? protWeapons.front() : 0x5875B5DCu;
    // Exact copies arrive one by one (see the team arsenal); without them, the nearest loadout.
    if (!give_exact_weapon(c.actor, primaryWpn))
        arm_clone(c, hasGiveCollection, loadout_for_weapon_group(primaryWpn, hasWpnGroup));
    c.armed = true;
    c.giveTries.clear();

    for (const std::uint32_t hash : protWeapons) {
        push_unique_weapon(c.extraWeapons, hash);
    }
    push_unique_weapon(c.extraWeapons, primaryWpn);
    c.lastEquippedWeapon = primaryWpn;
    c.pendingEquipWeapon = primaryWpn;
    c.pendingEquipUntilMs = now + 6000;
    if (c.weaponIdx < 0) c.weaponIdx = 0;
    if (hasSetWeapon) A::SET_CURRENT_PED_WEAPON(c.actor, primaryWpn, true, 0, false, false, 4);
    grant_ammo_to_ped(c.actor, primaryWpn, hasSetAmmoByType, hasRecAmmo, hasRefill);
    return static_cast<int>(protWeapons.size());
}

void cycle_clone_weapon(CloneSlot& c, bool hasGiveCollection,
                        bool hasHasWeapon, bool hasSetWeapon, bool hasGetCurWpn,
                        bool hasBestWpn, bool hasHeldWpn) {
    if (!valid(c.actor)) return;
    if (!c.armed) arm_clone(c, hasGiveCollection);

    const std::uint32_t unarmed = joaat("WEAPON_UNARMED");
    // Prefer weapons the ped ACTUALLY owns in GTA VI's inventory so every L1/LB/Tab press visibly switches!
    std::vector<std::uint32_t> owned = collect_ped_weapons(c.actor, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn);
    static const bool hasGroup = shvi::api()->native_exists(shvi_engine_hash("GET_WEAPONTYPE_GROUP")) != 0,
        hasGun = shvi::api()->native_exists(shvi_engine_hash("IS_WEAPON_A_GUN")) != 0;
    c.meleePrevWeapon = 0;
    c.equipFixes = 0;
    if (hasGroup && hasGun)
        owned.erase(std::remove_if(owned.begin(), owned.end(), [](std::uint32_t w) { return !real_weapon(w, true, true); }), owned.end());
    if (owned.empty()) {
        for (const std::uint32_t hash : c.extraWeapons) push_unique_weapon(owned, hash);
    }

    const std::uint32_t cur = clone_current_weapon(c.actor, hasGetCurWpn, hasHeldWpn);
    if (owned.empty() && !is_firearm_weapon(cur) && !c.droppedGuns) {
        // The game takes a clone's guns when it dies; hand the loadout back.
        arm_clone(c, hasGiveCollection);
        c.weaponIdx = 0;
        c.pendingEquipWeapon = is_firearm_weapon(c.lastEquippedWeapon) ? c.lastEquippedWeapon : 0;
        c.pendingEquipUntilMs = now_ms() + 6000;
        char msg[96];
        std::snprintf(msg, sizeof(msg), "%s: picking the weapons back up...", coop_menu::slot_tag(c.slotId));
        set_status(msg);
        shvi::api()->log((std::string("story_probe: ") + coop_menu::slot_tag(c.slotId) + " had no guns, re-armed").c_str());
        return;
    }
    if (owned.empty()) {
        if (is_firearm_weapon(cur)) {
            c.lastEquippedWeapon = cur;
            c.weaponIdx = -1;
            equip_fists(c.actor, hasSetWeapon, hasGetCurWpn, hasHeldWpn);
            char msg[96];
            std::snprintf(msg, sizeof(msg), "%s: Unarmed", coop_menu::slot_tag(c.slotId));
            set_status(msg);
        } else if (is_firearm_weapon(c.lastEquippedWeapon)) {
            c.weaponIdx = 0;
            if (hasSetWeapon) A::SET_CURRENT_PED_WEAPON(c.actor, c.lastEquippedWeapon, true, 0, false, false, 4);
            char msg[96];
            std::snprintf(msg, sizeof(msg), "%s: %s", coop_menu::slot_tag(c.slotId), weapon_label(c.lastEquippedWeapon, true).c_str());
            set_status(msg);
        } else {
            char msg[96];
            std::snprintf(msg, sizeof(msg), "%s: loading weapons...", coop_menu::slot_tag(c.slotId));
            set_status(msg);
        }
        char logMsg[128];
        std::snprintf(logMsg, sizeof(logMsg), "story_probe: %s weapon cycle found no owned weapons (current=%08X)",
                      coop_menu::slot_tag(c.slotId), cur);
        shvi::api()->log(logMsg);
        return;
    }

    // Find the currently equipped weapon in `owned` so cycling is deterministic and never has dead clicks
    int curIdx = -1;
    if (is_firearm_weapon(cur)) {
        for (int idx = 0; idx < static_cast<int>(owned.size()); ++idx) {
            if (owned[static_cast<std::size_t>(idx)] == cur) { curIdx = idx; break; }
        }
    }
    int next = curIdx + 1;
    if (next >= static_cast<int>(owned.size())) next = -1;
    c.weaponIdx = next;

    const std::uint32_t targetHash = (next < 0) ? unarmed : owned[static_cast<std::size_t>(next)];
    const std::string targetText = (next < 0) ? std::string("Unarmed") : weapon_label(targetHash, true);
    const char* targetName = targetText.c_str();
    c.lastEquippedWeapon = (next < 0) ? 0 : targetHash;
    c.pendingEquipWeapon = c.lastEquippedWeapon;
    c.pendingEquipUntilMs = 0; // Cancel any pending auto-equip so manual L1/LB/Tab choice sticks immediately
    if (next < 0) equip_fists(c.actor, hasSetWeapon, hasGetCurWpn, hasHeldWpn);
    else if (hasSetWeapon) A::SET_CURRENT_PED_WEAPON(c.actor, targetHash, true, 0, false, false, 4);
    const std::uint32_t after = clone_current_weapon(c.actor, hasGetCurWpn, hasHeldWpn);

    char msg[96];
    std::snprintf(msg, sizeof(msg), "%s: %s", coop_menu::slot_tag(c.slotId), targetName);
    set_status(msg);
    char logMsg[160];
    std::snprintf(logMsg, sizeof(logMsg), "story_probe: %s weapon cycle owned=%d current=%08X -> %08X (%s) now=%08X",
                  coop_menu::slot_tag(c.slotId), static_cast<int>(owned.size()), cur, targetHash, targetName, after);
    shvi::api()->log(logMsg);
}

bool is_live_clone_target(Ref ped, const std::vector<CloneSlot>& clones) {
    return valid(ped) && std::any_of(clones.begin(), clones.end(), [ped](const CloneSlot& clone) {
        return same(ped, clone.actor) && !detaching(ped);
    });
}

bool team_aim(Ref target, Ref player, const std::vector<CloneSlot>& clones, bool enabled) {
    return enabled && valid(target) && (same(target, player) || is_live_clone_target(target, clones));
}

bool supports_player_aim(std::uint32_t weapon, bool hasGunCheck, bool hasBinocularCheck) {
    return is_firearm_weapon(weapon) && (!hasBinocularCheck || !A::_IS_WEAPON_BINOCULARS(weapon)) &&
           (!hasGunCheck || A::IS_WEAPON_A_GUN(weapon));
}

struct PlayerAimPose {
    std::optional<std::int32_t> active;
    std::uint32_t weapon = 0;
    std::uint64_t nextCheck = 0;

    void update(bool aiming, std::uint32_t current = 0, std::uint64_t now = 0, bool canCheck = false) {
        if (active && (!aiming || current != weapon)) {
            A::SET_PLAYER_SIMULATE_AIMING(*active, false);
            active.reset();
        }
        if (!aiming) return;
        if (!active) {
            active = A::GET_PLAYER_INDEX();
            weapon = current;
        } else {
            if (!canCheck || now < nextCheck) return;
            nextCheck = now + 400;
            if (A::IS_PLAYER_FREE_AIMING(*active)) return;
        }
        // Equipment changes and the initial draw can consume the first aim request.
        A::SET_PLAYER_SIMULATE_AIMING(*active, true);
        nextCheck = now + 400;
    }
};

// Who single player does not let you aim at: mission partners, companions, friends. The game decides it
// with one check of its own (the host passes the question on); without the host, the relationship is asked.
// Somebody who is fighting the team is always fair game, and teammates follow the friendly fire setting.
// Marks the players put in the world for each other. Index 0 is P1, then P2-P4.
struct TeamPings {
    enum Kind { None, Enemy, Spot, Here };
    struct Ping { Kind kind = None; Vec3 at{}; Ref ped{}; std::uint64_t untilMs = 0; };
    std::array<Ping, kMaxClones + 1> pings{};
    bool enabled = true;

    bool marked(Ref ped, std::uint64_t now) const {
        return enabled && valid(ped) && std::any_of(pings.begin(), pings.end(), [&](const Ping& p) {
            return p.kind == Enemy && now < p.untilMs && same(p.ped, ped); });
    }
    // The same enemy or "over here" a second time takes the mark away. True when something is marked now.
    bool set(std::size_t who, Kind kind, Vec3 at, Ref ped, std::uint64_t now) {
        if (!enabled || who >= pings.size() || !finite(at)) return false;
        Ping& p = pings[who];
        const bool again = p.kind == kind && now < p.untilMs && (kind == Enemy ? same(p.ped, ped) : kind == Here);
        p = {};
        if (again) return false;
        p = {kind, at, kind == Enemy ? ped : Ref{}, now + (kind == Enemy ? 25000 : (kind == Spot ? 12000 : 8000))};
        return true;
    }
};
TeamPings g_pings;

// Who took out whom. Every hit by a player is noted; when the victim goes down it counts for whoever hit
// them last. Index 0 is P1, then P2-P4.
struct TeamScore {
    static constexpr std::size_t kPlayers = kMaxClones + 1;
    struct Tally { int kills = 0, heads = 0, downs = 0, revives = 0, assists = 0; };
    struct Victim { Ref ped{}; std::size_t by = 0; bool head = false, threat = false; std::uint64_t ms = 0; unsigned who = 0; };
    struct Streak { int kills = 0; std::uint64_t ms = 0; };
    std::array<Tally, kPlayers> total{}, fight{}, card{};
    std::array<Tally, kPlayers> foes{};   // only people who were after the team; never starts over
    std::array<Streak, kPlayers> streaks{};
    std::vector<Victim> victims;
    std::vector<Ref> counted;
    std::uint64_t lastActionMs = 0, cardUntilMs = 0, nextMs = 0;

    // sure: the shot is known to be this player's. Otherwise it only counts when nobody else is noted.
    void hit(std::size_t by, Ref ped, bool head, bool threat, std::uint64_t now, bool sure) {
        if (by >= kPlayers || !valid(ped)) return;
        if (std::any_of(counted.begin(), counted.end(), [&](Ref r) { return same(r, ped); })) return;
        const auto it = std::find_if(victims.begin(), victims.end(), [&](const Victim& v) { return same(v.ped, ped); });
        if (it == victims.end()) {
            if (victims.size() >= 128) victims.erase(victims.begin());
            victims.push_back({ped, by, head, threat, now, 1u << by});
        } else {
            it->who |= 1u << by;   // a share in it, for the assist
            if (sure) *it = {ped, by, head, threat || it->threat, now, it->who};
        }
        if (threat) lastActionMs = now;
    }
    void down(std::size_t who, std::uint64_t now) {
        if (who >= kPlayers) return;
        ++total[who].downs;
        ++fight[who].downs;
        ++foes[who].downs;
        lastActionMs = now;
    }
    void revive(std::size_t who, std::uint64_t now) {
        if (who >= kPlayers) return;
        ++total[who].revives;
        ++fight[who].revives;
        lastActionMs = now;
    }
    // state(ped): 0 up, 1 down or dead, 2 no longer there. onKill(player, wasAfterTheTeam).
    template <class State, class OnKill>
    void settle(std::uint64_t now, const State& state, const OnKill& onKill) {
        if (now < nextMs) return;
        nextMs = now + 100;
        for (std::size_t i = 0; i < victims.size();) {
            const int s = state(victims[i].ped);
            if (s == 0 && now - victims[i].ms < 20000) { ++i; continue; }
            const Victim v = victims[i];
            victims.erase(victims.begin() + static_cast<std::ptrdiff_t>(i));
            if (s != 1) continue;
            if (counted.size() >= 256) counted.erase(counted.begin(), counted.begin() + 128);
            counted.push_back(v.ped);
            for (auto* t : {&total, &fight, &foes}) {
                if (t == &foes && !v.threat) continue;
                ++(*t)[v.by].kills;
                (*t)[v.by].heads += v.head;
                for (std::size_t p = 0; p < kPlayers; ++p) (*t)[p].assists += p != v.by && (v.who >> p & 1u);
            }
            Streak& k = streaks[v.by];
            k.kills = k.kills && now - k.ms < 5000 ? k.kills + 1 : 1;
            k.ms = lastActionMs = now;
            onKill(v.by, v.threat);
        }
    }
    static int kills(const std::array<Tally, kPlayers>& t) {
        int n = 0;
        for (const auto& p : t) n += p.kills;
        return n;
    }
    // The fight is over once it has been quiet for a while. True when there is something worth showing.
    bool finish_fight(std::uint64_t now, bool quiet) {
        if (!lastActionMs || !quiet || now - lastActionMs < 7000) return false;
        const bool worth = kills(fight) >= 3;
        if (worth) { card = fight; cardUntilMs = now + 8000; }
        fight = {};
        lastActionMs = 0;
        return worth;
    }
    // Most kills; a tie goes to who went down less, then to who got more people up. -1: nobody.
    static int best(const std::array<Tally, kPlayers>& t) {
        int b = -1;
        for (int i = 0; i < static_cast<int>(kPlayers); ++i) {
            if (!t[i].kills) continue;
            if (b < 0 || t[i].kills > t[b].kills || (t[i].kills == t[b].kills &&
                (t[i].downs < t[b].downs || (t[i].downs == t[b].downs && t[i].revives > t[b].revives)))) b = i;
        }
        return b;
    }
    static const char* streak_name(int n) {
        return n < 2 ? nullptr : n == 2 ? "DOUBLE KILL" : n == 3 ? "TRIPLE KILL" : n == 4 ? "QUAD KILL" : "RAMPAGE";
    }
};
TeamScore g_score;

// Now and then a fight comes with a goal for the whole team. Getting it heals everybody and fills up their
// guns. Only people who were after the team count.
struct TeamChallenge {
    enum Kind { Heads, Everybody, NoDowns, Assists, Quick, kKinds };
    enum Phase { Idle, Running, Won, Lost };
    using Tallies = std::array<TeamScore::Tally, TeamScore::kPlayers>;
    static constexpr std::uint64_t kQuickMs = 40000, kShownMs = 3500, kRestMs = 60000, kQuietMs = 20000;
    bool enabled = true;
    Phase phase = Idle;
    int kind = -1, progress = 0, goal = 1, lastKills = 0;
    unsigned players = 0;                       // who was in when it started
    Tallies from{};
    std::uint64_t startMs = 0, endMs = 0, lastKillMs = 0, nextMs = 0;

    void stop(std::uint64_t now, Phase how) {
        phase = how;
        endMs = now;
        nextMs = now + (how == Idle ? kRestMs / 3 : kRestMs);
    }
    // Every tick. present: who is in the game, up or down. True once, when the team made it.
    bool update(const Tallies& foes, unsigned present, bool allowed, std::uint64_t now) {
        int count = 0, kills = 0, heads = 0, downs = 0, assists = 0, share = 0;
        for (std::size_t i = 0; i < foes.size(); ++i) {
            count += present >> i & 1u;
            const int mine = foes[i].kills - from[i].kills;
            kills += mine;
            heads += foes[i].heads - from[i].heads;
            downs += foes[i].downs - from[i].downs;
            assists += foes[i].assists - from[i].assists;
            if (players >> i & 1u) share += std::min(mine, 2);
        }
        if (phase == Won || phase == Lost) {
            if (now - endMs >= kShownMs) phase = Idle;
            from = foes;
            return false;
        }
        if (!enabled || !allowed || count < 2) {
            if (phase == Running) stop(now, Idle);
            from = foes;
            return false;
        }
        if (phase == Idle) {
            from = foes;
            if (kills <= 0 || now < nextMs) return false;
            kind = kind < 0 ? static_cast<int>(now % kKinds) : (kind + 1) % kKinds;
            phase = Running;
            players = present;
            startMs = lastKillMs = now;
            progress = lastKills = 0;
            goal = kind == Heads ? 4 : kind == Everybody ? 2 * count : kind == NoDowns ? 8 : kind == Assists ? 3 : 6;
            return false;
        }
        if (kills != lastKills) { lastKills = kills; lastKillMs = now; }
        // Somebody joined or left, or the fight is over: it just goes away.
        if (present != players || now - lastKillMs > kQuietMs) { stop(now, Idle); return false; }
        progress = std::clamp(kind == Heads ? heads : kind == Everybody ? share : kind == Assists ? assists : kills, 0, goal);
        if (kind == NoDowns && downs > 0) { stop(now, Lost); return false; }
        if (progress >= goal) { stop(now, Won); return true; }
        if (kind == Quick && now - startMs >= kQuickMs) stop(now, Lost);
        return false;
    }
    std::string text(std::uint64_t now) const {
        switch (kind) {
        case Heads: return "4 headshots";
        case Everybody: return "2 takedowns each";
        case NoDowns: return "8 takedowns, nobody goes down";
        case Assists: return "3 assists: hit the same enemies";
        default: {
            const std::uint64_t used = phase == Running && now > startMs ? now - startMs : 0;
            return "6 takedowns in " + std::to_string((kQuickMs - std::min(used, kQuickMs) + 999) / 1000) + " s";
        }
        }
    }
};

// P2-P4 get no health back by themselves the way P1 does. After a while without being hurt everybody
// recovers: alone up to half, next to a teammate faster and all the way.
struct TeamHeal {
    static constexpr std::uint64_t kCalmMs = 6000;
    struct One { Ref ped{}; int last = 0; float carry = 0; std::uint64_t hurtMs = 0; };
    std::array<One, kMaxClones + 1> all{};
    bool enabled = true;
    // The health to set now, or 0 to leave it alone.
    int step(std::size_t who, Ref ped, int health, int maximum, bool together, float dt, std::uint64_t now) {
        One& o = all[who];
        if (!same(o.ped, ped)) o = {ped, health, 0, now};
        if (health < o.last) { o.hurtMs = now; o.carry = 0; }
        o.last = health;
        // P1 alone: the game does that.
        const int limit = together ? maximum : (who ? maximum / 2 : 0);
        if (!enabled || health <= 0 || maximum <= 0 || health >= limit || now - o.hurtMs < kCalmMs) { o.carry = 0; return 0; }
        o.carry += static_cast<float>(maximum) * (together ? 0.08f : 0.04f) * std::clamp(dt, 0.0f, 0.25f);
        const int add = static_cast<int>(o.carry);
        if (add < 1) return 0;
        o.carry -= static_cast<float>(add);
        return o.last = std::min(health + add, limit);
    }
};

// The last player standing gets a downed teammate back on their feet by taking out enough attackers.
struct SecondWind {
    static constexpr int kNeeded = 4;
    bool enabled = true, active = false;
    int kills = 0;
    void update(bool lastStanding) {
        active = enabled && lastStanding;
        if (!active) kills = 0;
    }
    bool kill(bool standing, bool threat) {
        if (!active || !standing || !threat || ++kills < kNeeded) return false;
        kills = 0;
        return true;
    }
};

struct TargetRules {
    struct Answer { bool friendly = false; std::uint64_t untilMs = 0; };
    bool host = false, relation = false, combat = false, rays = false;
    Ref player{};
    std::vector<Ref> team;
    std::unordered_map<std::uint64_t, Answer> answers;
    std::unordered_map<std::uint64_t, std::uint64_t> askingSince;
    Ref refused{};                   // who was last kept from shooting, and when
    std::uint64_t refusedMs = 0;
    int logged = 0;

    static std::uint64_t key(Ref r) { return (r.lo * 0x9E3779B97F4A7C15ull) ^ r.hi; }

    bool off_limits(Ref ped, Ref self) {
        if ((!host && !relation) || !valid(ped) || !valid(player) || same(ped, player)) return false;
        for (const Ref mate : team) if (same(ped, mate)) return false;
        const std::uint64_t now = now_ms();
        if (answers.size() > 800) answers.clear();
        Answer& a = answers[key(ped)];
        if (now >= a.untilMs) {
            const bool before = a.friendly;
            int said = -1;
            if (host) said = shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_IS_FRIENDLY"), ped.lo, ped.hi, player.lo, player.hi);
            if (said < 0 && relation) {
                const std::uint32_t rel = A::GET_RELATIONSHIP_BETWEEN_PEDS(ped, player);
                said = dispatched() && (rel == 1 || rel == 2) ? 1 : 0;
            }
            a.friendly = said == 1;
            a.untilMs = now + 500 + (key(ped) >> 32) % 250;   // not everybody in the same tick
            if (a.friendly && !before && logged < 40) {
                ++logged;
                shvi::api()->log("story_probe: somebody here is off limits, as in single player");
            }
        }
        if (!a.friendly) return false;
        return !(combat && (A::IS_PED_IN_COMBAT(ped, player) ||
                            (valid(self) && !same(self, player) && A::IS_PED_IN_COMBAT(ped, self))));
    }

    // Is the first thing on the way to the aim point somebody off limits? Asked while the trigger is held.
    bool blocks_shot(Ref shooter, Vec3 from, Vec3 at, Ref laserOn) {
        if (!host && !relation) return false;
        const auto refuse = [&] { refused = shooter; refusedMs = now_ms(); return true; };
        if (valid(laserOn) && A::DOES_ENTITY_EXIST(laserOn) && A::IS_ENTITY_A_PED(laserOn) && off_limits(laserOn, shooter)) return refuse();
        if (!rays || !finite(from) || !finite(at)) return false;
        const float len = std::sqrt(dist_sq(from, at));
        if (len < 0.2f) return false;
        const float k = (len + 1.5f) / len;
        const Vec3 to{from.x + (at.x - from.x) * k, from.y + (at.y - from.y) * k, from.z + (at.z - from.z) * k};
        const RayHit r = ask_ray(kRayShot, shooter, from, to, -1, shooter, 0.995f);
        std::uint64_t& since = askingSince[key(shooter)];
        if (!r.known) {
            // The answer takes a frame or two. Hold the first shot that long, never longer.
            const std::uint64_t now = now_ms();
            if (!since) since = now;
            return now - since < 100;
        }
        since = 0;
        if (r.hit && valid(r.entity) && A::IS_ENTITY_A_PED(r.entity) && off_limits(r.entity, shooter)) return refuse();
        return false;
    }
};
TargetRules g_targets;

// What an aimer should care about: who is already down, who is behind a wall, who is after the team.
struct TargetSense {
    struct Fact { bool value = false; std::uint64_t untilMs = 0; };
    struct Sight { Ref target{}; std::uint64_t sinceMs = 0, blockedMs = 0; };
    struct Hidden { std::uint64_t self; Ref ped; std::uint64_t untilMs; };
    bool writhe = false, injured = false, state = false, groups = false, combat = false, rays = false;
    int wanted = 0;
    std::unordered_map<std::uint64_t, Fact> downs, threats;
    std::unordered_map<std::uint64_t, Sight> sights;
    std::vector<Hidden> hiddenPeds;

    static std::uint64_t spread(Ref r) { return 200 + (TargetRules::key(r) >> 32) % 100; }

    // On the ground and out of the fight. Teammates are never counted: they have their own rules.
    bool downed(Ref ped) {
        if (!valid(ped) || same(ped, g_targets.player)) return false;
        for (const Ref mate : g_targets.team) if (same(ped, mate)) return false;
        if (!writhe && !injured && !state) return false;
        const std::uint64_t now = now_ms();
        if (downs.size() > 800) downs.clear();
        Fact& f = downs[TargetRules::key(ped)];
        if (now >= f.untilMs) {
            f.value = (state && shvi::invoke<std::uint32_t>(shvi_engine_hash("_0x7B4746AD264EF619"), ped.lo, ped.hi) >= 4) ||
                (writhe && shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_PED_WRITHING"), ped.lo, ped.hi) != 0) || (injured && A::IS_PED_FATALLY_INJURED(ped));
            f.untilMs = now + spread(ped);
        }
        return f.value;
    }

    // Fighting the team, or an officer while there is a wanted level (a chase is not "combat" to the game).
    // marks: somebody a teammate pinged counts too.
    bool threat(Ref ped, bool marks = true) {
        if (!valid(ped) || same(ped, g_targets.player)) return false;
        for (const Ref mate : g_targets.team) if (same(ped, mate)) return false;
        const std::uint64_t now = now_ms();
        if (marks && g_pings.marked(ped, now)) return true;   // a teammate says so
        if (threats.size() > 800) threats.clear();
        Fact& f = threats[TargetRules::key(ped)];
        if (now >= f.untilMs) {
            f.value = false;
            if (groups && wanted > 0) {
                const std::uint32_t g = A::GET_PED_RELATIONSHIP_GROUP_HASH(ped);
                f.value = g == joaat("COP") || g == joaat("SWAT") || g == joaat("ARMY") || g == joaat("MILITARY");
            }
            if (!f.value && combat) {
                f.value = valid(g_targets.player) && A::IS_PED_IN_COMBAT(ped, g_targets.player);
                for (const Ref mate : g_targets.team) f.value = f.value || (valid(mate) && A::IS_PED_IN_COMBAT(ped, mate));
            }
            f.untilMs = now + 2 * spread(ped);
        }
        return f.value;
    }

    bool hidden(Ref self, Ref ped) const {
        const std::uint64_t now = now_ms(), k = TargetRules::key(self);
        return std::any_of(hiddenPeds.begin(), hiddenPeds.end(), [&](const Hidden& h) {
            return h.self == k && now < h.untilMs && same(h.ped, ped); });
    }
    // Right now, as far as the last ray tells.
    bool blocked(Ref self, Ref ped) const {
        const auto it = sights.find(TargetRules::key(self));
        return it != sights.end() && it->second.blockedMs && same(it->second.target, ped);
    }
    // Asked every tick for the one target in use. True once a wall has been in the way for a moment: the
    // target is then passed over for a while. A target only just picked is let go of sooner.
    bool lost(Ref self, Vec3 from, Ref target) {
        if (!rays || !valid(target) || !finite(from)) return false;
        const std::uint64_t now = now_ms();
        if (sights.size() > 32) sights.clear();
        Sight& s = sights[TargetRules::key(self)];
        if (!same(s.target, target)) s = {target, now, 0};
        Vec3 at = A::GET_ENTITY_COORDS(target, true);
        if (!finite(at)) return false;
        at.z += 0.55f;                                   // the head: over low cover counts as in view
        const Vec3 eye{from.x, from.y, from.z + 0.6f};
        const float len = std::sqrt(dist_sq(eye, at));
        const RayHit r = ask_ray(kRaySight, self, eye, at, 1, self, 0.99f);
        if (!r.known) return false;
        if (!r.hit || r.dist > len - 0.7f) { s.blockedMs = 0; return false; }
        if (!s.blockedMs) s.blockedMs = now;
        if (now - s.blockedMs < (now - s.sinceMs < 400 ? 40u : 600u)) return false;
        hiddenPeds.erase(std::remove_if(hiddenPeds.begin(), hiddenPeds.end(), [&](const Hidden& h) { return now >= h.untilMs; }),
                         hiddenPeds.end());
        hiddenPeds.push_back({TargetRules::key(self), target, now + 1500});
        s = {};
        return true;
    }
};
TargetSense g_sense;

// Horns. The game sounds one for as long as it is told, so a held button starts a long one and letting go
// cuts it short. Works from any seat; two players in one car share its horn.
const std::uint64_t kSoundHorn = shvi_engine_hash("_0x73018455AC002583");   // (vehicle, ms)
struct Horns {
    struct Horn { Ref car{}; std::uint64_t askedMs = 0; bool wanted = false; };
    bool available = false;
    std::vector<Horn> horns;

    void want(Ref car) {
        if (!available || !valid(car)) return;
        for (Horn& h : horns) if (same(h.car, car)) { h.wanted = true; return; }
        horns.push_back({car, 0, true});
    }
    void apply(std::uint64_t now) {
        for (auto it = horns.begin(); it != horns.end();) {
            if (!A::DOES_ENTITY_EXIST(it->car)) { it = horns.erase(it); continue; }
            if (!it->wanted) {
                shvi::invoke<void>(kSoundHorn, it->car.lo, it->car.hi, 1);
                it = horns.erase(it);
                continue;
            }
            if (!it->askedMs || now - it->askedMs >= 7500) {
                static int lines = 0;
                shvi::invoke<void>(kSoundHorn, it->car.lo, it->car.hi, 8000);
                const bool ok = dispatched();
                if (!it->askedMs && lines < 10) {
                    ++lines;
                    shvi::api()->log(ok ? "story_probe: horn" : "story_probe: the game refused the horn");
                }
                it->askedMs = now;
            }
            it->wanted = false;
            ++it;
        }
    }
};

bool is_combat_candidate(Ref target, Ref self, Ref player, const std::vector<CloneSlot>& clones,
                         bool friendlyFireEnabled, bool humansOnly) {
    if (!valid(target) || same(target, self) || detaching(target)) return false;
    if (same(target, player) && !friendlyFireEnabled) return false;
    for (const auto& clone : clones) {
        if (same(target, clone.actor) && !friendlyFireEnabled) return false;
    }
    return A::DOES_ENTITY_EXIST(target) && (!humansOnly || A::IS_PED_HUMAN(target)) && !g_targets.off_limits(target, self);
}

void resolve_aim_direction(Ref self, float stickRight, float stickUp,
                           float camFx, float camFy, float camRx, float camRy,
                           bool hasForward, float& outDx, float& outDy) {
    if (std::hypot(stickRight, stickUp) > 0.25f) {
        float dx = camFx * stickUp + camRx * stickRight;
        float dy = camFy * stickUp + camRy * stickRight;
        const float len = std::hypot(dx, dy);
        if (len > 0.001f) {
            outDx = dx / len;
            outDy = dy / len;
            return;
        }
    }
    if (hasForward && valid(self)) {
        const Vec3 fwd = A::GET_ENTITY_FORWARD_VECTOR(self);
        if (finite(fwd)) {
            const float len = std::hypot(fwd.x, fwd.y);
            if (len > 0.001f) {
                outDx = fwd.x / len;
                outDy = fwd.y / len;
                return;
            }
        }
    }
    outDx = camFx;
    outDy = camFy;
}

bool is_valid_combat_target(Ref target, Ref self, Vec3 selfPos, float maxRange,
                            Ref player, const std::vector<CloneSlot>& clones, bool hasIsDead,
                            bool friendlyFireEnabled, bool humansOnly = true) {
    if (!is_combat_candidate(target, self, player, clones, friendlyFireEnabled, humansOnly)) return false;
    if ((hasIsDead && A::IS_ENTITY_DEAD(target)) || g_sense.downed(target)) return false;
    const Vec3 tp = A::GET_ENTITY_COORDS(target, true);
    if (!finite(tp)) return false;
    const float d = std::hypot(tp.x - selfPos.x, tp.y - selfPos.y);
    return d >= 0.4f && d <= maxRange;
}

std::vector<Ref> combat_candidates(Ref player, const std::vector<CloneSlot>& clones, bool friendlyFireEnabled) {
    const int total = shvi::world_get_all(SHVI_ENTITY_PED, nullptr, 0);
    std::vector<Ref> peds(static_cast<std::size_t>(std::clamp(total, 0, 4096)) + 16);
    const int count = shvi::world_get_all(SHVI_ENTITY_PED, peds.data(), static_cast<int>(peds.size()));
    peds.resize(std::clamp(count, 0, static_cast<int>(peds.size())));
    if (friendlyFireEnabled) {
        const auto include = [&](Ref actor) {
            if (std::none_of(peds.begin(), peds.end(), [actor](Ref ped) { return same(ped, actor); })) {
                peds.push_back(actor);
            }
        };
        include(player);
        for (const auto& clone : clones) include(clone.actor);
    }
    return peds;
}

Ref find_combat_target(Ref self, Vec3 selfPos, float aimDx, float aimDy, float maxRange,
                       Ref player, const std::vector<CloneSlot>& clones, bool hasIsDead,
                       bool friendlyFireEnabled, Ref excludeTarget = {}, bool humansOnly = true) {
    Ref best{};
    float bestScore = 1e9f;
    for (const Ref p : combat_candidates(player, clones, friendlyFireEnabled)) {
        if (same(p, excludeTarget) || !is_combat_candidate(p, self, player, clones, friendlyFireEnabled, humansOnly)) continue;
        if (hasIsDead && A::IS_ENTITY_DEAD(p)) continue;
        Vec3 tp = A::GET_ENTITY_COORDS(p, true);
        if (!finite(tp)) continue;
        float ox = tp.x - selfPos.x;
        float oy = tp.y - selfPos.y;
        float d = std::hypot(ox, oy);
        if (d < 0.4f || d > maxRange) continue;
        float dot = clampf((ox * aimDx + oy * aimDy) / d, -1.0f, 1.0f);
        float angDeg = std::acos(dot) * (180.0f / kPi);
        // 50-degree forward cone at range, 360-degree close-range threat lock within 6m
        if (angDeg > 50.0f && d > 6.0f) continue;
        float score = angDeg * 1.25f + d * 1.15f;
        if (score < bestScore) {
            bestScore = score;
            best = p;
        }
    }
    return best;
}

// Slowing down over people and drifting onto them, in free aim: only in a fight unless set otherwise.
enum class AimAssist { Firing, Always, Off };
AimAssist g_aimAssist = AimAssist::Firing;   // aim_assist in coop.ini
constexpr std::uint64_t kAssistAfterShotMs = 1200;   // so single shots do not switch it on and off
bool assist_for(bool firing, std::uint64_t& firedMs, std::uint64_t now) {
    if (firing) firedMs = now;
    if (g_aimAssist != AimAssist::Firing) return g_aimAssist == AimAssist::Always;
    return firedMs && now - firedMs < kAssistAfterShotMs;
}

// Aim friction: 1 in the open, down to 0.35 while the free-aim line passes over a person,
// easing back over about a body width either side, so the cursor slows across a target and
// speeds up again past it.
float free_aim_friction(const FreeAim& fa, Vec3 origin, Ref self, Ref player, const std::vector<CloneSlot>& clones,
                        bool hasIsDead, bool friendlyFireEnabled) {
    if (!fa.assist || !finite(origin)) return 1.0f;
    const float cp = std::cos(fa.pitch);
    const Vec3 d{std::cos(fa.yaw) * cp, std::sin(fa.yaw) * cp, std::sin(fa.pitch)};
    float friction = 1.0f;
    for (const Ref p : combat_candidates(player, clones, friendlyFireEnabled)) {
        if (!valid(p) || same(p, self)) continue;
        const Vec3 tp = A::GET_ENTITY_COORDS(p, true);
        if (!finite(tp)) continue;
        const Vec3 v{tp.x - origin.x, tp.y - origin.y, tp.z + 0.2f - origin.z};
        const float t = v.x * d.x + v.y * d.y + v.z * d.z;
        if (t < 1.0f || t > 45.0f) continue;
        const Vec3 off{v.x - d.x * t, v.y - d.y * t, v.z - d.z * t};
        const float perp = std::sqrt(off.x * off.x + off.y * off.y + off.z * off.z);
        const float inner = 0.45f + t * 0.01f, outer = inner * assist_power().width;
        if (perp >= outer) continue;
        // Only the few peds near the line get the fuller checks.
        if (!is_combat_candidate(p, self, player, clones, friendlyFireEnabled, true)) continue;
        if (hasIsDead && A::IS_ENTITY_DEAD(p)) continue;
        const float k = perp <= inner ? 0.0f : (perp - inner) / (outer - inner);
        friction = std::min(friction, assist_power().floor + (1.0f - assist_power().floor) * k * k);
    }
    return friction;
}

// The laser glides: onto whoever the aim help has picked and off again, and longer or shorter when the line
// comes off a near thing onto a far one. It used to jump all the way within one frame.
void show_free_aim(FreeAim& fa, Vec3 origin, Vec3 end, float dt, std::uint64_t now) {
    if (!finite(origin) || !finite(end)) { fa.hit = end; return; }
    const bool helped = valid(fa.helped) && finite(fa.helpAt);
    const Vec3 to = helped ? fa.helpAt : end;
    const Vec3 v{to.x - origin.x, to.y - origin.y, to.z - origin.z};
    const float flat = std::hypot(v.x, v.y), dist = std::max(0.5f, std::hypot(flat, v.z));
    const float yaw = helped ? wrap_pi(std::atan2(v.y, v.x) - fa.yaw) : 0.0f;
    const float pitch = helped ? std::atan2(v.z, flat) - fa.pitch : 0.0f;
    if (now - fa.shownMs > 300 || fa.shownDist <= 0.0f) {
        fa.shownYaw = yaw;
        fa.shownPitch = pitch;
        fa.shownDist = dist;
    } else {
        const float k = 1.0f - std::exp(-9.0f * dt);
        fa.shownYaw = wrap_pi(fa.shownYaw + wrap_pi(yaw - fa.shownYaw) * k);
        fa.shownPitch += (pitch - fa.shownPitch) * k;
        fa.shownDist *= std::pow(dist / fa.shownDist, 1.0f - std::exp((dist < fa.shownDist ? -16.0f : -7.0f) * dt));
    }
    fa.shownMs = now;
    const float y = fa.yaw + fa.shownYaw, p = fa.pitch + fa.shownPitch, flatDist = std::cos(p) * fa.shownDist;
    fa.hit = Vec3{origin.x + std::cos(y) * flatDist, origin.y + std::sin(y) * flatDist, origin.z + std::sin(p) * fa.shownDist};
}

int g_aimSpeedPercent = 100;   // aim_speed in coop.ini

Vec3 update_free_aim(FreeAim& fa, Ref self, Vec3 origin, float stickR, float stickU, float dt, bool hasProbe,
                     float friction = 1.0f) {
    constexpr float kYawRate = 1.9f, kPitchRate = 0.85f, kRange = 45.0f;
    // A small push is for fine aim, a full one for turning round. The line picks up speed gently and stops at once.
    const float push = std::min(1.0f, std::hypot(stickR, stickU));
    const float gain = push > 0.001f ? std::pow(push, 0.8f) * friction * static_cast<float>(g_aimSpeedPercent) / 100.0f : 0.0f;
    const auto ease = [&](float& rate, float want) {
        const bool slower = std::fabs(want) < std::fabs(rate) || want * rate < 0.0f;
        rate += (want - rate) * (1.0f - std::exp((slower ? -28.0f : -10.0f) * dt));
        if (want == 0.0f && std::fabs(rate) < 0.01f) rate = 0.0f;
    };
    ease(fa.yawRate, -stickR * kYawRate * gain);        // stick right turns clockwise seen from above
    ease(fa.pitchRate, stickU * kPitchRate * gain);
    fa.yaw += fa.yawRate * dt;
    if (fa.yaw > kPi) fa.yaw -= 2.0f * kPi;
    if (fa.yaw < -kPi) fa.yaw += 2.0f * kPi;
    fa.pitch = clampf(fa.pitch + fa.pitchRate * dt, -0.7f, 0.6f);
    const float cp = std::cos(fa.pitch);
    Vec3 end{origin.x + std::cos(fa.yaw) * cp * kRange, origin.y + std::sin(fa.yaw) * cp * kRange,
             origin.z + std::sin(fa.pitch) * kRange};
    if (hasProbe && finite(origin)) {
        const RayHit r = ask_ray(kRayFreeAim, self, origin, end, -1, self);
        fa.onEntity = r.hit ? r.entity : Ref{};
        if (r.hit && finite(r.at)) end = r.at;
    }
    fa.origin = origin;
    show_free_aim(fa, origin, end, dt, now_ms());
    fa.laser = true;
    return end;
}

// A fresh aim ignores where the shooter last faced: targets visible on screen first,
// closest first among them. Peds already fighting rank slightly ahead of bystanders.
struct AimPriority {
    bool screen = false;   // GET_SCREEN_COORD_FROM_WORLD_COORD
    bool combat = false;   // IS_PED_IN_COMBAT (null-safe on any ped)
};

bool target_screen_pos(bool hasScreen, Vec3 tp, float& sx, float& sy) {
    sx = sy = 0.0f;
    return hasScreen && A::GET_SCREEN_COORD_FROM_WORLD_COORD(Vec3{tp.x, tp.y, tp.z + 0.3f},
                                                              shvi_p2u(&sx), shvi_p2u(&sy)) &&
        sx >= 0.02f && sx <= 0.98f && sy >= 0.02f && sy <= 0.98f;
}

Ref find_priority_target(Ref self, Vec3 selfPos, float maxRange, Ref player, const std::vector<CloneSlot>& clones,
                         bool hasIsDead, bool friendlyFireEnabled, bool humansOnly, AimPriority prio) {
    constexpr float kOffScreenPenalty = 1000.0f;   // off-screen only when nothing is visible
    constexpr float kNotFightingPenalty = 6.0f;
    Ref best{};
    float bestScore = 1e9f;
    for (const Ref p : combat_candidates(player, clones, friendlyFireEnabled)) {
        if (!is_combat_candidate(p, self, player, clones, friendlyFireEnabled, humansOnly)) continue;
        if (hasIsDead && A::IS_ENTITY_DEAD(p)) continue;
        const Vec3 tp = A::GET_ENTITY_COORDS(p, true);
        if (!finite(tp)) continue;
        const float d = std::hypot(tp.x - selfPos.x, tp.y - selfPos.y);
        if (d < 0.4f || d > maxRange) continue;
        float score = d;
        float sx, sy;
        if (prio.screen && !target_screen_pos(true, tp, sx, sy)) score += kOffScreenPenalty;
        if (prio.combat && !A::IS_PED_IN_COMBAT(p, self)) score += kNotFightingPenalty;
        if (score < bestScore) {
            bestScore = score;
            best = p;
        }
    }
    return best;
}

// Who to lock onto: somebody in front, where the shooter faces or points the stick. The lock never turns
// anyone around on its own. Angle counts most, then distance; people fighting the team and people on
// screen come first, and nobody who is down or behind a wall is picked at all.
Ref pick_lock(Ref self, Vec3 selfPos, float dx, float dy, float maxRange, float maxDeg, Ref player,
              const std::vector<CloneSlot>& clones, bool hasIsDead, bool friendlyFireEnabled, bool humansOnly,
              AimPriority prio, bool threatsOnly = false, bool onScreenOnly = false, Ref prefer = {}) {
    Ref best{};
    float bestScore = 1e9f;
    for (const Ref p : combat_candidates(player, clones, friendlyFireEnabled)) {
        if (!valid(p) || same(p, self)) continue;
        const Vec3 tp = A::GET_ENTITY_COORDS(p, true);
        if (!finite(tp)) continue;
        const float ox = tp.x - selfPos.x, oy = tp.y - selfPos.y, d = std::hypot(ox, oy);
        if (d < 0.4f || d > maxRange) continue;
        const float deg = std::acos(clampf((ox * dx + oy * dy) / d, -1.0f, 1.0f)) * (180.0f / kPi);
        if (deg > maxDeg) continue;
        if (!is_combat_candidate(p, self, player, clones, friendlyFireEnabled, humansOnly)) continue;
        if ((hasIsDead && A::IS_ENTITY_DEAD(p)) || g_sense.downed(p) || g_sense.hidden(self, p)) continue;
        const bool threat = g_sense.threat(p);
        if (threatsOnly && !threat) continue;
        // The way the gun points counts most; somebody after the team is worth being about 35 degrees further off.
        float score = deg * 0.9f + d * 0.5f;
        if (!threat) score += 30.0f;
        if (valid(prefer) && same(p, prefer)) score -= 15.0f;   // back to the one from a moment ago
        float sx, sy;
        if (prio.screen && !target_screen_pos(true, tp, sx, sy)) {
            if (onScreenOnly) continue;
            score += 25.0f;
        }
        if (score < bestScore) { bestScore = score; best = p; }
    }
    return best;
}

// For the log: who was around when the gun came up, and why nobody (or who) was locked onto.
void log_pick(Ref self, Vec3 selfPos, float dx, float dy, float maxRange, Ref player, const std::vector<CloneSlot>& clones,
              bool hasIsDead, bool friendlyFireEnabled, bool humansOnly, Ref picked) {
    static int left = 80;
    if (left <= 0 || !finite(selfPos)) return;
    --left;
    int near = 0, barred = 0, down = 0, hidden = 0;
    float closest = 999.0f, closestDeg = 0.0f;
    for (const Ref p : combat_candidates(player, clones, friendlyFireEnabled)) {
        if (!valid(p) || same(p, self)) continue;
        const Vec3 tp = A::GET_ENTITY_COORDS(p, true);
        const float ox = tp.x - selfPos.x, oy = tp.y - selfPos.y, d = std::hypot(ox, oy);
        if (!finite(tp) || d < 0.4f || d > maxRange) continue;
        ++near;
        if (!is_combat_candidate(p, self, player, clones, friendlyFireEnabled, humansOnly)) ++barred;
        else if ((hasIsDead && A::IS_ENTITY_DEAD(p)) || g_sense.downed(p)) ++down;
        else if (g_sense.hidden(self, p)) ++hidden;
        else if (d < closest) {
            closest = d;
            closestDeg = std::acos(clampf((ox * dx + oy * dy) / d, -1.0f, 1.0f)) * (180.0f / kPi);
        }
    }
    char line[200];
    std::snprintf(line, sizeof(line), "story_probe: %s aims: %s (%d near, %d barred, %d down, %d hidden; closest open %.0f m, %.0f deg)",
                  same(self, player) ? "P1" : "teammate", valid(picked) ? "locked" : "nobody to lock onto", near, barred, down, hidden,
                  closest < 999.0f ? closest : -1.0f, closestDeg);
    shvi::api()->log(line);
}

// The person a free-aimed line is meant for: within a few degrees sideways (more when close), and generous
// up and down, as the shared camera hides height. Keeps the one it has a little longer than it takes a new one.
Ref free_aim_target(FreeAim& fa, Vec3 origin, Ref self, Ref player, const std::vector<CloneSlot>& clones,
                    bool hasIsDead, bool friendlyFireEnabled, float maxDeg) {
    if (!finite(origin)) return {};
    Ref best{};
    float bestScore = 1.0f;
    bool bestThreat = false;
    for (const Ref p : combat_candidates(player, clones, friendlyFireEnabled)) {
        if (!valid(p) || same(p, self)) continue;
        const Vec3 tp = A::GET_ENTITY_COORDS(p, true);
        if (!finite(tp)) continue;
        const float dx = tp.x - origin.x, dy = tp.y - origin.y, d = std::hypot(dx, dy);
        if (d < 0.6f || d > 60.0f) continue;
        const bool kept = same(p, fa.helped);
        const bool threat = g_sense.threat(p);
        if (bestThreat && !threat) continue;
        // Somebody who is not after the team has to be aimed at much more exactly.
        const float limit = std::max(maxDeg * (threat ? 1.0f : 0.4f) * kPi / 180.0f, std::asin(std::min(1.0f, (threat ? 0.6f : 0.4f) / d))) *
            (kept ? 1.4f : 1.0f);
        const float off = std::fabs(wrap_pi(std::atan2(dy, dx) - fa.yaw));
        if (off > limit || std::fabs(std::atan2(tp.z + 0.2f - origin.z, d) - fa.pitch) > 0.35f) continue;
        if (!is_combat_candidate(p, self, player, clones, friendlyFireEnabled, true)) continue;
        if ((hasIsDead && A::IS_ENTITY_DEAD(p)) || g_sense.downed(p) || g_sense.hidden(self, p)) continue;
        const float score = off / limit * 0.9f - (kept ? 0.2f : 0.0f) + d * 0.001f;
        if (score < bestScore || (threat && !bestThreat)) { bestScore = score; best = p; bestThreat = threat; }
    }
    return best;
}

// Where on a person to put the shot: the chest at first, then the head once the aim has settled on them.
// Shotguns and long shots stay on the chest. Bones are read afresh every time: people move and get up.
constexpr std::uint64_t kSettleMs = 300;
struct VitalAim {
    struct Aim { Ref target{}; std::uint64_t sinceMs = 0, seenMs = 0; bool head = false; };
    bool bones = false, human = false;
    std::unordered_map<std::uint64_t, Aim> aims;

    static std::optional<Vec3> bone(Ref ped, std::uint32_t name, Vec3 base) {
        const std::int32_t index = A::GET_ENTITY_BONE_INDEX_BY_NAME(ped, static_cast<std::int32_t>(name));
        if (index < 0) return {};
        const Vec3 p = A::GET_WORLD_POSITION_OF_ENTITY_BONE(ped, index);
        if (!finite(p) || dist_sq(p, base) >= 4.0f || dist_sq(p, base) == 0 || (p.x == 0 && p.y == 0 && p.z == 0)) return {};
        return p;
    }
    Vec3 spot(Ref self, Ref target, Vec3 middle, Vec3 from, std::uint64_t now, bool chestOnly = false) {
        if (aims.size() > 32) aims.clear();
        Aim& a = aims[TargetRules::key(self)];
        if (!same(a.target, target) || now - a.seenMs > 700) a = {target, now, now, false};
        a.seenMs = now;
        a.head = false;
        if (!bones || !finite(middle) || (human && !A::IS_PED_HUMAN(target))) return middle;
        const Vec3 base = A::GET_ENTITY_COORDS(target, true);
        if (!finite(base)) return middle;
        if (!chestOnly && now - a.sinceMs >= kSettleMs && finite(from) && dist_sq(from, base) < 45.0f * 45.0f)
            if (const auto head = bone(target, joaat("skel_head"), base)) {
                a.head = true;
                return {head->x, head->y, head->z + 0.06f};   // the bone is at the base of the skull
            }
        for (const std::uint32_t name : {joaat("skel_spine3"), joaat("skel_spine2")})
            if (const auto chest = bone(target, name, base)) return *chest;
        return middle;
    }
    bool on_head(Ref self, Ref target, std::uint64_t now) const {
        const auto it = aims.find(TargetRules::key(self));
        return it != aims.end() && it->second.head && now - it->second.seenMs < 200 && same(it->second.target, target);
    }
    void chest_only(Ref self, bool shotgun) { shotguns[TargetRules::key(self)] = shotgun; }
    bool shotgun(Ref self) const {
        const auto it = shotguns.find(TargetRules::key(self));
        return it != shotguns.end() && it->second;
    }
    std::unordered_map<std::uint64_t, bool> shotguns;
};
VitalAim g_vitals;

// Free aim with help: the shot goes to a vital spot of whoever the line is on. The line only drifts after
// them slowly while the stick rests; it never jumps to anybody.
Vec3 help_free_aim(FreeAim& fa, Vec3 end, Vec3 origin, Ref self, float stick, float dt, Ref player,
                   const std::vector<CloneSlot>& clones, bool hasIsDead, bool friendlyFireEnabled, float maxDeg) {
    if (!fa.assist) { fa.helped = {}; return end; }
    fa.helped = free_aim_target(fa, origin, self, player, clones, hasIsDead, friendlyFireEnabled,
                                maxDeg * assist_power().reach);
    if (!valid(fa.helped)) return end;
    if (g_sense.lost(self, A::GET_ENTITY_COORDS(self, true), fa.helped) || g_sense.blocked(self, fa.helped)) {
        fa.helped = {};
        return end;
    }
    const Vec3 tp = A::GET_ENTITY_COORDS(fa.helped, true);
    if (!finite(tp)) return end;
    const Vec3 at = g_vitals.spot(self, fa.helped, Vec3{tp.x, tp.y, tp.z + 0.25f}, origin, now_ms(), g_vitals.shotgun(self));
    if (stick < assist_power().stick) {
        const float step = assist_power().drift * dt;
        fa.yaw = wrap_pi(fa.yaw + clampf(wrap_pi(std::atan2(at.y - origin.y, at.x - origin.x) - fa.yaw), -step, step));
        fa.pitch = clampf(fa.pitch + clampf(std::atan2(at.z - origin.z, std::hypot(at.x - origin.x, at.y - origin.y)) - fa.pitch,
                                            -step, step), -0.7f, 0.6f);
    }
    fa.onEntity = fa.helped;
    fa.helpAt = at;   // the laser follows, see show_free_aim
    return at;
}

// In a car the line turns with the car: pointed out of the back it stays there through a corner.
void turn_with_car(FreeAim& fa, Ref car, std::uint64_t now) {
    const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(car);
    if (!finite(f) || std::hypot(f.x, f.y) < 0.01f) return;
    const float yaw = std::atan2(f.y, f.x);
    if (same(fa.car, car)) fa.yaw = wrap_pi(fa.yaw + wrap_pi(yaw - fa.carYaw));
    else if (!fa.aimed || valid(fa.car)) {   // another car, or never pointed anywhere: straight ahead
        fa.yaw = yaw;
        fa.pitch = 0.0f;
    }
    fa.aimed = true;
    fa.car = car;
    fa.carYaw = yaw;
    fa.carMs = now;
}

float car_yaw(Ref car) {
    const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(car);
    return finite(f) ? std::atan2(f.y, f.x) : 0.0f;
}

// Swings the line to where the left stick points, seen from the car. It stays there when the stick is let go;
// the right stick does the fine work. After turn_with_car.
bool steer_by_stick(FreeAim& fa, float right, float fwd, float dt) {
    if (std::hypot(right, fwd) < 0.5f) return false;
    const float want = wrap_pi(fa.carYaw - std::atan2(right, fwd));
    fa.yaw = wrap_pi(fa.yaw + wrap_pi(want - fa.yaw) * (1.0f - std::exp(-9.0f * dt)));
    fa.pitch -= fa.pitch * (1.0f - std::exp(-2.0f * dt));
    return true;
}

Ref switch_aim_target_directional(Ref currentLock, int dir, Ref self, Vec3 selfPos,
                                  float camRx, float camRy, float maxRange,
                                  Ref player, const std::vector<CloneSlot>& clones, bool hasIsDead,
                                  bool friendlyFireEnabled, bool humansOnly = true, AimPriority prio = {}) {
    // Step through what the player can see, left to right on screen. Fall back to the
    // camera-right projection only when nothing is on screen.
    if (prio.screen) {
        std::vector<std::pair<float, Ref>> visible;
        for (const Ref p : combat_candidates(player, clones, friendlyFireEnabled)) {
            if (!is_combat_candidate(p, self, player, clones, friendlyFireEnabled, humansOnly)) continue;
            if (hasIsDead && A::IS_ENTITY_DEAD(p)) continue;
            const Vec3 tp = A::GET_ENTITY_COORDS(p, true);
            if (!finite(tp)) continue;
            const float d = std::hypot(tp.x - selfPos.x, tp.y - selfPos.y);
            if (d < 0.4f || d > maxRange) continue;
            if (!same(p, currentLock) && (g_sense.downed(p) || g_sense.hidden(self, p))) continue;
            float sx, sy;
            if (target_screen_pos(true, tp, sx, sy)) visible.push_back({sx, p});
        }
        // With somebody after the team in view, only those are stepped through.
        const auto wanted = [&](const auto& v) { return !same(v.second, currentLock) && g_sense.threat(v.second); };
        if (std::any_of(visible.begin(), visible.end(), wanted))
            visible.erase(std::remove_if(visible.begin(), visible.end(), [&](const auto& v) {
                return !same(v.second, currentLock) && !g_sense.threat(v.second); }), visible.end());
        if (!visible.empty()) {
            std::sort(visible.begin(), visible.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
            float curX = 0.5f;
            bool found = false;
            for (const auto& v : visible) {
                if (valid(currentLock) && same(v.second, currentLock)) { curX = v.first; found = true; break; }
            }
            if (!found && valid(currentLock) && A::DOES_ENTITY_EXIST(currentLock)) {
                float sx, sy;
                const Vec3 cp = A::GET_ENTITY_COORDS(currentLock, true);
                if (finite(cp) && target_screen_pos(true, cp, sx, sy)) curX = sx;
            }
            // Next target strictly to that side; wrap around at the screen edge.
            if (dir >= 0) {
                for (const auto& v : visible)
                    if (v.first > curX + 0.001f && !same(v.second, currentLock)) return v.second;
                return same(visible.front().second, currentLock) && visible.size() > 1 ? visible[1].second
                                                                                     : visible.front().second;
            }
            for (auto it = visible.rbegin(); it != visible.rend(); ++it)
                if (it->first < curX - 0.001f && !same(it->second, currentLock)) return it->second;
            return same(visible.back().second, currentLock) && visible.size() > 1
                ? visible[visible.size() - 2].second : visible.back().second;
        }
    }
    std::vector<std::pair<float, Ref>> candidates;
    for (const Ref p : combat_candidates(player, clones, friendlyFireEnabled)) {
        if (!is_combat_candidate(p, self, player, clones, friendlyFireEnabled, humansOnly)) continue;
        if (hasIsDead && A::IS_ENTITY_DEAD(p)) continue;
        const Vec3 tp = A::GET_ENTITY_COORDS(p, true);
        if (!finite(tp)) continue;
        const float ox = tp.x - selfPos.x;
        const float oy = tp.y - selfPos.y;
        const float d = std::hypot(ox, oy);
        if (d < 0.4f || d > maxRange) continue;
        if (!same(p, currentLock) && (g_sense.downed(p) || g_sense.hidden(self, p))) continue;
        // Project onto camera-right axis so dir=+1 moves right on screen and dir=-1 moves left
        const float screenProj = ox * camRx + oy * camRy;
        candidates.push_back({screenProj, p});
    }
    if (candidates.empty()) return {};
    std::sort(candidates.begin(), candidates.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    int curIdx = -1;
    for (int i = 0; i < static_cast<int>(candidates.size()); ++i) {
        if (valid(currentLock) && same(candidates[static_cast<std::size_t>(i)].second, currentLock)) {
            curIdx = i;
            break;
        }
    }
    const int count = static_cast<int>(candidates.size());
    if (curIdx < 0) return candidates[0].second;
    const int nextIdx = ((curIdx + (dir >= 0 ? 1 : -1)) % count + count) % count;
    return candidates[static_cast<std::size_t>(nextIdx)].second;
}

Ref update_aim_lock(Ref& currentLock, bool& stickHeld, Ref self, Vec3 selfPos,
                    float stickRight, float stickUp, float camFx, float camFy, float camRx, float camRy,
                    float maxRange, Ref player, const std::vector<CloneSlot>& clones,
                    bool hasForward, bool hasIsDead, bool friendlyFireEnabled, bool humansOnly,
                    float& outAimDx, float& outAimDy, int manualSwitchDir = 0,
                    bool freshAim = false, AimPriority prio = {}, const float* lastYaw = nullptr, Ref prefer = {}) {
    resolve_aim_direction(self, stickRight, stickUp, camFx, camFy, camRx, camRy, hasForward, outAimDx, outAimDy);
    if (freshAim && lastYaw && std::hypot(stickRight, stickUp) <= 0.25f) {
        outAimDx = std::cos(*lastYaw);
        outAimDy = std::sin(*lastYaw);
    }
    if (!lastYaw) prefer = {};
    if (freshAim) {
        Ref first = pick_lock(self, selfPos, outAimDx, outAimDy, maxRange, 55.0f, player, clones, hasIsDead,
                              friendlyFireEnabled, humansOnly, prio, false, false, prefer);
        // Nobody ahead: somebody after the team in view, then anybody, as the body often points a little elsewhere.
        if (!valid(first) && prio.screen)
            first = pick_lock(self, selfPos, outAimDx, outAimDy, maxRange, 110.0f, player, clones, hasIsDead,
                              friendlyFireEnabled, humansOnly, prio, true, true);
        if (!valid(first) && prio.screen)
            first = pick_lock(self, selfPos, outAimDx, outAimDy, maxRange, 110.0f, player, clones, hasIsDead,
                              friendlyFireEnabled, humansOnly, prio, false, true);
        // Still nobody: somebody close to the side who is fighting the team.
        if (!valid(first))
            first = pick_lock(self, selfPos, outAimDx, outAimDy, std::min(maxRange, 12.0f), 100.0f, player, clones, hasIsDead,
                              friendlyFireEnabled, humansOnly, prio, true);
        log_pick(self, selfPos, outAimDx, outAimDy, maxRange, player, clones, hasIsDead, friendlyFireEnabled, humansOnly, first);
        currentLock = first;
        stickHeld = std::hypot(stickRight, stickUp) >= 0.4f;
        if (valid(first)) return currentLock;
    }
    const bool lockValid = is_valid_combat_target(
        currentLock, self, selfPos, maxRange + 4.0f, player, clones, hasIsDead, friendlyFireEnabled, humansOnly) &&
        !g_sense.lost(self, selfPos, currentLock);
    const float magnitude = std::hypot(stickRight, stickUp);
    if (magnitude < 0.4f) stickHeld = false;
    const bool flick = magnitude > 0.72f && !stickHeld;
    if (flick) stickHeld = true;
    if (!lockValid) currentLock = {};
    if (!lockValid && manualSwitchDir == 0) {
        // Target lost (killed, down, behind a wall, out of range). The gun stays where it is for a moment
        // (see hand_over), then goes on to the next one near there (see next_target).
        return currentLock;
    }
    if (manualSwitchDir != 0) {
        const Ref switched = switch_aim_target_directional(
            currentLock, manualSwitchDir, self, selfPos, camRx, camRy, maxRange, player, clones,
            hasIsDead, friendlyFireEnabled, humansOnly, prio);
        if (valid(switched)) {
            currentLock = switched;
        }
        return currentLock;
    }
    // Allow flicking the right stick left/right to switch to another target
    if (flick) {
        const Ref switched = std::fabs(stickRight) >= 0.55f
            ? switch_aim_target_directional(currentLock, stickRight >= 0.0f ? 1 : -1,
                                            self, selfPos, camRx, camRy, maxRange, player, clones,
                                            hasIsDead, friendlyFireEnabled, humansOnly, prio)
            : find_combat_target(self, selfPos, outAimDx, outAimDy, maxRange, player, clones,
                                 hasIsDead, friendlyFireEnabled, currentLock, humansOnly);
        if (valid(switched)) {
            currentLock = switched;
        }
    }
    return currentLock;
}

// The lock is over, or nobody was there to lock onto: the gun stays on the same spot, with only a crosshair.
void hand_over(FreeAim& fa, Ref last, Vec3 from, float dx, float dy) {
    if (valid(last) && A::DOES_ENTITY_EXIST(last)) {
        const Vec3 at = A::GET_ENTITY_COORDS(last, true);
        if (finite(at) && std::hypot(at.x - from.x, at.y - from.y) > 0.5f) { dx = at.x - from.x; dy = at.y - from.y; }
    }
    fa.start(dx, dy);
    fa.nextPickMs = now_ms() + (valid(last) ? 180 : 0);
    fa.afterThreat = valid(last) && fa.lockThreat;
}

// Auto aim with nobody locked: the next one near where the gun points. Whoever is after the team comes first
// and may be further off. After a fight with those, people who have nothing to do with it are left alone.
Ref next_target(FreeAim& fa, Ref self, Vec3 selfPos, float stick, float maxRange, Ref player, const std::vector<CloneSlot>& clones,
                bool hasIsDead, bool friendlyFireEnabled, bool humansOnly, AimPriority prio, std::uint64_t now) {
    if (!fa.on || fa.picked || stick >= 0.3f || now < fa.nextPickMs) return {};
    fa.nextPickMs = now + 100;
    const float dx = std::cos(fa.yaw), dy = std::sin(fa.yaw);
    Ref next = pick_lock(self, selfPos, dx, dy, maxRange, 80.0f, player, clones, hasIsDead, friendlyFireEnabled, humansOnly, prio, true);
    if (!valid(next) && !fa.afterThreat)
        next = pick_lock(self, selfPos, dx, dy, maxRange, 45.0f, player, clones, hasIsDead, friendlyFireEnabled, humansOnly, prio,
                         false, prio.screen);
    if (valid(next)) fa.on = false;
    return next;
}

// Auto aim with nobody locked (R3 not pressed): moving the crosshair onto somebody locks on.
bool lock_again(FreeAim& fa, Ref& lock, bool& stickHeld, float stick) {
    if (fa.picked || !valid(fa.helped) || stick < 0.2f) return false;
    lock = fa.helped;
    fa.on = false;
    stickHeld = true;   // the same push must not flick on to the next one
    return true;
}

// Share one pose sample across shooters, tasks and reticles. Never retain a
// skeleton index across ticks: borrowing an appearance can change the rig.
struct TeamAimFrame {
    bool bones;
    struct Sample { Ref actor; Vec3 point; };
    std::array<Sample, kMaxClones + 1> samples{};
    std::size_t count = 0;

    Vec3 resolve(Ref target) {
        for (std::size_t i = 0; i < count; ++i)
            if (same(samples[i].actor, target)) return samples[i].point;
        const Vec3 base = A::GET_ENTITY_COORDS(target, true);
        if (!finite(base)) return base;
        Vec3 point{base.x, base.y, base.z + 0.25f};
        if (bones) {
            static const auto spine = static_cast<std::int32_t>(joaat("skel_spine2"));
            static const auto head = static_cast<std::int32_t>(joaat("skel_head"));
            for (auto name : {spine, head}) {
                const auto index = A::GET_ENTITY_BONE_INDEX_BY_NAME(target, name);
                if (index < 0) continue;
                const Vec3 p = A::GET_WORLD_POSITION_OF_ENTITY_BONE(target, index);
                if (!finite(p) || dist_sq(p, base) >= 4.0f ||
                    (p.x == 0 && p.y == 0 && p.z == 0) || dist_sq(p, base) == 0) continue;
                // On rigs without the spine joint, estimate mid-body, never aim at the head.
                point = name == spine ? p : Vec3{(base.x + p.x) * 0.5f,
                    (base.y + p.y) * 0.5f, (base.z + p.z) * 0.5f};
                break;
            }
        }
        if (count < samples.size()) samples[count++] = {target, point};
        return point;
    }
};

bool aim_task_moved(Vec3 point, Vec3 previous, bool teammate) {
    const float dz = std::fabs(point.z - previous.z);
    // Refresh a posture change without restarting the task for every walking bob.
    return (teammate && dz > 0.15f) ||
        std::fabs(point.x - previous.x) + std::fabs(point.y - previous.y) + dz > 1.0f;
}

Vec3 npc_aim_point(Ref target, bool hasHumanPed) {
    const Vec3 tp = A::GET_ENTITY_COORDS(target, true);
    if (!finite(tp)) return tp;
    // Animals (dogs, etc.) are low to the ground: GET_ENTITY_COORDS is already their torso center.
    // Adding +0.35m aimed right over a dog's back! Use +0.0m for non-humans and +0.25m for humans.
    const float zOffset = (hasHumanPed && !A::IS_PED_HUMAN(target)) ? 0.0f : 0.25f;
    return Vec3{tp.x, tp.y, tp.z + zOffset};
}

struct PlayerShotOrigin {
    bool weaponEntity;
    bool bones;
    enum class Source { Unknown, Muzzle, Weapon, Hand, Fallback };
    Source last = Source::Unknown;

    Vec3 resolve(Ref actor) {
        const Vec3 base = A::GET_ENTITY_COORDS(actor, true);
        const auto use = [&](Source source, Vec3 point) {
            if (last != source) {
                last = source;
                shvi::api()->log(source == Source::Muzzle ? "story_probe: P1 origin: muzzle" :
                                 source == Source::Weapon ? "story_probe: P1 origin: weapon entity" :
                                 source == Source::Hand ? "story_probe: P1 origin: right hand" :
                                                         "story_probe: P1 origin: attachment unavailable");
            }
            return point;
        };
        const auto nearby = [&](Vec3 pos) {
            return finite(pos) && dist_sq(pos, base) < 6.25f && dist_sq(pos, base) > 0.001f;
        };
        const auto bone = [&](Ref entity, const char* name) -> std::optional<Vec3> {
            if (!bones) return {};
            const auto index = A::GET_ENTITY_BONE_INDEX_BY_NAME(entity, static_cast<std::int32_t>(joaat(name)));
            if (index < 0) return {};
            const auto point = A::GET_WORLD_POSITION_OF_ENTITY_BONE(entity, index);
            if (!nearby(point)) return {};
            return point;
        };
        if (weaponEntity) {
            const auto weapon = A::GET_CURRENT_PED_WEAPON_ENTITY_INDEX(actor, 0);
            if (valid(weapon) && !same(actor, weapon) && A::DOES_ENTITY_EXIST(weapon)) {
                if (auto muzzle = bone(weapon, "gun_muzzle")) return use(Source::Muzzle, *muzzle);
                const auto point = A::GET_ENTITY_COORDS(weapon, true);
                if (nearby(point)) return use(Source::Weapon, point);
            }
        }
        if (auto hand = bone(actor, "skel_r_hand")) return use(Source::Hand, *hand);
        return use(Source::Fallback, {base.x, base.y, base.z + 0.55f});
    }
};

// Where a laser should leave the gun: the muzzle bone, the weapon, the right hand, else chest height.
Vec3 gun_point(Ref actor, bool weaponEntity, bool bones) {
    const Vec3 base = A::GET_ENTITY_COORDS(actor, true);
    const auto nearby = [&](Vec3 p) { return finite(p) && dist_sq(p, base) < 6.25f && dist_sq(p, base) > 0.001f; };
    const auto bone = [&](Ref entity, const char* name, Vec3& out) {
        if (!bones) return false;
        const auto index = A::GET_ENTITY_BONE_INDEX_BY_NAME(entity, static_cast<std::int32_t>(joaat(name)));
        if (index < 0) return false;
        out = A::GET_WORLD_POSITION_OF_ENTITY_BONE(entity, index);
        return nearby(out);
    };
    Vec3 p{};
    if (weaponEntity) {
        const auto weapon = A::GET_CURRENT_PED_WEAPON_ENTITY_INDEX(actor, 0);
        if (valid(weapon) && !same(actor, weapon) && A::DOES_ENTITY_EXIST(weapon)) {
            if (bone(weapon, "gun_muzzle", p)) return p;
            p = A::GET_ENTITY_COORDS(weapon, true);
            if (nearby(p)) return p;
        }
    }
    if (bone(actor, "skel_r_hand", p)) return p;
    return Vec3{base.x, base.y, base.z + 0.45f};
}

void emit_bullet_ray(Ref shooter, std::uint32_t weaponHash, Vec3 from, Vec3 aimPos,
                     bool hasShootIgnore, bool hasShootBullet, bool attached = false, bool omitOwner = false,
                     bool audible = true) {
    // Extend ray 1.5m through the target center so it reliably connects with small or moving peds
    float dx = aimPos.x - from.x, dy = aimPos.y - from.y, dz = aimPos.z - from.z;
    float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    Vec3 to = aimPos;
    if (len > 0.05f) {
        const float ux = dx / len, uy = dy / len, uz = dz / len;
        // Clamp start offset proportionally to distance so close-range animals (e.g. dogs <1m) are never skipped
        const float startOff = attached ? 0.0f : std::min(0.55f, len * 0.25f);
        from = Vec3{from.x + ux * startOff, from.y + uy * startOff, from.z + uz * startOff};
        to = Vec3{aimPos.x + ux * 1.5f, aimPos.y + uy * 1.5f, aimPos.z + uz * 1.5f};
    }
    const Ref owner = omitOwner ? Ref{} : shooter;
    if (hasShootIgnore) {
        A::SHOOT_SINGLE_BULLET_BETWEEN_COORDS_IGNORE_ENTITY(
            from, to, 35, true, weaponHash, owner, audible, 250.0f, !audible, shooter, Ref{});
    } else if (hasShootBullet) {
        A::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(
            from, to, 35, true, weaponHash, owner, false, 250.0f, !audible);
    }
}

void fire_assisted_bullet(PlayerShotOrigin& origin, Ref shooter, std::uint32_t weaponHash, Vec3 aimPos,
                          std::uint64_t& lastShotMs, std::uint64_t now,
                          bool hasWpnGroup, bool hasShootIgnore, bool hasShootBullet, bool omitOwner = false,
                          const Vec3* fromOverride = nullptr) {
    if ((!hasShootIgnore && !hasShootBullet) || !valid(shooter) || !is_firearm_weapon(weaponHash)) return;
    if (g_targets.blocks_shot(shooter, fromOverride && finite(*fromOverride) ? *fromOverride : origin.resolve(shooter), aimPos, Ref{})) return;
    std::uint64_t intervalMs = 200;
    int pellets = 1;
    float spread = 0.0f;
    if (hasWpnGroup) {
        const std::uint32_t grp = A::GET_WEAPONTYPE_GROUP(weaponHash);
        if (grp == joaat("GROUP_SMG")) { intervalMs = 95; }
        else if (grp == joaat("GROUP_MG")) { intervalMs = 105; }
        else if (grp == joaat("GROUP_RIFLE")) { intervalMs = 135; }
        else if (grp == joaat("GROUP_SHOTGUN")) { intervalMs = 800; pellets = 5; spread = 0.04f; }
        else if (grp == joaat("GROUP_SNIPER")) { intervalMs = 1100; }
        else if (grp == joaat("GROUP_PISTOL")) { intervalMs = 260; }
    }
    if (now - lastShotMs < intervalMs) return;
    lastShotMs = now;

    const Vec3 from = fromOverride && finite(*fromOverride) ? *fromOverride : origin.resolve(shooter);
    if (!finite(from)) return;
    for (int i = 0; i < pellets; ++i) {
        Vec3 to = aimPos;
        if (spread > 0.0f) {
            float dist = std::hypot(aimPos.x - from.x, aimPos.y - from.y);
            float r = spread * dist;
            to.x += r * (static_cast<float>(std::rand() % 200) / 100.0f - 1.0f);
            to.y += r * (static_cast<float>(std::rand() % 200) / 100.0f - 1.0f);
            to.z += r * 0.5f * (static_cast<float>(std::rand() % 200) / 100.0f - 1.0f);
        }
        emit_bullet_ray(shooter, weaponHash, from, to, hasShootIgnore, hasShootBullet,
                        origin.last != PlayerShotOrigin::Source::Fallback, omitOwner);
    }
}

// The host reads which weapon a loose gun is (VI_COOP_OBJECT_WEAPON). Without it the mod learns it:
// whatever an armed character holds shows which model belongs to which weapon, and who carried what.
struct SeenArmedPed {
    Ref ped{};
    std::uint32_t weapon = 0;
    std::uint64_t ms = 0;
};
std::unordered_map<std::uint32_t, std::uint32_t> g_weaponModels;   // object model -> weapon
std::vector<SeenArmedPed> g_armedPeds;

std::uint32_t weapon_of_object(Ref obj) {
    if (g_exactWeapons) {
        const auto weapon = static_cast<std::uint32_t>(
            shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_OBJECT_WEAPON"), obj.lo, obj.hi, std::int32_t{0}));
        if (weapon) return weapon;
    }
    const std::uint32_t model = A::GET_ENTITY_MODEL(obj);
    const auto it = dispatched() ? g_weaponModels.find(model) : g_weaponModels.end();
    return it == g_weaponModels.end() ? 0u : it->second;
}

void learn_armed_peds(Vec3 around, std::uint64_t now, bool hasGetCurWpn, bool hasHeldWpn, bool hasWpnEnt, bool hasIsDead) {
    std::vector<Ref> peds(256);
    const int n = shvi::world_get_all(SHVI_ENTITY_PED, peds.data(), static_cast<int>(peds.size()));
    for (int i = 0; i < n && i < static_cast<int>(peds.size()); ++i) {
        const Ref ped = peds[i];
        if (!valid(ped) || !A::DOES_ENTITY_EXIST(ped)) continue;
        const Vec3 at = A::GET_ENTITY_COORDS(ped, true);
        if (!finite(at) || dist_sq(at, around) > 45.0f * 45.0f) continue;
        if (hasIsDead && A::IS_ENTITY_DEAD(ped)) continue;
        std::uint32_t weapon = clone_current_weapon(ped, hasGetCurWpn, hasHeldWpn);
        const bool inHand = is_firearm_weapon(weapon);
        if (!inHand) weapon = A::GET_BEST_PED_WEAPON(ped, false, true);   // holstered: still on the body later
        if (!is_firearm_weapon(weapon) || weapon == 0xAFEF2A99u) continue;
        if (!named_weapon(weapon) && g_seenWeapons.size() < 64 &&
            std::find(g_seenWeapons.begin(), g_seenWeapons.end(), weapon) == g_seenWeapons.end()) {
            if (weapon_kind(weapon, true) == WeaponKind::Other) continue;   // animals, tools
            g_seenWeapons.push_back(weapon);
        }
        const auto seen = std::find_if(g_armedPeds.begin(), g_armedPeds.end(),
                                       [&](const SeenArmedPed& s) { return same(s.ped, ped); });
        if (seen != g_armedPeds.end()) { seen->weapon = weapon; seen->ms = now; }
        else g_armedPeds.push_back({ped, weapon, now});
        if (!hasWpnEnt || !inHand) continue;
        const Ref gun = A::GET_CURRENT_PED_WEAPON_ENTITY_INDEX(ped, 0);
        if (!dispatched() || !valid(gun) || !A::DOES_ENTITY_EXIST(gun)) continue;
        const std::uint32_t model = A::GET_ENTITY_MODEL(gun);
        if (dispatched() && model) g_weaponModels[model] = weapon;
    }
    g_armedPeds.erase(std::remove_if(g_armedPeds.begin(), g_armedPeds.end(), [&](const SeenArmedPed& s) { return now - s.ms > 180000; }), g_armedPeds.end());
}

// The game keeps a wanted level for the player alone, so what P2-P4 do goes unpunished. This watches
// them and raises P1's level when it is reported: an officer who sees it does so at once, anybody else
// needs a while to call it in and cannot once they are down. What nobody sees has no consequences.
bool is_ally_ped(Ref ped, Ref player, const std::vector<CloneSlot>& clones, Ref self);
struct CloneCrimes {
    struct Seen {
        Ref ped{};
        bool human = false, cop = false, hostile = false, hurt = false, crime = false, done = false, byP1 = false, scored = false;
        std::uint64_t ms = 0;
    };
    std::vector<Seen> seen;
    std::array<std::uint64_t, kMaxClones> lastShot{};
    std::array<bool, kMaxClones> jacking{};
    std::array<bool, kMaxClones + 1> suspect{};   // who the police are after; the last one is P1
    bool everyone = false;        // wanted for being somewhere, not for what one player did
    bool mission = false;
    int lastLevel = -1;
    std::uint64_t risenMs = 0;    // wanted since, while it is open what for
    int civilianKills = 0, copKills = 0, dueLevel = 0;
    const char* dueWhat = "";
    std::uint64_t dueMs = 0, nextMs = 0, lastCrimeMs = 0;
    std::vector<Ref> callers;     // who is reporting it
    struct Blast { std::size_t slot = 0; Vec3 at{}; };
    std::vector<Blast> blasts;    // what P2-P4 blew up since the last look
    std::string say;              // for the player who did it, taken by whoever shows it
    std::size_t sayTo = 0;

    struct Near { Ref ped{}; float d = 0.0f; bool cop = false; };
    static constexpr float kBlastNear = 0.4f;   // an explosion is noticed as if it were this much nearer

    // Does this one notice? Right beside them always, a shot is heard close by, everything else has to be seen.
    template <class Sees>
    static bool notices(const Near& n, bool loud, const Sees& sees) {
        if (n.d < (n.cop ? 12.0f : 5.0f) || (loud && n.d < (n.cop ? 45.0f : 22.0f))) return true;
        return n.d < (n.cop ? 60.0f : 38.0f) && sees(n.ped);
    }

    template <class Sees>
    void witness(std::vector<Near>& around, bool loud, unsigned slot, int level, const char* what, std::uint64_t now, const Sees& sees) {
        std::sort(around.begin(), around.end(), [](const Near& a, const Near& b) { return a.cop != b.cop ? a.cop : a.d < b.d; });
        bool cop = false;
        std::vector<Ref> found;
        int asked = 0;
        for (const auto& n : around) {
            if (found.size() >= 4 || asked >= 12 || (cop && !n.cop)) break;
            ++asked;
            if (!notices(n, loud, sees)) continue;
            cop = cop || n.cop;
            found.push_back(n.ped);
        }
        if (found.empty()) return;
        for (const Ref r : found)
            if (callers.size() < 6 && std::none_of(callers.begin(), callers.end(), [&](Ref c) { return same(c, r); })) callers.push_back(r);
        const bool fresh = !dueMs;
        const std::uint64_t due = now + (cop ? 1200 : 8000);
        if (fresh || due < dueMs) dueMs = due;
        if (fresh && !cop && lastLevel <= 0) {   // already chased it makes no odds
            say = "somebody saw that and is calling the police";
            sayTo = slot;
        }
        if (level > dueLevel) {
            dueLevel = level;
            dueWhat = what;
            dueSlot = slot;
        }
    }

    // The ones calling it in who are still able to. With none left nobody ever hears of it.
    template <class Able>
    void check_callers(const Able& able) {
        if (!dueMs) return;
        callers.erase(std::remove_if(callers.begin(), callers.end(), [&](Ref r) { return !able(r); }), callers.end());
        if (!callers.empty()) return;
        shvi::api()->log("story_probe: nobody left to call the police");
        if (lastLevel <= 0) say = "nobody is left to call the police";
        sayTo = dueSlot;
        drop_report();
    }
    void drop_report() {
        dueMs = 0;
        dueLevel = 0;
        callers.clear();
    }

    // A player starts over: what they did is not held against them. True when the team is then wanted for nothing.
    bool forget(std::size_t slot) {
        if (slot >= kMaxClones) return false;
        if (dueMs && dueSlot == slot) drop_report();
        if (!std::exchange(suspect[slot], false) || everyone || mission) return false;
        if (std::any_of(suspect.begin(), suspect.end(), [](bool s) { return s; })) return false;
        civilianKills = copKills = 0;
        return true;
    }

    // Every tick, whoever is around. A wanted level nobody's crime explains comes from the place itself
    // (a military base): then the whole team is fair game.
    void watch(int level, bool onMission, std::uint64_t now) {
        if (onMission && !mission) {   // the mission runs its own police
            drop_report();
        }
        if (onMission) blasts.clear();
        mission = onMission;
        if (level <= 0) {
            everyone = false;
            risenMs = 0;
        } else if (lastLevel == 0) {
            risenMs = now;
        }
        // A crime is often noticed here a moment after the game has already raised the level.
        if (risenMs && now - risenMs >= 1500) {
            everyone = !lastCrimeMs || lastCrimeMs + 20000 < risenMs;
            risenMs = 0;
            if (everyone) shvi::api()->log("story_probe: wanted without a crime, the whole team is a target");
        }
        lastLevel = level;
    }
    bool target(std::size_t slot) const { return everyone || mission || suspect[slot]; }

    void update(Ref player, const std::vector<CloneSlot>& clones, std::uint64_t now, bool hasJacking, bool hasJackTarget) {
        if (dueMs && now >= dueMs) report(player);
        static const bool canSeeShots = shvi::api()->native_exists(shvi_engine_hash("IS_PED_SHOOTING")) != 0;
        if (canSeeShots && A::IS_PED_SHOOTING(player)) {
            suspect[kMaxClones] = true;
            lastCrimeMs = now;
        }
        if (now < nextMs) return;
        nextMs = now + 250;
        if (hasJacking && A::IS_PED_JACKING(player)) {
            suspect[kMaxClones] = true;
            lastCrimeMs = now;
        }

        struct Doer { Ref actor; Vec3 at; unsigned slot; bool shot, jacked; };
        std::vector<Doer> doers;
        for (const auto& c : clones) {
            if (!valid(c.actor) || c.slotId >= kMaxClones || same(c.actor, player) || !A::DOES_ENTITY_EXIST(c.actor)) continue;
            const Vec3 at = A::GET_ENTITY_COORDS(c.actor, true);
            if (!finite(at)) continue;
            Doer d{c.actor, at, static_cast<unsigned>(c.slotId), c.lastShotMs > lastShot[c.slotId], false};
            lastShot[c.slotId] = c.lastShotMs;
            const bool jack = hasJacking && A::IS_PED_JACKING(c.actor);
            if (jack && !jacking[c.slotId]) {
                const Ref victim = hasJackTarget ? A::GET_JACK_TARGET(c.actor) : Ref{};
                d.jacked = valid(victim) && !is_ally_ped(victim, player, clones, Ref{});
            }
            jacking[c.slotId] = jack;
            doers.push_back(d);
        }
        check_callers([](Ref r) { return A::DOES_ENTITY_EXIST(r) && !A::IS_ENTITY_DEAD(r) && !g_sense.downed(r); });
        const std::vector<Blast> booms = std::exchange(blasts, {});
        if (doers.empty()) return;

        static std::array<Ref, 256> peds;
        const int n = std::min(shvi::world_get_all(SHVI_ENTITY_PED, peds.data(), static_cast<int>(peds.size())),
                               static_cast<int>(peds.size()));
        std::vector<std::pair<Near, Vec3>> people;
        int level = 0;
        const char* what = "";
        unsigned who = 0;
        const auto crime = [&](int l, const char* w, unsigned slot) {
            suspect[slot] = true;
            if (l > level) { level = l; what = w; who = slot; }
        };
        for (int i = 0; i < n; ++i) {
            const Ref ped = peds[i];
            if (!valid(ped)) continue;
            const Vec3 at = A::GET_ENTITY_COORDS(ped, true);
            if (!finite(at)) continue;
            float nearest = 1.0e9f;
            for (const auto& d : doers) nearest = std::min(nearest, dist_sq(at, d.at));
            for (const auto& b : booms) nearest = std::min(nearest, dist_sq(at, b.at) * kBlastNear * kBlastNear);
            if (nearest > 90.0f * 90.0f || is_ally_ped(ped, player, clones, Ref{})) continue;
            auto it = std::find_if(seen.begin(), seen.end(), [&](const Seen& s) { return same(s.ped, ped); });
            const auto fighting_team = [&]() {
                if (A::IS_PED_IN_COMBAT(ped, player)) return true;
                for (const auto& d : doers) if (A::IS_PED_IN_COMBAT(ped, d.actor)) return true;
                return false;
            };
            const bool dead = A::IS_ENTITY_DEAD(ped);
            if (it == seen.end()) {
                Seen s{ped};
                s.human = A::IS_PED_HUMAN(ped);
                if (s.human) {
                    const std::uint32_t group = A::GET_PED_RELATIONSHIP_GROUP_HASH(ped);
                    s.cop = group == joaat("COP") || group == joaat("SWAT");
                    s.hostile = !s.cop && !dead && fighting_team();
                    // The game never forgets who hurt somebody. Come across again later, that is old news; it used
                    // to count as a new crime, so walking past old bodies brought the police back.
                    s.done = dead;
                    for (const auto& d : doers) s.hurt = s.hurt || A::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(ped, d.actor, true, true);
                    s.crime = s.hurt && (s.cop || !s.hostile);
                }
                seen.push_back(s);
                it = seen.end() - 1;
            }
            it->ms = now;
            if (!it->human || (dead && it->done)) continue;
            const bool askP1 = !it->scored || (!it->byP1 && !it->hostile);
            const bool hitByP1 = askP1 && A::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(ped, player, true, true);
            if (hitByP1 && !it->scored) {
                it->scored = true;
                g_score.hit(0, ped, false, g_sense.threat(ped, false) || it->hostile, now, false);
            }
            if (!it->byP1 && !it->hostile && hitByP1) {
                it->byP1 = true;
                suspect[kMaxClones] = true;
                lastCrimeMs = now;
            }
            if (!it->done) {
                unsigned by = 0;
                bool hit = it->hurt;
                for (const auto& d : doers) {
                    if (hit && !dead) break;
                    if (A::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(ped, d.actor, true, true)) { hit = true; by = d.slot; break; }
                }
                if (hit && !it->hurt) {
                    it->hurt = true;
                    g_score.hit(by + 1, ped, false, g_sense.threat(ped, false) || it->hostile, now, false);
                    // Whoever was already fighting the team started it; hitting back is no crime.
                    it->crime = it->cop || !it->hostile;
                    if (it->crime && !dead) {
                        crime(it->cop ? 2 : 1, it->cop ? "hurt an officer" : "assault", by);
                    }
                }
                if (dead) {
                    it->done = true;
                    if (it->crime) {
                        if (it->cop) {
                            ++copKills;
                            crime(copKills >= 5 ? 4 : 3, "killed an officer", by);
                        } else {
                            ++civilianKills;
                            crime(civilianKills >= 8 ? 3 : (civilianKills >= 3 ? 2 : 1), "killed a bystander", by);
                        }
                    }
                } else if (!it->cop && !it->hostile && !it->hurt) {
                    it->hostile = fighting_team();
                }
            }
            if (dead) continue;
            if (nearest < (it->cop ? 60.0f * 60.0f : 40.0f * 40.0f) && !it->hostile) people.push_back({{ped, 0.0f, it->cop}, at});
        }
        seen.erase(std::remove_if(seen.begin(), seen.end(), [&](const Seen& s) { return now - s.ms > 20000; }), seen.end());
        for (const auto& d : doers) {
            if (d.jacked) crime(1, "stole a car", d.slot);
            if (d.shot) crime(1, "fired a gun", d.slot);
        }
        // An explosion is a crime whether or not it hurt anybody.
        for (const auto& b : booms) if (b.slot < kMaxClones) crime(2, "set off an explosion", static_cast<unsigned>(b.slot));
        if (!level) {
            if (now - lastCrimeMs > 30000 && A::GET_PLAYER_WANTED_LEVEL(player) <= 0) {
                civilianKills = copKills = 0;
                suspect = {};
            }
            return;
        }
        lastCrimeMs = now;
        const auto doer = std::find_if(doers.begin(), doers.end(), [&](const Doer& d) { return d.slot == who; });
        if (doer == doers.end()) return;
        std::vector<Near> around;
        for (auto& [n, at] : people) {
            n.d = std::sqrt(dist_sq(at, doer->at));
            for (const auto& b : booms) if (b.slot == who) n.d = std::min(n.d, std::sqrt(dist_sq(at, b.at)) * kBlastNear);
            if (!g_sense.downed(n.ped)) around.push_back(n);
        }
        static const bool canSee = shvi::api()->native_exists(shvi_engine_hash("HAS_ENTITY_CLEAR_LOS_TO_ENTITY")) != 0;
        witness(around, doer->shot || std::any_of(booms.begin(), booms.end(), [&](const Blast& b) { return b.slot == who; }), who, level, what, now, [&](Ref ped) {
            return !canSee || A::HAS_ENTITY_CLEAR_LOS_TO_ENTITY(ped, doer->actor, false, false); });
    }

private:
    unsigned dueSlot = 0;

    void report(Ref player) {
        const int level = std::min(dueLevel, A::GET_MAX_WANTED_LEVEL());   // missions that rule out the police say 0
        const int now = A::GET_PLAYER_WANTED_LEVEL(player);
        if (dispatched() && level > 0 && now >= 0 && level > now) {
            A::VI_RAISE_PLAYER_WANTED_LEVEL(player, level);
            char line[160];
            std::snprintf(line, sizeof(line), "story_probe: %s %s: wanted %d -> %d (game says %d)", coop_menu::slot_tag(dueSlot),
                          dueWhat, now, level, A::GET_PLAYER_WANTED_LEVEL(player));
            shvi::api()->log(line);
        }
        drop_report();
    }
};

// Every gun object in the world, looked up once for all players: a street holds thousands of objects.
struct LooseGun {
    Ref obj{};
    std::uint32_t weapon = 0;
};
std::vector<Ref> g_thrown;   // grenades in the air and spent ones: nothing to pick up
void note_thrown(Ref obj) {
    if (g_thrown.size() >= 32) g_thrown.erase(g_thrown.begin());
    g_thrown.push_back(obj);
}

const std::vector<LooseGun>& world_guns(std::uint64_t now) {
    static std::vector<LooseGun> guns;
    static std::uint64_t readMs = 0;
    if (readMs && now >= readMs && now - readMs < 400) return guns;
    readMs = now;
    guns.clear();
    if (g_exactWeapons) {
        std::array<Ref, 512> refs{};
        std::array<std::uint32_t, 512> weapons{};
        const int found = shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_WORLD_GUNS"), refs.data(), weapons.data(),
                                                     static_cast<std::int32_t>(refs.size()));
        for (int i = 0; i < found && i < static_cast<int>(refs.size()); ++i)
            if (valid(refs[i]) && weapons[i] != 0xAFEF2A99u) guns.push_back({refs[i], weapons[i]});
        return guns;
    }
    // Never ask for thousands here: each object takes a handle from the game's small table, and running
    // out hangs the game.
    std::vector<Ref> objects(256);
    const int n = shvi::world_get_all(SHVI_ENTITY_OBJECT, objects.data(), static_cast<int>(objects.size()));
    for (int i = 0; i < n && i < static_cast<int>(objects.size()); ++i) {
        if (!valid(objects[i])) continue;
        const std::uint32_t weapon = weapon_of_object(objects[i]);
        if (weapon && weapon != 0xAFEF2A99u) guns.push_back({objects[i], weapon});
    }
    return guns;
}

// Nearest gun P2-P4 could take: lying loose, or on the body of someone who was carrying it.
void find_grabbable(CloneSlot& c, Vec3 cpos, std::uint64_t now, bool hasIsAttached, bool hasIsDead) {
    c.grabObj = {};
    c.grabPed = {};
    c.grabWeapon = 0;
    float best = 2.2f;
    if (g_exactWeapons || !g_weaponModels.empty()) {
        const bool hasOnPed = shvi::api()->native_exists(shvi_engine_hash("IS_ENTITY_ATTACHED_TO_ANY_PED")) &&
            shvi::api()->native_exists(shvi_engine_hash("IS_ENTITY_ATTACHED_TO_ANY_OBJECT"));
        for (const auto& [obj, weapon] : world_guns(now)) {
            static const bool knowsGuns = shvi::api()->native_exists(shvi_engine_hash("GET_WEAPONTYPE_GROUP")) &&
                shvi::api()->native_exists(shvi_engine_hash("IS_WEAPON_A_GUN"));
            if (knowsGuns && !real_weapon(weapon, true, true)) continue;
            // Their own new gun, seen for a moment before it is in their hand.
            if (c.arrivingWeapon && (weapon == c.arrivingWeapon || weapon == c.arrivingBase)) continue;
            if (std::any_of(g_thrown.begin(), g_thrown.end(), [&](Ref t) { return same(t, obj); })) continue;
            if (!A::DOES_ENTITY_EXIST(obj)) continue;
            const Vec3 at = A::GET_ENTITY_COORDS(obj, true);
            if (!finite(at) || std::fabs(at.z - cpos.z) > 1.8f) continue;
            const float d = std::hypot(at.x - cpos.x, at.y - cpos.y);
            if (d >= best) continue;
            // In a hand or on a back: not ours to take. In a car trunk or on a rack: fine.
            if (hasIsAttached && A::IS_ENTITY_ATTACHED(obj) &&
                (!hasOnPed || A::IS_ENTITY_ATTACHED_TO_ANY_PED(obj) || A::IS_ENTITY_ATTACHED_TO_ANY_OBJECT(obj))) continue;
            best = d;
            c.grabObj = obj;
            c.grabWeapon = weapon;
        }
    }
    for (const auto& s : g_armedPeds) {
        if (!hasIsDead || !valid(s.ped) || !A::DOES_ENTITY_EXIST(s.ped) || !A::IS_ENTITY_DEAD(s.ped)) continue;
        const Vec3 at = A::GET_ENTITY_COORDS(s.ped, true);
        if (!finite(at) || std::fabs(at.z - cpos.z) > 1.8f) continue;
        const float d = std::hypot(at.x - cpos.x, at.y - cpos.y);
        if (d >= best) continue;
        best = d;
        c.grabObj = {};
        c.grabPed = s.ped;
        c.grabWeapon = s.weapon;
    }
}

// The guns P1 owns, by kind. Cars hold none themselves: what a trunk shows comes out of P1's own storage.
struct StoredGun {
    std::uint32_t weapon = 0;
    std::array<std::uint64_t, 2> id{};
};
std::int32_t g_p1Inventory = -1;
const std::vector<StoredGun>& stored_guns(Ref player, std::uint64_t now, bool hasWpnGroup) {
    static std::vector<StoredGun> guns;
    static std::uint64_t readMs = 0;
    if (readMs && now >= readMs && now - readMs < 2000) return guns;
    readMs = now;
    guns.clear();
    static const bool can = shvi::api()->native_exists(shvi_engine_hash("VI_COOP_STORED_GUNS")) != 0;
    if (!g_exactWeapons || !can) return guns;
    if (shvi::api()->native_exists(shvi_engine_hash("_INVENTORY_GET_INVENTORY_ID_FROM_PED")))
        g_p1Inventory = A::_INVENTORY_GET_INVENTORY_ID_FROM_PED(player);
    static std::array<std::uint64_t, 1024> ids;
    static std::array<std::uint32_t, 512> weapons;
    const int n = shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_STORED_GUNS"), g_p1Inventory, ids.data(),
                                             weapons.data(), static_cast<std::int32_t>(weapons.size()));
    for (int i = 0; i < n && i < static_cast<int>(weapons.size()); ++i) {
        if (std::none_of(guns.begin(), guns.end(), [&](const StoredGun& g) { return g.weapon == weapons[i]; }))
            guns.push_back({weapons[i], {ids[2 * i], ids[2 * i + 1]}});
    }
    std::vector<std::pair<std::pair<int, std::string>, StoredGun>> order;
    for (const auto& g : guns)
        order.push_back({{static_cast<int>(weapon_kind(g.weapon, hasWpnGroup)), weapon_label(g.weapon, hasWpnGroup)}, g});
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t i = 0; i < order.size(); ++i) guns[i] = order[i].second;
    return guns;
}

// P1's car: the one P1 drove last, or any the game has given a garage number.
bool is_p1_car(Ref car) {
    static const bool hasLast = shvi::api()->native_exists(shvi_engine_hash("GET_PLAYERS_LAST_VEHICLE")) != 0;
    static const bool hasDecor = shvi::api()->native_exists(shvi_engine_hash("DECOR_GET_INT")) &&
        shvi::api()->native_exists(shvi_engine_hash("DECOR_EXIST_ON"));
    if (hasLast && same(A::GET_PLAYERS_LAST_VEHICLE(), car)) return true;
    constexpr std::int32_t kGarageNumber = 0x45EEBD7D;
    if (!hasDecor || !A::DECOR_EXIST_ON(car, kGarageNumber)) return false;
    const std::int32_t number = A::DECOR_GET_INT(car, kGarageNumber);
    return number != 0 && number != -1;
}

// Standing at the back of the car, within reach of the trunk lid.
bool at_trunk(Ref car, Vec3 at) {
    static const bool canTell = shvi::api()->native_exists(shvi_engine_hash("GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS")) != 0;
    static const bool canMeasure = shvi::api()->native_exists(shvi_engine_hash("GET_MODEL_DIMENSIONS")) &&
        shvi::api()->native_exists(shvi_engine_hash("GET_ENTITY_MODEL"));
    if (!canTell || !valid(car) || !A::DOES_ENTITY_EXIST(car)) return false;
    const Vec3 o = A::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(car, at);
    if (!finite(o)) return false;
    float rear = -2.3f, halfWidth = 1.0f;
    if (canMeasure) {
        alignas(16) float low[4]{}, high[4]{};
        A::GET_MODEL_DIMENSIONS(A::GET_ENTITY_MODEL(car), shvi_p2u(low), shvi_p2u(high));
        if (low[1] < -1.0f && low[1] > -6.0f) rear = low[1];
        if (high[0] > 0.5f && high[0] < 2.0f) halfWidth = high[0];
    }
    return std::fabs(o.z) < 2.5f && std::fabs(o.x) < halfWidth + 0.5f && o.y < rear + 0.8f && o.y > rear - 1.8f;
}

// Which of P1's guns c could take at the trunk it stands at. c already has the ones in owned.
void find_trunk_guns(CloneSlot& c, Ref player, std::uint64_t now, const std::vector<std::uint32_t>& owned, bool hasWpnGroup) {
    const std::uint32_t before = c.trunkPick < static_cast<int>(c.trunkGuns.size()) ? c.trunkGuns[c.trunkPick] : c.trunkLast;
    c.trunkIds.clear();
    c.trunkGuns.clear();
    const auto& stored = stored_guns(player, now, hasWpnGroup);
    int resume = 0;
    bool passed = false;
    for (const auto& g : stored) {
        if (g.weapon == before) {   // stay here, or at the one after it when it was just taken
            resume = static_cast<int>(c.trunkGuns.size());
            passed = true;
        }
        if (g.weapon == 0x5595784Fu) continue;   // bare hands, stored like a gun
        if (std::find(owned.begin(), owned.end(), g.weapon) != owned.end()) continue;
        c.trunkGuns.push_back(g.weapon);
        c.trunkIds.push_back(g.id);
    }
    if (c.trunkGuns.empty()) { c.trunkVeh = {}; return; }
    c.trunkPick = passed ? resume % static_cast<int>(c.trunkGuns.size()) : 0;
    c.grabWeapon = c.trunkGuns[c.trunkPick];
}

// Where a player just let go of a gun. Nobody's walk-over pickup takes it there for a moment: it is
// offered as a gun (tap L1) like any other on the ground.
struct DropSpot { Vec3 at{}; std::uint64_t untilMs = 0; };
DropSpot g_lastDrop;

// SET_PED_DROPS_INVENTORY_WEAPON with the ammo as a number (the SDK types it as a bool). The gun
// lands in front of the ped as a pickup with that many rounds and leaves the inventory.
bool drop_inventory_weapon(Ref ped, std::uint32_t weapon, int ammo) {
    static const bool has = shvi::api()->native_exists(shvi_engine_hash("SET_PED_DROPS_INVENTORY_WEAPON")) != 0;
    if (!has || !valid(ped) || !weapon) return false;
    using namespace shvi::nativedb::detail;
    const shvi_api* a = shvi::api();
    const Vec3 offset{0.0f, 0.6f, 0.0f};
    a->native_init(shvi::sdk::EngineHash("SET_PED_DROPS_INVENTORY_WEAPON"));
    p(a, ped.lo); p(a, ped.hi);
    p(a, shvi::to_slot(weapon));
    p(a, pack_xy(offset)); p(a, shvi::to_slot(offset.z));
    p(a, shvi::to_slot(std::max(0, ammo)));
    a->native_call();
    return dispatched();
}

// Loot P2-P4 carry for P1: loose pickups they walk over (cash, jewellery, marked bills and the like)
// and cash found on bodies. A bagged thing is the game's own pickup, kept hidden and frozen well under
// whoever holds it (a teammate, or a car once stashed in its trunk). When P1 walks to that trunk the
// pickups are put at P1's feet, so the game itself hands them over as if P1 had found them.
struct LootHold {
    int slot = -1;              // a teammate's bag (slotId), or
    Ref car{};                  // a car's trunk
    std::vector<Ref> items;
    int cash = 0;               // from bodies: no pickup to carry, so a sum
    Vec3 lastAt{};
    Vec3 parkedAt{};
    bool told = false;          // P1 was told where it is
};
std::vector<LootHold> g_loot;
std::vector<std::pair<std::size_t, std::string>> g_lootNotices;   // (player, text), shown by run()
std::vector<Ref> g_searchedBodies;

LootHold* loot_bag(int slot) {
    for (auto& h : g_loot) if (!valid(h.car) && h.slot == slot) return &h;
    return nullptr;
}
LootHold* loot_stash(Ref car) {
    for (auto& h : g_loot) if (valid(h.car) && same(h.car, car)) return &h;
    return nullptr;
}
bool loot_empty(const LootHold* h) { return !h || (h->items.empty() && h->cash <= 0); }
std::string loot_text(const LootHold& h) {
    std::string s;
    if (!h.items.empty()) s = std::to_string(h.items.size()) + (h.items.size() == 1 ? " item" : " items");
    if (h.cash > 0) s += (s.empty() ? "$" : " and $") + std::to_string(h.cash);
    return s.empty() ? "nothing" : s;
}
// Out of sight and out of reach: nobody walks over it 25 m down.
void park_loot(Ref obj, Vec3 under) {
    A::SET_ENTITY_COORDS(obj, Vec3{under.x, under.y, under.z - 25.0f}, false, false, false, false, -1.0f);
}
void hide_loot(Ref obj, Vec3 under) {
    A::SET_ENTITY_VISIBLE(obj, false);
    A::FREEZE_ENTITY_POSITION(obj, true);
    park_loot(obj, under);
}
void release_loot(Ref obj, Vec3 at) {
    if (!A::DOES_ENTITY_EXIST(obj)) return;
    A::FREEZE_ENTITY_POSITION(obj, false);
    A::SET_ENTITY_VISIBLE(obj, true);
    A::SET_ENTITY_COORDS(obj, at, false, false, false, false, -1.0f);
}
LootHold& bag_for(int slot) {
    if (LootHold* bag = loot_bag(slot)) return *bag;
    g_loot.push_back({});
    g_loot.back().slot = slot;
    return g_loot.back();
}
void bag_loot(int slot, Ref obj, Vec3 cpos) {
    LootHold* bag = &bag_for(slot);
    hide_loot(obj, cpos);
    bag->items.push_back(obj);
    bag->lastAt = bag->parkedAt = cpos;
}
// A body P2-P4 could search: dead, not a teammate, not searched yet.
Ref find_loot_body(Vec3 cpos, Ref player, const std::vector<CloneSlot>& clones, bool hasLooted) {
    std::array<Ref, 128> peds{};
    const int n = shvi::world_get_all(SHVI_ENTITY_PED, peds.data(), static_cast<int>(peds.size()));
    Ref best{};
    float bestD = 1.5f;
    for (int i = 0; i < n && i < static_cast<int>(peds.size()); ++i) {
        const Ref ped = peds[i];
        if (!valid(ped) || same(ped, player) || !A::DOES_ENTITY_EXIST(ped) || !A::IS_ENTITY_DEAD(ped)) continue;
        if (std::any_of(clones.begin(), clones.end(), [&](const CloneSlot& o) { return same(o.actor, ped); })) continue;
        if (std::any_of(g_searchedBodies.begin(), g_searchedBodies.end(), [&](Ref s) { return same(s, ped); })) continue;
        const Vec3 at = A::GET_ENTITY_COORDS(ped, true);
        if (!finite(at) || std::fabs(at.z - cpos.z) > 1.6f) continue;
        const float d = std::hypot(at.x - cpos.x, at.y - cpos.y);
        if (d >= bestD) continue;
        if (hasLooted && A::_IS_ENTITY_FULLY_LOOTED(ped)) continue;
        bestD = d;
        best = ped;
    }
    return best;
}

// Models seen flying this session: they start in flight mode next time.
std::vector<std::uint32_t> g_flightModels;
bool known_aircraft(std::uint32_t model) {
    return model && std::find(g_flightModels.begin(), g_flightModels.end(), model) != g_flightModels.end();
}
void learn_aircraft(std::uint32_t model) {
    if (model && !known_aircraft(model)) g_flightModels.push_back(model);
}

// Arcade flight for P2-P4 at the controls of an aircraft. The game's driving actions do nothing for a
// helicopter or a plane, so the mod sets its speed and attitude itself: RT climbs, LT descends, the left
// stick flies ahead or back and turns; R2 all the way (boost) goes faster. Near the ground with nothing
// pressed it is left alone, so it can land and rest.
void fly_vehicle(CloneSlot::Flight& f, Ref veh, float fwd, float turn, float up, bool boost, float dt) {
    constexpr float kDeg = 3.14159265f / 180.0f;
    const Vec3 rot = A::GET_ENTITY_ROTATION(veh, 2);
    const float height = A::GET_ENTITY_HEIGHT_ABOVE_GROUND(veh, true);
    if (!finite(rot)) return;
    fwd = std::clamp(std::fabs(fwd) < 0.12f ? 0.0f : fwd, -1.0f, 1.0f);
    turn = std::clamp(std::fabs(turn) < 0.12f ? 0.0f : turn, -1.0f, 1.0f);
    up = std::clamp(up, -1.0f, 1.0f);
    const bool resting = std::isfinite(height) && height < 1.6f && up <= 0.05f && fwd == 0.0f;
    if (resting) {
        f.vel = {};
        f.pitch = f.roll = 0.0f;
        return;
    }
    const float yaw = rot.z - turn * 75.0f * dt;
    const float h = yaw * kDeg;
    const float top = boost ? 55.0f : 32.0f;
    const Vec3 want{-std::sin(h) * fwd * top, std::cos(h) * fwd * top, up * 11.0f};
    const float k = 1.0f - std::exp(-dt * 1.6f);
    f.vel.x += (want.x - f.vel.x) * k;
    f.vel.y += (want.y - f.vel.y) * k;
    f.vel.z += (want.z - f.vel.z) * (1.0f - std::exp(-dt * 3.0f));
    f.pitch += (-fwd * 12.0f - f.pitch) * k;
    f.roll += (turn * 18.0f - f.roll) * k;
    A::SET_ENTITY_ROTATION(veh, Vec3{f.pitch, f.roll, yaw}, 2, true);
    A::SET_ENTITY_VELOCITY(veh, f.vel);
}

// Riding when the game's driving actions leave a bike standing: speed it along its nose and turn it.
void push_bike(Ref veh, float fwdSpeed, float throttle, float brake, float steer, bool bicycle, float dt) {
    constexpr float kDeg = 3.14159265f / 180.0f;
    const float top = bicycle ? 11.0f : 30.0f;
    float speed = fwdSpeed;
    if (throttle > 0.15f) speed = std::min(top * throttle, speed + (bicycle ? 3.0f : 8.0f) * throttle * dt);
    else if (brake > 0.15f) speed = std::max(speed > 0.5f ? 0.0f : -3.0f, speed - 10.0f * brake * dt);
    else return;
    A::SET_VEHICLE_FORWARD_SPEED(veh, speed, false);
    if (std::fabs(steer) > 0.12f && std::fabs(speed) > 0.5f) {
        const Vec3 rot = A::GET_ENTITY_ROTATION(veh, 2);
        if (!finite(rot)) return;
        const float rate = 70.0f * std::min(1.0f, std::fabs(speed) / 6.0f) * (speed < 0.0f ? -1.0f : 1.0f);
        A::SET_ENTITY_ROTATION(veh, Vec3{rot.x, steer * 12.0f, rot.z - steer * rate * dt}, 2, true);
        (void)kDeg;
    }
}

bool try_clone_ground_pickup(CloneSlot& c, Vec3 cpos, Ref player, Vec3 ppos,
                             std::vector<CloneSlot>& clones, bool shareWithTeam, std::uint64_t now,
                             bool hasPickupObjExist, bool hasIsAttached, bool hasDeleteObj,
                             bool hasSetMission, bool hasSetVisible, bool hasSetHealth,
                             bool hasGiveWpnCol, bool hasSetAmmoByType, bool hasRecAmmo, bool hasRefill,
                             bool& outScheduleWeaponSync, bool bagLoot = false) {
    if (!hasPickupObjExist || !valid(c.actor) || !finite(cpos)) return false;
    if (now - c.lastPickupCheckMs < 250) return false;
    c.lastPickupCheckMs = now;

    std::vector<Ref> objects(128);
    const int n = shvi::world_get_all(SHVI_ENTITY_OBJECT, objects.data(), static_cast<int>(objects.size()));
    Ref bestObj{};
    float bestDist = 1.85f;
    for (int i = 0; i < n && i < static_cast<int>(objects.size()); ++i) {
        const Ref obj = objects[i];
        if (!valid(obj) || !A::DOES_ENTITY_EXIST(obj) || !A::DOES_PICKUP_OBJECT_EXIST(obj)) continue;
        if (hasIsAttached && A::IS_ENTITY_ATTACHED(obj)) continue;
        const Vec3 op = A::GET_ENTITY_COORDS(obj, true);
        if (!finite(op)) continue;
        const float dz = std::fabs(op.z - cpos.z);
        if (dz > 1.8f) continue;
        const float dc = std::hypot(op.x - cpos.x, op.y - cpos.y);
        if (dc > bestDist) continue;
        if (weapon_of_object(obj)) continue;   // guns are taken with a tap on L1, for this player
        if (now < g_lastDrop.untilMs && dist_sq(op, g_lastDrop.at) < 3.0f * 3.0f) continue;   // just dropped
        if (finite(ppos)) {
            const float dp = std::hypot(op.x - ppos.x, op.y - ppos.y);
            if (dp < 1.35f && dp < dc) continue; // Protagonist is already picking this up
        }
        bestDist = dc;
        bestObj = obj;
    }
    if (!valid(bestObj)) return false;
    {
        char seen[128];
        std::snprintf(seen, sizeof(seen), "story_probe: %s pickup model=%08X %.1f m (%s)", coop_menu::slot_tag(c.slotId),
                      A::GET_ENTITY_MODEL(bestObj), bestDist, shareWithTeam ? "shared through P1" : "own");
        shvi::api()->log(seen);
    }

    if (bagLoot && shareWithTeam) {
        // Carried for P1: P1 gets it at the trunk it is stashed in (see LootHold).
        for (auto& ally : clones) {
            if (!valid(ally.actor) || !A::DOES_ENTITY_EXIST(ally.actor)) continue;
            if (hasSetHealth) A::SET_ENTITY_HEALTH(ally.actor, 200, Ref{}, false, false);
            grant_ammo_to_ped(ally.actor, ally.lastEquippedWeapon, hasSetAmmoByType, hasRecAmmo, hasRefill);
        }
        bag_loot(c.slotId, bestObj, cpos);
        const LootHold* bag = loot_bag(c.slotId);
        char line[128];
        std::snprintf(line, sizeof(line), "story_probe: %s bagged pickup model=%08X (%s in the bag)", coop_menu::slot_tag(c.slotId),
                      A::GET_ENTITY_MODEL(bestObj), bag ? loot_text(*bag).c_str() : "?");
        shvi::api()->log(line);
        g_lootNotices.push_back({static_cast<std::size_t>(c.slotId + 1),
                                 "bagged it for P1 (" + (bag ? loot_text(*bag) : std::string("?")) + "), stash it in a trunk"});
        return true;
    }
    if (shareWithTeam && valid(player) && finite(ppos)) {
        // Move the pickup to the protagonist so the game natively awards money/health/ammo/weapons to the team
        A::SET_ENTITY_COORDS(bestObj, ppos, false, false, false, false, -1.0f);
        for (auto& ally : clones) {
            if (!valid(ally.actor) || !A::DOES_ENTITY_EXIST(ally.actor)) continue;
            if (hasSetHealth) A::SET_ENTITY_HEALTH(ally.actor, 200, Ref{}, false, false);
            grant_ammo_to_ped(ally.actor, ally.lastEquippedWeapon, hasSetAmmoByType, hasRecAmmo, hasRefill);
        }
        outScheduleWeaponSync = true;
        char msg[96];
        std::snprintf(msg, sizeof(msg), "%s picked up an item (shared with team)", coop_menu::slot_tag(c.slotId));
        set_status(msg);
        return true;
    }

    // Clone-only mode: grant health/ammo to this clone and consume the pickup object
    if (hasSetHealth) A::SET_ENTITY_HEALTH(c.actor, 200, Ref{}, false, false);
    if (!c.armed && hasGiveWpnCol) arm_clone(c, hasGiveWpnCol);
    grant_ammo_to_ped(c.actor, c.lastEquippedWeapon, hasSetAmmoByType, hasRecAmmo, hasRefill);

    if (hasSetMission) A::SET_ENTITY_AS_MISSION_ENTITY(bestObj, true, true);
    if (hasDeleteObj) {
        Ref toDelete = bestObj;
        A::DELETE_OBJECT(shvi_p2u(&toDelete));
    } else {
        if (hasSetVisible) A::SET_ENTITY_VISIBLE(bestObj, false);
        A::SET_ENTITY_COORDS(bestObj, Vec3{cpos.x, cpos.y, cpos.z - 50.0f}, false, false, false, false, -1.0f);
    }

    char msg[96];
    std::snprintf(msg, sizeof(msg), "%s picked up an item", coop_menu::slot_tag(c.slotId));
    set_status(msg);
    return true;
}

struct AmmoNatives {
    bool read = false;
    bool write = false;
    bool reloadState = false;
    bool trigger = false;
    bool current = false;
    bool held = false;
    bool shooting = false;
    bool damageSource = false;
    bool realShots = false;   // infinite ammo: pull the real trigger too (true gun sound and flash)
    bool restoreStock = true; // infinite ammo: put the spent round back
};

struct AmmoSample {
    std::uint32_t type = 0;
    int total = -1;
};

int ammo_stock(Ref actor, std::uint32_t type) {
    const int total = A::GET_PED_AMMO_BY_TYPE(actor, type);
    return dispatched() && total >= 0 ? total : -1;
}

AmmoSample read_ammo(Ref actor, std::uint32_t weapon) {
    const auto type = A::GET_PED_AMMO_TYPE_FROM_WEAPON(actor, weapon);
    if (!dispatched() || !type) return {};
    const int total = ammo_stock(actor, type);
    if (total < 0) return {};
    return {type, total};
}

Vec3 clone_ray_origin(Ref actor, bool hasWpnEnt) {
    Vec3 from = A::GET_ENTITY_COORDS(actor, true);
    from.z += 0.45f;
    if (hasWpnEnt) {
        Ref gun = A::GET_CURRENT_PED_WEAPON_ENTITY_INDEX(actor, 0);
        if (valid(gun) && A::DOES_ENTITY_EXIST(gun)) {
            Vec3 gp = A::GET_ENTITY_COORDS(gun, true);
            if (finite(gp)) from = gp;
        }
    }
    return from;
}

// audible = false: the gun itself already fired, this only makes sure it hits.
bool emit_clone_ray(Ref actor, std::uint32_t weaponHash, const CloneRay& ray, bool audible = true) {
    const auto& [from, aimPos, pellets, spread, hasShootIgnore, hasShootBullet] = ray;
    bool emitted = false;
    for (int i = 0; i < pellets; ++i) {
        Vec3 to = aimPos;
        if (spread > 0.0f) {
            float dist = std::hypot(aimPos.x - from.x, aimPos.y - from.y);
            float r = spread * dist;
            to.x += r * (static_cast<float>(std::rand() % 200) / 100.0f - 1.0f);
            to.y += r * (static_cast<float>(std::rand() % 200) / 100.0f - 1.0f);
            to.z += r * 0.5f * (static_cast<float>(std::rand() % 200) / 100.0f - 1.0f);
        }
        emit_bullet_ray(actor, weaponHash, from, to, hasShootIgnore, hasShootBullet, false, false, audible);
        emitted |= dispatched();
    }
    return emitted;
}

bool native_hit(Ref actor, const PendingShot& shot) {
    if (!valid(shot.target)) return false;
    if (!A::DOES_ENTITY_EXIST(shot.target)) return true;
    if (shot.health < 0) return false;
    // Damage attribution can stay set after an earlier shot. An old flag
    // alone must not suppress every subsequent shot from this clone.
    const bool hit = A::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(shot.target, actor, true, true);
    if (!dispatched()) return true;
    if (!hit || !shot.hitBefore) return hit;
    const int health = A::GET_ENTITY_HEALTH(shot.target);
    return !dispatched() || health < shot.health;
}


// Guns whose real trigger has worked at least once. One of these not firing means an empty magazine or a
// reload that was cut short, never a gun that needs spawned bullets.
std::vector<std::uint32_t> g_realGuns;
bool is_real_gun(std::uint32_t weapon) {
    return std::find(g_realGuns.begin(), g_realGuns.end(), weapon) != g_realGuns.end();
}

// How fast a gun fires. The mod pulls the trigger itself, so it has to keep the gun's own pace. The pace is
// learned from the game: every shooter's last shot is on record, and the shortest gaps between shots of one
// gun are its rate. Until a gun has been seen firing, its kind decides.
struct FireRates {
    struct Seen { Ref ped{}; std::uint32_t weapon = 0; std::int32_t shot = 0; };
    std::vector<Seen> seen;
    std::unordered_map<std::uint32_t, std::vector<int>> gaps;
    std::unordered_map<std::uint32_t, int> learned;     // ms; 0: nothing known yet
    bool available = false;
    std::filesystem::path file;

    static int by_kind(std::uint32_t weapon, bool hasWpnGroup) {
        if (!hasWpnGroup) return 200;
        const std::uint32_t g = A::GET_WEAPONTYPE_GROUP(weapon);
        return g == joaat("GROUP_SMG") ? 80 : g == joaat("GROUP_MG") ? 90 : g == joaat("GROUP_RIFLE") ? 105 :
            g == joaat("GROUP_SHOTGUN") ? 650 : g == joaat("GROUP_SNIPER") ? 1100 : g == joaat("GROUP_PISTOL") ? 190 : 200;
    }
    static std::string key(std::uint32_t weapon) {
        char k[32];
        std::snprintf(k, sizeof(k), "fire_rate_%08x", weapon);
        return k;
    }
    // Only ever faster than the kind's pace: somebody tapping the trigger says nothing about the gun.
    int interval(std::uint32_t weapon, bool hasWpnGroup) {
        const int kind = by_kind(weapon, hasWpnGroup);
        auto it = learned.find(weapon);
        if (it == learned.end()) {
            int saved = 0;
            if (available && !file.empty()) saved = std::atoi(load_coop_setting(file, key(weapon)).c_str());
            it = learned.emplace(weapon, saved >= 45 && saved <= 2500 ? saved : 0).first;
        }
        return it->second ? std::min(kind, it->second) : kind;
    }
    // The pace in the shortest gaps: their mean, once there are enough of them that agree.
    static int pace(std::vector<int> g) {
        if (g.size() < 5) return 0;
        std::sort(g.begin(), g.end());
        int sum = 0, n = 0;
        for (const int v : g) if (v <= g.front() * 1.35f) { sum += v; ++n; }
        return n >= 4 ? sum / n : 0;
    }
    void watch(Ref ped, std::uint32_t weapon, bool hasWpnGroup) {
        if (!available || !valid(ped) || !weapon) return;
        const std::int32_t shot = shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_LAST_SHOT"), ped.lo, ped.hi);
        auto it = std::find_if(seen.begin(), seen.end(), [&](const Seen& s) { return same(s.ped, ped); });
        if (it == seen.end()) {
            if (seen.size() > 64) seen.clear();
            seen.push_back({ped, weapon, shot});
            return;
        }
        const int gap = shot - it->shot;
        const bool counts = it->weapon == weapon && it->shot > 0 && gap >= 45 && gap <= 2500;
        *it = {ped, weapon, shot};
        if (!counts) return;
        auto& g = gaps[weapon];
        if (g.size() >= 40) g.erase(g.begin());
        g.push_back(gap);
        const int before = interval(weapon, hasWpnGroup), now = pace(g);
        if (!now || now >= before - 5) return;
        learned[weapon] = now;
        if (!file.empty()) save_coop_setting(file, key(weapon), std::to_string(now));
        char line[112];
        std::snprintf(line, sizeof(line), "story_probe: %08X fires every %d ms (was %d)", weapon, now, before);
        shvi::api()->log(line);
    }
    void forget(Ref ped) {
        seen.erase(std::remove_if(seen.begin(), seen.end(), [&](const Seen& s) { return same(s.ped, ped); }), seen.end());
    }
};
FireRates g_rates;

// The gun's own word on when it fires next. Every gun's pace is logged once.
struct Guns {
    bool available = false;
    std::vector<std::uint32_t> told;
    GunState of(Ref ped) const {
        if (!available || !valid(ped)) return {};
        const std::int32_t v = shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_GUN_STATE"), ped.lo, ped.hi);
        return v < 0 ? GunState{} : GunState{v & 0xFF, v >> 8};
    }
    // A handgun held down is not emptied at its top speed; a pump or bolt is slower than the bare number.
    static int interval(int paceMs, std::uint32_t weapon, bool hasWpnGroup) {
        const int kind = g_rates.interval(weapon, hasWpnGroup);
        if (paceMs <= 0) return kind;
        const std::uint32_t g = hasWpnGroup ? A::GET_WEAPONTYPE_GROUP(weapon) : 0;
        if (g == joaat("GROUP_PISTOL")) return std::max(paceMs, 170);
        if ((g == joaat("GROUP_SHOTGUN") || g == joaat("GROUP_SNIPER")) && paceMs < 250) return kind;
        return paceMs;
    }
    void tell(std::uint32_t weapon, GunState s, int interval) {
        if (s.state < 0 || told.size() > 64 || std::find(told.begin(), told.end(), weapon) != told.end()) return;
        told.push_back(weapon);
        char line[128];
        std::snprintf(line, sizeof(line), "story_probe: %08X own pace %d ms, firing every %d ms", weapon, s.paceMs, interval);
        shvi::api()->log(line);
    }
};
Guns g_guns;

// Hit markers, one for each player (0 is P1): what the last shot did and to whom.
struct HitMarks {
    enum Kind { Body, Head, Kill };
    struct Mark { std::uint64_t ms = 0; int kind = Body; Ref target{}; Vec3 at{NAN, NAN, NAN}; };
    std::array<Mark, kMaxClones + 1> marks{};
    static std::uint64_t lasts(int kind) { return kind == Kill ? 520 : 320; }
    void add(std::size_t slotId, int kind, Ref target, Vec3 at, std::uint64_t now) {
        Mark& m = marks[slotId < kMaxClones ? slotId + 1 : 0];
        // The next bullet into somebody must not wipe out the sign that the last one went down.
        if (m.kind == Kill && m.ms && (same(m.target, target) ? now - m.ms < 2000 : kind != Kill && now - m.ms < 300)) return;
        m = {now, kind, target, at};
    }
    // 1 when fresh, down to 0.
    float fresh(std::size_t i, std::uint64_t now) const {
        const Mark& m = marks[i];
        return !m.ms || now < m.ms || now - m.ms >= lasts(m.kind) ? 0.0f
            : 1.0f - static_cast<float>(now - m.ms) / static_cast<float>(lasts(m.kind));
    }
};
HitMarks g_hits;

void mark_hit(const CloneSlot& c, Ref target, int kind, std::uint64_t now) {
    const Vec3 p = A::GET_ENTITY_COORDS(target, true);
    g_hits.add(c.slotId, kind, target, Vec3{p.x, p.y, p.z + 0.25f}, now);
    g_score.hit(c.slotId < kMaxClones ? c.slotId + 1 : 0, target, kind == HitMarks::Head, g_sense.threat(target, false), now, true);
}

// An X around the crosshair: white for a hit, gold for the head, red for a kill.
void append_hit_mark(shvi::ui::DrawList& out, float x, float y, int kind, float fresh) {
    if (fresh <= 0.0f) return;
    constexpr float px = 1.0f / 1920.0f, py = 1.0f / 1080.0f;
    const float alpha = std::min(1.0f, fresh * 2.0f), spread = (1.0f - fresh) * 3.0f;
    const bool kill = kind == HitMarks::Kill;
    const float from = 7.0f + spread, size = kill ? 1.8f : 1.6f;
    const int steps = kill ? 9 : 7;
    const shvi::ui::Color ink = kind == HitMarks::Kill ? shvi::ui::Color{240, 48, 42, 255}
        : kind == HitMarks::Head ? shvi::ui::Color{255, 205, 60, 255} : shvi::ui::Color{255, 255, 255, 255};
    const auto arms = [&](float s, shvi::ui::Color c) {
        c.a = static_cast<decltype(c.a)>(static_cast<float>(c.a) * alpha);
        for (int i = 0; i < steps; ++i)
            for (const float sx : {-1.0f, 1.0f})
                for (const float sy : {-1.0f, 1.0f}) {
                    const float d = from + static_cast<float>(i);
                    out.push_back({shvi::ui::DrawCmd::Rect, x + (sx * d - s * 0.5f) * px, y + (sy * d - s * 0.5f) * py, s * px, s * py, c, {}});
                }
    };
    arms(size + 1.2f, {0, 0, 0, 45});
    arms(size, ink);
}

// What one pull is worth against an ordinary person (about 200 health). The game's own bullet counts
// towards it; whatever it fell short by is added a moment later.
int g_gunDamagePercent = 100;
int shot_damage(std::uint32_t weapon, float dist, bool hasWpnGroup) {
    const std::uint32_t g = hasWpnGroup ? A::GET_WEAPONTYPE_GROUP(weapon) : 0;
    float dmg = 60.0f;
    if (g == joaat("GROUP_PISTOL")) dmg = 70.0f;
    else if (g == joaat("GROUP_SMG")) dmg = 50.0f;
    else if (g == joaat("GROUP_MG")) dmg = 65.0f;
    else if (g == joaat("GROUP_RIFLE")) dmg = 70.0f;
    else if (g == joaat("GROUP_SNIPER")) dmg = 300.0f;
    else if (g == joaat("GROUP_SHOTGUN")) dmg = 220.0f - 160.0f * clampf((dist - 7.0f) / 18.0f, 0.0f, 1.0f);
    return static_cast<int>(dmg * g_gunDamagePercent / 100.0f);
}

constexpr std::uint64_t kFollowUpMs = 140;
constexpr float kHeadshot = 2.2f;   // a shot at the head counts for this much more

template <class Spare>
void settle_follow_ups(CloneSlot& c, bool applyDamage, std::uint64_t now, const Spare& spare) {
    for (std::size_t i = 0; i < c.followUps.size();) {
        const auto f = c.followUps[i];
        // The shot it belongs to has not been confirmed yet: no damage for a gun that did not fire.
        const bool undecided = c.pendingShot.type && c.pendingShot.real && f.dueMs == c.lastShotMs + kFollowUpMs;
        if (now < f.dueMs || undecided) {
            if (!undecided && !f.marked && valid(f.target) && A::DOES_ENTITY_EXIST(f.target) && !spare(f.target)) {
                c.followUps[i].marked = true;
                mark_hit(c, f.target, f.head ? HitMarks::Head : HitMarks::Body, now);
            }
            ++i;
            continue;
        }
        c.followUps.erase(c.followUps.begin() + static_cast<std::ptrdiff_t>(i));
        if (!applyDamage || !valid(f.target) || !A::DOES_ENTITY_EXIST(f.target) || spare(f.target)) continue;
        // Often the game books a round only after the hit was due, and no mark was ever shown.
        if (!f.marked) mark_hit(c, f.target, f.head ? HitMarks::Head : HitMarks::Body, now);
        const int health = A::GET_ENTITY_HEALTH(f.target);
        const int missing = f.damage - std::max(0, f.health - health);
        if (health <= 0 && f.health > 0) mark_hit(c, f.target, HitMarks::Kill, now);
        if (health <= 0 || missing <= 0) continue;   // the real bullet did it all
        A::APPLY_DAMAGE_TO_PED(f.target, missing, 0, c.actor, false, f.weapon);
        const int after = A::GET_ENTITY_HEALTH(f.target);
        if (after <= 0) mark_hit(c, f.target, HitMarks::Kill, now);
        for (auto& other : c.followUps) if (same(other.target, f.target)) other.health = std::min(other.health, after);
    }
}

void observe_clone_shot(CloneSlot& c, AmmoNatives ammo, bool infinite, std::uint64_t now) {
    const auto shot = c.pendingShot;
    if (!shot.type) return;
    c.pendingShot = {};
    if (shot.infinite != infinite) return;
    const int next = ammo_stock(c.actor, shot.type);
    const char* outcome = "unconfirmed";
    if (shot.real) {
        // Infinite ammo with the real trigger: a spent round means the gun itself fired.
        if (next >= 0 && next < shot.before) {
            if (ammo.write && ammo.restoreStock) A::SET_PED_AMMO_BY_TYPE(c.actor, shot.type, shot.before, 0);
            c.triggerMisses = 0;
            if (!is_real_gun(shot.weapon)) g_realGuns.push_back(shot.weapon);
            outcome = "real";
        } else if (now - c.lastShotMs < 250) {
            c.pendingShot = shot;
            return;
        } else if (is_real_gun(shot.weapon)) {
            // Fill the magazine and pull again; then a proper reload; only then help out with a spawned
            // bullet, and keep trying the real trigger so the gun's own sound comes back.
            static const bool canRefill = shvi::api()->native_exists(shvi_engine_hash("_REFILL_AMMO_IN_CURRENT_PED_WEAPON")) != 0;
            static const bool canReload = shvi::api()->native_exists(shvi_engine_hash("MAKE_PED_RELOAD")) != 0;
            ++c.triggerMisses;
            c.shotsSinceReload = 0;
            const std::uint64_t due = c.lastShotMs + kFollowUpMs;
            c.followUps.erase(std::remove_if(c.followUps.begin(), c.followUps.end(),
                [due](const auto& f) { return f.dueMs == due; }), c.followUps.end());
            if (c.triggerMisses == 2 && canReload) {
                A::MAKE_PED_RELOAD(c.actor);
                c.reloadUntilMs = now + 500;
                outcome = "reload";
            } else {
                if (canRefill) A::_REFILL_AMMO_IN_CURRENT_PED_WEAPON(c.actor);
                outcome = "refill";
                if (c.triggerMisses > 2) {
                    emit_clone_ray(c.actor, shot.weapon, shot.ray);
                    outcome = "spawned";
                }
            }
        } else {
            ++c.triggerMisses;
            emit_clone_ray(c.actor, shot.weapon, shot.ray);
            outcome = "spawned";
        }
        if (c.triggerMisses == 3 && !is_real_gun(shot.weapon)) c.triggerRetryMs = now + 6000;
        if (c.triggerMisses == 3 && !is_real_gun(shot.weapon))
            shvi::api()->log("story_probe: the real trigger does not fire this gun; back to spawned bullets");
    } else if (infinite) {
        if (ammo.write && next >= 0 && next < shot.before)
            A::SET_PED_AMMO_BY_TYPE(c.actor, shot.type, shot.before, 0);
        outcome = "infinite";
    } else if (next == shot.before - 1 && next >= 0) {
        // Consume the pending request before dispatch. One native debit
        // authorizes one original volley, including the last round at zero.
        if (native_hit(c.actor, shot)) {
            outcome = "suppressed";
            mark_hit(c, shot.target, A::GET_ENTITY_HEALTH(shot.target) <= 0 ? HitMarks::Kill : HitMarks::Body, now);
        } else if (emit_clone_ray(c.actor, shot.weapon, shot.ray, false)) {
            outcome = "assisted";
            if (valid(shot.target) && A::DOES_ENTITY_EXIST(shot.target) && !g_sense.blocked(c.actor, shot.target))
                mark_hit(c, shot.target, HitMarks::Body, now);
            // Some hosts may debit the assisted ray too. Only restore a
            // second debit observed synchronously across this exact volley.
            if (ammo.write && next > 0) {
                const int after = ammo_stock(c.actor, shot.type);
                if (after >= 0 && after < next)
                    A::SET_PED_AMMO_BY_TYPE(c.actor, shot.type, next, 0);
            }
        }
    } else if ((next == shot.before || next < 0) && now - c.lastShotMs < 250) {
        // Most debits arrive later than the next tick. Expiry only cancels
        // an unconfirmed request, never grants a shot or deducts stock.
        c.pendingShot = shot;
        return;
    }
    char line[200];
    std::snprintf(line, sizeof(line),
        "story_probe: ammo %s weapon=%08X before=%d immediate=%d next=%d damage=%s delay=%llu",
        c.slotId < kMaxClones ? coop_menu::slot_tag(c.slotId) : "P1", shot.weapon, shot.before, shot.immediate, next, outcome,
        static_cast<unsigned long long>(now - c.lastShotMs));
    shvi::api()->log(line);
}

// Whoever a shot was meant for is looked at again a moment later and takes what the bullet fell short by.
void book_hit(CloneSlot& c, std::uint32_t weapon, Ref victim, int health, Vec3 from, Vec3 at, std::uint64_t now, bool hasWpnGroup) {
    if (c.followUps.size() >= 16 || g_sense.blocked(c.actor, victim)) return;
    const bool head = g_vitals.on_head(c.actor, victim, now);
    c.followUps.push_back({victim, health,
        static_cast<int>(static_cast<float>(shot_damage(weapon, std::sqrt(dist_sq(from, at)), hasWpnGroup)) *
            (head ? kHeadshot : 1.0f)), weapon, now + kFollowUpMs, head});
}

// Rounds in the magazine of the gun in hand, -1 when not known. size: how many fit in.
int gun_rounds(Ref ped, int* size = nullptr) {
    static const bool available = shvi::api()->native_exists(shvi_engine_hash("VI_COOP_GUN_ROUNDS")) != 0;
    if (!available || !valid(ped)) return -1;
    const std::int32_t v = shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_GUN_ROUNDS"), ped.lo, ped.hi);
    if (v < 0) return -1;
    if (size) *size = v >> 16;
    return v & 0xFFFF;
}

void begin_reload(CloneSlot& c, std::uint32_t weapon, std::uint64_t now, bool onFoot) {
    static const bool canReload = shvi::api()->native_exists(shvi_engine_hash("MAKE_PED_RELOAD")) != 0;
    c.reload.sinceMs = now;
    c.reload.step = 1;
    c.reload.weapon = weapon;
    c.reload.onFoot = onFoot;
    c.reloadUntilMs = now + 2500;   // for the display
    if (canReload) A::MAKE_PED_RELOAD(c.actor);
}

// Once per tick. The magazine is empty: the game is asked to reload, then told to, and if there is still
// nothing in it the mod fills it. The aiming task is not given again meanwhile, that would break it off.
void follow_reload(CloneSlot& c, AmmoNatives ammo, std::uint64_t now) {
    Reload& r = c.reload;
    if (!r.sinceMs) return;
    static const bool canTask = shvi::api()->native_exists(shvi_engine_hash("TASK_RELOAD_WEAPON")) != 0;
    // Not SET_AMMO_IN_CLIP: it faults in the game.
    static const bool canRefill = shvi::api()->native_exists(shvi_engine_hash("_REFILL_AMMO_IN_CURRENT_PED_WEAPON")) != 0;
    const std::uint64_t took = now - r.sinceMs;
    int size = 0;
    const int rounds = gun_rounds(c.actor, &size);
    if (rounds != 0 || took > 5000) {
        if (rounds == 0) r.blockedUntilMs = now + 10000;   // nothing helps: back to the old way for a while
        static int logged = 0;
        if (logged < 40) {
            ++logged;
            char line[144];
            std::snprintf(line, sizeof(line), "story_probe: %s %08X empty: %s after %d ms, %d of %d rounds",
                          c.slotId < kMaxClones ? coop_menu::slot_tag(c.slotId) : "P1", r.weapon,
                          rounds <= 0 ? "not reloaded" : r.step == 1 ? "reloaded" : r.step == 2 ? "reloaded as a task" : "filled by the mod",
                          static_cast<int>(took), rounds, size);
            shvi::api()->log(line);
        }
        r.sinceMs = 0;
        r.step = 0;
        r.aimAgain = r.onFoot;
        c.reloadUntilMs = 0;
        c.triggerMisses = 0;
        c.shotsSinceReload = 0;
        return;
    }
    const bool busy = ammo.reloadState && A::IS_PED_RELOADING(c.actor);
    if (r.step == 1 && took >= 400 && !busy) {
        r.step = 2;
        if (canTask && r.onFoot) A::TASK_RELOAD_WEAPON(c.actor, true);
    } else if (took >= (busy ? 3500u : 1600u) && r.step < 3) {
        r.step = 3;
        if (canRefill && (!ammo.read || read_ammo(c.actor, r.weapon).total > 0)) A::_REFILL_AMMO_IN_CURRENT_PED_WEAPON(c.actor);
    }
}

void fire_clone_weapon(CloneSlot& c, std::uint32_t weaponHash, Vec3 aimPos, std::uint64_t now,
                       bool hasWpnGroup, bool hasMaxClip, bool hasReload, bool hasWpnEnt,
                       bool hasShootIgnore, bool hasShootBullet, AmmoNatives ammo, bool infinite, Ref target = {},
                       const Vec3* originOverride = nullptr, bool onFoot = false) {
    const auto ray_origin = [&]() { return originOverride ? *originOverride : clone_ray_origin(c.actor, hasWpnEnt); };
    // A fast gun fires again before the game has booked the last round; only a gun known to fire for real.
    const bool overlap = c.pendingShot.type && infinite && c.pendingShot.real && c.pendingShot.weapon == weaponHash &&
        is_real_gun(weaponHash);
    if (c.reload.sinceMs) return;
    const int rounds = now < c.reload.blockedUntilMs ? -1 : gun_rounds(c.actor);
    if (rounds == 0 && weaponHash && (!infinite || ammo.realShots)) {
        std::uint32_t inHand = 0;
        clone_current_weapon(c.actor, ammo.current, ammo.held, &inHand);
        if (is_firearm_weapon(inHand) && inHand != 0xAFEF2A99u && (!ammo.read || read_ammo(c.actor, inHand).total > 0)) {
            begin_reload(c, inHand, now, onFoot);
            return;
        }
    }
    if ((c.pendingShot.type && !overlap) || !weaponHash || now < c.reloadUntilMs || !finite(aimPos)) return;
    if ((!hasShootIgnore && !hasShootBullet) || (!infinite && (!ammo.read || !ammo.trigger))) return;
    if (g_targets.blocks_shot(c.actor, ray_origin(), aimPos, c.freeAim.on ? c.freeAim.onEntity : Ref{})) return;

    int pellets = 1;
    float spread = 0.0f;
    if (hasWpnGroup && A::GET_WEAPONTYPE_GROUP(weaponHash) == joaat("GROUP_SHOTGUN")) { pellets = 6; spread = 0.05f; }
    const GunState gun = g_guns.of(c.actor);
    const int intervalMs = Guns::interval(gun.paceMs, weaponHash, hasWpnGroup);
    g_guns.tell(weaponHash, gun, intervalMs);
    if (!c.fireClock.due(weaponHash, now, intervalMs, gun.state)) return;

    if (ammo.reloadState && A::IS_PED_RELOADING(c.actor) && dispatched()) {
        c.shotsSinceReload = 0;
        return;
    }
    // The menu selection may still be streaming. Sample the weapon the HUD
    // sees rather than charging a cached loadout or a previously held SMG.
    std::uint32_t equipped = 0;
    clone_current_weapon(c.actor, ammo.current, ammo.held, &equipped);
    if (!is_firearm_weapon(equipped) || equipped == 0xAFEF2A99u || hand_held(equipped, hasWpnGroup)) return;
    weaponHash = equipped;
    const auto before = ammo.read ? read_ammo(c.actor, weaponHash) : AmmoSample{};
    const bool bookedLast = overlap && before.total < c.pendingShot.before;
    // Still not booked after a while: the gun is not firing, let the check further up sort that out first.
    if (overlap && !bookedLast && now - c.pendingShot.sinceMs > 150) return;
    if (!infinite) {
        if (before.total <= 0) return;
        PendingShot shot{weaponHash, before.type, before.total};
        shot.ray = {ray_origin(), aimPos, pellets, spread, hasShootIgnore, hasShootBullet};
        shot.target = valid(target) || !c.freeAim.on || !valid(c.freeAim.onEntity) || !A::DOES_ENTITY_EXIST(c.freeAim.onEntity) ||
            !A::IS_ENTITY_A_PED(c.freeAim.onEntity) ? target : c.freeAim.onEntity;
        if (valid(shot.target) && ammo.damageSource) {
            shot.health = A::GET_ENTITY_HEALTH(shot.target);
            if (!dispatched()) return;
            shot.hitBefore = A::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(shot.target, c.actor, true, true);
            if (!dispatched()) return;
        }
        A::_SHOOT_TRIGGER_AT_COORDS(c.actor, aimPos, true, 0.f, 0, 0.f);
        c.lastShotMs = now;
        c.fireClock.fired(now, intervalMs);
        if (!dispatched()) {
            shvi::api()->log("story_probe: ammo trigger dispatch failed");
            return;
        }
        shot.immediate = ammo_stock(c.actor, before.type);
        c.pendingShot = shot;
        return;
    }

    // The assisted rays do not expose an inventory UID. Preserve the existing
    // reload cadence only with a real capacity. Never use it as a HUD count.
    if (weaponHash != c.clipWeapon) {
        c.clipWeapon = weaponHash;
        c.shotsSinceReload = 0;
        c.reloadCapacity = 0;
    }
    if (hasMaxClip && !c.reloadCapacity) {
        const int capacity = A::GET_MAX_AMMO_IN_CLIP(c.actor, weaponHash);
        if (dispatched() && capacity > 0) c.reloadCapacity = capacity;
    }
    if (rounds < 0 && c.reloadCapacity && c.shotsSinceReload >= c.reloadCapacity) {   // only without the gun's own count
        if (hasReload) A::MAKE_PED_RELOAD(c.actor);
        c.reloadUntilMs = now + 1800;
        c.shotsSinceReload = 0;
        return;
    }
    const CloneRay ray{ray_origin(), aimPos, pellets, spread, hasShootIgnore, hasShootBullet};
    if (weaponHash != c.triggerWeapon) {
        c.triggerWeapon = weaponHash;
        c.triggerMisses = 0;
    }
    if (c.triggerMisses >= 3 && now >= c.triggerRetryMs) c.triggerMisses = 2;
    if (ammo.realShots && ammo.trigger && before.type && before.total > 1 &&
        (c.triggerMisses < 3 || is_real_gun(weaponHash))) {
        // The gun fires for real: its own sound, flash and bullet. Whoever it was aimed at is checked
        // a moment later and takes the damage if the bullet missed (see settle_follow_ups).
        Ref victim = target;
        if (!valid(victim)) victim = c.freeAim.on && valid(c.freeAim.onEntity) && A::DOES_ENTITY_EXIST(c.freeAim.onEntity)
            ? c.freeAim.onEntity : Ref{};
        A::_SHOOT_TRIGGER_AT_COORDS(c.actor, aimPos, true, 0.f, 0, 0.f);
        c.lastShotMs = now;
        c.fireClock.fired(now, intervalMs);
        if (c.reloadCapacity) ++c.shotsSinceReload;
        if (!dispatched()) {
            g_realGuns.erase(std::remove(g_realGuns.begin(), g_realGuns.end(), weaponHash), g_realGuns.end());
            c.triggerMisses = 3;
            c.triggerRetryMs = now + 60000;
            return;
        }
        if (valid(victim) && A::IS_ENTITY_A_PED(victim)) {
            book_hit(c, weaponHash, victim, A::GET_ENTITY_HEALTH(victim), ray.from, aimPos, now, hasWpnGroup);
        } else if (valid(victim)) {
            emit_clone_ray(c.actor, weaponHash, ray, false);   // cars and props: keep the sure hit
        }
        const std::uint64_t since = overlap && !bookedLast ? c.pendingShot.sinceMs : now;
        const int booked = overlap ? std::max(c.pendingShot.before, before.total) : before.total;
        c.pendingShot = {weaponHash, before.type, booked, before.total, true};
        c.pendingShot.ray = ray;
        c.pendingShot.real = true;
        c.pendingShot.sinceMs = since;
        return;
    }
    if (!emit_clone_ray(c.actor, weaponHash, ray)) return;
    if (c.reloadCapacity) ++c.shotsSinceReload;
    c.lastShotMs = now;
    c.fireClock.fired(now, intervalMs);
    // Restore only an actual debit. Never grant a stockpile, touch P1 or
    // enable the engine's infinite-clip flag (which disables reloads).
    if (before.type) {
        const int after = ammo_stock(c.actor, before.type);
        c.pendingShot = {weaponHash, before.type, before.total, after, true};
        if (ammo.write && after >= 0 && after < before.total)
            A::SET_PED_AMMO_BY_TYPE(c.actor, before.type, before.total, 0);
    }
}

class CoopDamageRules {
public:
    explicit CoopDamageRules(bool supported) : supported_(supported) {}

    void Apply(Ref actor, std::uint32_t group, bool friendlyFireEnabled) {
        if (!supported_ || !valid(actor)) return;
        if (!friendlyFireEnabled && group == 0) return;
        const auto it = Find(actor);
        const bool sameGroup = it != blocked_.end() && it->group == group;
        if (it != blocked_.end() && (friendlyFireEnabled || it->group != group)) {
            Restore(it);
        }
        if (friendlyFireEnabled || !A::DOES_ENTITY_EXIST(actor)) return;
        A::SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP(actor, false, group);
        if (!sameGroup) blocked_.push_back({actor, group});
    }

    void ApplyProtagonist(Ref actor, std::uint32_t group, bool friendlyFireEnabled) {
        if (!same(protagonist_, actor)) Release(protagonist_);
        protagonist_ = actor;
        Apply(actor, group, friendlyFireEnabled);
    }

    void Release(Ref actor) {
        const auto it = Find(actor);
        if (it != blocked_.end()) Restore(it);
    }

private:
    struct Block {
        Ref actor;
        std::uint32_t group;
    };
    using BlockIterator = std::vector<Block>::iterator;

    BlockIterator Find(Ref actor) {
        return std::find_if(blocked_.begin(), blocked_.end(),
            [actor](const Block& block) { return same(block.actor, actor); });
    }

    void Restore(BlockIterator it) {
        if (A::DOES_ENTITY_EXIST(it->actor)) {
            A::SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP(it->actor, true, it->group);
        }
        blocked_.erase(it);
    }

    bool supported_;
    Ref protagonist_{};
    std::vector<Block> blocked_;
};

constexpr int kDriverSeat = -1;

struct VehicleEntryLockActions {
    bool unlock;
    bool breakWindow;
};

constexpr VehicleEntryLockActions vehicle_entry_lock_actions(int lockStatus, int seat, bool npcDriverInSeat) {
    return {lockStatus != 0 && lockStatus != 1,
            seat == kDriverSeat && !npcDriverInSeat && (lockStatus == 7 || lockStatus == 2)};
}
constexpr int kFrontPassengerSeat = 0;
constexpr int kVehicleEntryTimeoutMs = 8000;

void clear_clone_veh_target(CloneSlot& c) {
    c.targetVeh = {};
    c.targetSeat = -2;
    c.targetVehUntilMs = 0;
}

bool prefer_protagonist_vehicle(float playerDistanceSq, std::optional<float> otherDistanceSq) {
    return playerDistanceSq <= 10.0f * 10.0f &&
        (!otherDistanceSq || *otherDistanceSq > 3.0f * 3.0f);
}

struct PlayerIndicators {
    struct Slot {
        Ref actor{};
        bool inVehicle = false;
        coop_health::Gauge gauge{};
        std::string ammo;
        bool empty = false;
        bool unlimited = false;
        int magazine = -1, magazineSize = 0, pool = -1;   // rounds in the gun and besides it, -1 when not known
        bool reloading = false;
        std::uint32_t weapon = 0;
        std::uint64_t reloadUntil = 0;
        std::uint32_t reloadWeapon = 0;
        bool aiming = false;
        bool shown = false;   // the counter is worth its place on screen right now
    };
    std::array<Slot, 4> slots{};
    // When a counter last changed: in a car it goes away again by itself.
    struct Change { Ref actor{}; std::uint32_t weapon = 0; int magazine = -1, pool = -1; std::uint64_t ms = 0; };
    std::array<Change, 4> changes{};

    void refresh(Ref player, bool inVehicle, const std::vector<CloneSlot>& clones,
                 const std::vector<bool>& vehicles, bool readHealth, float dt) {
        std::array<Slot, 4> active{};
        for (std::size_t i = 0; i < clones.size(); ++i) {
            const auto& c = clones[i];
            if (c.slotId >= 3 || detaching(c.actor) || !valid(c.actor) || !A::DOES_ENTITY_EXIST(c.actor)) continue;
            active[c.slotId + 1] = {c.actor, i < vehicles.size() && vehicles[i]};
            active[c.slotId + 1].reloadUntil = c.reloadUntilMs;
            active[c.slotId + 1].reloadWeapon = c.clipWeapon;
            active[c.slotId + 1].aiming = c.wasAiming;
            active[0] = {player, inVehicle};
        }
        for (std::size_t i = 0; i < slots.size(); ++i) {
            auto& slot = active[i];
            if (!readHealth || !valid(slot.actor)) continue;
            slot.gauge = slots[i].gauge;
            const int current = A::GET_ENTITY_HEALTH(slot.actor);
            const int maximum = A::GET_ENTITY_MAX_HEALTH(slot.actor, false);
            slot.gauge.update(current, maximum, dt, !same(slot.actor, slots[i].actor));
        }
        slots = std::move(active);
    }

    // P2-P4 only: the game has its own counter for P1.
    void sample_ammo(bool infinite, AmmoNatives natives, bool current, bool held, bool gunCheck, std::uint64_t now) {
        for (std::size_t i = 1; i < slots.size(); ++i) {
            auto& slot = slots[i];
            if (!valid(slot.actor)) continue;
            sample_slot(slot, infinite, natives, current, held, gunCheck, now);
            auto& seen = changes[i];
            if (!same(seen.actor, slot.actor) || seen.weapon != slot.weapon || seen.magazine != slot.magazine ||
                seen.pool != slot.pool || slot.aiming || slot.reloading)
                seen = {slot.actor, slot.weapon, slot.magazine, slot.pool, now};
            const std::uint64_t age = now - seen.ms;
            if (!slot.weapon) slot.shown = false;                                    // bare hands
            else if (slot.magazine < 0 && slot.pool < 0 && !slot.unlimited) slot.shown = age < 2500;   // a bat: just its name
            else slot.shown = !slot.inVehicle || age < 4000;
        }
    }

private:
    static void sample_slot(Slot& slot, bool infinite, AmmoNatives natives, bool current, bool held, bool gunCheck,
                            std::uint64_t now) {
        std::uint32_t weapon = 0;
        clone_current_weapon(slot.actor, current, held, &weapon);
        if (!weapon || weapon == joaat("WEAPON_UNARMED") || weapon == 0xAFEF2A99u || !is_firearm_weapon(weapon)) return;
        const auto* named = named_weapon(weapon);
        if (named && named->kind == WeaponKind::Melee) {
            slot.weapon = weapon;
            slot.ammo = named->name;
            return;
        }
        const bool thrown = named && named->kind == WeaponKind::Thrown;
        if (!thrown && gunCheck && (!A::IS_WEAPON_A_GUN(weapon) || !dispatched())) return;
        if (!thrown) slot.magazine = gun_rounds(slot.actor, &slot.magazineSize);
        if (infinite) {
            slot.unlimited = true;
        } else {
            if (!natives.read) return;
            const auto sample = read_ammo(slot.actor, weapon);
            if (sample.total < 0) return;
            slot.empty = sample.total == 0;
            // The total counts the rounds in the gun too: an empty gun was still read as a full magazine.
            if (slot.magazine > sample.total) slot.magazine = sample.total;
            slot.ammo = std::to_string(sample.total);
            slot.pool = slot.magazine >= 0 ? std::max(0, sample.total - slot.magazine) : sample.total;
        }
        slot.weapon = weapon;
        slot.reloading = !slot.empty && ((slot.reloadWeapon == weapon && now < slot.reloadUntil) ||
                                         (natives.reloadState && A::IS_PED_RELOADING(slot.actor)));
    }
};

constexpr std::array<shvi::ui::Color, 4> kPlayerColors{{
    {90, 235, 255, 245}, {95, 245, 130, 245}, {255, 185, 70, 245}, {245, 110, 235, 245}
}};

shvi::ui::Color health_color(float fraction) {
    const auto mix = [](int a, int b, float t) { return static_cast<std::uint8_t>(a + (b - a) * t); };
    const float low = std::min(1.f, fraction * 2);
    const float high = std::max(0.f, fraction * 2 - 1);
    return {mix(255, 86, high), mix(75, 222, low), mix(72, 122, high), 255};
}

void append_health_bar(shvi::ui::DrawList& out, const coop_health::Gauge& gauge,
                       float x, float y, float w, float h) {
    using Cmd = shvi::ui::DrawCmd;
    out.push_back({Cmd::Rect, x, y, w, h, {54, 55, 62, 245}, {}});
    if (gauge.fill > 0)
        out.push_back({Cmd::Rect, x, y, w * gauge.fill, h, health_color(gauge.fill), {}});
}

// White letters with a dark edge, readable on anything without a panel behind them.
void append_outlined(shvi::ui::DrawList& out, float x, float y, const std::string& text, shvi::ui::Color ink, float scale,
                     shvi::ui::Align align) {
    using namespace shvi::ui;
    constexpr float dx = 1.2f / 1920.0f, dy = 1.2f / 1080.0f;
    for (const auto& [ox, oy] : {std::pair{-dx, -dy}, std::pair{dx, -dy}, std::pair{-dx, dy}, std::pair{dx, dy}})
        out.push_back({DrawCmd::Text, x + ox, y + oy, 0, 0, {0, 0, 0, 190}, text, scale, font::Bold, align});
    out.push_back({DrawCmd::Text, x, y, 0, 0, ink, text, scale, font::Bold, align});
}

// One small line per teammate under the game's own ammo counter, and drawn like it: rounds in the gun large and
// white, the rest smaller and grey, no panel. Health comes with it as a thin line; everybody: also P1 and players
// with nothing to count (Health Bars set to HUD only). Returns where the lines end.
float append_health_hud(shvi::ui::DrawList& out, const PlayerIndicators& players, bool showHealth = true, float scale = 1.0f,
                        bool everybody = true) {
    using namespace shvi::ui;
    const float right = .970f;
    const Color white{242, 243, 247, 255}, dim{176, 180, 190, 255}, red{255, 75, 72, 255}, amber{255, 190, 70, 255};
    float y = .200f;
    // Draw the infinity glyph even on overlay fonts limited to ASCII.
    const auto infinity = [&](float x0, float y0, float size, Color ink) {
        constexpr const char* glyph[] = { "011000110", "100101001", "100010001", "100101001", "011000110" };
        for (int r = 0; r < 5; ++r)
            for (int x = 0; x < 9; ++x)
                if (glyph[r][x] == '1')
                    out.push_back({DrawCmd::Rect, x0 + x * .0015f * size, y0 + r * .0025f * size, .0016f * size, .0026f * size, ink, {}});
    };
    for (std::size_t i = 0; i < players.slots.size(); ++i) {
        const auto& slot = players.slots[i];
        const bool ammo = i && slot.shown;
        const bool bar = showHealth && slot.gauge.maximum && (ammo || everybody);
        if (!ammo && !bar) continue;
        const float left = right - .102f * scale;
        append_outlined(out, left, y + .006f * scale, coop_menu::kPlayerTags[i], kPlayerColors[i], .25f * scale, Align::Left);
        if (bar) append_health_bar(out, slot.gauge, left, y + .026f * scale, (ammo ? .016f : .102f) * scale, .0035f * scale);
        if (ammo) {
            const WeaponKind kind = named_weapon(slot.weapon) ? named_weapon(slot.weapon)->kind : WeaponKind::Other;
            if (const std::string* file = weapon_art_file(slot.weapon, kind)) {
                const float w = .030f * scale;
                out.push_back({DrawCmd::Image, left + .020f * scale, y + .003f * scale, w, w * .5f * (16.f / 9.f), {255, 255, 255, 235}, *file});
            }
            if (slot.magazine >= 0) {
                const bool low = slot.magazineSize > 0 && slot.magazine * 4 <= slot.magazineSize;
                const Color ink = slot.empty || slot.magazine == 0 ? red : (low || slot.reloading ? amber : white);
                const float split = right - .026f * scale;
                append_outlined(out, split, y, std::to_string(slot.magazine), ink, .38f * scale, Align::Right);
                if (slot.unlimited) infinity(split + .005f * scale, y + .012f * scale, 1.1f * scale, dim);
                else append_outlined(out, split + .004f * scale, y + .005f * scale, std::to_string(std::max(0, slot.pool)),
                                     slot.pool == 0 ? red : dim, .29f * scale, Align::Left);
            } else if (slot.unlimited) {
                infinity(right - .016f * scale, y + .012f * scale, 1.1f * scale, white);
            } else if (!slot.ammo.empty()) {
                append_outlined(out, right, y + (slot.ammo.size() > 5 ? .007f : .002f) * scale, slot.ammo, slot.empty ? red : white,
                                (slot.ammo.size() > 5 ? .22f : .36f) * scale, Align::Right);
            }
        }
        y += .036f * scale;
    }
    return y;
}

// What a crosshair is on: a small red dot for somebody after the team, a white one for anybody else, none for teammates.
enum class AimedAt { Nobody, Person, Enemy };
void append_target_dot(shvi::ui::DrawList& out, float x, float y, AimedAt on) {
    if (on == AimedAt::Nobody) return;
    const bool enemy = on == AimedAt::Enemy;
    const auto dot = [&](float px, shvi::ui::Color ink) {
        out.push_back({shvi::ui::DrawCmd::Rect, x - px / 3840.0f, y - px / 2160.0f, px / 1920.0f, px / 1080.0f, ink, {}});
    };
    dot(enemy ? 8.0f : 6.0f, {0, 0, 0, 150});
    dot(enemy ? 6.0f : 4.0f, enemy ? shvi::ui::Color{240, 48, 42, 255} : shvi::ui::Color{255, 255, 255, 220});
}

// Marker over a downed (or out-of-range) player: title, hint line and optional progress bar.
void append_status_marker(shvi::ui::DrawList& out, float sx, float sy, shvi::ui::Color accent,
                          const std::string& title, const std::string& hint, float progress) {
    using namespace shvi::ui;
    constexpr float w = .150f;
    const bool bar = progress >= 0.0f;
    const float h = bar ? .050f : .040f;
    const float x = std::clamp(sx - w * 0.5f, .005f, .995f - w);
    const float y = std::max(.005f, sy - h);
    out.push_back({DrawCmd::Rect, x, y, w, h, {12, 14, 18, 210}, {}});
    out.push_back({DrawCmd::Rect, x, y, w, .0026f, accent, {}});
    out.push_back({DrawCmd::Text, x + w * 0.5f, y + .005f, 0, 0, accent, title, .27f, font::Bold, Align::Center});
    out.push_back({DrawCmd::Text, x + w * 0.5f, y + .022f, 0, 0, {232, 234, 240, 255}, hint, .21f, font::Bold,
                   Align::Center});
    if (bar) {
        const float bx = x + .008f, bw = w - .016f, by = y + h - .011f;
        out.push_back({DrawCmd::Rect, bx, by, bw, .006f, {54, 55, 62, 245}, {}});
        out.push_back({DrawCmd::Rect, bx, by, bw * std::clamp(progress, 0.0f, 1.0f), .006f, {86, 222, 122, 255}, {}});
    }
}

// Free-aim laser: a dotted line from the gun to where the line of sight hits, in the player's colour.
// Free-aim laser on the overlay. The overlay only draws rectangles, so the beam is laid down
// as overlapping 2-pixel squares about a pixel apart (reads as a smooth line at any angle),
// with a soft wider glow under it, brighter towards the target. The end is a round dot
// with a dark ring and four ticks so it stays readable on bright and dark ground alike.
void append_laser(shvi::ui::DrawList& out, Vec3 from, Vec3 to, shvi::ui::Color color) {
    using namespace shvi::ui;
    constexpr float px = 1.0f / 1920.0f, py = 1.0f / 1080.0f;   // one 1080p pixel
    const auto project = [](Vec3 p, float& x, float& y) {
        x = y = 0.0f;
        return finite(p) && A::GET_SCREEN_COORD_FROM_WORLD_COORD(p, shvi_p2u(&x), shvi_p2u(&y)) &&
            x > -0.2f && x < 1.2f && y > -0.2f && y < 1.2f;
    };
    float ax, ay, bx, by;
    if (!project(from, ax, ay)) return;
    // If the far end is behind the camera, shorten the beam until it projects.
    Vec3 end = to;
    bool ok = project(end, bx, by);
    for (float t : {0.6f, 0.35f, 0.15f}) {
        if (ok) break;
        end = Vec3{from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t, from.z + (to.z - from.z) * t};
        ok = project(end, bx, by);
    }
    if (!ok) return;
    const auto square = [&](float x, float y, float sizePx, Color c) {
        if (x < 0.0f || x > 1.0f || y < 0.0f || y > 1.0f) return;
        out.push_back({DrawCmd::Rect, x - sizePx * px * 0.5f, y - sizePx * py * 0.5f, sizePx * px, sizePx * py, c, {}});
    };
    const auto disc = [&](float cx, float cy, float radiusPx, Color c) {
        // One rectangle per pixel row: a round dot.
        const int r = std::max(1, static_cast<int>(radiusPx + 0.5f));
        for (int row = -r; row <= r; ++row) {
            const float half = std::sqrt(std::max(0.0f, radiusPx * radiusPx - static_cast<float>(row * row)));
            if (half < 0.5f) continue;
            out.push_back({DrawCmd::Rect, cx - half * px, cy + (row - 0.5f) * py, 2.0f * half * px, py, c, {}});
        }
    };
    const float lenPx = std::hypot((bx - ax) / px, (by - ay) / py);
    // Stop the beam at the dot's dark ring so it does not run through the reticle.
    const float stopPx = 7.0f;
    if (lenPx > stopPx + 2.0f) {
        const float usable = 1.0f - stopPx / lenPx;
        const int coreSteps = std::clamp(static_cast<int>(lenPx * usable / 1.2f), 2, 900);
        const int glowSteps = std::clamp(static_cast<int>(lenPx * usable / 3.0f), 2, 360);
        for (int i = 0; i <= glowSteps; ++i) {
            const float t = usable * static_cast<float>(i) / glowSteps;
            Color g = color;
            g.a = static_cast<std::uint8_t>(18 + 42 * t);
            square(ax + (bx - ax) * t, ay + (by - ay) * t, 6.0f, g);
        }
        for (int i = 0; i <= coreSteps; ++i) {
            const float t = usable * static_cast<float>(i) / coreSteps;
            Color c = color;
            c.a = static_cast<std::uint8_t>(70 + 150 * t);
            square(ax + (bx - ax) * t, ay + (by - ay) * t, 2.0f, c);
        }
    }
    if (bx < 0.0f || bx > 1.0f || by < 0.0f || by > 1.0f) return;
    // Reticle: dark ring, coloured dot, white hot centre, four short ticks with a dark edge.
    Color glow = color;
    glow.a = 70;
    disc(bx, by, 9.0f, glow);
    disc(bx, by, 5.5f, {10, 10, 12, 200});
    disc(bx, by, 4.0f, color);
    disc(bx, by, 1.6f, {255, 255, 255, 245});
    const auto tick = [&](float dx, float dy) {
        const bool horizontal = dy == 0.0f;
        const float w = horizontal ? 7.0f : 2.0f, h = horizontal ? 2.0f : 7.0f;
        const float cx = bx + dx * px, cy = by + dy * py;
        out.push_back({DrawCmd::Rect, cx - (w * 0.5f + 1) * px, cy - (h * 0.5f + 1) * py, (w + 2) * px, (h + 2) * py,
                       {10, 10, 12, 190}, {}});
        out.push_back({DrawCmd::Rect, cx - w * 0.5f * px, cy - h * 0.5f * py, w * px, h * py, {255, 255, 255, 235}, {}});
    };
    tick(-14.0f, 0.0f);
    tick(14.0f, 0.0f);
    tick(0.0f, -14.0f);
    tick(0.0f, 14.0f);
}

// Full-width notice under the top of the screen.
void append_banner(shvi::ui::DrawList& out, float y, shvi::ui::Color accent, const std::string& text) {
    using namespace shvi::ui;
    constexpr float w = .46f;
    const float x = .5f - w * 0.5f;
    out.push_back({DrawCmd::Rect, x, y, w, .032f, {12, 14, 18, 205}, {}});
    out.push_back({DrawCmd::Rect, x, y, .004f, .032f, accent, {}});
    out.push_back({DrawCmd::Text, .5f, y + .007f, 0, 0, accent, text, .27f, font::Bold, Align::Center});
}

// What the team did in the fight that just ended.
void append_fight_card(shvi::ui::DrawList& out, const std::array<TeamScore::Tally, TeamScore::kPlayers>& t,
                       const std::array<bool, TeamScore::kPlayers>& playing) {
    using namespace shvi::ui;
    constexpr float w = .365f, rowH = .026f, x = .5f - w * .5f, y = .17f;
    int rows = 0;
    for (std::size_t i = 0; i < t.size(); ++i) rows += playing[i];
    if (!rows) return;
    const int mvp = rows > 1 ? TeamScore::best(t) : -1;
    const float h = .062f + rowH * static_cast<float>(rows);
    const auto text = [&](float tx, float ty, const std::string& s, Color c, float scale, Align align) {
        out.push_back({DrawCmd::Text, tx, ty, 0, 0, c, s, scale, font::Bold, align});
    };
    constexpr Color muted{182, 186, 198, 255}, white{242, 243, 247, 255}, gold{255, 205, 60, 255};
    out.push_back({DrawCmd::Rect, x, y, w, h, {12, 14, 18, 215}, {}});
    out.push_back({DrawCmd::Rect, x, y, w, .003f, gold, {}});
    text(x + .012f, y + .008f, "FIGHT OVER", gold, .30f, Align::Left);
    constexpr std::array<float, 5> cols{.125f, .185f, .235f, .290f, .350f};
    constexpr std::array<const char*, 5> heads{"KILLS", "ASSISTS", "HEAD", "DOWNS", "REVIVES"};
    for (std::size_t k = 0; k < cols.size(); ++k) text(x + cols[k], y + .034f, heads[k], muted, .19f, Align::Right);
    float ry = y + .054f;
    for (std::size_t i = 0; i < t.size(); ++i) {
        if (!playing[i]) continue;
        text(x + .012f, ry, coop_menu::kPlayerTags[i], kPlayerColors[i], .25f, Align::Left);
        if (static_cast<int>(i) == mvp) text(x + .040f, ry, "MVP", gold, .23f, Align::Left);
        const std::array<int, 5> v{t[i].kills, t[i].assists, t[i].heads, t[i].downs, t[i].revives};
        for (std::size_t k = 0; k < cols.size(); ++k) text(x + cols[k], ry, std::to_string(v[k]), white, .24f, Align::Right);
        ry += rowH;
    }
}

// On the left, clear of the health list, the weapon wheels and the map.
void append_challenge(shvi::ui::DrawList& out, const TeamChallenge& t, std::uint64_t now) {
    using namespace shvi::ui;
    if (t.phase == TeamChallenge::Idle) return;
    constexpr float x = .030f, y = .245f, w = .200f;
    const bool won = t.phase == TeamChallenge::Won, lost = t.phase == TeamChallenge::Lost;
    const Color ink = won ? Color{110, 220, 130, 255} : lost ? Color{255, 95, 90, 255} : Color{255, 205, 60, 255};
    out.push_back({DrawCmd::Rect, x, y, w, .062f, {12, 14, 18, 205}, {}});
    out.push_back({DrawCmd::Rect, x, y, .0025f, .062f, ink, {}});
    out.push_back({DrawCmd::Text, x + .009f, y + .006f, 0, 0, ink,
                   won ? "TEAM CHALLENGE DONE" : lost ? "TEAM CHALLENGE FAILED" : "TEAM CHALLENGE", .24f, font::Bold, Align::Left});
    out.push_back({DrawCmd::Text, x + .009f, y + .027f, 0, 0, {242, 243, 247, 255},
                   won ? std::string("Full health and more ammo") : t.text(now), .24f, font::Bold, Align::Left});
    if (!won && !lost)
        out.push_back({DrawCmd::Text, x + w - .007f, y + .006f, 0, 0, {242, 243, 247, 255},
                       std::to_string(t.progress) + " / " + std::to_string(t.goal), .24f, font::Bold, Align::Right});
    constexpr float bar = w - .016f;
    out.push_back({DrawCmd::Rect, x + .009f, y + .051f, bar, .005f, {54, 55, 62, 245}, {}});
    const float fill = bar * std::clamp(static_cast<float>(t.progress) / static_cast<float>(std::max(1, t.goal)), 0.0f, 1.0f);
    if (fill > 0) out.push_back({DrawCmd::Rect, x + .009f, y + .051f, fill, .005f, ink, {}});
}

void append_badge(shvi::ui::DrawList& reticles, float sx, float sy, shvi::ui::Color accent,
                  const char* label, const coop_health::Gauge& gauge, coop_health::Mode healthBars, bool pointer = true) {
    using Cmd = shvi::ui::DrawCmd;
    const std::size_t len = std::strlen(label);
    const float badgeW = std::max(0.024f, 0.012f + static_cast<float>(len) * 0.0056f);
    constexpr float badgeH = 0.022f;
    const float bx = sx - badgeW * 0.5f;
    const bool bar = coop_health::overhead(healthBars) && gauge.maximum;
    const float by = std::max(0.f, sy - badgeH - (bar ? .012f : .004f));
    // Translucent dark pill + colored top accent + centered label + downward head pointer
    reticles.push_back({Cmd::Rect, bx, by, badgeW, badgeH, {12, 14, 18, 195}, {}});
    reticles.push_back({Cmd::Rect, bx, by, badgeW, 0.0024f, accent, {}});
    if (bar) {
        reticles.push_back({Cmd::Rect, bx, by + badgeH, badgeW, .008f, {12, 14, 18, 215}, {}});
        append_health_bar(reticles, gauge, bx + .001f, by + badgeH + .001f, badgeW - .002f, .005f);
    }
    if (pointer) reticles.push_back({Cmd::Rect, sx - .0012f, by + badgeH + (bar ? .008f : 0.f), .0024f, .0045f, accent, {}});
    Cmd txt{};
    txt.kind = Cmd::Text;
    txt.x = sx;
    txt.y = by + 0.0040f;
    txt.scale = 0.24f;
    txt.font = shvi::ui::font::Bold;
    txt.color = accent;
    txt.align = shvi::ui::Align::Center;
    txt.text = label;
    reticles.push_back(std::move(txt));
}

bool ped_is_dead(Ref actor, bool hasIsDead, bool hasPedDead) {
    return (hasIsDead && A::IS_ENTITY_DEAD(actor)) ||
        (hasPedDead && A::IS_PED_DEAD_OR_DYING(actor, true));
}

void move_dead_clones(std::vector<CloneSlot>& clones, std::vector<CloneSlot>& corpses,
                      std::uint64_t now, bool hasIsDead, bool hasPedDead) {
    for (auto it = clones.begin(); it != clones.end();) {
        if (!A::DOES_ENTITY_EXIST(it->actor) || !ped_is_dead(it->actor, hasIsDead, hasPedDead)) {
            ++it;
            continue;
        }
        it->deadSinceMs = now;
        it->nextReviveAttemptMs = 0;
        it->droppedGuns = false;   // the game takes the rest anyway; the loadout comes back after
        corpses.push_back(std::move(*it));
        it = clones.erase(it);
    }
}

template<class Erase, class FreeDevice>
void prune_missing_clones(Ref player, std::vector<CloneSlot>& clones, std::vector<CloneSlot>& corpses,
                          const std::vector<PendingSpawn>& pending, Erase erase, FreeDevice freeDevice) {
    for (auto* slots : {&clones, &corpses}) {
        for (auto it = slots->begin(); it != slots->end();) {
            if (!same(it->actor, player) && (A::DOES_ENTITY_EXIST(it->actor) || !dispatched())) {
                ++it;
                continue;
            }
            const auto slot = it->slotId;
            it = erase(*slots, it);
            if (find_active_clone(clones, slot) == clones.end() &&
                find_active_clone(corpses, slot) == corpses.end() &&
                find_active_clone(pending, slot) == pending.end()) freeDevice(slot);
        }
    }
}

constexpr std::uint64_t kAutoReviveDelayMs = 5000;

// Respawning may resume script ticks before the destination has finished loading.
// Keep the game camera during the transition and separate reunion from overdue revives.
struct RespawnRecovery {
    enum class Step { Normal, Waiting, Reunite };
    bool pending = false;
    bool havePosition = false;
    Vec3 previous{};
    std::uint64_t readyAt = 0, reviveAt = 0, cameraAt = 0;

    Step update(bool available, Vec3 position, bool gameplay, std::uint64_t now) {
        if (!available || !finite(position)) {
            pending = true;
            havePosition = false;
            readyAt = 0;
            return Step::Waiting;
        }
        if (havePosition && dist_sq(position, previous) > 35.0f * 35.0f) {
            pending = true;
            readyAt = 0;
        }
        previous = position;
        havePosition = true;
        if (!pending) return Step::Normal;
        if (!gameplay) {
            readyAt = 0;
            return Step::Waiting;
        }
        if (!readyAt) readyAt = now + 1500;
        if (now < readyAt) return Step::Waiting;
        pending = false;
        reviveAt = now + 1000;
        cameraAt = now + 3000;
        return Step::Reunite;
    }
};

bool auto_revive_due(const CloneSlot& corpse, bool enabled, std::uint64_t now) {
    return enabled && !detaching(corpse.actor) &&
        now >= corpse.deadSinceMs + kAutoReviveDelayMs && now >= corpse.nextReviveAttemptMs;
}

// P1 last stand. While any teammate is alive, P1 is kept out of the game's death
// (WASTED) path: P1 goes down instead, the shared camera frames the living players and
// follows the next player's look input, and P1 waits to be revived. Only when the whole
// team is down does P1 really die and the game's normal WASTED flow run.
// Engine death states (unnamed native 0x7B4746AD264EF619): 0 alive, 4 downed, 5 dying, 6 dead.
constexpr std::uint32_t kPedDeathStateWounded = 3;   // on the ground, bleeding; 1 and 2 are hurt but standing
constexpr std::uint32_t kPedDeathStateDowned = 4;
constexpr std::uint64_t kP1AssistReviveMs = 3000;
constexpr float kP1AssistRadius = 2.5f;
constexpr std::uint64_t kP1ReviveGraceMs = 3000;
constexpr float kTooFarSpread = 20.0f;
constexpr float kTooFarFromP1 = 30.0f;

struct ProtagonistDown {
    bool active = false;
    Ref actor{};
    std::uint64_t sinceMs = 0;
    std::uint64_t assistStartMs = 0;
    std::uint64_t nextRefreshMs = 0;
    std::uint64_t graceUntilMs = 0;
    bool cameraForced = false;
    int lastHealth = -1;
    bool lastAlive = false;
    bool fatal = false;              // killed outright last tick, brought back on this one
    bool posed = false;              // knocked-out pose applied (or deliberately skipped)
    std::uint64_t nextPoseMs = 0;
    int leaveTries = 0;
};

// Aggro sharing. Hostile NPCs normally lock onto P1 even when P2-P4 are closer.
// Every half second, NPCs that are in combat and hostile to the co-op group are sent at
// the nearest living co-op player, with hysteresis so targets do not flicker. NPCs left
// aiming at a downed P1 or a dead teammate move on to someone still standing.
// Only natives that null-check their peds are used here (IS_PED_IN_COMBAT,
// GET_RELATIONSHIP_BETWEEN_PEDS, REGISTER_TARGET, TASK_COMBAT_PED): these run under a
// global script lock, so a fault inside one leaves the lock held and freezes the game.
// GET_CURRENT_TARGET_FOR_PED does not null-check and faults on ordinary NPCs; never call it.
struct AggroMember {
    Ref actor;
    Vec3 pos;
    const char* tag;
    bool suspect = false;   // did something the police are after
};

struct AggroNatives {
    bool inCombat, relationship, registerTarget, taskCombat, isDead, pedDead;
    bool police = false;   // wanted level, relationship group and clearing tasks are all there
    bool blockEvents = false;
    bool leaveCar = false;
};

// Who an attacker should go for: the nearest, with those already on somebody making them count as
// further away. The police only consider whoever did it, as long as one of them is still standing.
int aggro_pick(const std::vector<AggroMember>& team, const std::vector<int>& load, Vec3 from, bool cop, float loadMetres) {
    const bool onlySuspects = cop && std::any_of(team.begin(), team.end(), [](const AggroMember& m) { return m.suspect; });
    int best = -1;
    float bestCost = 0.0f;
    for (std::size_t i = 0; i < team.size(); ++i) {
        if (onlySuspects && !team[i].suspect) continue;
        const float cost = std::sqrt(dist_sq(from, team[i].pos)) + loadMetres * static_cast<float>(load[i]);
        if (best < 0 || cost < bestCost) { best = static_cast<int>(i); bestCost = cost; }
    }
    return best;
}

// An officer told to fight from behind the wheel just keeps driving, past the player and away. Close to a
// player on foot they stop and get out instead.
enum class CarStep { None, Brake, Leave };
CarStep cop_car_step(bool leaving, bool targetOnFoot, Vec3 cop, Vec3 target, float speed) {
    const float range = leaving ? 45.0f : 28.0f;   // once stopping, rolling on a bit does not change it
    if (!targetOnFoot || std::fabs(cop.z - target.z) > 5.0f || dist_sq(cop, target) > range * range) return CarStep::None;
    return speed > 2.0f ? CarStep::Brake : CarStep::Leave;
}

constexpr std::uint32_t kRelationshipNeutral = 3;
constexpr std::uint32_t kRelationshipDislike = 4;
constexpr std::uint32_t kRelationshipHate = 5;
constexpr std::uint32_t kRelationshipPedestrians = 255;

struct AggroShare {
    struct Lock {
        Ref npc;
        Ref target;
        std::uint64_t nextEvalMs;
        bool cop = false, blocked = false;
        int tries = 0;                  // times a cop was sent at the same teammate without taking it up
        std::uint64_t checkMs = 0;
        std::uint64_t stoppingMs = 0;   // told to stop and get out since
        std::uint64_t nextLeaveMs = 0, rideMs = 0;   // rideMs: did not work, let them drive until then
    };
    bool wasWanted = false;
    bool mission = false;   // its police have their own orders
    int carsLogged = 0;
    std::uint64_t nextScanMs = 0;
    std::uint64_t nextLogMs = 0;
    bool disabled = false;
    std::vector<Lock> locks;
    std::vector<std::uint32_t> groupsLogged;

    void reset() {
        nextScanMs = 0;
        // Cops keep theirs: what was changed on them has to be undone when they are let go.
        locks.erase(std::remove_if(locks.begin(), locks.end(), [](const Lock& l) { return !l.cop; }), locks.end());
    }

    // Hands the cops back to the game's own police.
    void release_cops(Ref player, bool standDown) {
        for (const auto& l : locks) {
            if (!l.cop || !valid(l.npc) || !A::DOES_ENTITY_EXIST(l.npc)) continue;
            if (l.blocked) A::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(l.npc, false);
            if (l.tries <= 0 || A::IS_ENTITY_DEAD(l.npc)) continue;
            if (standDown) A::CLEAR_PED_TASKS(l.npc, false, false);
            else A::TASK_COMBAT_PED(l.npc, player, 0u, 0, -1, 0);   // still wanted: P1 is who is left
        }
        locks.erase(std::remove_if(locks.begin(), locks.end(), [](const Lock& l) { return l.cop; }), locks.end());
    }

    void update(const std::vector<AggroMember>& team, Ref player, const std::vector<CloneSlot>& clones,
                const std::vector<CloneSlot>& corpses, const AggroNatives& n, std::uint64_t now) {
        constexpr float kScanRadius = 90.0f;
        // Groups that are not openly hostile (neutral, ambient pedestrians) only count when
        // they are fighting close to the team, e.g. a provoked civilian or a mugger.
        constexpr float kCloseFightRadius = 30.0f;
        // Each attacker already on a player makes that player this many metres "further",
        // so a group of enemies spreads across the team instead of piling onto one player.
        constexpr float kLoadMetres = 10.0f;
        constexpr float kKeepMargin = 4.0f;
        constexpr std::uint64_t kRetargetMs = 4000;
        if (disabled || now < nextScanMs) return;
        nextScanMs = now + 500;
        if (team.empty() || !valid(player) || !n.inCombat || !n.relationship || !n.taskCombat) return;
        locks.erase(std::remove_if(locks.begin(), locks.end(), [&](const Lock& l) {
            return !A::DOES_ENTITY_EXIST(l.npc) || ped_is_dead(l.npc, n.isDead, n.pedDead);
        }), locks.end());

        const auto in_team = [&](Ref r) {
            if (same(r, player)) return true;
            for (const auto* slots : {&clones, &corpses})
                for (const auto& c : *slots)
                    if (same(c.actor, r)) return true;
            return false;
        };
        const auto member_index = [&](Ref r) -> int {
            for (std::size_t i = 0; i < team.size(); ++i)
                if (same(team[i].actor, r)) return static_cast<int>(i);
            return -1;
        };
        const auto stop = [&](const char* native) {
            disabled = true;
            locks.clear();
            shvi::api()->log("story_probe: NPC aggro sharing disabled, native call failed:");
            shvi::api()->log(native);
        };

        struct Fighter {
            Ref npc;
            Vec3 pos;
            float nearestD2;
            bool cop;
            bool soldier = false;   // shoots at anyone on the base, guilty or not
        };
        const bool wanted = n.police && A::GET_PLAYER_WANTED_LEVEL(player) > 0;
        // The game's police drive to P1. When P1 is down or did nothing they have to be sent from further off.
        const int p1Index = member_index(player);
        const bool gameKnows = mission || (p1Index >= 0 && (team[static_cast<std::size_t>(p1Index)].suspect ||
            std::none_of(team.begin(), team.end(), [](const AggroMember& m) { return m.suspect; })));
        if (wasWanted && !wanted) release_cops(player, true);
        wasWanted = wanted;
        int copsSeen = 0, copsFighting = 0, copsRetried = 0, soldiers = 0;
        std::uint32_t copRel = 0;
        std::vector<Fighter> fighters;
        const int count = shvi::world_get_all(SHVI_ENTITY_PED, nullptr, 0);
        if (count <= 0) return;
        std::vector<Ref> peds(static_cast<std::size_t>(count) + 16);
        const int read = shvi::world_get_all(SHVI_ENTITY_PED, peds.data(), static_cast<int>(peds.size()));
        for (int k = 0; k < read && k < static_cast<int>(peds.size()); ++k) {
            const Ref npc = peds[k];
            if (!valid(npc) || in_team(npc)) continue;
            const Vec3 pos = A::GET_ENTITY_COORDS(npc, true);
            if (!finite(pos)) continue;
            float nearestD2 = kScanRadius * kScanRadius;
            bool inRange = false;
            for (const auto& m : team) {
                const float d2 = dist_sq(pos, m.pos);
                if (d2 < nearestD2) {
                    nearestD2 = d2;
                    inRange = true;
                }
            }
            if (!inRange || ped_is_dead(npc, n.isDead, n.pedDead)) continue;
            bool fighting = A::IS_PED_IN_COMBAT(npc, player);
            for (const auto& m : team) fighting = fighting || (!same(m.actor, player) && A::IS_PED_IN_COMBAT(npc, m.actor));
            if (!dispatched()) return stop("IS_PED_IN_COMBAT");
            // With a wanted level every officer nearby is after the team, whatever the game calls it:
            // arresting and searching are not combat, and they all come for P1.
            if (wanted) {
                const std::uint32_t group = A::GET_PED_RELATIONSHIP_GROUP_HASH(npc);
                const bool soldier = group == joaat("ARMY") || group == joaat("MILITARY");
                if (fighting && groupsLogged.size() < 24 &&
                    std::find(groupsLogged.begin(), groupsLogged.end(), group) == groupsLogged.end()) {
                    groupsLogged.push_back(group);
                    char line[96];
                    std::snprintf(line, sizeof(line), "story_probe: attacked while wanted by group %08X", group);
                    shvi::api()->log(line);
                }
                if (soldier || group == joaat("COP") || group == joaat("SWAT")) {
                    ++copsSeen;
                    soldiers += soldier;
                    copsFighting += fighting;
                    copRel = A::GET_RELATIONSHIP_BETWEEN_PEDS(npc, player);
                    // Still driving up: let them arrive first.
                    if (gameKnows && nearestD2 > 35.0f * 35.0f && A::IS_PED_IN_ANY_VEHICLE(npc, false, false, false)) continue;
                    fighters.push_back({npc, pos, nearestD2, true, soldier});
                    continue;
                }
            }
            if (!fighting) continue;
            // All co-op players share P1's relationship group.
            const std::uint32_t rel = A::GET_RELATIONSHIP_BETWEEN_PEDS(npc, player);
            if (!dispatched()) return stop("GET_RELATIONSHIP_BETWEEN_PEDS");
            const bool hostile = rel == kRelationshipDislike || rel == kRelationshipHate;
            const bool closeFight = (rel == kRelationshipNeutral || rel == kRelationshipPedestrians) &&
                nearestD2 <= kCloseFightRadius * kCloseFightRadius;
            if (hostile || closeFight) fighters.push_back({npc, pos, nearestD2, false});
        }

        // On a base the police do not ask who started it either.
        if (soldiers) for (auto& f : fighters) f.soldier = true;
        // Closest attackers pick first so they take the nearest players.
        std::sort(fighters.begin(), fighters.end(),
                  [](const Fighter& a, const Fighter& b) { return a.nearestD2 < b.nearestD2; });
        std::vector<int> load(team.size(), 0);
        int tasked = 0;
        for (const auto& f : fighters) {
            auto lock = std::find_if(locks.begin(), locks.end(),
                [&](const Lock& l) { return same(l.npc, f.npc); });
            // Without a safe "current target" query, the game's own pick is assumed to be P1.
            const int current = member_index(lock != locks.end() ? lock->target : player);
            const auto cost = [&](int i) {
                return std::sqrt(dist_sq(f.pos, team[static_cast<std::size_t>(i)].pos)) + kLoadMetres * load[i];
            };
            const int best = aggro_pick(team, load, f.pos, f.cop && !f.soldier, kLoadMetres);
            if (best < 0) continue;
            bool outNow = false;   // just out of the car, or giving up on that: needs something to do
            if (f.cop && n.leaveCar && !mission && !same(team[static_cast<std::size_t>(best)].actor, player)) {
                const AggroMember& quarry = team[static_cast<std::size_t>(best)];
                const bool stopping = lock != locks.end() && lock->stoppingMs;
                const bool riding = A::IS_PED_IN_ANY_VEHICLE(f.npc, false, false, false);
                const Ref car = riding ? A::GET_VEHICLE_PED_IS_USING(f.npc, false) : Ref{};
                CarStep step = CarStep::None;
                if (valid(car) && (lock == locks.end() || now >= lock->rideMs))
                    step = cop_car_step(stopping, !A::IS_PED_IN_ANY_VEHICLE(quarry.actor, false, false, false), f.pos, quarry.pos,
                                        A::GET_ENTITY_SPEED(car));
                if (step != CarStep::None && stopping && now - lock->stoppingMs > 9000) {
                    lock->rideMs = now + 10000;
                    step = CarStep::None;
                }
                if (step != CarStep::None) {
                    if (lock == locks.end()) {
                        locks.push_back({f.npc, quarry.actor, 0, true});
                        lock = locks.end() - 1;
                    }
                    if (!stopping) {
                        lock->stoppingMs = now;
                        lock->nextLeaveMs = 0;
                        if (carsLogged < 30) {
                            ++carsLogged;
                            char line[112];
                            std::snprintf(line, sizeof(line), "story_probe: officer in a car, %.0f m from %s, stops and gets out",
                                          std::sqrt(dist_sq(f.pos, quarry.pos)), quarry.tag);
                            shvi::api()->log(line);
                        }
                    }
                    lock->target = quarry.actor;
                    lock->tries = std::max(lock->tries, 1);   // so they are given something to do when let go
                    if (n.blockEvents && !lock->blocked) {
                        A::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(f.npc, true);
                        lock->blocked = true;
                    }
                    if (step == CarStep::Brake) {
                        if (same(A::GET_PED_IN_VEHICLE_SEAT(car, kDriverSeat), f.npc)) A::TASK_VEHICLE_TEMP_ACTION(f.npc, car, 1, 1000);
                    } else if (now >= lock->nextLeaveMs) {
                        lock->nextLeaveMs = now + 3000;
                        A::TASK_LEAVE_VEHICLE(f.npc, car, 256, Ref{}, 0, 0);   // 256: leaves the door open
                    }
                    ++load[best];
                    continue;
                }
                if (stopping) {
                    lock->stoppingMs = 0;
                    outNow = true;
                }
            }
            // A cop on somebody who did nothing, while the one who did is around, is moved at once.
            const bool wrongOne = outNow || (f.cop && !f.soldier && current >= 0 && !team[static_cast<std::size_t>(current)].suspect &&
                team[static_cast<std::size_t>(best)].suspect);
            if (f.cop && !wrongOne && lock != locks.end() && current >= 0 && !same(lock->target, player) && now >= lock->checkMs) {
                // Sent at a teammate: make sure it took, the game's police keep pulling them back to P1.
                lock->checkMs = now + (lock->tries < 4 ? 1500 : 4000);
                if (!A::IS_PED_IN_COMBAT(f.npc, lock->target)) {
                    ++lock->tries;
                    ++copsRetried;
                    if (n.blockEvents && !lock->blocked) {
                        A::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(f.npc, true);
                        lock->blocked = true;
                    }
                    if (n.registerTarget) A::REGISTER_TARGET(f.npc, lock->target, true);
                    A::TASK_COMBAT_PED(f.npc, lock->target, 0u, 0, -1, 0);
                    if (!dispatched()) return stop("TASK_COMBAT_PED");
                }
            }
            if (current >= 0 && !wrongOne) {
                const bool settled = lock != locks.end() && now < lock->nextEvalMs;
                if (current == best || settled || cost(current) <= cost(best) + kKeepMargin) {
                    ++load[current];
                    if (lock == locks.end()) locks.push_back({f.npc, team[current].actor, now + kRetargetMs, f.cop});
                    continue;
                }
            }
            const Ref target = team[static_cast<std::size_t>(best)].actor;
            if (n.registerTarget) {
                A::REGISTER_TARGET(f.npc, target, true);
                if (!dispatched()) return stop("REGISTER_TARGET");
            }
            A::TASK_COMBAT_PED(f.npc, target, 0u, 0, -1, 0);
            if (!dispatched()) return stop("TASK_COMBAT_PED");
            ++load[best];
            ++tasked;
            Lock next{f.npc, target, now + kRetargetMs, f.cop};
            if (f.cop) {
                next.tries = 1;
                next.checkMs = now + 1500;
                next.blocked = lock != locks.end() && lock->blocked;
                next.rideMs = lock != locks.end() ? lock->rideMs : 0;
                if (next.blocked && same(target, player)) {
                    A::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(f.npc, false);
                    next.blocked = false;
                }
            }
            if (lock != locks.end()) *lock = next;
            else locks.push_back(next);
        }

        if ((!fighters.empty() || copsSeen) && now >= nextLogMs) {
            nextLogMs = now + 5000;
            char msg[240];
            int off = std::snprintf(msg, sizeof(msg), "story_probe: aggro fighters=%d retasked=%d cops=%d soldiers=%d onP1=%d rel=%u again=%d load",
                                    static_cast<int>(fighters.size()), tasked, copsSeen, soldiers, copsFighting, copRel, copsRetried);
            for (std::size_t i = 0; i < team.size() && off > 0 && off < static_cast<int>(sizeof(msg)); ++i)
                off += std::snprintf(msg + off, sizeof(msg) - off, " %s%s=%d",
                                     team[i].tag, team[i].suspect ? "*" : "", load[i]);
            shvi::api()->log(msg);
        }
    }
};

// The game's police never shoot at P2-P4, whether P1 is up or down: they take aim, and that is all. Their bullets
// do no harm to them either.
// Those who have had a clear line for a moment get their trigger pulled. Anybody shooting by themselves is left alone.
struct CopFire {
    struct Gun {
        Ref cop{}, target{};
        std::uint64_t linedMs = 0, ownMs = 0, pulledMs = 0, nextMs = 0, seenMs = 0;
        int burst = 0;
    };
    struct Hit { Ref target{}; int health = 0, damage = 0; std::uint64_t dueMs = 0; };
    std::vector<Gun> guns;
    std::vector<Hit> hits;
    std::uint64_t teamNextMs = 0, nextLogMs = 0;
    int shots = 0, aimed = 0, byHand = 0, own = 0;
    bool told = false;

    static float chance(float metres) { return metres < 12.0f ? 0.50f : metres < 28.0f ? 0.35f : 0.20f; }
    void clear() { guns.clear(); hits.clear(); told = false; }

    bool ready(Gun& g, bool shooting, bool lined, std::uint64_t now) {
        if (shooting && now - g.pulledMs > 400) { g.ownMs = now; ++own; }
        if (!lined) { g.linedMs = 0; return false; }
        if (!g.linedMs) g.linedMs = now;
        return now - g.linedMs >= 500 && (!g.ownMs || now - g.ownMs >= 2500) && now >= g.nextMs && now >= teamNextMs;
    }
    void pulled(Gun& g, unsigned dice, std::uint64_t now) {
        if (g.burst <= 0) g.burst = 2 + static_cast<int>(dice % 2);
        g.pulledMs = now;
        g.nextMs = now + (--g.burst > 0 ? 260 : 900 + dice % 700);
        teamNextMs = now + 220;   // however many of them there are
        ++shots;
    }

    template <class GunOf>
    void update(const std::vector<AggroShare::Lock>& locks, const std::vector<AggroMember>& team, Ref player, bool isDead, bool pedDead,
                const GunOf& gun_of, std::uint64_t now) {
        // The bullets are real ones. One that was on target and did nothing is made to count.
        for (std::size_t i = 0; i < hits.size();) {
            if (now < hits[i].dueMs) { ++i; continue; }
            const Hit h = hits[i];
            hits.erase(hits.begin() + static_cast<std::ptrdiff_t>(i));
            if (!A::DOES_ENTITY_EXIST(h.target) || ped_is_dead(h.target, isDead, pedDead)) continue;
            const int health = A::GET_ENTITY_HEALTH(h.target);
            if (health <= 0 || health < h.health) continue;
            A::SET_ENTITY_HEALTH(h.target, std::max(0, health - h.damage), Ref{}, false, false);
            ++byHand;
        }
        for (const auto& l : locks) {
            if (!l.cop || l.stoppingMs || !valid(l.npc) || same(l.target, player)) continue;   // P1 they shoot themselves
            const auto at = std::find_if(team.begin(), team.end(), [&](const AggroMember& m) { return same(m.actor, l.target); });
            if (at == team.end() || !A::DOES_ENTITY_EXIST(l.npc) || ped_is_dead(l.npc, isDead, pedDead) || g_sense.downed(l.npc)) continue;
            const Vec3 from = A::GET_ENTITY_COORDS(l.npc, true);
            const float metres = finite(from) ? std::sqrt(dist_sq(from, at->pos)) : 999.0f;
            if (metres > 50.0f || metres < 0.5f) continue;
            auto g = std::find_if(guns.begin(), guns.end(), [&](const Gun& x) { return same(x.cop, l.npc); });
            if (g == guns.end()) { guns.push_back({}); g = guns.end() - 1; g->cop = l.npc; }
            if (!same(g->target, l.target)) { g->target = l.target; g->linedMs = 0; }
            g->seenMs = now;
            const Vec3 eye{from.x, from.y, from.z + 0.55f}, chest{at->pos.x, at->pos.y, at->pos.z + 0.25f};
            bool lined = false;
            if (!A::IS_PED_IN_ANY_VEHICLE(l.npc, false, false, false) && A::IS_PED_IN_COMBAT(l.npc, l.target)) {
                const Vec3 fwd = A::GET_ENTITY_FORWARD_VECTOR(l.npc);
                const float dx = chest.x - eye.x, dy = chest.y - eye.y, flat = std::sqrt(dx * dx + dy * dy);
                if (flat > 0.1f && fwd.x * dx + fwd.y * dy > 0.80f * flat) {
                    const RayHit r = ask_ray(kRayCopFire, l.npc, eye, chest, -1, l.npc, 0.99f);
                    lined = r.known && (!r.hit || same(r.entity, l.target) || r.dist > metres - 0.6f);
                    if (r.known && !lined && valid(r.entity) && A::IS_PED_IN_ANY_VEHICLE(l.target, false, false, false))
                        lined = same(r.entity, A::GET_VEHICLE_PED_IS_USING(l.target, false));   // through the window
                }
            }
            if (!ready(*g, A::IS_PED_SHOOTING(l.npc), lined, now) || !gun_of(l.npc)) continue;
            const unsigned dice = static_cast<unsigned>(std::rand());
            const bool onTarget = static_cast<float>(dice % 1000u) < 1000.0f * chance(metres);
            Vec3 aim = chest;
            if (!onTarget) {   // past a shoulder
                const float flat = std::max(0.1f, std::sqrt(dist_sq(eye, chest)));
                const float side = (dice & 1024u ? 1.0f : -1.0f) * (0.7f + static_cast<float>(dice % 7u) * 0.1f);
                aim.x -= (chest.y - eye.y) / flat * side;
                aim.y += (chest.x - eye.x) / flat * side;
                aim.z += 0.3f;
            }
            A::_SHOOT_TRIGGER_AT_COORDS(l.npc, aim, true, 0.f, 0, 0.f);
            pulled(*g, dice >> 3, now);
            if (!dispatched()) continue;
            if (onTarget) {
                ++aimed;
                if (hits.size() < 8) hits.push_back({l.target, A::GET_ENTITY_HEALTH(l.target),
                                                     std::max(6, A::GET_ENTITY_MAX_HEALTH(l.target, false) * 7 / 100), now + 250});
            }
            if (!told) {
                told = true;
                char line[112];
                std::snprintf(line, sizeof(line), "story_probe: an officer %.0f m from %s holds fire, shooting for them", metres, at->tag);
                shvi::api()->log(line);
            }
        }
        guns.erase(std::remove_if(guns.begin(), guns.end(), [&](const Gun& g) { return now - g.seenMs > 3000; }), guns.end());
        if (shots && now >= nextLogMs) {
            nextLogMs = now + 5000;
            char line[128];
            std::snprintf(line, sizeof(line), "story_probe: shots for officers=%d on target=%d counted by hand=%d, their own=%d", shots, aimed, byHand, own);
            shvi::api()->log(line);
            shots = aimed = byHand = own = 0;
        }
    }
};

// A mark on the map for a teammate. The host makes the marker: the game's own
// BLIP_ADD_*, DOES_BLIP_EXIST and REMOVE_BLIP look up the running script's resource list without checking
// that it has one, and the script this mod runs inside often has none (test-21 froze there). Moving and
// resizing need no owner. The host also takes it off again: shrinking one to nothing left it on the map.
// Which of these marker looks this game has. 0 while its table is not loaded, or when it has none of them.
std::uint32_t marker_look(std::initializer_list<const char*> names) {
    static const bool asks = shvi::api()->native_exists(shvi_engine_hash("VI_COOP_MAP_STYLE")) != 0;
    if (!asks) return 0;
    for (const char* name : names) {
        const std::uint32_t h = joaat(name);
        const int has = shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_MAP_STYLE"), std::int32_t{0}, std::int32_t{0}, h);
        if (!dispatched() || has < 0) return 0;
        if (!has) continue;
        shvi::api()->log((std::string("story_probe: map marker look ") + name).c_str());
        return h;
    }
    return 0;
}

struct MapMark {
    std::int32_t blip = 0;
    bool shown = false;
    int made = 0, failed = 0;
    std::uint64_t nextMs = 0;

    // look is the picture, colour is laid over it. A colour alone ("enemy") has no picture and shows nothing.
    void show(Vec3 at, std::uint64_t now, std::uint32_t look, std::uint32_t colour, float scale) {
        if (!look || failed >= 3 || made >= 500 || !finite(at) || now < nextMs) return;
        nextMs = now + 60;
        const std::int32_t live = shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_MAP_MARKER"), blip,
                                                             look, at.x, at.y, at.z);
        if (!dispatched() || !live) {
            blip = 0;
            shown = false;
            ++failed;
            nextMs = now + 2000;
            shvi::api()->log("story_probe: the game made no map marker");
            return;
        }
        if (live != blip) {   // new, or the old one went with a reload
            if (!made++) shvi::api()->log("story_probe: marker on the map");
            blip = live;
            if (colour) shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_MAP_STYLE"), std::int32_t{1}, blip, colour);
            shown = false;
        }
        A::SET_BLIP_COORDS(blip, at);
        if (!shown) A::SET_BLIP_SCALE(blip, scale);
        shown = true;
    }
    void hide() {
        if (!shown) return;
        shown = false;
        static const bool canRemove = shvi::api()->native_exists(shvi_engine_hash("VI_COOP_MAP_REMOVE")) != 0;
        if (canRemove && shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_MAP_REMOVE"), blip)) blip = 0;
        else A::SET_BLIP_SCALE(blip, 0.0f);   // does nothing when the marker is gone
    }
};

bool seat_occupied(Ref vehicle, int seat, Ref except = {}) {
    const Ref occupant = A::GET_PED_IN_VEHICLE_SEAT(vehicle, seat);
    return valid(occupant) && !same(occupant, except) && A::DOES_ENTITY_EXIST(occupant);
}

// Screen positions of things in the moving car: the car and the camera are not read at the very same moment, and
// with frames of uneven length the tags shook by a few pixels. Small steps are evened out, large ones followed.
struct ScreenSmooth {
    float x = 0.0f, y = 0.0f;
    std::uint64_t ms = 0;

    void follow(float& sx, float& sy, std::uint64_t now) {
        const float gap = std::hypot(sx - x, sy - y);
        if (!ms || now - ms > 250 || gap > 0.20f) {
            x = sx;
            y = sy;
        } else {
            const float k = 1.0f - std::exp(-(7.0f + 700.0f * gap) * static_cast<float>(now - ms) * 0.001f);
            x += (sx - x) * k;
            y += (sy - y) * k;
        }
        ms = now;
        sx = x;
        sy = y;
    }
};

// What a hand throws: where it starts, how fast, and how long it flies to land at to.
struct Lob {
    Vec3 from{}, speed{};
    float seconds = 0.0f;

    Vec3 at(float t) const {
        return Vec3{from.x + speed.x * t, from.y + speed.y * t, from.z + speed.z * t - 4.905f * t * t};
    }
    Vec3 speed_at(float t) const { return Vec3{speed.x, speed.y, speed.z - 9.81f * t}; }
};

// What people say to each other. The game does not list its lines, so a few likely names are tried and the first one
// that this voice knows is said.
using Lines = std::array<const char*, 6>;
constexpr Lines kLinesHello = {"GENERIC_HI", "GREET_GENERIC", "GENERIC_HELLO", "GENERIC_HOWDY", "GREETING", "GENERIC_HOWS_IT_GOING"};
constexpr Lines kLinesChat = {"GENERIC_HOWS_IT_GOING", "CHAT_STATE", "CHAT_STREET_STATE", "CHAT", "GENERIC_COMPLIMENT", "GENERIC_HI"};
constexpr Lines kLinesReply = {"CHAT_RESP", "CHAT_STREET_RESP", "GENERIC_HI", "GENERIC_HOWS_IT_GOING", "GENERIC_THANKS", "GENERIC_YES"};
constexpr Lines kLinesBye = {"GENERIC_BYE", "GENERIC_GOODBYE", "BYE", "GOODBYE", "GENERIC_THANKS", "GENERIC_HI"};

// A line's name before the last step of the hash, which is how the game's own speech code keeps it.
std::uint32_t half_joaat(const char* s) {
    std::uint32_t h = 0;
    while (s && *s) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        h += static_cast<std::uint8_t>(c);
        h += h << 10;
        h ^= h >> 6;
    }
    return h;
}

// Lines heard from calm people in the street: real ones, for when the guesses are wrong.
std::vector<std::uint32_t> g_heardLines;

void learn_lines(Ref player, Vec3 around) {
    static const bool can = shvi::api()->native_exists(shvi_engine_hash("_GET_LAST_PLAYED_SPEECH_FOR_PED")) != 0 &&
        shvi::api()->native_exists(shvi_engine_hash("IS_AMBIENT_SPEECH_PLAYING")) != 0;
    if (!can || g_heardLines.size() >= 80) return;
    static std::array<Ref, 256> peds;
    const int n = std::min(shvi::world_get_all(SHVI_ENTITY_PED, peds.data(), static_cast<int>(peds.size())), static_cast<int>(peds.size()));
    for (int i = 0; i < n; ++i) {
        const Ref p = peds[i];
        if (!valid(p)) continue;
        const Vec3 at = A::GET_ENTITY_COORDS(p, true);
        if (!finite(at) || dist_sq(at, around) > 30.0f * 30.0f || A::IS_ENTITY_DEAD(p) || !A::IS_AMBIENT_SPEECH_PLAYING(p)) continue;
        const bool calm = same(p, player) || (!g_sense.downed(p) && !g_sense.threat(p));
        const std::uint32_t said = A::_GET_LAST_PLAYED_SPEECH_FOR_PED(p);
        if (!said || !calm || std::find(g_heardLines.begin(), g_heardLines.end(), said) != g_heardLines.end()) continue;
        g_heardLines.push_back(said);
        char line[96];
        std::snprintf(line, sizeof(line), "story_probe: heard line %08X from %s", said, same(p, player) ? "P1" : "somebody near");
        shvi::api()->log(line);
    }
}

bool say_line(Ref ped, const Lines& names, Ref listener) {
    std::uint32_t name = 0;
    const char* pick = nullptr;
    const char* how = "no known line";
    for (const char* n : names) {
        if (A::DOES_CONTEXT_EXIST_FOR_THIS_PED(ped, joaat(n), false)) { pick = n; name = joaat(n); how = "known to this voice"; break; }
        if (A::DOES_CONTEXT_EXIST_FOR_THIS_PED(ped, half_joaat(n), false)) { pick = n; name = half_joaat(n); how = "known by its short hash"; break; }
    }
    for (std::size_t i = 0; !name && i < g_heardLines.size(); ++i)
        if (A::DOES_CONTEXT_EXIST_FOR_THIS_PED(ped, g_heardLines[i], false)) { name = g_heardLines[i]; how = "heard before"; }
    if (!name) name = joaat(names[0]);
    // The game's own block for this call: the line's name at 0x10 and whom it is said to at 0x2C, the rest left at none.
    alignas(16) static std::array<std::uint8_t, 0x80> block;
    block.fill(0);
    std::memcpy(block.data() + 0x10, &name, sizeof(name));
    std::memcpy(block.data() + 0x2C, &listener.lo, 8);
    std::memcpy(block.data() + 0x34, &listener.hi, 8);
    const bool spoke = A::PLAY_PED_AMBIENT_SPEECH_NATIVE(ped, reinterpret_cast<std::uint64_t>(block.data()));
    static int logged = 0;
    if (logged < 40) {
        ++logged;
        char line[144];
        std::snprintf(line, sizeof(line), "story_probe: speech %s %08X: %s, %s", pick ? pick : "-", name, how, spoke ? "said" : "not said");
        shvi::api()->log(line);
    }
    return spoke;
}

// What is said, over the head of whoever says it: the voices are the game's and often stay silent.
struct Bubble {
    Ref who{};
    std::string text;
    std::uint64_t fromMs = 0, untilMs = 0;
};
std::vector<Bubble> g_bubbles;

enum class Talk { Hello, Chat, Bye, Reply, ReplyChat, ReplyBye, ReplyGun, ReplyWanted };
const char* talk_text(Talk t, unsigned pick) {
    static constexpr const char* kTexts[8][4] = {
        {"Hey, how's it going?", "What's up?", "Hi there.", "Morning. Or whatever it is."},
        {"Anything going on around here?", "Nice weather, huh?", "You from around here?", "Seen anything weird today?"},
        {"Alright, take care.", "See you around.", "Gotta go. Bye.", "Stay safe out there."},
        {"Hey.", "Hi. Can I help you?", "Good, you?", "Uh, do I know you?"},
        {"Same as always.", "Too hot, if you ask me.", "Lived here all my life.", "In this town? Every day."},
        {"Yeah, bye.", "You too.", "Later.", "Okay then."},
        {"Whoa, put that thing away!", "I don't want any trouble.", "Easy with the gun!", "Please, just go."},
        {"The cops are looking for you, aren't they?", "I didn't see anything.", "Stay away from me.", "I'm not getting involved."}};
    return kTexts[static_cast<int>(t)][pick % 4];
}
void say_text(Ref who, Talk t, std::uint64_t now) {
    static unsigned turn = 0;
    g_bubbles.erase(std::remove_if(g_bubbles.begin(), g_bubbles.end(), [&](const Bubble& b) { return now >= b.untilMs || same(b.who, who); }), g_bubbles.end());
    g_bubbles.push_back({who, talk_text(t, turn++ * 5 + static_cast<unsigned>(now / 1000)), now, now + 2600});
}

// Who they would be talking to: a calm person on foot close by, in front of them. Whoever it was a moment ago stays it
// unless somebody else is clearly nearer.
Ref find_company(Ref self, Vec3 pos, Ref player, const std::vector<CloneSlot>& clones, bool hasForward, bool hasInVeh, Ref last = {}) {
    static std::array<Ref, 256> peds;
    const int n = std::min(shvi::world_get_all(SHVI_ENTITY_PED, peds.data(), static_cast<int>(peds.size())), static_cast<int>(peds.size()));
    const Vec3 f = hasForward ? A::GET_ENTITY_FORWARD_VECTOR(self) : Vec3{0.0f, 0.0f, 0.0f};
    Ref best{};
    float least = 3.2f;
    for (int i = 0; i < n; ++i) {
        const Ref p = peds[i];
        if (!valid(p) || same(p, self)) continue;
        const Vec3 at = A::GET_ENTITY_COORDS(p, true);
        if (!finite(at) || std::fabs(at.z - pos.z) > 1.5f) continue;
        const float dx = at.x - pos.x, dy = at.y - pos.y, d = std::hypot(dx, dy);
        if (d > 3.2f) continue;
        const float ahead = d > 0.05f ? (dx * f.x + dy * f.y) / d : 1.0f;
        if (hasForward && ahead < 0.1f && d > 1.0f) continue;   // behind them
        const float score = d - ahead - (same(p, last) ? 0.7f : 0.0f);   // 1 m nearer right in front
        if (score >= least || is_ally_ped(p, player, clones, Ref{}) || A::IS_ENTITY_DEAD(p) || !A::IS_PED_HUMAN(p) ||
            g_sense.downed(p) || g_sense.threat(p) || (hasInVeh && A::IS_PED_IN_ANY_VEHICLE(p, false, false, true))) continue;
        least = score;
        best = p;
    }
    return best;
}

// Parts of a tick that took long, named in the log (a few times each), to find out where a stutter comes from.
struct SlowParts {
    std::chrono::steady_clock::time_point last{};
    std::unordered_map<std::string_view, int> told;
    void start() { last = std::chrono::steady_clock::now(); }
    void done(const char* part) {
        const auto now = std::chrono::steady_clock::now();
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(now - last).count();
        last = now;
        if (us < 4000 || ++told[part] > 12) return;
        char line[112];
        std::snprintf(line, sizeof(line), "story_probe: slow tick, %s took %.1f ms", part, static_cast<double>(us) * 0.001);
        shvi::api()->log(line);
    }
};
SlowParts g_slow;

// Something a player threw, and what is to be done with it this tick. obj is the real thing, moved along the arc by
// the mod: left to the game's physics it dropped to the ground right in front of the thrower. It bounces off what
// hit says is in the way. A molotov goes off where it first hits, a grenade a little after, a sticky bomb stays put.
// own: the game threw it itself and sets it off; then this only keeps track of where it is.
struct Thrown {
    enum Do { Nothing, Move, Rest, Stick, GoOff };
    struct Impact { Vec3 at{}, normal{}; };
    Ref by{};
    std::size_t slot = 0;
    std::uint32_t weapon = 0;          // 0 once it is over
    Lob lob{};                         // the arc it is on, a new one after every bounce
    std::uint64_t ms = 0;
    std::uint32_t kind = 0;
    Ref obj{};
    Vec3 at{}, speed{};
    std::uint32_t ammoType = 0;
    int ammoLeft = -1;        // -1 not known
    bool restocked = false, resting = false, placed = false, own = false, seen = false;
    float legAge = 0.0f, landedAge = -1.0f, floorZ = 0.0f;
    std::uint64_t seenMs = 0;
    int bounces = 0;

    void send(const Lob& l) {
        lob = l;
        at = l.from;
        speed = l.speed;
        floorZ = l.at(l.seconds).z;
    }

    Do step(const Impact* hit, float age, std::string_view art) {
        if (!weapon) return Nothing;
        if (placed) {
            if (age >= 300.0f) weapon = 0;
            return Nothing;
        }
        if (landedAge >= 0.0f && age >= landedAge + 1.4f) return GoOff;
        if (resting) return Nothing;
        const float t = age - legAge;
        at = lob.at(std::min(t, lob.seconds));
        speed = lob.speed_at(std::min(t, lob.seconds));
        if (!hit && t < lob.seconds) return Move;
        Vec3 n{0.0f, 0.0f, 1.0f};
        if (hit) {
            const float len = std::sqrt(dist_sq(hit->normal, Vec3{0.0f, 0.0f, 0.0f}));
            if (len > 0.5f) n = Vec3{hit->normal.x / len, hit->normal.y / len, hit->normal.z / len};
            at = Vec3{hit->at.x + n.x * 0.06f, hit->at.y + n.y * 0.06f, hit->at.z + n.z * 0.06f};
        }
        if (landedAge < 0.0f) landedAge = age;
        if (art == "sticky_bomb") {
            placed = true;
            return Stick;
        }
        if (art == "molotov") return GoOff;
        const float into = std::min(0.0f, speed.x * n.x + speed.y * n.y + speed.z * n.z);
        const Vec3 v{(speed.x - n.x * into * 1.5f) * 0.4f, (speed.y - n.y * into * 1.5f) * 0.4f, (speed.z - n.z * into * 1.5f) * 0.5f};
        const float drop = n.z > 0.5f ? 0.0f : std::max(0.0f, at.z - floorZ);
        const float air = (v.z + std::sqrt(std::max(0.0f, v.z * v.z + 2.0f * 9.81f * drop))) / 9.81f;
        if (++bounces > 4 || !(air > 0.08f)) {
            resting = true;
            return Rest;
        }
        lob = Lob{at, v, air};
        legAge = age;
        return Move;
    }
};

// The game's own throw, arm and all: asked of it the first time somebody throws. When nothing leaves the hand the mod
// throws from then on. A file marks the attempt, so one that takes the game down is not made again.
struct GameThrow {
    enum { Untried, Works, No } state = Untried;
    std::filesystem::path mark;
    std::uint64_t clearMs = 0;
    int missed = 0;
    void attempt() {
        if (state != Untried) return;
        if (std::FILE* f = std::fopen(mark.string().c_str(), "wb")) std::fclose(f);
        clearMs = 0;
    }
    void over(bool worked, std::uint64_t now) {
        if (worked) { state = Works; missed = 0; }
        else if (state == Untried || ++missed >= 2) state = No;
        clearMs = now + 5000;
    }
    void tick(std::uint64_t now) {
        if (!clearMs || now < clearMs) return;
        clearMs = 0;
        std::error_code ignored;
        std::filesystem::remove(mark, ignored);
    }
};

// Where the game says somebody could sit, lean or stand about. It fills a list of its own kind; this one is laid out
// the same (count, room, size of an entry, kind of entry, entries from 0x28) and has room for all it ever returns.
struct SpotList {
    std::uint64_t head = 0;
    std::int32_t count = 0, room = 4100, entry = 16;
    std::uint32_t flags = 0;
    std::uint64_t pad = 0;
    void* kind = nullptr;
    std::array<std::array<std::uint64_t, 2>, 4100> at{};
};
static_assert(offsetof(SpotList, count) == 8 && offsetof(SpotList, flags) == 0x14 && offsetof(SpotList, kind) == 0x20 &&
              offsetof(SpotList, at) == 0x28);

const char* spot_label(std::uint32_t type) {
    static const std::unordered_map<std::uint32_t, const char*> names = [] {
        std::unordered_map<std::uint32_t, const char*> m;
        for (const char* n : {"PROP_HUMAN_SEAT_BENCH", "PROP_HUMAN_SEAT_CHAIR", "PROP_HUMAN_SEAT_ARMCHAIR", "PROP_HUMAN_SEAT_BAR",
                              "PROP_HUMAN_SEAT_DECKCHAIR", "PROP_HUMAN_SEAT_BUS_STOP_WAIT", "PROP_HUMAN_SEAT_CHAIR_FOOD",
                              "PROP_HUMAN_SEAT_BENCH_FOOD", "PROP_HUMAN_SEAT_BENCH_DRINK", "PROP_HUMAN_SEAT_CHAIR_UPRIGHT",
                              "WORLD_HUMAN_SEAT_LEDGE", "WORLD_HUMAN_SEAT_STEPS", "WORLD_HUMAN_SEAT_WALL", "WORLD_HUMAN_PICNIC",
                              "WORLD_HUMAN_SIT_GROUND"}) m[joaat(n)] = "Sit down";
        for (const char* n : {"WORLD_HUMAN_LEANING", "WORLD_HUMAN_LEAN_WALL", "WORLD_HUMAN_LEAN_RAILING", "WORLD_HUMAN_LEAN_BACK_WALL"}) m[joaat(n)] = "Lean";
        for (const char* n : {"WORLD_HUMAN_SMOKING", "WORLD_HUMAN_AA_SMOKE"}) m[joaat(n)] = "Smoke";
        for (const char* n : {"WORLD_HUMAN_DRINKING", "WORLD_HUMAN_PARTYING"}) m[joaat(n)] = "Drink";
        m[joaat("PROP_HUMAN_ATM")] = "Cash machine";
        m[joaat("PROP_HUMAN_BBQ")] = "Barbecue";
        return m;
    }();
    const auto it = names.find(type);
    return it == names.end() ? "Use this spot" : it->second;
}

std::vector<std::uint32_t> g_badSpots;   // kinds that turned out to do nothing

// The nearest free one within reach, and what kind it is. 0 for none.
std::uint64_t find_spot(Vec3 pos, std::uint32_t& type, Vec3& where) {
    static SpotList list;
    static std::array<std::uint8_t, 0x80> kind{};   // plain entries of 16 bytes
    const std::uint16_t size = 16;
    std::memcpy(kind.data() + 0x70, &size, sizeof(size));
    list.kind = kind.data();
    list.count = 0;
    SpotList* out = &list;
    A::GET_SCENARIO_POINTS_IN_AREA(pos, 2.2f, shvi_p2u(&out));
    if (!dispatched() || out != &list) return 0;
    const int n = std::clamp(list.count, 0, 64);
    std::uint64_t best = 0;
    float least = 2.4f * 2.4f;
    for (int i = 0; i < n; ++i) {
        const std::uint64_t id = list.at[static_cast<std::size_t>(i)][0];
        if (!id) continue;
        const Vec3 at = A::_GET_SCENARIO_POINT_COORDS(Ref{id, 0}, true);
        if (!finite(at) || std::fabs(at.z - pos.z) > 1.6f || dist_sq(at, pos) >= least) continue;
        const std::uint32_t t = A::_GET_SCENARIO_POINT_TYPE(id, 0);
        if (std::find(g_badSpots.begin(), g_badSpots.end(), t) != g_badSpots.end()) continue;
        if (valid(A::_GET_PED_USING_SCENARIO_POINT(id, 0))) continue;
        least = dist_sq(at, pos);
        best = id;
        type = t;
        where = at;
    }
    return best;
}

Lob lob_to(Vec3 from, Vec3 to, float reach) {
    const float dx = to.x - from.x, dy = to.y - from.y, flat = std::hypot(dx, dy);
    if (flat > reach) to = Vec3{from.x + dx / flat * reach, from.y + dy / flat * reach, from.z + (to.z - from.z) * reach / flat};
    Lob lob{from, {}, 0.60f + std::min(flat, reach) * 0.038f};
    const float t = lob.seconds;
    lob.speed = Vec3{(to.x - from.x) / t, (to.y - from.y) / t, (to.z - from.z) / t + 4.905f * t};
    return lob;
}

// How hard a blow lands: bare hands, or what is held. Every third one in a row is the big one.
int melee_damage(std::uint32_t weapon, int step) {
    int base = 18;
    if (weapon) {
        const std::string_view art = weapon_art(weapon);
        if (art == "machete" || art == "cleaver") base = 60;
        else if (art == "melee" || art == "switchblade") base = 48;
        else if (art == "knuckles" || art == "pool_cue") base = 30;
        else base = 42;
    }
    return step == 2 ? base * 17 / 10 : base;
}

// The title can report an actor as in the vehicle before assigning a seat.
// Only redirect an unseated rider when a teammate actually owns the wheel.
bool unseated_rider(Ref vehicle, Ref actor, Ref player, const std::vector<CloneSlot>& clones) {
    const Ref driver = A::GET_PED_IN_VEHICLE_SEAT(vehicle, kDriverSeat);
    if (!valid(driver) || same(driver, actor)) return false;
    if (!same(driver, player) && std::none_of(clones.begin(), clones.end(),
        [&](const CloneSlot& c) { return same(c.actor, driver); })) return false;
    const int count = std::clamp(A::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(vehicle), 0, 16);
    for (int seat = 0; seat < count; ++seat) {
        const Ref occupant = A::GET_PED_IN_VEHICLE_SEAT(vehicle, seat);
        if (!dispatched() || same(occupant, actor)) return false;
    }
    return count > 0;
}

bool seat_free(Ref vehicle, int seat, bool hasSeatFree) {
    return !seat_occupied(vehicle, seat) && (!hasSeatFree || A::IS_VEHICLE_SEAT_FREE(vehicle, seat));
}

struct VehicleApproach {
    Ref vehicle{};
    int seat = -2;
};

VehicleApproach get_vehicle_approach(Ref actor, bool hasEntering) {
    if (hasEntering) {
        const Ref vehicle = A::GET_VEHICLE_PED_IS_ENTERING(actor, false);
        if (valid(vehicle) && A::DOES_ENTITY_EXIST(vehicle)) {
            return {vehicle, std::max(kDriverSeat, A::GET_SEAT_PED_IS_TRYING_TO_ENTER(actor))};
        }
    }
    return {};
}

bool seat_reserved(Ref vehicle, int seat, const VehicleApproach& playerApproach,
                   const std::vector<CloneSlot>& clones, Ref actor, std::uint64_t now) {
    if (same(playerApproach.vehicle, vehicle) && playerApproach.seat == seat) return true;
    for (const auto& clone : clones) {
        if (same(clone.actor, actor)) continue;
        if (same(clone.targetVeh, vehicle) && clone.targetSeat == seat && now < clone.targetVehUntilMs) return true;
        if (same(clone.assignedVeh, vehicle) && clone.assignedSeat == seat && now < clone.assignedVehUntilMs) return true;
        if (seat == kDriverSeat && same(clone.recentDriverVeh, vehicle) && now < clone.recentDriverUntilMs)
            return true;
    }
    return false;
}

std::optional<int> free_passenger_seat(Ref vehicle, bool hasSeatFree,
                                       const VehicleApproach& playerApproach,
                                       const std::vector<CloneSlot>& clones, Ref actor, std::uint64_t now) {
    const int count = std::clamp(A::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(vehicle), 0, 16);
    for (int seat = 0; seat < count; ++seat) {
        if (seat_free(vehicle, seat, hasSeatFree) &&
            !seat_reserved(vehicle, seat, playerApproach, clones, actor, now)) return seat;
    }
    return std::nullopt;
}

bool is_ally_ped(Ref ped, Ref player, const std::vector<CloneSlot>& clones, Ref self = {}) {
    if (!valid(ped) || same(ped, self)) return false;
    if (valid(player) && same(ped, player)) return true;
    return std::any_of(clones.begin(), clones.end(),
                       [ped](const CloneSlot& c) { return same(c.actor, ped); });
}

// Lock-on from a moving car, in any direction. It is for whoever is after the team: officers in a chase and
// people fighting back, near the last target first. Passers-by are only offered on a fresh aim or a switch,
// and only when nobody is after the team. The target stays until it is down, far off, or switched away from;
// a passer-by gives way as soon as somebody is after the team.
Ref pick_ride_target(Ref self, Vec3 pos, Ref current, int switchDir, Ref player,
                     const std::vector<CloneSlot>& clones, bool friendlyFire, bool hasIsDead, bool fresh, Vec3* lastAt = nullptr,
                     bool keep = false) {
    constexpr float kRange = 90.0f;
    const auto usable = [&](Ref p) {
        return !is_ally_ped(p, player, clones, self) &&
            is_valid_combat_target(p, self, pos, kRange, player, clones, hasIsDead, friendlyFire);
    };
    const auto remember = [&](Ref p) {
        if (lastAt && valid(p)) *lastAt = A::GET_ENTITY_COORDS(p, true);
        return p;
    };
    const bool currentGood = valid(current) && usable(current);
    if (switchDir == 0 && currentGood && (keep || g_sense.threat(current))) return remember(current);
    std::vector<std::pair<float, Ref>> ranked, others;
    for (const Ref p : combat_candidates(player, clones, friendlyFire)) {
        if (!valid(p) || same(p, self)) continue;
        const Vec3 tp = A::GET_ENTITY_COORDS(p, true);
        if (!finite(tp) || dist_sq(pos, tp) > kRange * kRange) continue;
        if (!usable(p)) continue;
        const float away = std::sqrt(dist_sq(pos, tp));
        if (g_sense.threat(p)) {
            float score = away;
            if (!fresh && lastAt && finite(*lastAt)) score = away * 0.3f + std::sqrt(dist_sq(*lastAt, tp));
            ranked.emplace_back(score, p);
        } else if (away <= 45.0f) {
            others.emplace_back(away, p);
        }
    }
    if (ranked.empty()) {
        if (switchDir == 0 && currentGood) return remember(current);
        if (!fresh && switchDir == 0) return {};
        ranked = std::move(others);
        if (ranked.empty()) return {};
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (switchDir == 0 || !valid(current)) return remember(ranked.front().second);
    const int n = static_cast<int>(ranked.size());
    for (int i = 0; i < n; ++i) {
        if (same(ranked[i].second, current)) return remember(ranked[((i + switchDir) % n + n) % n].second);
    }
    return remember(ranked.front().second);
}

// The best one to lock onto in the direction yaw: whoever is after the team first, then the closest to that line.
Ref pick_ride_target_toward(Ref self, Vec3 pos, float yaw, Ref player, const std::vector<CloneSlot>& clones,
                            bool friendlyFire, bool hasIsDead) {
    Ref best{};
    float bestScore = 1e9f;
    for (const Ref p : combat_candidates(player, clones, friendlyFire)) {
        if (!valid(p) || same(p, self) || is_ally_ped(p, player, clones, self)) continue;
        const Vec3 tp = A::GET_ENTITY_COORDS(p, true);
        if (!finite(tp)) continue;
        const float away = std::hypot(tp.x - pos.x, tp.y - pos.y);
        const float off = std::fabs(wrap_pi(std::atan2(tp.y - pos.y, tp.x - pos.x) - yaw));
        if (away < 0.4f || away > 90.0f || off > 0.75f) continue;
        const bool threat = g_sense.threat(p);
        if (!threat && away > 45.0f) continue;
        const float score = off * 40.0f + away * 0.4f + (threat ? 0.0f : 25.0f);
        if (score >= bestScore || !is_valid_combat_target(p, self, pos, 90.0f, player, clones, hasIsDead, friendlyFire)) continue;
        bestScore = score;
        best = p;
    }
    return best;
}

bool driver_seat_can_carjack_npc(Ref vehicle, Ref player, const std::vector<CloneSlot>& clones, Ref actor) {
    const Ref wheel = A::GET_PED_IN_VEHICLE_SEAT(vehicle, kDriverSeat);
    return valid(wheel) && !same(wheel, actor) && !is_ally_ped(wheel, player, clones, actor);
}

std::optional<int> choose_vehicle_seat(Ref vehicle, bool hasSeatFree,
                                       const VehicleApproach& playerApproach, Ref player,
                                       const std::vector<CloneSlot>& clones, Ref actor, std::uint64_t now) {
    if (!seat_reserved(vehicle, kDriverSeat, playerApproach, clones, actor, now) &&
        (seat_free(vehicle, kDriverSeat, hasSeatFree) ||
         driver_seat_can_carjack_npc(vehicle, player, clones, actor))) {
        return kDriverSeat;
    }
    return free_passenger_seat(vehicle, hasSeatFree, playerApproach, clones, actor, now);
}

// Only a new routed input edge can start a passenger task. Vehicle approach,
// jacking and seat changes can end it, never trigger another entry.
constexpr std::uint64_t kPassengerFallbackDelayMs = 650;

constexpr int kDriveTaskDurationMs = 1500;
constexpr std::uint64_t kDriveTaskRefreshMs = 550;

// Giving the drive task again replaces the old one: at once for new input, else before it runs out.
bool refresh_driver_task(int previousAction, int action, std::uint64_t last, std::uint64_t now) {
    return action != previousAction || now - last >= kDriveTaskRefreshMs;
}

struct PassengerBoarding {
    VehicleApproach reserved{};
    Ref driver{};
    std::uint64_t started = 0, deadline = 0;
    bool fallbackUsed = false;
    bool observedEntry = false;

    bool pending() const { return valid(reserved.vehicle); }

    bool begin(bool requested, Ref car, int seat, Ref wheel, std::uint64_t now) {
        if (!requested || pending() || !valid(car) || seat < 0 || !valid(wheel)) return false;
        reserved = {car, seat};
        driver = wheel;
        started = now;
        fallbackUsed = observedEntry = false;
        deadline = now + kVehicleEntryTimeoutMs;
        return true;
    }

    enum class Result { Idle, Waiting, FallbackSeat, Seated, Cancel, Ended };

    Result observe(std::uint64_t now, Ref currentCar, bool seated, bool driverPresent, bool jacking, bool approaching = false) {
        if (!pending()) return Result::Idle;
        if (valid(currentCar) && !same(currentCar, reserved.vehicle)) {
            *this = {};
            return Result::Ended;
        }
        if (seated || jacking || !driverPresent || now >= deadline) {
            *this = {};
            if (seated) return Result::Seated;
            return valid(currentCar) ? Result::Ended : Result::Cancel;
        }
        observedEntry |= approaching;
        if (!observedEntry && !fallbackUsed && !valid(currentCar) && now - started >= kPassengerFallbackDelayMs) {
            fallbackUsed = true;
            return Result::FallbackSeat;
        }
        return Result::Waiting;
    }
};

// Verify the driver's identity after the old ejection delay without reseating anyone.
struct PassengerWatch {
    Ref car{}, driver{};
    int seat = -2;
    std::uint64_t startedAt = 0;
    std::uint64_t checkAt = 0;
    bool driverLostLogged = false;
};

// Protect a clone driver's wheel from protagonist takeover without leaving
// permanent exclusive-driver state on any vehicle or touching unrelated cars.
struct ExclusiveDriverGuard {
    struct Entry {
        Ref vehicle{};
        Ref driver{};
    };

    bool supported = false;
    std::vector<Entry> active;

    explicit ExclusiveDriverGuard(bool available = false) : supported(available) {}

    bool active_for(Ref vehicle, Ref driver) const {
        return std::any_of(active.begin(), active.end(), [&](const Entry& e) {
            return same(e.vehicle, vehicle) && same(e.driver, driver);
        });
    }

    Ref driver_for(Ref vehicle) const {
        if (!valid(vehicle)) return {};
        const auto it = std::find_if(active.begin(), active.end(), [&](const Entry& e) {
            return same(e.vehicle, vehicle);
        });
        return it != active.end() ? it->driver : Ref{};
    }

    bool claim_driver(Ref vehicle, Ref driver) {
        if (!supported || !valid(vehicle) || !valid(driver)) return false;
        const auto it = std::find_if(active.begin(), active.end(), [&](const Entry& e) {
            return same(e.vehicle, vehicle);
        });
        if (it != active.end() && same(it->driver, driver)) return true;
        if (!A::DOES_ENTITY_EXIST(vehicle) || !dispatched() ||
            !A::DOES_ENTITY_EXIST(driver) || !dispatched()) {
            if (it != active.end() && release_vehicle(it->vehicle)) active.erase(it);
            return false;
        }
        A::SET_VEHICLE_EXCLUSIVE_DRIVER(vehicle, driver, 0);
        if (dispatched()) {
            if (it != active.end()) it->driver = driver;
            else active.push_back({vehicle, driver});
            log("story_probe: exclusive driver acquired");
            return true;
        }
        // Retain the previous driver until a replacement or release succeeds.
        log("story_probe: exclusive driver acquire failed");
        return false;
    }

    void sync(const std::vector<Entry>& desired) {
        if (!supported) {
            active.clear();
            return;
        }
        for (auto it = active.begin(); it != active.end();) {
            const bool stillDesired = std::any_of(desired.begin(), desired.end(), [&](const Entry& d) {
                return same(d.vehicle, it->vehicle);
            });
            if (stillDesired) {
                ++it;
                continue;
            }
            if (release_vehicle(it->vehicle)) it = active.erase(it);
            else ++it;
        }
        for (const auto& d : desired) {
            claim_driver(d.vehicle, d.driver);
        }
    }

    void release_driver(Ref driver) {
        if (!supported || !valid(driver)) return;
        for (auto it = active.begin(); it != active.end();) {
            if (!same(it->driver, driver)) {
                ++it;
                continue;
            }
            if (release_vehicle(it->vehicle)) it = active.erase(it);
            else ++it;
        }
    }

    bool release_for_vehicle(Ref vehicle) {
        if (!supported || !valid(vehicle)) return true;
        const auto it = std::find_if(active.begin(), active.end(), [&](const Entry& e) {
            return same(e.vehicle, vehicle);
        });
        if (it == active.end()) return true;
        if (release_vehicle(it->vehicle)) {
            active.erase(it);
            return true;
        }
        return false;
    }

    void release_all() { sync({}); }

private:
    static void log(const char* msg) {
        if (const auto* a = shvi::api(); a && a->log) a->log(msg);
    }

    static bool release_vehicle(Ref vehicle) {
        if (!valid(vehicle)) return true;
        const bool exists = A::DOES_ENTITY_EXIST(vehicle);
        if (!dispatched()) return false;
        if (!exists) return true;
        A::SET_VEHICLE_EXCLUSIVE_DRIVER(vehicle, Ref{}, 0);
        const bool released = dispatched();
        log(released ? "story_probe: exclusive driver released"
                     : "story_probe: exclusive driver release failed");
        return released;
    }
};

// Keep the wheel reserved while P1 stays seated as a passenger even after
// the clone driver steps out, so P1 never shoves the departing driver or
// auto-shuffles into the vacant driver seat. Transfer to another clone
// boarding the wheel; release once P1 exits or the held clone is no longer live.
void retain_passenger_driver_guard(bool playerInVeh, Ref playerVehicle, Ref wheelOccupant, Ref player,
                                   const std::vector<CloneSlot>& clones, std::uint64_t now,
                                   const ExclusiveDriverGuard& guard,
                                   std::vector<ExclusiveDriverGuard::Entry>& desired) {
    if (!playerInVeh || !valid(playerVehicle) || same(wheelOccupant, player)) return;
    const bool alreadyProtected = std::any_of(desired.begin(), desired.end(), [&](const ExclusiveDriverGuard::Entry& e) {
        return same(e.vehicle, playerVehicle);
    });
    if (alreadyProtected) return;
    for (const auto& clone : clones) {
        if (!valid(clone.actor)) continue;
        const bool boardingWheel =
            (same(clone.targetVeh, playerVehicle) && clone.targetSeat == kDriverSeat && now < clone.targetVehUntilMs) ||
            (same(clone.assignedVeh, playerVehicle) && clone.assignedSeat == kDriverSeat && now < clone.assignedVehUntilMs);
        if (boardingWheel) {
            desired.push_back({playerVehicle, clone.actor});
            return;
        }
    }
    const Ref holder = guard.driver_for(playerVehicle);
    if (!valid(holder)) return;
    const bool liveHolder = std::any_of(clones.begin(), clones.end(), [&](const CloneSlot& clone) {
        if (!same(clone.actor, holder)) return false;
        // A holder who chose a passenger seat no longer keeps the wheel for themselves.
        return !(same(clone.assignedVeh, playerVehicle) && clone.assignedSeat >= 0 && now < clone.assignedVehUntilMs);
    });
    if (liveHolder) {
        desired.push_back({playerVehicle, holder});
    }
}

bool read_protagonist_accel(InputDevice dev, bool keyboardAvailable,
                            const XInputState padStates[4], const bool padConnected[4],
                            const WinMmPadInfo winmm[kMaxWinMmPads],
                            bool ctrlDown, bool wDown) {
    if (dev == InputDevice::Keyboard || (dev == InputDevice::None && keyboardAvailable)) {
        return !ctrlDown && wDown;
    }
    if (dev == InputDevice::Pad0 || dev == InputDevice::Pad1 ||
        dev == InputDevice::Pad2 || dev == InputDevice::Pad3) {
        const int slot = dev == InputDevice::Pad0 ? 0 : static_cast<int>(dev) - 1;
        if (!padConnected[slot]) return false;
        const auto& gp = padStates[slot].Gamepad;
        return gp.bLeftTrigger <= 60 && gp.bRightTrigger > kXInputTriggerThresh;
    }
    if (dev == InputDevice::Joy0 || dev == InputDevice::Joy1 ||
        dev == InputDevice::Joy2 || dev == InputDevice::Joy3) {
        const int j = static_cast<int>(dev) - static_cast<int>(InputDevice::Joy0);
        if (!winmm[j].connected) return false;
        const std::uint32_t b = winmm[j].state.dwButtons;
        return (b & (1u << 6)) == 0 && (b & (1u << 7)) != 0;
    }
    return false;
}

bool should_shuffle_to_driver(bool inFrontPassenger, bool driverSeatOpen, bool accelDown,
                              bool& prevAccel, std::uint64_t now, std::uint64_t cooldownUntil) {
    const bool rising = accelDown && !prevAccel;
    prevAccel = accelDown;
    return inFrontPassenger && driverSeatOpen && rising && now >= cooldownUntil;
}

// Pass keepTasks=true (arg 3 / bit 0x10) so SET_ENTITY_COORDS(_NO_OFFSET) skips the synchronous
// task-teardown wait at 0x141C97B40 -> 0x144A3B4BE (build 1794606036), which deadlocks
// the script and main threads on VODKA when borrowing an NPC or teleporting a ped.
void teleport_ped_safe(Ref ped, const Vec3& pos) {
    A::SET_ENTITY_COORDS(ped, pos, true, false, false, false, -1.0f);
}

void teleport_ped_safe_exact(Ref ped, const Vec3& pos, bool hasNoOffset) {
    if (hasNoOffset) {
        A::SET_ENTITY_COORDS_NO_OFFSET(ped, pos, true, false, false, -1.0f);
    } else {
        teleport_ped_safe(ped, pos);
    }
}

struct PassengerEntry {
    bool redirecting = false;
    Ref nearest{};
    std::uint64_t checkAgainMs = 0;

    void redirect(bool enabled) {
        if (enabled != redirecting &&
            SetEnvironmentVariableA("LARP_COOP_PASSENGER_REDIRECT", enabled ? "1" : "0")) {
            redirecting = enabled;
        }
    }

    bool take_request() const {
        return take_host_request("LARP_COOP_PASSENGER_REQUEST");
    }

    Ref nearby_vehicle(Vec3 pos, std::uint64_t now, bool refresh) {
        if (refresh || now >= checkAgainMs) {
            nearest = find_nearest_vehicle(pos, kPassengerEntryRadius);
            checkAgainMs = now + 100;
        }
        return nearest;
    }
};

// Discard per-session input and targeting state even when the game needs
// more time to remove the last entity. Preserve a user-selected solo camera.
void restore_solo(Ref player, bool clearTasks, PlayerAimPose& pose, ProtagonistCombatState& combat,
                  PassengerEntry& passenger, CoopCamera& camera, PlayerIndicators& indicators,
                  shvi::ui::DrawList& reticles) {
    passenger.redirect(false);
    passenger.take_request();
    passenger.nearest = {};
    passenger.checkAgainMs = 0;
    pose.update(false);
    if (combat.wasAiming && clearTasks) A::CLEAR_PED_TASKS(player, false, false);
    combat = {};
    indicators = {};
    reticles.clear();
    if (g_demoTarget) set_demo_target(0);
    camera.update_clone_session(true, false);
}

// Like P1: the stick walks (1.0 at full tilt), a tap of A/Cross runs (2.0) until the stick is let
// go, and holding A/Cross sprints (3.0).
float desired_walk_pace(float inputMag, bool sprint, bool walk, bool run = false) {
    if (sprint) return 3.0f;
    if (run) return 2.0f;
    if (walk) return 1.0f;
    return clampf(0.2f + clampf(inputMag, 0.0f, 1.0f) * 0.8f, 0.2f, 1.0f);
}

// TASK_GO_STRAIGHT_TO_COORD walks straight at a point, with no path search (the path search
// behind TASK_GO_TO_COORD_ANY_MEANS is what made P2-P4 lag, stutter and walk around things).
// The generated wrapper lays the arguments out one per slot, but build 1794606036 reads them as
// one packed block (task builder at 0x1444E7260, read from the args after the ped):
//   +0x00 coords x,y,z (16 bytes)  +0x10 float move blend  +0x14 int timeout (-1 = none)
//   +0x18 byte flag  +0x1C float final heading  +0x20 float radius
//   +0x24 entity ref (16 bytes, 0 = none)  +0x40 vector (0 = use the radius)
// so the 12 slots are pushed here by hand in that layout. A timeout <= 0 other than -1 makes
// the task refuse; -1 never teleports the ped.
void task_go_straight(Ref ped, Vec3 to, float moveBlend) {
    static const std::uint64_t kHash = shvi::sdk::EngineHash("TASK_GO_STRAIGHT_TO_COORD");
    const shvi_api* a = shvi::api();
    const auto f = [](float v) { return static_cast<std::uint64_t>(shvi_f2u(v)); };
    a->native_init(kHash);
    a->native_push64(ped.lo);
    a->native_push64(ped.hi);
    a->native_push64(f(to.x) | (f(to.y) << 32));
    a->native_push64(f(to.z));
    a->native_push64(f(moveBlend) | (std::uint64_t{0xFFFFFFFFu} << 32));   // timeout -1
    a->native_push64(f(40000.0f) << 32);                                     // flag 0, no final heading
    a->native_push64(f(0.5f));                                               // radius; entity starts at +4
    a->native_push64(0);
    a->native_push64(0);
    a->native_push64(0);
    a->native_push64(0);                                                     // vector: none
    a->native_push64(0);
    a->native_call();
}

bool refresh_walk_task(const CloneSlot& clone, float heading, float pace, std::uint64_t now, bool straight = false) {
    if (!clone.wasMoving || clone.lastTaskHdgRad < 0.0f) return true;
    const auto elapsed = now - clone.lastWalkTaskMs;
    const float turn = angle_diff_rad(heading, clone.lastTaskHdgRad);
    if (straight) {
        // Every new walk task replays the start-to-run step (the "pump fake" in test 8), so the
        // straight walk is re-issued only for a real change of direction or pace, or before it
        // reaches its far-away point.
        return (elapsed >= 120 && (turn > 0.14f || std::fabs(pace - clone.lastWalkPace) > 0.6f)) || elapsed >= 1500;
    }
    return turn > 0.26f || (elapsed >= 80 && (turn > 0.10f ||
        std::fabs(pace - clone.lastWalkPace) > 0.25f)) || elapsed >= 340;
}

Vec3 spot_near_player(Ref player, bool hasForward, int cloneIdx) {
    Vec3 pos = A::GET_ENTITY_COORDS(player, true);
    if (!dispatched()) return Vec3{NAN, NAN, NAN};
    if (!finite(pos)) return pos;
    float fx = 1.0f, fy = 0.0f;
    if (hasForward) {
        Vec3 fwd = A::GET_ENTITY_FORWARD_VECTOR(player);
        float len = std::hypot(fwd.x, fwd.y);
        if (finite(fwd) && len > 0.001f) {
            fx = fwd.x / len;
            fy = fwd.y / len;
        }
    }
    float rx = fy, ry = -fx;
    float side = (cloneIdx == 0) ? 0.0f : ((cloneIdx == 1) ? 1.6f : -1.6f);
    pos.x += fx * 2.5f + rx * side;
    pos.y += fy * 2.5f + ry * side;
    return pos;
}

void update_hud_ready(const std::vector<CloneSlot>& clones,
                      bool camOn, const WinMmPadInfo winmm[kMaxWinMmPads]) {
    char buf[180];
    std::string devices;
    for (std::size_t slot = 0; slot < kMaxClones; ++slot) {
        if (!devices.empty()) devices += "  ";
        const auto clone = find_active_clone(clones, slot);
        char tag[32];
        const char* label = "Not created";
        if (clone != clones.end()) {
            if (g_demoTarget == slot + 1) {
                label = "Main input";
            } else {
                const auto device = g_demoEnabled && !g_menuAvailable.load()
                    ? demo_device(slot, g_demoTarget, InputDevice::None, clones) : clone->device;
                label = device_name(device, winmm);
            }
        }
        std::snprintf(tag, sizeof(tag), "%s: %s", coop_menu::slot_tag(slot), label);
        devices += tag;
    }
    std::snprintf(buf, sizeof(buf), "%s | %s", camOn ? "Dynamic camera" : "Co-op", devices.c_str());
    set_status(buf);
}

// Older ScriptHook builds expose only the drawing natives. The current core also
// reports whether it actually submitted a frame, including after an overlay fault.
bool menu_can_draw(coop_menu::Menu& menu, bool hasOverlayStatus) {
    if (!hasOverlayStatus || shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_OVERLAY_READY"))) return true;
    menu.SetOpen(false);
    publish_menu_open(false);
    while (g_menuInput.Pop() != shvi::ui::Action::None) {}
    return false;
}

void run(void*) {
    auto api = shvi::api();
    init_paths();
    const auto coopIni = coop_ini_path();
    // Saved story character per player, applied shortly after that player is created.
    struct CharacterRestore { std::uint32_t hash = 0; std::uint64_t atMs = 0; int tries = 0; };
    std::array<CharacterRestore, kMaxClones> characterRestore{};
    auto healthBars = load_health_bars(coopIni);
    auto phoneCameraMode = coop_phone::parse(load_coop_setting(coopIni, coop_phone::setting));
    auto menuShortcut = coop_shortcuts::parse(load_coop_setting(coopIni, coop_shortcuts::setting));
    bool ammoDisplay = !coop_setting_is(coopIni, "ammo_display", "off");
    bool infiniteAmmo = coop_setting_is(coopIni, "infinite_ammo", "on");
    PlayerIndicators indicators;
    auto loggedMode = healthBars;
    int loggedPlayers = -1;
    shvi::ui::DrawList reticles;
    reticles.reserve(64);
    bool friendlyFireEnabled = coop_setting_is(coopIni, "friendly_fire", "on");
    bool autoReviveClones = coop_setting_is(coopIni, "clone_revive", "auto");
    const bool p1LastStand = !coop_setting_is(coopIni, "p1_last_stand", "off");
    const bool npcAggroShare = !coop_setting_is(coopIni, "npc_aggro", "off");
    const bool p1DownPose = !coop_setting_is(coopIni, "p1_down_pose", "off");
    const bool reviveNeedsCrouch = !coop_setting_is(coopIni, "revive_crouch", "off");
    bool cameraSharedControl = !coop_setting_is(coopIni, "camera_control", "p1");
    bool passengerLockOn = !coop_setting_is(coopIni, "passenger_lockon", "off");
    // team_arsenal = on (default): P2-P4 get the same kinds of guns P1 carries.
    const bool teamArsenal = !coop_setting_is(coopIni, "team_arsenal", "off");
    // control_hints = on (default): P2-P4 controls card and button tips; off hides them.
    bool controlHints = !coop_setting_is(coopIni, "control_hints", "off");
    g_pings.enabled = !coop_setting_is(coopIni, "team_pings", "off");
    SecondWind secondWind;
    secondWind.enabled = !coop_setting_is(coopIni, "second_wind", "off");
    bool callouts = !coop_setting_is(coopIni, "callouts", "off");
    TeamChallenge challenge;
    challenge.enabled = !coop_setting_is(coopIni, "team_challenges", "off");
    TeamHeal teamHeal;
    teamHeal.enabled = !coop_setting_is(coopIni, "team_heal", "off");
    bool challengeReward = false;
    std::uint64_t lastHealMs = 0;
    int windPending = -1;                  // player (0 = P1) that second wind is getting up
    std::uint64_t windUntilMs = 0, windShownMs = 0, lastExtrasMs = 0;
    std::array<bool, kMaxClones + 1> wasDown{};
    std::array<bool, kMaxClones> catchUp{};
    // Short messages to one player, under the health bars.
    struct Notice { std::string text; std::uint64_t untilMs = 0; };
    std::array<Notice, kMaxClones + 1> notices;
    const auto notify = [&](std::size_t who, const std::string& text) {
        if (who < notices.size()) notices[who] = {text, now_ms() + 3000};
    };
    std::uint64_t p1ShareMs = 0;
    // weapon_text = normal, large (default) or huge: pick-up, trunk and weapon wheel text.
    int weaponText = coop_setting_is(coopIni, "weapon_text", "normal") ? 0 : (coop_setting_is(coopIni, "weapon_text", "huge") ? 2 : 1);
    // wheel_art = on (default): weapon pictures from runtime/shvi/coop_icons/*.tga; off: names only.
    // Needs the shvi_core.dll that has UI_DRAW_IMAGE; with an older one the wheel shows names only.
    const std::filesystem::path wheelIconDir = std::filesystem::absolute(coopIni).parent_path() / "coop_icons";
    std::array<std::string, kWeaponKindCount> wheelIcons;
    if (!coop_setting_is(coopIni, "wheel_art", "off") &&
        api->native_exists(shvi_engine_hash("UI_DRAW_IMAGE")) != 0) {
        for (std::size_t k = 0; k < kWeaponKindCount; ++k) {
            const auto file = wheelIconDir / (std::string(kWeaponIconFiles[k]) + ".tga");
            std::error_code ec;
            if (!std::filesystem::is_regular_file(file, ec)) continue;
            const auto utf8 = file.u8string();
            wheelIcons[k].assign(reinterpret_cast<const char*>(utf8.data()), utf8.size());
            g_weaponArtFiles[kWeaponIconFiles[k]] = wheelIcons[k];
        }
        for (const auto& art : kWeaponArt) {
            const auto file = wheelIconDir / (std::string(art.file) + ".tga");
            std::error_code ec;
            if (g_weaponArtFiles.count(art.file) || !std::filesystem::is_regular_file(file, ec)) continue;
            const auto utf8 = file.u8string();
            g_weaponArtFiles[art.file].assign(reinterpret_cast<const char*>(utf8.data()), utf8.size());
        }
    }
    const bool wheelArt = !wheelIcons[static_cast<std::size_t>(WeaponKind::Other)].empty();
    api->log(wheelArt ? "story_probe: weapon wheel pictures ready"
                      : "story_probe: weapon wheel pictures off (setting, missing coop_icons, or older shvi_core.dll)");
    // car_aim = game (default): P1 aims from a car with the game's own passenger aim, plus a laser.
    // task: the mod's free aim / drive-by task (test 9).
    const bool gameCarAim = coop_setting_is(coopIni, "car_aim", "game");
    std::uint64_t nextArsenalCheckMs = 0;
    std::vector<std::uint32_t> p1Arsenal;
    // clone_walk = straight (default): direct walking; path: the old path-finding walk.
    const bool straightWalk = !coop_setting_is(coopIni, "clone_walk", "path") &&
        api->native_exists(shvi_engine_hash("TASK_GO_STRAIGHT_TO_COORD")) != 0;
    bool straightWalkLogged = false;
    const bool dynamicCameraOff = coop_setting_is(coopIni, "dynamic_camera", "off");
    set_status("Waiting for Story Mode...");

    const auto has = [api](const char* name) { return api->native_exists(shvi_engine_hash(name)) != 0; };
    const bool hasEntityHealth = has("GET_ENTITY_HEALTH");
    const bool healthAvailable = hasEntityHealth && has("GET_ENTITY_MAX_HEALTH");
    const bool hasPhoneState = api->native_exists(kPhoneState);
    const bool hasPhoneOverlayMode = api->native_exists(kPhoneOverlayMode);
    const bool hasPhoneTask = has("IS_PED_RUNNING_MOBILE_PHONE_TASK");
    const bool hasVehicleLockStatus = has("GET_VEHICLE_DOOR_LOCK_STATUS");
    const bool hasSetVehicleLock = has("SET_VEHICLE_DOORS_LOCKED");
    const bool hasRemoveVehicleWindow = has("REMOVE_VEHICLE_WINDOW");
    const bool hasRelAffectsWanted = has("SET_RELATIONSHIP_GROUP_AFFECTS_WANTED_LEVEL");
    const bool hasSuppressCrime = has("SUPPRESS_CRIME_THIS_FRAME");
    const bool hasMeleeTarget = has("GET_MELEE_TARGET_FOR_PED");
    const bool hasPedInCombat = has("IS_PED_IN_COMBAT");
    const bool menuAvailable = !g_overlayDisabled && has("UI_DRAW_RECT") && has("UI_DRAW_TEXT");
    const bool hasOverlayStatus = has("VI_COOP_OVERLAY_READY");
    g_menuAvailable.store(menuAvailable);
    coop_menu::Menu menu;
    shvi::vi::EngineBackend menuRenderer;
    const auto requestPedOwner = shvi_engine_hash("VI_COOP_REQUEST_PED_OWNER");
    const bool canWaitForPedOwner = api->native_exists(requestPedOwner);
    api->log(menuAvailable ? "story_probe: F8 opens the Co-op menu" :
                             "story_probe: in-game menu requires the ScriptHook overlay");
    for (const auto name : {"PLAYER_PED_ID", "GET_ENTITY_COORDS", "SET_ENTITY_COORDS",
            "GET_ENTITY_MODEL", "DOES_ENTITY_EXIST", "GET_PLAYER_INDEX", "IS_PLAYER_PLAYING",
            "DELETE_PED"}) {
        if (!has(name)) {
            api->log("story_probe: missing native");
            api->log(name);
            set_status("ERROR: falta native en ScriptHook");
            return;
        }
    }

    const bool hasFrameTime     = has("GET_FRAME_TIME");
    const bool hasGameTimer     = has("GET_GAME_TIMER");
    PauseWatch pauseWatch;
    std::uint64_t pausedSinceMs = 0;
    const bool hasForward       = has("GET_ENTITY_FORWARD_VECTOR");
    const bool hasEntityVelocity = api->native_exists(kGetEntityVelocity);
    const bool hasEntitySpeedVector = api->native_exists(kGetEntitySpeedVector);
    const bool hasMovingCamera = api->native_exists(kPublishMovingCoopView);
    const bool hasCamCoord      = has("GET_GAMEPLAY_CAM_COORD");
    const bool hasCamFov        = has("GET_GAMEPLAY_CAM_FOV");
    const bool hasCamRot        = has("GET_GAMEPLAY_CAM_ROT");
    const bool hasFinalCamCoord = has("GET_FINAL_RENDERED_CAM_COORD");
    const bool hasFinalCamRot   = has("GET_FINAL_RENDERED_CAM_ROT");
    const bool hasGameplayView  = has("IS_GAMEPLAY_CAM_RENDERING");
    const bool hasCinematicView = has("IS_CINEMATIC_CAM_RENDERING");
    const bool hasIdleCamera    = has("IS_CINEMATIC_IDLE_CAM_RENDERING");
    const bool hasScreenFade    = has("IS_SCREEN_FADED_IN");
    const bool hasHeading       = has("SET_ENTITY_HEADING");
    const bool hasGetHeading    = has("GET_ENTITY_HEADING");
    const bool hasCoordsNoOff   = has("SET_ENTITY_COORDS_NO_OFFSET");
    const bool hasDesHeading    = has("SET_PED_DESIRED_HEADING");
    const bool hasDesBlend      = has("SET_PED_DESIRED_MOVE_BLEND_RATIO");
    const bool hasMoveRate      = has("SET_PED_MOVE_RATE_OVERRIDE");
    const bool hasBlockAI       = has("SET_BLOCKING_OF_NON_TEMPORARY_EVENTS");
    const bool hasKeepTask      = has("SET_PED_KEEP_TASK");
    const bool hasStand         = has("TASK_STAND_STILL");
    const bool hasClearTask     = has("CLEAR_PED_TASKS");
    const bool hasClearTaskImm  = has("CLEAR_PED_TASKS_IMMEDIATELY");
    const bool hasWalkTask      = has("TASK_GO_TO_COORD_ANY_MEANS");
    const bool hasJump          = has("TASK_JUMP");
    const bool hasClimb         = has("TASK_CLIMB");
    const bool hasInteriorFromEntity = has("GET_INTERIOR_FROM_ENTITY");
    const bool hasIsClimbing    = has("IS_PED_CLIMBING");
    const bool hasLadders       = has("TASK_CLIMB_LADDER") && has("_IS_PED_CLIMBING_LADDER") &&
        api->native_exists(shvi_engine_hash("VI_COOP_LADDER_NEAR")) != 0;
    const bool hasIsVaulting    = has("IS_PED_VAULTING");
    const bool hasIsJumping     = has("IS_PED_JUMPING");
    const bool hasInVeh         = has("IS_PED_IN_ANY_VEHICLE");
    const bool hasGetVehUsing   = has("GET_VEHICLE_PED_IS_USING");
    const bool hasEnterVeh      = has("TASK_ENTER_VEHICLE");
    const bool hasLeaveVeh      = has("TASK_LEAVE_VEHICLE");
    const bool hasVehTempAction = has("TASK_VEHICLE_TEMP_ACTION");
    const bool hasSteerBias     = has("SET_VEHICLE_STEER_BIAS");
    const bool hasVehicleControlFloat = has("_0x67ECBD982B3D09A5");
    const bool canFly = has("GET_ENTITY_ROTATION") && has("SET_ENTITY_ROTATION") && has("SET_ENTITY_VELOCITY") &&
        has("GET_ENTITY_HEIGHT_ABOVE_GROUND");
    const bool hasIsBoat = has("IS_THIS_MODEL_A_BOAT");
    const bool hasOnBike = has("IS_PED_ON_ANY_BIKE");
    const bool hasOnAllWheels = has("IS_VEHICLE_ON_ALL_WHEELS");
    const bool hasInAir = has("IS_ENTITY_IN_AIR");
    const bool hasModelSeats = has("GET_VEHICLE_MODEL_NUMBER_OF_SEATS");
    const bool hasKnockOff = has("SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE");
    const bool hasForwardSpeed = has("SET_VEHICLE_FORWARD_SPEED") && has("GET_ENTITY_ROTATION") && has("SET_ENTITY_ROTATION");
    const bool hasVehFwdSpeed   = has("SET_VEHICLE_FORWARD_SPEED");
    const bool hasGetSeat       = has("GET_PED_IN_VEHICLE_SEAT");
    const bool hasSeatFree      = has("IS_VEHICLE_SEAT_FREE");
    const bool hasMaxPass       = has("GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS");
    const bool hasGettingIn = has("IS_PED_GETTING_INTO_A_VEHICLE");
    const bool hasWarpInto = has("TASK_WARP_PED_INTO_VEHICLE");
    const bool hasEntering      = has("GET_VEHICLE_PED_IS_ENTERING") && has("GET_SEAT_PED_IS_TRYING_TO_ENTER");
    const bool hasIsJacking     = has("IS_PED_JACKING");
    const bool hasBeingJacked   = has("IS_PED_BEING_JACKED");
    const bool hasGetJackTarget = has("GET_JACK_TARGET");
    const bool hasGetJacker     = has("GET_PEDS_JACKER");
    const bool hasExclusiveDrv  = has("SET_VEHICLE_EXCLUSIVE_DRIVER");
    const bool hasShuffleSeat   = has("TASK_SHUFFLE_TO_NEXT_VEHICLE_SEAT");
    const bool hasBoneIndex     = has("GET_ENTITY_BONE_INDEX_BY_NAME");
    const bool hasBonePos       = has("GET_WORLD_POSITION_OF_ENTITY_BONE");
    const bool canBoardAsPassenger = hasInVeh && hasGetSeat && hasClearTask && hasMaxPass &&
        has("SET_PED_INTO_VEHICLE");
    // CLEAR_PED_TASKS_IMMEDIATELY faulted (and froze the game) on a clone half way through
    // breaking into a parked car, so entries are cancelled with the ordinary clear.
    const auto cancel_vehicle_entry = [](Ref actor) {
        A::CLEAR_PED_TASKS(actor, true, true);
    };
    const bool hasLookBehind    = has("IS_GAMEPLAY_CAM_LOOKING_BEHIND");
    const bool hasIsDead        = has("IS_ENTITY_DEAD");
    const bool hasPedDead       = has("IS_PED_DEAD_OR_DYING");
    const bool hasBeingArrested = has("IS_PED_BEING_ARRESTED");
    const bool hasResurrect     = has("RESURRECT_PED");
    const bool hasRevive        = has("REVIVE_INJURED_PED");
    const bool hasSetHealth     = has("SET_ENTITY_HEALTH");
    const bool hasSetInvincible = has("SET_ENTITY_INVINCIBLE");
    // TASK_KNOCKED_OUT reads the ped's AI component without a null check: only ever use it on
    // P1's own ped, which always has one. Duration is in milliseconds.
    const bool hasKnockedOut    = has("TASK_KNOCKED_OUT");
    const bool hasDucking       = has("IS_PED_DUCKING");   // null-checks its ped
    const bool hasTaskDuck      = has("TASK_DUCK");
    const bool hasEngineOn      = has("SET_VEHICLE_ENGINE_ON");
    const bool hasDrawLight     = has("DRAW_LIGHT_WITH_RANGE");
    const bool hasUndriveable   = has("SET_VEHICLE_UNDRIVEABLE");
    const bool hasRayProbe      = has("START_SHAPE_TEST_LOS_PROBE") &&
                                  has("GET_SHAPE_TEST_RESULT");
    const auto kPedDeathState   = shvi_engine_hash("_0x7B4746AD264EF619");
    const bool hasDeathState    = api->native_exists(kPedDeathState) != 0;
    const AggroNatives aggroNatives{has("IS_PED_IN_COMBAT"), has("GET_RELATIONSHIP_BETWEEN_PEDS"),
                                    has("REGISTER_TARGET"), has("TASK_COMBAT_PED"),
                                    has("IS_ENTITY_DEAD"), has("IS_PED_DEAD_OR_DYING"),
                                    has("GET_PLAYER_WANTED_LEVEL") && has("GET_PED_RELATIONSHIP_GROUP_HASH") &&
                                        has("CLEAR_PED_TASKS") && has("IS_PED_IN_ANY_VEHICLE"),
                                    has("SET_BLOCKING_OF_NON_TEMPORARY_EVENTS"),
                                    has("IS_PED_IN_ANY_VEHICLE") && has("GET_VEHICLE_PED_IS_USING") && has("GET_ENTITY_SPEED") &&
                                        has("GET_PED_IN_VEHICLE_SEAT") && has("TASK_VEHICLE_TEMP_ACTION") && has("TASK_LEAVE_VEHICLE")};
    const bool hasGetRelGroup   = has("GET_PED_RELATIONSHIP_GROUP_HASH");
    const bool hasSetRelGroup   = has("SET_PED_RELATIONSHIP_GROUP_HASH");
    const bool hasSetRelDef     = has("SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH");
    const bool hasSetRelBetween = has("SET_RELATIONSHIP_BETWEEN_GROUPS");
    CoopDamageRules damageRules(has("SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP"));
    const bool hasSetVisible    = has("SET_ENTITY_VISIBLE");
    const bool hasAimedEntity   = has("GET_ENTITY_PLAYER_IS_FREE_AIMING_AT") && has("IS_ENTITY_A_PED");
    const bool hasHumanPed      = has("IS_PED_HUMAN");
    const bool hasMissionCheck  = has("IS_ENTITY_A_MISSION_ENTITY");
    const bool hasFleeing       = has("IS_PED_FLEEING");
    const bool hasAmbientAnims  = has("SET_PED_CAN_PLAY_AMBIENT_ANIMS");
    const bool hasSecondaryTask = has("CLEAR_PED_SECONDARY_TASK");
    const bool hasGetBlockAI    = has("_GET_BLOCKING_OF_NON_TEMPORARY_EVENTS");
    const bool hasGiveWpnCol    = has("_GIVE_WEAPON_COLLECTION_TO_PED");
    const bool hasHasWeapon     = has("HAS_PED_GOT_WEAPON");
    const bool hasSetWeapon     = has("SET_CURRENT_PED_WEAPON");
    const bool hasGetCurWpn     = has("GET_CURRENT_PED_WEAPON");
    const bool hasWpnEnt        = has("GET_CURRENT_PED_WEAPON_ENTITY_INDEX");
    const bool hasWpnGroup      = has("GET_WEAPONTYPE_GROUP");
    const bool hasMaxClip       = has("GET_MAX_AMMO_IN_CLIP");
    const bool hasReload        = has("MAKE_PED_RELOAD");
    const bool hasShootBullet   = has("SHOOT_SINGLE_BULLET_BETWEEN_COORDS");
    const bool hasShootIgnore   = has("SHOOT_SINGLE_BULLET_BETWEEN_COORDS_IGNORE_ENTITY");
    const bool hasHeldWpn       = has("_GET_PED_CURRENT_HELD_WEAPON");
    const bool hasAimWalkTask   = has("TASK_GO_TO_COORD_WHILE_AIMING_AT_COORD");
    const bool hasCombatPed     = has("TASK_COMBAT_PED");
    const bool hasVehAimCoord   = has("TASK_VEHICLE_AIM_AT_COORD");
    const bool hasVehAimPed     = has("TASK_VEHICLE_AIM_AT_PED");
    const bool hasDriveBy       = has("TASK_DRIVE_BY");
    const bool hasDoingDriveBy  = has("IS_PED_DOING_DRIVEBY");
    const bool hasCoverTask     = has("TASK_PUT_PED_DIRECTLY_INTO_COVER");
    const bool hasGoingCover    = has("IS_PED_GOING_INTO_COVER");
    const bool hasAimFromCover  = has("IS_PED_AIMING_FROM_COVER");
    const bool hasBestWpn       = has("GET_BEST_PED_WEAPON");
    const bool hasSetAmmoByType = has("SET_PED_AMMO_BY_TYPE");
    const AmmoNatives ammoNatives{has("GET_PED_AMMO_TYPE_FROM_WEAPON") && has("GET_PED_AMMO_BY_TYPE"),
                                  hasSetAmmoByType, has("IS_PED_RELOADING"), has("_SHOOT_TRIGGER_AT_COORDS"),
                                  hasGetCurWpn, hasHeldWpn, has("IS_PED_SHOOTING"),
                                  healthAvailable && has("HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY"), true};
    const bool hasTrunkOpen = has("SET_VEHICLE_DOOR_OPEN");
    const bool hasTrunkShut = has("SET_VEHICLE_DOOR_SHUT");
    const bool hasTrunkIsOpen = has("IS_VEHICLE_DOOR_FULLY_OPEN");
    std::vector<std::pair<Ref, std::uint64_t>> openedTrunks;   // trunks the mod opened, and when to shut them
    const auto open_trunk = [&](Ref car, std::uint64_t at) {
        const auto open = std::find_if(openedTrunks.begin(), openedTrunks.end(), [&](const auto& t) { return same(t.first, car); });
        if (open != openedTrunks.end()) {
            open->second = at + 4000;
        } else if (hasTrunkOpen && !(hasTrunkIsOpen && A::IS_VEHICLE_DOOR_FULLY_OPEN(car, 5))) {
            A::SET_VEHICLE_DOOR_OPEN(car, 5, false, false);
            openedTrunks.push_back({car, at + 4000});
        }
    };
    std::uint64_t lootTickMs = 0;
    g_exactWeapons = has("_GIVE_WEAPON_COLLECTION_TO_PED") && api->native_exists(shvi_engine_hash("VI_COOP_WEAPON_ITEM")) &&
        shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_WEAPON_ITEM"), std::int32_t{0}, std::uint32_t{0}) != 0;
    api->log(g_exactWeapons ? "story_probe: exact weapons ON" : "story_probe: exact weapons unavailable, using loadouts");
    api->log(infiniteAmmo ? "story_probe: Infinite Ammo ON" : "story_probe: Infinite Ammo OFF");
    if (!ammoNatives.trigger || !ammoNatives.read)
        api->log("story_probe: finite fire unavailable (trigger or inventory read missing)");
    const bool hasRecAmmo       = has("_GET_AMMO_RECOMMENDED_TYPE_FOR_WEAPON") && has("GET_MAX_AMMO");
    const bool hasRefill        = has("_REFILL_AMMO_IN_CURRENT_PED_WEAPON");
    const bool hasPlayerTarget = has("GET_PLAYER_TARGET_ENTITY");
    const bool hasInteractionTarget = has("GET_PLAYER_INTERACTION_TARGET_ENTITY");
    const bool hasGunCheck = has("IS_WEAPON_A_GUN");
    const bool hasBinocularCheck = has("_IS_WEAPON_BINOCULARS");
    const bool hasFreeAimCheck = has("IS_PLAYER_FREE_AIMING");
    const bool hasSimulatedAim = has("SET_PLAYER_SIMULATE_AIMING");
    PlayerAimPose playerPose;
    PlayerShotOrigin playerOrigin{hasWpnEnt, hasBoneIndex && hasBonePos};
    const bool hasPedShooting   = ammoNatives.shooting;
    const bool hasDisableControl= has("DISABLE_CONTROL_ACTION");
    const bool hasDisableFiring = has("DISABLE_PLAYER_FIRING");
    const bool hasIsRagdoll     = has("IS_PED_RAGDOLL");
    const bool hasInMelee       = has("IS_PED_IN_MELEE_COMBAT");
    const bool hasInCombat      = has("IS_PED_IN_COMBAT");
    g_targets.host = has("VI_COOP_IS_FRIENDLY");
    g_targets.relation = has("GET_RELATIONSHIP_BETWEEN_PEDS");
    g_targets.combat = hasInCombat;
    g_targets.rays = hasRayProbe && has("IS_ENTITY_A_PED");
    g_sense.writhe = api->native_exists(shvi_engine_hash("VI_COOP_PED_WRITHING")) != 0;
    g_sense.injured = has("IS_PED_FATALLY_INJURED");
    g_sense.state = hasDeathState;
    g_sense.groups = has("GET_PLAYER_WANTED_LEVEL") && has("GET_PED_RELATIONSHIP_GROUP_HASH");
    g_sense.combat = hasInCombat;
    g_sense.rays = hasRayProbe;
    g_vitals.bones = hasBoneIndex && hasBonePos;
    g_vitals.human = hasHumanPed;
    g_rates.available = api->native_exists(shvi_engine_hash("VI_COOP_LAST_SHOT")) != 0;
    g_rates.file = coopIni;
    if (const int percent = std::atoi(load_coop_setting(coopIni, "gun_damage").c_str()); percent >= 25 && percent <= 400)
        g_gunDamagePercent = percent;
    if (const int percent = std::atoi(load_coop_setting(coopIni, "aim_speed").c_str()); percent >= 25 && percent <= 300)
        g_aimSpeedPercent = percent;
    g_aimAssist = coop_setting_is(coopIni, "aim_assist", "always") ? AimAssist::Always :
        coop_setting_is(coopIni, "aim_assist", "off") ? AimAssist::Off : AimAssist::Firing;
    g_assistPower = coop_setting_is(coopIni, "aim_assist_strength", "normal") ? 0 : (coop_setting_is(coopIni, "aim_assist_strength", "max") ? 2 : 1);
    g_guns.available = api->native_exists(shvi_engine_hash("VI_COOP_GUN_STATE")) != 0;
    const bool hasHideReticle = api->native_exists(shvi_engine_hash("VI_COOP_HIDE_RETICLE")) != 0;
    bool reticleLogged = false;
    Horns horns;
    horns.available = api->native_exists(kSoundHorn) != 0;
    api->log((std::string("story_probe: single-player targeting rules ") + (g_targets.host ? "from the game" : g_targets.relation ? "by relationship" : "off") +
              ", horn " + (horns.available ? "available" : "unavailable")).c_str());
    const bool hasApplyForce    = has("APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS");
    const bool hasApplyDmg      = has("APPLY_DAMAGE_TO_PED");
    const bool hasSetCtrlVal    = has("SET_CONTROL_VALUE_NEXT_FRAME");
    const bool hasTargetMode    = has("SET_PLAYER_TARGETING_MODE");
    const bool hasScreenCoord   = has("GET_SCREEN_COORD_FROM_WORLD_COORD");
    const AimPriority aimPriority{hasScreenCoord, has("IS_PED_IN_COMBAT")};
    const bool hasPickupObjExist= has("DOES_PICKUP_OBJECT_EXIST");
    const bool hasIsAttached    = has("IS_ENTITY_ATTACHED");
    const bool hasDeleteObj     = has("DELETE_OBJECT");
    const bool hasSetMission    = has("SET_ENTITY_AS_MISSION_ENTITY");
    const bool hasNoLongerNeed  = has("SET_ENTITY_AS_NO_LONGER_NEEDED");
    const bool hasGetPersChar   = has("VI_GET_PERSISTENT_CHARACTER");
    const bool hasCreatePers    = has("_CREATE_PERSISTENT_CHARACTER");
    const bool hasPersChar      = (hasGetPersChar || hasCreatePers) && has("_IS_PERSISTENT_CHARACTER_VALID") &&
        has("_FORCE_SPAWN_PERSCHAR") && has("_GET_PERSCHAR_PED_INDEX");
    const bool hasDespawnPers   = has("_FORCE_DESPAWN_PERSCHAR");
    const bool hasGetPersModel  = has("_GET_PERSCHAR_MODEL_NAME");
    const bool hasIsModelPed    = has("IS_MODEL_A_PED");
    const bool hasRequestModel  = has("REQUEST_MODEL");
    const auto resolve_perschar = [&](std::uint32_t hash) -> Ref {
        if (hasGetPersChar) {
            Ref pc = A::VI_GET_PERSISTENT_CHARACTER(hash);
            if (valid(pc) && A::_IS_PERSISTENT_CHARACTER_VALID(pc)) return pc;
        }
        if (hasCreatePers) {
            Ref pc = A::_CREATE_PERSISTENT_CHARACTER(hash);
            if (valid(pc) && A::_IS_PERSISTENT_CHARACTER_VALID(pc)) return pc;
        }
        return Ref{};
    };
    const auto resolve_story_model_key = [&](std::uint32_t hash) -> std::uint64_t {
        std::uint64_t key = 0;
        if (hasGetPersModel && hash != 0) {
            const auto nativeKey = shvi::invoke<std::uint64_t>(shvi::sdk::EngineHash("_GET_PERSCHAR_MODEL_NAME"), hash);
            if (dispatched() && nativeKey != 0) key = nativeKey;
        }
        if (key == 0) {
            if (const auto* def = find_story_skin_def(hash)) key = def->fallbackModel;
        }
        if (key == 0 || is_bare_ambient_body_model(key)) return 0;
        if (hasIsModelPed && !trainer::ModelQuery("IS_MODEL_A_PED", key)) return 0;
        return key;
    };
    const auto warm_model = [&](std::uint64_t modelKey) {
        if (hasRequestModel && modelKey != 0) {
            shvi::invoke<void>(shvi::sdk::EngineHash("REQUEST_MODEL"), modelKey, std::uint64_t{0});
        }
    };

    CoopCamera coopCam;
    // Whole team down: P1 is first stood out of the knock-out pose, then killed a moment later.
    // Killing P1 inside the knock-out task crashed the game (test 5, 12:32:28).
    std::uint64_t teamWipeKillAtMs = 0;
    // P1 riding while a teammate drives: lock-on drive-by.
    struct PassengerAim {
        Ref lock{};
        bool aiming = false;
        bool prevSwitchL = false, prevSwitchR = false, prevR3 = false;
        std::uint64_t lastShotMs = 0, lastTaskMs = 0;
        Vec3 lockAt{NAN, NAN, NAN};   // where the locked person was last
        FreeAim fa;   // R3: aim anywhere with the laser instead of locking on
        // TASK_DRIVE_BY state: re-tasking restarts the aim animation, so only when it must.
        bool driveBy = false, driveByFire = false;
        Ref driveByLock{};
        float driveByYaw = 0.0f, driveByPitch = 0.0f;
        bool armed = false;   // gave P1 a gun for this aim
        StickPick stickPick;
        bool lockMode = false;          // car_aim = game: R3 switches to lock-on
        bool driveByLogged = false;
        std::uint64_t aimStartMs = 0;
    } p1Ride;
    CloneSlot p1Gun{};   // P1's shots in the shared camera and as a passenger: same real-trigger code as P2-P4
    p1Gun.slotId = 99;
    bool driverFreeAiming = false;
    bool carWheelOpen = false;   // the driver is choosing a weapon: that stick is not for the camera
    // Car camera when the team shares a car: 0 = the game's own, 1 = pulled back, 2 = far and high.
    // Options/Share steps it; anyone aiming from the car pulls it back to at least 1.
    int carCamLevel = 0;
    int soloSlot = -1;
    std::uint64_t lastLookMs = 0;      // when anyone last moved a look stick
    std::uint64_t nextRoofCheckMs = 0;
    int roofCount = 0;
    bool underRoof = false;
    float recentreSign = 1.0f, recentreErr = 0.0f;   // turning the game's car camera back behind the car
    std::uint64_t recentreCheckMs = 0;
    int recentreFails = 0;
    bool recentreLogged = false;
    AmmoNatives p1Ammo = ammoNatives;
    bool carCamStepRequested = false;
    bool p1PrevPingKey = false;
    bool p1PrevShare = false;
    float recentreStick = 0.0f;    // what is being fed to the game's camera, eased in and out
    bool recentring = false;
    Vec3 rideCamCar{NAN, NAN, NAN};
    Vec3 rideCamPos{NAN, NAN, NAN}, rideCamLook{NAN, NAN, NAN};   // a P2-P4 driver is steering a free-aim laser (mutes their camera stick)
    coopCam.sharedControl = cameraSharedControl;
    coopCam.zoomLevel = coop_setting_is(coopIni, "camera_zoom", "close") ? 0 : (coop_setting_is(coopIni, "camera_zoom", "far") ? 2 : 1);
    coopCam.preferOff = dynamicCameraOff;
    coopCam.supported = hasCamCoord && hasGameplayView && api->native_exists(kPublishCoopView);

    const auto apply_clone_relationship = [&](Ref ped, std::uint32_t playerRel) {
        if (playerRel != 0) {
            if (hasSetRelGroup) A::SET_PED_RELATIONSHIP_GROUP_HASH(ped, playerRel);
            if (hasSetRelDef) A::SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(ped, playerRel);
            if (hasSetRelBetween) A::SET_RELATIONSHIP_BETWEEN_GROUPS(0, playerRel, playerRel);
            if (hasRelAffectsWanted) A::SET_RELATIONSHIP_GROUP_AFFECTS_WANTED_LEVEL(playerRel, false);
        }
        damageRules.Apply(ped, playerRel, friendlyFireEnabled);
    };
    const auto player_relationship = [&](Ref curPlayer) -> std::uint32_t {
        return hasGetRelGroup && valid(curPlayer) ? A::GET_PED_RELATIONSHIP_GROUP_HASH(curPlayer) : 0;
    };
    auto lock_clone_ai = [&](Ref ped, Ref curPlayer, bool ambientPed = false) {
        // Disconnect borrowed city NPCs from the ambient population/traffic AI so they never
        // wander off, drive away on their own, or bail out of the protagonist's vehicle.
        if (ambientPed && hasSetMission && hasMissionCheck && !A::IS_ENTITY_A_MISSION_ENTITY(ped) &&
            dispatched() && has("VI_COOP_REQUEST_PED_REMOVAL_CONTEXT") &&
            shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_REQUEST_PED_REMOVAL_CONTEXT"))) {
            A::SET_ENTITY_AS_MISSION_ENTITY(ped, true, false);
        }
        if (hasBlockAI) A::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, true);
        if (hasKeepTask) A::SET_PED_KEEP_TASK(ped, true);
        if (hasAmbientAnims) A::SET_PED_CAN_PLAY_AMBIENT_ANIMS(ped, false);
        const auto playerRel = player_relationship(curPlayer);
        apply_clone_relationship(ped, playerRel);
        damageRules.ApplyProtagonist(curPlayer, playerRel, friendlyFireEnabled);
    };

    const auto clear_npc_behavior = [&](Ref ped) {
        if (hasAmbientAnims) A::SET_PED_CAN_PLAY_AMBIENT_ANIMS(ped, false);
        if (hasClearTask) A::CLEAR_PED_TASKS(ped, true, true);
        if (hasSecondaryTask) A::CLEAR_PED_SECONDARY_TASK(ped);
    };

    const bool hasDefaultGroup = has("GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH");
    const RemovalSupport cleanupSupport{
        has("VI_COOP_REQUEST_PED_REMOVAL_CONTEXT"), hasMissionCheck, has("DOES_ENTITY_BELONG_TO_THIS_SCRIPT"),
        hasSetMission, hasDespawnPers && hasPersChar, hasNoLongerNeed, hasKeepTask, hasClearTask,
        hasSecondaryTask, hasGetRelGroup && hasSetRelGroup, hasDefaultGroup && hasSetRelDef,
        hasGetBlockAI && hasBlockAI, hasAmbientAnims};

    Ref player{};
    while (!valid(player = A::PLAYER_PED_ID()) || !A::IS_PLAYER_PLAYING(A::GET_PLAYER_INDEX()) ||
           (hasGameplayView && !A::IS_GAMEPLAY_CAM_RENDERING()) ||
           (hasScreenFade && !A::IS_SCREEN_FADED_IN())) {
        api->script_wait(250);
    }
    api->log("story_probe: gameplay visible, waiting for deliberate clone creation");

    XInputLoader xinput;
    xinput.init();
    if (xinput.getState) {
        XInputState probeSt[4]{};
        char xmsg[128];
        std::snprintf(xmsg, sizeof(xmsg), "story_probe: XInput ready (slots: 0=%d 1=%d 2=%d 3=%d)",
                      xinput.poll(0, probeSt[0]) ? 1 : 0, xinput.poll(1, probeSt[1]) ? 1 : 0,
                      xinput.poll(2, probeSt[2]) ? 1 : 0, xinput.poll(3, probeSt[3]) ? 1 : 0);
        api->log(xmsg);
    } else {
        api->log("story_probe: XInput unavailable");
    }

    WinMmLoader winmm;
    winmm.init();
    WinMmPadInfo winmmPads[kMaxWinMmPads]{};
    int winmmCount = winmm.scan(winmmPads);
    {
        char wmsg[160];
        std::snprintf(wmsg, sizeof(wmsg), "story_probe: WinMM pads detected=%d (0=%s 1=%s 2=%s 3=%s)",
                      winmmCount,
                      winmmPads[0].connected ? device_name(InputDevice::Joy0, winmmPads) : "none",
                      winmmPads[1].connected ? device_name(InputDevice::Joy1, winmmPads) : "none",
                      winmmPads[2].connected ? device_name(InputDevice::Joy2, winmmPads) : "none",
                      winmmPads[3].connected ? device_name(InputDevice::Joy3, winmmPads) : "none");
        api->log(wmsg);
    }
    std::uint64_t lastWinMmScanMs = now_ms();

    std::vector<PendingSpawn> pendingSpawns;
    std::vector<PendingCharacterSwap> pendingSwaps;
    std::vector<CloneSlot> clones;
    std::vector<CloneSlot> corpses;
    std::array<ClonePreferences, kMaxClones> slotPreferences{};
    std::array<bool, kMaxClones> spawnFailed{};
    coop_input::Bridge inputBridge;
    coop_input::Snapshot hostInput;
    InputDevice protagonistDevice = InputDevice::None; // Automatic
    InputDevice retainedProtagonistDevice = InputDevice::None;
    bool inputPreferencesLoaded = false;
    const MoveMode mode = hasWalkTask ? MoveMode::Anim : MoveMode::Direct;
    const auto find_pending_clone = [&](std::size_t slotId) {
        return std::find_if(pendingSpawns.begin(), pendingSpawns.end(), [slotId](const PendingSpawn& spawn) {
            return spawn.slotId == slotId;
        });
    };
    const auto find_pending_swap = [&](std::size_t slotId) {
        return std::find_if(pendingSwaps.begin(), pendingSwaps.end(), [slotId](const PendingCharacterSwap& swap) {
            return swap.slotId == slotId;
        });
    };
    const auto release_stalled_perschar = [&](const PendingCharacterSwap& swap) {
        if (swap.mode == CharacterSwapMode::PersChar && swap.persCharForced && hasDespawnPers &&
            valid(swap.persChar) && A::_IS_PERSISTENT_CHARACTER_VALID(swap.persChar)) {
            A::_FORCE_DESPAWN_PERSCHAR(swap.persChar);
        }
    };
    const auto cancel_slot_swap = [&](std::size_t slotId) {
        for (auto it = pendingSwaps.begin(); it != pendingSwaps.end();) {
            if (it->slotId == slotId) {
                release_stalled_perschar(*it);
                it = pendingSwaps.erase(it);
            } else {
                ++it;
            }
        }
    };
    const auto cancel_all_swaps = [&]() {
        for (const auto& swap : pendingSwaps) release_stalled_perschar(swap);
        pendingSwaps.clear();
    };
    const auto request_create = [&](std::size_t slotId) {
        if (slotId >= kMaxClones || cleaning(slotId) || find_active_clone(clones, slotId) != clones.end() ||
            find_active_clone(corpses, slotId) != corpses.end() ||
            find_pending_clone(slotId) != pendingSpawns.end()) return false;
        PendingSpawn spawn{};
        spawn.slotId = slotId;
        pendingSpawns.push_back(std::move(spawn));
        spawnFailed[slotId] = false;
        return true;
    };

    std::uint64_t lastAiLockMs = 0;
    auto lastTickClock = std::chrono::steady_clock::now();
    int idleCamPokeCounterPulse = 0;
    int idleCamSuppressTicks = 0;
    bool prevJump[static_cast<int>(InputDevice::Count)]{};
    bool prevVehToggle[static_cast<int>(InputDevice::Count)]{};
    bool prevWeaponCycle[static_cast<int>(InputDevice::Count)]{};
    bool prevInteract[static_cast<int>(InputDevice::Count)]{};
    CloneKeyboardEdges cloneKeys;
    PassengerEntry passengerEntry;
    PassengerBoarding boarding;
    PassengerWatch passengerWatch;
    ExclusiveDriverGuard exclusiveDriver(hasExclusiveDrv);
    if (!hasExclusiveDrv) api->log("story_probe: SET_VEHICLE_EXCLUSIVE_DRIVER unavailable");
    bool prevProtPassengerAccel = false;
    Ref p1ShuffleVeh{};
    std::uint64_t p1ShuffleUntilMs = 0;
    const bool legacyDemo = g_demoEnabled && !menuAvailable;
    struct AppearanceRequest {
        std::size_t slot;
        Ref recipient;
        bool aimed;
        int candidateIndex = 0;
        Ref highlightedNpc{};
        bool immediate = false;
    };
    bool borrowingEnabled = true;
    bool clonePickupsEnabled = !coop_setting_is(coopIni, "clone_pickups", "off");
    bool sharePickupsEnabled = !coop_setting_is(coopIni, "share_pickups", "off");
    // loot_bag = on (default): with shared pickups, P2-P4 carry what they walk over and search bodies
    // for cash, stash it in a car trunk, and P1 takes it at that trunk. off: pickups go to P1 at once.
    const bool lootOn = !coop_setting_is(coopIni, "loot_bag", "off") &&
        has("SET_ENTITY_COORDS") && has("SET_ENTITY_VISIBLE") && has("FREEZE_ENTITY_POSITION");
    const bool bodyLootOn = lootOn && has("GET_PED_MONEY") && has("SET_PED_MONEY") && has("IS_ENTITY_DEAD");
    const bool hasLooted = has("_IS_ENTITY_FULLY_LOOTED") && has("_SET_ENTITY_FULLY_LOOTED");
    bool autoProtUsesKeyboard = false;
    RespawnRecovery recovery;
    GamepadMenuPoller padMenu;
    ProtagonistCombatState protCombat{};
    protCombat.freeAim.picked = load_coop_setting(coopIni, "aim_P1") == "free";
    coop_phone::CameraPolicy phoneCameraPolicy;
    Ref chaseVehicle{};
    std::optional<VehicleChasePose> chasePose;
    Vec3 previousChasePosition{};
    std::uint64_t previousChaseMs = 0;
    bool chasePublished = false;
    const auto set_phone_overlay = [&](bool active) {
        if (hasPhoneOverlayMode) shvi::invoke<void>(kPhoneOverlayMode, std::int32_t{active});
    };
    struct CloneHealthSample { Ref actor{}; int health = 0; };
    std::array<CloneHealthSample, 3> cloneHealthSamples{};
    std::uint64_t suppressCrimeUntil = 0;
    std::uint64_t pendingTeamWeaponSyncAtMs = 0;
    std::size_t pendingPickupSlot = 99;                  // who touched the shared pickup
    std::vector<std::uint32_t> p1WeaponsBeforePickup;    // what P1 gains from it is what it was
    std::uint64_t nextArmedScanMs = 0;
    CloneCrimes cloneCrimes;
    // Reads the byte SET_MISSION_FLAG sets (the game's own wanted code looks at it too).
    const auto kMissionFlag = shvi_engine_hash("_0xDDDB538E4C474272");
    const bool hasMissionFlag = api->native_exists(kMissionFlag) != 0;
    if (!hasMissionFlag) api->log("story_probe: no mission flag, crimes also count during missions");
    bool onMission = false;
    std::uint64_t nextMissionCheckMs = 0;
    const bool cloneCrimesOn = !coop_setting_is(coopIni, "clone_crimes", "off") && hasIsDead && hasPedInCombat && hasHumanPed &&
        has("HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY") && has("GET_PED_RELATIONSHIP_GROUP_HASH") && has("GET_MAX_WANTED_LEVEL") &&
        has("GET_PLAYER_WANTED_LEVEL") && has("VI_RAISE_PLAYER_WANTED_LEVEL");
    api->log(cloneCrimesOn ? "story_probe: P2-P4 crimes bring the police" : "story_probe: P2-P4 crimes ignored");
    std::uint64_t lastIdleCamPokeMs = 0;
    std::optional<AppearanceRequest> appearanceRequest;
    std::string appearanceMessage;
    KeyEdge appearanceConfirm{shvi::ui::vk::Return};
    KeyEdge appearanceCancel{shvi::ui::vk::Back};
    KeyEdge appearancePrev{shvi::ui::vk::Left};
    KeyEdge appearanceNext{shvi::ui::vk::Right};
    std::array<KeyEdge, 4> menuKeys{{
        {shvi::ui::vk::Up}, {shvi::ui::vk::Down}, {shvi::ui::vk::Return}, {shvi::ui::vk::Back}
    }};
    const auto is_already_tracked = [&](Ref ped) {
        const auto matches = [ped](const CloneSlot& c) { return same(c.actor, ped); };
        return detaching(ped) || std::any_of(clones.begin(), clones.end(), matches) ||
            std::any_of(corpses.begin(), corpses.end(), matches);
    };

    update_hud_ready(clones, false, winmmPads);

    if (coopCam.supported) api->log(g_keyboardRegistered ? "story_probe: Ctrl+6 ready (window keyboard events)"
                                                        : "story_probe: Ctrl+6 ready (keyboard polling)");

    ProtagonistDown p1Down;
    std::array<std::uint64_t, kMaxClones> corpseAssistStartMs{};
    std::array<bool, kMaxClones> reviveInPlace{};
    // One player gets up at a time. Two in the same tick froze the game (test 22, 00:15:07).
    constexpr std::uint64_t kReviveGapMs = 1500, kReviveFinishMs = 250;
    std::uint64_t nextReviveMs = 0;
    std::array<bool, kMaxClones> reviveQueued{};   // asked for in the menu while somebody else was getting up
    bool reviveP1Queued = false;
    AggroShare aggro;
    CopFire copFire;
    std::vector<Thrown> inAir;
    const bool hasExplosion = has("ADD_OWNED_EXPLOSION");
    const bool canDrop = has("MAKE_PED_DROP_WEAPON") && has("SET_ENTITY_VELOCITY") && has("FREEZE_ENTITY_POSITION") &&
        has("SET_ENTITY_VISIBLE") && has("SET_ENTITY_COORDS_NO_OFFSET") && has("GET_ENTITY_COORDS");
    const bool canTumble = has("SET_ENTITY_ROTATION");
    GameThrow gameThrow;
    gameThrow.mark = std::filesystem::absolute(coopIni).parent_path() / "coop_throw_try";
    if (!has("TASK_SHOOT_WITH_WEAPON") || !has("GET_COORDS_OF_PROJECTILE_TYPE_WITHIN_DISTANCE") ||
        coop_setting_is(coopIni, "throw_animation", "off")) {
        gameThrow.state = GameThrow::No;
    } else if (std::error_code none; std::filesystem::exists(gameThrow.mark, none)) {
        gameThrow.state = GameThrow::No;
        api->log("story_probe: the last try at the game's own throw did not end well, not trying it again");
    }
    const bool hasTalk = has("PLAY_PED_AMBIENT_SPEECH_NATIVE") && has("DOES_CONTEXT_EXIST_FOR_THIS_PED") &&
        has("TASK_TURN_PED_TO_FACE_ENTITY") && has("IS_PED_HUMAN") && has("IS_ENTITY_DEAD");
    const bool hasSpots = has("TASK_USE_SCENARIO_POINT") && has("IS_PED_USING_ANY_SCENARIO") && has("PED_HAS_USE_SCENARIO_TASK") &&
        has("GET_SCENARIO_POINTS_IN_AREA") && has("_GET_SCENARIO_POINT_COORDS") && has("_GET_SCENARIO_POINT_TYPE") &&
        has("_GET_PED_USING_SCENARIO_POINT");
    std::uint64_t nextListenMs = 0;
    const bool canCopFire = has("_SHOOT_TRIGGER_AT_COORDS") && has("IS_PED_SHOOTING") && has("IS_PED_IN_COMBAT") &&
        has("GET_ENTITY_FORWARD_VECTOR") && has("START_SHAPE_TEST_LOS_PROBE") && has("GET_SHAPE_TEST_RESULT") &&
        has("IS_PED_IN_ANY_VEHICLE") && has("GET_VEHICLE_PED_IS_USING") && hasEntityHealth && hasSetHealth && healthAvailable;
    std::array<ScreenSmooth, 4> badgeSmooth{};
    std::array<MapMark, kMaxClones> mateDots{};      // where P2-P4 are
    const bool mateDotOn = !coop_setting_is(coopIni, "player_icons", "off") && has("SET_BLIP_COORDS") &&
        has("SET_BLIP_SCALE") && api->native_exists(shvi_engine_hash("VI_COOP_MAP_MARKER"));
    std::uint32_t dotLook = 0;
    std::array<std::uint32_t, 3> mateColour{};
    std::uint64_t dotLookMs = 0;
    int dotLookTries = 0;
    // target_dot = on (default) or off: red on the crosshair for an enemy, white for anybody else.
    bool targetDot = !coop_setting_is(coopIni, "target_dot", "off");
    const bool hasCurrentWeapon = has("GET_CURRENT_PED_WEAPON");
    std::array<std::uint32_t, kMaxClones + 1> weaponSeen{};
    std::uint64_t nextWeaponLogMs = 0;
    const auto hide_map_marks = [&]() {
        if (mateDotOn) for (auto& d : mateDots) d.hide();
    };
    // SET_ENTITY_INVINCIBLE keeps a note for the player per running script, and a plugin runs inside
    // whichever script is on: switched on many times and off once, notes stayed behind and P1 could
    // not be hurt after a revive. This sets the very flag those notes end up as, and nothing else.
    const bool hasCanBeDamaged = has("SET_ENTITY_CAN_BE_DAMAGED");
    const bool hasGetCanBeDamaged = has("GET_ENTITY_CAN_BE_DAMAGED");
    const auto protect_p1 = [&](Ref ped, bool on) {
        if (hasCanBeDamaged) A::SET_ENTITY_CAN_BE_DAMAGED(ped, !on);
        else A::SET_ENTITY_INVINCIBLE(ped, on);
    };
    std::uint32_t p1StateSeen = 0;
    const bool canLastStand = p1LastStand && hasSetInvincible && hasEntityHealth && hasSetHealth;
    const auto p1_max_health = [&](Ref ped) {
        const int maximum = healthAvailable ? A::GET_ENTITY_MAX_HEALTH(ped, false) : 0;
        return maximum > 0 ? maximum : 200;
    };
    // P1 is invincible while down, so the health kept is only what the game sees. Below about a
    // third the game plays its low-health heartbeat and red screen the whole time; stay above it.
    const auto p1_floor_health = [&](Ref ped) { return std::max(1, p1_max_health(ped) * 55 / 100); };
    const auto ped_death_state = [&](Ref ped) -> std::uint32_t {
        return hasDeathState ? shvi::invoke<std::uint32_t>(kPedDeathState, ped.lo, ped.hi) : 0u;
    };
    // IS_PED_DUCKING does not see GTA VI's crouch, so also look at how low P1's head sits
    // above the ped's origin compared with P1 standing (the highest it has been lately).
    float p1HeadBaseline = 0.0f;
    int p1CrouchLogged = -1;
    const auto p1_crouching = [&]() {
        if (!valid(player)) return false;
        const bool ducking = hasDucking && A::IS_PED_DUCKING(player);
        bool low = false;
        float offset = 0.0f;
        if (hasBoneIndex && hasBonePos) {
            const Vec3 base = A::GET_ENTITY_COORDS(player, true);
            const std::int32_t idx = A::GET_ENTITY_BONE_INDEX_BY_NAME(player, static_cast<std::int32_t>(0x34C53E77u));
            if (idx >= 0 && finite(base)) {
                const Vec3 head = A::GET_WORLD_POSITION_OF_ENTITY_BONE(player, idx);
                if (finite(head) && dist_sq(head, base) < 4.0f) {
                    offset = head.z - base.z;
                    if (p1HeadBaseline <= 0.0f || offset > p1HeadBaseline) p1HeadBaseline = offset;
                    else p1HeadBaseline -= (p1HeadBaseline - offset) * 0.0002f;
                    low = offset < p1HeadBaseline - 0.22f;
                }
            }
        }
        const int state = (ducking ? 1 : 0) | (low ? 2 : 0);
        if (state != p1CrouchLogged) {
            p1CrouchLogged = state;
            char msg[128];
            std::snprintf(msg, sizeof(msg), "story_probe: P1 crouch check ducking=%d headLow=%d head=%.2f standing=%.2f",
                          int(ducking), int(low), offset, p1HeadBaseline);
            api->log(msg);
        }
        return ducking || low;
    };
    const auto rearm_if_empty = [&](CloneSlot& c, std::uint64_t now) {
        if (!collect_ped_weapons(c.actor, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn).empty()) return;
        const std::uint32_t want = is_firearm_weapon(c.lastEquippedWeapon) ? c.lastEquippedWeapon : 0;
        arm_clone(c, hasGiveWpnCol, want ? loadout_for_weapon_group(want, hasWpnGroup) : 0x0541F4BDu);
        c.weaponIdx = 0;
        c.pendingEquipWeapon = want;
        c.pendingEquipUntilMs = now + 6000;
        api->log((std::string("story_probe: ") + coop_menu::slot_tag(c.slotId) + " re-armed after being down").c_str());
    };
    const auto living_teammate = [&]() {
        return std::any_of(clones.begin(), clones.end(), [&](const CloneSlot& c) {
            return valid(c.actor) && !detaching(c.actor) && A::DOES_ENTITY_EXIST(c.actor) &&
                !ped_is_dead(c.actor, hasIsDead, hasPedDead);
        });
    };
    const auto begin_p1_down = [&](std::uint64_t now, Ref ped, bool resurrected) {
        protect_p1(ped, true);
        const int floor = p1_floor_health(ped);
        if (resurrected || A::GET_ENTITY_HEALTH(ped) < floor) A::SET_ENTITY_HEALTH(ped, floor, Ref{}, false, false);
        p1Down.active = true;
        p1Down.actor = ped;
        nextReviveMs = std::max(nextReviveMs, now + kReviveGapMs);   // nobody gets up while P1 is falling
        p1Down.sinceMs = now;
        p1Down.assistStartMs = 0;
        p1Down.nextRefreshMs = now + 1000;
        p1Down.graceUntilMs = 0;
        // Hand the view to the living players even if the shared camera was switched off.
        p1Down.cameraForced = coopCam.supported && !coopCam.selected;
        if (p1Down.cameraForced) coopCam.set_selected(true);
        if (protCombat.wasAiming && hasClearTask) A::CLEAR_PED_TASKS(ped, false, false);
        protCombat = {};
        playerPose.update(false);
        // The knocked-out pose (and leaving a vehicle first) is applied by the down refresh.
        p1Down.posed = !(p1DownPose && hasKnockedOut);
        p1Down.nextPoseMs = now;
        p1Down.leaveTries = 0;
        aggro.reset();
        api->log(resurrected ? "story_probe: P1 down (caught after a fatal hit)" : "story_probe: P1 down");
        set_status(autoReviveClones ? "P1 is down! Auto revive in 5 s, or stand next to P1 to help" :
                                      reviveNeedsCrouch ? "P1 is down! Crouch (L3) next to P1 for 3 s or use Revive P1 in the menu"
                                                    : "P1 is down! Stand next to P1 for 3 s or use Revive P1 in the menu");
    };
    const auto end_p1_down = [&](std::uint64_t now, bool revived) {
        const Ref actor = p1Down.actor;
        if (p1Down.cameraForced && coopCam.selected) coopCam.set_selected(false);
        p1Down.active = false;
        p1Down.cameraForced = false;
        p1Down.assistStartMs = 0;
        aggro.reset();
        if (!valid(actor) || !A::DOES_ENTITY_EXIST(actor)) {
            p1Down.graceUntilMs = 0;
            return;
        }
        if (revived) {
            // The knock-out task is permanent: an ordinary CLEAR_PED_TASKS leaves P1 lying
            // (and the game still reporting them downed). Clear it immediately, then heal,
            // which is what gets a downed ped back on its feet.
            const bool inVehicle = hasInVeh && A::IS_PED_IN_ANY_VEHICLE(actor, false, false, false);
            if (hasClearTaskImm && !inVehicle) A::CLEAR_PED_TASKS_IMMEDIATELY(actor, false, false);
            else if (hasClearTask) A::CLEAR_PED_TASKS(actor, false, false);
            A::SET_ENTITY_HEALTH(actor, p1_max_health(actor), Ref{}, false, false);
            // Stay protected for a moment so P1 is not dropped again while getting up.
            p1Down.graceUntilMs = now + kP1ReviveGraceMs;
        } else {
            protect_p1(actor, false);
            p1Down.graceUntilMs = 0;
        }
    };
    const auto revive_protagonist = [&](std::uint64_t now, const char* how) {
        if (!p1Down.active) return;
        if (now < nextReviveMs) return;   // somebody else is getting up; asked again every tick
        nextReviveMs = now + kReviveGapMs;
        reviveP1Queued = false;
        api->log("story_probe: getting P1 up");
        end_p1_down(now, true);
        char msg[64];
        std::snprintf(msg, sizeof(msg), "P1 revived %s", how);
        api->log(msg);
        set_status(msg);
    };

    // Revive GUI and "too far" warning (also drawn when only P1 is left standing).
    const auto append_revive_overlay = [&](shvi::ui::DrawList& out, std::uint64_t tNow) {
        constexpr shvi::ui::Color kDownRed{255, 88, 88, 255};
        constexpr shvi::ui::Color kFarAmber{255, 196, 64, 255};
        const auto on_screen = [&](Vec3 p, float& sx, float& sy) {
            return hasScreenCoord && finite(p) &&
                A::GET_SCREEN_COORD_FROM_WORLD_COORD(p, shvi_p2u(&sx), shvi_p2u(&sy)) &&
                sx >= .04f && sx <= .96f && sy >= .06f && sy <= .96f;
        };
        const auto seconds_left = [&](std::uint64_t at) {
            return at > tNow ? static_cast<int>((at - tNow + 999) / 1000) : 0;
        };
        float bannerY = .085f;
        if (p1Down.active && valid(player)) {
            const Vec3 p = A::GET_ENTITY_COORDS(player, true);
            const float progress = p1Down.assistStartMs
                ? static_cast<float>(tNow - p1Down.assistStartMs) / kP1AssistReviveMs : -1.0f;
            char hint[64];
            if (progress >= 0.0f)
                std::snprintf(hint, sizeof(hint), "Reviving... %d%%", static_cast<int>(std::min(progress, 1.0f) * 100));
            else if (autoReviveClones)
                std::snprintf(hint, sizeof(hint), "Auto revive in %d s", seconds_left(p1Down.sinceMs + kAutoReviveDelayMs));
            else
                std::snprintf(hint, sizeof(hint), reviveNeedsCrouch ? "Crouch (L3) next to P1" : "Stand next to P1 to revive");
            float sx = 0, sy = 0;
            if (on_screen(Vec3{p.x, p.y, p.z + 0.55f}, sx, sy))
                append_status_marker(out, sx, sy, kDownRed, "P1 DOWN", hint, progress);
            append_banner(out, bannerY, kDownRed,
                          progress >= 0.0f ? std::string("Reviving P1...") :
                          std::string(reviveNeedsCrouch ? "P1 is down! Crouch (L3) next to P1 for 3 s to revive"
                                                    : "P1 is down! Stand next to P1 for 3 s to revive"));
            bannerY += .038f;
        }
        for (const auto& body : corpses) {
            if (body.slotId >= kMaxClones || detaching(body.actor) || !A::DOES_ENTITY_EXIST(body.actor)) continue;
            const Vec3 p = A::GET_ENTITY_COORDS(body.actor, true);
            const auto started = corpseAssistStartMs[body.slotId];
            const float progress = started ? static_cast<float>(tNow - started) / kP1AssistReviveMs : -1.0f;
            char hint[64];
            if (progress >= 0.0f)
                std::snprintf(hint, sizeof(hint), "Reviving... %d%%", static_cast<int>(std::min(progress, 1.0f) * 100));
            else if (autoReviveClones)
                std::snprintf(hint, sizeof(hint), "Auto revive in %d s",
                              seconds_left(body.deadSinceMs + kAutoReviveDelayMs));
            else
                std::snprintf(hint, sizeof(hint), reviveNeedsCrouch ? "Crouch (L3) next to %s" : "Stand next to %s to revive",
                                  coop_menu::slot_tag(body.slotId));
            float sx = 0, sy = 0;
            if (on_screen(Vec3{p.x, p.y, p.z + 0.55f}, sx, sy))
                append_status_marker(out, sx, sy, kDownRed,
                                     std::string(coop_menu::slot_tag(body.slotId)) + " DOWN", hint, progress);
        }
        // Two limits: the shared camera stops zooming out at ~24 m from the group centre, and
        // P2-P4 stop dead when they walk too far from P1 (the game only keeps the walkable
        // ground loaded around P1). Warn before either, and say so when a player is blocked.
        {
            const Vec3 p1Pos = valid(player) ? A::GET_ENTITY_COORDS(player, true) : Vec3{};
            const char* farTag = nullptr;
            Ref farActor{};
            float worst = 0.0f;
            bool blocked = false;
            const auto consider = [&](Ref actor, const char* tag, float ratio, bool isBlocked) {
                if (isBlocked && !blocked) { blocked = true; worst = 0.0f; }
                if (blocked && !isBlocked) return;
                if (ratio >= worst) {   // ties go to P2-P4, who are the ones to walk back
                    worst = ratio;
                    farActor = actor;
                    farTag = tag;
                }
            };
            for (const auto& c : clones) {
                if (c.slotId >= kMaxClones || detaching(c.actor) || !valid(c.actor) ||
                    ped_is_dead(c.actor, hasIsDead, hasPedDead)) continue;
                const Vec3 pos = A::GET_ENTITY_COORDS(c.actor, true);
                if (!finite(pos)) continue;
                float ratio = 0.0f;
                if (finite(p1Pos)) ratio = std::sqrt(dist_sq(pos, p1Pos)) / kTooFarFromP1;
                if (coopCam.active) ratio = std::max(ratio, std::sqrt(dist_sq(pos, coopCam.groupCenter)) / kTooFarSpread);
                const bool isBlocked = c.blockedSinceMs && tNow >= c.blockedSinceMs + 700 &&
                    finite(p1Pos) && dist_sq(pos, p1Pos) > 15.0f * 15.0f;   // not just a wall
                if (ratio >= 1.0f || isBlocked) consider(c.actor, coop_menu::slot_tag(c.slotId), ratio, isBlocked);
            }
            if (coopCam.active && !p1Down.active && finite(p1Pos)) {
                const float ratio = std::sqrt(dist_sq(p1Pos, coopCam.groupCenter)) / kTooFarSpread;
                if (ratio >= 1.0f) consider(player, "P1", ratio * 0.999f, false);
            }
            if (farTag) {
                append_banner(out, bannerY, kFarAmber,
                              std::string(farTag) + (blocked ? " can't go further - head back to the team"
                                                             : " is too far away - move closer to the team"));
                const Vec3 p = A::GET_ENTITY_COORDS(farActor, true);
                float sx = 0, sy = 0;
                if (on_screen(Vec3{p.x, p.y, p.z + 1.35f}, sx, sy))
                    append_status_marker(out, sx, sy - .03f, kFarAmber, "TOO FAR", "Move closer", -1.0f);
            }
        }
    };

    while (true) {
        api->script_wait((!removals.empty() || !pendingSpawns.empty() || !pendingSwaps.empty() || !clones.empty() ||
                          (autoReviveClones && !corpses.empty()) || coopCam.active || menu.IsOpen()) ? 0 : 30);

        const auto tickClock = std::chrono::steady_clock::now();
        g_slow.start();
        std::uint64_t tNow = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(tickClock.time_since_epoch()).count());
        float dt = std::chrono::duration<float>(tickClock - lastTickClock).count();
        lastTickClock = tickClock;
        if (hasFrameTime) {
            const float engineDt = A::GET_FRAME_TIME();
            if (dispatched() && std::isfinite(engineDt) && engineDt >= 0.001f && engineDt <= 0.1f) {
                dt = engineDt;
            }
        }
        if (dt > 0.1f) dt = 0.1f;
        if (dt < 0.004f) dt = 0.004f;

        player = A::PLAYER_PED_ID();

        // Paused: leave the game's menu and map alone. Only while there is a world to come back to, so
        // loading screens still reach the clean-up below.
        if (hasGameTimer) {
            const bool still = pauseWatch.update(static_cast<int>(A::GET_GAME_TIMER()), tNow) && !menu.IsOpen() &&
                !g_demoTarget && valid(player) && A::IS_PLAYER_PLAYING(A::GET_PLAYER_INDEX());
            if (still) {
                if (!pausedSinceMs) {
                    pausedSinceMs = tNow;
                    inputBridge.SetCameraRoute(coop_input::Route::Legacy);
                    playerPose.update(false);
                    api->log("story_probe: game paused, standing by");
                }
                continue;
            }
            if (pausedSinceMs) {
                char line[96];
                std::snprintf(line, sizeof(line), "story_probe: game running again after %llu ms",
                              static_cast<unsigned long long>(tNow - pausedSinceMs));
                api->log(line);
                pausedSinceMs = 0;
            }
        }

        // P1 last stand: runs before the respawn/WASTED checks below so a downed P1
        // never reaches the game's death flow while a teammate can still revive them.
        if (p1Down.active && !same(player, p1Down.actor)) end_p1_down(tNow, false); // story switch / restart
        if (!p1Down.active && p1Down.graceUntilMs && tNow >= p1Down.graceUntilMs) {
            if (valid(p1Down.actor) && A::DOES_ENTITY_EXIST(p1Down.actor)) {
                protect_p1(p1Down.actor, false);
                api->log(hasGetCanBeDamaged && !A::GET_ENTITY_CAN_BE_DAMAGED(p1Down.actor)
                    ? "story_probe: P1 is STILL protected after the revive" : "story_probe: P1 can be hurt again");
            }
            p1Down.graceUntilMs = 0;
        }
        if (teamWipeKillAtMs && tNow >= teamWipeKillAtMs) {
            teamWipeKillAtMs = 0;
            if (valid(player) && A::DOES_ENTITY_EXIST(player) && !ped_is_dead(player, hasIsDead, hasPedDead)) {
                protect_p1(player, false);
                A::SET_ENTITY_HEALTH(player, 0, Ref{}, false, false);
                api->log("story_probe: whole team down, P1 released to the game");
            }
            p1Down.lastAlive = false;
            p1Down.lastHealth = -1;
        }
        if (teamWipeKillAtMs) {
            // Waiting to hand P1 to the game's death flow: skip the last-stand checks meanwhile.
        } else if (canLastStand && valid(player) && A::DOES_ENTITY_EXIST(player)) {
            const bool teamAlive = living_teammate();
            const bool p1Dead = ped_is_dead(player, hasIsDead, hasPedDead);
            const int p1Health = A::GET_ENTITY_HEALTH(player);
            std::uint32_t p1State = ped_death_state(player);
            if (p1State != p1StateSeen) {
                char msg[96];
                std::snprintf(msg, sizeof(msg), "story_probe: P1 death state %u -> %u health=%d of %d", p1StateSeen, p1State,
                              p1Health, p1_max_health(player));
                api->log(msg);
                p1StateSeen = p1State;
            }
            if (p1State == kPedDeathStateWounded) p1State = kPedDeathStateDowned;   // same thing for P1: helped up by the team
            const bool gettingUp = p1Down.graceUntilMs && tNow < p1Down.graceUntilMs;
            if (p1Down.fatal && (p1Down.active || !teamAlive || !p1Dead)) {
                p1Down.fatal = false;
                if (!p1Down.active) protect_p1(player, false);
            }
            if (!p1Down.active && gettingUp) {
                // Just revived: the game can report "downed" for a few frames while P1 stands
                // up. Keep healing instead of treating that as a new knockdown.
                if (!p1Dead && p1State == kPedDeathStateDowned && tNow >= p1Down.nextRefreshMs) {
                    A::SET_ENTITY_HEALTH(player, p1_max_health(player), Ref{}, false, false);
                    p1Down.nextRefreshMs = tNow + 500;
                }
            } else if (!p1Down.active) {
                const bool tookHit = p1Down.lastAlive && p1Down.lastHealth > 0 && p1Health < p1Down.lastHealth;
                const int maxHealth = p1_max_health(player);
                const int downAt = std::max(1, maxHealth / 5);
                const bool gameDowned = p1State == kPedDeathStateDowned && p1Health <= maxHealth / 2;
                if (teamAlive && !p1Dead && (gameDowned || (tookHit && p1Health <= downAt))) {
                    begin_p1_down(tNow, player, false);
                } else if (teamAlive && p1Dead && p1Down.lastAlive && hasResurrect) {
                    // One big hit can kill outright before low health is ever seen: bring P1 straight back.
                    // Not in the same tick: hits still being worked out landed on a P1 who was suddenly alive
                    // again, and the game crashed in its damage code. Stop new ones first.
                    if (!p1Down.fatal) {
                        p1Down.fatal = true;
                        protect_p1(player, true);
                        continue;
                    }
                    p1Down.fatal = false;
                    A::RESURRECT_PED(player);
                    begin_p1_down(tNow, player, true);
                }
            } else if (!teamAlive) {
                // A teammate killed this tick is still in `clones` (bodies move to `corpses`
                // later in the tick), so count those as dead too, not as removed.
                const bool teammateDied = !corpses.empty() ||
                    std::any_of(clones.begin(), clones.end(), [&](const CloneSlot& c) {
                        return valid(c.actor) && !detaching(c.actor) && ped_is_dead(c.actor, hasIsDead, hasPedDead);
                    });
                if (teammateDied) {
                    // Whole team is down: let the game run its normal WASTED flow. Leave the
                    // knock-out task first; P1 is killed a few frames later, outside it.
                    api->log("story_probe: whole team down, releasing P1 to the game");
                    const bool posedOnFoot = p1Down.posed &&
                        !(hasInVeh && A::IS_PED_IN_ANY_VEHICLE(player, false, false, false));
                    end_p1_down(tNow, false);
                    protect_p1(player, true);
                    if (posedOnFoot && hasClearTaskImm) A::CLEAR_PED_TASKS_IMMEDIATELY(player, false, false);
                    else if (hasClearTask) A::CLEAR_PED_TASKS(player, false, false);
                    teamWipeKillAtMs = tNow + 400;
                    set_status("Whole team is down");
                } else {
                    // Teammates were removed, not killed: nobody left to revive P1, so stand them up.
                    revive_protagonist(tNow, "(no teammates left)");
                }
            } else {
                if (p1Dead && hasResurrect) A::RESURRECT_PED(player);
                const int floor = p1_floor_health(player);
                if (tNow >= p1Down.nextRefreshMs || p1Dead || p1State == kPedDeathStateDowned || p1Health < floor) {
                    protect_p1(player, true);
                    if (p1Dead || p1State == kPedDeathStateDowned || p1Health < floor)
                        A::SET_ENTITY_HEALTH(player, floor, Ref{}, false, false);
                    p1Down.nextRefreshMs = tNow + 1000;
                }
                // Drop P1 to the ground for the whole time they are down (cleared again on revive).
                // On a bike, scooter or as a driver they get off first; riding with a teammate at
                // the wheel they stay seated so the car can carry them to safety.
                if (!p1Down.posed && tNow >= p1Down.nextPoseMs) {
                    const bool inVehicle = hasInVeh && A::IS_PED_IN_ANY_VEHICLE(player, false, false, false);
                    const Ref vehicle = inVehicle && hasGetVehUsing ? A::GET_VEHICLE_PED_IS_USING(player, false) : Ref{};
                    if (!inVehicle) {
                        A::TASK_KNOCKED_OUT(player, 10 * 60 * 1000, true);
                        p1Down.posed = true;
                    } else if (valid(vehicle) && hasGetSeat &&
                               is_ally_ped(A::GET_PED_IN_VEHICLE_SEAT(vehicle, kDriverSeat), player, clones, player)) {
                        p1Down.posed = true;
                    } else if (valid(vehicle) && hasLeaveVeh) {
                        // Plain exit first; if that is refused, the warp-out flag.
                        A::TASK_LEAVE_VEHICLE(player, vehicle, p1Down.leaveTries >= 2 ? 16 : 0, Ref{}, 0, 0);
                        ++p1Down.leaveTries;
                        p1Down.nextPoseMs = tNow + 1200;
                    } else {
                        p1Down.posed = true;
                    }
                }
                if (hasDisableControl) {
                    for (const char* input : {"INPUT_MOVE_LR", "INPUT_MOVE_UD", "INPUT_SPRINT", "INPUT_JUMP",
                            "INPUT_ENTER", "INPUT_ATTACK", "INPUT_AIM", "INPUT_ACCURATE_AIM", "INPUT_COVER",
                            "INPUT_RELOAD", "INPUT_DUCK", "INPUT_MELEE_ATTACK_LIGHT", "INPUT_MELEE_ATTACK_HEAVY",
                            "INPUT_MELEE_ATTACK_ALTERNATE", "INPUT_VEH_ACCELERATE", "INPUT_VEH_BRAKE",
                            "INPUT_VEH_EXIT", "INPUT_VEH_ATTACK"}) {
                        A::DISABLE_CONTROL_ACTION(0, joaat(input), true);
                    }
                }
            }
            p1Down.lastAlive = !ped_is_dead(player, hasIsDead, hasPedDead);
            p1Down.lastHealth = p1Down.lastAlive ? A::GET_ENTITY_HEALTH(player) : 0;
        } else {
            if (p1Down.active) end_p1_down(tNow, true);
            p1Down.lastAlive = false;
            p1Down.lastHealth = -1;
        }

        const bool playing = valid(player) && A::IS_PLAYER_PLAYING(A::GET_PLAYER_INDEX());
        auto step = RespawnRecovery::Step::Normal;
        if (!removals.empty() || !clones.empty() || !corpses.empty() || coopCam.selected) {
            const bool available = playing && (!hasScreenFade || A::IS_SCREEN_FADED_IN()) &&
                !ped_is_dead(player, hasIsDead, hasPedDead) &&
                (!hasBeingArrested || !A::IS_PED_BEING_ARRESTED(player));
            const bool pending = recovery.pending;
            step = recovery.update(available, available ? A::GET_ENTITY_COORDS(player, true) : Vec3{},
                                   !hasGameplayView || (available && A::IS_GAMEPLAY_CAM_RENDERING()), tNow);
            if (!pending && recovery.pending) {
                api->log("story_probe: waiting for gameplay after protagonist transition");
                coopCam.hasPose = false;
                protCombat = {};
            }
        } else {
            recovery = {};
        }
        const bool autoRespawnBring = step == RespawnRecovery::Step::Reunite && !clones.empty();
        if (!playing || step == RespawnRecovery::Step::Waiting) {
            hide_map_marks();
            // The world may be about to go: hold on to nothing. Requests start again afterwards.
            for (auto& swap : pendingSwaps) swap.sample.reset();
            for (auto& spawn : pendingSpawns) spawn.sample.reset();
            indicators = {};
            playerPose.update(false);
            passengerEntry.redirect(false);
            passengerEntry.take_request();
            passengerWatch = {};
            exclusiveDriver.release_all();
            prevProtPassengerAccel = false;
            p1ShuffleVeh = {};
            p1ShuffleUntilMs = 0;
            menu.SetOpen(false);
            publish_menu_open(false);
            appearanceRequest.reset();
            g_appearancePromptOpen.store(false);
            clear_appearance_key_events();
            cancel_all_swaps();
            inputBridge.SetRoute(coop_input::Route::Legacy);
            inputBridge.SetCameraRoute(coop_input::Route::Legacy);
            if (g_demoTarget) set_demo_target(0);
            boarding = {};
            if (coopCam.active) coopCam.disable();
            if (chasePublished) release_coop_view();
            chasePublished = false;
            chaseVehicle = {};
            chasePose.reset();
            previousChaseMs = 0;
            coopCam.pausedForVehicle = false;
            coopCam.pausedForPhone = false;
            phoneCameraPolicy = {};
            set_phone_overlay(false);
            coopCam.nextAttemptMs = 0;
            cloneHealthSamples = {};
            suppressCrimeUntil = 0;
            continue;
        }

        if (!g_keyboardRegistered) poll_hotkeys();

        if (hasSuppressCrime && friendlyFireEnabled && (!clones.empty() || tNow < suppressCrimeUntil)) {
            constexpr float kCloseCombatRadiusSq = 4.0f * 4.0f;
            constexpr std::uint64_t kCrimeGraceMs = 600;
            const auto position = A::GET_ENTITY_COORDS(player, true);
            const auto meleeTarget = hasMeleeTarget ? A::GET_MELEE_TARGET_FOR_PED(player) : Ref{};
            const bool inMelee = hasInMelee && A::IS_PED_IN_MELEE_COMBAT(player);
            auto previousHealth = cloneHealthSamples;
            cloneHealthSamples = {};
            for (const auto& clone : clones) {
                if (!valid(clone.actor) || !A::DOES_ENTITY_EXIST(clone.actor)) continue;
                const auto clonePos = A::GET_ENTITY_COORDS(clone.actor, true);
                const bool nearby = finite(position) && finite(clonePos) &&
                    dist_sq(position, clonePos) <= kCloseCombatRadiusSq;
                if (nearby && (same(meleeTarget, clone.actor) ||
                    (inMelee && hasPedInCombat && A::IS_PED_IN_COMBAT(player, clone.actor)))) {
                    suppressCrimeUntil = tNow + kCrimeGraceMs;
                }
                if (hasEntityHealth) {
                    const int health = A::GET_ENTITY_HEALTH(clone.actor);
                    const auto& previous = previousHealth[clone.slotId];
                    if (nearby && same(previous.actor, clone.actor) && health < previous.health)
                        suppressCrimeUntil = tNow + kCrimeGraceMs;
                    cloneHealthSamples[clone.slotId] = {clone.actor, health};
                }
            }
            if (tNow < suppressCrimeUntil) A::SUPPRESS_CRIME_THIS_FRAME(player, 0u, 0, 0, 0);
        } else {
            cloneHealthSamples = {};
            suppressCrimeUntil = 0;
        }

        // The game can leave a beaten clone "downed" (death state 4) instead of dead. Downed is
        // neither dead nor alive to the rest of this file, so the clone was never counted as
        // down: it kept going untouched (looked like god mode) and the team never wiped. Finish
        // it so the normal revive and WASTED rules apply.
        if (hasDeathState) {
            for (auto& c : clones) {
                if (!valid(c.actor) || detaching(c.actor) || !A::DOES_ENTITY_EXIST(c.actor)) continue;
                const std::uint32_t state = ped_death_state(c.actor);
                if (state != c.lastDeathState) {
                    char msg[96];
                    std::snprintf(msg, sizeof(msg), "story_probe: %s death state %u -> %u health=%d",
                                  coop_menu::slot_tag(c.slotId), c.lastDeathState, state,
                                  hasEntityHealth ? A::GET_ENTITY_HEALTH(c.actor) : -1);
                    api->log(msg);
                    c.lastDeathState = state;
                }
                // Wounded: instead of dying the game leaves a ped bleeding on the ground, with some health given
                // back. Standing them up again looked like a teleport; they have fallen, so they are down.
                if ((state == kPedDeathStateWounded || state == kPedDeathStateDowned) && !ped_is_dead(c.actor, hasIsDead, hasPedDead) && hasSetHealth)
                    A::SET_ENTITY_HEALTH(c.actor, 0, Ref{}, false, false);
            }
        }
        const std::size_t previousBodies = corpses.size();
        const bool hadLiveClones = !clones.empty();
        move_dead_clones(clones, corpses, tNow, hasIsDead, hasPedDead);
        for (std::size_t i = previousBodies; i < corpses.size(); ++i) {
            damageRules.Release(corpses[i].actor);
            exclusiveDriver.release_driver(corpses[i].actor);
            if (corpses[i].slotId < kMaxClones) reviveInPlace[corpses[i].slotId] = false;
            if (g_demoTarget == corpses[i].slotId + 1) set_demo_target(0);
            char msg[96];
            std::snprintf(msg, sizeof(msg), "%s died", coop_menu::slot_tag(corpses[i].slotId));
            set_status(msg);
            api->log(msg);
        }
        if (previousBodies != corpses.size()) {
            if (clones.empty()) damageRules.ApplyProtagonist({}, 0, friendlyFireEnabled);
            if (hadLiveClones && clones.empty()) {
                boarding = {};
                exclusiveDriver.release_all();
                pendingTeamWeaponSyncAtMs = 0;
                restore_solo(player, hasClearTask, playerPose, protCombat, passengerEntry, coopCam, indicators, reticles);
            }
            update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
        }

        XInputState padStates[4]{};
        bool padConnected[4]{false, false, false, false};
        const bool hostRouting = inputBridge.Read(hostInput);
        const bool testingEnabled = hostRouting || g_demoEnabled;
        if (hostRouting) {
            if (!inputPreferencesLoaded) {
                read_input_preferences(protagonistDevice, slotPreferences);
                inputPreferencesLoaded = true;
                api->log("story_probe: shared LARP input ready");
            }
            for (std::size_t slot = 0; slot < kControllerSlots.size(); ++slot) {
                padConnected[slot] = (hostInput.connected & (1u << slot)) != 0;
                padStates[slot].Gamepad = host_gamepad(hostInput.pads[slot]);
            }
            for (auto& pad : winmmPads) pad = {};
        } else {
            for (std::uint32_t s = 0; s < 4; ++s) padConnected[s] = xinput.poll(s, padStates[s]);
            if (tNow - lastWinMmScanMs >= 2000) {
                lastWinMmScanMs = tNow;
                winmm.scan(winmmPads);
            } else {
                winmm.poll_all(winmmPads);
            }
        }
        const auto reserved_for_clone = [&](InputDevice device) {
            return std::any_of(slotPreferences.begin(), slotPreferences.end(), [&](const auto& slot) {
                return !slot.autoAssignDevice && slot.device == device;
            });
        };
        const auto resolve_protagonist = [&] {
            if (hostRouting) {
                if (protagonistDevice != InputDevice::None) return protagonistDevice;
                if (retainedProtagonistDevice != InputDevice::None) {
                    if (!reserved_for_clone(retainedProtagonistDevice) &&
                        is_device_available(retainedProtagonistDevice, padConnected, winmmPads)) {
                        return retainedProtagonistDevice;
                    }
                    retainedProtagonistDevice = InputDevice::None;
                }
                for (const auto device : kControllerSlots) {
                    if (!reserved_for_clone(device) && is_device_available(device, padConnected, winmmPads)) return device;
                }
                return reserved_for_clone(InputDevice::Keyboard) ? InputDevice::None : InputDevice::Keyboard;
            }
            for (const auto device : {InputDevice::Pad0, InputDevice::Joy0, InputDevice::Pad1,
                                      InputDevice::Pad2, InputDevice::Pad3}) {
                if (is_device_available(device, padConnected, winmmPads)) return device;
            }
            return InputDevice::None;
        };
        auto primaryPad = resolve_protagonist();
        const auto has_main_device = [&] {
            return primaryPad != InputDevice::None && (primaryPad != InputDevice::Keyboard || hostRouting) &&
                is_device_available(primaryPad, padConnected, winmmPads);
        };
        if (!legacyDemo) {
            bool changed = false;
            for (auto& clone : clones) {
                if (clone.device == primaryPad || !is_device_available(clone.device, padConnected, winmmPads)) {
                    changed |= clone.device != InputDevice::None;
                    clone.device = InputDevice::None;
                }
            }
            for (auto& clone : clones) {
                if (clone.device != InputDevice::None) continue;
                const auto& preference = slotPreferences[clone.slotId];
                if (preference.autoAssignDevice) {
                    clone.device = pick_default_device(clones, padConnected, winmmPads, primaryPad, slotPreferences);
                } else if (preference.device != primaryPad && is_device_available(preference.device, padConnected, winmmPads) &&
                           !device_in_use(clones, preference.device)) {
                    clone.device = preference.device;
                }
                changed |= clone.device != InputDevice::None;
            }
            if (changed) update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
        }

        const auto can_assign = [&](std::size_t slot, InputDevice device) {
            return can_assign_device(slot, device, clones, slotPreferences, padConnected, winmmPads, primaryPad);
        };
        const auto assign_device = [&](std::size_t slot, InputDevice device, bool automatic) {
            if (!set_clone_preference(slotPreferences, slot, {device, automatic}, protagonistDevice, hostRouting)) {
                set_status("The device assignment could not be saved");
            }
            const auto actor = find_active_clone(clones, slot);
            if (actor == clones.end()) return;
            actor->device = device;
            actor->lastTaskHdgRad = -10.0f;
            if (device != InputDevice::None) {
                const auto id = static_cast<int>(device);
                prevJump[id] = prevVehToggle[id] = prevWeaponCycle[id] = true;
            }
        };
        const auto free_device = [&](std::size_t slot) {
            if (!slotPreferences[slot].autoAssignDevice) {
                const auto freedDevice = slotPreferences[slot].device;
                if (!set_clone_preference(slotPreferences, slot, {}, protagonistDevice, inputPreferencesLoaded)) {
                    api->log("story_probe: could not save the freed clone device");
                }
                // Releasing an earlier controller must not reroute an active protagonist.
                if (hostRouting && protagonistDevice == InputDevice::None &&
                    primaryPad != InputDevice::None && freedDevice != primaryPad &&
                    resolve_protagonist() == freedDevice) {
                    retainedProtagonistDevice = primaryPad;
                }
            }
        };
        const auto detach = [&](const CloneSlot& c) {
            damageRules.Release(c.actor);
            exclusiveDriver.release_driver(c.actor);
            if (same(protCombat.aimLock, c.actor)) protCombat.aimLock = {};
            for (auto& ally : clones) {
                if (same(ally.lastAimLock, c.actor)) ally.lastAimLock = {};
            }
            if (appearanceRequest && same(appearanceRequest->recipient, c.actor)) appearanceRequest.reset();
            cancel_slot_swap(c.slotId);
            if (same(boarding.driver, c.actor)) boarding = {};
            indicators = {};
            reticles.clear();
            loggedPlayers = -1;
        };
        const auto erase_clone = [&](std::vector<CloneSlot>& slots, auto selected) {
            const bool hadClones = !clones.empty();
            if (g_demoTarget == selected->slotId + 1) set_demo_target(0);
            detach(*selected);
            const auto next = slots.erase(selected);
            if (hadClones && clones.empty()) {
                damageRules.ApplyProtagonist({}, 0, friendlyFireEnabled);
                pendingTeamWeaponSyncAtMs = 0;
                boarding = {};
                exclusiveDriver.release_all();
                restore_solo(player, hasClearTask, playerPose, protCombat, passengerEntry, coopCam, indicators, reticles);
            }
            update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
            return next;
        };

        const auto process_removal = [&](auto it) {
            return advance_cleanup(it, player, cleanupSupport, tNow, free_device, request_create);
        };
        for (auto it = removals.begin(); it != removals.end();) it = process_removal(it);
        prune_missing_clones(player, clones, corpses, pendingSpawns, erase_clone, free_device);
        if (g_demoTarget && (!has_main_device() ||
            find_active_clone(clones, g_demoTarget - 1) == clones.end())) {
            set_demo_target(0);
            update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
        }

        const auto begin_cleanup = [&](const CloneSlot& c, Cleanup action) {
            removals.emplace_back(c, action, tNow);
            log_removal(removals.back(), "start", tNow);
        };
        const auto replace_actor = [&](CloneSlot& current, CloneSlot replacement) {
            begin_cleanup(current, Cleanup::Replace);
            detach(current);
            current = std::move(replacement);
            process_removal(std::prev(removals.end()));
        };
        const auto request_remove = [&](std::size_t slotId, Cleanup action = Cleanup::Remove) {
            const auto pending = find_active_clone(removals, slotId);
            if (pending != removals.end()) {
                if (pending->removalFailed) {
                    pending->start(tNow);
                    log_removal(*pending, "retry", tNow);
                    process_removal(pending);
                }
                return;
            }
            auto* slots = &clones;
            auto selected = find_active_clone(*slots, slotId);
            if (selected == slots->end()) {
                slots = &corpses;
                selected = find_active_clone(*slots, slotId);
            }
            if (selected == slots->end()) return;
            begin_cleanup(*selected, action);
            erase_clone(*slots, selected);
            process_removal(std::prev(removals.end()));
            if (cleaning(slotId)) set_status("Removing player...");
        };

        // A player who comes back somewhere else is not wanted any more, and neither is the team if it was only them.
        const auto start_over = [&](std::size_t slotId) {
            static const bool canClear = has("CLEAR_PLAYER_WANTED_LEVEL");
            if (!cloneCrimes.forget(slotId) || !canClear || A::GET_PLAYER_WANTED_LEVEL(player) <= 0) return;
            A::CLEAR_PLAYER_WANTED_LEVEL(player);
            api->log((std::string("story_probe: ") + coop_menu::slot_tag(slotId) + " starts over, the police give up").c_str());
        };
        const auto revive_clone = [&](std::size_t slotId, bool automatic, bool inPlace = false) {
            const auto selected = find_active_clone(corpses, slotId);
            if (selected == corpses.end() || detaching(selected->actor) ||
                !A::DOES_ENTITY_EXIST(selected->actor)) return;
            if (tNow < recovery.reviveAt || ped_is_dead(player, hasIsDead, hasPedDead) ||
                (hasBeingArrested && A::IS_PED_BEING_ARRESTED(player) != 0) ||
                (hasScreenFade && !A::IS_SCREEN_FADED_IN())) {
                if (!automatic) set_status("Wait until the protagonist recovers to revive a player");
                return;
            }
            auto& c = *selected;
            if (ped_is_dead(c.actor, hasIsDead, hasPedDead)) {
                if (tNow < c.nextReviveAttemptMs) return;
                if (tNow < nextReviveMs) {
                    if (!automatic && !inPlace) reviveQueued[slotId] = true;
                    return;
                }
                nextReviveMs = tNow + kReviveGapMs;
                reviveQueued[slotId] = false;
                c.nextReviveAttemptMs = tNow + 1000;
                c.resurrectedMs = tNow;
                api->log((std::string("story_probe: bringing back ") + coop_menu::slot_tag(slotId)).c_str());
                if (hasResurrect) A::RESURRECT_PED(c.actor);
                else if (hasRevive) A::REVIVE_INJURED_PED(c.actor);
                if (hasSetHealth) A::SET_ENTITY_HEALTH(c.actor, 200, Ref{}, false, false);
                if (ped_is_dead(c.actor, hasIsDead, hasPedDead)) {
                    if (!automatic) set_status("Waiting for the game to revive the player");
                }
                return;   // the rest follows in a later tick, once the game has them back
            }
            if (c.resurrectedMs && tNow - c.resurrectedMs < kReviveFinishMs) return;
            c.resurrectedMs = 0;
            if (!inPlace) start_over(slotId);   // helped up on the spot they are still wanted
            api->log((std::string("story_probe: getting ") + coop_menu::slot_tag(slotId) + " up").c_str());
            if (hasClearTask) A::CLEAR_PED_TASKS(c.actor, false, false);
            if (!inPlace) {
                const Vec3 respawnPos = spot_near_player(player, hasForward, static_cast<int>(slotId));
                if (finite(respawnPos)) teleport_ped_safe(c.actor, respawnPos);
            }
            lock_clone_ai(c.actor, player, c.usesNpcAppearance);
            c.deadSinceMs = 0;
            c.pendingShot = {};
            c.clipWeapon = 0;
            c.reloadUntilMs = 0;
            c.nextReviveAttemptMs = 0;
            c.reviveGraceUntilMs = tNow + 1000;
            c.device = InputDevice::None;
            c.wasMoving = false;
            c.wasInVeh = false;
            c.wasAiming = false;
            c.underCloseAttack = false;
            c.lastAimLock = {};
            c.lastTaskHdgRad = -10.0f;
            c.leavePendingUntilMs = 0;
            c.lastDriveAction = -1;
            c.assignedVeh = {};
            c.assignedVehUntilMs = 0;
            c.meleeUntilMs = 0;
            c.crouched = false;
            clear_clone_veh_target(c);
            // Dying drops the clone's guns on the ground; give the loadout back.
            rearm_if_empty(c, tNow);
            const bool hadClones = !clones.empty();
            reviveInPlace[slotId] = false;
            clones.push_back(std::move(c));
            corpses.erase(selected);
            coopCam.update_clone_session(hadClones, true);
            update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
            char msg[96];
            std::snprintf(msg, sizeof(msg), "%s revived %s", coop_menu::slot_tag(slotId),
                          inPlace ? "by a teammate" : automatic ? "automatically" : "manually");
            api->log(msg);
            set_status(msg);
        };
        for (std::size_t slot = 0; slot < kMaxClones && !corpses.empty(); ++slot) {
            const auto corpse = find_active_clone(corpses, slot);
            if (corpse == corpses.end()) continue;
            const bool finishing = corpse->nextReviveAttemptMs && !ped_is_dead(corpse->actor, hasIsDead, hasPedDead);
            if (finishing || auto_revive_due(*corpse, autoReviveClones, tNow)) {
                revive_clone(slot, autoReviveClones, reviveInPlace[slot]);
            } else if (reviveQueued[slot] && tNow >= nextReviveMs) {
                reviveQueued[slot] = false;
                revive_clone(slot, false);
            }
        }
        if (corpses.empty()) reviveQueued = {};
        if (!p1Down.active) reviveP1Queued = false;
        else if (reviveP1Queued) revive_protagonist(tNow, "manually");

        // Two people helping get somebody up almost twice as fast, three faster still.
        const std::uint64_t extrasStep = lastExtrasMs && tNow > lastExtrasMs ? std::min<std::uint64_t>(tNow - lastExtrasMs, 100) : 0;
        lastExtrasMs = tNow;
        const auto helpBonus = [&](int helpers) { return extrasStep * static_cast<std::uint64_t>(std::min(helpers, 3) - 1) * 3 / 4; };

        // Downed P1: a living teammate standing next to P1 for a few seconds revives them,
        // and Auto revive brings P1 back after the same delay as P2-P4.
        if (p1Down.active && valid(player)) {
            const Vec3 p1Pos = A::GET_ENTITY_COORDS(player, true);
            bool assisted = false;
            int helpers = 0;
            std::size_t helper = 0;
            for (const auto& c : clones) {
                if (!valid(c.actor) || detaching(c.actor) || ped_is_dead(c.actor, hasIsDead, hasPedDead)) continue;
                if (reviveNeedsCrouch && !c.crouched) continue;
                const Vec3 pos = A::GET_ENTITY_COORDS(c.actor, true);
                if (finite(p1Pos) && finite(pos) && dist_sq(p1Pos, pos) <= kP1AssistRadius * kP1AssistRadius) {
                    if (!helpers++) helper = c.slotId + 1;
                    assisted = true;
                }
            }
            if (!assisted) {
                p1Down.assistStartMs = 0;
            } else if (!p1Down.assistStartMs) {
                p1Down.assistStartMs = tNow;
                set_status("Reviving P1...");
            } else if (helpers > 1) {
                p1Down.assistStartMs -= helpBonus(helpers);
            }
            if (assisted && tNow >= p1Down.assistStartMs + kP1AssistReviveMs) {
                revive_protagonist(tNow, "by a teammate");
                if (!p1Down.active) g_score.revive(helper, tNow);
            } else if (autoReviveClones && tNow >= p1Down.sinceMs + kAutoReviveDelayMs) {
                revive_protagonist(tNow, "automatically");
            }
        }

        // Downed P2-P4: any player still standing next to the body for a few seconds gets
        // them up where they fell (no teleport). Works in Manual and Auto revive modes.
        for (std::size_t slot = 0; slot < kMaxClones; ++slot) {
            const auto corpse = find_active_clone(corpses, slot);
            if (corpse == corpses.end() || detaching(corpse->actor) || !A::DOES_ENTITY_EXIST(corpse->actor)) {
                corpseAssistStartMs[slot] = 0;
                continue;
            }
            const Vec3 body = A::GET_ENTITY_COORDS(corpse->actor, true);
            bool helped = false;
            const auto near_body = [&](Ref actor) {
                if (!valid(actor) || ped_is_dead(actor, hasIsDead, hasPedDead)) return false;
                const Vec3 pos = A::GET_ENTITY_COORDS(actor, true);
                return finite(body) && finite(pos) && dist_sq(body, pos) <= kP1AssistRadius * kP1AssistRadius;
            };
            int helpers = 0;
            std::size_t helper = 0;
            if (!p1Down.active && (!reviveNeedsCrouch || p1_crouching()) && near_body(player)) helpers = 1;
            for (const auto& c : clones) {
                if (!detaching(c.actor) && (!reviveNeedsCrouch || c.crouched) && near_body(c.actor) && !helpers++) helper = c.slotId + 1;
            }
            helped = helpers > 0;
            if (helpers > 1 && corpseAssistStartMs[slot]) corpseAssistStartMs[slot] -= helpBonus(helpers);
            if (!helped) {
                corpseAssistStartMs[slot] = 0;
            } else if (!corpseAssistStartMs[slot]) {
                corpseAssistStartMs[slot] = tNow;
            } else if (tNow >= corpseAssistStartMs[slot] + kP1AssistReviveMs && tNow >= nextReviveMs) {
                corpseAssistStartMs[slot] = 0;
                reviveInPlace[slot] = true;
                g_score.revive(helper, tNow);
                revive_clone(slot, false, true);
            }
        }

        // Kills, downs, the last player's second wind and the end of a fight.
        {
            std::array<bool, kMaxClones + 1> down{}, up{};
            down[0] = p1Down.active;
            up[0] = !p1Down.active && valid(player) && !ped_is_dead(player, hasIsDead, hasPedDead);
            for (const auto& c : corpses) if (c.slotId < kMaxClones && !detaching(c.actor)) down[c.slotId + 1] = true;
            for (const auto& c : clones) if (c.slotId < kMaxClones && !detaching(c.actor)) up[c.slotId + 1] = true;
            for (std::size_t i = 0; i < down.size(); ++i) {
                if (down[i] && !wasDown[i]) g_score.down(i, tNow);
                if (down[i]) g_pings.pings[i] = {};
            }
            wasDown = down;
            const auto downCount = std::count(down.begin(), down.end(), true);
            secondWind.update(downCount > 0 && std::count(up.begin(), up.end(), true) == 1);
            g_score.settle(tNow, [&](Ref ped) {
                if (!A::DOES_ENTITY_EXIST(ped)) return 2;
                if (is_ally_ped(ped, player, clones) || is_ally_ped(ped, player, corpses)) return 2;
                return (hasIsDead && A::IS_ENTITY_DEAD(ped)) || g_sense.downed(ped) ? 1 : 0;
            }, [&](std::size_t who, bool threat) {
                if (!secondWind.kill(up[who], threat) || windPending >= 0) return;
                // P1 first: without P1 the others cannot be brought back.
                for (std::size_t i = 0; i < down.size() && windPending < 0; ++i) if (down[i]) windPending = static_cast<int>(i);
                windUntilMs = tNow + 10000;
                windShownMs = tNow;
                char line[96];
                std::snprintf(line, sizeof(line), "story_probe: second wind by %s gets %s up", coop_menu::kPlayerTags[who],
                              windPending >= 0 ? coop_menu::kPlayerTags[static_cast<std::size_t>(windPending)] : "nobody");
                api->log(line);
            });
            if (windPending >= 0) {
                if (!down[static_cast<std::size_t>(windPending)] || tNow >= windUntilMs) windPending = -1;
                else if (windPending == 0) revive_protagonist(tNow, "by a second wind");
                else revive_clone(static_cast<std::size_t>(windPending - 1), true);
            }
            g_score.finish_fight(tNow, g_sense.wanted <= 0 && downCount == 0);
            unsigned present = 0;
            for (std::size_t i = 0; i < down.size(); ++i) present |= down[i] || up[i] ? 1u << i : 0u;
            const auto was = challenge.phase;
            if (challenge.update(g_score.foes, present, !onMission, tNow)) challengeReward = true;
            if (challenge.phase != was && challenge.phase != TeamChallenge::Idle)
                api->log((std::string("story_probe: team challenge ") + (challenge.phase == TeamChallenge::Running ? "starts: " :
                    challenge.phase == TeamChallenge::Won ? "done: " : "failed: ") + challenge.text(tNow)).c_str());
        }

        // Switch a player to a story character (menu, or the saved choice when the player is created).
        const auto request_character = [&](std::size_t slot, std::uint32_t hash) -> bool {
            const auto actor = find_active_clone(clones, slot);
            if (actor == clones.end() || cleaning(slot)) return false;
            if (hasInVeh && A::IS_PED_IN_ANY_VEHICLE(actor->actor, false, false, true)) {
                set_status("Leave the vehicle before changing character");
                return false;
            }
            const Vec3 pos = A::GET_ENTITY_COORDS(actor->actor, true);
            if (!finite(pos)) return false;
            const std::uint64_t protModel = trainer::ModelOf(player);
            if (hash == 0u && !valid(actor->persChar) && !actor->usesNpcAppearance &&
                actor->customModelKey == 0) {
                set_status("Already using default character");
                return false;
            }
            const auto* skinDef = find_story_skin_def(hash);
            const std::string chosenName = hash == 0u
                ? std::string(default_character_name_for_model(protModel))
                : (skinDef ? std::string(skinDef->name) : std::string("Story Character"));
            const Ref pc = (hash != 0u && hasPersChar) ? resolve_perschar(hash) : Ref{};
            Ref existing{};
            bool persCharBusy = false;
            if (valid(pc)) {
                existing = A::_GET_PERSCHAR_PED_INDEX(pc);
                if (!dispatched()) {
                    persCharBusy = true;
                    existing = {};
                } else if (valid(existing) && A::DOES_ENTITY_EXIST(existing)) {
                    persCharBusy = same(existing, player) || is_already_tracked(existing);
                } else {
                    existing = {};
                }
            }
            const std::uint64_t validModelKey = hash == 0u ? protModel : resolve_story_model_key(hash);
            const auto plan = plan_character_swap(hash, protModel, hasPersChar, hasDespawnPers,
                                                  pc, persCharBusy, validModelKey);
            if (!plan) {
                char errLog[160];
                std::snprintf(errLog, sizeof(errLog),
                              "story_probe: %s character swap unavailable name=%s hash=0x%08X pc=%d busy=%d model=0x%llX",
                              coop_menu::slot_tag(slot), chosenName.c_str(), hash,
                              int(valid(pc)), int(persCharBusy),
                              static_cast<unsigned long long>(validModelKey));
                api->log(errLog);
                set_status(persCharBusy ? "Character already in use" : "Character unavailable at this story point");
                return false;
            }

            if (const auto waiting = find_pending_swap(slot); waiting != pendingSwaps.end() && waiting->persCharHash == hash) {
                set_status(("Still switching to " + chosenName).c_str());
                return true;
            }
            cancel_slot_swap(slot);
            if (plan->mode == CharacterSwapMode::PersChar && valid(existing) &&
                A::DOES_ENTITY_EXIST(existing) && !same(existing, player) && !is_already_tracked(existing)) {
                CloneSlot replacement{};
                replacement.actor = existing;
                replacement.slotId = actor->slotId;
                replacement.persChar = pc;
                replacement.characterName = chosenName;
                replacement.usesNpcAppearance = false;
                replacement.device = actor->device;
                replacement.extraWeapons = actor->extraWeapons;
                replacement.lastEquippedWeapon = actor->lastEquippedWeapon;
                replacement.weaponIdx = actor->weaponIdx;
                lock_clone_ai(existing, player, true);
                clear_npc_behavior(existing);
                teleport_ped_safe(existing, pos);
                if (hasStand) A::TASK_STAND_STILL(existing, -1);
                arm_clone(replacement, hasGiveWpnCol);
                replace_actor(*actor, std::move(replacement));
                char msg[160];
                std::snprintf(msg, sizeof(msg), "story_probe: %s is now %s (perschar immediate)",
                              coop_menu::slot_tag(slot), chosenName.c_str());
                api->log(msg);
                set_status((std::string(coop_menu::slot_tag(slot)) + " is now " + chosenName).c_str());
                return true;
            }

            PendingCharacterSwap swap{};
            swap.slotId = slot;
            swap.recipient = actor->actor;
            swap.persCharHash = hash;
            swap.persChar = plan->persChar;
            swap.modelKey = plan->modelKey;
            swap.fallbackModelKey = plan->fallbackModelKey;
            swap.name = chosenName;
            swap.mode = plan->mode;
            swap.startedAtMs = tNow;
            swap.deadlineMs = tNow + kPersCharSpawnTimeoutMs;
            swap.spawnPos = pos;
            swap.hasSpawnPos = true;

            char reqLog[200];
            std::snprintf(reqLog, sizeof(reqLog),
                          "story_probe: %s character swap requested name=%s hash=0x%08X mode=%s model=0x%llX fallback=0x%llX",
                          coop_menu::slot_tag(slot), chosenName.c_str(), hash,
                          plan->mode == CharacterSwapMode::PersChar ? "perschar" : "model",
                          static_cast<unsigned long long>(plan->modelKey),
                          static_cast<unsigned long long>(plan->fallbackModelKey));
            api->log(reqLog);

            if (swap.mode == CharacterSwapMode::PersChar) {
                A::_FORCE_SPAWN_PERSCHAR(swap.persChar);
                swap.persCharForced = dispatched();
                if (swap.fallbackModelKey != 0) warm_model(swap.fallbackModelKey);
            } else {
                warm_model(swap.modelKey);
            }
            pendingSwaps.push_back(std::move(swap));
            set_status(("Switching " + std::string(coop_menu::slot_tag(slot)) + " to " + chosenName + "...").c_str());
            return true;
        };
        for (std::size_t slot = 0; slot < kMaxClones; ++slot) {
            auto& restore = characterRestore[slot];
            if (!restore.hash || tNow < restore.atMs) continue;
            if (request_character(slot, restore.hash) || ++restore.tries >= 4) {
                restore = {};
            } else {
                restore.atMs = tNow + 2500;
            }
        }
        const GamepadMenuEvents padMenuEv = padMenu.poll(padStates, padConnected, winmmPads, tNow, true, menuShortcut);
        const bool toggleMenu = g_reqToggleMenu.exchange(false) || padMenuEv.toggleMenu;
        if (toggleMenu) {
            appearanceRequest.reset();
            g_appearancePromptOpen.store(false);
            clear_appearance_key_events();
        }
        bool appearanceOpenedThisTick = false;
        const bool wantsMenu = toggleMenu || menu.IsOpen();
        if (wantsMenu && (!menuAvailable || !menu_can_draw(menu, hasOverlayStatus))) {
            set_status("Co-op menu requires the ScriptHook overlay");
            api->log("story_probe: overlay unavailable, ignoring menu input");
            if (g_demoTarget) set_demo_target(0);
        } else if (wantsMenu) {
            const auto device_label = [&](InputDevice device) -> std::string {
                if (device == InputDevice::None) return "Unassigned";
                if (device == InputDevice::Keyboard) return "Keyboard";
                if (hostRouting) {
                    const auto slot = std::find(kControllerSlots.begin(), kControllerSlots.end(), device);
                    if (slot != kControllerSlots.end()) {
                        return "Controller " + std::to_string(slot - kControllerSlots.begin() + 1);
                    }
                }
                const int id = static_cast<int>(device);
                const int number = device == InputDevice::Pad0 ? 1 :
                    (device >= InputDevice::Joy0 && device <= InputDevice::Joy3)
                    ? id - static_cast<int>(InputDevice::Joy0) + 1 : id;
                char label[48];
                std::snprintf(label, sizeof(label), "Controller %d (%s)", number, device_name(device, winmmPads));
                return label;
            };
            const auto build_view = [&] {
                coop_menu::View view{};
                view.protagonist = hostRouting ? device_label(primaryPad) :
                    primaryPad == InputDevice::None ? "LARP input" : device_label(primaryPad);
                if (hostRouting) {
                    if (protagonistDevice == InputDevice::None) view.protagonist = "Auto - " + view.protagonist;
                    else if (!is_device_available(primaryPad, padConnected, winmmPads)) view.protagonist += " - disconnected";
                    view.protagonistDevices.push_back({static_cast<int>(InputDevice::None), "Automatic", true});
                    for (const auto device : {InputDevice::Keyboard, InputDevice::Pad0,
                                              InputDevice::Pad1, InputDevice::Pad2, InputDevice::Pad3}) {
                        if (!is_device_available(device, padConnected, winmmPads)) continue;
                        const bool reserved = reserved_for_clone(device);
                        view.protagonistDevices.push_back({static_cast<int>(device),
                            device_label(device) + (reserved ? " - assigned to a clone" : ""), !reserved});
                    }
                }
                view.hasClones = !clones.empty();
                view.cameraAvailable = coopCam.supported;
                view.cameraSelected = coopCam.selected;
                view.cameraShared = cameraSharedControl;
                view.passengerLockOn = passengerLockOn;
                view.phoneCameraMode = phoneCameraMode;
                view.menuShortcut = menuShortcut;
                view.borrowingEnabled = borrowingEnabled;
                view.aimAvailable = hasAimedEntity;
                view.clonePickupsEnabled = clonePickupsEnabled;
                view.sharePickupsEnabled = sharePickupsEnabled;
                view.healthBars = healthBars;
                view.ammoDisplay = ammoDisplay;
                view.targetDot = targetDot;
                view.controlHints = controlHints;
                view.weaponText = weaponText;
                view.teamPings = g_pings.enabled;
                view.secondWind = secondWind.enabled;
                view.callouts = callouts;
                view.challenges = challenge.enabled;
                view.teamHeal = teamHeal.enabled;
                for (std::size_t i = 0; i < view.stats.size() && menu.IsOpen(); ++i) {
                    const auto& t = g_score.total[i];
                    const bool there = i == 0 || find_active_clone(clones, i - 1) != clones.end() ||
                        find_active_clone(corpses, i - 1) != corpses.end();
                    view.stats[i] = !there && !t.kills && !t.downs && !t.revives && !t.assists ? std::string() :
                        std::string(coop_menu::kPlayerTags[i]) + ": " + std::to_string(t.kills) + " kills (" + std::to_string(t.heads) +
                        " head), " + std::to_string(t.assists) + " assists, " + std::to_string(t.downs) + " downs, " + std::to_string(t.revives) + " revives";
                }
                view.aimAssist = static_cast<int>(g_aimAssist);
                view.assistPower = g_assistPower;
                view.infiniteAmmo = infiniteAmmo;
                view.friendlyFireEnabled = friendlyFireEnabled;
                view.autoReviveClones = autoReviveClones;
                view.protagonistDowned = p1Down.active;
                view.testingEnabled = testingEnabled;
                view.testingAvailable = view.testingEnabled && has_main_device() && view.hasClones;
                view.testingTargetIndex = g_demoTarget;
                view.testingTarget = coop_menu::kPlayerTags.at(g_demoTarget);
                static std::vector<coop_menu::CharacterChoice> cachedStorySkins;
                static std::uint64_t cachedStorySkinsMs = 0;
                if (cachedStorySkins.empty() || tNow - cachedStorySkinsMs >= 10000) {
                    cachedStorySkinsMs = tNow;
                    cachedStorySkins.clear();
                    cachedStorySkins.push_back({0u, "Default (Match P1)"});
                    for (const auto& def : kStorySkins) {
                        bool available = resolve_story_model_key(def.hash) != 0;
                        if (!available && hasPersChar) {
                            const Ref pc = resolve_perschar(def.hash);
                            if (valid(pc)) {
                                const Ref existingPed = A::_GET_PERSCHAR_PED_INDEX(pc);
                                available = !valid(existingPed) || !same(existingPed, player);
                            }
                        }
                        if (available) {
                            cachedStorySkins.push_back({def.hash, def.name});
                        }
                    }
                }
                for (std::size_t slot = 0; slot < view.clones.size(); ++slot) {
                    auto& row = view.clones[slot];
                    const auto actor = find_active_clone(clones, slot);
                    const auto corpse = find_active_clone(corpses, slot);
                    const auto pending = find_active_clone(removals, slot);
                    if (pending != removals.end()) {
                        row.state = coop_menu::SlotState::Removing;
                        row.removalFailed = pending->removalFailed;
                        row.retiringAppearance = pending->action == Cleanup::Replace;
                    } else if (actor != clones.end()) {
                        row.state = coop_menu::SlotState::Active;
                    } else if (corpse != corpses.end()) {
                        row.state = coop_menu::SlotState::Dead;
                    } else if (auto spawn = find_pending_clone(slot); spawn != pendingSpawns.end()) {
                        row.state = spawn->state();
                    } else if (spawnFailed[slot]) {
                        row.state = coop_menu::SlotState::Failed;
                    }
                    if (row.state == coop_menu::SlotState::Active) {
                        row.weapon = weapon_label(clone_effective_weapon(*actor, hasGetCurWpn, hasHeldWpn), hasWpnGroup);
                        row.weapons = build_clone_weapon_choices(*actor, player, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn);
                        row.character = find_pending_swap(slot) != pendingSwaps.end()
                            ? "Swapping..."
                            : (actor->usesNpcAppearance ? "NPC" : actor->characterName);
                        row.characters = cachedStorySkins;
                    }
                    const auto& preference = slotPreferences[slot];
                    if (preference.autoAssignDevice) {
                        row.assignment = actor != clones.end() ? device_label(actor->device) : "Automatic";
                    } else {
                        row.assignment = device_label(preference.device);
                        if (!is_device_available(preference.device, padConnected, winmmPads)) row.assignment += " - disconnected";
                    }
                    row.devices.push_back({-1, "Automatic", true});
                    for (const auto device : {InputDevice::Keyboard, InputDevice::Pad0, InputDevice::Pad1,
                        InputDevice::Pad2, InputDevice::Pad3, InputDevice::Joy0, InputDevice::Joy1,
                        InputDevice::Joy2, InputDevice::Joy3}) {
                        if (!is_device_available(device, padConnected, winmmPads)) continue;
                        const bool available = can_assign(slot, device);
                        auto label = device_label(device);
                        if (!available) label += device == primaryPad ? " - P1" : " - in use";
                        row.devices.push_back({static_cast<int>(device), std::move(label), available});
                    }
                    row.devices.push_back({static_cast<int>(InputDevice::None), "Unassigned", true});
                }
                return view;
            };
            const auto apply_menu_action = [&](shvi::ui::Action action) {
                const auto command = menu.Handle(action);
                if (!command) return;
                switch (command->operation) {
                    case coop_menu::Operation::Create:
                        if (request_create(command->slot)) set_status((std::string("Creating ") + coop_menu::slot_tag(command->slot) + "...").c_str());
                        break;
                    case coop_menu::Operation::RetryCleanup:
                        if (cleaning(command->slot)) request_remove(command->slot);
                        break;
                    case coop_menu::Operation::Remove:
                        if (!cleaning(command->slot)) request_remove(command->slot);
                        break;
                    case coop_menu::Operation::Revive:
                        revive_clone(command->slot, false);
                        break;
                    case coop_menu::Operation::ReviveProtagonist:
                        reviveP1Queued = p1Down.active;
                        revive_protagonist(tNow, "manually");
                        break;
                    case coop_menu::Operation::Assign: {
                        if (cleaning(command->slot)) break;
                        const bool automatic = command->device == -1;
                        const auto device = automatic ? InputDevice::None : static_cast<InputDevice>(command->device);
                        if (!can_assign(command->slot, device)) break;
                        assign_device(command->slot, device, automatic);
                        menu.Handle(shvi::ui::Action::Back);
                        break;
                    }
                    case coop_menu::Operation::AssignProtagonist: {
                        const auto device = static_cast<InputDevice>(command->device);
                        if (!hostRouting || (device != InputDevice::None &&
                            (reserved_for_clone(device) || !is_device_available(device, padConnected, winmmPads)))) break;
                        protagonistDevice = device;
                        if (!save_input_preferences(protagonistDevice, slotPreferences)) {
                            set_status("The device assignment could not be saved");
                        }
                        if (g_demoTarget) set_demo_target(0);
                        retainedProtagonistDevice = InputDevice::None;
                        primaryPad = resolve_protagonist();
                        for (auto& actor : clones) {
                            if (actor.device != primaryPad) continue;
                            actor.device = InputDevice::None;
                            actor.lastTaskHdgRad = -10.0f;
                        }
                        menu.Handle(shvi::ui::Action::Back);
                        break;
                    }
                    case coop_menu::Operation::Reunite:
                        g_reqBring.store(true);
                        break;
                    case coop_menu::Operation::Camera:
                        g_reqToggleCam.store(true);
                        break;
                    case coop_menu::Operation::ToggleControlHints:
                        controlHints = !controlHints;
                        save_coop_setting(coopIni, "control_hints", controlHints ? "on" : "off");
                        set_status(controlHints ? "Control hints: on" : "Control hints: off");
                        break;
                    case coop_menu::Operation::CycleAimAssist:
                        g_aimAssist = static_cast<AimAssist>((static_cast<int>(g_aimAssist) + 1) % 3);
                        save_coop_setting(coopIni, "aim_assist", g_aimAssist == AimAssist::Firing ? "firing" :
                                          g_aimAssist == AimAssist::Always ? "always" : "off");
                        set_status(g_aimAssist == AimAssist::Firing ? "Free aim assist: only while shooting" :
                                   g_aimAssist == AimAssist::Always ? "Free aim assist: always" : "Free aim assist: off");
                        break;
                    case coop_menu::Operation::CycleAssistPower:
                        g_assistPower = (g_assistPower + 1) % 3;
                        save_coop_setting(coopIni, "aim_assist_strength", g_assistPower == 0 ? "normal" : (g_assistPower == 1 ? "strong" : "max"));
                        set_status(g_assistPower == 0 ? "Aim assist strength: normal" : (g_assistPower == 1 ? "Aim assist strength: strong" : "Aim assist strength: max"));
                        break;
                    case coop_menu::Operation::TogglePings:
                        g_pings.enabled = !g_pings.enabled;
                        g_pings.pings = {};
                        save_coop_setting(coopIni, "team_pings", g_pings.enabled ? "on" : "off");
                        set_status(g_pings.enabled ? "Team pings: on" : "Team pings: off");
                        break;
                    case coop_menu::Operation::ToggleSecondWind:
                        secondWind.enabled = !secondWind.enabled;
                        save_coop_setting(coopIni, "second_wind", secondWind.enabled ? "on" : "off");
                        set_status(secondWind.enabled ? "Second wind: on" : "Second wind: off");
                        break;
                    case coop_menu::Operation::ToggleCallouts:
                        callouts = !callouts;
                        save_coop_setting(coopIni, "callouts", callouts ? "on" : "off");
                        set_status(callouts ? "Kill streaks and fight summary: on" : "Kill streaks and fight summary: off");
                        break;
                    case coop_menu::Operation::ToggleChallenges:
                        challenge.enabled = !challenge.enabled;
                        save_coop_setting(coopIni, "team_challenges", challenge.enabled ? "on" : "off");
                        set_status(challenge.enabled ? "Team challenges: on" : "Team challenges: off");
                        break;
                    case coop_menu::Operation::ToggleTeamHeal:
                        teamHeal.enabled = !teamHeal.enabled;
                        save_coop_setting(coopIni, "team_heal", teamHeal.enabled ? "on" : "off");
                        set_status(teamHeal.enabled ? "Recover together: on" : "Recover together: off");
                        break;
                    case coop_menu::Operation::ResetStats:
                        g_score.total = {};
                        set_status("Team stats cleared");
                        break;
                    case coop_menu::Operation::ToggleTargetDot:
                        targetDot = !targetDot;
                        save_coop_setting(coopIni, "target_dot", targetDot ? "on" : "off");
                        set_status(targetDot ? "Enemy dot: on" : "Enemy dot: off");
                        break;
                    case coop_menu::Operation::CycleWeaponText:
                        weaponText = (weaponText + 1) % 3;
                        save_coop_setting(coopIni, "weapon_text", weaponText == 0 ? "normal" : (weaponText == 1 ? "large" : "huge"));
                        set_status(weaponText == 0 ? "Weapon text: normal" : (weaponText == 1 ? "Weapon text: large" : "Weapon text: huge"));
                        break;
                    case coop_menu::Operation::TogglePassengerLockOn:
                        passengerLockOn = !passengerLockOn;
                        save_coop_setting(coopIni, "passenger_lockon", passengerLockOn ? "on" : "off");
                        set_status(passengerLockOn ? "Passenger lock-on: on" : "Passenger lock-on: off");
                        break;
                    case coop_menu::Operation::ToggleCameraControl:
                        cameraSharedControl = !cameraSharedControl;
                        coopCam.sharedControl = cameraSharedControl;
                        save_coop_setting(coopIni, "camera_control", cameraSharedControl ? "shared" : "p1");
                        set_status(cameraSharedControl ? "Camera control: shared (any player's right stick)"
                                                       : "Camera control: P1");
                        break;
                    case coop_menu::Operation::CycleMenuShortcut:
                        menuShortcut = coop_shortcuts::next(menuShortcut);
                        set_status(save_coop_setting(coopIni, coop_shortcuts::setting, coop_shortcuts::preset(menuShortcut).key)
                                   ? (std::string("Menu shortcut: ") + coop_shortcuts::preset(menuShortcut).label).c_str()
                                   : "Menu shortcut changed, save failed");
                        break;
                    case coop_menu::Operation::CyclePhoneCamera:
                        phoneCameraMode = coop_phone::next(phoneCameraMode);
                        if (!save_coop_setting(coopIni, coop_phone::setting,
                                               coop_phone::keys[static_cast<unsigned>(phoneCameraMode)]))
                            set_status("Phone mode changed, save failed");
                        break;
                    case coop_menu::Operation::CycleHealthBars:
                        healthBars = coop_health::next(healthBars);
                        if (!save_coop_setting(coopIni, "health_bars", coop_health::keys[static_cast<unsigned>(healthBars)]))
                            set_status("Health Bars changed, save failed");
                        else if (!healthAvailable && healthBars != coop_health::Mode::Off)
                            set_status("Health natives unavailable");
                        break;
                    case coop_menu::Operation::ToggleAmmoDisplay:
                        ammoDisplay = !ammoDisplay;
                        if (!save_coop_setting(coopIni, "ammo_display", ammoDisplay ? "on" : "off"))
                            set_status("Ammo Display changed, save failed");
                        break;
                    case coop_menu::Operation::ToggleInfiniteAmmo:
                        infiniteAmmo = !infiniteAmmo;
                        api->log(infiniteAmmo ? "story_probe: Infinite Ammo ON" : "story_probe: Infinite Ammo OFF");
                        for (auto& c : clones) {
                            c.pendingShot = {};
                            c.clipWeapon = 0;
                        }
                        if (!save_coop_setting(coopIni, "infinite_ammo", infiniteAmmo ? "on" : "off"))
                            set_status("Infinite Ammo changed, save failed");
                        break;
                    case coop_menu::Operation::ToggleFriendlyFire: {
                        friendlyFireEnabled = !friendlyFireEnabled;
                        if (!clones.empty()) {
                            const auto playerRel = player_relationship(player);
                            damageRules.ApplyProtagonist(player, playerRel, friendlyFireEnabled);
                            for (const auto& c : clones) {
                                apply_clone_relationship(c.actor, playerRel);
                            }
                        }
                        if (save_coop_setting(coopIni, "friendly_fire", friendlyFireEnabled ? "on" : "off")) {
                            set_status(friendlyFireEnabled ? "Friendly Fire ON" : "Friendly Fire OFF");
                            api->log(friendlyFireEnabled ? "story_probe: Friendly Fire ON" :
                                                          "story_probe: Friendly Fire OFF");
                        } else {
                            set_status("Friendly Fire changed, but coop.ini could not be saved");
                            api->log("story_probe: could not save Friendly Fire in coop.ini");
                        }
                        break;
                    }
                    case coop_menu::Operation::ToggleCloneRevive:
                        autoReviveClones = !autoReviveClones;
                        if (save_coop_setting(coopIni, "clone_revive", autoReviveClones ? "auto" : "manual")) {
                            set_status(autoReviveClones ? "P2-P4 Revive: Auto" : "P2-P4 Revive: Manual");
                        } else {
                            set_status("P2-P4 Revive changed, but coop.ini could not be saved");
                            api->log("story_probe: could not save Clone Revive in coop.ini");
                        }
                        break;
                    case coop_menu::Operation::Transfer:
                        if (!clones.empty() && has_main_device()) {
                            const auto next = next_demo_target(g_demoTarget, clones);
                            if (set_demo_target(next)) {
                                const auto device = static_cast<int>(primaryPad);
                                prevJump[device] = prevVehToggle[device] = prevWeaponCycle[device] = true;
                                update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
                            }
                        }
                        break;
                    case coop_menu::Operation::SetTestingTarget: {
                        if (!testingEnabled || !has_main_device()) break;
                        const std::size_t wanted = command->slot;
                        if (wanted > 0 && find_active_clone(clones, wanted - 1) == clones.end()) break;
                        if (set_demo_target(wanted)) {
                            const auto device = static_cast<int>(primaryPad);
                            prevJump[device] = prevVehToggle[device] = prevWeaponCycle[device] = true;
                            update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
                        }
                        break;
                    }
                    case coop_menu::Operation::ToggleAppearance:
                        borrowingEnabled = !borrowingEnabled;
                        break;
                    case coop_menu::Operation::CopyWeaponsToClone: {
                        const auto actor = find_active_clone(clones, command->slot);
                        if (actor == clones.end()) break;
                        const int count = copy_weapons_from_protagonist(
                            player, *actor, tNow, hasGiveWpnCol, hasHasWeapon, hasSetWeapon,
                            hasGetCurWpn, hasBestWpn, hasHeldWpn, hasWpnGroup, hasSetAmmoByType, hasRecAmmo, hasRefill);
                        char msg[96];
                        if (count > 0) {
                            std::snprintf(msg, sizeof(msg), "Copied loadout (%d weapon(s)) to %s", count, coop_menu::slot_tag(command->slot));
                        } else {
                            std::snprintf(msg, sizeof(msg), "Granted Jason loadout to %s", coop_menu::slot_tag(command->slot));
                        }
                        set_status(msg);
                        break;
                    }
                    case coop_menu::Operation::CopyWeaponsToAll: {
                        int totalClones = 0;
                        int lastCount = 0;
                        for (auto& actor : clones) {
                            lastCount = copy_weapons_from_protagonist(
                                player, actor, tNow, hasGiveWpnCol, hasHasWeapon, hasSetWeapon,
                                hasGetCurWpn, hasBestWpn, hasHeldWpn, hasWpnGroup, hasSetAmmoByType, hasRecAmmo, hasRefill);
                            ++totalClones;
                        }
                        if (totalClones > 0) {
                            char msg[96];
                            if (lastCount > 0) {
                                std::snprintf(msg, sizeof(msg), "Copied loadout to %d clone(s)", totalClones);
                            } else {
                                std::snprintf(msg, sizeof(msg), "Granted Jason loadout to %d clone(s)", totalClones);
                            }
                            set_status(msg);
                        }
                        break;
                    }
                    case coop_menu::Operation::CycleCloneWeapon: {
                        const auto actor = find_active_clone(clones, command->slot);
                        if (actor == clones.end()) break;
                        cycle_clone_weapon(*actor, hasGiveWpnCol, hasHasWeapon, hasSetWeapon,
                                           hasGetCurWpn, hasBestWpn, hasHeldWpn);
                        break;
                    }
                    case coop_menu::Operation::SetCloneWeapon: {
                        const auto actor = find_active_clone(clones, command->slot);
                        if (actor == clones.end()) break;
                        set_clone_weapon(*actor, command->hash, tNow, hasGiveWpnCol, hasSetWeapon,
                                         hasBestWpn, hasSetAmmoByType, hasRecAmmo, hasRefill);
                        break;
                    }
                    case coop_menu::Operation::ToggleClonePickups:
                        clonePickupsEnabled = !clonePickupsEnabled;
                        save_coop_setting(coopIni, "clone_pickups", clonePickupsEnabled ? "on" : "off");
                        set_status(clonePickupsEnabled ? "P2-P4 ground pickups: On" : "P2-P4 ground pickups: Off");
                        break;
                    case coop_menu::Operation::ToggleSharePickups:
                        sharePickupsEnabled = !sharePickupsEnabled;
                        save_coop_setting(coopIni, "share_pickups", sharePickupsEnabled ? "on" : "off");
                        set_status(sharePickupsEnabled ? "P2-P4 pickups shared with team" : "Individual pickups");
                        break;
                    case coop_menu::Operation::SetCloneCharacter: {
                        if (request_character(command->slot, command->hash))
                            save_coop_setting(coopIni, (std::string("character_") + coop_menu::slot_tag(command->slot)).c_str(),
                                              hash_setting(command->hash).c_str());
                        break;
                    }
                    case coop_menu::Operation::BorrowQuickNearest: {
                        const auto actor = find_active_clone(clones, command->slot);
                        if (actor == clones.end()) break;
                        char reqLog[96];
                        std::snprintf(reqLog, sizeof(reqLog), "story_probe: %s borrow requested (quick)",
                                      coop_menu::slot_tag(command->slot));
                        api->log(reqLog);
                        appearanceRequest = AppearanceRequest{command->slot, actor->actor, false, 0, {}, true};
                        appearanceMessage.clear();
                        clear_appearance_key_events();
                        menu.SetOpen(false);
                        break;
                    }
                    case coop_menu::Operation::BorrowNearby:
                    case coop_menu::Operation::BorrowAimed: {
                        const auto actor = find_active_clone(clones, command->slot);
                        const bool aimed = command->operation == coop_menu::Operation::BorrowAimed;
                        if (actor == clones.end() || (aimed && !hasAimedEntity)) break;
                        char reqLog[96];
                        std::snprintf(reqLog, sizeof(reqLog), "story_probe: %s borrow requested (%s)",
                                      coop_menu::slot_tag(command->slot), aimed ? "aimed" : "nearby");
                        api->log(reqLog);
                        appearanceRequest = AppearanceRequest{command->slot, actor->actor, aimed, 0, {}, false};
                        appearanceMessage.clear();
                        appearanceConfirm.wasDown = true;
                        appearanceCancel.wasDown = true;
                        appearancePrev.wasDown = true;
                        appearanceNext.wasDown = true;
                        clear_appearance_key_events();
                        appearanceOpenedThisTick = true;
                        padMenu.reset_edges();
                        menu.SetOpen(false);
                        break;
                    }
                }
                menu.Update(build_view());
            };

            menu.Update(build_view());
            if (toggleMenu) {
                while (g_menuInput.Pop() != shvi::ui::Action::None) {}
                menu.Handle(shvi::ui::Action::Open);
                padMenu.reset_edges();
            }
            publish_menu_open(menu.IsOpen());
            if (menu.IsOpen()) {
                if (!g_keyboardRegistered) {
                    constexpr shvi::ui::Action actions[] = {shvi::ui::Action::Up, shvi::ui::Action::Down,
                        shvi::ui::Action::Select, shvi::ui::Action::Back};
                    for (std::size_t key = 0; key < menuKeys.size(); ++key) {
                        if (menuKeys[key].pressed()) apply_menu_action(actions[key]);
                    }
                } else {
                    for (auto action = g_menuInput.Pop(); action != shvi::ui::Action::None && menu.IsOpen();
                         action = g_menuInput.Pop()) apply_menu_action(action);
                }
                // Controller navigation for Co-op menu (D-Pad, A/Cross = Select, B/Circle = Back)
                if (menu.IsOpen() && !toggleMenu) {
                    if (padMenuEv.up) apply_menu_action(shvi::ui::Action::Up);
                    if (padMenuEv.down && menu.IsOpen()) apply_menu_action(shvi::ui::Action::Down);
                    if (padMenuEv.select && menu.IsOpen()) apply_menu_action(shvi::ui::Action::Select);
                    if (padMenuEv.back && menu.IsOpen()) apply_menu_action(shvi::ui::Action::Back);
                }
                publish_menu_open(menu.IsOpen());
                if (menu.IsOpen()) {
                    shvi::ui::Submit(menuRenderer, menu.Layout());
                }
            }
        }
        // Testing transfers P1 to another actor. Ordinary pages leave movement live.
        const bool navigating = wantsMenu || menu.IsOpen();

        if (g_reqCycleDemo.exchange(false) && testingEnabled) {
            if (clones.empty() || !has_main_device()) {
                set_status("Input transfer requires an active player and an assigned main device");
            } else {
                const auto next = next_demo_target(g_demoTarget, clones);
                if (set_demo_target(next)) {
                    // Ignore a held jump/enter button until it is released after a handoff.
                    const auto device = static_cast<int>(primaryPad);
                    prevJump[device] = true;
                    prevVehToggle[device] = true;
                    prevWeaponCycle[device] = true;
                    update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
                }
            }
        }
        // Host-only device reassignment per clone (Ctrl+7 -> C1, Ctrl+8 -> C2, Ctrl+9 -> C3)
        std::atomic<bool>* cycleReqs[3] = {&g_reqCycleDev1, &g_reqCycleDev2, &g_reqCycleDev3};
        for (int idx = 0; idx < 3; ++idx) {
            if (cycleReqs[idx]->exchange(false) && !g_demoEnabled) {
                const auto clone = find_active_clone(clones, idx);
                if (clone == clones.end()) {
                    set_status("Create that player before assigning its device");
                    continue;
                }
                const auto next = cycle_device_for_clone(*clone, can_assign);
                assign_device(idx, next, false);
                update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
            }
        }

        const auto can_use_skin = [&](Ref npc) {
            return is_owned_clone(npc, player) && !is_already_tracked(npc) &&
                hasNoLongerNeed && hasMissionCheck && cleanupSupport.context && cleanupSupport.owner &&
                (!hasSetRelGroup || hasGetRelGroup) && (!hasSetRelDef || hasDefaultGroup) &&
                (!hasBlockAI || hasGetBlockAI) &&
                (!hasHumanPed || A::IS_PED_HUMAN(npc)) &&
                !A::IS_ENTITY_A_MISSION_ENTITY(npc) && dispatched() &&
                !ped_is_dead(npc, hasIsDead, hasPedDead) &&
                (!hasInVeh || !A::IS_PED_IN_ANY_VEHICLE(npc, false, false, true));
        };
        constexpr float kSkinBorrowRadius = 35.0f;
        std::optional<AppearanceRequest> confirmedAppearance;
        if (appearanceRequest) {
            const auto target = find_active_clone(clones, appearanceRequest->slot);
            if (target == clones.end() || !same(target->actor, appearanceRequest->recipient)) {
                appearanceRequest.reset();
            } else if (appearanceRequest->immediate) {
                confirmedAppearance = appearanceRequest;
            } else {
                const bool keyCancel = g_appKeyCancel.exchange(false) || appearanceCancel.pressed();
                const bool keyConfirm = g_appKeyConfirm.exchange(false) || appearanceConfirm.pressed();
                const bool keyPrev = g_appKeyPrev.exchange(false) || appearancePrev.pressed();
                const bool keyNext = g_appKeyNext.exchange(false) || appearanceNext.pressed();
                const bool cancel = !appearanceOpenedThisTick && (keyCancel || padMenuEv.back);
                const bool confirm = !appearanceOpenedThisTick && (keyConfirm || padMenuEv.select);
                const bool prevNpc = !appearanceOpenedThisTick && (keyPrev || padMenuEv.left);
                const bool nextNpc = !appearanceOpenedThisTick && (keyNext || padMenuEv.right);
                if (cancel) {
                    appearanceRequest.reset();
                } else {
                    // Build sorted candidate list across the full ped pool so the player can preview & cycle NPCs.
                    const Vec3 cposRef = A::GET_ENTITY_COORDS(target->actor, true);
                    std::vector<std::pair<float, Ref>> candidates;
                    if (!appearanceRequest->aimed && finite(cposRef)) {
                        const int pedCount = shvi::world_get_all(SHVI_ENTITY_PED, nullptr, 0);
                        if (pedCount > 0) {
                            std::vector<Ref> peds(static_cast<std::size_t>(pedCount) + 16);
                            const int total = shvi::world_get_all(SHVI_ENTITY_PED, peds.data(), static_cast<int>(peds.size()));
                            for (int k = 0; k < total && k < static_cast<int>(peds.size()); ++k) {
                                const Ref p = peds[k];
                                if (!valid(p) || !can_use_skin(p)) continue;
                                const Vec3 np = A::GET_ENTITY_COORDS(p, true);
                                if (!finite(np)) continue;
                                const float d2 = dist_sq(cposRef, np);
                                if (d2 <= kSkinBorrowRadius * kSkinBorrowRadius) candidates.push_back({d2, p});
                            }
                        }
                        std::sort(candidates.begin(), candidates.end(),
                                  [](const auto& a, const auto& b) { return a.first < b.first; });
                    }
                    if (!candidates.empty()) {
                        if (prevNpc) --appearanceRequest->candidateIndex;
                        if (nextNpc) ++appearanceRequest->candidateIndex;
                        const int count = static_cast<int>(candidates.size());
                        appearanceRequest->candidateIndex = ((appearanceRequest->candidateIndex % count) + count) % count;
                        appearanceRequest->highlightedNpc = candidates[static_cast<std::size_t>(appearanceRequest->candidateIndex)].second;
                        char info[96];
                        const float distM = std::sqrt(candidates[static_cast<std::size_t>(appearanceRequest->candidateIndex)].first);
                        std::snprintf(info, sizeof(info), "NPC %d/%d (%.1f m away) - highlighted in gold",
                                      appearanceRequest->candidateIndex + 1, count, distM);
                        appearanceMessage = info;
                    } else if (!appearanceRequest->aimed) {
                        appearanceRequest->highlightedNpc = {};
                        appearanceMessage = "No eligible NPC within 35 m of this clone";
                    } else if (hasAimedEntity) {
                        Ref aimed{};
                        if (A::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(A::GET_PLAYER_INDEX(), shvi_p2u(&aimed)) &&
                            valid(aimed) && A::IS_ENTITY_A_PED(aimed) && can_use_skin(aimed)) {
                            appearanceRequest->highlightedNpc = aimed;
                            appearanceMessage = "Target NPC locked - press Enter or A to confirm";
                        } else {
                            appearanceRequest->highlightedNpc = {};
                            appearanceMessage = "Aim the protagonist at an eligible NPC within 35 m";
                        }
                    }
                    if (confirm && coop_input::GameHasFocus()) {
                        confirmedAppearance = appearanceRequest;
                    }
                }
            }
        }
        std::atomic<bool>* stealReqs[] = {&g_reqStealSkin1, &g_reqStealSkin2, &g_reqStealSkin3};
        for (std::size_t idx = 0; idx < std::size(stealReqs); ++idx) {
            const bool legacyRequest = stealReqs[idx]->exchange(false);
            const bool fromMenu = confirmedAppearance && confirmedAppearance->slot == idx;
            if (!fromMenu && (!legacyRequest || menuAvailable)) continue;
            const auto appearance_feedback = [&](const char* text) {
                if (fromMenu) appearanceMessage = text;
                set_status(text);
                char logMsg[160];
                std::snprintf(logMsg, sizeof(logMsg), "story_probe: %s borrow failed: %s",
                              coop_menu::slot_tag(idx), text);
                api->log(logMsg);
            };
            const auto selected = find_active_clone(clones, idx);
            if (selected == clones.end()) {
                appearance_feedback("Create that clone before changing its appearance");
                if (fromMenu && confirmedAppearance->immediate) appearanceRequest.reset();
                continue;
            }
            auto& clone = *selected;
            if (cleaning(idx)) {
                appearance_feedback("Wait for previous character cleanup to finish");
                if (fromMenu) appearanceRequest.reset();
                continue;
            }
            if (hasInVeh && A::IS_PED_IN_ANY_VEHICLE(clone.actor, false, false, true)) {
                appearance_feedback("The receiving clone must leave its vehicle");
                if (fromMenu && confirmedAppearance->immediate) appearanceRequest.reset();
                continue;
            }
            const Vec3 position = A::GET_ENTITY_COORDS(clone.actor, true);
            if (!finite(position)) {
                appearance_feedback("Could not read clone position");
                if (fromMenu && confirmedAppearance->immediate) appearanceRequest.reset();
                continue;
            }

            Ref npc{};
            Ref aimed{};
            if (fromMenu && !confirmedAppearance->immediate && valid(confirmedAppearance->highlightedNpc) &&
                can_use_skin(confirmedAppearance->highlightedNpc)) {
                npc = confirmedAppearance->highlightedNpc;
            } else if ((!fromMenu || confirmedAppearance->aimed) && hasAimedEntity &&
                A::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(A::GET_PLAYER_INDEX(), shvi_p2u(&aimed)) && valid(aimed)) {
                const Vec3 playerPos = A::GET_ENTITY_COORDS(player, true);
                if (!A::IS_ENTITY_A_PED(aimed) || !can_use_skin(aimed) ||
                    !(dist_sq(playerPos, A::GET_ENTITY_COORDS(aimed, true)) <= kSkinBorrowRadius * kSkinBorrowRadius)) {
                    appearance_feedback("The targeted NPC is unavailable");
                    continue;
                }
                npc = aimed;
            } else if (!fromMenu || !confirmedAppearance->aimed) {
                npc = find_nearest_skin_source(position, kSkinBorrowRadius, can_use_skin);
            }
            if (!valid(npc)) {
                appearance_feedback(fromMenu && confirmedAppearance->aimed ?
                    "Aim the protagonist at an eligible NPC within 35 m" : "No eligible NPC near this clone");
                if (fromMenu && confirmedAppearance->immediate) appearanceRequest.reset();
                continue;
            }

            // Reuse this exact entity: the model key alone cannot retain the NPC's outfit.
            const Vec3 npcBefore = A::GET_ENTITY_COORDS(npc, true);
            const bool copyHeading = hasGetHeading && hasHeading;
            const float targetHeading = copyHeading ? A::GET_ENTITY_HEADING(clone.actor) : 0.0f;
            const auto npcRelationship = hasGetRelGroup ? A::GET_PED_RELATIONSHIP_GROUP_HASH(npc) : 0;
            if (hasGetRelGroup && !dispatched()) {
                appearance_feedback("Could not save NPC relationship");
                if (fromMenu && confirmedAppearance->immediate) appearanceRequest.reset();
                continue;
            }
            const auto npcDefaultRelationship = hasDefaultGroup ? A::GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(npc) : 0;
            if (hasDefaultGroup && !dispatched()) {
                appearance_feedback("Could not save NPC default relationship");
                if (fromMenu && confirmedAppearance->immediate) appearanceRequest.reset();
                continue;
            }
            const bool npcBlockedEvents = hasGetBlockAI && A::_GET_BLOCKING_OF_NON_TEMPORARY_EVENTS(npc);
            if (hasGetBlockAI && !dispatched()) {
                appearance_feedback("Could not save NPC behavior");
                if (fromMenu && confirmedAppearance->immediate) appearanceRequest.reset();
                continue;
            }

            CloneSlot replacement{};
            replacement.actor = npc;
            replacement.slotId = clone.slotId;
            replacement.usesNpcAppearance = true;
            replacement.characterName = "NPC";
            replacement.npcRelationship = npcRelationship;
            replacement.npcDefaultRelationship = npcDefaultRelationship;
            replacement.npcBlockedEvents = npcBlockedEvents;
            replacement.device = clone.device;
            replacement.extraWeapons = clone.extraWeapons;
            replacement.lastEquippedWeapon = clone.lastEquippedWeapon;
            replacement.weaponIdx = clone.weaponIdx;
            replacement.settlePos = position;
            replacement.settleHeading = targetHeading;
            replacement.settleHasHeading = copyHeading;
            replacement.settlePosActive = true;
            replacement.settlePosUntilMs = tNow + 1500;
            lock_clone_ai(npc, player, true);
            clear_npc_behavior(npc);
            if (hasStand) A::TASK_STAND_STILL(npc, -1);
            arm_clone(replacement, hasGiveWpnCol);
            const bool wasAimed = same(npc, aimed);
            replace_actor(clone, std::move(replacement));
            // Teleport after replacing/starting cleanup on the old clone so the two peds do not
            // collide apart, using NO_OFFSET + keepTasks=true for exact center Z without deadlocking.
            teleport_ped_safe_exact(npc, position, hasCoordsNoOff);
            if (copyHeading) A::SET_ENTITY_HEADING(npc, targetHeading);
            if (hasStand) A::TASK_STAND_STILL(npc, -1);
            const Vec3 afterPos = A::GET_ENTITY_COORDS(npc, true);
            if (fromMenu) appearanceRequest.reset();
            char msg[240];
            std::snprintf(msg, sizeof(msg),
                          "story_probe: %s took exact NPC %llX:%llX (%s) target=(%.1f,%.1f,%.1f) before=(%.1f,%.1f,%.1f) after=(%.1f,%.1f,%.1f)",
                          coop_menu::slot_tag(idx), static_cast<unsigned long long>(npc.lo),
                          static_cast<unsigned long long>(npc.hi), wasAimed ? "aimed" : "selected",
                          position.x, position.y, position.z,
                          npcBefore.x, npcBefore.y, npcBefore.z,
                          afterPos.x, afterPos.y, afterPos.z);
            api->log(msg);
            update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
        }
        g_appearancePromptOpen.store(appearanceRequest && !appearanceRequest->immediate);
        if (appearanceRequest && !appearanceRequest->immediate) {
            const char* instruction = appearanceRequest->aimed ?
                "Aim the protagonist at an NPC within 35 m" : "Select an eligible NPC within 35 m of this clone";
            shvi::ui::DrawList prompt = coop_menu::Menu::AppearancePrompt(
                appearanceRequest->slot, appearanceMessage.empty() ? instruction : appearanceMessage);
            if (hasScreenCoord && valid(appearanceRequest->highlightedNpc) &&
                A::DOES_ENTITY_EXIST(appearanceRequest->highlightedNpc)) {
                const Vec3 np = A::GET_ENTITY_COORDS(appearanceRequest->highlightedNpc, true);
                float sx = 0.0f, sy = 0.0f;
                if (finite(np) &&
                    A::GET_SCREEN_COORD_FROM_WORLD_COORD(Vec3{np.x, np.y, np.z + 0.55f},
                                                         shvi_p2u(&sx), shvi_p2u(&sy)) &&
                    sx >= 0.02f && sx <= 0.98f && sy >= 0.02f && sy <= 0.98f) {
                    coop_menu::Menu::AppendReticle(prompt, sx, sy, {255, 220, 60, 255}, "NPC");
                }
            }
            shvi::ui::Submit(menuRenderer, prompt);
        }

        const bool hostCamera = take_host_request("LARP_COOP_CAMERA_REQUEST");
        if (g_reqToggleCam.exchange(false) || hostCamera) {
            api->log(hostCamera ? "story_probe: F6 camera toggle requested" : "story_probe: camera toggle requested");
            if (coopCam.selected) {
                coopCam.set_selected(false);
                coopCam.preferOff = true;
                save_coop_setting(coopIni, "dynamic_camera", "off");
                update_hud_ready(clones, false, winmmPads);
            } else if (!coopCam.supported) {
                api->log("story_probe: gameplay viewport hook unavailable");
                set_status("Dynamic camera unavailable for this game build");
            } else {
                coopCam.set_selected(true);
                coopCam.preferOff = false;
                save_coop_setting(coopIni, "dynamic_camera", "on");
            }
        }

        if (g_reqDelete.exchange(false)) {
            const auto failed = std::find_if(removals.begin(), removals.end(),
                [](const Removal& r) { return r.removalFailed; });
            if (failed != removals.end()) {
                request_remove(failed->slotId);
            } else if (clones.empty()) {
                set_status("No active player to remove");
            } else {
                const auto last = std::max_element(clones.begin(), clones.end(),
                    [](const CloneSlot& lhs, const CloneSlot& rhs) { return lhs.slotId < rhs.slotId; });
                request_remove(last->slotId);
            }
        }

        if (g_reqSpawn.exchange(false)) {
            bool queued = false;
            for (std::size_t slot = 0; slot < kMaxClones; ++slot) {
                if (request_create(slot)) {
                    queued = true;
                    set_status((std::string("Creating ") + coop_menu::slot_tag(slot) + "...").c_str());
                    break;
                }
            }
            if (!queued) set_status("All three player slots are occupied");
        }

        for (auto it = pendingSpawns.begin(); it != pendingSpawns.end();) {
            if (!it->sample || it->sample->SpawnPinLost()) {
                ++it;
                continue;
            }
            it->sample->Tick();
            const Ref confirmed = it->sample->ConfirmedSpawn();
            if (valid(confirmed)) {
                // Keep the confirmed result if either identity check cannot run.
                const Ref currentPlayer = A::PLAYER_PED_ID();
                const bool playerChecked = dispatched();
                const bool exists = A::DOES_ENTITY_EXIST(confirmed);
                if (!dispatched() || !playerChecked) {
                    it->slowReported = true;
                    ++it;
                    continue;
                }
                if (!exists || same(confirmed, player) || same(confirmed, currentPlayer) || is_already_tracked(confirmed)) {
                    api->log("story_probe: clone identity check failed");
                    spawnFailed[it->slotId] = true;
                } else {
                    CloneSlot slot{};
                    slot.actor = confirmed;
                    slot.slotId = it->slotId;
                    slot.characterName = default_character_name_for_model(trainer::ModelOf(confirmed));
                    const auto& preferences = slotPreferences[slot.slotId];
                    if (!legacyDemo) {
                        if (preferences.autoAssignDevice) {
                            slot.device = pick_default_device(clones, padConnected, winmmPads, primaryPad, slotPreferences);
                        } else if (preferences.device != primaryPad && !device_in_use(clones, preferences.device)) {
                            slot.device = preferences.device;
                        }
                    }
                    api->log("story_probe: clone task confirmed; initializing without teleport");
                    lock_clone_ai(confirmed, player);
                    if (hasClearTask) A::CLEAR_PED_TASKS(confirmed, true, true);
                    if (hasStand) A::TASK_STAND_STILL(confirmed, -1);
                    arm_clone(slot, hasGiveWpnCol);
                    const bool hadClones = !clones.empty();
                    slot.freeAim.picked = load_coop_setting(coopIni, std::string("aim_") + coop_menu::slot_tag(slot.slotId)) == "free";
                    clones.push_back(slot);
                    coopCam.update_clone_session(hadClones, true);
                    char logBuf[128];
                    std::snprintf(logBuf, sizeof(logBuf), "story_probe: %s READY (device=%s)",
                                  coop_menu::slot_tag(slot.slotId), device_name(legacyDemo
                                      ? demo_device(slot.slotId, g_demoTarget, primaryPad, clones) : slot.device, winmmPads));
                    api->log(logBuf);
                    update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
                    const std::uint32_t savedCharacter = parse_hash_setting(load_coop_setting(
                        coopIni, std::string("character_") + coop_menu::slot_tag(slot.slotId)));
                    if (savedCharacter && slot.slotId < kMaxClones)
                        characterRestore[slot.slotId] = {savedCharacter, tNow + 1500, 0};
                }
                it = pendingSpawns.erase(it);
            } else if (it->endedWithoutActor()) {
                if (it->queueRetry()) {
                    api->log("story_probe: spawn task ended without a clone, queued for retry");
                    ++it;
                } else {
                    api->log("story_probe: spawn failed after retries");
                    spawnFailed[it->slotId] = true;
                    it = pendingSpawns.erase(it);
                    set_status("Could not create the player. Try again.");
                }
            } else {
                if (!it->slowReported && tNow - it->startMs >= 6000) {
                    it->slowReported = true;
                    api->log("story_probe: still waiting for clone spawn task; no duplicate request sent");
                }
                ++it;
            }
        }
        if (auto queued = next_spawn(pendingSpawns); queued != pendingSpawns.end()) {
            auto& retry = *queued;
            if (canWaitForPedOwner && !shvi::invoke<std::int32_t>(requestPedOwner)) {
                if (!retry.waitingSinceMs) {
                    retry.waitingSinceMs = tNow;
                    api->log("story_probe: waiting for a game script that can create the requested clone");
                } else if (tNow - retry.waitingSinceMs >= 30000) {
                    api->log("story_probe: no eligible game script for clone creation (30s)");
                    spawnFailed[retry.slotId] = true;
                    pendingSpawns.erase(queued);
                    set_status("The game could not create this player here. Try again.");
                }
            } else if (start_spawn(retry.sample, player, retry.slotId, "queued spawn requested near player")) {
                retry.startMs = tNow;
                retry.slowReported = false;
            } else {
                spawnFailed[retry.slotId] = true;
                pendingSpawns.erase(queued);
                set_status("Could not retry player creation");
            }
        }

        // Advance asynchronous character swaps (PersChar polling + 64-bit ModelKey spawn/fallback).
        const bool baseSpawnBusy = std::any_of(pendingSpawns.begin(), pendingSpawns.end(), [](const PendingSpawn& s) {
            return s.sample && s.state() == coop_menu::SlotState::Creating;
        });
        bool swapSpawnStarted = false;
        for (auto it = pendingSwaps.begin(); it != pendingSwaps.end();) {
            auto actor = find_active_clone(clones, it->slotId);
            if (actor == clones.end() || !same(actor->actor, it->recipient) || cleaning(it->slotId) ||
                (hasInVeh && A::IS_PED_IN_ANY_VEHICLE(actor->actor, false, false, true))) {
                release_stalled_perschar(*it);
                it = pendingSwaps.erase(it);
                continue;
            }
            const Vec3 curPos = A::GET_ENTITY_COORDS(actor->actor, true);
            if (finite(curPos)) {
                it->spawnPos = curPos;
                it->hasSpawnPos = true;
            }
            if (it->mode == CharacterSwapMode::PersChar) {
                const Ref ped = A::_GET_PERSCHAR_PED_INDEX(it->persChar);
                if (dispatched() && valid(ped) && A::DOES_ENTITY_EXIST(ped) &&
                    !same(ped, player) && !is_already_tracked(ped)) {
                    CloneSlot replacement{};
                    replacement.actor = ped;
                    replacement.slotId = actor->slotId;
                    replacement.persChar = it->persChar;
                    replacement.characterName = it->name;
                    replacement.usesNpcAppearance = false;
                    replacement.device = actor->device;
                    replacement.extraWeapons = actor->extraWeapons;
                    replacement.lastEquippedWeapon = actor->lastEquippedWeapon;
                    replacement.weaponIdx = actor->weaponIdx;
                    lock_clone_ai(ped, player, true);
                    clear_npc_behavior(ped);
                    if (it->hasSpawnPos) teleport_ped_safe(ped, it->spawnPos);
                    if (hasStand) A::TASK_STAND_STILL(ped, -1);
                    arm_clone(replacement, hasGiveWpnCol);
                    const std::string chosenName = it->name;
                    const std::size_t slotId = it->slotId;
                    const std::uint64_t elapsed = tNow - it->startedAtMs;
                    const std::uint64_t spawnedModel = trainer::ModelOf(ped);
                    it = pendingSwaps.erase(it);
                    replace_actor(*actor, std::move(replacement));
                    char doneLog[192];
                    std::snprintf(doneLog, sizeof(doneLog),
                                  "story_probe: %s swapped to %s via perschar (ms=%llu model=0x%llX)",
                                  coop_menu::slot_tag(slotId), chosenName.c_str(),
                                  static_cast<unsigned long long>(elapsed),
                                  static_cast<unsigned long long>(spawnedModel));
                    api->log(doneLog);
                    set_status((std::string(coop_menu::slot_tag(slotId)) + " is now " + chosenName).c_str());
                    continue;
                }
                if (tNow >= it->deadlineMs) {
                    release_stalled_perschar(*it);
                    it->persCharForced = false;
                    it->persChar = {};
                    if (it->fallbackModelKey != 0) {
                        char fbLog[192];
                        std::snprintf(fbLog, sizeof(fbLog),
                                      "story_probe: %s perschar timed out for %s; falling back to model 0x%llX",
                                      coop_menu::slot_tag(it->slotId), it->name.c_str(),
                                      static_cast<unsigned long long>(it->fallbackModelKey));
                        api->log(fbLog);
                        it->mode = CharacterSwapMode::ModelSpawn;
                        it->modelKey = it->fallbackModelKey;
                        it->fallbackModelKey = 0;
                        it->waitingSinceMs = 0;
                        warm_model(it->modelKey);
                        ++it;
                    } else {
                        char failLog[160];
                        std::snprintf(failLog, sizeof(failLog),
                                      "story_probe: %s perschar timed out for %s with no model fallback",
                                      coop_menu::slot_tag(it->slotId), it->name.c_str());
                        api->log(failLog);
                        set_status((it->name + " could not spawn at this story point").c_str());
                        it = pendingSwaps.erase(it);
                    }
                    continue;
                }
                ++it;
                continue;
            }

            // CharacterSwapMode::ModelSpawn
            if (it->sample) {
                if (it->sample->SpawnPinLost()) {
                    api->log("story_probe: character swap task pin lost");
                    set_status(("Could not switch to " + it->name).c_str());
                    it = pendingSwaps.erase(it);
                    continue;
                }
                it->sample->Tick();
                const Ref confirmed = it->sample->ConfirmedSpawn();
                if (valid(confirmed)) {
                    const Ref currentPlayer = A::PLAYER_PED_ID();
                    const bool playerChecked = dispatched();
                    const bool exists = A::DOES_ENTITY_EXIST(confirmed);
                    if (!dispatched() || !playerChecked) {
                        ++it;
                        continue;
                    }
                    if (!exists || same(confirmed, player) || same(confirmed, currentPlayer) || is_already_tracked(confirmed)) {
                        api->log("story_probe: character swap identity check failed");
                        set_status(("Could not switch to " + it->name).c_str());
                        it = pendingSwaps.erase(it);
                        continue;
                    }
                    CloneSlot replacement{};
                    replacement.actor = confirmed;
                    replacement.slotId = actor->slotId;
                    replacement.customModelKey = it->persCharHash == 0u ? 0ull : it->modelKey;
                    replacement.characterName = it->name;
                    replacement.usesNpcAppearance = false;
                    replacement.device = actor->device;
                    replacement.extraWeapons = actor->extraWeapons;
                    replacement.lastEquippedWeapon = actor->lastEquippedWeapon;
                    replacement.weaponIdx = actor->weaponIdx;
                    lock_clone_ai(confirmed, player, false);
                    if (hasClearTask) A::CLEAR_PED_TASKS(confirmed, true, true);
                    if (hasStand) A::TASK_STAND_STILL(confirmed, -1);
                    arm_clone(replacement, hasGiveWpnCol);
                    const std::string chosenName = it->name;
                    const std::size_t slotId = it->slotId;
                    const std::uint64_t elapsed = tNow - it->startedAtMs;
                    const std::uint64_t spawnedModel = trainer::ModelOf(confirmed);
                    it = pendingSwaps.erase(it);
                    replace_actor(*actor, std::move(replacement));
                    char doneLog[192];
                    std::snprintf(doneLog, sizeof(doneLog),
                                  "story_probe: %s swapped to %s via model spawn (ms=%llu model=0x%llX)",
                                  coop_menu::slot_tag(slotId), chosenName.c_str(),
                                  static_cast<unsigned long long>(elapsed),
                                  static_cast<unsigned long long>(spawnedModel));
                    api->log(doneLog);
                    set_status((std::string(coop_menu::slot_tag(slotId)) + " is now " + chosenName).c_str());
                    continue;
                }
                if (it->endedWithoutActor()) {
                    if (it->queueRetry()) {
                        api->log("story_probe: character model spawn ended without actor, retrying");
                        ++it;
                    } else {
                        api->log("story_probe: character model spawn failed after retries");
                        set_status(("Could not switch to " + it->name).c_str());
                        it = pendingSwaps.erase(it);
                    }
                    continue;
                }
                ++it;
                continue;
            }

            if (baseSpawnBusy || swapSpawnStarted) {
                ++it;
                continue;
            }
            if (canWaitForPedOwner && !shvi::invoke<std::int32_t>(requestPedOwner)) {
                if (!it->waitingSinceMs) {
                    it->waitingSinceMs = tNow;
                } else if (tNow - it->waitingSinceMs >= 15000) {
                    api->log("story_probe: no eligible game script for character swap (15s)");
                    set_status(("Could not switch to " + it->name + " here").c_str());
                    it = pendingSwaps.erase(it);
                    continue;
                }
                ++it;
                continue;
            }
            const std::optional<Vec3> fixedPos = it->hasSpawnPos ? std::optional<Vec3>(it->spawnPos) : std::nullopt;
            if (start_spawn(it->sample, player, it->slotId, "character model spawn requested", it->modelKey, fixedPos)) {
                swapSpawnStarted = true;
                it->slowReported = false;
                ++it;
            } else {
                set_status(("Could not switch to " + it->name).c_str());
                it = pendingSwaps.erase(it);
            }
        }

        // Publish ownership after hotkeys and confirmed spawns, before either player reads gameplay input.
        const bool keyboardAvailable = !device_in_use(clones, InputDevice::Keyboard);
        if (hostRouting) {
            const bool gameplayBlocked = g_demoTarget != 0;
            if (!keyboardAvailable) {
                autoProtUsesKeyboard = false;
            } else if (!gameplayBlocked && !appearanceRequest && coop_input::GameHasFocus()) {
                if (pad_gameplay_active(primaryPad, padStates, padConnected)) {
                    autoProtUsesKeyboard = false;
                } else if (keyboard_gameplay_active(key_down)) {
                    autoProtUsesKeyboard = true;
                }
            }

            const bool soloAutomatic = clones.empty() && protagonistDevice == InputDevice::None &&
                retainedProtagonistDevice == InputDevice::None;
            inputBridge.SetRoute(protagonist_route(primaryPad, soloAutomatic, keyboardAvailable,
                                                   autoProtUsesKeyboard, gameplayBlocked));
        }

        // What a player marks: who or what they are aiming at, or else where they are.
        const auto team_ping = [&](std::size_t who, const CloneSlot* c) {
            const Ref self = c ? c->actor : player;
            if (!valid(self) || (!c && p1Down.active)) return;
            Ref ped{};
            Vec3 at{NAN, NAN, NAN};
            const auto line = [&](const FreeAim& fa) {
                at = fa.hit;
                ped = valid(fa.onEntity) && A::DOES_ENTITY_EXIST(fa.onEntity) && A::IS_ENTITY_A_PED(fa.onEntity) ? fa.onEntity : fa.helped;
            };
            if (c) {
                if (coopCam.active && coopCam.solo && coopCam.soloAim) {
                    at = coopCam.soloAimPoint;
                    ped = coopCam.soloPed;
                } else if (c->wasAiming && valid(c->lastAimLock)) ped = c->lastAimLock;
                else if (c->freeAim.laser || c->freeAim.mark) line(c->freeAim);
            } else if (p1Ride.aiming) {
                if (valid(p1Ride.lock)) ped = p1Ride.lock;
                else if (p1Ride.fa.laser) line(p1Ride.fa);
            } else if (valid(protCombat.aimLock)) ped = protCombat.aimLock;
            else if (protCombat.freeAim.laser || protCombat.freeAim.mark) line(protCombat.freeAim);
            const bool enemy = is_combat_candidate(ped, self, player, clones, false, true) && !is_ally_ped(ped, player, corpses) &&
                !(hasIsDead && A::IS_ENTITY_DEAD(ped)) && !g_sense.downed(ped);
            if (enemy) g_pings.set(who, TeamPings::Enemy, A::GET_ENTITY_COORDS(ped, true), ped, tNow);
            else if (finite(at)) g_pings.set(who, TeamPings::Spot, at, {}, tNow);
            else g_pings.set(who, TeamPings::Here, A::GET_ENTITY_COORDS(self, true), {}, tNow);
        };
        for (auto& c : clones) {
            if (c.slotId >= kMaxClones || !catchUp[c.slotId]) continue;
            catchUp[c.slotId] = false;
            if (!is_owned_clone(c.actor, player) || detaching(c.actor)) continue;
            const Vec3 target = spot_near_player(player, hasForward, static_cast<int>(c.slotId));
            if (!finite(target)) continue;
            if (hasClearTask) A::CLEAR_PED_TASKS(c.actor, true, true);
            teleport_ped_safe(c.actor, target);
            if (hasStand) A::TASK_STAND_STILL(c.actor, -1);
            c.wasMoving = c.wasAiming = false;
            c.lastAimLock = {};
            c.lastTaskHdgRad = -10.0f;
            clear_clone_veh_target(c);
            api->log((std::string("story_probe: ") + coop_menu::slot_tag(c.slotId) + " caught up with P1").c_str());
            notify(c.slotId + 1, "caught up with P1");
        }
        const bool manualBring = g_reqBring.exchange(false);
        if (manualBring || autoRespawnBring) {
            if (clones.empty()) {
                if (manualBring) {
                    set_status(!pendingSpawns.empty() ? "Wait for player creation to finish" : "Create another player before reuniting the team");
                }
            } else {
                for (int i = 0; i < static_cast<int>(clones.size()); ++i) {
                    auto& c = clones[i];
                    if (!is_owned_clone(c.actor, player)) continue;
                    Vec3 target = spot_near_player(player, hasForward, static_cast<int>(c.slotId));
                    if (finite(target)) {
                        if (hasClearTask) A::CLEAR_PED_TASKS(c.actor, true, true);
                        teleport_ped_safe(c.actor, target);
                        lock_clone_ai(c.actor, player, c.usesNpcAppearance);
                        if (hasStand) A::TASK_STAND_STILL(c.actor, -1);
                        c.wasMoving = false;
                        c.wasInVeh = false;
                        c.wasAiming = false;
                        c.lastAimLock = {};
                        c.lastTaskHdgRad = -10.0f;
                        clear_clone_veh_target(c);
                    }
                }
                if (autoRespawnBring) {
                    api->log("story_probe: auto-reunited clones after protagonist respawn/teleport");
                    set_status("Team reunited at protagonist respawn");
                }
                update_hud_ready(clones, coopCam.renderConfirmed, winmmPads);
            }
        }

        if (clones.empty()) {
            passengerWatch = {};
            boarding = {};
            exclusiveDriver.release_all();
            prevProtPassengerAccel = false;
            p1ShuffleVeh = {};
            p1ShuffleUntilMs = 0;
            passengerEntry.redirect(false);
            passengerEntry.take_request();
            inputBridge.SetCameraRoute(coop_input::Route::Legacy);
            if (!coopCam.selected) {
                playerPose.update(false);
                if (protCombat.wasAiming && hasClearTask && valid(player)) {
                    A::CLEAR_PED_TASKS(player, false, false);
                }
                protCombat = {};
                // Everyone else is down: keep their revive markers on screen.
                if (menuAvailable && !corpses.empty() && !menu.IsOpen()) {
                    shvi::ui::DrawList downed;
                    append_revive_overlay(downed, tNow);
                    if (!downed.empty()) shvi::ui::Submit(menuRenderer, downed);
                }
                continue;
            }
        }

        Vec3 ppos = A::GET_ENTITY_COORDS(player, true);
        std::vector<Vec3> groupPositions;
        std::vector<Vec3> clonePositions(clones.size());
        std::vector<bool> cloneInVehList(clones.size(), false);
        // A downed P1 drops out of the shared framing so the camera follows the players still standing.
        if (finite(ppos) && !p1Down.active) groupPositions.push_back(ppos);
        for (std::size_t i = 0; i < clones.size(); ++i) {
            clonePositions[i] = A::GET_ENTITY_COORDS(clones[i].actor, true);
            if (finite(clonePositions[i])) groupPositions.push_back(clonePositions[i]);
            cloneInVehList[i] = hasInVeh ? A::IS_PED_IN_ANY_VEHICLE(clones[i].actor, false, false, false) : false;
        }
        if (p1Down.active && groupPositions.empty() && finite(ppos)) groupPositions.push_back(ppos);

        if (tNow >= nextMissionCheckMs) {
            nextMissionCheckMs = tNow + 250;
            const bool running = hasMissionFlag && (shvi::invoke<std::uint32_t>(kMissionFlag) & 0xFFu) != 0 && dispatched();
            if (running != onMission) api->log(running ? "story_probe: mission running, P2-P4 crimes do not call the police"
                                                       : "story_probe: mission over");
            onMission = running;
        }
        if (cloneCrimesOn) cloneCrimes.watch(A::GET_PLAYER_WANTED_LEVEL(player), onMission, tNow);
        if (npcAggroShare && !clones.empty()) {
            std::vector<AggroMember> team;
            if (finite(ppos) && !p1Down.active && !ped_is_dead(player, hasIsDead, hasPedDead))
                team.push_back({player, ppos, "P1", cloneCrimes.target(kMaxClones)});
            for (std::size_t i = 0; i < clones.size(); ++i) {
                if (finite(clonePositions[i]) && !detaching(clones[i].actor) &&
                    !ped_is_dead(clones[i].actor, hasIsDead, hasPedDead))
                    team.push_back({clones[i].actor, clonePositions[i], clones[i].slotId < kMaxClones
                        ? coop_menu::slot_tag(clones[i].slotId) : "P?",
                        clones[i].slotId < kMaxClones && cloneCrimes.target(clones[i].slotId)});
            }
            aggro.mission = onMission;
            aggro.update(team, player, clones, corpses, aggroNatives, tNow);
            if (canCopFire && !onMission && !aggro.disabled && aggro.wasWanted) {
                copFire.update(aggro.locks, team, player, hasIsDead, hasPedDead, [&](Ref cop) {
                    const WeaponKind kind = weapon_kind(clone_current_weapon(cop, hasGetCurWpn, hasHeldWpn), hasWpnGroup);
                    return kind == WeaponKind::Pistol || kind == WeaponKind::Smg || kind == WeaponKind::Rifle ||
                        kind == WeaponKind::Shotgun || kind == WeaponKind::Mg || kind == WeaponKind::Sniper;
                }, tNow);
            } else if (!copFire.guns.empty() || !copFire.hits.empty()) {
                copFire.clear();
            }
        } else if (!aggro.locks.empty()) {
            aggro.release_cops(player, p1Down.active || !aggroNatives.police || A::GET_PLAYER_WANTED_LEVEL(player) <= 0);
        }

        const bool playerInVeh = hasInVeh && A::IS_PED_IN_ANY_VEHICLE(player, false, false, false);
        const Ref playerVehicle = playerInVeh && hasGetVehUsing ? A::GET_VEHICLE_PED_IS_USING(player, false) : Ref{};
        auto playerApproach = get_vehicle_approach(player, hasEntering && !playerInVeh);
        const bool protectDriver = canBoardAsPassenger && hasGetVehUsing && finite(ppos);
        Ref nearbyCloneCar{};
        float closestCloneCar = kPassengerEntryRadius * kPassengerEntryRadius;
        std::vector<ExclusiveDriverGuard::Entry> protectedDrivers;
        if (protectDriver) {
            for (std::size_t i = 0; i < clones.size(); ++i) {
                auto& clone = clones[i];
                if (!cloneInVehList[i] || tNow < clone.leavePendingUntilMs) continue;
                const Ref vehicle = A::GET_VEHICLE_PED_IS_USING(clone.actor, false);
                if (!valid(vehicle) || !A::DOES_ENTITY_EXIST(vehicle) ||
                    !same(A::GET_PED_IN_VEHICLE_SEAT(vehicle, kDriverSeat), clone.actor)) continue;
                clone.recentDriverVeh = vehicle;
                clone.recentDriverUntilMs = tNow + 1200;
                const bool p1Riding = playerInVeh && same(playerVehicle, vehicle);
                const bool p1Boarding = boarding.pending() && same(boarding.reserved.vehicle, vehicle);
                bool p1Nearby = false;
                const Vec3 position = A::GET_ENTITY_COORDS(vehicle, true);
                if (finite(position)) {
                    const float distance = dist_sq(ppos, position);
                    if (distance <= kPassengerEntryRadius * kPassengerEntryRadius) {
                        p1Nearby = true;
                        if (distance < closestCloneCar) {
                            nearbyCloneCar = vehicle;
                            closestCloneCar = distance;
                        }
                    }
                }
                if (p1Riding || (!g_demoTarget && (p1Boarding || p1Nearby))) {
                    protectedDrivers.push_back({vehicle, clone.actor});
                }
            }
        }
        if (canBoardAsPassenger && hasGetVehUsing && playerInVeh && valid(playerVehicle) &&
            A::DOES_ENTITY_EXIST(playerVehicle)) {
            const Ref wheelOccupant = A::GET_PED_IN_VEHICLE_SEAT(playerVehicle, kDriverSeat);
            const bool p1InFrontPassenger = same(A::GET_PED_IN_VEHICLE_SEAT(playerVehicle, kFrontPassengerSeat), player);
            if (tNow < p1ShuffleUntilMs && same(playerVehicle, p1ShuffleVeh) && !same(wheelOccupant, player)) {
                playerApproach = {playerVehicle, kDriverSeat};
            }
            const bool driverSeatOpen = p1InFrontPassenger &&
                seat_free(playerVehicle, kDriverSeat, hasSeatFree) &&
                !seat_reserved(playerVehicle, kDriverSeat, {}, clones, player, tNow);
            const InputDevice protDev = protagonist_gameplay_device(primaryPad, keyboardAvailable, autoProtUsesKeyboard);
            const bool p1AccelDown = !navigating && !g_demoTarget && !appearanceRequest &&
                coop_input::GameHasFocus() &&
                read_protagonist_accel(protDev, keyboardAvailable, padStates, padConnected, winmmPads,
                                       key_down(kVkCtrl), key_down(kVkW));
            if (should_shuffle_to_driver(p1InFrontPassenger, driverSeatOpen, p1AccelDown,
                                         prevProtPassengerAccel, tNow, p1ShuffleUntilMs)) {
                if (exclusiveDriver.release_for_vehicle(playerVehicle)) {
                    if (protCombat.wasAiming && hasClearTask) {
                        A::CLEAR_PED_TASKS(player, false, false);
                        protCombat.wasAiming = false;
                    }
                    if (hasShuffleSeat) {
                        A::TASK_SHUFFLE_TO_NEXT_VEHICLE_SEAT(player, playerVehicle, kDriverSeat);
                    }
                    p1ShuffleVeh = playerVehicle;
                    p1ShuffleUntilMs = tNow + 1400;
                    playerApproach = {playerVehicle, kDriverSeat};
                    passengerWatch = {};
                    api->log("story_probe: P1 voluntary shuffle to driver seat");
                }
            }
            retain_passenger_driver_guard(playerInVeh, playerVehicle, wheelOccupant, player,
                                          clones, tNow, exclusiveDriver, protectedDrivers);
        } else {
            prevProtPassengerAccel = false;
            p1ShuffleVeh = {};
            p1ShuffleUntilMs = 0;
        }

        if (passengerWatch.checkAt) {
            auto& watch = passengerWatch;
            const bool exists = A::DOES_ENTITY_EXIST(watch.car);
            const bool wheel = exists && same(A::GET_PED_IN_VEHICLE_SEAT(watch.car, kDriverSeat), watch.driver);
            if (!wheel && !watch.driverLostLogged) {
                watch.driverLostLogged = true;
                const bool riding = exists && same(A::GET_PED_IN_VEHICLE_SEAT(watch.car, watch.seat), player);
                const bool p1Wheel = exists && same(A::GET_PED_IN_VEHICLE_SEAT(watch.car, kDriverSeat), player);
                const bool wheelOcc = exists && seat_occupied(watch.car, kDriverSeat);
                const bool drvExists = A::DOES_ENTITY_EXIST(watch.driver);
                const bool drvInVeh = hasInVeh && drvExists && A::IS_PED_IN_ANY_VEHICLE(watch.driver, false, false, false);
                const bool drvJacked = hasBeingJacked && drvExists && A::IS_PED_BEING_JACKED(watch.driver);
                const bool p1Jacking = hasIsJacking && A::IS_PED_JACKING(player);
                const bool excl = exclusiveDriver.active_for(watch.car, watch.driver);
                char line[200];
                std::snprintf(line, sizeof(line),
                              "story_probe: P1 passenger driver lost ms=%llu seated=%d p1Wheel=%d wheelOcc=%d driverInVeh=%d driverJacked=%d p1Jacking=%d exclusive=%d",
                              static_cast<unsigned long long>(tNow - watch.startedAt),
                              int(riding), int(p1Wheel), int(wheelOcc), int(drvInVeh), int(drvJacked), int(p1Jacking), int(excl));
                api->log(line);
            }
            if (tNow >= watch.checkAt) {
                const bool riding = exists && same(A::GET_PED_IN_VEHICLE_SEAT(watch.car, watch.seat), player);
                const bool p1Wheel = exists && same(A::GET_PED_IN_VEHICLE_SEAT(watch.car, kDriverSeat), player);
                const bool drvInVeh = hasInVeh && A::DOES_ENTITY_EXIST(watch.driver) &&
                    A::IS_PED_IN_ANY_VEHICLE(watch.driver, false, false, false);
                const bool excl = exclusiveDriver.active_for(watch.car, watch.driver);
                char line[160];
                std::snprintf(line, sizeof(line),
                              "story_probe: P1 passenger check seated=%d originalDriver=%d p1Wheel=%d driverInVeh=%d exclusive=%d",
                              int(riding), int(wheel), int(p1Wheel), int(drvInVeh), int(excl));
                api->log(line);
                passengerWatch = {};
            }
        }
        exclusiveDriver.sync(protectedDrivers);
        const bool requested = passengerEntry.take_request();
        const bool wasPending = boarding.pending();
        if (wasPending) {
            const auto car = boarding.reserved.vehicle;
            const bool exists = A::DOES_ENTITY_EXIST(car);
            const bool atWheel = exists && same(A::GET_PED_IN_VEHICLE_SEAT(car, kDriverSeat), boarding.driver);
            const bool seated = exists && same(A::GET_PED_IN_VEHICLE_SEAT(car, boarding.reserved.seat), player);
            const bool jacking = atWheel && ((hasGetJacker && same(A::GET_PEDS_JACKER(boarding.driver), player)) ||
                (hasIsJacking && A::IS_PED_JACKING(player)));
            const auto seat = boarding.reserved.seat;
            const auto driver = boarding.driver;
            const bool entering = valid(playerApproach.vehicle) || (hasGettingIn && A::IS_PED_GETTING_INTO_A_VEHICLE(player));
            const bool fallback = boarding.fallbackUsed;
            const bool observed = boarding.observedEntry;
            const auto elapsed = tNow - boarding.started;
            const auto result = boarding.observe(tNow, playerVehicle, seated, atWheel, jacking, entering || playerInVeh);
            if (result != PassengerBoarding::Result::Waiting) {
                char line[160];
                std::snprintf(line, sizeof(line), "story_probe: P1 boarding ms=%llu approaching=%d seat=%d wheel=%d jacking=%d fallback=%d",
                    static_cast<unsigned long long>(elapsed), int(observed || entering), seat, int(atWheel), int(jacking), int(fallback));
                api->log(line);
            }
            switch (result) {
            case PassengerBoarding::Result::FallbackSeat: {
                // One attempt only, for a still-present teammate and a vacant,
                // unreserved passenger seat. Never override another entry task.
                const auto ally = std::find_if(clones.begin(), clones.end(), [&](const CloneSlot& c) {
                    return same(c.actor, driver) && tNow >= c.leavePendingUntilMs;
                });
                const auto pos = A::GET_ENTITY_COORDS(car, true);
                if (!dispatched() || !finite(ppos) || !finite(pos) || ally == clones.end() ||
                    dist_sq(pos, ppos) > kPassengerEntryRadius * kPassengerEntryRadius ||
                    g_demoTarget || !hasWarpInto || !seat_free(car, seat, hasSeatFree) || !dispatched() ||
                    seat_reserved(car, seat, {}, clones, player, tNow)) {
                    api->log("story_probe: P1 passenger fallback skipped, no eligible seat or driver");
                    boarding = {};
                    break;
                }
                cancel_vehicle_entry(player);
                A::TASK_WARP_PED_INTO_VEHICLE(player, car, seat);
                if (dispatched()) {
                    playerApproach = boarding.reserved;
                    api->log("story_probe: P1 passenger fallback dispatched once");
                } else {
                    boarding = {};
                    api->log("story_probe: P1 passenger fallback dispatch failed");
                }
                break;
            }
            case PassengerBoarding::Result::Waiting:
                playerApproach = boarding.reserved;
                break;
            case PassengerBoarding::Result::Cancel:
                if (!playerInVeh && (jacking || same(playerApproach.vehicle, car))) {
                    cancel_vehicle_entry(player);
                    playerApproach = {};
                }
                api->log("story_probe: P1 passenger task cancelled without retry");
                break;
            case PassengerBoarding::Result::Seated:
                passengerWatch = {car, driver, seat, tNow, tNow + 2500, false};
                api->log(atWheel ? "story_probe: P1 passenger seated with original driver"
                                 : "story_probe: P1 seated but driver changed");
                break;
            default:
                api->log("story_probe: P1 passenger task ended");
                break;
            }
        }

        if (!clones.empty() && !g_demoTarget && canBoardAsPassenger && hasEnterVeh &&
            !playerInVeh && finite(ppos) &&
            (!hasGameplayView || coopCam.renderConfirmed || A::IS_GAMEPLAY_CAM_RENDERING())) {
            const Ref nearest = valid(nearbyCloneCar) ? nearbyCloneCar :
                passengerEntry.nearby_vehicle(ppos, tNow, requested);
            const bool occupiedNearby = valid(nearest) && A::DOES_ENTITY_EXIST(nearest) &&
                (seat_occupied(nearest, kDriverSeat) ||
                 seat_reserved(nearest, kDriverSeat, {}, clones, player, tNow));
            passengerEntry.redirect(occupiedNearby || boarding.pending());
            if (requested && !wasPending && occupiedNearby) {
                const auto seat = free_passenger_seat(nearest, hasSeatFree, {}, clones, player, tNow);
                const Ref wheel = A::GET_PED_IN_VEHICLE_SEAT(nearest, kDriverSeat);
                if (!seat) {
                    set_status("No free passenger seats");
                } else if (boarding.begin(requested, nearest, *seat, wheel, tNow)) {
                    // End a previous aim task before entry, never during it.
                    if (protCombat.wasAiming) {
                        A::CLEAR_PED_TASKS(player, false, false);
                        protCombat.wasAiming = false;
                    }
                    passengerWatch = {};
                    A::TASK_ENTER_VEHICLE(player, nearest, kVehicleEntryTimeoutMs, *seat, 2.0f, 1);
                    if (dispatched()) {
                        playerApproach = boarding.reserved;
                        char line[96];
                        std::snprintf(line, sizeof(line), "story_probe: P1 passenger task requested seat=%d", *seat);
                        api->log(line);
                    } else {
                        boarding = {};
                        api->log("story_probe: P1 passenger task dispatch failed");
                    }
                }
            }
        } else {
            passengerEntry.redirect(false);
        }
        bool allInSameVeh = playerInVeh && !clones.empty();
        if (allInSameVeh) {
            Ref pVeh = hasGetVehUsing ? A::GET_VEHICLE_PED_IS_USING(player, false) : Ref{};
            for (std::size_t i = 0; i < clones.size(); ++i) {
                if (!cloneInVehList[i]) {
                    allInSameVeh = false;
                    break;
                }
                bool sameVeh = false;
                if (hasGetVehUsing && valid(pVeh)) {
                    Ref cVeh = A::GET_VEHICLE_PED_IS_USING(clones[i].actor, false);
                    sameVeh = valid(cVeh) && same(pVeh, cVeh);
                }
                if (!hasGetVehUsing && finite(ppos) && finite(clonePositions[i])) {
                    sameVeh = dist_sq(ppos, clonePositions[i]) < 16.0f;
                }
                if (!sameVeh) {
                    allInSameVeh = false;
                    break;
                }
            }
        }

        // Testing lends the main device to a clone while P1 gameplay is muted.
        // Resolve it identically for the vehicle controls and for camera look.
        const auto activeDevice = [&](const CloneSlot& clone) {
            return legacyDemo ? demo_device(clone.slotId, g_demoTarget, primaryPad, clones)
                              : clone_gameplay_device(clone, g_demoTarget, primaryPad);
        };
        const bool gameplayView = hasGameplayView && A::IS_GAMEPLAY_CAM_RENDERING();
        const bool cinematicView = (hasCinematicView && A::IS_CINEMATIC_CAM_RENDERING()) ||
            (hasIdleCamera && A::IS_CINEMATIC_IDLE_CAM_RENDERING());
        const bool normalView = gameplayView || cinematicView;
        const bool sharedVehicle = coopCam.selected && allInSameVeh;
        // The last clone standing while P1 is down plays with an ordinary third-person camera.
        const CloneSlot* soloClone = nullptr;
        bool anyCloneUp = false;
        Vec3 soloPos{};
        {
            int up = 0;
            bool inCar = false;
            for (std::size_t i = 0; i < clones.size(); ++i) {
                if (!valid(clones[i].actor) || detaching(clones[i].actor) ||
                    ped_is_dead(clones[i].actor, hasIsDead, hasPedDead) || !finite(clonePositions[i])) continue;
                anyCloneUp = true;
                ++up;
                soloClone = &clones[i];
                soloPos = clonePositions[i];
                inCar = cloneInVehList[i];
            }
            if (up != 1 || !p1Down.active || inCar) soloClone = nullptr;
        }
        soloSlot = soloClone ? static_cast<int>(soloClone->slotId) : -1;
        // The look and aim of one device, for the camera (the players' own input is read later on).
        const auto read_look_input = [&](InputDevice dev) {
            CloneInput look{};
            if (dev == InputDevice::Keyboard) {
                look.aim = key_down(kVkRButton);
            } else if (dev == InputDevice::Pad0 || dev == InputDevice::Pad1 || dev == InputDevice::Pad2 || dev == InputDevice::Pad3) {
                const int slot = dev == InputDevice::Pad0 ? 0 : static_cast<int>(dev) - 1;
                if (padConnected[slot]) {
                    const auto& gp = padStates[slot].Gamepad;
                    look.aimRight = normalize_stick(gp.sThumbRX, kXInputRightDeadzone);
                    look.aimUp = normalize_stick(gp.sThumbRY, kXInputRightDeadzone);
                    look.aim = gp.bLeftTrigger > 60 || gp.bRightTrigger > 80;
                }
            } else if (dev == InputDevice::Joy0 || dev == InputDevice::Joy1 || dev == InputDevice::Joy2 || dev == InputDevice::Joy3) {
                const int j = static_cast<int>(dev) - static_cast<int>(InputDevice::Joy0);
                if (winmmPads[j].connected) {
                    look.aimRight = normalize_u16_axis(winmmPads[j].state.dwZpos, 0.22f);
                    look.aimUp = -normalize_u16_axis(winmmPads[j].state.dwRpos, 0.22f);
                    look.aim = (winmmPads[j].state.dwButtons & ((1u << 6) | (1u << 7))) != 0;
                }
            }
            return look;
        };
        bool anyLook = false;
        {
            // The trigger is the brake for whoever drives, so only the stick counts as looking.
            const auto looking = [&](InputDevice dev) {
                const CloneInput look = read_look_input(dev);
                return std::hypot(look.aimRight, look.aimUp) > 0.12f;
            };
            anyLook = looking(protagonist_gameplay_device(primaryPad, keyboardAvailable, autoProtUsesKeyboard));
            for (const auto& c : clones) anyLook = anyLook || looking(activeDevice(c));
            if (anyLook) lastLookMs = tNow;
        }
        const bool cameraReady = coopCam.selected && tNow >= recovery.cameraAt && finite(ppos) &&
            (clones.empty() || (groupPositions.size() >= (p1Down.active ? 1u : 2u) && (p1Down.active || anyCloneUp)));
        const bool screenFadedIn = cameraReady && (!hasScreenFade || A::IS_SCREEN_FADED_IN());
        // Opening the phone can briefly take over the gameplay view.
        const bool checkPhone = screenFadedIn && (phoneCameraMode == coop_phone::Mode::Overlay ||
            (phoneCameraMode == coop_phone::Mode::Pause && !sharedVehicle && normalView));
        const auto phoneState = checkPhone && hasPhoneState ? shvi::invoke<std::int32_t>(kPhoneState) : 0;
        const bool phoneOpen = checkPhone && (hasPhoneState ? (phoneState & coop_phone::kOpen) != 0 :
            hasPhoneTask && A::IS_PED_RUNNING_MOBILE_PHONE_TASK(player, true));
        const coop_phone::CameraEligibility eligibility{cameraReady, sharedVehicle, screenFadedIn, normalView};
        if (sharedVehicle != coopCam.pausedForVehicle) {
            coopCam.pausedForVehicle = sharedVehicle;
            if (sharedVehicle) {
                coopCam.hasPose = false;
                set_status("Shared vehicle | Dynamic camera resumes when the team separates");
            } else {
                coopCam.nextAttemptMs = 0;
            }
        }

        const auto cameraView = eligibility.view(phoneCameraMode, phoneOpen);
        const auto phone = phoneCameraPolicy.update(phoneCameraMode, cameraView != coop_phone::CameraView::Native, phoneOpen,
            hasPhoneOverlayMode && (phoneState & coop_phone::kFreshCapture) != 0, tNow);
        set_phone_overlay(phone.overlay);
        if (phone.pause != coopCam.pausedForPhone) {
            coopCam.pausedForPhone = phone.pause;
            if (phone.pause) coopCam.hasPose = false;
            else coopCam.nextAttemptMs = 0;
        }
        const bool useDynamicCamera = cameraView == coop_phone::CameraView::Aerial && !phone.pause;
        if (coopCam.active && !useDynamicCamera) {
            // Getting in a car together: glide into the game's car camera instead of cutting to it.
            const bool glide = sharedVehicle && !phone.pause && cameraView != coop_phone::CameraView::VehicleChase &&
                coopCam.renderConfirmed && hasCamRot && hasCamCoord;
            bool released = !glide;
            if (glide) {
                if (!coopCam.blendingOut) coopCam.begin_blend_out();
                const Vec3 gpos = A::GET_GAMEPLAY_CAM_COORD();
                const Vec3 grot = A::GET_GAMEPLAY_CAM_ROT(2);
                released = !finite(gpos) || !finite(grot) ||
                    coopCam.blend_out(gpos, grot, hasCamFov ? A::GET_GAMEPLAY_CAM_FOV() : coopCam.fov, dt);
            }
            if (released && coopCam.active) coopCam.disable();
        }
        const Ref chaseTarget = sharedVehicle && phoneCameraMode == coop_phone::Mode::Overlay ? playerVehicle : Ref{};
        if (!same(chaseTarget, chaseVehicle)) {
            chaseVehicle = chaseTarget;
            chasePose.reset();
            previousChaseMs = 0;
        }
        const bool sampleChase = screenFadedIn && !phoneOpen && gameplayView && !cinematicView && hasCamRot && hasCamFov;
        const bool useChase = cameraView == coop_phone::CameraView::VehicleChase && !phone.pause;
        std::optional<CoopCameraView> chaseView;
        if ((sampleChase || (useChase && chasePose)) && hasForward && valid(chaseVehicle)) {
            const Vec3 position = A::GET_ENTITY_COORDS(chaseVehicle, true);
            const Vec3 forward = A::GET_ENTITY_FORWARD_VECTOR(chaseVehicle);
            if (sampleChase) {
                if (const auto sample = VehicleChasePose::capture(position, forward, A::GET_GAMEPLAY_CAM_COORD(),
                        A::GET_GAMEPLAY_CAM_ROT(2), A::GET_GAMEPLAY_CAM_FOV())) {
                    chasePose = sample;
                }
            } else {
                chaseView = chasePose->track(position, forward);
            }
            if (chaseView && hasMovingCamera) {
                Vec3 velocity{};
                bool haveVelocity = false;
                if (hasEntityVelocity) {
                    velocity = shvi::invoke<Vec3>(kGetEntityVelocity, chaseVehicle.lo, chaseVehicle.hi);
                    haveVelocity = dispatched() && finite(velocity);
                }
                if (!haveVelocity) {
                    const auto elapsedMs = tNow - previousChaseMs;
                    if (previousChaseMs && elapsedMs > 0 && elapsedMs <= 250) {
                        const float scale = 1000.0f / static_cast<float>(elapsedMs);
                        velocity = Vec3{(position.x - previousChasePosition.x) * scale,
                                        (position.y - previousChasePosition.y) * scale,
                                        (position.z - previousChasePosition.z) * scale};
                    } else {
                        velocity = {};
                    }
                }
                if (finite(velocity)) {
                    chaseView->velocity[0] = velocity.x;
                    chaseView->velocity[1] = velocity.y;
                    chaseView->velocity[2] = velocity.z;
                }
            }
            if (finite(position) && tNow != previousChaseMs) {
                previousChasePosition = position;
                previousChaseMs = tNow;
            }
        }
        {
            // P1's Back/Share steps the car camera too (Options is the game's pause menu).
            bool p1Share = false;
            const InputDevice p1Dev = protagonist_gameplay_device(primaryPad, keyboardAvailable, autoProtUsesKeyboard);
            if (p1Dev == InputDevice::Pad0 || p1Dev == InputDevice::Pad1 || p1Dev == InputDevice::Pad2 || p1Dev == InputDevice::Pad3) {
                const int slot = p1Dev == InputDevice::Pad0 ? 0 : static_cast<int>(p1Dev) - 1;
                if (padConnected[slot]) p1Share = (padStates[slot].Gamepad.wButtons & 0x0020) != 0;
            } else if (p1Dev == InputDevice::Joy0 || p1Dev == InputDevice::Joy1 || p1Dev == InputDevice::Joy2 || p1Dev == InputDevice::Joy3) {
                const int j = static_cast<int>(p1Dev) - static_cast<int>(InputDevice::Joy0);
                if (winmmPads[j].connected) p1Share = (winmmPads[j].state.dwButtons & (1u << 8)) != 0;
            }
            // A tap steps the camera, holding it pings (P1's D-pad is the game's own). T on the keyboard.
            if (p1Share && !p1PrevShare) p1ShareMs = navigating ? 0 : tNow;
            if (p1ShareMs && (p1Share ? tNow - p1ShareMs >= 400 : p1PrevShare)) {
                if (p1Share && g_pings.enabled) team_ping(0, nullptr);
                else carCamStepRequested = true;
                p1ShareMs = 0;
            }
            p1PrevShare = p1Share;
            const bool p1PingKey = p1Dev == InputDevice::Keyboard && !navigating && !key_down(kVkCtrl) && key_down('T');
            if (p1PingKey && !p1PrevPingKey) team_ping(0, nullptr);
            p1PrevPingKey = p1PingKey;
            if ((sharedVehicle || coopCam.active) && hasDisableControl)
                A::DISABLE_CONTROL_ACTION(0, joaat("INPUT_NEXT_CAMERA"), true);
            if (carCamStepRequested) {
                carCamStepRequested = false;
                if (sharedVehicle) {
                    carCamLevel = (carCamLevel + 1) % 3;
                    set_status(carCamLevel == 0 ? "Car camera: normal" : (carCamLevel == 1 ? "Car camera: pulled back"
                                                                                           : "Car camera: far"));
                } else if (coopCam.active) {
                    // Steps in from normal first, as closer is what it is mostly used for.
                    coopCam.zoomLevel = (coopCam.zoomLevel + 2) % 3;
                    static const char* const kNames[] = {"close", "normal", "far"};
                    save_coop_setting(coopIni, "camera_zoom", kNames[coopCam.zoomLevel]);
                    set_status((std::string("Camera: ") + kNames[coopCam.zoomLevel]).c_str());
                }
            }
            bool teamAimingInCar = p1Ride.aiming || driverFreeAiming;
            for (const auto& c : clones)
                if (c.wasAiming && valid(playerVehicle) && hasGetVehUsing &&
                    same(A::GET_VEHICLE_PED_IS_USING(c.actor, false), playerVehicle)) teamAimingInCar = true;
            // A teammate drives and nobody has looked around for a bit: turn the game's own camera back
            // behind the car, as it does by itself when P1 drives. If that input has no effect, our
            // own follow camera takes over while idle.
            bool idleFollow = false;
            if (sharedVehicle && !coopCam.active && carCamLevel == 0 && !teamAimingInCar && valid(playerVehicle) && hasForward &&
                hasCamRot && hasGetSeat && !same(A::GET_PED_IN_VEHICLE_SEAT(playerVehicle, kDriverSeat), player) &&
                tNow - lastLookMs > 1800 && A::GET_ENTITY_SPEED(playerVehicle) > 1.5f) {
                const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(playerVehicle);
                const Vec3 g = A::GET_GAMEPLAY_CAM_ROT(2);
                if (finite(f) && finite(g)) {
                    const float err = wrap_pi(std::atan2(-f.x, f.y) - g.z);
                    if (recentreFails >= 4 || !hasSetCtrlVal) {
                        idleFollow = true;
                    } else if (std::fabs(err) > (recentring ? 0.025f : 0.14f)) {
                        // Starts late and stops late. One threshold for both made it push and let go over and over
                        // in every bend, and the view moved in jerks.
                        recentring = true;
                        // Yaw grows to the left and the look input to the right; flipped if that proves wrong.
                        A::SET_CONTROL_VALUE_NEXT_FRAME(0, 0xA987235Fu /* INPUT_LOOK_LR */,
                            recentreStick += (-recentreSign * (err > 0.0f ? 1.0f : -1.0f) * clampf(std::fabs(err) * 0.9f, 0.12f, 0.65f) -
                                              recentreStick) * (1.0f - std::exp(-6.0f * dt)));
                        if (!recentreCheckMs) {
                            recentreCheckMs = tNow + 600;
                            recentreErr = std::fabs(err);
                        } else if (tNow >= recentreCheckMs) {
                            if (std::fabs(err) < recentreErr - 0.04f) {
                                recentreFails = 0;
                                if (!recentreLogged) api->log("story_probe: car camera re-centring works");
                                recentreLogged = true;
                            } else if (recentreErr > 0.25f) {
                                recentreSign = -recentreSign;
                                if (++recentreFails == 4)
                                    api->log("story_probe: car camera re-centring has no effect; using the follow camera while idle");
                            }
                            recentreErr = std::fabs(err);
                            recentreCheckMs = tNow + 600;
                        }
                    } else {
                        recentreCheckMs = 0;
                        recentring = false;
                        recentreStick = 0.0f;
                    }
                }
            } else {
                recentreCheckMs = 0;
                recentring = false;
                recentreStick = 0.0f;
            }
            const int level = std::max(carCamLevel, (teamAimingInCar || idleFollow) ? 1 : 0);
            if (sharedVehicle && level > 0 && !coopCam.active && valid(playerVehicle) && hasForward &&
                screenFadedIn && gameplayView && !phoneOpen) {
                const Vec3 vp = A::GET_ENTITY_COORDS(playerVehicle, true);
                const Vec3 vf = A::GET_ENTITY_FORWARD_VECTOR(playerVehicle);
                const float fl = finite(vf) ? std::hypot(vf.x, vf.y) : 0.0f;
                if (finite(vp) && fl > 0.01f) {
                    const float fx = vf.x / fl, fy = vf.y / fl;
                    const float back = idleFollow ? 7.5f : (level == 1 ? 11.0f : 18.0f);
                    const float up = idleFollow ? 2.8f : (level == 1 ? 6.0f : 12.0f);
                    const Vec3 wantPos{vp.x - fx * back, vp.y - fy * back, vp.z + up};
                    const Vec3 wantLook{vp.x + fx * 2.5f, vp.y + fy * 2.5f, vp.z + 0.6f};
                    if (!finite(rideCamPos) || dist_sq(rideCamPos, wantPos) > 60.0f * 60.0f) {
                        // Start from the game camera so switching in is a glide, not a cut.
                        const Vec3 gc = hasCamCoord ? A::GET_GAMEPLAY_CAM_COORD() : Vec3{NAN, NAN, NAN};
                        rideCamPos = finite(gc) ? gc : wantPos;
                        rideCamLook = Vec3{vp.x, vp.y, vp.z + 0.6f};
                    } else if (finite(rideCamCar) && dist_sq(rideCamCar, vp) < 12.0f * 12.0f) {
                        // Comes along with the car, and only the turning is eased. Chasing the car itself left the view
                        // further behind after a long frame than after a short one, which shook at speed.
                        const float mx = vp.x - rideCamCar.x, my = vp.y - rideCamCar.y;
                        rideCamPos.x += mx; rideCamPos.y += my;
                        rideCamLook.x += mx; rideCamLook.y += my;
                    }
                    rideCamCar = vp;
                    const float k = 1.0f - std::exp(-5.0f * dt);
                    rideCamPos = lerp_vec3(rideCamPos, wantPos, k);
                    rideCamLook = lerp_vec3(rideCamLook, wantLook, 1.0f - std::exp(-9.0f * dt));
                    Vec3 cf, cr, cu;
                    if (build_cam_basis_3d(rideCamPos, rideCamLook, cf, cr, cu)) {
                        CoopCameraView view{{{cr.x, cr.y, cr.z, 0.0f}, {cf.x, cf.y, cf.z, 0.0f},
                                             {cu.x, cu.y, cu.z, 0.0f}, {rideCamPos.x, rideCamPos.y, rideCamPos.z, 1.0f}},
                                            level == 1 ? 62.0f : 66.0f};
                        if (hasEntityVelocity) {
                            const Vec3 v = shvi::invoke<Vec3>(kGetEntityVelocity, playerVehicle.lo, playerVehicle.hi);
                            if (dispatched() && finite(v)) {
                                view.velocity[0] = v.x;   // not z: the height is eased on its own, see rideCamPos
                                view.velocity[1] = v.y;
                                view.anchorAt[0] = vp.x;
                                view.anchorAt[1] = vp.y;
                                view.anchorAt[2] = vp.z;
                                view.anchor[0] = playerVehicle.lo;
                                view.anchor[1] = playerVehicle.hi;
                            }
                        }
                        chaseView = view;
                    }
                }
            } else {
                rideCamPos = rideCamCar = Vec3{NAN, NAN, NAN};
            }
        }
        if (chaseView) {
            if (hasMovingCamera) shvi::invoke<std::int32_t>(kPublishMovingCoopView, &*chaseView);
            else shvi::invoke<std::int32_t>(kPublishCoopView, &*chaseView, static_cast<CoopCameraView*>(nullptr));
        } else if (chasePublished) {
            release_coop_view();
        }
        chasePublished = chaseView.has_value();
        {
            InputDevice vehicleDriverDev = InputDevice::None;
            if (playerInVeh && valid(playerVehicle) && A::DOES_ENTITY_EXIST(playerVehicle)) {
                const Ref wheelPed = A::GET_PED_IN_VEHICLE_SEAT(playerVehicle, kDriverSeat);
                if (valid(wheelPed) && !same(wheelPed, player)) {
                    for (const auto& c : clones) {
                        if (same(c.actor, wheelPed)) {
                            vehicleDriverDev = activeDevice(c);
                            break;
                        }
                    }
                }
            }
            const bool p1AimingVeh = hasFreeAimCheck && A::IS_PLAYER_FREE_AIMING(A::GET_PLAYER_INDEX());
            // While P1 is down, the next player standing (lowest slot) gets the camera look input.
            InputDevice downedCamDev = InputDevice::None;
            if (p1Down.active) {
                const CloneSlot* next = nullptr;
                for (const auto& c : clones) {
                    if (detaching(c.actor) || ped_is_dead(c.actor, hasIsDead, hasPedDead)) continue;
                    if (!next || c.slotId < next->slotId) next = &c;
                }
                if (next) downedCamDev = activeDevice(*next);
            }
            inputBridge.SetCameraRoute(downedCamDev != InputDevice::None
                ? vehicle_camera_route(true, false, downedCamDev)
                : (((driverFreeAiming || carWheelOpen) && playerInVeh) ? coop_input::Route::Muted   // the driver's stick is aiming a laser
                                    : vehicle_camera_route(playerInVeh, p1AimingVeh, vehicleDriverDev)));
        }
        if (useDynamicCamera && !coopCam.active && tNow >= coopCam.nextAttemptMs) {
            if (coopCam.hasPose) {
                coopCam.resume();
            } else {
                const Vec3 gcam = A::GET_GAMEPLAY_CAM_COORD();
                if (finite(gcam)) {
                    const Vec3 grot = hasCamRot ? A::GET_GAMEPLAY_CAM_ROT(2) : Vec3{};
                    coopCam.enable(groupPositions, gcam, hasCamFov ? A::GET_GAMEPLAY_CAM_FOV() : 56.0f,
                                   hasCamRot && finite(grot), grot);
                }
            }
            coopCam.nextAttemptMs = tNow + 3000;
        }
        if (coopCam.active && !coopCam.blendingOut) {
            // Prevent cinematic black horizontal bars (idle cam / cinematic cam button) during Dynamic camera.
            // Use a balanced +/- pulse every 20s and suppress reading grot on the poke ticks so the camera never jerks.
            if (hasDisableControl) {
                A::DISABLE_CONTROL_ACTION(0, joaat("INPUT_VEH_CIN_CAM"), true);
                A::DISABLE_CONTROL_ACTION(0, 0x53296B75u /* INPUT_INSPECT_ZOOM */, true);
            }
            if (hasSetCtrlVal) {
                if (idleCamPokeCounterPulse > 0) {
                    A::SET_CONTROL_VALUE_NEXT_FRAME(0, 0xA987235Fu /* INPUT_LOOK_LR */, -0.20f);
                    --idleCamPokeCounterPulse;
                } else if (cinematicView || (tNow - lastIdleCamPokeMs >= 20000)) {
                    A::SET_CONTROL_VALUE_NEXT_FRAME(0, 0xA987235Fu /* INPUT_LOOK_LR */, 0.20f);
                    idleCamPokeCounterPulse = 1;
                    idleCamSuppressTicks = 2;
                    lastIdleCamPokeMs = tNow;
                }
            }
            const bool suppressOrbit = idleCamSuppressTicks > 0;
            if (idleCamSuppressTicks > 0) --idleCamSuppressTicks;
            const bool wasRendering = coopCam.renderConfirmed;
            const bool followGameplayOrbit = gameplayView && !cinematicView && hasCamRot;
            const Vec3 grot = followGameplayOrbit ? A::GET_GAMEPLAY_CAM_ROT(2) : Vec3{};
            // Indoors when any team member is inside an interior.
            {
                bool inside = hasInteriorFromEntity && A::GET_INTERIOR_FROM_ENTITY(player) != 0;
                for (std::size_t ci = 0; !inside && hasInteriorFromEntity && ci < clones.size(); ++ci) {
                    if (valid(clones[ci].actor) && A::DOES_ENTITY_EXIST(clones[ci].actor))
                        inside = A::GET_INTERIOR_FROM_ENTITY(clones[ci].actor) != 0;
                }
                coopCam.indoor = inside;
                coopCam.hasProbe = hasRayProbe;
                coopCam.probeIgnore = player;
                if (soloClone) coopCam.probeIgnore = soloClone->actor;
                // Many buildings are part of the street map, not an "interior": a roof overhead counts too.
                RayHit roofRay;
                if (hasRayProbe && !groupPositions.empty()) {
                    const Vec3 g = groupPositions[0];
                    roofRay = ask_ray(kRayRoof, {}, Vec3{g.x, g.y, g.z + 0.5f}, Vec3{g.x, g.y, g.z + 6.0f}, 1,
                                      coopCam.probeIgnore);
                }
                if (roofRay.known && tNow >= nextRoofCheckMs) {
                    nextRoofCheckMs = tNow + 200;
                    const bool roof = roofRay.hit;
                    roofCount = roof ? std::min(roofCount + 1, 4) : std::max(roofCount - 1, 0);
                    if (roofCount >= 3) underRoof = true;
                    else if (roofCount == 0) underRoof = false;
                }
                if (underRoof && !playerInVeh) coopCam.indoor = true;
            }
            const bool lookingBehind = followGameplayOrbit && hasLookBehind && A::IS_GAMEPLAY_CAM_LOOKING_BEHIND();
            // Who turns the game camera right now: P1, or while P1 is down the next player standing.
            bool ownerLooking = false;
            {
                InputDevice owner = protagonist_gameplay_device(primaryPad, keyboardAvailable, autoProtUsesKeyboard);
                if (p1Down.active) {
                    const CloneSlot* next = nullptr;
                    for (const auto& c : clones) {
                        if (detaching(c.actor) || ped_is_dead(c.actor, hasIsDead, hasPedDead)) continue;
                        if (!next || c.slotId < next->slotId) next = &c;
                    }
                    if (next) owner = activeDevice(*next);
                }
                if (owner == InputDevice::Keyboard) {
                    ownerLooking = true;   // mouse look: no stick to check, follow the game camera
                } else if (owner == InputDevice::Pad0 || owner == InputDevice::Pad1 ||
                           owner == InputDevice::Pad2 || owner == InputDevice::Pad3) {
                    const int slot = owner == InputDevice::Pad0 ? 0 : static_cast<int>(owner) - 1;
                    if (padConnected[slot]) {
                        const auto& gp = padStates[slot].Gamepad;
                        ownerLooking = std::hypot(normalize_stick(gp.sThumbRX, kXInputRightDeadzone),
                                                  normalize_stick(gp.sThumbRY, kXInputRightDeadzone)) > 0.05f;
                    }
                } else if (owner == InputDevice::Joy0 || owner == InputDevice::Joy1 ||
                           owner == InputDevice::Joy2 || owner == InputDevice::Joy3) {
                    const int j = static_cast<int>(owner) - static_cast<int>(InputDevice::Joy0);
                    if (winmmPads[j].connected)
                        ownerLooking = std::hypot(normalize_u16_axis(winmmPads[j].state.dwZpos, 0.22f),
                                                  normalize_u16_axis(winmmPads[j].state.dwRpos, 0.22f)) > 0.05f;
                } else {
                    ownerLooking = true;   // unknown device: keep the old behaviour
                }
                if (suppressOrbit) ownerLooking = false;   // our own idle-camera nudge, not a player
            }
            // Everyone is driving, in different cars, and nobody has looked around for a bit: swing the
            // view back behind the lead car.
            if (!soloClone && !anyLook && !autoProtUsesKeyboard && tNow - lastLookMs > 2000 && hasForward) {
                bool allDriving = playerInVeh || p1Down.active;
                Ref lead = playerInVeh ? player : Ref{};
                for (std::size_t ci = 0; ci < clones.size(); ++ci) {
                    if (!valid(clones[ci].actor) || ped_is_dead(clones[ci].actor, hasIsDead, hasPedDead)) continue;
                    allDriving = allDriving && cloneInVehList[ci];
                    if (!valid(lead)) lead = clones[ci].actor;
                }
                const Ref car = allDriving && valid(lead) && hasGetVehUsing ? A::GET_VEHICLE_PED_IS_USING(lead, false) : Ref{};
                if (valid(car) && A::GET_ENTITY_SPEED(car) > 3.0f) {
                    const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(car);
                    if (finite(f) && std::hypot(f.x, f.y) > 0.1f)
                        coopCam.yawRad = wrap_rad(coopCam.yawRad + wrap_pi(std::atan2(-f.x, f.y) - coopCam.yawRad) *
                                                                     (1.0f - std::exp(-1.6f * dt)));
                }
            }
            if (soloClone) {
                CloneInput look = read_look_input(activeDevice(*soloClone));
                if (navigating || soloClone->wheelOpen) look = {};
                coopCam.soloTargets.clear();
                if (look.aim) {
                    for (const Ref ped : combat_candidates(player, clones, false)) {
                        if (!valid(ped) || is_ally_ped(ped, player, clones) || coopCam.soloTargets.size() >= 64 || g_sense.downed(ped) ||
                            !is_valid_combat_target(ped, soloClone->actor, soloPos, 60.0f, player, clones, hasIsDead, false, hasHumanPed))
                            continue;
                        const Vec3 at = npc_aim_point(ped, hasHumanPed);
                        if (!finite(at)) continue;
                        coopCam.soloTargets.push_back({ped, at, g_sense.threat(ped)});
                    }
                }
                coopCam.soloHelp = g_aimAssist != AimAssist::Off;
                coopCam.soloAssist = g_aimAssist == AimAssist::Always ||
                    (g_aimAssist == AimAssist::Firing && soloClone->lastShotMs && tNow - soloClone->lastShotMs < kAssistAfterShotMs);
                // Taking over in the middle of a fight: look where their gun already points.
                if (!coopCam.solo && look.aim && soloClone->freeAim.lastMs && tNow - soloClone->freeAim.lastMs < 500)
                    coopCam.yawRad = wrap_rad(soloClone->freeAim.lastYaw - kPi * 0.5f);
                coopCam.update_solo(soloPos, soloClone->actor, look.aimRight, look.aimUp, look.aim, dt);
            } else {
                coopCam.update(groupPositions, dt, followGameplayOrbit && finite(grot), grot, lookingBehind, ownerLooking);
            }
            if (!wasRendering && coopCam.renderConfirmed) {
                update_hud_ready(clones, true, winmmPads);
            }
        }

        Vec3 nativeCamRot{0, 0, 0};
        bool hasNativeCamRot = false;
        if (!coopCam.renderConfirmed) {
            if (hasFinalCamRot) {
                nativeCamRot = A::GET_FINAL_RENDERED_CAM_ROT(2);
                hasNativeCamRot = finite(nativeCamRot);
            }
            if (!hasNativeCamRot && hasCamRot) {
                nativeCamRot = A::GET_GAMEPLAY_CAM_ROT(2);
                hasNativeCamRot = finite(nativeCamRot);
            }
        }

        Vec3 activeCamPos = coopCam.renderConfirmed
            ? coopCam.camPos
            : (hasFinalCamCoord ? A::GET_FINAL_RENDERED_CAM_COORD()
                                : (hasCamCoord ? A::GET_GAMEPLAY_CAM_COORD()
                                               : Vec3{ppos.x, ppos.y - 6.0f, ppos.z + 2.5f}));
        Vec3 activeLookAt = coopCam.renderConfirmed
            ? coopCam.lookAt
            : Vec3{ppos.x, ppos.y, ppos.z + 0.55f};

        if (tNow - lastAiLockMs >= 1000) {
            lastAiLockMs = tNow;
            for (const auto& c : clones) {
                lock_clone_ai(c.actor, player, c.usesNpcAppearance);
            }
        }

        // Camera 2D basis shared by all clones this tick
        float camFx = 0.0f, camFy = 1.0f, camRx = 1.0f, camRy = 0.0f;
        if (coopCam.renderConfirmed) {
            coopCam.get_movement_basis(camFx, camFy, camRx, camRy);
        } else if (!hasNativeCamRot || !get_cam_rot_basis_2d(nativeCamRot, camFx, camFy, camRx, camRy)) {
            get_screen_2d_basis_from_view(activeCamPos, activeLookAt, player, hasForward, camFx, camFy, camRx, camRy);
        }

        // Team arsenal: P2-P4 carry the same kinds of guns as P1. There is no native here to give
        // one weapon, only GTA VI loadouts, so each gun group P1 has and a teammate lacks is
        // handed over as that group's loadout (once per life; a death resets it).
        if (g_exactWeapons && !clones.empty()) {
            // Exact copies of P1's weapons, plus everything this player picked or chose before dying,
            // added one at a time so each has loaded before the next is asked for.
            if (tNow >= nextArsenalCheckMs) {
                nextArsenalCheckMs = tNow + 3000;
                p1Arsenal = teamArsenal ? collect_ped_weapons(player, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn)
                                        : std::vector<std::uint32_t>{};
            }
            for (auto& ally : clones) {
                if (tNow < ally.nextGiveMs || !valid(ally.actor) || detaching(ally.actor) ||
                    !A::DOES_ENTITY_EXIST(ally.actor) || ped_is_dead(ally.actor, hasIsDead, hasPedDead)) continue;
                ally.nextGiveMs = tNow + 900;
                const auto owned = collect_ped_weapons(ally.actor, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn);
                const auto has_it = [&](std::uint32_t w) { return std::find(owned.begin(), owned.end(), w) != owned.end(); };
                if (ally.arrivingWeapon && tNow >= ally.arrivingMs) {
                    const bool arrived = has_it(ally.arrivingWeapon) || has_it(ally.arrivingBase);
                    if (arrived) grant_ammo_to_ped(ally.actor, ally.arrivingBase, hasSetAmmoByType, hasRecAmmo, false);
                    for (auto& t : ally.giveTries) if (arrived && t.weapon == ally.arrivingWeapon) t.count = 2;
                    const std::string name = weapon_label(ally.arrivingWeapon, hasWpnGroup);
                    char msg[200];
                    std::snprintf(msg, sizeof(msg), "story_probe: %s weapon %08X (%s) %s, owns %d", coop_menu::slot_tag(ally.slotId),
                                  ally.arrivingWeapon, name.c_str(), arrived ? "arrived" : "did NOT arrive",
                                  static_cast<int>(owned.size()));
                    api->log(msg);
                    if (!arrived && ally.arrivingPickup) {
                        ally.toast = "Could not carry: " + name;
                        ally.toastWeapon = ally.arrivingWeapon;
                        ally.toastUntilMs = tNow + 3000;
                    }
                    ally.arrivingWeapon = 0;
                    ally.arrivingPickup = false;
                }
                if (owned.empty()) {   // died and lost everything: hand it all over again
                    if (!ally.giveTries.empty() && tNow - ally.giveClearedMs > 8000) {
                        ally.giveTries.clear();
                        ally.wholeSetTried = false;
                        ally.giveClearedMs = tNow;
                    }
                }
                if (ally.arrivingWeapon) continue;
                std::vector<std::uint32_t> want = ally.extraWeapons;
                for (const std::uint32_t w : p1Arsenal) push_unique_weapon(want, w);
                for (const std::uint32_t w : want) {
                    if (has_it(w) || w == 0xAFEF2A99u) continue;
                    auto tried = std::find_if(ally.giveTries.begin(), ally.giveTries.end(),
                                              [w](const auto& t) { return t.weapon == w; });
                    if (tried == ally.giveTries.end()) tried = ally.giveTries.insert(ally.giveTries.end(), {w, 0});
                    if (tried->count >= 2) continue;
                    ++tried->count;
                    const std::uint32_t keep = clone_current_weapon(ally.actor, hasGetCurWpn, hasHeldWpn);
                    // Replacing the whole set is worth one try per life, not one per gun.
                    const bool whole = !ally.wholeSetTried;
                    std::vector<std::uint32_t> set = owned;
                    for (const std::uint32_t other : want) push_unique_weapon(set, other);
                    const std::uint32_t equip = give_exact_weapon(ally.actor, w, {}, whole ? &set : nullptr);
                    if (!equip) {
                        ally.wholeSetTried = true;
                        tried->count = 2;
                        char msg[128];
                        std::snprintf(msg, sizeof(msg), "story_probe: %s weapon %08X could not be given", coop_menu::slot_tag(ally.slotId), w);
                        api->log(msg);
                        continue;
                    }
                    ally.armed = true;
                    ally.arrivingWeapon = w;
                    ally.arrivingBase = equip;
                    ally.arrivingMs = tNow + 2500;
                    grant_ammo_to_ped(ally.actor, equip, hasSetAmmoByType, hasRecAmmo, false);
                    if (hasSetWeapon && is_firearm_weapon(keep) && keep != 0xAFEF2A99u)
                        A::SET_CURRENT_PED_WEAPON(ally.actor, keep, true, 0, false, false, 4);
                    break;
                }
            }
        } else if (teamArsenal && hasGiveWpnCol && hasWpnGroup && !clones.empty() && tNow >= nextArsenalCheckMs) {
            nextArsenalCheckMs = tNow + 3000;
            static const std::array<std::uint32_t, 6> kGroups{joaat("GROUP_PISTOL"), joaat("GROUP_SMG"),
                joaat("GROUP_SHOTGUN"), joaat("GROUP_RIFLE"), joaat("GROUP_MG"), joaat("GROUP_MELEE")};
            const auto group_bit = [&](std::uint32_t weapon) -> std::uint32_t {
                const std::uint32_t g = A::GET_WEAPONTYPE_GROUP(weapon);
                for (std::size_t k = 0; k < kGroups.size(); ++k) if (g == kGroups[k]) return 1u << k;
                return 0u;
            };
            std::uint32_t p1Groups = 0;
            std::vector<std::uint32_t> p1Example(kGroups.size(), 0);
            for (const std::uint32_t w : collect_ped_weapons(player, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn)) {
                const std::uint32_t bit = group_bit(w);
                if (!bit) continue;
                p1Groups |= bit;
                for (std::size_t k = 0; k < kGroups.size(); ++k) if (bit == (1u << k)) p1Example[k] = w;
            }
            for (auto& ally : clones) {
                if (!valid(ally.actor) || detaching(ally.actor) || !A::DOES_ENTITY_EXIST(ally.actor) ||
                    ped_is_dead(ally.actor, hasIsDead, hasPedDead)) continue;
                std::uint32_t ownedGroups = 0;
                const auto owned = collect_ped_weapons(ally.actor, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn);
                for (const std::uint32_t w : owned) ownedGroups |= group_bit(w);
                if (owned.empty()) ally.arsenalGiven = 0;   // lost everything (died): start over
                const std::uint32_t missing = p1Groups & ~ownedGroups & ~ally.arsenalGiven;
                if (!missing) continue;
                const std::uint32_t keep = clone_current_weapon(ally.actor, hasGetCurWpn, hasHeldWpn);
                std::string got;
                for (std::size_t k = 0; k < kGroups.size(); ++k) {
                    if (!(missing & (1u << k))) continue;
                    A::_GIVE_WEAPON_COLLECTION_TO_PED(ally.actor, loadout_for_weapon_group(p1Example[k], hasWpnGroup),
                                                      0x066532DDu);
                    ally.arsenalGiven |= 1u << k;
                    if (!got.empty()) got += ", ";
                    got += weapon_label(p1Example[k], hasWpnGroup);
                }
                ally.armed = true;
                if (hasSetWeapon && keep && keep != 0xAFEF2A99u)
                    A::SET_CURRENT_PED_WEAPON(ally.actor, keep, true, 0, false, false, 4);
                const std::string msg = std::string(coop_menu::slot_tag(ally.slotId)) + " got weapons like P1's: " + got;
                set_status(msg.c_str());
                api->log(("story_probe: " + msg).c_str());
            }
        }

        // Delayed weapon sync after a clone shares a ground pickup with the protagonist
        if (pendingTeamWeaponSyncAtMs && tNow >= pendingTeamWeaponSyncAtMs) {
            pendingTeamWeaponSyncAtMs = 0;
            const auto protWeapons = collect_ped_weapons(player, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn);
            for (auto& ally : clones) {
                for (const std::uint32_t w : protWeapons) push_unique_weapon(ally.extraWeapons, w);
            }
        }

        // Native camera keeps its own aim and movement. Only route an explicit clone target
        // through the assisted shot when Friendly Fire is enabled.
        const bool protOnFoot = valid(player) && (!hasInVeh || !A::IS_PED_IN_ANY_VEHICLE(player, false, false, true));
        const bool protDeadNow = valid(player) && ((hasIsDead && A::IS_ENTITY_DEAD(player)) ||
                                                   (hasPedDead && A::IS_PED_DEAD_OR_DYING(player, true)));
        const std::uint32_t protCurWpn = valid(player)
            ? clone_current_weapon(player, hasGetCurWpn, hasHeldWpn) : 0;
        TeamAimFrame teamFrame{hasBoneIndex && hasBonePos};
        const auto target_aim_point = [&](Ref target) {
            return team_aim(target, player, clones, friendlyFireEnabled)
                ? teamFrame.resolve(target) : npc_aim_point(target, hasHumanPed);
        };
        const auto aimed_at = [&](Ref on) {
            if (!valid(on) || !A::DOES_ENTITY_EXIST(on)) return AimedAt::Nobody;
            if (!A::IS_ENTITY_A_PED(on)) {   // a car counts as its driver
                static const bool canAsk = has("IS_ENTITY_A_VEHICLE") && has("GET_PED_IN_VEHICLE_SEAT");
                if (!canAsk || !A::IS_ENTITY_A_VEHICLE(on)) return AimedAt::Nobody;
                on = A::GET_PED_IN_VEHICLE_SEAT(on, kDriverSeat);
                if (!valid(on) || !A::DOES_ENTITY_EXIST(on)) return AimedAt::Nobody;
            }
            if (is_ally_ped(on, player, clones, Ref{}) || (hasIsDead && A::IS_ENTITY_DEAD(on))) return AimedAt::Nobody;
            return g_sense.threat(on) ? AimedAt::Enemy : AimedAt::Person;
        };
        // Teammates get their body; everybody else a spot that puts them down.
        const auto shot_point = [&](Ref self, Ref target, Vec3 from) {
            return team_aim(target, player, clones, friendlyFireEnabled) ? teamFrame.resolve(target)
                : g_vitals.spot(self, target, npc_aim_point(target, hasHumanPed), from, tNow, g_vitals.shotgun(self));
        };
        const auto save_aim = [&](const char* tag, const FreeAim& fa) {
            save_coop_setting(coopIni, std::string("aim_") + tag, fa.picked ? "free" : "lock");
        };
        if (hasWpnGroup && valid(player))
            g_vitals.chest_only(player, protCurWpn && A::GET_WEAPONTYPE_GROUP(protCurWpn) == joaat("GROUP_SHOTGUN"));
        protCombat.freeAim.laser = protCombat.freeAim.mark = false;
        const auto spare_team = [&](Ref ped) {
            return !friendlyFireEnabled && (same(ped, player) || is_ally_ped(ped, player, clones, Ref{}));
        };
        g_targets.player = player;
        g_targets.team.clear();
        for (const auto& c : clones) g_targets.team.push_back(c.actor);
        for (const auto& c : corpses) g_targets.team.push_back(c.actor);
        if (g_targets.refusedMs && tNow - g_targets.refusedMs < 1000) {
            static std::uint64_t toldMs = 0;
            if (tNow - toldMs > 4000) {
                toldMs = tNow;
                const auto who = std::find_if(clones.begin(), clones.end(), [&](const CloneSlot& c) { return same(c.actor, g_targets.refused); });
                const std::string line = std::string(who == clones.end() ? "P1" : coop_menu::slot_tag(who->slotId)) + ": can't shoot them";
                api->log(("story_probe: shot held back, " + line).c_str());
                set_status(line.c_str());
            }
        }
        if (!same(p1Gun.actor, player)) {
            p1Gun.reload = {};
            p1Gun.actor = player;
            p1Gun.pendingShot = {};
            p1Gun.followUps.clear();
            p1Gun.reloadUntilMs = 0;
        }
        g_sense.wanted = g_sense.groups && valid(player) ? A::GET_PLAYER_WANTED_LEVEL(player) : 0;
        // Time the shots the game fires itself: the people around, and P1 when the mod is not pulling the trigger.
        if (g_rates.available) {
            int watched = 0;
            for (const auto& s : g_armedPeds) {
                if (tNow - s.ms > 8000 || watched >= 32 || is_ally_ped(s.ped, player, clones, Ref{})) continue;
                ++watched;
                g_rates.watch(s.ped, s.weapon, hasWpnGroup);
            }
            if (tNow - p1Gun.lastShotMs > 1500) g_rates.watch(player, protCurWpn, hasWpnGroup);
            else g_rates.forget(player);
        }
        p1Ammo.restoreStock = infiniteAmmo;
        follow_reload(p1Gun, p1Ammo, tNow);
        if (p1Gun.pendingShot.type) observe_clone_shot(p1Gun, p1Ammo, true, tNow);
        if (!p1Gun.followUps.empty()) settle_follow_ups(p1Gun, hasApplyDmg, tNow, spare_team);
        // P1's gun fires for real, like P2-P4's. Shots at a teammate keep the old ownerless bullet.
        const auto p1_fire = [&](std::uint32_t weapon, Vec3 at, std::uint64_t& lastMs, bool atTeam, const Vec3* from, Ref victim = {}) {
            if (atTeam) {
                fire_assisted_bullet(playerOrigin, player, weapon, at, lastMs, tNow, hasWpnGroup, hasShootIgnore,
                                     hasShootBullet, true, from);
                return;
            }
            fire_clone_weapon(p1Gun, weapon, at, tNow, hasWpnGroup, hasMaxClip, hasReload, hasWpnEnt, hasShootIgnore,
                              hasShootBullet, p1Ammo, true, victim, from, from == nullptr);
        };
        bool p1LookFrozenNow = false;
        const bool canAim = !p1Down.active && !boarding.pending() && !navigating && !g_demoTarget && !appearanceRequest &&
                                         protOnFoot && !protDeadNow && finite(ppos) &&
                                         supports_player_aim(protCurWpn, hasGunCheck, hasBinocularCheck);
        bool wantPlayerPose = false;
        // The mod draws P1's crosshair in the shared view; the game's own in the middle only confuses.
        if (hasHideReticle && coopCam.active && !coopCam.solo && (protCombat.wasAiming || p1Ride.aiming || tNow < protCombat.freeAimUntil)) {
            const int hidden = shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_HIDE_RETICLE"), std::int32_t{400});
            if (hidden > 0 && !reticleLogged) {
                reticleLogged = true;
                api->log("story_probe: the game's own crosshair is being hidden while P1 aims");
            }
        }
        // P1 riding with a teammate at the wheel: hold aim to lock onto the nearest threat in any
        // direction (behind too) instead of fighting the car camera; fire shoots at it.
        {
            bool rideAim = false, rideFire = false, swL = false, swR = false, r3 = false;
            float rStickR = 0.0f, rStickU = 0.0f, lStickR = 0.0f, lStickF = 0.0f;
            p1Ride.fa.laser = false;
            const bool riding = passengerLockOn && !protOnFoot && !protDeadNow && !p1Down.active && !navigating &&
                playerInVeh && valid(playerVehicle) && hasGetSeat && finite(ppos) && !menu.IsOpen() &&
                is_ally_ped(A::GET_PED_IN_VEHICLE_SEAT(playerVehicle, kDriverSeat), player, clones, player);
            if (riding) {
                const auto dev = protagonist_gameplay_device(primaryPad, keyboardAvailable, autoProtUsesKeyboard);
                if (dev == InputDevice::Keyboard) {
                    rideAim = key_down(kVkRButton);
                    rideFire = key_down(kVkLButton);
                    swL = key_down('Q');
                    swR = key_down('E');
                    r3 = key_down(0x04 /* VK_MBUTTON */);
                    lStickR = (key_down(kVkD) ? 1.0f : 0.0f) - (key_down(kVkA) ? 1.0f : 0.0f);
                    lStickF = (key_down(kVkW) ? 1.0f : 0.0f) - (key_down(kVkS) ? 1.0f : 0.0f);
                } else if (dev == InputDevice::Pad0 || dev == InputDevice::Pad1 ||
                           dev == InputDevice::Pad2 || dev == InputDevice::Pad3) {
                    const int slot = dev == InputDevice::Pad0 ? 0 : static_cast<int>(dev) - 1;
                    if (padConnected[slot]) {
                        const auto& gp = padStates[slot].Gamepad;
                        rideAim = gp.bLeftTrigger > 60;
                        rideFire = gp.bRightTrigger > 80;
                        swL = (gp.wButtons & kXInputLeftShoulder) != 0;
                        swR = (gp.wButtons & kXInputRightShoulder) != 0;
                        r3 = (gp.wButtons & kXInputRightThumb) != 0;
                        rStickR = normalize_stick(gp.sThumbRX, kXInputRightDeadzone);
                        rStickU = normalize_stick(gp.sThumbRY, kXInputRightDeadzone);
                        lStickR = normalize_stick(gp.sThumbLX, kXInputLeftDeadzone);
                        lStickF = normalize_stick(gp.sThumbLY, kXInputLeftDeadzone);
                    }
                } else if (dev == InputDevice::Joy0 || dev == InputDevice::Joy1 ||
                           dev == InputDevice::Joy2 || dev == InputDevice::Joy3) {
                    const int j = static_cast<int>(dev) - static_cast<int>(InputDevice::Joy0);
                    if (winmmPads[j].connected) {
                        const auto b = winmmPads[j].state.dwButtons;
                        rideAim = (b & (1u << 6)) != 0;
                        rideFire = (b & (1u << 7)) != 0;
                        swL = (b & (1u << 4)) != 0;
                        swR = (b & (1u << 5)) != 0;
                        r3 = (b & (1u << 11)) != 0;
                        rStickR = normalize_u16_axis(winmmPads[j].state.dwZpos, 0.22f);
                        rStickU = -normalize_u16_axis(winmmPads[j].state.dwRpos, 0.22f);
                        lStickR = normalize_u16_axis(winmmPads[j].state.dwXpos, 0.22f);
                        lStickF = -normalize_u16_axis(winmmPads[j].state.dwYpos, 0.22f);
                    }
                }
            }
            const int sw = (swR && !p1Ride.prevSwitchR) ? 1 : ((swL && !p1Ride.prevSwitchL) ? -1 : 0);
            p1Ride.prevSwitchL = swL;
            p1Ride.prevSwitchR = swR;
            const bool r3Click = r3 && !p1Ride.prevR3;
            p1Ride.prevR3 = r3;
            if (!riding) p1Ride.fa.on = false;
            if (!riding) p1Ride.lockMode = false;
            if (riding && r3Click && gameCarAim) {
                p1Ride.lockMode = !p1Ride.lockMode;
                p1Ride.lock = {};
                set_status(p1Ride.lockMode ? "P1 car lock-on (R3 for the game's own aim)"
                                           : "P1 car aim: right stick aims, the laser shows where (R3 for lock-on)");
            } else if (riding && r3Click) {
                p1Ride.lockMode = !p1Ride.lockMode;
                p1Ride.lock = {};
                p1Ride.fa.on = false;
                set_status(p1Ride.lockMode ? "P1 lock-on (R3 for free aim)"
                                           : "P1 free aim: right stick aims the laser (R3 to lock on)");
            }
            // Free aim is what L2 does in a car; each new aim starts where the camera looks.
            if (riding && rideAim && !gameCarAim && !p1Ride.lockMode && (!p1Ride.fa.on || !p1Ride.aimStartMs))
                p1Ride.fa.start(camFx, camFy);
            // P1 gets the same seated aim task P2-P4 use: the arm and gun follow the point it is given.
            // (TASK_DRIVE_BY ends at once when the target is beyond its range argument, which the mod
            // used to pass as 5 cm while only aiming, so P1 never left the idle pose.) Re-issued only
            // when the aim has moved, as each new task blends in again.
            const auto ride_weapon = [&]() -> std::uint32_t {
                std::uint32_t wpn = protCurWpn;
                if (!is_firearm_weapon(wpn) && hasBestWpn) wpn = A::GET_BEST_PED_WEAPON(player, false, true);
                if (is_firearm_weapon(wpn) && !is_firearm_weapon(protCurWpn) && !p1Ride.armed && hasSetWeapon) {
                    A::SET_CURRENT_PED_WEAPON(player, wpn, true, 0, false, false, 4);
                    p1Ride.armed = true;
                }
                return wpn;
            };
            const auto drive_by = [&](Ref lock, Vec3 at, bool fire, float yaw, float pitch) {
                if (!(valid(lock) ? hasVehAimPed : hasVehAimCoord) || !finite(at)) return;
                const bool moved = !valid(lock) && (std::fabs(wrap_pi(yaw - p1Ride.driveByYaw)) > 0.10f ||
                                                    std::fabs(pitch - p1Ride.driveByPitch) > 0.10f);
                const bool fresh = !p1Ride.driveBy || !same(lock, p1Ride.driveByLock);
                const std::uint64_t since = tNow - p1Ride.lastTaskMs;
                if (!fresh && !(moved && since >= 250) && since < 1500) return;
                if (valid(lock)) A::TASK_VEHICLE_AIM_AT_PED(player, lock);
                else A::TASK_VEHICLE_AIM_AT_COORD(player, at);
                p1Ride.driveBy = true;
                p1Ride.driveByFire = fire;
                p1Ride.driveByLock = lock;
                p1Ride.driveByYaw = yaw;
                p1Ride.driveByPitch = pitch;
                p1Ride.lastTaskMs = tNow;
            };
            // Shots leave from just outside the car, so firing behind does not hit our own car.
            const auto car_exit = [&](Vec3 head, Vec3 to) -> Vec3 {
                const float dx = to.x - head.x, dy = to.y - head.y, dz = to.z - head.z;
                const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (!(len > 0.5f)) return head;
                const Vec3 dir{dx / len, dy / len, dz / len};
                Vec3 start{head.x + dir.x * 0.6f, head.y + dir.y * 0.6f, head.z + dir.z * 0.6f};
                if (hasRayProbe) {
                    const float back = std::min(len, 7.0f);
                    const Vec3 far{head.x + dir.x * back, head.y + dir.y * back, head.z + dir.z * back};
                    const RayHit r = ask_ray(kRayCarExit, player, far, head, 2, Ref{});
                    if (r.hit && same(r.entity, playerVehicle))
                        start = Vec3{r.at.x + dir.x * 0.3f, r.at.y + dir.y * 0.3f, r.at.z + dir.z * 0.3f};
                }
                return start;
            };
            const Vec3 rideHead{ppos.x, ppos.y, ppos.z + 0.75f};
            const bool doingDriveBy = riding && rideAim && hasDoingDriveBy && A::IS_PED_DOING_DRIVEBY(player);
            if (riding && rideAim && !p1Ride.driveByLogged && tNow - p1Ride.aimStartMs > 1200 && p1Ride.aimStartMs) {
                p1Ride.driveByLogged = true;
                char aimMsg[160];
                std::snprintf(aimMsg, sizeof(aimMsg), "story_probe: P1 car aim: pose %s after 1.2 s (mode=%s weapon=%08X held=%08X)",
                              doingDriveBy ? "ON" : "NOT on", gameCarAim ? "game" : (p1Ride.lockMode ? "lock" : "free"),
                              ride_weapon(), protCurWpn);
                api->log(aimMsg);
            }
            if (riding && rideAim && !p1Ride.aimStartMs) p1Ride.aimStartMs = tNow;
            if (!(riding && rideAim)) p1Ride.aimStartMs = 0;
            if (riding && rideAim && gameCarAim && !p1Ride.lockMode) {
                // The game's own passenger aim (its real aim and shooting poses and bullets): we only
                // leave its inputs alone, keep the camera pulled back, and draw a laser where the game
                // aims (along its gameplay camera, which the right stick turns; it is not the camera
                // shown, so the laser is how you see where you are aiming).
                p1Ride.lock = {};
                p1Ride.aiming = true;
                const std::uint32_t wpn = ride_weapon();
                const Vec3 grot = hasCamRot ? A::GET_GAMEPLAY_CAM_ROT(2) : Vec3{NAN, NAN, NAN};
                if (finite(grot)) {
                    const float yaw = grot.z * (kPi / 180.0f), pitch = grot.x * (kPi / 180.0f);
                    p1Ride.fa.yaw = std::atan2(std::cos(yaw), -std::sin(yaw));
                    p1Ride.fa.pitch = clampf(pitch, -0.7f, 0.6f);
                    Vec3 aimPos = update_free_aim(p1Ride.fa, playerVehicle, rideHead, 0.0f, 0.0f, dt, hasRayProbe);
                    const Ref on = free_aim_target(p1Ride.fa, rideHead, player, player, clones, hasIsDead, friendlyFireEnabled, 7.0f);
                    p1Ride.fa.helped = on;
                    if (valid(on))
                        if (const Vec3 at = shot_point(player, on, rideHead); finite(at)) p1Ride.fa.helpAt = aimPos = at;
                    // The game fires this one itself; make its near misses count like everybody else's shots.
                    if (rideFire && doingDriveBy && valid(on) && is_firearm_weapon(wpn) && hasPedShooting && A::IS_PED_SHOOTING(player)) {
                        const int every = g_rates.interval(wpn, hasWpnGroup);
                        if (p1Gun.followUps.size() < 16 && p1Gun.fireClock.due(wpn, tNow, every)) {
                            p1Gun.fireClock.fired(tNow, every);
                            p1Gun.followUps.push_back({on, A::GET_ENTITY_HEALTH(on),
                                shot_damage(wpn, std::sqrt(dist_sq(rideHead, aimPos)), hasWpnGroup), wpn, tNow + kFollowUpMs});
                        }
                    }
                    const Vec3 from = car_exit(rideHead, aimPos);   // asked all the time, so it is known by the first shot
                    // Our own shots only while the game is not shooting for P1 (not in the pose yet).
                    if (rideFire && !doingDriveBy && is_firearm_weapon(wpn) && finite(aimPos) &&
                        tNow - p1Ride.aimStartMs > 500) {
                        p1_fire(wpn, aimPos, p1Ride.lastShotMs, false, &from, on);
                    }
                }
            } else if (riding && rideAim && p1Ride.fa.on && !gameCarAim) {
                // Free aim from the car: the laser goes where the right stick puts it, behind included.
                if (hasDisableControl) {
                    for (const char* input : {"INPUT_AIM", "INPUT_ATTACK", "INPUT_VEH_AIM", "INPUT_VEH_ATTACK",
                                              "INPUT_VEH_PASSENGER_AIM", "INPUT_VEH_PASSENGER_ATTACK", "INPUT_LOOK_LR",
                                              "INPUT_LOOK_UD"})
                        A::DISABLE_CONTROL_ACTION(0, joaat(input), true);
                }
                p1Ride.lock = {};
                // The laser ignores our own car (it used to stop on the seats and boot when aimed behind).
                turn_with_car(p1Ride.fa, playerVehicle, tNow);
                steer_by_stick(p1Ride.fa, lStickR, lStickF, dt);
                p1Ride.fa.assist = assist_for(rideFire, p1Ride.fa.firedMs, tNow);
                Vec3 aimPos = update_free_aim(p1Ride.fa, playerVehicle, rideHead, rStickR, rStickU, dt, hasRayProbe,
                                              free_aim_friction(p1Ride.fa, rideHead, player, player, clones, hasIsDead, friendlyFireEnabled));
                aimPos = help_free_aim(p1Ride.fa, aimPos, rideHead, player, std::max(std::hypot(rStickR, rStickU), std::hypot(lStickR, lStickF)), dt, player, clones,
                                       hasIsDead, friendlyFireEnabled, 8.0f);
                const std::uint32_t wpn = ride_weapon();
                const bool fire = rideFire && is_firearm_weapon(wpn) &&
                    !g_targets.blocks_shot(player, Vec3{NAN, NAN, NAN}, aimPos, p1Ride.fa.onEntity);
                drive_by(Ref{}, aimPos, fire, p1Ride.fa.yaw, p1Ride.fa.pitch);
                p1Ride.aiming = true;
                const Vec3 from = car_exit(rideHead, aimPos);
                if (fire && finite(aimPos)) {
                    p1_fire(wpn, aimPos, p1Ride.lastShotMs, false, &from, p1Ride.fa.helped);
                }
            } else if (riding && rideAim && (!gameCarAim || p1Ride.lockMode)) {
                const Ref prev = p1Ride.lock;
                if (p1Ride.stickPick.turned(lStickR, lStickF)) {
                    const Ref there = pick_ride_target_toward(player, ppos, wrap_pi(car_yaw(playerVehicle) - p1Ride.stickPick.at),
                                                              player, clones, friendlyFireEnabled, hasIsDead);
                    if (valid(there)) p1Ride.lock = p1Ride.stickPick.chosen = there;
                }
                p1Ride.lock = pick_ride_target(player, ppos, p1Ride.lock, sw, player, clones, friendlyFireEnabled,
                                               hasIsDead, (p1Ride.aimStartMs == tNow && !valid(p1Ride.lock)) || r3Click, &p1Ride.lockAt,
                                               same(p1Ride.lock, p1Ride.stickPick.chosen));
                if (valid(p1Ride.lock)) {
                    if (hasDisableControl) {
                        for (const char* input : {"INPUT_AIM", "INPUT_ATTACK", "INPUT_VEH_AIM", "INPUT_VEH_ATTACK",
                                                  "INPUT_VEH_PASSENGER_AIM", "INPUT_VEH_PASSENGER_ATTACK",
                                                  "INPUT_SELECT_WEAPON"})
                            A::DISABLE_CONTROL_ACTION(0, joaat(input), true);
                    }
                    (void)prev;
                    const std::uint32_t wpn = ride_weapon();
                    const bool fire = rideFire && is_firearm_weapon(wpn);
                    const Vec3 aimPos = shot_point(player, p1Ride.lock, rideHead);
                    drive_by(p1Ride.lock, aimPos, fire, 0.0f, 0.0f);
                    p1Ride.aiming = true;
                    const Vec3 from = car_exit(rideHead, aimPos);
                    if (fire && finite(aimPos)) {
                        p1_fire(wpn, aimPos, p1Ride.lastShotMs, team_aim(p1Ride.lock, player, clones, friendlyFireEnabled), &from, p1Ride.lock);
                    }
                }
            } else {
                if (p1Ride.driveBy && hasClearTask && valid(player) && !protDeadNow)
                    A::CLEAR_PED_TASKS(player, false, false);
                p1Ride.aiming = false;
                p1Ride.driveBy = false;
                p1Ride.armed = false;
                p1Ride.lock = {};
            }
        }
        if (canAim && coopCam.active) {
            // Suppress native aim/attack inputs & player firing while Dynamic camera is active:
            // eliminates the white center crosshair, stops the native aim cam from pointing at the sky,
            // and prevents stray native bullets.
            if (hasDisableControl) {
                A::DISABLE_CONTROL_ACTION(0, 0xF84FA74Fu /* INPUT_AIM */, true);
                A::DISABLE_CONTROL_ACTION(0, 0x07CE1E61u /* INPUT_ATTACK */, true);
                A::DISABLE_CONTROL_ACTION(0, 0x406ADFAEu /* INPUT_ACCURATE_AIM */, true);
                A::DISABLE_CONTROL_ACTION(0, 0xF8982F00u /* INPUT_INTERACT_LOCKON */, true);
            }
        }
        if (!coopCam.active) {
            // The game's own camera: the game's own aiming, with nothing of ours on top.
            protCombat.freeAim.on = false;
            protCombat.aimLock = {};
        }
        if (canAim && (coopCam.active || (friendlyFireEnabled && anyCloneUp))) {
            float pMoveFwd = 0.0f, pMoveRight = 0.0f;
            float pStickR = 0.0f, pStickU = 0.0f;
            bool pAimInput = false;
            bool pFireInput = false;
            const auto protActiveDev = protagonist_gameplay_device(primaryPad, keyboardAvailable, autoProtUsesKeyboard);
            protCombat.usingKeyboard = (protActiveDev == InputDevice::Keyboard);
            bool switchLeftDown = false, switchRightDown = false;
            bool pL3Down = false, pR3Down = false;
            if (protActiveDev == InputDevice::Keyboard) {
                const bool ctrl = key_down(kVkCtrl);
                pMoveFwd = (key_down(kVkW) ? 1.0f : 0.0f) - (key_down(kVkS) ? 1.0f : 0.0f);
                pMoveRight = (key_down(kVkD) ? 1.0f : 0.0f) - (key_down(kVkA) ? 1.0f : 0.0f);
                pAimInput = !ctrl && key_down(kVkRButton);
                pFireInput = !ctrl && key_down(kVkLButton);
                switchLeftDown = !ctrl && key_down('Q');
                switchRightDown = !ctrl && key_down('E');
                pR3Down = !ctrl && key_down(0x04 /* VK_MBUTTON */);
            } else if (protActiveDev == InputDevice::Pad0 || protActiveDev == InputDevice::Pad1 ||
                       protActiveDev == InputDevice::Pad2 || protActiveDev == InputDevice::Pad3) {
                const int slot = protActiveDev == InputDevice::Pad0 ? 0 : static_cast<int>(protActiveDev) - 1;
                if (padConnected[slot]) {
                    const auto& gp = padStates[slot].Gamepad;
                    pMoveRight = normalize_stick(gp.sThumbLX, kXInputLeftDeadzone);
                    pMoveFwd = normalize_stick(gp.sThumbLY, kXInputLeftDeadzone);
                    pStickR = normalize_stick(gp.sThumbRX, kXInputRightDeadzone);
                    pStickU = normalize_stick(gp.sThumbRY, kXInputRightDeadzone);
                    pAimInput = gp.bLeftTrigger > 60;
                    pFireInput = gp.bRightTrigger > 80;
                    switchLeftDown = (gp.wButtons & kXInputLeftShoulder) != 0;
                    switchRightDown = (gp.wButtons & kXInputRightShoulder) != 0;
                    pL3Down = (gp.wButtons & kXInputLeftThumb) != 0;
                    pR3Down = (gp.wButtons & kXInputRightThumb) != 0;
                }
            } else if (protActiveDev == InputDevice::Joy0 || protActiveDev == InputDevice::Joy1 ||
                       protActiveDev == InputDevice::Joy2 || protActiveDev == InputDevice::Joy3) {
                const int j = static_cast<int>(protActiveDev) - static_cast<int>(InputDevice::Joy0);
                if (winmmPads[j].connected) {
                    pMoveRight = normalize_u16_axis(winmmPads[j].state.dwXpos, 0.22f);
                    pMoveFwd = -normalize_u16_axis(winmmPads[j].state.dwYpos, 0.22f);
                    pStickR = normalize_u16_axis(winmmPads[j].state.dwZpos, 0.22f);
                    pStickU = -normalize_u16_axis(winmmPads[j].state.dwRpos, 0.22f);
                    pAimInput = (winmmPads[j].state.dwButtons & (1u << 6)) != 0;
                    pFireInput = (winmmPads[j].state.dwButtons & (1u << 7)) != 0;
                    switchLeftDown = (winmmPads[j].state.dwButtons & (1u << 4)) != 0;
                    switchRightDown = (winmmPads[j].state.dwButtons & (1u << 5)) != 0;
                    pL3Down = (winmmPads[j].state.dwButtons & (1u << 10)) != 0;
                    pR3Down = (winmmPads[j].state.dwButtons & (1u << 11)) != 0;
                }
            }
            int manualSwitchDir =
                (switchRightDown && !protCombat.prevSwitchRight) ? 1 :
                ((switchLeftDown && !protCombat.prevSwitchLeft) ? -1 : 0);
            protCombat.prevSwitchLeft = switchLeftDown;
            protCombat.prevSwitchRight = switchRightDown;
            bool pCrouchClick = false, pFreeAimClick = false;
            protCombat.clicks.update(pL3Down, pR3Down, pCrouchClick, pFreeAimClick);
            protCombat.freeAim.laser = protCombat.freeAim.mark = false;
            if (pFreeAimClick && coopCam.active && !navigating) {
                if (protCombat.freeAim.picked) {
                    protCombat.freeAim.on = protCombat.freeAim.picked = false;
                    save_aim("P1", protCombat.freeAim);
                    set_status("P1 auto aim (R3 for the laser)");
                } else {
                    float fx = camFx, fy = camFy;
                    const Vec3 tp = valid(protCombat.aimLock) ? A::GET_ENTITY_COORDS(protCombat.aimLock, true) : Vec3{};
                    if (valid(protCombat.aimLock) && finite(tp) && std::hypot(tp.x - ppos.x, tp.y - ppos.y) > 0.5f) {
                        fx = tp.x - ppos.x;
                        fy = tp.y - ppos.y;
                    } else if (hasForward) {
                        const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(player);
                        if (finite(f) && std::hypot(f.x, f.y) > 0.01f) { fx = f.x; fy = f.y; }
                    }
                    if (!protCombat.freeAim.on) protCombat.freeAim.start(fx, fy);   // else from where the crosshair is
                    protCombat.freeAim.picked = true;
                    save_aim("P1", protCombat.freeAim);
                    protCombat.freeAimUp = protCombat.wasAiming;
                    protCombat.aimLock = {};
                    set_status("P1 free aim with the laser (R3 for auto aim)");
                }
            }

            if (!coopCam.active) {
                if (protCombat.wasAiming && hasClearTask) A::CLEAR_PED_TASKS(player, false, false);
                protCombat.wasAiming = false;
                protCombat.aimLock = {};
                if (pAimInput && gameplayView && coop_input::GameHasFocus()) {
                    const auto index = A::GET_PLAYER_INDEX();
                    Ref target{};
                    const bool acquired =
                        (hasAimedEntity && A::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(index, shvi_p2u(&target))) ||
                        (hasPlayerTarget && A::GET_PLAYER_TARGET_ENTITY(index, shvi_p2u(&target))) ||
                        (hasInteractionTarget && A::GET_PLAYER_INTERACTION_TARGET_ENTITY(
                            index, shvi_p2u(&target), false, false));
                    if (acquired && is_live_clone_target(target, clones) &&
                        is_valid_combat_target(target, player, ppos, 45.0f, player, clones, hasIsDead, true, hasHumanPed)) {
                        wantPlayerPose = true;
                        if (hasDisableControl) A::DISABLE_CONTROL_ACTION(0, 0xF8982F00u, true);
                        if (pFireInput && hasDisableControl && (hasShootIgnore || hasShootBullet)) {
                            const Vec3 aimPos = target_aim_point(target);
                            if (finite(aimPos)) {
                                A::DISABLE_CONTROL_ACTION(0, 0x07CE1E61u, true);
                                if (!hasPedShooting || !A::IS_PED_SHOOTING(player)) {
                                    fire_assisted_bullet(playerOrigin, player, protCurWpn, aimPos, protCombat.lastShotMs,
                                                         tNow, hasWpnGroup, hasShootIgnore, hasShootBullet,
                                                         team_aim(target, player, clones, friendlyFireEnabled));
                                }
                            }
                        }
                    }
                }
            } else if (pAimInput || pFireInput) {
                // P1's right stick aims now; keep it from turning everyone's camera.
                p1LookFrozenNow = true;
                if (hasDisableControl) {
                    A::DISABLE_CONTROL_ACTION(0, 0xA987235Fu /* INPUT_LOOK_LR */, true);
                    A::DISABLE_CONTROL_ACTION(0, 0xD2047988u /* INPUT_LOOK_UD */, true);
                }
                const bool freshAim = !protCombat.wasAiming || (hasSimulatedAim && playerPose.weapon != protCurWpn);
                // Simulated aiming is the only thing that holds P1's arms up (the aim task alone
                // does not). It also makes the game draw its centre crosshair; the host keeps that away.
                playerPose.update(hasSimulatedAim, protCurWpn, tNow, hasFreeAimCheck);
                if (!protCombat.wasAiming) protCombat.freeAim.on = protCombat.freeAim.picked;
                protCombat.wasAiming = true;
                float pAimDx = camFx, pAimDy = camFy;
                Ref target{};
                if (manualSwitchDir && protCombat.freeAim.on && !protCombat.freeAim.picked) {
                    // Asked for somebody: lock on again.
                    const Ref next = switch_aim_target_directional({}, manualSwitchDir, player, ppos, camRx, camRy, 45.0f, player,
                        clones, hasIsDead, friendlyFireEnabled, hasHumanPed, aimPriority);
                    if (valid(next)) {
                        protCombat.aimLock = next;
                        protCombat.freeAim.on = false;
                        manualSwitchDir = 0;
                    }
                }
                if (protCombat.freeAim.on) {
                    protCombat.aimLock = {};
                    // Raising the gun again aims where P1 faces now, not where the laser was left last time.
                    if (!protCombat.freeAimUp && hasForward) {
                        const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(player);
                        if (finite(f) && std::hypot(f.x, f.y) > 0.01f) protCombat.freeAim.start(f.x, f.y);
                    }
                    protCombat.freeAimUp = true;
                } else {
                    const Ref last = protCombat.aimLock;
                    target = update_aim_lock(
                        protCombat.aimLock, protCombat.aimStickHeld, player, ppos,
                        pStickR, pStickU, camFx, camFy, camRx, camRy,
                        45.0f, player, clones, hasForward, hasIsDead, friendlyFireEnabled, hasHumanPed,
                        pAimDx, pAimDy, manualSwitchDir, freshAim, aimPriority,
                        protCombat.freeAim.recall(std::hypot(pMoveFwd, pMoveRight) > 0.3f, tNow), protCombat.freeAim.lastLock);
                    if (valid(target)) protCombat.freeAim.lockThreat = g_sense.threat(target);
                    if (!valid(target)) {
                        hand_over(protCombat.freeAim, last, ppos, pAimDx, pAimDy);
                        protCombat.freeAimUp = true;
                    }
                }
                // The movement task alone does not raise P1's arms. Request the pose
                // independently of attack input, including when firing without a lock.
                const bool instantAim = !valid(target) || team_aim(target, player, clones, friendlyFireEnabled);
                protCombat.freeAimUntil = !valid(target) && pFireInput ? tNow + 300 : 0;
                // When no target is locked, aim horizontally straight ahead (never at the sky!)
                Vec3 aimPos{ppos.x + pAimDx * 25.0f, ppos.y + pAimDy * 25.0f, ppos.z + 0.45f};
                Vec3 shotPos{NAN, NAN, NAN};   // free aim: where the bullets go
                if (protCombat.freeAim.on) {
                    const Vec3 chest{ppos.x, ppos.y, ppos.z + 0.45f};
                    protCombat.freeAim.assist = assist_for(pFireInput, protCombat.freeAim.firedMs, tNow);
                    aimPos = update_free_aim(protCombat.freeAim, player, chest, pStickR, pStickU, dt, hasRayProbe,
                                             free_aim_friction(protCombat.freeAim, chest, player, player, clones,
                                                               hasIsDead, friendlyFireEnabled));
                    aimPos = help_free_aim(protCombat.freeAim, aimPos, chest, player, std::hypot(pStickR, pStickU), dt, player, clones,
                                           hasIsDead, friendlyFireEnabled, protCombat.freeAim.picked ? 5.0f : 8.0f);
                    if (lock_again(protCombat.freeAim, protCombat.aimLock, protCombat.aimStickHeld, std::hypot(pStickR, pStickU)))
                        target = protCombat.aimLock;
                    else if (const Ref next = next_target(protCombat.freeAim, player, ppos, std::hypot(pStickR, pStickU), 45.0f, player, clones,
                                                          hasIsDead, friendlyFireEnabled, hasHumanPed, aimPriority, tNow); valid(next))
                        target = protCombat.aimLock = next;
                    if (!protCombat.freeAim.picked) { protCombat.freeAim.laser = false; protCombat.freeAim.mark = !valid(target); }
                    protCombat.freeAim.origin = gun_point(player, hasWpnEnt, hasBoneIndex && hasBonePos);
                    shotPos = aimPos;
                    if (finite(protCombat.freeAim.hit)) aimPos = protCombat.freeAim.hit;   // the body turns with the laser
                } else if (valid(target)) {
                    const Vec3 tp = shot_point(player, target, ppos);
                    if (finite(tp)) aimPos = tp;
                }
                protCombat.freeAim.remember(aimPos.x - ppos.x, aimPos.y - ppos.y, target, tNow);
                const float aimHdg = wrap_rad(std::atan2(-(aimPos.x - ppos.x), aimPos.y - ppos.y));
                if (hasDesHeading) A::SET_PED_DESIRED_HEADING(player, aimHdg);
                if (hasHeading) A::SET_ENTITY_HEADING(player, aimHdg);

                if (hasAimWalkTask) {
                    const bool walking = (pMoveFwd * pMoveFwd + pMoveRight * pMoveRight) > 0.08f;
                    Vec3 go = ppos;
                    float aimSpeed = 0.0f;
                    if (walking) {
                        float mdx = camFx * pMoveFwd + camRx * pMoveRight;
                        float mdy = camFy * pMoveFwd + camRy * pMoveRight;
                        float mlen = std::hypot(mdx, mdy);
                        if (mlen > 0.001f) { mdx /= mlen; mdy /= mlen; }
                        const float ahead = 3.0f;
                        go = Vec3{ppos.x + mdx * ahead, ppos.y + mdy * ahead, ppos.z};
                        aimSpeed = 1.0f;
                    } else {
                        float adx = aimPos.x - ppos.x, ady = aimPos.y - ppos.y;
                        float an = std::max(0.1f, std::hypot(adx, ady));
                        go = Vec3{ppos.x + (adx / an) * 20.0f, ppos.y + (ady / an) * 20.0f, ppos.z};
                        aimSpeed = 0.0f;
                    }
                    const bool goMoved = (std::fabs(go.x - protCombat.lastAimGo.x) + std::fabs(go.y - protCombat.lastAimGo.y)) > (!walking ? 6.0f : 1.0f);
                    const bool aimMoved = aim_task_moved(aimPos, protCombat.lastAimTarget, instantAim && valid(target));
                    if (!p1Gun.reload.sinceMs && (std::exchange(p1Gun.reload.aimAgain, false) || freshAim || walking != protCombat.lastAimWalking ||
                                                  goMoved || aimMoved || tNow - protCombat.lastAimTaskMs >= 2500)) {
                        A::TASK_GO_TO_COORD_WHILE_AIMING_AT_COORD(player, go, aimPos, aimSpeed, 0.5f, 0, instantAim ? 1 : 0, 0, Ref{});
                        protCombat.lastAimTaskMs = tNow;
                        protCombat.lastAimGo = go;
                        protCombat.lastAimTarget = aimPos;
                        protCombat.lastAimWalking = walking;
                    }
                }
                if (pFireInput) {
                    if (protCombat.freeAim.on) target = protCombat.freeAim.helped;
                    p1_fire(protCurWpn, finite(shotPos) ? shotPos : aimPos, protCombat.lastShotMs, team_aim(target, player, clones, friendlyFireEnabled), nullptr, target);
                }
            } else if (!protCombat.holdFreeAim(tNow)) {
                if (protCombat.wasAiming) {
                    protCombat.wasAiming = false;
                    if (hasClearTask) A::CLEAR_PED_TASKS(player, false, false);
                }
                protCombat.aimLock = {};
                protCombat.freeAimUp = false;
            }
        } else {
            protCombat.freeAimUp = false;
            if (protCombat.wasAiming && valid(player)) {
                protCombat.wasAiming = false;
                if (hasClearTask) A::CLEAR_PED_TASKS(player, false, false);
            }
            protCombat.aimLock = {};
            protCombat.targetingModeSet = false;
        }
        if (!coopCam.active || !protCombat.wasAiming) {
            playerPose.update(hasSimulatedAim && wantPlayerPose, protCurWpn, tNow, hasFreeAimCheck);
        }
        coopCam.p1LookFrozen = p1LookFrozenNow;
        if (canAim && coopCam.active && hasDisableFiring && !p1Gun.pendingShot.type) {
            A::DISABLE_PLAYER_FIRING(static_cast<std::uint64_t>(A::GET_PLAYER_INDEX()), true);
        }

        // Horns: last tick's buttons first, then collect this tick's. P1 at the wheel with the keyboard
        // keeps the game's own horn key.
        horns.apply(tNow);
        if (playerInVeh && valid(playerVehicle) && !protDeadNow && !p1Down.active && !navigating && !menu.IsOpen()) {
            const auto dev = protagonist_gameplay_device(primaryPad, keyboardAvailable, autoProtUsesKeyboard);
            bool held = false;
            if (dev == InputDevice::Keyboard) {
                held = key_down('H') && hasGetSeat && !same(A::GET_PED_IN_VEHICLE_SEAT(playerVehicle, kDriverSeat), player);
            } else if (dev == InputDevice::Pad0 || dev == InputDevice::Pad1 || dev == InputDevice::Pad2 || dev == InputDevice::Pad3) {
                const int slot = dev == InputDevice::Pad0 ? 0 : static_cast<int>(dev) - 1;
                const auto b = padConnected[slot] ? padStates[slot].Gamepad.wButtons : 0;
                held = (b & kXInputLeftThumb) && !(b & kXInputRightThumb);
            } else if (dev == InputDevice::Joy0 || dev == InputDevice::Joy1 || dev == InputDevice::Joy2 || dev == InputDevice::Joy3) {
                const int j = static_cast<int>(dev) - static_cast<int>(InputDevice::Joy0);
                const auto b = winmmPads[j].connected ? winmmPads[j].state.dwButtons : 0u;
                held = (b & (1u << 10)) && !(b & (1u << 11));
            }
            if (held) horns.want(playerVehicle);
        }

        const auto keyboardInput = cloneKeys.sample(key_down);
        // B / Circle melee. The fight AI draws the best gun, so the fists are forced back for as
        // long as the fight lasts, and the punch always lands once the victim is within reach.
        const auto melee_victim = [&](CloneSlot& c, Vec3 cpos) {
            float fx = camFx, fy = camFy;
            if (hasForward) {
                const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(c.actor);
                if (finite(f) && std::hypot(f.x, f.y) > 0.01f) { fx = f.x; fy = f.y; }
            }
            return find_combat_target(c.actor, cpos, fx, fy, 3.0f, player, clones, hasIsDead,
                                      friendlyFireEnabled, {}, false);
        };
        const auto start_melee = [&](CloneSlot& c, Ref victim, Vec3 cpos) {
            const bool fresh = !c.meleeUntilMs;
            if (fresh) {
                const std::uint32_t cur = clone_effective_weapon(c, hasGetCurWpn, hasHeldWpn);
                // A bat or a knife stays in hand; a gun is put away for as long as the fight lasts.
                c.meleeWeapon = weapon_kind(cur, hasWpnGroup) == WeaponKind::Melee ? cur : 0;
                c.meleePrevWeapon = is_firearm_weapon(cur) && !c.meleeWeapon ? cur : 0;
                // From behind, crouched, on somebody who does not know: one blow is enough.
                c.meleeSneak = false;
                if (c.crouched && hasForward && !(hasInCombat && A::IS_PED_IN_COMBAT(victim, Ref{}))) {
                    const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(victim), v = A::GET_ENTITY_COORDS(victim, true);
                    if (finite(f) && finite(v) && finite(cpos))
                        c.meleeSneak = f.x * (v.x - cpos.x) + f.y * (v.y - cpos.y) > 0.35f * std::hypot(v.x - cpos.x, v.y - cpos.y);
                }
            }
            c.meleeStep = !fresh || tNow - c.meleeLastMs < 1500 ? (c.meleeStep + 1) % 3 : 0;
            c.meleeLastMs = tNow;
            c.meleeAgain = false;
            if (!c.meleeWeapon) equip_fists(c.actor, hasSetWeapon, hasGetCurWpn, hasHeldWpn);
            const Vec3 vp = A::GET_ENTITY_COORDS(victim, true);
            if (hasHeading && finite(vp) && finite(cpos))
                A::SET_ENTITY_HEADING(c.actor, wrap_rad(std::atan2(-(vp.x - cpos.x), vp.y - cpos.y)));
            // Not for every blow: each time it starts the fight over, and with quick presses nothing was ever thrown.
            if (hasCombatPed && (fresh || !same(c.meleeVictim, victim) || tNow - c.meleeTaskMs > 1200)) {
                A::TASK_COMBAT_PED(c.actor, victim, 0, 0, 0, 0);
                c.meleeTaskMs = tNow;
            }
            c.meleeVictim = victim;
            c.meleeUntilMs = tNow + 1800;
            c.meleeHitAtMs = tNow + (c.meleeWeapon ? 380 : 300);
            c.wasMoving = false;
            c.wasAiming = false;
            c.crouched = false;
        };
        // Throws for P2-P4 when the game's own does not work: the thing in their hand is let go of and moved along the
        // arc tick by tick, held still for the game's physics. The mod makes it bounce and sets it off.
        const auto throw_weapon = [&](CloneSlot& c, std::uint32_t weapon, const Lob& lob) {
            const auto have = ammoNatives.read ? read_ammo(c.actor, weapon) : AmmoSample{};
            if (!infiniteAmmo && have.total == 0) return notify(c.slotId + 1, "none of those left");
            Thrown t{c.actor, c.slotId, weapon, lob, tNow};
            t.kind = weapon;
            t.send(lob);
            t.ammoType = have.type;
            t.ammoLeft = have.total <= 0 ? -1 : infiniteAmmo ? have.total : have.total - 1;
            if (canDrop && clone_current_weapon(c.actor, hasGetCurWpn, hasHeldWpn) == weapon) {
                const Ref obj = A::MAKE_PED_DROP_WEAPON(c.actor, true, 0, false, false);
                if (dispatched() && valid(obj) && A::DOES_ENTITY_EXIST(obj)) {
                    t.obj = obj;
                    note_thrown(obj);
                    A::FREEZE_ENTITY_POSITION(obj, true);
                    A::SET_ENTITY_COORDS_NO_OFFSET(obj, lob.from, false, false, false, 0.0f);
                }
            }
            char msg[160];
            std::snprintf(msg, sizeof(msg), "story_probe: %s throws %s, %.0f m/s, %.1f s, %s", coop_menu::slot_tag(c.slotId),
                          weapon_label(weapon, hasWpnGroup).c_str(), std::sqrt(dist_sq(lob.speed, Vec3{0.0f, 0.0f, 0.0f})), lob.seconds,
                          valid(t.obj) ? "the real thing" : "nothing came out of the hand");
            api->log(msg);
            inAir.push_back(t);
        };
        // Asks the game to have them throw what they hold at land. Whether it did shows in the next ticks.
        const auto ask_throw = [&](CloneSlot& c, std::uint32_t weapon, Vec3 land) {
            const auto have = ammoNatives.read ? read_ammo(c.actor, weapon) : AmmoSample{};
            if (!infiniteAmmo && have.total == 0) return notify(c.slotId + 1, "none of those left");
            gameThrow.attempt();
            alignas(16) static std::array<std::uint8_t, 0x80> order;
            order.fill(0);
            const std::int32_t howLong = 1500;
            const float unset = -1.0f;
            std::memcpy(order.data() + 0x30, &land, sizeof(land));
            std::memcpy(order.data() + 0x40, &howLong, sizeof(howLong));
            std::memcpy(order.data() + 0x50, &unset, sizeof(unset));
            A::TASK_SHOOT_WITH_WEAPON(c.actor, reinterpret_cast<std::uint64_t>(order.data()));
            c.throwTryMs = tNow;
            c.throwTryWeapon = weapon;
            c.throwTryAmmo = have.total;
        };
        const auto in_the_air = [&](Ref by, std::uint32_t weapon, Vec3& at) {
            alignas(16) Vec3 p{};
            const bool is = A::GET_COORDS_OF_PROJECTILE_TYPE_WITHIN_DISTANCE(by, weapon, 80.0f, shvi_p2u(&p), false, true);
            if (!dispatched() || !is || !finite(p)) return false;
            at = p;
            return true;
        };
        const auto blow_up = [&](Thrown& t) {
            const std::string_view art = weapon_art(t.weapon);
            if (art != "flash_grenade") cloneCrimes.blasts.push_back({t.slot, t.at});
            if (hasExplosion && art != "flash_grenade" && valid(t.by) && A::DOES_ENTITY_EXIST(t.by))
                A::ADD_OWNED_EXPLOSION(t.by, t.at, art == "molotov" ? 3 : 0, 1.0f, true, false, 1.0f);
            // Out of sight rather than deleted: deleting an entity is one of the calls that fault in this game.
            if (valid(t.obj) && A::DOES_ENTITY_EXIST(t.obj)) {
                A::SET_ENTITY_VISIBLE(t.obj, false);
                A::FREEZE_ENTITY_POSITION(t.obj, true);
                A::SET_ENTITY_COORDS_NO_OFFSET(t.obj, Vec3{t.at.x, t.at.y, t.at.z - 60.0f}, false, false, false, 0.0f);
            }
            t.weapon = 0;
        };
        const auto set_off_charges = [&](std::size_t slot) {
            int n = 0;
            for (auto& t : inAir)
                if (t.weapon && t.slot == slot && t.placed) { blow_up(t); ++n; }
            return n > 0;
        };
        for (auto& t : inAir) {
            const bool real = valid(t.obj) && A::DOES_ENTITY_EXIST(t.obj);
            // The next one into the hand, and what is left of them put right whatever letting go cost.
            if (!t.own && !t.restocked && tNow - t.ms >= 350) {
                t.restocked = true;
                const auto c = std::find_if(clones.begin(), clones.end(), [&](const CloneSlot& s) { return same(s.actor, t.by); });
                if (c != clones.end() && t.ammoLeft != 0 && valid(t.obj) && hasHasWeapon &&
                    !A::HAS_PED_GOT_WEAPON(t.by, t.kind, 0, false)) give_exact_weapon(t.by, t.kind);
                if (c != clones.end() && t.ammoLeft >= 0 && t.ammoType && hasSetAmmoByType) A::SET_PED_AMMO_BY_TYPE(t.by, t.ammoType, t.ammoLeft, 0);
                if (c != clones.end() && t.ammoLeft != 0 && valid(t.obj) && hasSetWeapon && c->lastEquippedWeapon == t.kind)
                    A::SET_CURRENT_PED_WEAPON(t.by, t.kind, true, 0, false, false, 4);
            }
            const float age = static_cast<float>(tNow - t.ms) * 0.001f;
            if (t.own) {
                // The game's: followed until it is gone, which is when it went off.
                if (!t.weapon) continue;
                const bool bomb = weapon_art(t.weapon) == "sticky_bomb";
                if (in_the_air(t.by, t.weapon, t.at)) {
                    t.seen = true;
                    t.seenMs = tNow;
                }
                if (bomb && !t.placed && age > 1.5f) {
                    t.placed = true;
                    notify(t.slot + 1, "bomb placed: aim and B / Circle sets it off");
                }
                if (age > 300.0f) t.weapon = 0;
                else if (!bomb && (t.seen ? tNow - t.seenMs > 250 : age > t.lob.seconds + 1.5f)) {
                    if (weapon_art(t.weapon) != "flash_grenade") cloneCrimes.blasts.push_back({t.slot, t.at});
                    t.weapon = 0;
                }
                continue;
            }
            // Is there a wall, a car or somebody between here and where it is in a moment?
            Thrown::Impact wall;
            const Thrown::Impact* hit = nullptr;
            const float pace = std::sqrt(dist_sq(t.speed, Vec3{0.0f, 0.0f, 0.0f}));
            if (t.weapon && hasRayProbe && !t.resting && !t.placed && pace > 1.0f && age > 0.1f) {
                const Vec3 to{t.at.x + t.speed.x * 0.15f, t.at.y + t.speed.y * 0.15f, t.at.z + t.speed.z * 0.15f};
                const RayHit r = ask_ray(kRayThrow, real ? t.obj : t.by, t.at, to, -1, real ? t.obj : t.by);
                // The answer is for where it was a frame or two ago, hence a little short of what it says.
                if (r.hit && r.dist < pace * 0.05f + 0.15f && !same(r.entity, t.by) && !same(r.entity, t.obj)) {
                    const float back = std::min(r.dist, pace * 0.033f) / pace;
                    wall = {Vec3{r.at.x - t.speed.x * back, r.at.y - t.speed.y * back, r.at.z - t.speed.z * back}, r.normal};
                    hit = &wall;
                }
            }
            const auto place = [&]() {
                if (!real) return;
                A::SET_ENTITY_COORDS_NO_OFFSET(t.obj, t.at, false, false, false, 0.0f);
            };
            switch (t.step(hit, age, weapon_art(t.weapon))) {
                case Thrown::Move:
                    place();
                    if (real && canTumble) A::SET_ENTITY_ROTATION(t.obj, Vec3{wrap_rad(age * 11.0f), wrap_rad(age * 4.0f), 0.0f}, 2, false);
                    break;
                case Thrown::Rest: place(); break;
                case Thrown::Stick:
                    place();
                    notify(t.slot + 1, "bomb placed: aim and B / Circle sets it off");
                    break;
                case Thrown::GoOff: blow_up(t); break;
                default: break;
            }
        }
        gameThrow.tick(tNow);
        inAir.erase(std::remove_if(inAir.begin(), inAir.end(), [](const Thrown& t) { return !t.weapon && (t.restocked || t.own); }), inAir.end());
        const auto end_melee = [&](CloneSlot& c) {
            c.meleeUntilMs = 0;
            c.meleeHitAtMs = 0;
            c.meleeVictim = {};
            c.meleeWeapon = 0;
            c.meleeAgain = false;
            if (hasClearTask) A::CLEAR_PED_TASKS(c.actor, false, false);
            if (is_firearm_weapon(c.meleePrevWeapon) && hasSetWeapon && hasHasWeapon &&
                A::HAS_PED_GOT_WEAPON(c.actor, c.meleePrevWeapon, 0, false))
                A::SET_CURRENT_PED_WEAPON(c.actor, c.meleePrevWeapon, true, 0, false, false, 4);
            c.meleePrevWeapon = 0;
        };
        // Hands this player the gun they picked up. If the host cannot give exact weapons, they get
        // the loadout for its kind instead; the card names what they got.
        const auto give_picked_weapon = [&](CloneSlot& c, std::uint32_t weapon, const char* from, Ref gun = Ref{},
                                            const std::array<std::uint64_t, 2>* stored = nullptr) {
            const auto owned = collect_ped_weapons(c.actor, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn);
            const WeaponKind kind = weapon_kind(weapon, hasWpnGroup);
            std::uint32_t got = 0;
            bool had = false;
            if (std::find(owned.begin(), owned.end(), weapon) != owned.end()) { got = weapon; had = true; }
            std::uint32_t equip = got || (!valid(gun) && !stored) ? 0 :
                give_exact_weapon(c.actor, weapon, gun, stored ? &owned : nullptr, stored);
            if (equip && stored) c.wholeSetTried = true;   // what it replaced stays replaced
            if (!got && !equip) equip = give_exact_weapon(c.actor, weapon, {}, &owned);
            if (equip) {
                got = equip;
                push_unique_weapon(c.extraWeapons, weapon);
                c.arrivingWeapon = weapon;
                c.arrivingBase = equip;
                c.arrivingMs = tNow + 3000;
                c.arrivingPickup = true;
            }
            if (!got) {
                std::uint32_t loadout = 0;
                for (const auto& lo : kCloneLoadouts)
                    if (lo.fallbackWeaponHash == weapon) { loadout = lo.loadoutHash; got = weapon; break; }
                if (!loadout) {
                    loadout = loadout_for_weapon_group(weapon, hasWpnGroup);
                    for (const auto& lo : kCloneLoadouts) if (lo.loadoutHash == loadout) got = lo.fallbackWeaponHash;
                }
                had = std::find(owned.begin(), owned.end(), got) != owned.end();
                if (!had && hasGiveWpnCol) A::_GIVE_WEAPON_COLLECTION_TO_PED(c.actor, loadout, 0x066532DDu);
            }
            if (!got) return;
            c.armed = true;
            push_unique_weapon(c.extraWeapons, got);
            grant_ammo_to_ped(c.actor, got, hasSetAmmoByType, hasRecAmmo, hasRefill);
            if (hasSetWeapon) A::SET_CURRENT_PED_WEAPON(c.actor, got, true, 0, false, false, 4);
            c.weaponIdx = 0;
            c.equipFixes = 0;
            c.meleePrevWeapon = 0;
            c.lastEquippedWeapon = got;
            c.pendingEquipWeapon = got;
            c.pendingEquipUntilMs = tNow + 6000;
            c.toast = (had ? "More ammo: " : "Picked up: ") + weapon_label(had ? got : (g_exactWeapons ? weapon : got), hasWpnGroup);
            c.toastWeapon = got;
            c.toastUntilMs = tNow + 3500;
            set_status((std::string(coop_menu::slot_tag(c.slotId)) + " " + c.toast).c_str());
            char msg[224];
            std::snprintf(msg, sizeof(msg), "story_probe: %s took a gun from %s: %08X (%s) -> %08X %s", coop_menu::slot_tag(c.slotId),
                          from, weapon, weapon_kind_name(kind), got, c.toast.c_str());
            api->log(msg);
        };
        // A few magazines for the gun in somebody's hand. The rounds added; 0 when full, -1 when it cannot be done.
        const auto top_up = [&](Ref ped, std::uint32_t gun) {
            if (!hasSetAmmoByType || !is_firearm_weapon(gun)) return -1;
            const AmmoSample have = read_ammo(ped, gun);
            if (!have.type || have.total < 0) return -1;
            int size = 0, maximum = 0;
            if (gun_rounds(ped, &size) < 0 || size <= 0) size = 15;
            if (!A::GET_MAX_AMMO(ped, shvi_p2u(&maximum), gun) || !dispatched() || maximum <= 0) return -1;
            const int next = std::min(maximum, have.total + std::clamp(size * 3, 6, 120));
            if (next <= have.total) return 0;
            A::SET_PED_AMMO_BY_TYPE(ped, have.type, next, 0);
            return next - have.total;
        };
        // For the nearest teammate.
        const auto share_ammo = [&](CloneSlot& giver, Vec3 from) {
            if (!finite(from) || !hasSetAmmoByType) return;
            const std::string me = coop_menu::slot_tag(giver.slotId);
            Ref mate{};
            const char* tag = "";
            float nearest = 3.5f * 3.5f;
            const auto consider = [&](Ref ped, const char* name) {
                if (!valid(ped) || same(ped, giver.actor) || !A::DOES_ENTITY_EXIST(ped)) return;
                const Vec3 at = A::GET_ENTITY_COORDS(ped, true);
                if (finite(at) && dist_sq(at, from) < nearest) { nearest = dist_sq(at, from); mate = ped; tag = name; }
            };
            if (!p1Down.active && !protDeadNow) consider(player, "P1");
            for (const auto& c : clones) if (!detaching(c.actor)) consider(c.actor, coop_menu::slot_tag(c.slotId));
            if (!valid(mate)) return notify(giver.slotId + 1, "stand by a teammate to give ammo");
            if (tNow < giver.ammoGiftMs) return notify(giver.slotId + 1, "more ammo in " + std::to_string((giver.ammoGiftMs - tNow + 999) / 1000) + " s");
            const std::uint32_t gun = clone_current_weapon(mate, hasGetCurWpn, hasHeldWpn);
            if (!is_firearm_weapon(gun)) return notify(giver.slotId + 1, std::string(tag) + " has no gun out");
            const int added = top_up(mate, gun);
            if (added < 0) return;
            if (!added) return notify(giver.slotId + 1, std::string(tag) + " is full up");
            giver.ammoGiftMs = tNow + 30000;
            const std::string line = me + " gave " + tag + " " + std::to_string(added) + " rounds";
            api->log(("story_probe: " + line).c_str());
            notify(giver.slotId + 1, std::string("gave ") + tag + " " + std::to_string(added) + " rounds");
        };
        // Recovering, and what a finished team challenge brings. A few times a second is enough.
        if (tNow - lastHealMs >= 200 || challengeReward) {
            const float healDt = lastHealMs ? static_cast<float>(std::min<std::uint64_t>(tNow - lastHealMs, 250)) / 1000.0f : 0.0f;
            lastHealMs = tNow;
            std::array<Ref, kMaxClones + 1> standing{};
            if (!p1Down.active && !protDeadNow && valid(player) && !p1Down.graceUntilMs) standing[0] = player;
            for (const auto& c : clones)
                if (c.slotId < kMaxClones && valid(c.actor) && !detaching(c.actor) && A::DOES_ENTITY_EXIST(c.actor) &&
                    !ped_is_dead(c.actor, hasIsDead, hasPedDead) && tNow >= c.reviveGraceUntilMs) standing[c.slotId + 1] = c.actor;
            std::array<Vec3, kMaxClones + 1> at{};
            for (std::size_t i = 0; i < standing.size(); ++i)
                at[i] = valid(standing[i]) ? A::GET_ENTITY_COORDS(standing[i], true) : Vec3{NAN, NAN, NAN};
            const bool alone = std::count_if(standing.begin(), standing.end(), [](Ref r) { return valid(r); }) < 2;
            for (std::size_t i = 0; i < standing.size(); ++i) {
                const Ref ped = standing[i];
                if (!valid(ped)) continue;
                if (healthAvailable && hasSetHealth) {
                    bool together = false;
                    for (std::size_t k = 0; k < standing.size() && !alone; ++k)
                        together = together || (k != i && finite(at[i]) && finite(at[k]) && dist_sq(at[i], at[k]) < 8.0f * 8.0f);
                    const int health = A::GET_ENTITY_HEALTH(ped);
                    const int maximum = A::GET_ENTITY_MAX_HEALTH(ped, false);
                    const int healed = teamHeal.step(i, ped, health, maximum, together, healDt, tNow);
                    const int next = challengeReward && health > 0 ? maximum : healed;
                    if (next > health) A::SET_ENTITY_HEALTH(ped, next, Ref{}, false, false);
                }
                if (challengeReward) top_up(ped, clone_current_weapon(ped, hasGetCurWpn, hasHeldWpn));
            }
            challengeReward = false;
        }
        g_slow.done("P1, camera and team rules");
        if (hasTalk && !clones.empty() && finite(ppos) && tNow >= nextListenMs) {
            nextListenMs = tNow + 700;
            learn_lines(player, ppos);
        }
        if (cloneCrimesOn && !onMission && !clones.empty())
            cloneCrimes.update(player, clones, tNow, hasIsJacking, hasGetJackTarget);
        g_slow.done("crimes and witnesses");
        if (!cloneCrimes.say.empty()) {
            notify(cloneCrimes.sayTo + 1, cloneCrimes.say);
            cloneCrimes.say.clear();
        }
        if (!clones.empty() && finite(ppos) && tNow >= nextArmedScanMs) {
            nextArmedScanMs = tNow + 500;
            learn_armed_peds(ppos, tNow, hasGetCurWpn, hasHeldWpn, hasWpnEnt, hasIsDead);
            // Teammates teach the models too, but nobody loots a downed teammate.
            g_armedPeds.erase(std::remove_if(g_armedPeds.begin(), g_armedPeds.end(), [&](const SeenArmedPed& s) {
                return is_ally_ped(s.ped, player, clones, Ref{}); }), g_armedPeds.end());
            g_slow.done("who carries what");
        }
        // What P1 gained from a pickup a teammate touched: that teammate gets one too.
        if (pendingPickupSlot != 99 && !pendingTeamWeaponSyncAtMs) {
            for (const std::uint32_t w : collect_ped_weapons(player, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn)) {
                if (std::find(p1WeaponsBeforePickup.begin(), p1WeaponsBeforePickup.end(), w) != p1WeaponsBeforePickup.end()) continue;
                for (auto& c : clones)
                    if (c.slotId == pendingPickupSlot && valid(c.actor) && A::DOES_ENTITY_EXIST(c.actor)) give_picked_weapon(c, w, "a shared pickup");
            }
            pendingPickupSlot = 99;
        }
        for (auto& [who, text] : g_lootNotices) notify(who, text);
        g_lootNotices.clear();
        // Loot follows whoever holds it; P1 takes a stash at the trunk it is in.
        if (!g_loot.empty() && tNow - lootTickMs >= 300) {
            lootTickMs = tNow;
            const bool p1OnFoot = !(hasInVeh && A::IS_PED_IN_ANY_VEHICLE(player, false, false, false));
            const Vec3 p1At = A::GET_ENTITY_COORDS(player, true);
            for (auto it = g_loot.begin(); it != g_loot.end();) {
                LootHold& h = *it;
                const std::string who = valid(h.car) ? std::string("a trunk") : std::string(coop_menu::slot_tag(h.slot));
                Ref carrier{};
                if (valid(h.car)) {
                    if (A::DOES_ENTITY_EXIST(h.car)) carrier = h.car;
                } else {
                    for (const auto& o : clones)
                        if (o.slotId == h.slot && valid(o.actor) && A::DOES_ENTITY_EXIST(o.actor)) carrier = o.actor;
                }
                if (!valid(carrier)) {
                    for (const Ref obj : h.items) release_loot(obj, h.lastAt);
                    char line[160];
                    std::snprintf(line, sizeof(line), "story_probe: loot held by %s is gone with its holder: %s put back where it was%s",
                                  who.c_str(), loot_text(h).c_str(), h.cash > 0 ? ", the cash is lost" : "");
                    api->log(line);
                    it = g_loot.erase(it);
                    continue;
                }
                const auto before = h.items.size();
                h.items.erase(std::remove_if(h.items.begin(), h.items.end(), [](Ref obj) { return !valid(obj) || !A::DOES_ENTITY_EXIST(obj); }),
                              h.items.end());
                if (h.items.size() != before) {
                    char line[128];
                    std::snprintf(line, sizeof(line), "story_probe: %zu loot item(s) held by %s stopped existing", before - h.items.size(), who.c_str());
                    api->log(line);
                }
                const Vec3 at = A::GET_ENTITY_COORDS(carrier, true);
                if (finite(at)) {
                    h.lastAt = at;
                    if (dist_sq(at, h.parkedAt) > 4.0f) {
                        for (const Ref obj : h.items) park_loot(obj, at);
                        h.parkedAt = at;
                    }
                }
                if (valid(h.car) && p1OnFoot && finite(p1At) && at_trunk(h.car, p1At) && A::GET_ENTITY_SPEED(h.car) < 1.0f) {
                    const std::string what = loot_text(h);
                    float k = 0.0f;
                    for (const Ref obj : h.items) {
                        release_loot(obj, Vec3{p1At.x + 0.08f * k, p1At.y, p1At.z});
                        k += 1.0f;
                    }
                    if (h.cash > 0 && bodyLootOn) {
                        const std::uint32_t had = A::GET_PED_MONEY(player);
                        A::SET_PED_MONEY(player, static_cast<std::int32_t>(had) + h.cash);
                        const std::uint32_t got = A::GET_PED_MONEY(player);
                        char line[128];
                        std::snprintf(line, sizeof(line), "story_probe: P1 money %u -> %u after taking $%d from a trunk", had, got, h.cash);
                        api->log(line);
                    }
                    open_trunk(h.car, tNow);
                    notify(0, "took " + what + " from the trunk");
                    api->log(("story_probe: P1 took " + what + " from a trunk").c_str());
                    it = g_loot.erase(it);
                    continue;
                }
                if (valid(h.car) && !h.told && finite(p1At) && finite(at) && dist_sq(p1At, at) < 12.0f * 12.0f) {
                    h.told = true;
                    notify(0, "loot in this car's trunk: walk to the trunk to take it");
                }
                ++it;
            }
        }
        for (auto it = openedTrunks.begin(); it != openedTrunks.end();) {
            if (tNow < it->second) { ++it; continue; }
            if (hasTrunkShut && A::DOES_ENTITY_EXIST(it->first)) A::SET_VEHICLE_DOOR_SHUT(it->first, 5, false);
            it = openedTrunks.erase(it);
        }
        carWheelOpen = false;
        driverFreeAiming = false;   // set again below by a driver still free-aiming; read by next frame's camera route
        for (std::size_t i = 0; i < clones.size(); ++i) {
            auto& c = clones[i];

            if (same(c.actor, player) || tNow < c.reviveGraceUntilMs) continue;
            follow_reload(c, ammoNatives, tNow);
            if (c.pendingShot.type) observe_clone_shot(c, ammoNatives, infiniteAmmo, tNow);
            if (!c.followUps.empty()) settle_follow_ups(c, hasApplyDmg, tNow, spare_team);

            Vec3 cpos = clonePositions[i];
            bool inVeh = cloneInVehList[i];

            // Retry equipping the best weapon as the async GTA VI loadout finishes streaming into the clone's hands
            if (tNow < c.pendingEquipUntilMs) {
                // What was asked for, as soon as they have it. The game's idea of the best weapon is only for when it has
                // not come yet: a bat just picked up was swapped for the pistol, which the game rates higher.
                const bool haveIt = is_firearm_weapon(c.pendingEquipWeapon) && hasHasWeapon &&
                    A::HAS_PED_GOT_WEAPON(c.actor, c.pendingEquipWeapon, 0, false);
                const std::uint32_t bestNow = haveIt ? c.pendingEquipWeapon
                    : hasBestWpn ? A::GET_BEST_PED_WEAPON(c.actor, false, true) : 0;
                const std::uint32_t curW = clone_current_weapon(c.actor, hasGetCurWpn, hasHeldWpn);
                if (is_firearm_weapon(bestNow)) {
                    c.lastEquippedWeapon = bestNow;
                    push_unique_weapon(c.extraWeapons, bestNow);
                    if (curW != bestNow && hasSetWeapon) {
                        A::SET_CURRENT_PED_WEAPON(c.actor, bestNow, true, 0, false, false, 4);
                        // Retrying equip must not refill the same inventory each tick.
                    } else if (curW == bestNow) {
                        c.pendingEquipUntilMs = 0;
                    }
                } else if (is_firearm_weapon(c.pendingEquipWeapon) && curW != c.pendingEquipWeapon && hasSetWeapon) {
                    A::SET_CURRENT_PED_WEAPON(c.actor, c.pendingEquipWeapon, true, 0, false, false, 4);
                }
            }

            // Something else put another weapon in their hand: take the chosen one again, or after a few tries settle for it.
            if (!inVeh && c.weaponIdx >= 0 && is_firearm_weapon(c.lastEquippedWeapon) && !c.meleeUntilMs && tNow >= c.pendingEquipUntilMs &&
                !c.ladderTaskMs && !c.wheelOpen && hasSetWeapon && hasHasWeapon) {
                const std::uint32_t hand = clone_current_weapon(c.actor, hasGetCurWpn, hasHeldWpn);
                if (!is_firearm_weapon(hand) || hand == c.lastEquippedWeapon) c.equipFixMs = 0;
                else if (!c.equipFixMs) c.equipFixMs = tNow;
                else if (tNow - c.equipFixMs > 400) {
                    c.equipFixMs = 0;
                    if (c.equipFixes < 3 && A::HAS_PED_GOT_WEAPON(c.actor, c.lastEquippedWeapon, 0, false)) {
                        ++c.equipFixes;
                        char line[112];
                        std::snprintf(line, sizeof(line), "story_probe: %s chose %08X but holds %08X, taking it again", coop_menu::slot_tag(c.slotId),
                                      c.lastEquippedWeapon, hand);
                        api->log(line);
                        A::SET_CURRENT_PED_WEAPON(c.actor, c.lastEquippedWeapon, true, 0, false, false, 4);
                    } else {
                        c.lastEquippedWeapon = hand;
                    }
                }
            }

            // Ground item pickups for clones (optional team sharing from Co-op menu)
            if (!inVeh && clonePickupsEnabled && !menu.IsOpen() && finite(cpos)) {
                bool scheduleSync = false;
                if (try_clone_ground_pickup(c, cpos, player, ppos, clones, sharePickupsEnabled, tNow,
                                            hasPickupObjExist, hasIsAttached, hasDeleteObj, hasSetMission,
                                            hasSetVisible, hasSetHealth, hasGiveWpnCol, hasSetAmmoByType,
                                            hasRecAmmo, hasRefill, scheduleSync, lootOn) && scheduleSync) {
                    pendingTeamWeaponSyncAtMs = tNow + 450;
                    pendingPickupSlot = c.slotId;
                    p1WeaponsBeforePickup = collect_ped_weapons(player, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn);
                }
            }
            if (tNow - c.grabScanMs >= 250) {
                c.grabScanMs = tNow;
                c.grabWeapon = 0;
                if (!inVeh && clonePickupsEnabled && finite(cpos)) find_grabbable(c, cpos, tNow, hasIsAttached, hasIsDead);
                if (c.grabWeapon || inVeh || !clonePickupsEnabled || !finite(cpos)) {
                    c.trunkVeh = {};
                    c.trunkGuns.clear();
                } else {
                    // The nearest car is looked up once a second at most: it goes through every car around.
                    const bool still = valid(c.trunkVeh) && at_trunk(c.trunkVeh, cpos);
                    if (!still && tNow - c.trunkCarMs >= 1000) {
                        c.trunkCarMs = tNow;
                        const Ref car = find_nearest_vehicle(cpos, 6.0f);
                        c.trunkVeh = valid(car) && at_trunk(car, cpos) && is_p1_car(car) ? car : Ref{};
                        static int lines = 0;
                        if (valid(car) && at_trunk(car, cpos) && lines < 30) {
                            ++lines;
                            api->log(valid(c.trunkVeh) ? "story_probe: at the trunk of P1's car" : "story_probe: at the trunk of a car that is not P1's");
                        }
                    } else if (!still) {
                        c.trunkVeh = {};
                    }
                    if (valid(c.trunkVeh) && A::GET_ENTITY_SPEED(c.trunkVeh) < 1.0f) {
                        auto owned = collect_ped_weapons(c.actor, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn);
                        if (c.arrivingWeapon) owned.push_back(c.arrivingWeapon);
                        find_trunk_guns(c, player, tNow, owned, hasWpnGroup);
                    } else {
                        c.trunkVeh = {};
                        c.trunkGuns.clear();
                    }
                }
                // Loot: a full bag goes in the trunk of a car standing still; a body within reach can be searched.
                if (!inVeh && lootOn && clonePickupsEnabled && sharePickupsEnabled && finite(cpos) && !loot_empty(loot_bag(c.slotId))) {
                    const bool still = valid(c.stashCar) && A::DOES_ENTITY_EXIST(c.stashCar) && at_trunk(c.stashCar, cpos);
                    if (!still && tNow - c.stashCarMs >= 1000) {
                        c.stashCarMs = tNow;
                        const Ref car = find_nearest_vehicle(cpos, 6.0f);
                        c.stashCar = valid(car) && at_trunk(car, cpos) ? car : Ref{};
                    } else if (!still) {
                        c.stashCar = {};
                    }
                    if (valid(c.stashCar) && A::GET_ENTITY_SPEED(c.stashCar) >= 1.0f) c.stashCar = {};
                } else {
                    c.stashCar = {};
                }
                if (inVeh || !bodyLootOn || !clonePickupsEnabled || !sharePickupsEnabled || c.grabWeapon || valid(c.stashCar) || !finite(cpos)) {
                    c.lootBody = {};
                } else if (tNow - c.lootScanMs >= 500) {
                    c.lootScanMs = tNow;
                    const Ref body = find_loot_body(cpos, player, clones, hasLooted);
                    if (valid(body) && !same(body, c.lootBody)) api->log((std::string("story_probe: ") + coop_menu::slot_tag(c.slotId) + " can search a body").c_str());
                    c.lootBody = body;
                }
                if (c.grabWeapon && c.grabWeapon != c.grabLogged) {
                    char msg[160];
                    std::snprintf(msg, sizeof(msg), "story_probe: %s is offered %08X (%s) from %s", coop_menu::slot_tag(c.slotId),
                                  c.grabWeapon, weapon_label(c.grabWeapon, hasWpnGroup).c_str(), valid(c.trunkVeh) ? "a trunk" : valid(c.grabObj) ? "the ground" : "a body");
                    api->log(msg);
                }
                c.grabLogged = c.grabWeapon;
            }
            if (c.dropCheck.weapon && tNow >= c.dropCheck.atMs) {
                const bool still = hasHasWeapon && A::HAS_PED_GOT_WEAPON(c.actor, c.dropCheck.weapon, 0, false);
                char line[128];
                std::snprintf(line, sizeof(line), "story_probe: %s drop of %08X %s", coop_menu::slot_tag(c.slotId), c.dropCheck.weapon,
                              still ? "did NOT leave the inventory" : "left the inventory");
                api->log(line);
                if (still) notify(c.slotId + 1, "the game kept that gun in hand");
                c.dropCheck = {};
            }
            // Periodically re-assert AI lock so ambient/traffic AI never reclaims a disguised NPC clone
            if (tNow - c.lastAiLockMs >= 1000) {
                c.lastAiLockMs = tNow;
                lock_clone_ai(c.actor, player, c.usesNpcAppearance);
            }

            if (inVeh != c.wasInVeh) {
                c.wasInVeh = inVeh;
                c.leavePendingUntilMs = 0;
                c.leaveTries = 0;
                c.lastDriveAction = -1;
                c.driveSpeed = {};
                c.driveTaskVehicle = {};
                if (inVeh) {
                    c.enteredVehAtMs = tNow;
                    c.wasMoving = false;
                    if (hasMoveRate) A::SET_PED_MOVE_RATE_OVERRIDE(c.actor, 1.0f);
                    // Counted as inside from the moment they climb in: the seat stays theirs until they sit,
                    // or a teammate pressing the button then heads for the same one.
                    if (valid(c.targetVeh)) {
                        c.assignedVeh = c.targetVeh;
                        c.assignedSeat = c.targetSeat;
                        c.assignedVehUntilMs = tNow + 3000;
                    }
                    clear_clone_veh_target(c);
                }
            }

            const InputDevice device = activeDevice(c);
            CloneInput in = device == InputDevice::None ? CloneInput{} :
                read_device_input(device, padStates, padConnected, winmmPads, prevJump, prevVehToggle,
                                  prevWeaponCycle, prevInteract, keyboardInput);
            if (navigating && device != InputDevice::Keyboard) reserve_menu_buttons(in);
            if (in.hornHeld && inVeh && hasGetVehUsing && !menu.IsOpen()) horns.want(A::GET_VEHICLE_PED_IS_USING(c.actor, false));
            // Shared camera control: a player's right stick turns the camera unless it is aiming.
            const bool soloView = soloSlot == static_cast<int>(c.slotId) && coopCam.active && coopCam.solo;
            if (soloView) c.freeAim.on = false;
            else if (!c.wasAiming && !c.rideAiming) c.freeAim.on = c.freeAim.picked;
            if (hasWpnGroup && (in.aim || in.fire || in.l1Held)) {
                const std::uint32_t held = clone_effective_weapon(c, hasGetCurWpn, hasHeldWpn);
                g_vitals.chest_only(c.actor, held && A::GET_WEAPONTYPE_GROUP(held) == joaat("GROUP_SHOTGUN"));
            }
            if (coopCam.sharedControl && !soloView && !inVeh && !in.aim && !in.fire && !navigating && !c.wheelOpen)
                coopCam.add_look(in.aimRight, in.aimUp, dt);
            {
                const bool startClick = in.startHeld && !c.prevStart;
                const bool backClick = in.backHeld && !c.prevBack;
                c.prevStart = in.startHeld;
                c.prevBack = in.backHeld;
                if (!c.helpShown) {
                    c.helpShown = true;
                    c.helpUntilMs = tNow + 15000;
                }
                // In a car: Start/Options or Back/Share steps the car camera out. On foot: Start
                // shows or hides the controls card.
                if (((inVeh && startClick) || backClick) && !navigating) carCamStepRequested = true;
                else if (startClick && !navigating) c.helpUntilMs = tNow < c.helpUntilMs ? 0 : tNow + 20000;
            }
            bool askInteract = false;
            {
                const bool held = in.dpadLeft || in.dpadRight || in.dpadUp || in.dpadDown;
                askInteract = in.dpadRight && !c.prevDpad && !inVeh && !navigating && !appearanceRequest && !menu.IsOpen() &&
                    !in.r1Held && !c.wheelOpen && !valid(c.trunkVeh);
                const bool freeDpad = !navigating && !appearanceRequest && !menu.IsOpen() && !in.r1Held && !c.wheelOpen && !valid(c.trunkVeh) && c.slotId < kMaxClones;
                if (freeDpad && held && !c.prevDpad) {
                    if (in.dpadUp) team_ping(c.slotId + 1, &c);
                    else if (in.dpadDown) share_ammo(c, cpos);
                }
                // Held: back to P1 after falling behind.
                if (!freeDpad || !in.dpadLeft) c.catchUpMs = 0;
                else if (!c.prevDpad) c.catchUpMs = tNow;
                else if (c.catchUpMs && tNow - c.catchUpMs >= 800) {
                    c.catchUpMs = 0;
                    if (inVeh || playerInVeh) notify(c.slotId + 1, "only on foot, with P1 on foot too");
                    else if (p1Down.active || protDeadNow) notify(c.slotId + 1, "P1 is down, go and help");
                    else if (tNow < c.catchUpNextMs) notify(c.slotId + 1, "catch up again in a moment");
                    else if (!finite(cpos) || !finite(ppos) || dist_sq(cpos, ppos) < 12.0f * 12.0f) notify(c.slotId + 1, "already close to P1");
                    else {
                        catchUp[c.slotId] = true;
                        c.catchUpNextMs = tNow + 10000;
                    }
                }
                const bool step = held && !in.r1Held && (!c.prevDpad || tNow >= c.dpadRepeatMs);   // R1 + D-pad Left is the menu
                if (step) c.dpadRepeatMs = tNow + (c.prevDpad ? 140 : 400);
                if (step && !navigating && valid(c.trunkVeh) && c.trunkGuns.size() > 1) {
                    const int n = static_cast<int>(c.trunkGuns.size());
                    const int dir = in.dpadRight || in.dpadDown ? 1 : n - 1;
                    const auto kind = [&](int at) { return weapon_kind(c.trunkGuns[at], hasWpnGroup); };
                    const WeaponKind from = kind(c.trunkPick);
                    c.trunkPick = (c.trunkPick + dir) % n;
                    if (in.dpadUp || in.dpadDown)
                        for (int i = 0; i < n && kind(c.trunkPick) == from; ++i) c.trunkPick = (c.trunkPick + dir) % n;
                    c.grabWeapon = c.grabLogged = c.trunkLast = c.trunkGuns[c.trunkPick];
                }
                c.prevDpad = held;
            }
            c.freeAim.laser = c.freeAim.mark = false;
            if (in.freeAimPressed && !soloView) {
                if (c.freeAim.picked) {
                    c.freeAim.on = c.freeAim.picked = false;
                    save_aim(coop_menu::slot_tag(c.slotId), c.freeAim);
                    set_status((std::string(coop_menu::slot_tag(c.slotId)) + " auto aim (R3 for the laser)").c_str());
                } else {
                    float fx = camFx, fy = camFy;
                    if (valid(c.lastAimLock) && finite(cpos)) {
                        const Vec3 tp = A::GET_ENTITY_COORDS(c.lastAimLock, true);
                        if (finite(tp) && std::hypot(tp.x - cpos.x, tp.y - cpos.y) > 0.5f) { fx = tp.x - cpos.x; fy = tp.y - cpos.y; }
                    } else if (hasForward) {
                        const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(c.actor);
                        if (finite(f) && std::hypot(f.x, f.y) > 0.01f) { fx = f.x; fy = f.y; }
                    }
                    if (!c.freeAim.on) c.freeAim.start(fx, fy);   // else from where the crosshair is
                    c.freeAim.picked = true;
                    save_aim(coop_menu::slot_tag(c.slotId), c.freeAim);
                    c.lastAimLock = {};
                    set_status((std::string(coop_menu::slot_tag(c.slotId)) + " free aim with the laser (R3 for auto aim)").c_str());
                }
            }
            if (in.crouchPressed && !inVeh) {
                c.crouched = !c.crouched;
                c.nextDuckMs = 0;
                if (!c.crouched && hasClearTask) A::CLEAR_PED_TASKS(c.actor, false, false);
            }
            if (c.crouched && (inVeh || in.aim || in.fire || in.jumpPressed ||
                               std::hypot(in.moveFwd, in.moveRight) > 0.3f)) {
                c.crouched = false;
            }
            if (appearanceRequest && device == InputDevice::Keyboard) {
                in.aim = false;
                in.fire = false;
                in.manualSwitchDir = 0;
            }
            if (c.settlePosActive) {
                const bool playerSteered = std::hypot(in.moveFwd, in.moveRight) > 0.15f;
                if (inVeh || playerSteered || in.aim || tNow >= c.settlePosUntilMs) {
                    c.settlePosActive = false;
                    if (finite(cpos)) {
                        char settleLog[180];
                        std::snprintf(settleLog, sizeof(settleLog),
                                      "story_probe: %s borrow settled at (%.1f,%.1f,%.1f) target=(%.1f,%.1f,%.1f)",
                                      coop_menu::slot_tag(c.slotId),
                                      cpos.x, cpos.y, cpos.z,
                                      c.settlePos.x, c.settlePos.y, c.settlePos.z);
                        api->log(settleLog);
                    }
                } else if (finite(cpos) && dist_sq(cpos, c.settlePos) > 0.25f) {
                    lock_clone_ai(c.actor, player, c.usesNpcAppearance);
                    clear_npc_behavior(c.actor);
                    teleport_ped_safe_exact(c.actor, c.settlePos, hasCoordsNoOff);
                    if (c.settleHasHeading && hasHeading) A::SET_ENTITY_HEADING(c.actor, c.settleHeading);
                    if (hasStand) A::TASK_STAND_STILL(c.actor, -1);
                    cpos = A::GET_ENTITY_COORDS(c.actor, true);
                }
            }
            // Never let native AI start autonomous combat or fleeing on a clone when its player isn't aiming/firing
            if (!inVeh && !in.aim && !in.fire && !valid(c.targetVeh) && !c.meleeUntilMs &&
                ((hasInCombat && A::IS_PED_IN_COMBAT(c.actor, Ref{})) ||
                 (c.usesNpcAppearance && hasFleeing && A::IS_PED_FLEEING(c.actor)))) {
                clear_npc_behavior(c.actor);
                if (hasStand) A::TASK_STAND_STILL(c.actor, -1);
                c.wasMoving = false;
                c.wasAiming = false;
            }

            if (hasLadders && !inVeh && finite(cpos)) {
                const std::string who = coop_menu::slot_tag(c.slotId);
                if (c.ladderTaskMs) {
                    const bool climbing = A::_IS_PED_CLIMBING_LADDER(c.actor);
                    c.ladderSeen = c.ladderSeen || climbing;
                    const std::uint64_t since = tNow - c.ladderTaskMs;
                    const bool letGo = in.interactPressed ||
                        (!climbing && since > 1200 && std::hypot(in.moveFwd, in.moveRight) > 0.7f);
                    if (!letGo && since < 60000 && (climbing || (!c.ladderSeen && since < 3000))) {
                        c.wasMoving = c.wasAiming = c.crouched = false;
                        continue;
                    }
                    api->log(("story_probe: " + who + (c.ladderSeen ? " off the ladder" : " did not get on the ladder")).c_str());
                    if ((climbing || !c.ladderSeen) && hasClearTask) A::CLEAR_PED_TASKS(c.actor, false, false);
                    c.ladderBlockMs = tNow + (c.ladderSeen ? 800 : 4000);   // the button jumps again meanwhile
                    c.ladderTaskMs = 0;
                    c.ladderNear = false;
                } else if (tNow >= c.ladderScanMs) {
                    c.ladderScanMs = tNow + 250;
                    c.ladderNear = tNow >= c.ladderBlockMs &&
                        shvi::invoke<std::int32_t>(shvi_engine_hash("VI_COOP_LADDER_NEAR"), cpos.x, cpos.y, cpos.z, 1.8f) > 0;
                }
                if (c.ladderNear && in.jumpPressed && !in.aim && !in.fire) {
                    api->log(("story_probe: " + who + " climbing a ladder").c_str());
                    A::TASK_CLIMB_LADDER(c.actor, 2.0f, true, false, 0.0f, false, Vec3{0.0f, 0.0f, 0.0f});
                    c.ladderTaskMs = tNow;
                    c.ladderSeen = false;
                    c.ladderNear = false;
                    c.wasMoving = c.wasAiming = c.crouched = false;
                    continue;
                }
            }

            // D-pad right: a word with whoever is in front of them, else the nearest bench, wall to lean on and the like.
            if (c.talkReplyMs && tNow >= c.talkReplyMs) {
                c.talkReplyMs = 0;
                if (valid(c.talkTo) && A::DOES_ENTITY_EXIST(c.talkTo) && !A::IS_ENTITY_DEAD(c.talkTo) && !g_sense.threat(c.talkTo))
                {
                    say_line(c.talkTo, c.talkStep >= 2 ? kLinesBye : kLinesReply, c.actor);
                    say_text(c.talkTo, is_firearm_weapon(clone_effective_weapon(c, hasGetCurWpn, hasHeldWpn)) ? Talk::ReplyGun :
                             g_sense.wanted > 0 ? Talk::ReplyWanted : c.talkStep >= 2 ? Talk::ReplyBye :
                             c.talkStep == 1 ? Talk::ReplyChat : Talk::Reply, tNow);
                }
            }
            // Looked for before it is asked for, so that the screen can say who or what it would be.
            if (inVeh || !finite(cpos) || in.aim || in.fire || c.meleeUntilMs || c.coverWanted || c.spotMs || navigating ||
                menu.IsOpen() || c.wheelOpen || appearanceRequest || c.grabWeapon || valid(c.trunkVeh)) {
                c.company = {};
                c.spot = 0;
            } else if (tNow >= c.lookMs) {
                c.lookMs = tNow + 200 + 17 * c.slotId;
                c.company = hasTalk ? find_company(c.actor, cpos, player, clones, hasForward, hasInVeh, c.company) : Ref{};
                const std::uint64_t before = c.spot;
                c.spot = !valid(c.company) && hasSpots ? find_spot(cpos, c.spotType, c.spotAt) : 0;
                static std::vector<std::uint32_t> told;
                if (c.spot && c.spot != before && told.size() < 60 && std::find(told.begin(), told.end(), c.spotType) == told.end()) {
                    told.push_back(c.spotType);
                    char msg[112];
                    std::snprintf(msg, sizeof(msg), "story_probe: spot of kind %08X (%s) near %s", c.spotType, spot_label(c.spotType), coop_menu::slot_tag(c.slotId));
                    api->log(msg);
                }
            }
            if (inVeh) c.spotMs = 0;
            else if (c.spotMs) {
                const bool leave = askInteract || in.aim || in.fire || in.jumpPressed || in.interactPressed || in.vehTogglePressed ||
                    (hasIsRagdoll && A::IS_PED_RAGDOLL(c.actor)) ||
                    (tNow - c.spotMs > 500 && std::hypot(in.moveFwd, in.moveRight) > 0.6f);
                const std::uint64_t since = tNow - c.spotMs;
                const bool usingIt = A::IS_PED_USING_ANY_SCENARIO(c.actor, false) || A::PED_HAS_USE_SCENARIO_TASK(c.actor);
                c.spotSeen = c.spotSeen || (usingIt && since > 600);
                if (!leave && (usingIt || since < 1200)) {
                    c.wasMoving = c.wasAiming = c.crouched = false;
                    continue;
                }
                api->log((std::string("story_probe: ") + coop_menu::slot_tag(c.slotId) + (c.spotSeen ? " done with the spot" : " found no spot to use")).c_str());
                if (!c.spotSeen && !leave) {
                    g_badSpots.push_back(c.spotType);
                    notify(c.slotId + 1, "that does not work for them");
                    char msg[80];
                    std::snprintf(msg, sizeof(msg), "story_probe: spots of kind %08X do nothing, not offered again", c.spotType);
                    api->log(msg);
                }
                if (hasClearTask) A::CLEAR_PED_TASKS(c.actor, false, false);
                c.spotMs = 0;
                if (askInteract) continue;
            } else if (askInteract && finite(cpos) && !in.aim && !in.fire && !c.meleeUntilMs && !c.coverWanted) {
                // Whoever the screen says it is.
                const Ref who = valid(c.company) && A::DOES_ENTITY_EXIST(c.company) ? c.company : Ref{};
                if (valid(who)) {
                    c.talkStep = same(who, c.talkTo) && tNow - c.talkMs < 20000 ? std::min(c.talkStep + 1, 2) : 0;
                    c.talkTo = who;
                    c.talkMs = tNow;
                    A::TASK_TURN_PED_TO_FACE_ENTITY(who, c.actor, 4000, 0.0f, 0.0f, 0.0f);
                    if (std::hypot(in.moveFwd, in.moveRight) < 0.2f) A::TASK_TURN_PED_TO_FACE_ENTITY(c.actor, who, 1200, 0.0f, 0.0f, 0.0f);
                    say_line(c.actor, c.talkStep == 0 ? kLinesHello : c.talkStep == 1 ? kLinesChat : kLinesBye, who);
                    say_text(c.actor, c.talkStep == 0 ? Talk::Hello : c.talkStep == 1 ? Talk::Chat : Talk::Bye, tNow);
                    c.talkReplyMs = tNow + 2200;
                    continue;
                }
                if (!c.spot) {
                    notify(c.slotId + 1, "nobody to talk to and nothing to use here");
                } else {
                    A::TASK_USE_SCENARIO_POINT(c.actor, Ref{c.spot, 0}, 0, -1, true, false, 0, false, -1.0f, false, false);
                    c.spotMs = tNow;
                    c.spotSeen = false;
                    c.wasMoving = c.wasAiming = c.crouched = false;
                    continue;
                }
            }

            // Detect close-range animal / melee attack or ragdoll so the clone can break free with Square/X/B/E
            c.underCloseAttack = c.breakFreeHint = false;
            if (!inVeh && finite(cpos)) {
                const bool cloneRagdoll = hasIsRagdoll && A::IS_PED_RAGDOLL(c.actor);
                const bool cloneInMelee = hasInMelee && A::IS_PED_IN_MELEE_COMBAT(c.actor);
                Ref closeAttacker{};
                if (cloneRagdoll || cloneInMelee || in.jumpPressed || in.interactPressed || in.manualSwitchDir == 1) {
                    closeAttacker = find_combat_target(c.actor, cpos, camFx, camFy, 2.4f,
                                                      player, clones, hasIsDead, false, {}, false);
                }
                c.underCloseAttack = cloneRagdoll || cloneInMelee ||
                    (valid(closeAttacker) && hasHumanPed && !A::IS_PED_HUMAN(closeAttacker));
                // The advice on screen only when something really has hold of them: not in a fight of their own making.
                c.breakFreeHint = !c.meleeUntilMs && valid(closeAttacker) &&
                    (cloneRagdoll || (hasHumanPed && !A::IS_PED_HUMAN(closeAttacker)));
                // B / Circle against a person is a punch (below). Shoving free is for animals and for being on the ground;
                // before, every press next to somebody was taken as a shove and no punch was ever thrown.
                const bool fistFight = !cloneRagdoll && in.interactPressed && valid(closeAttacker) && hasHumanPed &&
                    A::IS_PED_HUMAN(closeAttacker);
                const bool breakFreeRequested = !fistFight && !c.meleeUntilMs &&
                    clone_break_free_requested(in, c.underCloseAttack, valid(closeAttacker));
                if (breakFreeRequested && (tNow - c.lastBreakFreeMs >= 450)) {
                    c.lastBreakFreeMs = tNow;
                    if (hasClearTask) A::CLEAR_PED_TASKS(c.actor, true, true);   // never the immediate clear: it can fault
                    if (valid(closeAttacker) && A::DOES_ENTITY_EXIST(closeAttacker)) {
                        const Vec3 ap = A::GET_ENTITY_COORDS(closeAttacker, true);
                        if (finite(ap)) {
                            float dx = ap.x - cpos.x, dy = ap.y - cpos.y;
                            float len = std::max(0.1f, std::hypot(dx, dy));
                            if (hasApplyForce) {
                                A::APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS(
                                    closeAttacker, 1, Vec3{(dx / len) * 7.5f, (dy / len) * 7.5f, 2.5f},
                                    false, false, true, false);
                            }
                            if (hasApplyDmg) {
                                A::APPLY_DAMAGE_TO_PED(closeAttacker, 25, 0, c.actor, false, joaat("WEAPON_UNARMED"));
                            }
                        }
                    }
                    c.wasMoving = false;
                    c.wasAiming = false;
                    char msg[96];
                    std::snprintf(msg, sizeof(msg), "%s broke free!", coop_menu::slot_tag(c.slotId));
                    set_status(msg);
                    continue;
                }
                if (c.meleeUntilMs) {
                    const Ref victim = c.meleeVictim;
                    const bool victimOk = valid(victim) && A::DOES_ENTITY_EXIST(victim) &&
                        !(hasIsDead && A::IS_ENTITY_DEAD(victim));
                    const bool walkAway = std::hypot(in.moveFwd, in.moveRight) > 0.55f && !in.interactPressed;
                    if (tNow >= c.meleeUntilMs || !victimOk || (in.aim && !c.meleeWeapon && c.meleePrevWeapon) || walkAway || in.jumpPressed || in.vehTogglePressed) {
                        end_melee(c);
                    } else {
                        // The fight AI draws the best gun it has.
                        const std::uint32_t inHand = clone_current_weapon(c.actor, hasGetCurWpn, hasHeldWpn);
                        if (c.meleeWeapon) {
                            if (inHand != c.meleeWeapon && hasSetWeapon)
                                A::SET_CURRENT_PED_WEAPON(c.actor, c.meleeWeapon, true, 0, false, false, 4);
                        } else if (is_firearm_weapon(inHand)) {
                            equip_fists(c.actor, hasSetWeapon, hasGetCurWpn, hasHeldWpn);
                        }
                        if (c.meleeHitAtMs && tNow >= c.meleeHitAtMs) {
                            const Vec3 vp = A::GET_ENTITY_COORDS(victim, true);
                            const float reach = c.meleeWeapon ? 2.3f : 1.9f;
                            const bool hit = finite(vp) && dist_sq(vp, cpos) < reach * reach;
                            // Out of reach at that moment: the blow still lands if they close in right after.
                            if (hit || tNow - c.meleeHitAtMs > 450) c.meleeHitAtMs = 0;
                            if (hit) {
                                const float dx = vp.x - cpos.x, dy = vp.y - cpos.y;
                                const float len = std::max(0.1f, std::hypot(dx, dy));
                                if (hasApplyDmg)
                                    A::APPLY_DAMAGE_TO_PED(victim, c.meleeSneak ? 400 : melee_damage(c.meleeWeapon, c.meleeStep), 0, c.actor, false,
                                                           c.meleeWeapon ? c.meleeWeapon : joaat("WEAPON_UNARMED"));
                                g_hits.add(c.slotId, HitMarks::Body, victim, Vec3{vp.x, vp.y, vp.z + 0.4f}, tNow);
                                const float push = c.meleeStep == 2 ? 7.0f : 3.0f;
                                if (hasApplyForce)
                                    A::APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS(
                                        victim, 1, Vec3{(dx / len) * push, (dy / len) * push, c.meleeStep == 2 ? 1.8f : 0.7f}, false, false, true, false);
                            }
                        }
                        // Keep swinging. A press during a blow is kept for right after it.
                        const bool firePress = in.fire && !c.meleeFireHeld;
                        c.meleeFireHeld = in.fire;
                        if (in.interactPressed || firePress) c.meleeAgain = true;
                        if (c.meleeAgain && !c.meleeHitAtMs && tNow - c.meleeLastMs >= 420) start_melee(c, victim, cpos);
                        continue;
                    }
                }
                // A tap on L1 takes the gun on offer (the screen shows it), as in the game; on the
                // keyboard the interact key still does. B / Circle is left to fighting.
                const bool tapped = std::exchange(c.l1Tap, false) || (device == InputDevice::Keyboard && in.interactPressed);
                const bool pickPress = tapped && (c.grabWeapon || device == InputDevice::Keyboard);
                // Loot first: the bag into the trunk, then a body's cash.
                if (tapped && !in.aim && valid(c.stashCar) && A::DOES_ENTITY_EXIST(c.stashCar) && !loot_empty(loot_bag(c.slotId))) {
                    const Ref car = c.stashCar;
                    if (!loot_stash(car)) {
                        g_loot.push_back({});
                        g_loot.back().car = car;
                    }
                    LootHold* bag = loot_bag(c.slotId);
                    LootHold* stash = loot_stash(car);
                    const std::string what = loot_text(*bag);
                    stash->items.insert(stash->items.end(), bag->items.begin(), bag->items.end());
                    stash->cash += bag->cash;
                    stash->lastAt = bag->lastAt;
                    stash->parkedAt = Vec3{1.0e6f, 1.0e6f, 0.0f};   // put under the car on the next round
                    stash->told = false;
                    const int slot = c.slotId;
                    g_loot.erase(std::remove_if(g_loot.begin(), g_loot.end(), [&](const LootHold& h) { return !valid(h.car) && h.slot == slot; }),
                                 g_loot.end());
                    open_trunk(car, tNow);
                    notify(c.slotId + 1, "stashed " + what + " in the trunk");
                    notify(0, std::string(coop_menu::slot_tag(c.slotId)) + " stashed " + what + " in a car trunk");
                    api->log((std::string("story_probe: ") + coop_menu::slot_tag(c.slotId) + " stashed " + what + " in a trunk").c_str());
                    c.stashCar = {};
                    continue;
                }
                if (tapped && !in.aim && !c.grabWeapon && valid(c.lootBody) && A::DOES_ENTITY_EXIST(c.lootBody)) {
                    const Ref body = c.lootBody;
                    std::uint32_t raw = A::GET_PED_MONEY(body);
                    const int money = raw > 1000000u ? 0 : static_cast<int>(raw);
                    if (money > 0) {
                        A::SET_PED_MONEY(body, 0);
                        bag_for(c.slotId).cash += money;
                    }
                    if (hasLooted) A::_SET_ENTITY_FULLY_LOOTED(body, true);
                    g_searchedBodies.push_back(body);
                    if (g_searchedBodies.size() > 64) g_searchedBodies.erase(g_searchedBodies.begin());
                    const LootHold* bag = loot_bag(c.slotId);
                    notify(c.slotId + 1, money > 0 ? "found $" + std::to_string(money) + " (bag: " + (bag ? loot_text(*bag) : std::string("?")) + ")"
                                                   : std::string("nothing worth taking"));
                    char line[128];
                    std::snprintf(line, sizeof(line), "story_probe: %s searched a body: money %u", coop_menu::slot_tag(c.slotId), raw);
                    api->log(line);
                    c.lootBody = {};
                    continue;
                }
                if (pickPress && !in.aim && c.grabWeapon && valid(c.trunkVeh) &&
                    c.trunkPick < static_cast<int>(c.trunkIds.size())) {
                    const Ref car = c.trunkVeh;
                    // The gun in the car stays there: it is P1's, and a teammate's things are gone with them.
                    c.trunkLast = c.grabWeapon;
                    const auto stored = c.trunkIds[c.trunkPick];
                    give_picked_weapon(c, c.grabWeapon, "a trunk", Ref{}, &stored);
                    const auto open = std::find_if(openedTrunks.begin(), openedTrunks.end(),
                                                   [&](const auto& t) { return same(t.first, car); });
                    if (open != openedTrunks.end()) {
                        open->second = tNow + 4000;
                    } else if (hasTrunkOpen && !(hasTrunkIsOpen && A::IS_VEHICLE_DOOR_FULLY_OPEN(car, 5))) {
                        A::SET_VEHICLE_DOOR_OPEN(car, 5, false, false);
                        openedTrunks.push_back({car, tNow + 4000});
                    }
                    c.grabWeapon = 0;
                    c.trunkGuns.clear();
                    c.trunkIds.clear();
                    c.grabScanMs = tNow;   // arrivingWeapon keeps it from being offered twice
                    continue;
                }
                if (pickPress && !in.aim && c.grabWeapon) {
                    Ref gun = c.grabObj;
                    give_picked_weapon(c, c.grabWeapon, valid(gun) ? "the ground" : "a body", gun);
                    if (valid(gun) && A::DOES_ENTITY_EXIST(gun) && hasIsAttached && A::IS_ENTITY_ATTACHED(gun)) {
                        // On show in a trunk or on a rack: a copy was taken, leave that one alone.
                    } else if (valid(gun) && A::DOES_ENTITY_EXIST(gun)) {
                        if (hasSetMission) A::SET_ENTITY_AS_MISSION_ENTITY(gun, true, true);
                        if (hasDeleteObj) A::DELETE_OBJECT(shvi_p2u(&gun));
                        else if (hasSetVisible) A::SET_ENTITY_VISIBLE(gun, false);
                    } else {
                        g_armedPeds.erase(std::remove_if(g_armedPeds.begin(), g_armedPeds.end(), [&](const SeenArmedPed& s) { return same(s.ped, c.grabPed); }), g_armedPeds.end());
                    }
                    c.grabWeapon = 0;
                    c.grabObj = {};
                    c.grabPed = {};
                    continue;
                }
                if (in.interactPressed && !in.aim && !c.wheelOpen) {
                    const Ref victim = melee_victim(c, cpos);
                    if (valid(victim)) {
                        start_melee(c, victim, cpos);
                        continue;
                    }
                }
                // Keyboard interact key: look for pickups right away.
                if (device == InputDevice::Keyboard && in.interactPressed && clonePickupsEnabled) {
                    c.lastPickupCheckMs = 0;
                    bool scheduleSync = false;
                    if (try_clone_ground_pickup(c, cpos, player, ppos, clones, sharePickupsEnabled, tNow,
                                                hasPickupObjExist, hasIsAttached, hasDeleteObj, hasSetMission,
                                                hasSetVisible, hasSetHealth, hasGiveWpnCol, hasSetAmmoByType,
                                                hasRecAmmo, hasRefill, scheduleSync, lootOn) && scheduleSync) {
                        pendingTeamWeaponSyncAtMs = tNow + 450;
                        pendingPickupSlot = c.slotId;
                        p1WeaponsBeforePickup = collect_ped_weapons(player, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn);
                    }
                }
            }

            // Cancelling somebody half way into a car and seating them elsewhere in the same tick crashed the
            // game (01:04:25). The cancel goes first; the seat follows when they are standing again.
            const auto seat_soon = [&](Ref vehicle, int seat) {
                c.seatSoonVeh = vehicle;
                c.seatSoonSeat = seat;
                c.seatSoonMs = tNow;
                c.assignedVeh = vehicle;   // keeps the others off that seat meanwhile
                c.assignedSeat = seat;
                c.assignedVehUntilMs = tNow + 3500;
            };
            if (valid(c.seatSoonVeh)) {
                const Ref vehicle = c.seatSoonVeh;
                const std::uint64_t waited = tNow - c.seatSoonMs;
                const bool busy = (hasIsJacking && A::IS_PED_JACKING(c.actor)) ||
                    (hasGettingIn && A::IS_PED_GETTING_INTO_A_VEHICLE(c.actor));
                if (inVeh || waited > 3000 || !A::DOES_ENTITY_EXIST(vehicle)) {
                    c.seatSoonVeh = {};
                } else if (waited < 500 || busy) {
                    continue;
                } else {
                    const int seat = c.seatSoonSeat;
                    c.seatSoonVeh = {};
                    if (finite(cpos) && dist_sq(cpos, A::GET_ENTITY_COORDS(vehicle, true)) <= kPassengerEntryRadius * kPassengerEntryRadius &&
                        seat_free(vehicle, seat, hasSeatFree)) {
                        A::SET_PED_INTO_VEHICLE(c.actor, vehicle, seat);
                        c.assignedVeh = vehicle;
                        c.assignedSeat = seat;
                        c.assignedVehUntilMs = tNow + 1800;
                        lock_clone_ai(c.actor, player, c.usesNpcAppearance);
                        api->log("story_probe: seated after the cancelled entry ended");
                        continue;
                    }
                }
            }

            if (!inVeh && valid(c.targetVeh)) {
                const Ref vehicle = c.targetVeh;
                const bool exists = A::DOES_ENTITY_EXIST(vehicle);
                const Ref seatOccupant = exists ? A::GET_PED_IN_VEHICLE_SEAT(vehicle, c.targetSeat) : Ref{};
                const bool seatTakenByAlly = is_ally_ped(seatOccupant, player, clones, c.actor);
                const bool seatTakenByNonTarget = c.targetSeat != kDriverSeat && seat_occupied(vehicle, c.targetSeat, c.actor);
                const bool jackingAlly = hasIsJacking && A::IS_PED_JACKING(c.actor) &&
                    (!hasGetJackTarget || is_ally_ped(A::GET_JACK_TARGET(c.actor), player, clones, c.actor));
                const bool conflict = exists && (seat_reserved(vehicle, c.targetSeat, playerApproach, clones, c.actor, tNow) ||
                    seatTakenByAlly || seatTakenByNonTarget || jackingAlly);
                const bool cancel = in.vehTogglePressed || in.jumpPressed || in.aim;
                // A bike or scooter: the walk-up can stall right beside it. Standing still next to a small
                // vehicle for 4 s without getting on: seated directly (on the next frames, not this one).
                if (exists && !conflict && !cancel && finite(cpos) && hasModelSeats &&
                    A::GET_VEHICLE_MODEL_NUMBER_OF_SEATS(A::GET_ENTITY_MODEL(vehicle)) <= 2 &&
                    !(hasIsJacking && A::IS_PED_JACKING(c.actor)) &&
                    dist_sq(cpos, A::GET_ENTITY_COORDS(vehicle, true)) <= 2.5f * 2.5f && A::GET_ENTITY_SPEED(c.actor) < 0.3f) {
                    if (!c.entryStillMs) {
                        c.entryStillMs = tNow;
                    } else if (tNow - c.entryStillMs > 4000 && seat_free(vehicle, c.targetSeat, hasSeatFree)) {
                        const int seat = c.targetSeat;
                        cancel_vehicle_entry(c.actor);
                        clear_clone_veh_target(c);
                        c.entryStillMs = 0;
                        seat_soon(vehicle, seat);
                        api->log("story_probe: getting on a small vehicle stalled beside it; seating directly");
                        continue;
                    }
                } else {
                    c.entryStillMs = 0;
                }
                if (exists && !conflict && !cancel && tNow < c.targetVehUntilMs) continue;

                cancel_vehicle_entry(c.actor);
                const int timedOutSeat = c.targetSeat;
                clear_clone_veh_target(c);
                // The walk-in ran out of time (blocked door, odd car): seat the clone if it is at the car.
                if (exists && !conflict && !cancel && finite(cpos) &&
                    dist_sq(cpos, A::GET_ENTITY_COORDS(vehicle, true)) <= 4.0f * 4.0f &&
                    seat_free(vehicle, timedOutSeat, hasSeatFree)) {
                    seat_soon(vehicle, timedOutSeat);
                    api->log("story_probe: vehicle entry timed out beside the car; seating directly");
                    continue;
                }
                if (conflict && !cancel) {
                    const auto seat = free_passenger_seat(vehicle, hasSeatFree, playerApproach, clones, c.actor, tNow);
                    if (seat && finite(cpos) &&
                        dist_sq(cpos, A::GET_ENTITY_COORDS(vehicle, true)) <= kPassengerEntryRadius * kPassengerEntryRadius) {
                        seat_soon(vehicle, *seat);
                        api->log("story_probe: redirected contested boarding to passenger seat");
                    }
                    continue;
                }
                if (in.vehTogglePressed) continue;
            }

            // Anti-jacking symmetry: if this clone is ever trying to jack the protagonist or another clone,
            // cancel immediately and seat the clone in a free passenger seat instead.
            if (!inVeh && hasIsJacking && A::IS_PED_JACKING(c.actor)) {
                const Ref victim = hasGetJackTarget ? A::GET_JACK_TARGET(c.actor) : Ref{};
                const bool victimIsAlly = valid(victim) && (same(victim, player) || is_already_tracked(victim));
                if (victimIsAlly) {
                    const Ref victimCar = hasGetVehUsing ? A::GET_VEHICLE_PED_IS_USING(victim, false) : Ref{};
                    cancel_vehicle_entry(c.actor);
                    clear_clone_veh_target(c);
                    if (valid(victimCar) && A::DOES_ENTITY_EXIST(victimCar)) {
                        const auto seat = free_passenger_seat(victimCar, hasSeatFree, playerApproach, clones, c.actor, tNow);
                        if (seat) seat_soon(victimCar, *seat);
                    }
                    continue;
                }
            }

            // Retain disguised NPC clones if ambient AI tries to eject them right after boarding an ally vehicle
            if (!inVeh && c.usesNpcAppearance && valid(c.assignedVeh) &&
                tNow < c.assignedVehUntilMs && tNow >= c.leavePendingUntilMs && !in.vehTogglePressed) {
                if (A::DOES_ENTITY_EXIST(c.assignedVeh) && finite(cpos) &&
                    dist_sq(cpos, A::GET_ENTITY_COORDS(c.assignedVeh, true)) <= kPassengerEntryRadius * kPassengerEntryRadius) {
                    int targetSeat = c.assignedSeat;
                    if (targetSeat < kDriverSeat || seat_occupied(c.assignedVeh, targetSeat, c.actor)) {
                        const auto fallback = free_passenger_seat(c.assignedVeh, hasSeatFree, playerApproach, clones, c.actor, tNow);
                        targetSeat = fallback ? *fallback : -2;
                    }
                    if (targetSeat >= kDriverSeat) {
                        cancel_vehicle_entry(c.actor);
                        seat_soon(c.assignedVeh, targetSeat);
                        continue;
                    }
                }
            }

            if (in.vehTogglePressed && tNow - c.lastVehToggleMs >= 300) {
                c.lastVehToggleMs = tNow;
                {
                    // Why a press did nothing shows up here (P2 stopped getting into cars in testing).
                    const Ref using_ = hasGetVehUsing ? A::GET_VEHICLE_PED_IS_USING(c.actor, false) : Ref{};
                    const Ref near_ = finite(cpos) ? find_nearest_vehicle(cpos, kPassengerEntryRadius) : Ref{};
                    char msg[200];
                    std::snprintf(msg, sizeof(msg),
                                  "story_probe: %s vehicle button inVeh=%d using=%d nearest=%d target=%d leavePending=%d melee=%d crouched=%d",
                                  coop_menu::slot_tag(c.slotId), int(inVeh), int(valid(using_)), int(valid(near_)),
                                  int(valid(c.targetVeh)), int(tNow < c.leavePendingUntilMs), int(c.meleeUntilMs != 0),
                                  int(c.crouched));
                    api->log(msg);
                    if (inVeh && !valid(using_)) inVeh = false;   // reported in a car with no car: board instead
                    if (!inVeh && !valid(near_)) set_status((std::string(coop_menu::slot_tag(c.slotId)) + ": no car close enough").c_str());
                }
                // Getting out again in the middle of pulling a driver out: the game crashed a few seconds after.
                const bool stillBoarding = inVeh && (tNow - c.enteredVehAtMs < 1000 || (hasIsJacking && A::IS_PED_JACKING(c.actor)));
                if (stillBoarding) {
                    api->log("story_probe: still getting in, exit press ignored");
                } else if (inVeh && tNow < c.leavePendingUntilMs) {
                    // The order was given and is being carried out. Giving it again started it over each time, so a
                    // player tapping the button never got out, and once (01:06:07) the game froze in the second one.
                    api->log("story_probe: already getting out, exit press ignored");
                } else if (inVeh && hasGetVehUsing && hasLeaveVeh) {
                    const Ref vehicle = A::GET_VEHICLE_PED_IS_USING(c.actor, false);
                    if (valid(vehicle) && A::DOES_ENTITY_EXIST(vehicle)) {
                        if (canBoardAsPassenger && unseated_rider(vehicle, c.actor, player, clones)) {
                            const auto seat = free_passenger_seat(vehicle, hasSeatFree, playerApproach, clones, c.actor, tNow);
                            if (seat) {
                                cancel_vehicle_entry(c.actor);
                                A::SET_PED_INTO_VEHICLE(c.actor, vehicle, *seat);
                                c.assignedVeh = vehicle;
                                c.assignedSeat = *seat;
                                c.assignedVehUntilMs = tNow + 1800;
                                api->log("story_probe: moved unseated rider to free passenger seat");
                                continue;
                            }
                        }
                        if (tNow - c.leaveTriedMs > 8000) c.leaveTries = 0;
                        // First the ordinary way. If that left them sitting there: jump out (4096), then be put
                        // beside the car (16).
                        const int how = c.leaveTries == 0 ? 0 : (c.leaveTries == 1 ? 4096 : 16);
                        char leaveLog[112];
                        std::snprintf(leaveLog, sizeof(leaveLog), "story_probe: %s getting out, try %d, car at %.1f m/s",
                                      coop_menu::slot_tag(c.slotId), c.leaveTries + 1, A::GET_ENTITY_SPEED(vehicle));
                        api->log(leaveLog);
                        ++c.leaveTries;
                        c.leaveTriedMs = tNow;
                        A::TASK_LEAVE_VEHICLE(c.actor, vehicle, how, Ref{}, 0, 0);
                        const bool keepForPassenger = playerInVeh && same(playerVehicle, vehicle) &&
                            !same(A::GET_PED_IN_VEHICLE_SEAT(vehicle, kDriverSeat), player);
                        if (keepForPassenger) {
                            if (exclusiveDriver.active_for(vehicle, c.actor)) {
                                api->log("story_probe: exclusive driver retained for passenger");
                            }
                        } else {
                            exclusiveDriver.release_driver(c.actor);
                        }
                        if (same(c.actor, boarding.driver)) boarding = {};
                        clear_clone_veh_target(c);
                        c.leavePendingUntilMs = tNow + 2000;
                        c.recentDriverVeh = {};
                        c.recentDriverUntilMs = 0;
                        c.assignedVeh = {};
                        c.assignedSeat = -2;
                        c.assignedVehUntilMs = 0;
                        c.prevPassengerAccel = false;
                        c.shuffleUntilMs = 0;
                        continue;
                    }
                } else if (!inVeh && canBoardAsPassenger && finite(cpos)) {
                    Ref vehicle = find_nearest_vehicle(cpos, kPassengerEntryRadius, hasGetSeat);
                    std::optional<int> preferredSeat;
                    if (playerInVeh && valid(playerVehicle) && A::DOES_ENTITY_EXIST(playerVehicle)) {
                        const Vec3 playerCarPos = A::GET_ENTITY_COORDS(playerVehicle, true);
                        std::optional<float> otherDistanceSq;
                        if (valid(vehicle) && !same(vehicle, playerVehicle))
                            otherDistanceSq = dist_sq(cpos, A::GET_ENTITY_COORDS(vehicle, true));
                        if (finite(playerCarPos) && prefer_protagonist_vehicle(dist_sq(cpos, playerCarPos), otherDistanceSq)) {
                            // P1 waits in a passenger seat and nobody has the wheel: that is what they came for. They
                            // used to be sent to the back, or onto the bed of a truck.
                            if (seat_free(playerVehicle, kDriverSeat, hasSeatFree) &&
                                !seat_reserved(playerVehicle, kDriverSeat, playerApproach, clones, c.actor, tNow))
                                preferredSeat = kDriverSeat;
                            else
                                preferredSeat = free_passenger_seat(playerVehicle, hasSeatFree, playerApproach, clones, c.actor, tNow);
                            if (preferredSeat) vehicle = playerVehicle;
                        }
                    }
                    if (valid(vehicle)) {
                        // Never allow a clone to claim the driver seat if the protagonist or another clone is already
                        // driving or boarding this vehicle.
                        bool allyHasWheel = (playerInVeh && same(playerVehicle, vehicle) &&
                                             same(A::GET_PED_IN_VEHICLE_SEAT(vehicle, kDriverSeat), player));
                        if (!allyHasWheel) {
                            for (std::size_t oi = 0; oi < clones.size(); ++oi) {
                                if (oi == i) continue;
                                if (cloneInVehList[oi] && hasGetVehUsing &&
                                    same(A::GET_VEHICLE_PED_IS_USING(clones[oi].actor, false), vehicle) &&
                                    same(A::GET_PED_IN_VEHICLE_SEAT(vehicle, kDriverSeat), clones[oi].actor)) {
                                    allyHasWheel = true;
                                    break;
                                }
                            }
                        }
                        const auto seat = preferredSeat ? preferredSeat : allyHasWheel
                            ? free_passenger_seat(vehicle, hasSeatFree, playerApproach, clones, c.actor, tNow)
                            : choose_vehicle_seat(vehicle, hasSeatFree, playerApproach, player, clones, c.actor, tNow);
                        if (!seat) {
                            set_status("No free passenger seats");
                            continue;
                        }
                        const bool npcDriverInSeat = (*seat == kDriverSeat) &&
                            driver_seat_can_carjack_npc(vehicle, player, clones, c.actor);
                        char entryLog[160];
                        std::snprintf(entryLog, sizeof(entryLog), "story_probe: %s boarding seat=%d allyDriver=%d npcDriver=%d model=%08X seats=%d",
                                      coop_menu::slot_tag(c.slotId), *seat, int(allyHasWheel), int(npcDriverInSeat),
                                      A::GET_ENTITY_MODEL(vehicle), hasModelSeats ? A::GET_VEHICLE_MODEL_NUMBER_OF_SEATS(A::GET_ENTITY_MODEL(vehicle)) : -1);
                        api->log(entryLog);
                        cancel_vehicle_entry(c.actor);
                        c.leavePendingUntilMs = 0;
                        c.wasMoving = false;
                        c.wasAiming = false;
                        c.lastTaskHdgRad = -10.0f;
                        if (*seat == kDriverSeat) {
                            const Ref prevExclusive = exclusiveDriver.driver_for(vehicle);
                            if (valid(prevExclusive) && !same(prevExclusive, c.actor)) {
                                exclusiveDriver.claim_driver(vehicle, c.actor);
                            }
                        }
                        if (hasVehicleLockStatus) {
                            const auto lock = vehicle_entry_lock_actions(
                                A::GET_VEHICLE_DOOR_LOCK_STATUS(vehicle), *seat, npcDriverInSeat);
                            if (lock.unlock && hasSetVehicleLock) A::SET_VEHICLE_DOORS_LOCKED(vehicle, 1);
                            if (lock.breakWindow && !hasSetVehicleLock && hasRemoveVehicleWindow)
                                A::REMOVE_VEHICLE_WINDOW(vehicle, 0);
                        }
                        // Walk up and open the door like P1 does (players saw the old direct seating as
                        // teleporting). An NPC at the wheel is jacked with ECF_JACK_ANYONE (9). If the walk-in
                        // times out next to the car, the entry watcher below seats the clone directly.
                        if (!hasEnterVeh) {
                            A::SET_PED_INTO_VEHICLE(c.actor, vehicle, *seat);
                            c.assignedVeh = vehicle;
                            c.assignedSeat = *seat;
                            c.assignedVehUntilMs = tNow + 1800;
                            lock_clone_ai(c.actor, player, c.usesNpcAppearance);
                        } else {
                            c.targetVeh = vehicle;
                            c.targetSeat = *seat;
                            c.targetVehUntilMs = tNow + kVehicleEntryTimeoutMs;
                            const int enterFlags = npcDriverInSeat ? 9 : 1;
                            A::TASK_ENTER_VEHICLE(c.actor, vehicle, kVehicleEntryTimeoutMs, *seat, 2.0f, enterFlags);
                        }
                        continue;
                    }
                }
            }

            // Weapon wheel: tap L1/LB (Tab) for the next weapon; hold it to open a wheel of every
            // weapon this player has, point the right stick at one and let go to take it.
            const auto weapon_wheel = [&](bool held) -> bool {
            if (held) {
                if (!c.cycleDownSinceMs) c.cycleDownSinceMs = tNow;
                if (!c.wheelOpen && tNow - c.cycleDownSinceMs >= 280) {
                    c.wheelItems.clear();
                    for (const std::uint32_t w : collect_ped_weapons(c.actor, hasHasWeapon, hasGetCurWpn, hasBestWpn, hasHeldWpn))
                        if (w && w != joaat("WEAPON_UNARMED") && w != kGameFistsHash && real_weapon(w, hasWpnGroup, hasGunCheck) &&
                            !(inVeh && hand_held(w, hasWpnGroup))) c.wheelItems.push_back(w);   // in a car: guns only
                    const std::uint32_t cur = clone_current_weapon(c.actor, hasGetCurWpn, hasHeldWpn);
                    c.wheelAll = c.wheelItems;
                    if (c.wheelAll.size() > 9) {
                        // Too many to show at once: one slot per kind, R1 steps through that kind.
                        c.wheelItems.clear();
                        for (const std::uint32_t w : c.wheelAll) {
                            const WeaponKind kind = weapon_kind(w, hasWpnGroup);
                            const auto slot = std::find_if(c.wheelItems.begin(), c.wheelItems.end(), [&](std::uint32_t h) {
                                return weapon_kind(h, hasWpnGroup) == kind; });
                            if (slot == c.wheelItems.end()) c.wheelItems.push_back(w);
                            else if (w == cur) *slot = w;
                        }
                    }
                    c.wheelPick = -1;
                    for (std::size_t k = 0; k < c.wheelItems.size(); ++k)
                        if (c.wheelItems[k] == cur) c.wheelPick = static_cast<int>(k);
                    c.wheelOpen = true;
                }
                if (c.wheelOpen && std::hypot(in.aimRight, in.aimUp) > 0.55f) {
                    // Slot 0 (unarmed) at the top, the rest clockwise.
                    const int n = static_cast<int>(c.wheelItems.size()) + 1;
                    float a = std::atan2(in.aimRight, in.aimUp);
                    if (a < 0.0f) a += kTwoPi;
                    const int slot = static_cast<int>(std::lround(a / (kTwoPi / static_cast<float>(n)))) % n;
                    c.wheelPick = slot - 1;
                }
                if (c.wheelOpen && in.r1Held && !c.wheelPrevR1 && c.wheelPick >= 0 &&
                    c.wheelPick < static_cast<int>(c.wheelItems.size()) && c.wheelAll.size() > c.wheelItems.size()) {
                    std::uint32_t& shown = c.wheelItems[static_cast<std::size_t>(c.wheelPick)];
                    const WeaponKind kind = weapon_kind(shown, hasWpnGroup);
                    const std::size_t count = c.wheelAll.size();
                    const auto at = static_cast<std::size_t>(std::find(c.wheelAll.begin(), c.wheelAll.end(), shown) - c.wheelAll.begin());
                    for (std::size_t step = 1; step < count; ++step) {
                        const std::uint32_t next = c.wheelAll[(at + step) % count];
                        if (weapon_kind(next, hasWpnGroup) == kind) { shown = next; break; }
                    }
                }
                c.wheelPrevR1 = in.r1Held;
                // B / Circle with the wheel up lets go of the picked gun: it lands in front, with its rounds.
                if (c.wheelOpen && in.interactPressed && !inVeh && c.wheelPick >= 0 &&
                    c.wheelPick < static_cast<int>(c.wheelItems.size())) {
                    const std::uint32_t w = c.wheelItems[static_cast<std::size_t>(c.wheelPick)];
                    const int rounds = ammoNatives.read ? std::max(0, read_ammo(c.actor, w).total) : 0;
                    const std::uint32_t inHand = clone_current_weapon(c.actor, hasGetCurWpn, hasHeldWpn);
                    const std::string tag = coop_menu::slot_tag(c.slotId);
                    char line[160];
                    if (drop_inventory_weapon(c.actor, w, infiniteAmmo ? std::max(rounds, 30) : rounds)) {
                        c.droppedGuns = true;
                        c.giveTries.clear();
                        if (finite(cpos)) g_lastDrop = {cpos, tNow + 4000};
                        c.wheelAll.erase(std::remove(c.wheelAll.begin(), c.wheelAll.end(), w), c.wheelAll.end());
                        c.wheelItems.erase(c.wheelItems.begin() + c.wheelPick);
                        c.wheelPick = -1;
                        if (inHand == w || c.lastEquippedWeapon == w) {
                            c.lastEquippedWeapon = 0;
                            c.weaponIdx = -1;
                            c.pendingEquipWeapon = 0;
                            c.pendingEquipUntilMs = 0;
                        }
                        notify(c.slotId + 1, "dropped the " + weapon_label(w, hasWpnGroup));
                        std::snprintf(line, sizeof(line), "story_probe: %s dropped %08X (%s) with %d rounds", tag.c_str(), w,
                                      weapon_label(w, hasWpnGroup).c_str(), rounds);
                    } else {
                        notify(c.slotId + 1, "could not drop that");
                        std::snprintf(line, sizeof(line), "story_probe: %s could not drop %08X", tag.c_str(), w);
                    }
                    api->log(line);
                    c.dropCheck = {w, tNow + 600};
                }
            } else if (c.cycleDownSinceMs) {
                c.cycleDownSinceMs = 0;
                if (c.wheelOpen) {
                    c.wheelOpen = false;
                    const std::string tag = coop_menu::slot_tag(c.slotId);
                    if (c.wheelPick < 0 || c.wheelPick >= static_cast<int>(c.wheelItems.size())) {
                        equip_fists(c.actor, hasSetWeapon, hasGetCurWpn, hasHeldWpn);
                        c.lastEquippedWeapon = 0;
                        c.weaponIdx = -1;
                        set_status((tag + ": Unarmed").c_str());
                    } else {
                        const std::uint32_t w = c.wheelItems[static_cast<std::size_t>(c.wheelPick)];
                        if (hasSetWeapon) A::SET_CURRENT_PED_WEAPON(c.actor, w, true, 0, false, false, 4);
                        c.lastEquippedWeapon = w;
                        c.weaponIdx = 0;
                        c.meleePrevWeapon = 0;   // chosen on purpose: not swapped back after a blow
                        c.equipFixes = 0;
                        c.pendingEquipWeapon = w;
                        c.pendingEquipUntilMs = 0;
                        set_status((tag + ": " + weapon_label(w, hasWpnGroup)).c_str());
                    }
                } else if (!inVeh && (c.grabWeapon || valid(c.stashCar) || valid(c.lootBody))) {
                    c.l1Tap = true;   // a gun, a body or a trunk for the bag: the tap is for that (see the pickups)
                } else {
                    cycle_clone_weapon(c, hasGiveWpnCol, hasHasWeapon, hasSetWeapon, hasGetCurWpn,
                                       hasBestWpn, hasHeldWpn);
                    // In a car a tap goes on to the next gun: bats and grenades are of no use there.
                    for (int skip = 0; inVeh && skip < 12; ++skip) {
                        const std::uint32_t inHandNow = clone_effective_weapon(c, hasGetCurWpn, hasHeldWpn);
                        if (c.weaponIdx < 0 || (is_firearm_weapon(inHandNow) && !hand_held(inHandNow, hasWpnGroup))) break;
                        cycle_clone_weapon(c, hasGiveWpnCol, hasHasWeapon, hasSetWeapon, hasGetCurWpn,
                                           hasBestWpn, hasHeldWpn);
                    }
                }
            }
            return c.wheelOpen;
            };

            // --- Vehicle control (clone drives whenever in seat -1) ---
            if (inVeh) {
                c.coverWanted = false;
                if (tNow < c.leavePendingUntilMs || tNow - c.enteredVehAtMs < 600) {
                    c.wheelOpen = false;
                    c.cycleDownSinceMs = 0;
                }
                if (tNow < c.leavePendingUntilMs) continue;
                if (tNow - c.enteredVehAtMs >= 600) {
                    const Ref veh = hasGetVehUsing ? A::GET_VEHICLE_PED_IS_USING(c.actor, false) : Ref{};
                    const bool cloneIsDriver = valid(veh) && hasGetSeat &&
                        same(A::GET_PED_IN_VEHICLE_SEAT(veh, kDriverSeat), c.actor);
                    if (valid(c.targetVeh) && c.targetSeat != kDriverSeat && same(c.targetVeh, veh)) {
                        c.assignedVeh = veh;
                        c.assignedSeat = c.targetSeat;
                        c.assignedVehUntilMs = tNow + 1800;
                        clear_clone_veh_target(c);
                        lock_clone_ai(c.actor, player, c.usesNpcAppearance);
                    }
                    if (cloneIsDriver) {
                        if (!same(c.driveTaskVehicle, veh)) {
                            c.driveTaskVehicle = veh;
                            c.lastDriveAction = -1;
                            c.driveSpeed = {};
                            c.currentSteerBias = 0.0f;
                        }
                        c.prevPassengerAccel = false;
                        c.shuffleUntilMs = 0;
                        // Parked cars are entered without the player's hotwire step, so their engine
                        // stays off. Start it once per car the clone takes the wheel of.
                        if (!same(c.engineStartedVeh, veh)) {
                            c.engineStartedVeh = veh;
                            if (hasEngineOn) A::SET_VEHICLE_ENGINE_ON(veh, true, true, false);
                            if (hasUndriveable) A::SET_VEHICLE_UNDRIVEABLE(veh, false);
                        }
                        if (same(c.targetVeh, veh) && c.targetSeat == kDriverSeat) {
                            clear_clone_veh_target(c);
                        }
                        // Forward speed along the nose: the car's own velocity, else from how far it moved.
                        float fwdSpeed = c.driveSpeed.forward;
                        if (hasForward) {
                            const Vec3 fw = A::GET_ENTITY_FORWARD_VECTOR(veh);
                            if (dispatched() && finite(fw) && (fw.x != 0.0f || fw.y != 0.0f || fw.z != 0.0f)) {
                                std::optional<Vec3> velocity;
                                if (hasEntityVelocity) {
                                    const auto v = shvi::invoke<Vec3>(kGetEntityVelocity, veh.lo, veh.hi);
                                    if (dispatched() && finite(v)) velocity = v;
                                }
                                if (!velocity && hasEntitySpeedVector) {
                                    const auto v = shvi::invoke<Vec3>(kGetEntitySpeedVector, veh.lo, veh.hi, false);
                                    if (dispatched() && finite(v)) velocity = v;
                                }
                                const auto vp = A::GET_ENTITY_COORDS(veh, true);
                                const auto position = dispatched() && finite(vp) ? std::optional{vp} : std::nullopt;
                                fwdSpeed = c.driveSpeed.sample(fw, velocity, position, tNow);
                            }
                        }

                        // L1 aims here, so the weapon wheel is on X / Square (as a test) or D-pad right:
                        // tap for the next gun, hold to choose.
                        if (weapon_wheel((in.dpadRight || in.xHeld) && !navigating)) {
                            in.aimRight = in.aimUp = 0.0f;
                            if (in.r1Held) in.handbrake = false;   // steps through the kind instead
                            carWheelOpen = true;
                        }

                        // Drive-by at the wheel: hold L1 to lock onto the nearest threat (any
                        // direction), R1 fires. Shots leave from just above the roof so the car
                        // body does not stop them. Steering and pedals keep working.
                        if (in.l1Held && finite(cpos)) {
                            in.handbrake = false;
                            const bool fresh = !c.rideAiming;
                            Vec3 freeAimPos{NAN, NAN, NAN};
                            if (c.freeAim.on) {
                                // R3 free aim: the right stick swings the laser (and not the camera).
                                c.lastAimLock = {};
                                driverFreeAiming = true;
                                const Vec3 roof{cpos.x, cpos.y, cpos.z + 1.15f};
                                turn_with_car(c.freeAim, veh, tNow);
                                c.freeAim.assist = assist_for(in.fire, c.freeAim.firedMs, tNow);
                                freeAimPos = update_free_aim(c.freeAim, c.actor, roof, in.aimRight, in.aimUp, dt, hasRayProbe,
                                                             free_aim_friction(c.freeAim, roof, c.actor, player, clones, hasIsDead, friendlyFireEnabled));
                                freeAimPos = help_free_aim(c.freeAim, freeAimPos, roof, c.actor, std::hypot(in.aimRight, in.aimUp), dt,
                                                           player, clones, hasIsDead, friendlyFireEnabled, 8.0f);
                                c.wasAiming = true;
                            } else {
                                // Flick the right stick for the next one.
                                const bool out = std::fabs(in.aimRight) > 0.72f;
                                const int step = out && !c.aimStickHeld ? (in.aimRight > 0.0f ? 1 : -1) : 0;
                                if (out || std::fabs(in.aimRight) < 0.4f) c.aimStickHeld = out;
                                c.lastAimLock = pick_ride_target(c.actor, cpos, c.lastAimLock, step, player, clones,
                                                                 friendlyFireEnabled, hasIsDead, fresh, &c.rideLockAt);
                                c.wasAiming = valid(c.lastAimLock);
                            }
                            c.rideAiming = true;
                            std::uint32_t w = clone_effective_weapon(c, hasGetCurWpn, hasHeldWpn);
                            if (fresh && (!is_firearm_weapon(w) || hand_held(w, hasWpnGroup))) {
                                cycle_clone_weapon(c, hasGiveWpnCol, hasHasWeapon, hasSetWeapon, hasGetCurWpn,
                                                   hasBestWpn, hasHeldWpn);
                                w = clone_effective_weapon(c, hasGetCurWpn, hasHeldWpn);
                            }
                            if (in.r1Held && (valid(c.lastAimLock) || finite(freeAimPos)) && is_firearm_weapon(w)) {
                                const Vec3 aimPos = finite(freeAimPos) ? freeAimPos : shot_point(c.actor, c.lastAimLock, cpos);
                                if (finite(aimPos)) {
                                    float ox = aimPos.x - cpos.x, oy = aimPos.y - cpos.y;
                                    const float ol = std::hypot(ox, oy);
                                    if (ol > 0.01f) { ox /= ol; oy /= ol; }
                                    const Vec3 origin{cpos.x + ox * 0.4f, cpos.y + oy * 0.4f, cpos.z + 1.15f};
                                    fire_clone_weapon(c, w, aimPos, tNow, hasWpnGroup, hasMaxClip, hasReload, hasWpnEnt,
                                                      hasShootIgnore, hasShootBullet, ammoNatives, infiniteAmmo,
                                                      c.lastAimLock, &origin);
                                }
                            }
                        } else {
                            if (c.wasAiming) c.lastAimLock = {};
                            c.wasAiming = false;
                            c.rideAiming = false;
                        }

                        // Helicopters and planes: arcade flight (see fly_vehicle). On by itself for a model seen
                        // flying, or one standing with no wheels down (skids); B / Circle switches it by hand.
                        if (!same(c.flight.veh, veh)) {
                            c.flight = {};
                            c.flight.veh = veh;
                            const std::uint32_t model = A::GET_ENTITY_MODEL(veh);
                            const bool boat = hasIsBoat && A::IS_THIS_MODEL_A_BOAT(model);
                            const bool bike = hasOnBike && A::IS_PED_ON_ANY_BIKE(c.actor);
                            const bool noWheelsDown = hasOnAllWheels && !A::IS_VEHICLE_ON_ALL_WHEELS(veh) &&
                                A::GET_ENTITY_SPEED(veh) < 1.0f && !(hasInAir && A::IS_ENTITY_IN_AIR(veh));
                            c.flight.on = canFly && !boat && !bike && (known_aircraft(model) || noWheelsDown);
                            const int seats = hasModelSeats ? A::GET_VEHICLE_MODEL_NUMBER_OF_SEATS(model) : -1;
                            char line[176];
                            std::snprintf(line, sizeof(line), "story_probe: %s at the wheel of model %08X seats=%d bike=%d boat=%d wheelsDown=%d flight=%d",
                                          coop_menu::slot_tag(c.slotId), model, seats, int(bike), int(boat), int(!noWheelsDown), int(c.flight.on));
                            api->log(line);
                            if (c.flight.on) notify(c.slotId + 1, "flying: RT up, LT down, left stick to fly, B / Circle to switch off");
                        }
                        if (canFly && in.interactPressed && !navigating && !c.wheelOpen &&
                            (c.flight.on || A::GET_ENTITY_SPEED(veh) < 3.0f || (hasInAir && A::IS_ENTITY_IN_AIR(veh)))) {
                            c.flight.on = !c.flight.on;
                            c.flight.manual = true;
                            c.flight.vel = {};
                            if (c.flight.on) learn_aircraft(A::GET_ENTITY_MODEL(veh));
                            else g_flightModels.erase(std::remove(g_flightModels.begin(), g_flightModels.end(), A::GET_ENTITY_MODEL(veh)), g_flightModels.end());
                            notify(c.slotId + 1, c.flight.on ? "flying: RT up, LT down, left stick to fly, B / Circle to switch off"
                                                             : "flight off: driving as a car");
                            api->log(c.flight.on ? "story_probe: flight switched on by hand" : "story_probe: flight switched off by hand");
                        }
                        const bool flying = c.flight.on;
                        if (flying) {
                            fly_vehicle(c.flight, veh, in.moveFwd, in.steer, in.throttle - in.brake, in.boost, dt);
                            c.currentSteerBias = 0.0f;
                        }
                        // Bikes, scooters and bicycles: never thrown off by a bump; pushed along if the game's
                        // driving leaves them standing.
                        const bool onBike = !flying && hasOnBike && A::IS_PED_ON_ANY_BIKE(c.actor);
                        if (onBike && !same(c.bikeVeh, veh)) {
                            c.bikeVeh = veh;
                            c.bikeAssist = false;
                            c.bikeStallMs = 0;
                            if (hasKnockOff) A::SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE(c.actor, 1);
                            api->log((std::string("story_probe: ") + coop_menu::slot_tag(c.slotId) + " is riding a bike").c_str());
                        }
                        if (onBike && !c.bikeAssist && hasForwardSpeed) {
                            if (in.throttle > 0.3f && std::fabs(fwdSpeed) < 0.8f) {
                                if (!c.bikeStallMs) c.bikeStallMs = tNow;
                                else if (tNow - c.bikeStallMs > 1200) {
                                    c.bikeAssist = true;
                                    api->log("story_probe: the bike did not move with the throttle; the mod pushes it now");
                                }
                            } else {
                                c.bikeStallMs = 0;
                            }
                        }
                        if (onBike && c.bikeAssist) {
                            const int seats = hasModelSeats ? A::GET_VEHICLE_MODEL_NUMBER_OF_SEATS(A::GET_ENTITY_MODEL(veh)) : 2;
                            push_bike(veh, fwdSpeed, in.throttle, in.brake, in.steer, seats == 1, dt);
                        }

                        if (!flying) {
                        int action = 0;
                        if (in.handbrake) {
                            action = 6; // handbrake (sets 0x281E61A5 = 1.0f)
                        } else if (in.throttle > 0.15f) {
                            // In GTA VI build 1794606036, vtable 0x1466C39C0 drives straight without
                            // touching steering component 0x74D5E091: action 9 = 0.5f throttle (cruise),
                            // action 34 = 1.0f full throttle (matches P1 top speed).
                            if (!hasSteerBias && in.steerLeft) action = 7;
                            else if (!hasSteerBias && in.steerRight) action = 8;
                            else action = (in.boost || in.throttle > 0.65f) ? 34 : 9;
                        } else if (in.brake > 0.15f && fwdSpeed > 1.5f) {
                            action = 24; // foot brake without handbrake so high-speed braking does not spin out
                        } else if (in.brake > 0.15f) {
                            // When SET_VEHICLE_STEER_BIAS is available, use straight reverse (28)
                            // so steering is not doubled by actions 13/14.
                            action = hasSteerBias ? 28 : (in.steerLeft ? 13 : (in.steerRight ? 14 : 28));
                        } else if (!hasSteerBias && in.steerLeft) {
                            action = 4;
                        } else if (!hasSteerBias && in.steerRight) {
                            action = 5;
                        }

                        // Always keep a temp action alive (never let it expire while rolling or parked),
                        // otherwise ambient driver AI wakes up and yanks the car hard right toward the curb.
                        // Build 1794606036: action 1's update at RVA 0xACB0B0 writes light brake
                        // (0.2) and only runs its steering helper if the constructor flag is set.
                        // The TASK_VEHICLE_TEMP_ACTION native leaves that flag clear.
                        // (from v2.1.0) Coasting: action 40 keeps the steering centred without touching
                        // the pedals, and the pedals are let go of explicitly. Action 1 braked lightly.
                        constexpr int kCenteredSteeringAction = 40;
                        const bool coastWithCenteredSteering = hasVehicleControlFloat && action == 0;
                        const bool releasedThrottle = device != InputDevice::Keyboard && hasVehTempAction &&
                            driver_released_throttle(c.lastDriveAction, action);
                        if (hasVehTempAction) {
                            if (refresh_driver_task(c.lastDriveAction, action, c.lastVehActionMs, tNow)) {
                                const int tempAction = action != 0 ? action :
                                    (coastWithCenteredSteering ? kCenteredSteeringAction : 1);
                                A::TASK_VEHICLE_TEMP_ACTION(c.actor, veh, tempAction, kDriveTaskDurationMs);
                                if (dispatched()) {
                                    c.lastDriveAction = action;
                                    c.lastVehActionMs = tNow;
                                }
                            }
                            if (coastWithCenteredSteering) {
                                // The selector is rotated by 32 bits by the native; mode 2 matches the steer bias.
                                constexpr std::uint64_t kThrottleChannel = 0xEA0151DC00000000ull;
                                constexpr std::uint64_t kBrakeChannel = 0x0E83633C00000000ull;
                                constexpr std::uint64_t kHandbrakeChannel = 0x281E61A500000000ull;
                                constexpr int kScriptInputMode = 2;
                                using shvi::nativedb::_UNNAMED::_0x67ECBD982B3D09A5;
                                _0x67ECBD982B3D09A5(veh, kThrottleChannel, 0.0f, kScriptInputMode);
                                _0x67ECBD982B3D09A5(veh, kBrakeChannel, 0.0f, kScriptInputMode);
                                _0x67ECBD982B3D09A5(veh, kHandbrakeChannel, 0.0f, kScriptInputMode);
                            }
                        }
                        // Apply speed-sensitive, rate-limited steering after each task refresh.
                        const float targetBias = vehicle_steer_bias(in.steer, fwdSpeed);
                        c.currentSteerBias = step_vehicle_steer(c.currentSteerBias, targetBias, dt, releasedThrottle);
                        if (hasSteerBias) A::SET_VEHICLE_STEER_BIAS(veh, c.currentSteerBias);
                        }
                    } else {
                        c.currentSteerBias = 0.0f;
                        c.driveSpeed = {};
                        c.lastDriveAction = -1;
                        c.driveTaskVehicle = {};
                        c.flight.veh = {};
                        c.flight.on = false;
                        const bool inFrontPassenger = valid(veh) && hasGetSeat &&
                            same(A::GET_PED_IN_VEHICLE_SEAT(veh, kFrontPassengerSeat), c.actor);
                        const bool driverSeatOpen = inFrontPassenger &&
                            seat_free(veh, kDriverSeat, hasSeatFree) &&
                            !seat_reserved(veh, kDriverSeat, playerApproach, clones, c.actor, tNow);
                        const bool cloneAccelDown = in.accel && !in.aim;
                        // Left alone up front (P1 got out, nobody driving): slide over to the wheel.
                        const bool aloneInFront = driverSeatOpen && !(playerInVeh && same(playerVehicle, veh));
                        if (!aloneInFront) c.aloneInFrontSinceMs = 0;
                        else if (!c.aloneInFrontSinceMs) c.aloneInFrontSinceMs = tNow;
                        const bool autoShuffle = aloneInFront && !in.aim && !in.fire && !c.shuffleUntilMs &&
                            tNow >= c.aloneInFrontSinceMs + 1200;
                        // A shuffle that did not happen in time (seat task refused): seat at the wheel directly.
                        if (c.shuffleUntilMs && tNow >= c.shuffleUntilMs && driverSeatOpen &&
                            same(c.targetVeh, veh) && c.targetSeat == kDriverSeat) {
                            clear_clone_veh_target(c);
                            c.shuffleUntilMs = 0;
                            A::SET_PED_INTO_VEHICLE(c.actor, veh, kDriverSeat);
                            api->log("story_probe: seat shuffle stalled; moved to driver seat directly");
                            continue;
                        }
                        if (should_shuffle_to_driver(inFrontPassenger, driverSeatOpen, cloneAccelDown,
                                                     c.prevPassengerAccel, tNow, c.shuffleUntilMs) || autoShuffle) {
                            if ((playerInVeh && same(playerVehicle, veh)) || valid(exclusiveDriver.driver_for(veh))) {
                                exclusiveDriver.claim_driver(veh, c.actor);
                            }
                            c.wasAiming = false;
                            c.lastAimLock = {};
                            c.targetVeh = veh;
                            c.targetSeat = kDriverSeat;
                            c.targetVehUntilMs = tNow + 2200;
                            c.shuffleUntilMs = tNow + 1400;
                            if (hasShuffleSeat) {
                                A::TASK_SHUFFLE_TO_NEXT_VEHICLE_SEAT(c.actor, veh, kDriverSeat);
                            } else {
                                A::SET_PED_INTO_VEHICLE(c.actor, veh, kDriverSeat);
                            }
                            char shuffleLog[96];
                            std::snprintf(shuffleLog, sizeof(shuffleLog),
                                          "story_probe: %s voluntary shuffle to driver seat",
                                          coop_menu::slot_tag(c.slotId));
                            api->log(shuffleLog);
                            continue;
                        }
                        if (tNow < c.shuffleUntilMs) {
                            continue;
                        }
                        if (!driverSeatOpen) c.shuffleUntilMs = 0;
                        // Passenger drive-by: cycle weapon, aim and shoot from the window
                        if (weapon_wheel((in.l1Held || in.dpadRight) && !navigating)) {
                            in.aim = in.fire = false;
                            in.aimRight = in.aimUp = 0.0f;
                        }
                        if ((in.aim || in.fire) && finite(cpos)) {
                            const bool freshAim = !c.wasAiming;
                            c.wasAiming = true;
                            std::uint32_t w = clone_effective_weapon(c, hasGetCurWpn, hasHeldWpn);
                            if ((!is_firearm_weapon(w) || hand_held(w, hasWpnGroup)) && freshAim) {
                                cycle_clone_weapon(c, hasGiveWpnCol, hasHasWeapon, hasSetWeapon, hasGetCurWpn,
                                                   hasBestWpn, hasHeldWpn);
                                w = clone_effective_weapon(c, hasGetCurWpn, hasHeldWpn);
                            }
                            if (is_firearm_weapon(w) && c.freeAim.on) {
                                // R3 free aim from a passenger seat: aim the laser anywhere, behind included.
                                c.lastAimLock = {};
                                const Vec3 seat{cpos.x, cpos.y, cpos.z + 0.55f};
                                if (valid(veh)) turn_with_car(c.freeAim, veh, tNow);
                                steer_by_stick(c.freeAim, in.moveRight, in.moveFwd, dt);
                                c.freeAim.assist = assist_for(in.fire, c.freeAim.firedMs, tNow);
                                Vec3 aimPos = update_free_aim(c.freeAim, c.actor, seat, in.aimRight, in.aimUp, dt, hasRayProbe,
                                                              free_aim_friction(c.freeAim, seat, c.actor, player, clones, hasIsDead, friendlyFireEnabled));
                                aimPos = help_free_aim(c.freeAim, aimPos, seat, c.actor,
                                                       std::max(std::hypot(in.aimRight, in.aimUp), std::hypot(in.moveRight, in.moveFwd)), dt,
                                                       player, clones, hasIsDead, friendlyFireEnabled, 8.0f);
                                if (freshAim || tNow - c.lastAimTaskMs >= 250) {
                                    if (hasVehAimCoord) A::TASK_VEHICLE_AIM_AT_COORD(c.actor, aimPos);
                                    c.lastAimTaskMs = tNow;
                                }
                                if (in.fire) {
                                    fire_clone_weapon(c, w, aimPos, tNow, hasWpnGroup, hasMaxClip, hasReload, hasWpnEnt, hasShootIgnore, hasShootBullet, ammoNatives, infiniteAmmo);
                                }
                            } else if (is_firearm_weapon(w)) {
                                float aimDx = camFx, aimDy = camFy;
                                const Ref prevLock = c.lastAimLock;
                                const bool out = std::fabs(in.aimRight) > 0.72f;
                                const int step = in.manualSwitchDir ? in.manualSwitchDir
                                    : out && !c.aimStickHeld ? (in.aimRight > 0.0f ? 1 : -1) : 0;
                                if (out || std::fabs(in.aimRight) < 0.4f) c.aimStickHeld = out;
                                resolve_aim_direction(c.actor, in.aimRight, in.aimUp, camFx, camFy, camRx, camRy, hasForward,
                                                      aimDx, aimDy);
                                // Left stick: whoever is on that side of the car, or simply that way when there is nobody.
                                if (c.stickPick.turned(in.moveRight, in.moveFwd) && valid(veh)) {
                                    const Ref there = pick_ride_target_toward(c.actor, cpos, wrap_pi(car_yaw(veh) - c.stickPick.at),
                                                                              player, clones, friendlyFireEnabled, hasIsDead);
                                    c.stickPick.empty = !valid(there);
                                    if (valid(there)) c.lastAimLock = c.stickPick.chosen = there;
                                }
                                const bool thatWay = c.stickPick.held && c.stickPick.empty && valid(veh);
                                if (thatWay) {
                                    const float yaw = wrap_pi(car_yaw(veh) - c.stickPick.at);
                                    aimDx = std::cos(yaw);
                                    aimDy = std::sin(yaw);
                                }
                                const Ref target = c.lastAimLock = thatWay ? Ref{} : pick_ride_target(
                                    c.actor, cpos, c.lastAimLock, step, player, clones, friendlyFireEnabled, hasIsDead,
                                    freshAim && !valid(c.lastAimLock), &c.rideLockAt, same(c.lastAimLock, c.stickPick.chosen));
                                Vec3 aimPos{cpos.x + aimDx * 25.0f, cpos.y + aimDy * 25.0f, cpos.z + 0.4f};
                                if (valid(target)) {
                                    Vec3 tp = shot_point(c.actor, target, cpos);
                                    if (finite(tp)) aimPos = tp;
                                }
                                if (thatWay) {
                                    c.freeAim.hit = aimPos;
                                    c.freeAim.mark = true;
                                }
                                const bool lockChanged = !same(target, prevLock) || (thatWay && tNow - c.lastAimTaskMs >= 250);
                                if (freshAim || lockChanged || (tNow - c.lastAimTaskMs >= 1200)) {
                                    if (valid(target) && hasVehAimPed) A::TASK_VEHICLE_AIM_AT_PED(c.actor, target);
                                    else if (hasVehAimCoord) A::TASK_VEHICLE_AIM_AT_COORD(c.actor, aimPos);
                                    c.lastAimTaskMs = tNow;
                                }
                                if (in.fire) {
                                    fire_clone_weapon(c, w, aimPos, tNow, hasWpnGroup, hasMaxClip, hasReload, hasWpnEnt, hasShootIgnore, hasShootBullet, ammoNatives, infiniteAmmo, target);
                                }
                            }
                        } else if (c.wasAiming) {
                            c.wasAiming = false;
                            c.lastAimLock = {};
                            if (hasClearTask) A::CLEAR_PED_TASKS(c.actor, false, false);
                        }
                    }
                }
                continue;
            }
            c.prevPassengerAccel = false;
            c.shuffleUntilMs = 0;
            c.aloneInFrontSinceMs = 0;
            c.currentSteerBias = 0.0f;

            if (weapon_wheel(in.l1Held && !navigating)) continue;   // stand still with the wheel up

            // --- Cover: R1 / RB (Q on keyboard) ---
            // Takes cover at the wall, car or prop in front (or the nearest cover the game finds).
            // Aiming pops out to shoot; letting go goes back into the same cover. Press again, or
            // push the stick for a moment, to leave.
            {
                const bool coverBtn = in.r1Held && !navigating;
                const bool coverPress = coverBtn && !c.prevCoverBtn;
                c.prevCoverBtn = coverBtn;
                const std::string tag = coop_menu::slot_tag(c.slotId);
                if (coverPress && c.coverWanted) {
                    c.coverWanted = false;
                    if (hasClearTask) A::CLEAR_PED_TASKS(c.actor, false, false);
                    set_status((tag + ": out of cover").c_str());
                } else if ((coverPress || c.coverAskMs) && hasCoverTask && finite(cpos)) {
                    if (coverPress) c.coverAskMs = tNow;
                    float fx = 0.0f, fy = 0.0f;
                    const float mag = std::hypot(in.moveFwd, in.moveRight);
                    if (mag > 0.3f) {
                        fx = (camFx * in.moveFwd + camRx * in.moveRight) / mag;
                        fy = (camFy * in.moveFwd + camRy * in.moveRight) / mag;
                    } else if (hasForward) {
                        const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(c.actor);
                        const float fl = finite(f) ? std::hypot(f.x, f.y) : 0.0f;
                        if (fl > 0.01f) { fx = f.x / fl; fy = f.y / fl; }
                    }
                    if (coverPress) { c.coverDirX = fx; c.coverDirY = fy; }
                    fx = c.coverDirX;
                    fy = c.coverDirY;
                    Vec3 at = cpos;
                    bool found = false, waiting = false;
                    if (hasRayProbe && std::hypot(fx, fy) > 0.5f) {
                        // In front first, then to the sides and behind; each at hip and knee height.
                        constexpr float kTurns[] = {0.0f, 0.6f, -0.6f, 1.3f, -1.3f, 2.2f, -2.2f, kPi};
                        float best = 99.0f;
                        std::uint32_t site = kRayCover;
                        bool front = false;
                        for (const float turn : kTurns) {
                            const float dx = fx * std::cos(turn) - fy * std::sin(turn);
                            const float dy = fx * std::sin(turn) + fy * std::cos(turn);
                            for (const float dz : {0.0f, -0.45f}) {
                                const Vec3 from{cpos.x + dx * 0.4f, cpos.y + dy * 0.4f, cpos.z + dz};
                                const Vec3 to{cpos.x + dx * 4.0f, cpos.y + dy * 4.0f, cpos.z + dz};
                                const RayHit r = ask_ray(site++, c.actor, from, to, -1, c.actor);
                                if (!r.known) waiting = true;
                                if (!r.hit || front) continue;
                                if (std::fabs(r.normal.z) > 0.6f) continue;   // the ground or a slope, not a wall
                                if (hasAimedEntity && valid(r.entity) && A::IS_ENTITY_A_PED(r.entity)) continue;
                                const Vec3 spot{r.at.x - dx * 0.45f, r.at.y - dy * 0.45f, cpos.z};
                                if (!finite(spot)) continue;
                                const float d = std::sqrt(dist_sq(Vec3{r.at.x, r.at.y, cpos.z}, cpos));
                                if (d < best) { best = d; at = spot; found = true; }
                            }
                            if (found && turn == 0.0f) front = true;   // something in front wins
                        }
                    }
                    // The answers take a frame or two; go with what there is after a quarter of a second.
                    if (!waiting || tNow - c.coverAskMs > 250) {
                    c.coverAskMs = 0;
                    A::TASK_PUT_PED_DIRECTLY_INTO_COVER(c.actor, at, -1, true, 0.0f, false, false, 0, false, false, false);
                    c.coverWanted = true;
                    c.coverAt = at;
                    c.coverTaskMs = tNow;
                    c.coverMoveSinceMs = 0;
                    c.coverCheckUntilMs = tNow + 1000;
                    c.coverSeen = false;
                    c.coverFallback = false;
                    c.coverDuckMs = 0;
                    c.wasMoving = false;
                    set_status((tag + (found ? ": cover" : ": no cover within reach, crouching")).c_str());
                    char msg[160];
                    std::snprintf(msg, sizeof(msg), "story_probe: %s cover requested at %.1f %.1f %.1f (%s, %.1f m away)",
                                  tag.c_str(), at.x, at.y, at.z, found ? "wall/car/prop found" : "nothing within 4 m",
                                  std::sqrt(dist_sq(at, cpos)));
                    api->log(msg);
                    }
                }
                if (c.coverWanted && finite(cpos) && finite(c.coverAt) &&
                    dist_sq(cpos, c.coverAt) > 4.0f * 4.0f) c.coverWanted = false;   // moved off (pushed, ragdoll)
            }

            const std::uint32_t handWeapon = in.aim || in.fire || c.throwHeld ? clone_effective_weapon(c, hasGetCurWpn, hasHeldWpn) : 0;
            const WeaponKind handKind = weapon_kind(handWeapon, hasWpnGroup);
            // Empty hands or a bat: the trigger hits whoever is in reach, and aiming does not root them to the spot.
            if ((in.aim || in.fire) && finite(cpos) && (handKind == WeaponKind::Unarmed || handKind == WeaponKind::Melee)) {
                const bool press = in.fire && !c.meleeFireHeld;
                c.meleeFireHeld = in.fire;
                if (press) {
                    const Ref victim = melee_victim(c, cpos);
                    if (valid(victim)) {
                        start_melee(c, victim, cpos);
                        continue;
                    }
                    notify(c.slotId + 1, "nobody in reach to hit");
                }
                in.aim = in.fire = false;
            } else {
                c.meleeFireHeld = in.fire;
            }
            if (!in.fire) c.throwHeld = false;

            // The game was asked to throw: hands off until something flies, or it is clear that nothing will.
            if (c.throwTryMs) {
                const std::uint64_t since = tNow - c.throwTryMs;
                Vec3 at{};
                bool flies = in_the_air(c.actor, c.throwTryWeapon, at);
                // An earlier one still about is not this one: it has to be close to the hand.
                if (flies && (since < 60 || std::any_of(inAir.begin(), inAir.end(), [&](const Thrown& t) {
                        return t.own && t.weapon == c.throwTryWeapon && same(t.by, c.actor); })))
                    flies = since > 250 && dist_sq(at, cpos) < 2.5f * 2.5f;
                const int left = ammoNatives.read ? read_ammo(c.actor, c.throwTryWeapon).total : -1;
                const bool spent = c.throwTryAmmo > 0 && left >= 0 && left < c.throwTryAmmo;
                if (flies || spent) {
                    c.throwTryMs = 0;
                    c.throwPoseMs = tNow + 600;   // the arm comes down
                    c.throwNextMs = tNow + 900;
                    Thrown t{c.actor, c.slotId, c.throwTryWeapon, Lob{c.throwFrom, c.throwSpeed, c.throwSeconds}, tNow};
                    t.send(t.lob);
                    t.kind = t.weapon;
                    t.own = true;
                    t.at = flies ? at : t.lob.at(t.lob.seconds);
                    if (gameThrow.state != GameThrow::Works || since > 700) {
                        char msg[128];
                        std::snprintf(msg, sizeof(msg), "story_probe: %s threw it the game's way after %d ms (%s)", coop_menu::slot_tag(c.slotId),
                                      static_cast<int>(since), flies ? "seen flying" : "one less in the bag");
                        api->log(msg);
                    }
                    gameThrow.over(true, tNow);
                    if (infiniteAmmo && spent && hasSetAmmoByType)
                        if (const auto type = read_ammo(c.actor, c.throwTryWeapon).type)
                            A::SET_PED_AMMO_BY_TYPE(c.actor, type, c.throwTryAmmo, 0);
                    inAir.push_back(t);
                } else if (since > 1300 || inVeh) {
                    c.throwTryMs = 0;
                    gameThrow.over(false, tNow);
                    api->log("story_probe: the game's own throw sent nothing off, the mod throws it");
                    if (since < 3000 && !inVeh && clone_current_weapon(c.actor, hasGetCurWpn, hasHeldWpn) == c.throwTryWeapon)
                        throw_weapon(c, c.throwTryWeapon, Lob{c.throwFrom, c.throwSpeed, c.throwSeconds});
                }
            }
            if (c.throwTryMs || tNow < c.throwPoseMs) {
                c.throwHeld = in.fire;
                c.wasMoving = false;
                c.lastAimTaskMs = 0;   // aims again right after
                continue;
            }
            // Something to throw is never helped onto a person: it goes where the player points.
            const bool throwing = handKind == WeaponKind::Thrown;

            // --- Aiming, strafing and firing on foot (always-on clone auto-aim) ---
            if ((in.aim || in.fire) && finite(cpos)) {
                clear_clone_veh_target(c);
                const bool freshAim = !c.wasAiming;
                c.wasAiming = true;
                c.wasMoving = false;
                c.smoothedPace = 0.0f;
                c.stopDecelUntilMs = 0;
                if (hasMoveRate) A::SET_PED_MOVE_RATE_OVERRIDE(c.actor, 1.0f);

                float aimDx = camFx, aimDy = camFy;
                Ref target{};
                Vec3 aimPos{};
                if (throwing && !soloView && !c.freeAim.on) {
                    float fx = camFx, fy = camFy;
                    if (hasForward) {
                        const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(c.actor);
                        if (finite(f) && std::hypot(f.x, f.y) > 0.01f) { fx = f.x; fy = f.y; }
                    }
                    c.freeAim.start(fx, fy);
                    c.freeAim.on = true;
                    c.lastAimLock = {};
                }
                if (throwing) in.manualSwitchDir = 0;
                if (!soloView && in.manualSwitchDir && c.freeAim.on && !c.freeAim.picked) {
                    // Asked for somebody: lock on again.
                    const Ref next = switch_aim_target_directional({}, in.manualSwitchDir, c.actor, cpos, camRx, camRy, 42.0f, player,
                        clones, hasIsDead, friendlyFireEnabled, hasHumanPed, aimPriority);
                    if (valid(next)) {
                        c.lastAimLock = next;
                        c.freeAim.on = false;
                        in.manualSwitchDir = 0;
                    }
                }
                Vec3 shotPos{NAN, NAN, NAN};   // free aim: where the bullets go
                if (soloView) {
                    // Alone on screen: whatever the crosshair is on. No laser, no lock.
                    c.lastAimLock = {};
                    const Vec3 at = coopCam.soloAimPoint;
                    target = throwing ? Ref{} : coopCam.solo_victim(c.actor);
                    // Keeps track of walls between them and the player, which decides whether a shot counts.
                    if (valid(target) && g_sense.lost(c.actor, cpos, target) && !same(target, coopCam.soloPed)) target = {};
                    // The body turns towards a point close by: a far one moves metres with every nudge of the
                    // stick, and the aiming was started over each time before the gun was up.
                    const Vec3 chest{cpos.x, cpos.y, cpos.z + 0.45f};
                    const float far = std::sqrt(dist_sq(at, chest));
                    aimPos = far > 15.0f ? lerp_vec3(chest, at, 15.0f / far) : at;
                    if (!valid(target) || g_aimAssist == AimAssist::Off) shotPos = at;
                } else if (c.freeAim.on) {
                    c.lastAimLock = {};
                    // Raising the gun again aims where the player faces now, not where the laser was left.
                    if (freshAim && hasForward) {
                        const Vec3 f = A::GET_ENTITY_FORWARD_VECTOR(c.actor);
                        if (finite(f) && std::hypot(f.x, f.y) > 0.01f) c.freeAim.start(f.x, f.y);
                    }
                    const Vec3 chest{cpos.x, cpos.y, cpos.z + 0.45f};
                    c.freeAim.assist = !throwing && assist_for(in.fire, c.freeAim.firedMs, tNow);
                    aimPos = update_free_aim(c.freeAim, c.actor, chest, in.aimRight, in.aimUp, dt, hasRayProbe,
                                             throwing ? 1.0f : free_aim_friction(c.freeAim, chest, c.actor, player, clones,
                                                               hasIsDead, friendlyFireEnabled));
                    if (!throwing)
                        aimPos = help_free_aim(c.freeAim, aimPos, chest, c.actor, std::hypot(in.aimRight, in.aimUp), dt, player, clones,
                                               hasIsDead, friendlyFireEnabled, c.freeAim.picked ? 5.0f : 8.0f);
                    if (throwing) c.lastAimLock = {};
                    else if (lock_again(c.freeAim, c.lastAimLock, c.aimStickHeld, std::hypot(in.aimRight, in.aimUp)))
                        target = c.lastAimLock;
                    else if (const Ref next = next_target(c.freeAim, c.actor, cpos, std::hypot(in.aimRight, in.aimUp), 42.0f, player, clones,
                                                          hasIsDead, friendlyFireEnabled, hasHumanPed, aimPriority, tNow); valid(next))
                        target = c.lastAimLock = next;
                    if (!c.freeAim.picked) { c.freeAim.laser = false; c.freeAim.mark = !valid(target); }
                    if (throwing) c.freeAim.laser = c.freeAim.mark = false;   // the arc shows it
                    c.freeAim.origin = gun_point(c.actor, hasWpnEnt, hasBoneIndex && hasBonePos);
                    shotPos = aimPos;
                    if (finite(c.freeAim.hit)) aimPos = c.freeAim.hit;   // the body turns with the laser
                } else {
                    const Ref last = c.lastAimLock;
                    target = update_aim_lock(
                        c.lastAimLock, c.aimStickHeld, c.actor, cpos,
                        in.aimRight, in.aimUp, camFx, camFy, camRx, camRy,
                        42.0f, player, clones, hasForward, hasIsDead, friendlyFireEnabled, hasHumanPed,
                        aimDx, aimDy, in.manualSwitchDir, freshAim, aimPriority,
                        c.freeAim.recall(std::hypot(in.moveFwd, in.moveRight) > 0.3f, tNow), c.freeAim.lastLock);
                    if (valid(target)) c.freeAim.lockThreat = g_sense.threat(target);
                    if (!valid(target)) hand_over(c.freeAim, last, cpos, aimDx, aimDy);
                    aimPos = Vec3{cpos.x + aimDx * 25.0f, cpos.y + aimDy * 25.0f, cpos.z + 0.45f};
                }
                if (valid(target)) {
                    Vec3 tp = shot_point(c.actor, target, cpos);
                    if (finite(tp)) aimPos = tp;
                }
                if (!soloView) c.freeAim.remember(aimPos.x - cpos.x, aimPos.y - cpos.y, target, tNow);

                std::uint32_t w = clone_effective_weapon(c, hasGetCurWpn, hasHeldWpn);
                const bool armedNow = is_firearm_weapon(w);

                if (!armedNow) {
                    // Unarmed: R2 punches whoever is within reach (closest, preferring the side
                    // the player faces), not the far-off lock-on target.
                    if (in.fire && (freshAim || (tNow - c.lastAimTaskMs >= 700))) {
                        const Ref victim = melee_victim(c, cpos);
                        if (valid(victim)) {
                            start_melee(c, victim, cpos);
                            c.lastAimTaskMs = tNow;
                        } else if (freshAim) {
                            set_status((std::string(coop_menu::slot_tag(c.slotId)) + ": nobody in reach to punch").c_str());
                        }
                    }
                    continue;
                }

                if (hasHeading) {
                    float aimHdg = wrap_rad(std::atan2(-(aimPos.x - cpos.x), aimPos.y - cpos.y));
                    A::SET_ENTITY_HEADING(c.actor, aimHdg);
                }

                const bool instantAim = !valid(target) || team_aim(target, player, clones, friendlyFireEnabled);
                // Strafe while aiming, or hold aim stance with arms up when standing still
                if (hasAimWalkTask) {
                    const bool walking = (in.moveFwd * in.moveFwd + in.moveRight * in.moveRight) > 0.08f;
                    Vec3 go = cpos;
                    float aimSpeed = 0.0f;
                    if (walking) {
                        float mdx = camFx * in.moveFwd + camRx * in.moveRight;
                        float mdy = camFy * in.moveFwd + camRy * in.moveRight;
                        float mlen = std::hypot(mdx, mdy);
                        if (mlen > 0.001f) { mdx /= mlen; mdy /= mlen; }
                        const float ahead = 3.0f;
                        go = Vec3{cpos.x + mdx * ahead, cpos.y + mdy * ahead, cpos.z};
                        aimSpeed = 1.0f;
                    } else {
                        float adx = aimPos.x - cpos.x, ady = aimPos.y - cpos.y;
                        float an = std::max(0.1f, std::hypot(adx, ady));
                        go = Vec3{cpos.x + (adx / an) * 20.0f, cpos.y + (ady / an) * 20.0f, cpos.z};
                        aimSpeed = 0.0f;
                    }
                    const bool goMoved = (std::fabs(go.x - c.lastAimGo.x) + std::fabs(go.y - c.lastAimGo.y)) > (!walking ? 6.0f : 1.0f);
                    const bool aimMoved = aim_task_moved(aimPos, c.lastAimTarget, instantAim && valid(target));
                    if (!c.reload.sinceMs && (std::exchange(c.reload.aimAgain, false) || freshAim || walking != c.lastAimWalking ||
                                              goMoved || aimMoved || tNow - c.lastAimTaskMs >= 3500)) {
                        A::TASK_GO_TO_COORD_WHILE_AIMING_AT_COORD(c.actor, go, aimPos, aimSpeed, 0.5f, 0, instantAim ? 1 : 0, 0, Ref{});
                        c.lastAimTaskMs = tNow;
                        c.lastAimGo = go;
                        c.lastAimTarget = aimPos;
                        c.lastAimWalking = walking;
                    }
                }

                if (handKind == WeaponKind::Thrown) {
                    // Where it will come down is drawn while aiming; a press of the trigger throws.
                    Vec3 hand = gun_point(c.actor, hasWpnEnt, hasBoneIndex && hasBonePos);
                    if (!finite(hand)) hand = Vec3{cpos.x, cpos.y, cpos.z + 0.5f};
                    hand.z += 0.35f;
                    Vec3 land = finite(shotPos) ? shotPos : aimPos;
                    if (!finite(shotPos)) land.z = cpos.z - 0.9f;
                    constexpr float kReach = 32.0f;
                    const float flat = std::hypot(land.x - hand.x, land.y - hand.y);
                    if (flat > kReach) {
                        // Farther than an arm throws, or the sky: as far as it goes that way, down on the ground there.
                        land.x = hand.x + (land.x - hand.x) / flat * kReach;
                        land.y = hand.y + (land.y - hand.y) / flat * kReach;
                        const RayHit g = hasRayProbe ? ask_ray(kRayLand, c.actor, Vec3{land.x, land.y, cpos.z + 12.0f},
                                                               Vec3{land.x, land.y, cpos.z - 25.0f}, -1, c.actor) : RayHit{};
                        if (g.hit) c.throwGroundZ = g.at.z;
                        land.z = std::isfinite(c.throwGroundZ) && std::fabs(c.throwGroundZ - cpos.z) < 26.0f ? c.throwGroundZ : cpos.z - 0.9f;
                    }
                    const Lob lob = lob_to(hand, land, kReach + 1.0f);
                    c.throwFrom = lob.from;
                    c.throwSpeed = lob.speed;
                    c.throwSeconds = lob.seconds;
                    c.throwShownMs = tNow;
                    if (in.interactPressed && set_off_charges(c.slotId)) continue;
                    if (in.fire && !c.throwHeld && tNow >= c.throwNextMs) {
                        c.throwNextMs = tNow + 1100;
                        if (gameThrow.state == GameThrow::No) throw_weapon(c, w, lob);
                        else ask_throw(c, w, land);
                    }
                    c.throwHeld = in.fire;
                } else if (in.fire) {
                    fire_clone_weapon(c, w, finite(shotPos) ? shotPos : aimPos, tNow, hasWpnGroup, hasMaxClip, hasReload,
                                      hasWpnEnt, hasShootIgnore, hasShootBullet, ammoNatives, infiniteAmmo, target, nullptr, true);
                }
                continue;
            } else if (c.wasAiming) {
                c.wasAiming = false;
                c.lastAimLock = {};
                if (c.coverWanted && c.coverFallback) {
                    c.coverDuckMs = tNow;   // crouch again
                } else if (c.coverWanted && hasCoverTask && finite(c.coverAt)) {
                    // Back into the cover popped out of.
                    A::TASK_PUT_PED_DIRECTLY_INTO_COVER(c.actor, c.coverAt, -1, true, 0.0f, false, false, 0, false, false, false);
                    c.coverTaskMs = tNow;
                } else if (hasStand) {
                    A::TASK_STAND_STILL(c.actor, -1);
                }
            }
            if (c.coverWanted) {
                // Did the game's cover task take? If P2 never shows as going into or aiming from
                // cover within a second, fall back to walking to the spot and crouching there.
                const bool inCoverNow = (hasGoingCover && A::IS_PED_GOING_INTO_COVER(c.actor)) ||
                                        (hasAimFromCover && A::IS_PED_AIMING_FROM_COVER(c.actor));
                if (inCoverNow) c.coverSeen = true;
                if (c.coverCheckUntilMs && tNow >= c.coverCheckUntilMs) {
                    c.coverCheckUntilMs = 0;
                    char msg[128];
                    std::snprintf(msg, sizeof(msg), "story_probe: %s cover task %s", coop_menu::slot_tag(c.slotId),
                                  c.coverSeen ? "took (going into cover seen)" : "not seen; crouching at the spot instead");
                    api->log(msg);
                    if (!c.coverSeen && finite(c.coverAt) && finite(cpos)) {
                        c.coverFallback = true;
                        if (dist_sq(cpos, c.coverAt) > 0.8f * 0.8f) task_go_straight(c.actor, c.coverAt, 1.6f);
                        c.coverDuckMs = tNow + 1200;
                    }
                }
                if (c.coverFallback && !c.wasAiming && hasTaskDuck && tNow >= c.coverDuckMs &&
                    (!finite(c.coverAt) || dist_sq(cpos, c.coverAt) < 1.0f || tNow - c.coverTaskMs > 4000)) {
                    A::TASK_DUCK(c.actor, 4000);
                    c.coverDuckMs = tNow + 3000;
                }
                // Hold the stick for a moment to leave cover and walk.
                if (std::hypot(in.moveFwd, in.moveRight) > 0.7f) {
                    if (!c.coverMoveSinceMs) c.coverMoveSinceMs = tNow;
                } else {
                    c.coverMoveSinceMs = 0;
                }
                if (c.coverMoveSinceMs && tNow - c.coverMoveSinceMs >= 350) {
                    c.coverWanted = false;
                    c.coverMoveSinceMs = 0;
                } else if (!in.jumpPressed) {
                    c.wasMoving = false;
                    continue;
                }
                c.coverWanted = c.coverWanted && !in.jumpPressed;
            }

            if (in.jumpPressed && (hasClimb || hasJump) && (tNow - c.lastJumpMs > 700)) {
                c.lastJumpMs = tNow;
                if (hasMoveRate) A::SET_PED_MOVE_RATE_OVERRIDE(c.actor, 1.0f);
                c.wasMoving = false;
                c.smoothedPace = 0.0f;
                c.stopDecelUntilMs = 0;
                // Climb first: the game vaults or climbs whatever is in front, as it does for P1.
                // With nothing to climb, the check below turns it into a normal jump.
                if (hasClimb) {
                    A::TASK_CLIMB(c.actor, false);
                    c.climbCheckAtMs = hasJump ? tNow + 180 : 0;
                } else {
                    A::TASK_JUMP(c.actor, false);
                }
                continue;
            }
            if (c.climbCheckAtMs && tNow >= c.climbCheckAtMs) {
                c.climbCheckAtMs = 0;
                const bool climbing = (hasIsClimbing && A::IS_PED_CLIMBING(c.actor)) ||
                                      (hasIsVaulting && A::IS_PED_VAULTING(c.actor)) ||
                                      (hasIsJumping && A::IS_PED_JUMPING(c.actor));
                if (!climbing) {
                    A::TASK_JUMP(c.actor, false);
                    c.lastJumpMs = tNow;
                }
                continue;
            }
            if (c.climbCheckAtMs) continue;
            if (c.lastJumpMs && tNow - c.lastJumpMs < 350) continue;
            if (hasIsClimbing && A::IS_PED_CLIMBING(c.actor)) continue;   // let a vault finish

            if (c.crouched) {
                if (hasTaskDuck && tNow >= c.nextDuckMs) {
                    A::TASK_DUCK(c.actor, 4000);
                    c.nextDuckMs = tNow + 3000;
                }
                c.wasMoving = false;
                continue;
            }

            const float inputMag = std::min(1.0f, std::hypot(in.moveFwd, in.moveRight));
            bool sprintHeldNow = false;
            {
                // Tap A/Cross to run (as P1 does): a tap keeps the clone running until the stick is let go.
                const bool sprintDown = in.sprint;
                sprintHeldNow = sprintDown && c.sprintLatched && tNow - c.sprintDownSinceMs >= 350;
                if (sprintDown && !c.prevSprintDown) c.sprintDownSinceMs = tNow;
                if (sprintDown && !c.prevSprintDown && inputMag > 0.2f) c.sprintLatched = true;
                c.prevSprintDown = sprintDown;
                if (inputMag < 0.2f) c.sprintLatched = false;
                if (c.sprintLatched) in.sprint = true;
            }
            if (inputMag > 0.6f && finite(cpos)) {
                if (!c.moveCheckMs) {
                    c.moveCheckPos = cpos;
                    c.moveCheckMs = tNow;
                } else if (tNow >= c.moveCheckMs + 500) {
                    const bool stuck = dist_sq(cpos, c.moveCheckPos) < 0.35f * 0.35f;
                    if (!stuck) {
                        c.blockedSinceMs = 0;
                        c.blockedLogged = false;
                    } else if (!c.blockedSinceMs) {
                        c.blockedSinceMs = c.moveCheckMs;
                    }
                    if (stuck && !c.blockedLogged && tNow >= c.blockedSinceMs + 1500) {
                        c.blockedLogged = true;
                        char msg[128];
                        std::snprintf(msg, sizeof(msg), "story_probe: %s blocked while moving, %.1f m from P1",
                                      coop_menu::slot_tag(c.slotId), std::sqrt(dist_sq(cpos, ppos)));
                        api->log(msg);
                    }
                    c.moveCheckPos = cpos;
                    c.moveCheckMs = tNow;
                }
            } else {
                c.moveCheckMs = 0;
                c.blockedSinceMs = 0;
            }
            if (inputMag > 0.08f && finite(cpos)) {
                c.stopDecelUntilMs = 0;
                float dx = camFx * in.moveFwd + camRx * in.moveRight;
                float dy = camFy * in.moveFwd + camRy * in.moveRight;
                const float length = std::hypot(dx, dy);
                dx /= length;
                dy /= length;
                float heading = wrap_rad(std::atan2(-dx, dy));
                if (straightWalk && mode == MoveMode::Anim) {
                    // Turn the walk direction smoothly (fast for a sharp reversal) so a small stick or
                    // camera wobble does not make the clone plant its feet and turn.
                    if (!c.wasMoving || c.walkHeading < 0.0f) {
                        c.walkHeading = heading;
                    } else {
                        const float diff = wrap_pi(heading - c.walkHeading);
                        const float rate = (std::fabs(diff) > 2.0f ? 14.0f : 7.0f) * dt;
                        c.walkHeading = wrap_rad(c.walkHeading + clampf(diff, -rate, rate));
                        if (std::fabs(diff) < 0.03f) c.walkHeading = heading;
                    }
                    heading = c.walkHeading;
                    dx = -std::sin(heading);
                    dy = std::cos(heading);
                }
                const float targetPace = desired_walk_pace(inputMag, sprintHeldNow, in.walk, c.sprintLatched);
                const float paceAlpha = 1.0f - std::exp(-(targetPace > c.smoothedPace ? 12.0f : 16.0f) * dt);
                c.smoothedPace = c.wasMoving
                    ? (c.smoothedPace + (targetPace - c.smoothedPace) * paceAlpha)
                    : targetPace;

                if (mode == MoveMode::Anim && hasWalkTask) {
                    const bool nearWalkEnd = straightWalk && c.walkDestFar && finite(c.walkDest) &&
                        dist_sq(cpos, c.walkDest) < 3.0f * 3.0f;
                    // Low ray: cars and props only (map hits at that height are often stairs and
                    // kerbs, which the clone should keep walking up). Chest-high ray: walls too.
                    // Straight walk: a point well ahead, so the task never slows for arriving.
                    const float maxReach = straightWalk ? 12.0f : 4.5f;
                    float reach = maxReach;
                    std::uint32_t walkSite = kRayWalk;
                    for (const auto& [lift, flags] : {std::pair<float, int>{-0.25f, 2 | 16},
                                                      std::pair<float, int>{0.55f, 1 | 2 | 16}}) {
                        if (!hasRayProbe) break;
                        // Start half a metre out: from the body itself the ray hit the clone's own gun.
                        const Vec3 from{cpos.x + dx * 0.5f, cpos.y + dy * 0.5f, cpos.z + lift};
                        const Vec3 to{cpos.x + dx * maxReach, cpos.y + dy * maxReach, cpos.z + lift};
                        // 1 map, 2 vehicles, 16 objects
                        const RayHit r = ask_ray(walkSite++, c.actor, from, to, flags, c.actor, 0.985f);
                        if (r.hit) reach = std::min(reach, clampf(r.dist + 0.20f, 0.15f, maxReach));
                    }
                    // The way ahead turned out to be blocked sooner than the current task thinks.
                    const bool blockedSooner = c.wasMoving && tNow - c.lastWalkTaskMs >= 60 && reach < 3.0f &&
                        finite(c.walkDest) && c.walkDestFar && reach + 0.6f < std::sqrt(dist_sq(cpos, c.walkDest));
                    if (refresh_walk_task(c, heading, targetPace, tNow, straightWalk) || nearWalkEnd || blockedSooner) {
                        // Keep the navmesh target close (4.5 m) so it stays on the local navmesh
                        // near walls/curbs/vehicles instead of projecting inside obstacles.
                        // If a car, wall or prop is in the way, aim for the spot just in front of it:
                        // with the target beyond it the path planner walked the clone around it, so
                        // players could not walk up to a car (to vault it, say).
                        const Vec3 dest{cpos.x + dx * reach, cpos.y + dy * reach, cpos.z};
                        if (straightWalk) {
                            task_go_straight(c.actor, dest, targetPace);
                            c.walkDest = dest;
                            c.walkDestFar = reach > maxReach - 0.01f;
                            if (!straightWalkLogged) {
                                straightWalkLogged = true;
                                api->log("story_probe: P2-P4 walking with TASK_GO_STRAIGHT_TO_COORD (clone_walk = path to go back)");
                            }
                        } else {
                            A::TASK_GO_TO_COORD_ANY_MEANS(c.actor, dest, targetPace, Ref{}, false, 0, 0.0f);
                        }
                        c.lastWalkTaskMs = tNow;
                        c.lastTaskHdgRad = heading;
                        c.lastWalkPace = targetPace;
                    }
                    if (hasDesHeading) A::SET_PED_DESIRED_HEADING(c.actor, heading);
                    if (hasDesBlend) A::SET_PED_DESIRED_MOVE_BLEND_RATIO(c.actor, c.smoothedPace);
                } else {
                    const float speed = (in.sprint ? 6.5f : 2.4f) * inputMag;
                    const Vec3 next{cpos.x + dx * speed * dt, cpos.y + dy * speed * dt, cpos.z};
                    teleport_ped_safe(c.actor, next);
                    if (hasHeading) A::SET_ENTITY_HEADING(c.actor, heading);
                }
                c.wasMoving = true;
            } else if (c.wasMoving) {
                c.wasMoving = false;
                c.lastTaskHdgRad = -10.0f;
                c.smoothedPace = 0.0f;
                c.stopDecelUntilMs = 0;
                if (mode == MoveMode::Anim) {
                    if (hasDesBlend) A::SET_PED_DESIRED_MOVE_BLEND_RATIO(c.actor, 0.0f);
                    if (hasStand) A::TASK_STAND_STILL(c.actor, -1);
                    else if (hasClearTask) A::CLEAR_PED_TASKS(c.actor, false, false);
                }
            }
        }

        if (mateDotOn && !dotLook && dotLookTries < 60 && tNow >= dotLookMs) {
            dotLookMs = tNow + 3000;
            ++dotLookTries;
            dotLook = marker_look({"BLIP_STYLE_OBJECTIVE", "BLIP_STYLE_LOCATION", "BLIP_STYLE_WAYPOINT"});
            if (dotLook) {
                mateColour = {marker_look({"BLIP_STYLE_DEBUG_GREEN", "BLIP_STYLE_FRIENDLY"}),
                              marker_look({"BLIP_STYLE_DEBUG_YELLOW", "BLIP_STYLE_NEUTRAL"}),
                              marker_look({"BLIP_STYLE_DEBUG_PINK", "BLIP_STYLE_FRIENDLY"})};
            } else if (dotLookTries == 60) {
                api->log("story_probe: no known map marker look in this game, no dots on the map");
            }
        }
        // P2-P4 on the map, in their colours. Nobody in P1's own car: they are where P1's arrow is.
        if (mateDotOn) {
            std::array<Vec3, kMaxClones> mates;
            mates.fill(Vec3{NAN, NAN, NAN});
            for (const auto& c : clones) {
                if (c.slotId >= kMaxClones || detaching(c.actor) || !valid(c.actor) || !A::DOES_ENTITY_EXIST(c.actor)) continue;
                if (playerInVeh && hasGetVehUsing && same(A::GET_VEHICLE_PED_IS_USING(c.actor, false), playerVehicle)) continue;
                mates[c.slotId] = A::GET_ENTITY_COORDS(c.actor, true);
            }
            for (const auto& c : corpses)
                if (c.slotId < kMaxClones && !detaching(c.actor) && valid(c.actor) && A::DOES_ENTITY_EXIST(c.actor))
                    mates[c.slotId] = A::GET_ENTITY_COORDS(c.actor, true);
            for (std::size_t i = 0; i < mates.size(); ++i) {
                if (finite(mates[i])) mateDots[i].show(mates[i], tNow, dotLook, mateColour[std::min<std::size_t>(i, 2)], 1.0f);
                else mateDots[i].hide();
            }
        }

        // Which gun everyone holds, on change: the weapon code is where one of the crashes was.
        if (hasCurrentWeapon && tNow >= nextWeaponLogMs) {
            nextWeaponLogMs = tNow + 200;
            const auto note_weapon = [&](std::size_t slot, Ref ped) {
                std::uint32_t w = 0;
                if (!valid(ped) || !A::DOES_ENTITY_EXIST(ped) || !A::GET_CURRENT_PED_WEAPON(ped, shvi_p2u(&w), 0, false) ||
                    w == weaponSeen[slot]) return;
                weaponSeen[slot] = w;
                char line[96];
                std::snprintf(line, sizeof(line), "story_probe: P%d now holds %08X", slot == kMaxClones ? 1 : static_cast<int>(slot) + 2, w);
                api->log(line);
            };
            note_weapon(kMaxClones, player);
            for (const auto& c : clones)
                if (c.slotId >= 0 && c.slotId < kMaxClones) note_weapon(static_cast<std::size_t>(c.slotId), c.actor);
        }

        // Keep overhead player badges visible while the co-op menu is open.
        g_slow.done("P2-P4");
        if (menuAvailable) {
            reticles.clear();
            indicators.refresh(player, playerInVeh, clones, cloneInVehList,
                               healthAvailable && healthBars != coop_health::Mode::Off, dt);
            int players = 0;
            for (std::size_t i = 0; i < indicators.slots.size(); ++i)
                if (valid(indicators.slots[i].actor)) players |= 1 << i;
            if (loggedMode != healthBars || loggedPlayers != players) {
                char msg[112];
                std::snprintf(msg, sizeof(msg), "story_probe: Health Bars=%s active slots=%c%c%c%c health natives=%s",
                              coop_health::labels[static_cast<unsigned>(healthBars)],
                              players & 1 ? '1' : '-', players & 2 ? '2' : '-',
                              players & 4 ? '3' : '-', players & 8 ? '4' : '-', healthAvailable ? "yes" : "no");
                api->log(msg);
                loggedMode = healthBars;
                loggedPlayers = players;
            }
            if (ammoDisplay && players)
                indicators.sample_ammo(infiniteAmmo, ammoNatives, hasGetCurWpn, hasHeldWpn, hasGunCheck, tNow);
            float panelsEnd = 0.0f;
            if (players && (ammoDisplay || coop_health::hud(healthBars)))
                panelsEnd = append_health_hud(reticles, indicators, coop_health::hud(healthBars),
                                              weaponText == 0 ? 1.0f : (weaponText == 1 ? 1.12f : 1.3f),
                                              healthBars == coop_health::Mode::Hud);
            constexpr std::int32_t kSkelHeadHash = static_cast<std::int32_t>(0x34C53E77u); // skel_head in build 1794606036
            const auto append_head_badge = [&](Ref ped, bool inVehNow, shvi::ui::Color accent, const char* label,
                                               const coop_health::Gauge& gauge, ScreenSmooth& smooth) {
                if (!hasScreenCoord || !valid(ped)) return;
                const Vec3 basePos = A::GET_ENTITY_COORDS(ped, true);
                if (!finite(basePos)) return;
                Vec3 anchor{basePos.x, basePos.y, basePos.z + (inVehNow ? 0.95f : 1.05f)};
                if (hasBoneIndex && hasBonePos) {
                    const std::int32_t headIdx = A::GET_ENTITY_BONE_INDEX_BY_NAME(ped, kSkelHeadHash);
                    if (headIdx >= 0) {
                        const Vec3 headPos = A::GET_WORLD_POSITION_OF_ENTITY_BONE(ped, headIdx);
                        if (finite(headPos) && dist_sq(headPos, basePos) < 4.0f) {
                            anchor = Vec3{headPos.x, headPos.y, headPos.z + (inVehNow ? 0.40f : 0.32f)};
                        }
                    }
                }
                float sx = 0.0f, sy = 0.0f;
                if (!A::GET_SCREEN_COORD_FROM_WORLD_COORD(anchor, shvi_p2u(&sx), shvi_p2u(&sy))) return;
                if (inVehNow) smooth.follow(sx, sy, tNow);
                else smooth.ms = 0;
                if (sx < 0.02f || sx > 0.98f || sy < 0.03f || sy > 0.96f) return;

                append_badge(reticles, sx, sy, accent, label, gauge, healthBars);
            };

            // Everybody in one car: the tags stand still beside the map. Over the car they all sat in one spot anyway,
            // and they moved at the rate the game draws while frame generation made the picture behind them smoother.
            bool oneCar = playerInVeh && valid(playerVehicle) && hasGetVehUsing && players > 1;
            for (std::size_t i = 1; oneCar && i < indicators.slots.size(); ++i)
                oneCar = !valid(indicators.slots[i].actor) || (indicators.slots[i].inVehicle &&
                    same(A::GET_VEHICLE_PED_IS_USING(indicators.slots[i].actor, false), playerVehicle));
            float tagX = 0.200f;
            for (std::size_t i = 0; i < indicators.slots.size(); ++i) {
                const auto& slot = indicators.slots[i];
                if (oneCar && corpses.empty()) {
                    if (!valid(slot.actor)) continue;
                    append_badge(reticles, tagX, 0.952f, kPlayerColors[i], coop_menu::kPlayerTags[i], slot.gauge, healthBars, false);
                    tagX += 0.030f;
                    continue;
                }
                append_head_badge(slot.actor, slot.inVehicle, kPlayerColors[i], coop_menu::kPlayerTags[i], slot.gauge, badgeSmooth[i]);
            }

            std::vector<std::pair<const FreeAim*, shvi::ui::Color>> lasers;
            if (protCombat.freeAim.laser) lasers.push_back({&protCombat.freeAim, kPlayerColors[0]});
            if (p1Ride.fa.laser) lasers.push_back({&p1Ride.fa, kPlayerColors[0]});
            for (const auto& c : clones)
                if (c.freeAim.laser && c.slotId < 3) lasers.push_back({&c.freeAim, kPlayerColors[c.slotId + 1]});
            append_revive_overlay(reticles, tNow);
            for (const auto& laser : lasers) {
                append_laser(reticles, laser.first->origin, laser.first->hit, laser.second);
                // A real light in the world where the beam lands, so the dot sits on the surface.
                if (hasDrawLight) {
                    const Vec3 o = laser.first->origin, h = laser.first->hit;
                    const float len = std::sqrt(dist_sq(o, h));
                    const float back = len > 0.3f ? 0.12f / len : 0.0f;
                    const Vec3 spot{h.x + (o.x - h.x) * back, h.y + (o.y - h.y) * back, h.z + (o.z - h.z) * back};
                    if (finite(spot))
                        A::DRAW_LIGHT_WITH_RANGE(spot, laser.second.r, laser.second.g, laser.second.b, 0.9f, 12.0f);
                }
            }

            if (hasScreenCoord && !menu.IsOpen()) {
                // Where the camera is and which way it faces on the ground plane, for markers
                // pointing at targets that are off screen (behind the car, say).
                Vec3 viewPos{NAN, NAN, NAN};
                float viewFx = 0.0f, viewFy = 1.0f;
                if (coopCam.renderConfirmed) {
                    viewPos = coopCam.camPos;
                    const float fx = coopCam.lookAt.x - viewPos.x, fy = coopCam.lookAt.y - viewPos.y;
                    const float fl = std::hypot(fx, fy);
                    if (fl > 0.01f) { viewFx = fx / fl; viewFy = fy / fl; }
                } else if (hasFinalCamCoord && hasFinalCamRot) {
                    viewPos = A::GET_FINAL_RENDERED_CAM_COORD();
                    const Vec3 r = A::GET_FINAL_RENDERED_CAM_ROT(2);
                    if (finite(r)) { viewFx = -std::sin(r.z); viewFy = std::cos(r.z); }
                }
                // On screen: the usual reticle. Off screen: the same reticle pinned to the edge of an
                // oval around the centre, on the side the target is (bottom = behind the camera).
                const auto world_spot = [&](Vec3 tp, float& ex, float& ey, bool* pinned = nullptr) {
                    if (!finite(tp)) return false;
                    float sx = 0.0f, sy = 0.0f;
                    if (A::GET_SCREEN_COORD_FROM_WORLD_COORD(tp, shvi_p2u(&sx), shvi_p2u(&sy)) &&
                        sx >= 0.02f && sx <= 0.98f && sy >= 0.02f && sy <= 0.98f) {
                        ex = sx;
                        ey = sy;
                        return true;
                    }
                    if (!finite(viewPos)) return false;
                    if (pinned) *pinned = true;
                    const float rx = tp.x - viewPos.x, ry = tp.y - viewPos.y;
                    const float side = rx * viewFy - ry * viewFx;   // + is to the right of the view
                    const float ahead = rx * viewFx + ry * viewFy;
                    if (std::hypot(side, ahead) < 0.01f) return false;
                    const float a = std::atan2(side, ahead);
                    ex = 0.5f + std::sin(a) * 0.44f;
                    ey = 0.5f - std::cos(a) * 0.40f;
                    return true;
                };
                const auto append_world_marker = [&](Vec3 tp, shvi::ui::Color color, const char* tag) {
                    float ex = 0.0f, ey = 0.0f;
                    bool pinned = false;
                    if (!world_spot(tp, ex, ey, &pinned)) return;
                    if (pinned) color.a = 200;
                    coop_menu::Menu::AppendReticle(reticles, ex, ey, color, tag);
                };
                const auto append_lock_reticle = [&](Ref target, shvi::ui::Color color, const char* tag) {
                    if (!valid(target) || !A::DOES_ENTITY_EXIST(target)) return;
                    append_world_marker(target_aim_point(target), color, tag);
                };
                // A free-aim laser whose end is off screen gets an edge marker too.
                for (const auto& laser : lasers) {
                    const Vec3 h = laser.first->hit;
                    float sx = 0.0f, sy = 0.0f;
                    if (finite(h) && !(A::GET_SCREEN_COORD_FROM_WORLD_COORD(h, shvi_p2u(&sx), shvi_p2u(&sy)) &&
                                       sx >= 0.02f && sx <= 0.98f && sy >= 0.02f && sy <= 0.98f))
                        append_world_marker(h, laser.second, "");
                }
                // Auto aim with nobody locked: a faint crosshair where the gun points, without the laser.
                const auto append_quiet = [&](const FreeAim& fa, shvi::ui::Color color) {
                    color.a = 170;
                    if (fa.mark) append_world_marker(fa.hit, color, "");
                };
                append_quiet(protCombat.freeAim, kPlayerColors[0]);
                for (const auto& c : clones) if (c.slotId < 3) append_quiet(c.freeAim, kPlayerColors[c.slotId + 1]);
                // What the players marked for each other.
                for (std::size_t i = 0; i < g_pings.pings.size(); ++i) {
                    auto& p = g_pings.pings[i];
                    if (p.kind == TeamPings::None) continue;
                    if (tNow >= p.untilMs || (p.kind == TeamPings::Enemy && (!A::DOES_ENTITY_EXIST(p.ped) ||
                                              (hasIsDead && A::IS_ENTITY_DEAD(p.ped)) || g_sense.downed(p.ped)))) {
                        p = {};
                        continue;
                    }
                    if (p.kind == TeamPings::Enemy) {
                        const Vec3 now = A::GET_ENTITY_COORDS(p.ped, true);
                        if (finite(now)) p.at = now;
                    }
                    float ex = 0.0f, ey = 0.0f;
                    if (!world_spot(Vec3{p.at.x, p.at.y, p.at.z + (p.kind == TeamPings::Spot ? 0.1f : 1.15f)}, ex, ey)) continue;
                    char label[32];
                    const Vec3 from = indicators.slots[i].actor.lo || indicators.slots[i].actor.hi
                        ? A::GET_ENTITY_COORDS(indicators.slots[i].actor, true) : p.at;
                    if (p.kind == TeamPings::Here || !finite(from))
                        std::snprintf(label, sizeof(label), "%s: OVER HERE", coop_menu::kPlayerTags[i]);
                    else
                        std::snprintf(label, sizeof(label), p.kind == TeamPings::Enemy ? "%s: GET THEM %.0f m" : "%s: LOOK %.0f m",
                                      coop_menu::kPlayerTags[i], std::sqrt(dist_sq(from, p.at)));
                    append_badge(reticles, clampf(ex, 0.07f, 0.93f), clampf(ey, 0.06f, 0.94f), kPlayerColors[i], label, {}, coop_health::Mode::Off);
                }
                // Teammates out of view: which way and how far. Not the ones right next to the camera.
                if (finite(viewPos)) {
                    const auto edge_badge = [&](Ref who, std::size_t i, bool isDown) {
                        if (!valid(who) || !A::DOES_ENTITY_EXIST(who)) return;
                        const Vec3 at = A::GET_ENTITY_COORDS(who, true);
                        const float away = finite(at) ? std::sqrt(dist_sq(at, viewPos)) : 0.0f;
                        float ex = 0.0f, ey = 0.0f;
                        bool pinned = false;
                        if (away < 8.0f || away > 200.0f || !world_spot(at, ex, ey, &pinned) || !pinned) return;
                        char label[32];
                        std::snprintf(label, sizeof(label), isDown ? "%s DOWN %.0f m" : "%s %.0f m", coop_menu::kPlayerTags[i], away);
                        append_badge(reticles, clampf(ex, 0.06f, 0.94f), clampf(ey, 0.06f, 0.94f),
                                     isDown ? shvi::ui::Color{255, 88, 88, 255} : kPlayerColors[i], label, {}, coop_health::Mode::Off);
                    };
                    if (p1Down.active) edge_badge(player, 0, true);
                    for (std::size_t i = 0; i < indicators.slots.size(); ++i)
                        if (i || !p1Down.active) edge_badge(indicators.slots[i].actor, i, false);
                    for (const auto& c : corpses) if (c.slotId < kMaxClones && !detaching(c.actor)) edge_badge(c.actor, c.slotId + 1, true);
                }
                if (secondWind.active || (windShownMs && tNow - windShownMs < 2500)) {
                    const bool done = windShownMs && tNow - windShownMs < 2500;
                    constexpr float w = 0.17f, x0 = 0.5f - w * 0.5f, y0 = 0.200f;
                    const shvi::ui::Color gold{255, 205, 60, 255};
                    reticles.push_back({shvi::ui::DrawCmd::Rect, x0, y0, w, 0.042f, {12, 14, 18, 205}, {}});
                    char label[48];
                    if (done) std::snprintf(label, sizeof(label), "SECOND WIND!");
                    else std::snprintf(label, sizeof(label), "SECOND WIND  %d / %d", secondWind.kills, SecondWind::kNeeded);
                    reticles.push_back({shvi::ui::DrawCmd::Text, 0.5f, y0 + 0.006f, 0, 0, gold, label, .26f, shvi::ui::font::Bold, shvi::ui::Align::Center});
                    constexpr float pip = (w - 0.016f) / SecondWind::kNeeded;
                    for (int k = 0; k < SecondWind::kNeeded; ++k)
                        reticles.push_back({shvi::ui::DrawCmd::Rect, x0 + 0.008f + pip * static_cast<float>(k) + 0.001f, y0 + 0.030f, pip - 0.002f, 0.006f,
                                            done || k < secondWind.kills ? gold : shvi::ui::Color{54, 55, 62, 245}, {}});
                }
                {
                    float y0 = std::max(0.480f, panelsEnd + 0.006f);
                    for (std::size_t i = 0; i < notices.size(); ++i) {
                        if (tNow >= notices[i].untilMs) continue;
                        constexpr float w = 0.215f;
                        reticles.push_back({shvi::ui::DrawCmd::Rect, 0.97f - w, y0, w, 0.027f, {12, 14, 18, 205}, {}});
                        reticles.push_back({shvi::ui::DrawCmd::Rect, 0.97f - w, y0, 0.0025f, 0.027f, kPlayerColors[i], {}});
                        reticles.push_back({shvi::ui::DrawCmd::Text, 0.97f - w + 0.007f, y0 + 0.005f, 0, 0, kPlayerColors[i],
                                            std::string(coop_menu::kPlayerTags[i]) + "  " + notices[i].text, .22f,
                                            shvi::ui::font::Bold, shvi::ui::Align::Left});
                        y0 += 0.030f;
                    }
                }
                // The arc of a throw being aimed, and things in the air that only the mod knows of.
                const auto spot = [&](Vec3 p, float size, shvi::ui::Color ink) {
                    float x = 0.0f, y = 0.0f;
                    if (finite(p) && hasScreenCoord && A::GET_SCREEN_COORD_FROM_WORLD_COORD(p, shvi_p2u(&x), shvi_p2u(&y)))
                        reticles.push_back({shvi::ui::DrawCmd::Rect, x - size * 0.5f, y - size * 0.889f, size, size * 1.778f, ink, {}});
                };
                for (const auto& c : clones) {
                    if (c.slotId >= 3 || !c.throwShownMs || tNow - c.throwShownMs > 120) continue;
                    const Lob lob{c.throwFrom, c.throwSpeed, c.throwSeconds};
                    shvi::ui::Color ink = kPlayerColors[c.slotId + 1];
                    // The way it will fly, as one thin line, and a ring on the ground where it lands.
                    constexpr int kBends = 24;
                    float px = 0.0f, py = 0.0f;
                    bool had = false;
                    for (int k = 0; k <= kBends; ++k) {
                        float x = 0.0f, y = 0.0f;
                        const bool on = A::GET_SCREEN_COORD_FROM_WORLD_COORD(lob.at(lob.seconds * static_cast<float>(k) / kBends), shvi_p2u(&x), shvi_p2u(&y)) &&
                            x > -0.1f && x < 1.1f && y > -0.1f && y < 1.1f;
                        if (on && had) {
                            const float pixels = std::hypot((x - px) * 1920.0f, (y - py) * 1080.0f);
                            const int dots = std::clamp(static_cast<int>(pixels / 1.3f), 1, 120);
                            ink.a = static_cast<std::uint8_t>(60 + 150 * k / kBends);
                            for (int d = 0; d < dots; ++d) {
                                const float at = static_cast<float>(d) / static_cast<float>(dots);
                                constexpr float w = 2.0f / 1920.0f, h = 2.0f / 1080.0f;
                                reticles.push_back({shvi::ui::DrawCmd::Rect, px + (x - px) * at - w * 0.5f, py + (y - py) * at - h * 0.5f, w, h, ink, {}});
                            }
                        }
                        px = x;
                        py = y;
                        had = on;
                    }
                    const Vec3 land = lob.at(lob.seconds);
                    ink.a = 210;
                    for (int k = 0; k < 48; ++k) {
                        const float a = kTwoPi * static_cast<float>(k) / 48.0f;
                        spot(Vec3{land.x + std::cos(a) * 1.1f, land.y + std::sin(a) * 1.1f, land.z + 0.05f}, 0.0014f, ink);
                    }
                }
                append_challenge(reticles, challenge, tNow);
                if (callouts) {
                    float y0 = 0.245f;
                    const bool card = tNow < g_score.cardUntilMs;
                    for (std::size_t i = 0; i < g_score.streaks.size() && !card; ++i) {
                        const auto& k = g_score.streaks[i];
                        const char* name = TeamScore::streak_name(k.kills);
                        if (!name || tNow - k.ms >= 1800) continue;
                        shvi::ui::Color ink = kPlayerColors[i];
                        if (tNow - k.ms > 1300) ink.a = static_cast<std::uint8_t>(245.0f * (1.0f - static_cast<float>(tNow - k.ms - 1300) / 500.0f));
                        reticles.push_back({shvi::ui::DrawCmd::Text, 0.5f, y0, 0, 0, ink, std::string(coop_menu::kPlayerTags[i]) + "  " + name,
                                            k.kills > 4 ? .50f : .40f, shvi::ui::font::Bold, shvi::ui::Align::Center});
                        y0 += 0.036f;
                    }
                    if (card) {
                        std::array<bool, TeamScore::kPlayers> playing{};
                        for (std::size_t i = 0; i < playing.size(); ++i)
                            playing[i] = valid(indicators.slots[i].actor) || g_score.card[i].kills || g_score.card[i].downs || g_score.card[i].revives || g_score.card[i].assists;
                        append_fight_card(reticles, g_score.card, playing);
                    }
                }
                // P2-P4 panels (weapon wheel, controls card): P2 left, P3 right, P4 lower middle.
                using UiCmd = shvi::ui::DrawCmd;
                const auto panel_centre = [](std::size_t slotId, float& x, float& y) {
                    x = slotId == 0 ? 0.25f : (slotId == 1 ? 0.75f : 0.5f);
                    y = slotId == 2 ? 0.64f : 0.50f;
                };
                const auto ui_text = [&](float x, float y, const std::string& text, shvi::ui::Color color,
                                         float scale, bool bold, shvi::ui::Align align) {
                    UiCmd t{};
                    t.kind = UiCmd::Text;
                    t.x = x;
                    t.y = y;
                    t.text = text;
                    t.color = color;
                    t.scale = scale;
                    t.font = bold ? shvi::ui::font::Bold : shvi::ui::font::Regular;
                    t.align = align;
                    reticles.push_back(std::move(t));
                };
                // Over a person or a spot: who can do what with it, and which button does it.
                const auto over = [&](Vec3 at, float lift, const std::string& text, const std::string& button, shvi::ui::Color accent, std::uint8_t alpha) {
                    float x = 0.0f, y = 0.0f;
                    if (!finite(at) || !A::GET_SCREEN_COORD_FROM_WORLD_COORD(at, shvi_p2u(&x), shvi_p2u(&y)) || x < 0.02f || x > 0.98f || y < 0.05f || y > 0.97f) return;
                    const float w = 0.0046f * static_cast<float>(std::max(text.size(), button.size())) + 0.014f, h = button.empty() ? 0.026f : 0.043f;
                    const float x0 = clampf(x - w * 0.5f, 0.004f, 0.996f - w), y0 = std::max(0.01f, y - h - lift);
                    reticles.push_back({UiCmd::Rect, x0, y0, w, h, {12, 14, 18, static_cast<std::uint8_t>(alpha * 205 / 255)}, {}});
                    accent.a = alpha;
                    reticles.push_back({UiCmd::Rect, x0, y0 + h - 0.0026f, w, 0.0026f, accent, {}});
                    ui_text(x0 + w * 0.5f, y0 + 0.004f, text, {255, 255, 255, alpha}, 0.25f, true, shvi::ui::Align::Center);
                    if (!button.empty()) ui_text(x0 + w * 0.5f, y0 + 0.021f, button, accent, 0.21f, true, shvi::ui::Align::Center);
                };
                g_bubbles.erase(std::remove_if(g_bubbles.begin(), g_bubbles.end(), [&](const Bubble& b) {
                    return tNow >= b.untilMs || !A::DOES_ENTITY_EXIST(b.who); }), g_bubbles.end());
                for (const auto& b : g_bubbles) {
                    const Vec3 at = A::GET_ENTITY_COORDS(b.who, true);
                    const std::uint64_t left = b.untilMs - tNow;
                    over(Vec3{at.x, at.y, at.z + 1.12f}, 0.030f, b.text, {}, {235, 235, 235, 255}, left < 400 ? static_cast<std::uint8_t>(left * 255 / 400) : 255);
                }
                for (const auto& c : clones) {
                    if (c.slotId >= 3 || tNow > c.lookMs + 400 || (!valid(c.company) && !c.spot)) continue;
                    const std::string tag = coop_menu::slot_tag(c.slotId);
                    const std::string button = activeDevice(c) == InputDevice::Keyboard ? "L" : "D-pad right";
                    const shvi::ui::Color accent = kPlayerColors[c.slotId + 1];
                    if (valid(c.company)) {
                        // Not while one of the two is speaking.
                        if (!A::DOES_ENTITY_EXIST(c.company) || std::any_of(g_bubbles.begin(), g_bubbles.end(), [&](const Bubble& b) {
                                return same(b.who, c.company) || same(b.who, c.actor); }) || c.talkReplyMs) continue;
                        const Vec3 at = A::GET_ENTITY_COORDS(c.company, true);
                        const bool again = same(c.company, c.talkTo) && tNow - c.talkMs < 20000;
                        if (again && c.talkStep >= 2) continue;   // they said goodbye
                        over(Vec3{at.x, at.y, at.z + 1.0f}, 0.0f, tag + (again ? ": Keep talking" : ": Talk"), button, accent, 255);
                    } else {
                        over(Vec3{c.spotAt.x, c.spotAt.y, c.spotAt.z + 0.4f}, 0.0f, tag + ": " + spot_label(c.spotType), button, accent, 255);
                    }
                }
                for (const auto& c : clones) {
                    if (c.slotId >= 3) continue;
                    const shvi::ui::Color accent = kPlayerColors[c.slotId + 1];
                    float cx = 0.0f, cy = 0.0f;
                    panel_centre(c.slotId, cx, cy);
                    // The pictures are 2:1; width w is in screen x units, the height is scaled for 16:9.
                    const auto draw_icon = [&](std::uint32_t weapon, float x0, float y0, float w, shvi::ui::Color col) {
                        if (const std::string* file = weapon_art_file(weapon, weapon_kind(weapon, hasWpnGroup)))
                            reticles.push_back({UiCmd::Image, x0, y0, w, w * 0.5f * (16.0f / 9.0f), col, *file});
                    };
                    // Gun within reach, or the one just taken: picture and name.
                    if (!c.wheelOpen && !c.grabWeapon && tNow >= c.toastUntilMs && c.ladderNear && !c.ladderTaskMs) {
                        constexpr float cw = 0.19f, ch = 0.032f;
                        const float x0 = clampf(cx - cw * 0.5f, 0.01f, 0.99f - cw), y0 = 0.858f - ch;
                        reticles.push_back({UiCmd::Rect, x0, y0, cw, ch, {12, 14, 18, 215}, {}});
                        reticles.push_back({UiCmd::Rect, x0, y0, 0.003f, ch, accent, {}});
                        ui_text(x0 + cw * 0.5f, y0 + 0.007f, std::string(coop_menu::slot_tag(c.slotId)) + ": X / Square climbs the ladder",
                                {255, 255, 255, 255}, 0.25f, true, shvi::ui::Align::Center);
                    }
                    else if (!c.wheelOpen && !c.grabWeapon && tNow >= c.toastUntilMs && (valid(c.stashCar) || valid(c.lootBody))) {
                        const LootHold* bag = loot_bag(c.slotId);
                        const std::string what = valid(c.stashCar) && bag ? ": tap LB / L1 to stash " + loot_text(*bag) + " in the trunk"
                                                                          : std::string(": tap LB / L1 to search the body");
                        const float z = weaponText == 0 ? 1.0f : (weaponText == 1 ? 1.35f : 1.7f);
                        const float cw = 0.25f * z, ch = 0.032f * z;
                        const float x0 = clampf(cx - cw * 0.5f, 0.01f, 0.99f - cw), y0 = 0.858f - ch;
                        reticles.push_back({UiCmd::Rect, x0, y0, cw, ch, {12, 14, 18, 215}, {}});
                        reticles.push_back({UiCmd::Rect, x0, y0, 0.003f, ch, accent, {}});
                        ui_text(x0 + cw * 0.5f, y0 + 0.007f * z, std::string(coop_menu::slot_tag(c.slotId)) + what,
                                {255, 255, 255, 255}, 0.25f * z, true, shvi::ui::Align::Center);
                    }
                    if (!c.wheelOpen && (c.grabWeapon || tNow < c.toastUntilMs)) {
                        const bool offer = c.grabWeapon != 0;
                        const std::uint32_t w = offer ? c.grabWeapon : c.toastWeapon;
                        const float z = weaponText == 0 ? 1.0f : (weaponText == 1 ? 1.35f : 1.7f);
                        const float cw = (offer && valid(c.trunkVeh) && c.trunkGuns.size() > 1 ? 0.27f : 0.20f) * z, ch = 0.058f * z;
                        const float x0 = clampf(cx - cw * 0.5f, 0.01f, 0.99f - cw), y0 = 0.858f - ch;
                        reticles.push_back({UiCmd::Rect, x0, y0, cw, ch, {12, 14, 18, 215}, {}});
                        reticles.push_back({UiCmd::Rect, x0, y0, 0.003f, ch, accent, {}});
                        draw_icon(w, x0 + 0.008f * z, y0 + 0.007f * z, 0.05f * z, {255, 255, 255, 255});
                        ui_text(x0 + 0.064f * z, y0 + 0.008f * z, offer ? weapon_label(w, hasWpnGroup) : c.toast, {255, 255, 255, 255},
                                0.24f * z, true, shvi::ui::Align::Left);
                        ui_text(x0 + 0.064f * z, y0 + 0.032f * z, offer ? std::string(coop_menu::slot_tag(c.slotId)) +
                                    (!valid(c.trunkVeh) ? ": tap LB / L1 to pick up" : c.trunkGuns.size() < 2 ? ": tap LB / L1 to take it from the trunk" :
                                     ": trunk " + std::to_string(c.trunkPick + 1) + "/" + std::to_string(c.trunkGuns.size()) +
                                     ", tap LB / L1 takes, D-pad browses")
                                                                : std::string(coop_menu::slot_tag(c.slotId)),
                                accent, 0.21f * z, false, shvi::ui::Align::Left);
                    }
                    if (c.wheelOpen) {
                        const int n = static_cast<int>(c.wheelItems.size()) + 1;
                        // Any wider and P2's wheel runs off the left edge.
                        const float z = weaponText == 0 ? 1.0f : (weaponText == 1 ? 1.18f : 1.32f);
                        const auto item_hash = [&](int k) -> std::uint32_t {
                            return k == 0 ? 0u : c.wheelItems[static_cast<std::size_t>(k - 1)];
                        };
                        // Centre: the weapon being picked, big, with its name.
                        {
                            const std::uint32_t sel = item_hash(c.wheelPick + 1);
                            const float cw = 0.11f * z, ch = 0.12f * z;
                            reticles.push_back({UiCmd::Rect, cx - cw * 0.5f, cy - ch * 0.5f, cw, ch, {12, 14, 18, 215}, {}});
                            reticles.push_back({UiCmd::Rect, cx - cw * 0.5f, cy - ch * 0.5f, cw, 0.003f, accent, {}});
                            ui_text(cx, cy - ch * 0.5f + 0.006f * z, std::string(coop_menu::slot_tag(c.slotId)) + " WEAPONS",
                                    accent, 0.22f * z, true, shvi::ui::Align::Center);
                            if (wheelArt)
                                draw_icon(sel, cx - 0.04f * z, cy - 0.037f * z, 0.08f * z, {255, 255, 255, 255});
                            ui_text(cx, wheelArt ? cy + 0.034f * z : cy - 0.008f, weapon_label(sel, hasWpnGroup), {255, 255, 255, 255}, 0.26f * z, true,
                                    shvi::ui::Align::Center);
                        }
                        if (controlHints)
                            ui_text(cx, cy + 0.215f * z, c.wheelAll.size() > c.wheelItems.size()
                                ? "right stick to pick, R1 for the next of that kind, B drops it, let go of L1"
                                : "right stick to pick, B / Circle drops it, let go of L1", {220, 220, 220, 220}, 0.22f * z, false,
                                    shvi::ui::Align::Center);
                        for (int k = 0; k < n; ++k) {
                            const float a = kTwoPi * static_cast<float>(k) / static_cast<float>(n);
                            const float ix = cx + std::sin(a) * 0.125f * z, iy = cy - std::cos(a) * 0.165f * z;
                            const bool picked = (k - 1) == c.wheelPick;
                            const std::uint32_t h = item_hash(k);
                            const float bw = 0.09f * z, bh = 0.072f * z;
                            reticles.push_back({UiCmd::Rect, ix - bw * 0.5f, iy - bh * 0.5f, bw, bh,
                                                picked ? shvi::ui::Color{accent.r, accent.g, accent.b, 235}
                                                       : shvi::ui::Color{12, 14, 18, 205}, {}});
                            const shvi::ui::Color ink = picked ? shvi::ui::Color{10, 10, 10, 255}
                                                               : shvi::ui::Color{235, 235, 235, 255};
                            if (wheelArt)
                                draw_icon(h, ix - 0.025f * z, iy - bh * 0.5f + 0.003f, 0.05f * z, {255, 255, 255, 255});
                            ui_text(ix, wheelArt ? iy + bh * 0.5f - 0.024f * z : iy - 0.011f, weapon_label(h, hasWpnGroup), ink,
                                    (wheelArt ? 0.21f : 0.24f) * z, picked, shvi::ui::Align::Center);
                        }
                    } else if (controlHints && tNow < c.helpUntilMs) {
                        static const char* const kLines[] = {
                            "Walk  L stick     Run  tap A / Cross     Sprint  hold A / Cross     Jump, vault  X / Square",
                            "Aim  L2 (locks on)     Shoot  R2     Next target  flick R stick     Auto aim / laser  R3",
                            "Talk, sit down, lean on things  D-pad right",
                            "Pick up  tap L1     Next weapon  tap L1     Wheel  hold L1 (B drops a gun)     Driving: hold X / Square",
                            "Punch, hit  B / Circle     Crouch  L3     Car  Y / Triangle     Ladder  X / Square",
                            "Grenades: aim  L2, throw  R2; aim and B / Circle sets off sticky bombs",
                            "Cover  R1 (aim to pop out; R1 again or push the stick to leave)",
                            "Driving: R2 gas, L2 brake, R1 handbrake; hold L1 to aim, R1 to shoot",
                            "Riding along: L2 aims, the left stick points the gun around the car (down is behind)",
                            "Horn  hold L3 in any seat       D-pad: up marks a target, down gives ammo, hold left to catch up",
                            "Share: camera zoom on foot, camera distance in a car",
                            "Options: show or hide this card       Co-op menu  R1 + D-pad left (or F8)",
                        };
                        constexpr float w = 0.40f, lineH = 0.024f;
                        const float h = 0.040f + lineH * static_cast<float>(std::size(kLines));
                        const float x0 = cx - w * 0.5f, y0 = cy - h * 0.5f;
                        reticles.push_back({UiCmd::Rect, x0, y0, w, h, {12, 14, 18, 210}, {}});
                        reticles.push_back({UiCmd::Rect, x0, y0, w, 0.003f, accent, {}});
                        ui_text(x0 + 0.010f, y0 + 0.008f, std::string(coop_menu::slot_tag(c.slotId)) + " CONTROLS",
                                accent, 0.28f, true, shvi::ui::Align::Left);
                        for (std::size_t k = 0; k < std::size(kLines); ++k)
                            ui_text(x0 + 0.010f, y0 + 0.036f + lineH * static_cast<float>(k), kLines[k],
                                    {230, 230, 230, 255}, 0.22f, false, shvi::ui::Align::Left);
                    }
                }
                if (valid(p1Ride.lock)) {
                    append_lock_reticle(p1Ride.lock, {80, 235, 255, 235},
                                        protCombat.usingKeyboard ? "P1 [Q/E]" : "P1 [LB/RB]");
                }
                if (coopCam.active && valid(protCombat.aimLock)) {
                    append_lock_reticle(protCombat.aimLock, {80, 235, 255, 235},
                                        protCombat.usingKeyboard ? "P1 [Q/E]" : "P1 [LB/RB]");
                }
                if (coopCam.active && coopCam.solo && coopCam.soloAim) {
                    const shvi::ui::Color ink = coopCam.soloOnPed && aimed_at(coopCam.soloPed) == AimedAt::Enemy ? shvi::ui::Color{235, 60, 50, 240}
                                                                  : shvi::ui::Color{255, 255, 255, 230};
                    reticles.push_back({UiCmd::Rect, 0.5f - 0.0012f, 0.5f - 0.0021f, 0.0024f, 0.0042f, ink, {}});
                    reticles.push_back({UiCmd::Rect, 0.5f - 0.0105f, 0.5f - 0.0010f, 0.0060f, 0.0020f, ink, {}});
                    reticles.push_back({UiCmd::Rect, 0.5f + 0.0045f, 0.5f - 0.0010f, 0.0060f, 0.0020f, ink, {}});
                    reticles.push_back({UiCmd::Rect, 0.5f - 0.0006f, 0.5f + 0.0080f, 0.0012f, 0.0105f, ink, {}});
                    reticles.push_back({UiCmd::Rect, 0.5f - 0.0006f, 0.5f - 0.0185f, 0.0012f, 0.0105f, ink, {}});
                }
                // Hit markers, at whatever each player is aiming with.
                for (std::size_t i = 0; i < g_hits.marks.size(); ++i) {
                    auto& m = g_hits.marks[i];
                    // The game notices a death a moment after the bullet.
                    if (m.ms && m.kind != HitMarks::Kill && tNow - m.ms < 600 && hasIsDead && valid(m.target) &&
                        A::DOES_ENTITY_EXIST(m.target) && A::IS_ENTITY_DEAD(m.target))
                        m = {tNow, HitMarks::Kill, m.target, target_aim_point(m.target)};
                    const float fresh = g_hits.fresh(i, tNow);
                    if (fresh <= 0.0f) continue;
                    const FreeAim* line = nullptr;
                    bool alone = false;
                    if (i == 0) {
                        line = p1Ride.fa.laser ? &p1Ride.fa : protCombat.freeAim.laser || protCombat.freeAim.mark ? &protCombat.freeAim : nullptr;
                    } else {
                        for (const auto& c : clones) {
                            if (c.slotId + 1 != i) continue;
                            if (c.freeAim.laser || c.freeAim.mark) line = &c.freeAim;
                            alone = coopCam.active && coopCam.solo && coopCam.soloAim;
                        }
                    }
                    float hx = 0.5f, hy = 0.5f;
                    if (!alone) {
                        Vec3 at = m.at;
                        if (line && m.kind != HitMarks::Kill) at = line->hit;
                        else if (valid(m.target) && m.kind != HitMarks::Kill && A::DOES_ENTITY_EXIST(m.target)) at = target_aim_point(m.target);
                        if (!world_spot(at, hx, hy)) continue;
                    }
                    append_hit_mark(reticles, hx, hy, m.kind, fresh);
                }
                if (targetDot && !(coopCam.active && coopCam.solo)) {
                    const auto mark = [&](Ref lock, const FreeAim& fa) {
                        const bool line = fa.laser || fa.mark;
                        const Ref on = valid(lock) ? lock : line ? fa.onEntity : Ref{};
                        const AimedAt what = aimed_at(on);
                        float ex = 0.0f, ey = 0.0f;
                        if (what != AimedAt::Nobody && world_spot(valid(lock) ? target_aim_point(lock) : fa.hit, ex, ey))
                            append_target_dot(reticles, ex, ey, what);
                    };
                    if (p1Ride.aiming) mark(p1Ride.lock, p1Ride.fa);
                    else if (coopCam.active) mark(protCombat.aimLock, protCombat.freeAim);
                    for (const auto& c : clones)
                        if ((c.wasAiming || c.rideAiming) && c.slotId < 3)
                            mark(c.freeAim.laser || !c.wasAiming ? Ref{} : c.lastAimLock, c.freeAim);
                }
                for (const auto& c : clones) {
                    if (c.wasAiming && valid(c.lastAimLock) && c.slotId < 3) {
                        append_lock_reticle(c.lastAimLock, kPlayerColors[c.slotId + 1], coop_menu::slot_tag(c.slotId));
                    }
                    if (c.breakFreeHint && valid(c.actor) && A::DOES_ENTITY_EXIST(c.actor) && c.slotId < 3) {
                        const Vec3 cp = A::GET_ENTITY_COORDS(c.actor, true);
                        float sx = 0.0f, sy = 0.0f;
                        if (finite(cp) &&
                            A::GET_SCREEN_COORD_FROM_WORLD_COORD(Vec3{cp.x, cp.y, cp.z + 1.05f},
                                                                 shvi_p2u(&sx), shvi_p2u(&sy)) &&
                            sx >= 0.02f && sx <= 0.90f && sy >= 0.05f && sy <= 0.95f) {
                            char promptText[48];
                            std::snprintf(promptText, sizeof(promptText), "%s: Square/X/Space break free!", coop_menu::slot_tag(c.slotId));
                            reticles.push_back({shvi::ui::DrawCmd::Text, sx, sy, 0, 0, {255, 230, 80, 255}, promptText});
                        }
                    }
                }
            }
            if (!reticles.empty()) shvi::ui::Submit(menuRenderer, reticles);
            g_slow.done("drawing");
        }
    }
}

} // namespace

extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* api) {
    if (!shvi_api_compatible(api) || !api->native_exists ||
        !SHVI_API_HAS(api, native_call_succeeded) || !api->native_call_succeeded)
        return SHVI_E_ABI_MISMATCH;
    shvi::api() = api;
    const char* demo = std::getenv("LARP_COOP_DEMO");
    g_demoEnabled = demo && std::string_view(demo) == "1";
    if (SHVI_API_HAS(api, keyboard_register) && api->keyboard_register) {
        g_keyboardRegistered = api->keyboard_register(&on_key, nullptr) == SHVI_OK;
    }
    api->log("story_probe: loaded (actor lifecycle, co-op ABI 1.8)");
    if (g_demoEnabled) api->log("story_probe: main input transfer enabled for testing");
    return api->script_register(SHVI_THIS_MODULE, run, nullptr);
}
