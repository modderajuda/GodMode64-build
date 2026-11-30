// GodMode64 v1.3 -- AML mod for GTA San Andreas (Android 2.10, arm64)
//
// *** RECONSTRUCTED SOURCE ***
// Rebuilt by reading the disassembly of libGodMode64.so and cross-checking
// struct offsets / enum values against the DWARF of libGTASA.so.
// Behaviour is meant to be equivalent to the shipped binary; variable names,
// comments and code layout are NOT the original ones.
//
// What it does (player only):
//   * no damage            -> CPedDamageResponseCalculator::ComputeDamageResponse hook
//   * no death             -> CTaskComplexDie::CreateFirstSubTask / CTaskSimpleDie::ProcessPed hooks
//   * "vehicle died" event -> CEventVehicleDied::AffectsPed hook (player is never affected)
//   * infinite breath      -> CPlayerPed::HandlePlayerBreath hook + per-frame refill
//   * infinite sprint      -> CPlayerPed::HandleSprintEnergy hook + per-frame refill
//   * per-frame tick       -> CGame::Process hook: refill health/armour/breath/sprint,
//                             show a help message once, and pull the player out of a
//                             wrecked vehicle (script warp, then CTaskSimpleCarSetPedOut fallback)
#include <android/log.h>
#include <dlfcn.h>
#include <stddef.h>
#include <stdint.h>
#include "aml_min.h"

#define TAG "GodMode"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

// ---------------------------------------------------------------- game layout
// Offsets confirmed with libGTASA.so DWARF unless noted.
namespace off {
    // CEntity / CPlaceable
    constexpr size_t kPlaceablePos    = 8;     // CPlaceable::m_transform (x,y,z when there is no matrix)
    constexpr size_t kPlaceableMatrix = 24;    // CPlaceable::m_pMat
    constexpr size_t kEntityFlags     = 40;    // CEntity::m_nFlags (byte 0: bUsesCollision=0x01, bIsVisible=0x80)
    constexpr size_t kEntityTypeStat  = 90;    // (m_nStatus << 3) | m_nType ; STATUS_WRECKED == 5
    // CMatrix
    constexpr size_t kMatRightX = 0;           // CMatrix::xx
    constexpr size_t kMatRightY = 4;           // CMatrix::yx
    constexpr size_t kMatPosX = 48, kMatPosY = 52, kMatPosZ = 56; // tx, ty, tz
    // CPed
    constexpr size_t kPedPlayerData = 1344;    // CPed::m_pPlayerData
    constexpr size_t kPedState      = 1356;    // CPed::m_nPedState (PED_DIE=54, PED_DEAD=55)
    constexpr size_t kPedFlagsHi    = 1413;    // byte 1 of CPed::m_nPedFlags; bit0 == "in vehicle"
    constexpr size_t kPedHealth     = 1708;    // CPed::m_nHealth (float)
    constexpr size_t kPedMaxHealth  = 1712;    // CPed::m_nMaxHealth
    constexpr size_t kPedArmour     = 1716;    // CPed::m_nArmour
    constexpr size_t kPedVehicle    = 1800;    // CPed::m_pMyVehicle
    // CPlayerPedData
    constexpr size_t kDataSprint = 36;         // m_fSprintEnergy
    constexpr size_t kDataBreath = 88;         // m_fBreath
    // CPlayerInfo (CWorld::Players[2])
    constexpr size_t kInfoSize      = 0x1D8;
    constexpr size_t kInfoMaxHealth = 395;     // uint8
    constexpr size_t kInfoMaxArmour = 396;     // uint8
    // CPedDamageResponseCalculator
    constexpr size_t kCalcRawDamage = 8;       // m_fRawDamage
    // CRunningScript
    constexpr size_t kScriptBaseIP = 24, kScriptCurIP = 32;
}

constexpr uint32_t PED_DIE            = 54;    // (state & ~1) == 54  ->  DIE or DEAD
constexpr int      STAT_SPRINT_ENERGY = 7;     // eStatModAbilities
constexpr int      STAT_BREATH        = 8;
constexpr uint8_t  STATUS_WRECKED     = 5;
constexpr uintptr_t kPlayersGotOffset = 0x84E7A8; // fallback: slot in libGTASA.so holding &CWorld::Players

struct CPed;
struct CVector { float x, y, z; };

template <class T> static inline T& F(const void* base, size_t offset) {
    return *reinterpret_cast<T*>(const_cast<char*>(static_cast<const char*>(base)) + offset);
}

// ---------------------------------------------------------------- state
static IAML* g_aml = nullptr;

// resolved game functions
static CPed* (*s_FindPlayerPed)(int)                         = nullptr; // FindPlayerPed(int)
static float (*s_GetFatAndMuscle)(int)                       = nullptr; // CStats::GetFatAndMuscleModifier(eStatModAbilities)
static void  (*s_SetHelpMessage)(const char*, const uint16_t*, bool, bool, bool, unsigned) = nullptr;
static void*  s_Players                                      = nullptr; // CWorld::Players

// originals of hooked functions
static void (*o_ComputeDamage)(void*, CPed*, void*, bool)    = nullptr;
static bool (*o_VehicleDiedAffects)(void*, CPed*)            = nullptr;
static void (*o_HandleBreath)(CPed*, bool, float)            = nullptr;
static bool (*o_HandleSprint)(CPed*, bool, float)            = nullptr;
static void*(*o_DieCreateFirstSubTask)(void*, CPed*)         = nullptr;
static bool (*o_DieProcessPed)(void*, CPed*)                 = nullptr;
static void (*o_GameProcess)()                               = nullptr;

// non-hooked helpers for the wreck exit
static void  (*s_CarSetPedOutCtor)(void*, void*, int, bool)  = nullptr; // CTaskSimpleCarSetPedOut(CVehicle*, int, bool)
static bool  (*s_CarSetPedOutProcess)(void*, CPed*)          = nullptr; // ::ProcessPed(CPed*)
static void  (*s_CarSetPedOutDtor)(void*)                    = nullptr; // ::~CTaskSimpleCarSetPedOut()
static int   (*s_ComputeDoorToExit)(void*, CPed*)            = nullptr; // CCarEnterExit::ComputeTargetDoorToExit
static void  (*s_ProcessOneCommand)(void*)                   = nullptr; // CRunningScript::ProcessOneCommand
static int   (*s_GetPedRef)(CPed*)                           = nullptr; // CPools::GetPedRef
static void  (*s_Teleport)(CPed*, CVector, uint8_t)          = nullptr; // CPed::Teleport(CVector, uchar)
static void  (*s_RemoveAndAdd)(CPed*)                        = nullptr; // CPhysical::RemoveAndAdd
static float (*s_FindGroundZ)(float, float, float, bool*, void**) = nullptr; // CWorld::FindGroundZFor3DCoord

// per-frame bookkeeping
static float g_maxBreath   = 0.f;   // highest breath value ever seen (used if the stat call fails)
static float g_maxSprint   = 0.f;
static bool  g_helpShown   = false;
static int   g_cooldown    = 0;     // frames left after a wreck exit
static int   g_wreckTimer  = 0;     // frames spent in the current wrecked vehicle
static int   g_wreckTries  = 0;
static void* g_wreckVeh    = nullptr;

// fake CRunningScript + bytecode buffer used to run "warp_char_from_car_to_coord"
alignas(16) static char     g_script[512];
alignas(16) static uint8_t  g_scriptCode[22];
static uint16_t             g_helpText[59];
static char                 g_helpKey[8] = "GODMODE";

// ---------------------------------------------------------------- mod info
static ModInfoDesc g_modInfo = {
    "net.godmode.aml", "God Mode", "1.3", "Claude", nullptr, 1, 3, 0
};

// ---------------------------------------------------------------- helpers
static inline bool IsPlayer(CPed* ped) {
    return ped && s_FindPlayerPed && s_FindPlayerPed(-1) == ped;
}
static inline bool IsDyingOrDead(CPed* ped) {
    return (F<uint32_t>(ped, off::kPedState) & ~1u) == PED_DIE;
}
static inline bool InVehicle(CPed* ped) {
    return F<uint8_t>(ped, off::kPedFlagsHi) & 1;
}

// CWorld::Players[0 or 1] that belongs to this ped, or null
static char* PlayerInfoFor(CPed* ped) {
    char* pl = static_cast<char*>(s_Players);
    if (!pl) return nullptr;
    if (F<void*>(pl, 0) == ped) return pl;
    if (F<void*>(pl, off::kInfoSize) == ped) return pl + off::kInfoSize;
    return nullptr;
}
static float TargetHealth(CPed* ped) {
    char* info = PlayerInfoFor(ped);
    uint8_t stat = info ? F<uint8_t>(info, off::kInfoMaxHealth) : 0;
    float hp = stat ? (float)stat : F<float>(ped, off::kPedMaxHealth);
    if (hp < 100.f) hp = 100.f;
    return hp;
}
static float TargetArmour(CPed* ped) {
    char* info = PlayerInfoFor(ped);
    float ar = info ? (float)F<uint8_t>(info, off::kInfoMaxArmour) : 0.f;
    if (ar < 100.f) ar = 100.f;
    return ar;
}
static void RefillHealth(CPed* ped) {
    float t = TargetHealth(ped);
    if (F<float>(ped, off::kPedHealth) < t) F<float>(ped, off::kPedHealth) = t;
}
static void RefillArmour(CPed* ped) {
    float t = TargetArmour(ped);
    if (F<float>(ped, off::kPedArmour) < t) F<float>(ped, off::kPedArmour) = t;
}
static void RefillBreath(CPed* ped) {
    void* pd = F<void*>(ped, off::kPedPlayerData);
    if (!pd) return;
    float cur = F<float>(pd, off::kDataBreath);
    float mx = s_GetFatAndMuscle ? s_GetFatAndMuscle(STAT_BREATH) : 0.f;
    if (!(mx > 0.f)) { if (g_maxBreath < cur) g_maxBreath = cur; mx = g_maxBreath; }
    if (F<float>(pd, off::kDataBreath) < mx) F<float>(pd, off::kDataBreath) = mx;
}
static void RefillSprint(CPed* ped) {
    void* pd = F<void*>(ped, off::kPedPlayerData);
    if (!pd) return;
    float cur = F<float>(pd, off::kDataSprint);
    float mx = s_GetFatAndMuscle ? s_GetFatAndMuscle(STAT_SPRINT_ENERGY) : 0.f;
    if (!(mx > 0.f)) { if (g_maxSprint < cur) g_maxSprint = cur; mx = g_maxSprint; }
    if (F<float>(pd, off::kDataSprint) < mx) F<float>(pd, off::kDataSprint) = mx;
}

// ---------------------------------------------------------------- hooks
// CPedDamageResponseCalculator::ComputeDamageResponse(CPed*, CPedDamageResponse&, bool)
static void Hook_ComputeDamage(void* calc, CPed* ped, void* resp, bool flag) {
    if (!IsPlayer(ped) || IsDyingOrDead(ped)) { o_ComputeDamage(calc, ped, resp, flag); return; }

    float savedDamage = F<float>(calc, off::kCalcRawDamage);
    float oldHealth   = F<float>(ped, off::kPedHealth);
    float oldArmour   = F<float>(ped, off::kPedArmour);

    F<float>(calc, off::kCalcRawDamage) = 0.f;
    F<float>(ped,  off::kPedArmour)     = 0.f;
    o_ComputeDamage(calc, ped, resp, flag);
    F<float>(calc, off::kCalcRawDamage) = savedDamage;
    F<float>(ped,  off::kPedArmour)     = oldArmour;

    float h = F<float>(ped, off::kPedHealth);
    if (h < oldHealth) { h = oldHealth; F<float>(ped, off::kPedHealth) = h; }
    if (h < 1.f) F<float>(ped, off::kPedHealth) = TargetHealth(ped);

    // wipe CPedDamageResponse: m_fHealthLost, m_fArmourLost, m_bKilled, m_bInstantKill
    F<uint64_t>(resp, 0) = 0;
    F<uint16_t>(resp, 8) = 0;
}

// bool CEventVehicleDied::AffectsPed(CPed*)
static bool Hook_VehicleDiedAffectsPed(void* event, CPed* ped) {
    if (IsPlayer(ped)) return false;
    return o_VehicleDiedAffects(event, ped);
}

// void CPlayerPed::HandlePlayerBreath(bool, float)
static void Hook_HandlePlayerBreath(CPed* self, bool b, float f) {
    if (!IsPlayer(self)) { o_HandleBreath(self, b, f); return; }
    o_HandleBreath(self, false, f);
    RefillBreath(self);
}

// bool CPlayerPed::HandleSprintEnergy(bool, float)
static bool Hook_HandleSprintEnergy(CPed* self, bool b, float f) {
    if (!IsPlayer(self)) return o_HandleSprint(self, b, f);
    RefillSprint(self);
    bool r = o_HandleSprint(self, b, f);
    RefillSprint(self);
    return r | b;
}

// CTask* CTaskComplexDie::CreateFirstSubTask(CPed*)  -> no die task for the player
static void* Hook_DieCreateFirstSubTask(void* task, CPed* ped) {
    if (!IsPlayer(ped) || IsDyingOrDead(ped)) return o_DieCreateFirstSubTask(task, ped);
    RefillHealth(ped);
    RefillArmour(ped);
    return nullptr;
}

// bool CTaskSimpleDie::ProcessPed(CPed*)  -> finished immediately for the player
static bool Hook_DieProcessPed(void* task, CPed* ped) {
    if (!IsPlayer(ped) || IsDyingOrDead(ped)) return o_DieProcessPed(task, ped);
    RefillHealth(ped);
    RefillArmour(ped);
    return true;
}

// ---------------------------------------------------------------- wreck exit
// Builds and runs script command 0362: warp_char_from_car_to_coord <ped> x y z
static void RunWarpScript(int pedHandle, float x, float y, float z) {
    uint8_t* c = g_scriptCode;
    c[0] = 0x62; c[1] = 0x03;                         // opcode 0x0362
    c[2] = 1;  *reinterpret_cast<int32_t*>(c + 3)  = pedHandle;  // arg type 1 = int32
    c[7] = 6;  *reinterpret_cast<float*>(c + 8)    = x;          // arg type 6 = float
    c[12] = 6; *reinterpret_cast<float*>(c + 13)   = y;
    c[17] = 6; *reinterpret_cast<float*>(c + 18)   = z;
    for (size_t i = 0; i < sizeof(g_script); ++i) g_script[i] = 0;
    F<void*>(g_script, off::kScriptBaseIP) = g_scriptCode;
    F<void*>(g_script, off::kScriptCurIP)  = g_scriptCode;
    s_ProcessOneCommand(g_script);
}

static void FinishExit(CPed* p, const char* method) {
    F<uint8_t>(p, off::kEntityFlags) |= 0x81;          // collision + visible
    if (s_RemoveAndAdd) s_RemoveAndAdd(p);
    g_cooldown = 60;
    LOGI("Player in a wrecked vehicle: taken out (%s, try %d, %s)", method, g_wreckTries, "out");
}

static void TryExitWreck(CPed* p, void* veh) {
    float outX = 0.f, outY = 0.f, z = 0.f;

    // 1) preferred: script warp 6 units to the left of the vehicle
    if (s_ProcessOneCommand && s_GetPedRef) {
        int handle = s_GetPedRef(p);
        if (handle >= 1) {
            void* mat = F<void*>(veh, off::kPlaceableMatrix);
            float vx, vy, rx, ry;
            if (mat) {
                vx = F<float>(mat, off::kMatPosX); vy = F<float>(mat, off::kMatPosY); z = F<float>(mat, off::kMatPosZ);
                rx = F<float>(mat, off::kMatRightX); ry = F<float>(mat, off::kMatRightY);
            } else {
                vx = F<float>(veh, off::kPlaceablePos); vy = F<float>(veh, off::kPlaceablePos + 4); z = F<float>(veh, off::kPlaceablePos + 8);
                rx = 1.f; ry = 0.f;
            }
            outX = vx - rx * 6.f;
            outY = vy - ry * 6.f;
            if (s_FindGroundZ) {
                bool found = false;
                float gz = s_FindGroundZ(outX, outY, z + 3.f, &found, nullptr);
                if ((z - gz) < 4.f && found) z = gz + 1.f;
            }
            RunWarpScript(handle, outX, outY, z);
            if (!(F<void*>(p, off::kPedVehicle) && InVehicle(p))) { FinishExit(p, "warp"); return; }
        }
    }

    // 2) fallback: run a CTaskSimpleCarSetPedOut by hand
    if (!s_CarSetPedOutCtor || !s_CarSetPedOutProcess) {
        LOGI("Player in a wrecked vehicle: taken out (%s, try %d, %s)", "set-out", g_wreckTries, "still inside");
        return;
    }
    int door = 0;
    if (s_ComputeDoorToExit) {
        int d = s_ComputeDoorToExit(veh, p);
        door = ((unsigned)d > 20u) ? 0 : d;
    }
    alignas(16) char task[128] = {};
    s_CarSetPedOutCtor(task, veh, door, true);
    s_CarSetPedOutProcess(task, p);
    if (s_CarSetPedOutDtor) s_CarSetPedOutDtor(task);

    bool still = F<void*>(p, off::kPedVehicle) && InVehicle(p);
    if (still) {
        LOGI("Player in a wrecked vehicle: taken out (%s, try %d, %s)", "set-out", g_wreckTries, "still inside");
        return;
    }
    // out of the car: put the ped on the computed spot (if one was computed), then finish
    if (s_Teleport && outX != 0.f) s_Teleport(p, CVector{outX, outY, z}, 0);
    FinishExit(p, "set-out");
}

// ---------------------------------------------------------------- per-frame
static void ShowHelpOnce() {
    if (g_helpShown) return;
    g_helpShown = true;
    if (!s_SetHelpMessage) return;
    const char* msg = "Modo Deus ativo: vida, colete, folego e corrida infinitos.";
    size_t i = 0;
    for (; msg[i]; ++i) g_helpText[i] = (uint16_t)(uint8_t)msg[i];
    g_helpText[i] = 0;
    s_SetHelpMessage(g_helpKey, g_helpText, false, false, false, 0u);
}

static void Hook_GameProcess() {
    o_GameProcess();
    if (!s_FindPlayerPed) return;
    CPed* p = s_FindPlayerPed(-1);
    if (!p || IsDyingOrDead(p)) return;

    RefillHealth(p);
    RefillArmour(p);

    // a few frames after a wreck exit keep the ped solid/visible and re-add it to the world
    int cd = g_cooldown - 1;
    if (cd >= 0) {
        g_cooldown = cd;
        if (!F<void*>(p, off::kPedVehicle) || !InVehicle(p)) {
            F<uint8_t>(p, off::kEntityFlags) |= 0x81;
            if (cd == 0x37 && s_RemoveAndAdd) s_RemoveAndAdd(p);
        }
    }

    // wrecked-vehicle detection
    void* veh = F<void*>(p, off::kPedVehicle);
    bool wrecked = veh && InVehicle(p) && ((F<uint8_t>(veh, off::kEntityTypeStat) & 0xF8) == (STATUS_WRECKED << 3));
    if (wrecked) {
        if (veh != g_wreckVeh) {
            g_wreckVeh = veh; g_wreckTries = 0; g_wreckTimer = 1;
        } else {
            int t = g_wreckTimer++;
            // first try after 19 frames, then every 30 frames, max 3 tries
            if (t >= 19 && ((t - 19) % 30) == 0 && g_wreckTries <= 2) {
                ++g_wreckTries;
                TryExitWreck(p, veh);
            }
        }
    } else {
        g_wreckTimer = 0; g_wreckTries = 0; g_wreckVeh = nullptr;
    }

    RefillBreath(p);
    RefillSprint(p);
    ShowHelpOnce();
}

// ---------------------------------------------------------------- loader
static void* s_libHandle = nullptr;

static void* Sym(const char* name) { return g_aml->GetSym(s_libHandle, name); }

static bool HookSym(const char* name, void* repl, void** orig) {
    void* target = Sym(name);
    if (!target) { LOGE("Symbol not found: %s", name); return false; }
    if (!g_aml->Hook(target, repl, orig) || !*orig) {
        *orig = nullptr;
        LOGE("Hook failed: %s", name);
        return false;
    }
    return true;
}

extern "C" __attribute__((visibility("default"))) ModInfoDesc* __GetModInfo() { return &g_modInfo; }

extern "C" __attribute__((visibility("default"))) void OnModLoad() {
    void* aml = dlopen("libAML.so", RTLD_NOW);
    if (!aml) { g_aml = nullptr; return; }
    auto getInterface = reinterpret_cast<void* (*)(const char*)>(dlsym(aml, "GetInterface"));
    if (!getInterface) { g_aml = nullptr; return; }
    g_aml = static_cast<IAML*>(getInterface("AMLInterface"));
    if (!g_aml) return;

    s_libHandle = g_aml->GetLibHandle("libGTASA.so");
    uintptr_t base = g_aml->GetLib("libGTASA.so");
    if (!s_libHandle || !base) { LOGE("libGTASA.so not found"); return; }

    *(void**)&s_FindPlayerPed   = Sym("_Z13FindPlayerPedi");
    *(void**)&s_GetFatAndMuscle = Sym("_ZN6CStats23GetFatAndMuscleModifierE17eStatModAbilities");
    *(void**)&s_SetHelpMessage  = Sym("_ZN4CHud14SetHelpMessageEPKcPtbbbj");
    s_Players                   = Sym("_ZN6CWorld7PlayersE");
    if (!s_Players) s_Players = *reinterpret_cast<void**>(base + kPlayersGotOffset);

    if (!s_FindPlayerPed) { LOGE("FindPlayerPed missing, mod disabled"); return; }

    bool okDamage = HookSym("_ZN28CPedDamageResponseCalculator21ComputeDamageResponseEP4CPedR18CPedDamageResponseb",
                            (void*)Hook_ComputeDamage, (void**)&o_ComputeDamage);
    bool okVeh    = HookSym("_ZN17CEventVehicleDied10AffectsPedEP4CPed",
                            (void*)Hook_VehicleDiedAffectsPed, (void**)&o_VehicleDiedAffects);
    bool okBreath = HookSym("_ZN10CPlayerPed18HandlePlayerBreathEbf",
                            (void*)Hook_HandlePlayerBreath, (void**)&o_HandleBreath);
    bool okSprint = HookSym("_ZN10CPlayerPed18HandleSprintEnergyEbf",
                            (void*)Hook_HandleSprintEnergy, (void**)&o_HandleSprint);
    bool okDie1   = HookSym("_ZN15CTaskComplexDie18CreateFirstSubTaskEP4CPed",
                            (void*)Hook_DieCreateFirstSubTask, (void**)&o_DieCreateFirstSubTask);

    // helpers for the wrecked-vehicle exit (resolved, not hooked)
    *(void**)&s_CarSetPedOutCtor    = Sym("_ZN23CTaskSimpleCarSetPedOutC1EP8CVehicleib");
    *(void**)&s_CarSetPedOutProcess = Sym("_ZN23CTaskSimpleCarSetPedOut10ProcessPedEP4CPed");
    *(void**)&s_CarSetPedOutDtor    = Sym("_ZN23CTaskSimpleCarSetPedOutD1Ev");
    *(void**)&s_ComputeDoorToExit   = Sym("_ZN13CCarEnterExit23ComputeTargetDoorToExitERK8CVehicleRK4CPed");
    *(void**)&s_ProcessOneCommand   = Sym("_ZN14CRunningScript17ProcessOneCommandEv");
    *(void**)&s_GetPedRef           = Sym("_ZN6CPools9GetPedRefEP4CPed");
    *(void**)&s_Teleport            = Sym("_ZN4CPed8TeleportE7CVectorh");
    *(void**)&s_RemoveAndAdd        = Sym("_ZN9CPhysical12RemoveAndAddEv");
    *(void**)&s_FindGroundZ         = Sym("_ZN6CWorld21FindGroundZFor3DCoordEfffPbPP7CEntity");

    bool okDie2 = HookSym("_ZN14CTaskSimpleDie10ProcessPedEP4CPed",
                          (void*)Hook_DieProcessPed, (void**)&o_DieProcessPed);

    bool okTick = false;
    if (void* t = Sym("_ZN5CGame7ProcessEv")) {
        if (g_aml->Hook(t, (void*)Hook_GameProcess, (void**)&o_GameProcess) && o_GameProcess) okTick = true;
    }
    if (!okTick) { o_GameProcess = nullptr; LOGE("Game loop hook failed (per-frame refill disabled)"); }

    LOGI("Loaded. damage=%d vehicleDied=%d dieTasks=%d/%d breath=%d sprint=%d tick=%d stats=%d players=%d wreckExit=%d",
         okDamage, okVeh, okDie1, okDie2, okBreath, okSprint, okTick,
         s_GetFatAndMuscle != nullptr, s_Players != nullptr,
         (s_CarSetPedOutCtor != nullptr && s_CarSetPedOutProcess != nullptr));
}
