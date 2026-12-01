// Wind Breaks Debris: a PDPL plugin for Phantom Dust (PC, PDUWP.exe 1.3.25854.2).
// Twister, Whirlwind and Tornado break the debris in their path instead of being held back by it, and keep moving
// under a roof or ceiling.
//
// How the game does it (addresses are PDUWP.exe's, image base 0x140000000):
// - A shot's skill record is DAT_1404bdc50 + id * 0x90. Record +0x52 == 0 and +0x7a == 10 picks bullet behaviour 10
//   (table 0x1403fb240 + 10 * 0x18): init FUN_140268590, update FUN_140268940. Only three skills use it:
//   record 111 Twister, 112 Whirlwind, 311 Tornado (the record's first field is the name key: 111, 112, 314).
// - Each frame behaviour 10's update moves the shot, finds the ground under the new spot (FUN_140164330), then casts
//   straight up from the ground to the shot's height (+0x1c8) with FUN_140163680, the call at 0x140268bff. If that
//   cast hits anything, the shot goes back to last frame's spot (0x140268c08); if not, it sits on the ground there
//   (0x140268c22). So debris it runs into and a roof lower than the shot both hold it back the same way.
//
// 1. Debris. FUN_140163680's stage query has no collision tag (DAT_1404beca8), so what it hits never hears about it.
//    Ordinary shots (FUN_14026ca50) cast with FUN_1401633b0 instead: same arguments and result, but its query
//    (DAT_1404bec68) carries the pdStageColPtr_PlayerBullet tag, with the shot's +0x60 as the tag's value; that is the
//    hit debris reacts to. They only do it with flag 0x400 (+0x24), which FUN_14026e860 sets on the PC that decides
//    hits (always offline; the shot owner's PC online). Behaviour 10 shots get 0x400 the same way. So the call at
//    0x140268bff goes to a wrapper that calls FUN_1401633b0 for these skills with 0x400, and FUN_140163680 otherwise.
// 2. Roofs. The cast's hit normal comes back at [rbp-0x9] (y at [rbp-0x5]). Casting up from inside something solid
//    (debris, a wall) leaves through its top, a surface facing up; a roof or ceiling above the shot faces down at it.
//    So after the call (0x140268c04: test eax,eax / jz 0x140268c22 / mov eax,[rbx+0x140]) a hit whose normal points
//    down counts as no hit, and the shot moves on under it. Anything else holds it back as before.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>

#define TAG "[wind-breaks-debris] "

static const uint64_t kGhidraBase = 0x140000000ULL;
static const uint64_t kCallSite   = 0x140268bffULL; // FUN_140268940: CALL FUN_140163680 (the upward cast)
static const uint64_t kAfterCall  = 0x140268c04ULL; // test eax,eax / jz +0x1a / mov eax,[rbx+0x140]
static const uint64_t kBlocked    = 0x140268c0eULL; // after mov eax,[rbx+0x140]: hit, the shot goes back
static const uint64_t kFree       = 0x140268c22ULL; // no hit: the shot sits on the ground at its new spot
static const uint64_t kPlainCast  = 0x140163680ULL; // stage query without a tag: blocks, hits nothing
static const uint64_t kBulletCast = 0x1401633b0ULL; // stage query with the PlayerBullet tag: what ordinary shots use
static const uint64_t kSkillTable = 0x1404bdc50ULL; // pointer to the skill records (0x90 bytes each)

// The three skills (record ids). Checked against the record too: behaviour 10, as the game picks it.
static const int kSkills[] = { 111, 112, 311 }; // Twister, Whirlwind, Tornado

typedef int (*CastFn)(void* a1, void* hit, void* normal, void* from, void* to, void* a6, uint64_t tag, uint64_t players);

static CastFn g_plainCast;
static CastFn g_bulletCast;
static uint8_t* volatile* g_shotSlot; // the debris stub stores the shot (RBX at the call site) here
static volatile LONG g_logged;

static uint8_t* At(uint64_t ghidra)
{
    return (uint8_t*)GetModuleHandleW(NULL) + (ghidra - kGhidraBase);
}

static void Say(const char* text)
{
    printf(TAG "%s\n", text);
    fflush(stdout);
}

static int IsWindShot(const uint8_t* shot)
{
    int id = *(const int*)(shot + 0x14);
    int i;
    for (i = 0; i < (int)(sizeof(kSkills) / sizeof(kSkills[0])); ++i)
    {
        if (id != kSkills[i]) continue;
        const uint8_t* records = *(uint8_t* const*)At(kSkillTable);
        if (!records) return 0;
        const uint8_t* record = records + (size_t)id * 0x90;
        return *(const int16_t*)(record + 0x52) == 0 && *(const int16_t*)(record + 0x7a) == 10;
    }
    return 0;
}

static int WindCast(void* a1, void* hit, void* normal, void* from, void* to, void* a6, uint64_t tag, uint64_t players)
{
    uint8_t* shot = *g_shotSlot;
    if (shot && IsWindShot(shot) && (*(const uint32_t*)(shot + 0x24) & 0x400) != 0)
    {
        if (InterlockedExchange(&g_logged, 1) == 0)
            printf(TAG "first wind shot cast as a bullet (skill %d)\n", *(const int*)(shot + 0x14)), fflush(stdout);
        // As FUN_14026ca50 does for ordinary shots: the shot's +0x60 as the tag's value. Players stay 0, as the
        // original call had them, so shields and players are tested exactly as before.
        return g_bulletCast(a1, hit, normal, from, to, a6, *(const uint32_t*)(shot + 0x60), players);
    }
    return g_plainCast(a1, hit, normal, from, to, a6, tag, players);
}

// Memory within 2 GB of the game's code, for stubs a rel32 call or jump can reach.
static uint8_t* AllocNear(uint8_t* target)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uint64_t gran = si.dwAllocationGranularity;
    uint64_t start = ((uint64_t)target) & ~(gran - 1);
    uint64_t step;
    for (step = gran; step < 0x7ff00000ULL; step += gran)
    {
        uint64_t tries[2] = { start - step, start + step };
        int k;
        for (k = 0; k < 2; ++k)
        {
            MEMORY_BASIC_INFORMATION mbi;
            if (!VirtualQuery((void*)tries[k], &mbi, sizeof(mbi)) || mbi.State != MEM_FREE) continue;
            void* p = VirtualAlloc((void*)tries[k], 256, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (p) return (uint8_t*)p;
        }
    }
    return NULL;
}

static int Reaches(const uint8_t* from, const uint8_t* to)
{
    int64_t rel = (int64_t)(to - from);
    return rel >= INT32_MIN && rel <= INT32_MAX;
}

static int WriteCode(uint8_t* at, const uint8_t* bytes, size_t size)
{
    DWORD old;
    if (!VirtualProtect(at, size, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy(at, bytes, size);
    VirtualProtect(at, size, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, size);
    return 1;
}

// 1. Debris: the call at 0x140268bff goes to a stub that saves the shot (RBX) and jumps to WindCast.
static int InstallDebris(uint8_t* stub)
{
    uint8_t* site = At(kCallSite);
    if (site[0] != 0xE8 || *(int32_t*)(site + 1) != (int32_t)(kPlainCast - (kCallSite + 5))) return 0;

    // mov [rip+0x0e], rbx ; jmp [rip+0] ; dq WindCast ; dq slot
    static const uint8_t code[] = { 0x48, 0x89, 0x1D, 0x0E, 0x00, 0x00, 0x00, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
    memcpy(stub, code, sizeof(code));
    *(uint64_t*)(stub + 13) = (uint64_t)(uintptr_t)&WindCast;
    *(uint64_t*)(stub + 21) = 0;
    g_shotSlot = (uint8_t* volatile*)(stub + 21);
    g_plainCast = (CastFn)At(kPlainCast);
    g_bulletCast = (CastFn)At(kBulletCast);

    uint8_t call[5] = { 0xE8 };
    *(int32_t*)(call + 1) = (int32_t)(stub - (site + 5));
    return Reaches(site + 5, stub) && WriteCode(site, call, sizeof(call));
}

// 2. Roofs: the test after the call jumps to a stub that also counts a downward-facing hit as no hit.
static int InstallRoofs(uint8_t* stub)
{
    static const uint8_t original[] = { 0x85, 0xC0, 0x74, 0x1A, 0x8B, 0x83, 0x40, 0x01, 0x00, 0x00 };
    uint8_t* site = At(kAfterCall);
    if (memcmp(site, original, sizeof(original)) != 0) return 0;

    static const uint8_t code[] = {
        0x85, 0xC0,                         //  0 test eax,eax
        0x74, 0x1D,                         //  2 jz free (33)                    no hit
        0x0F, 0x57, 0xC9,                   //  4 xorps xmm1,xmm1
        0x0F, 0x2F, 0x4D, 0xFB,             //  7 comiss xmm1,[rbp-0x5]           0 against the hit normal's y
        0x77, 0x14,                         // 11 ja free (33)                    normal y below 0: a roof, no hit
        0x8B, 0x83, 0x40, 0x01, 0x00, 0x00, // 13 mov eax,[rbx+0x140]             as the game: held back
        0xFF, 0x25, 0x00, 0x00, 0x00, 0x00, // 19 jmp [rip+0] -> kBlocked (25)
        0, 0, 0, 0, 0, 0, 0, 0,             // 25
        0xFF, 0x25, 0x00, 0x00, 0x00, 0x00, // 33 free: jmp [rip+0] -> kFree (39)
        0, 0, 0, 0, 0, 0, 0, 0,             // 39
    };
    memcpy(stub, code, sizeof(code));
    *(uint64_t*)(stub + 25) = (uint64_t)(uintptr_t)At(kBlocked);
    *(uint64_t*)(stub + 39) = (uint64_t)(uintptr_t)At(kFree);

    uint8_t jump[10] = { 0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90, 0x90, 0x90 };
    *(int32_t*)(jump + 1) = (int32_t)(stub - (site + 5));
    return Reaches(site + 5, stub) && WriteCode(site, jump, sizeof(jump));
}

static void Install(void)
{
    uint8_t* stubs = AllocNear(At(kCallSite));
    if (!stubs)
    {
        Say("not installed: no memory near the game's code");
        return;
    }
    int debris = InstallDebris(stubs);
    int roofs = InstallRoofs(stubs + 64);
    FlushInstructionCache(GetCurrentProcess(), stubs, 256);
    Say(debris ? "debris: installed (Twister, Whirlwind and Tornado hit debris)"
               : "debris: not installed (the game's code isn't what this mod expects: another game version?)");
    Say(roofs ? "roofs: installed (Twister, Whirlwind and Tornado move under roofs)"
              : "roofs: not installed (the game's code isn't what this mod expects: another game version?)");
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved)
{
    (void)self;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) Install();
    return TRUE;
}
