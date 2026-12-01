// Wind Breaks Debris: a PDPL plugin for Phantom Dust (PC, PDUWP.exe 1.3.25854.2).
// Twister, Whirlwind and Tornado break the debris in their path instead of being held back by it.
//
// How the game does it (addresses are PDUWP.exe's, image base 0x140000000):
// - A shot's skill record is DAT_1404bdc50 + id * 0x90. Record +0x52 == 0 and +0x7a == 10 picks bullet behaviour 10
//   (table 0x1403fb240 + 10 * 0x18): init FUN_140268590, update FUN_140268940. Only three skills use it:
//   record 111 Twister, 112 Whirlwind, 311 Tornado (the record's first field is the name key: 111, 112, 314).
// - Behaviour 10's update moves the shot along the ground, then casts from last frame's position to the new one with
//   FUN_140163680 (the call at 0x140268bff). On a hit it puts the shot back where it was, so it sits behind the
//   obstacle until it runs out. FUN_140163680 uses a stage query with no collision tag (DAT_1404beca8), so the
//   object it hit never hears about it.
// - Ordinary shots (FUN_14026ca50) cast with FUN_1401633b0 instead: the same arguments and result, but its query
//   (DAT_1404bec68) carries the pdStageColPtr_PlayerBullet tag, with the shot's +0x60 as the tag's value. That is the
//   hit debris reacts to. They only use it when the shot has flag 0x400 (+0x24), which FUN_14026e860 sets on the PC
//   that decides hits (always offline; the shot owner's PC online). Behaviour 10 shots get 0x400 the same way.
//
// So this plugin points the call at 0x140268bff at a wrapper: for those three skills with flag 0x400 it calls
// FUN_1401633b0 as an ordinary shot would; for anything else it calls FUN_140163680 as before. A wall still stops
// the shot; debris gets hit like by any other attack, and once it breaks the shot carries on.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>

#define TAG "[wind-breaks-debris] "

static const uint64_t kGhidraBase = 0x140000000ULL;
static const uint64_t kCallSite   = 0x140268bffULL; // FUN_140268940: CALL FUN_140163680 (the movement cast)
static const uint64_t kPlainCast  = 0x140163680ULL; // stage query without a tag: blocks, hits nothing
static const uint64_t kBulletCast = 0x1401633b0ULL; // stage query with the PlayerBullet tag: what ordinary shots use
static const uint64_t kSkillTable = 0x1404bdc50ULL; // pointer to the skill records (0x90 bytes each)

// The three skills (record ids). Checked against the record too: behaviour 10, as the game picks it.
static const int kSkills[] = { 111, 112, 311 }; // Twister, Whirlwind, Tornado

typedef int (*CastFn)(void* a1, void* hit, void* normal, void* from, void* to, void* a6, uint64_t tag, uint64_t players);

static CastFn g_plainCast;
static CastFn g_bulletCast;
static uint8_t* volatile* g_shotSlot; // the stub stores the shot (RBX at the call site) here
static volatile LONG g_logged;

static uint8_t* At(uint64_t ghidra)
{
    return (uint8_t*)GetModuleHandleW(NULL) + (ghidra - kGhidraBase);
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
        {
            printf(TAG "first wind shot cast as a bullet (skill %d)\n", *(const int*)(shot + 0x14));
            fflush(stdout);
        }
        // As FUN_14026ca50 does for ordinary shots: the shot's +0x60 as the tag's value. Players stay 0, as the
        // original call had them, so shields and players are tested exactly as before.
        return g_bulletCast(a1, hit, normal, from, to, a6, *(const uint32_t*)(shot + 0x60), players);
    }
    return g_plainCast(a1, hit, normal, from, to, a6, tag, players);
}

// Memory within 2 GB of the game's code, for the stub a rel32 call can reach.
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
            void* p = VirtualAlloc((void*)tries[k], 64, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (p) return (uint8_t*)p;
        }
    }
    return NULL;
}

static void Install(void)
{
    uint8_t* site = At(kCallSite);
    int32_t expected = (int32_t)(kPlainCast - (kCallSite + 5));
    if (site[0] != 0xE8 || *(int32_t*)(site + 1) != expected)
    {
        printf(TAG "not installed: the game's code at 0x%llx isn't the expected call (another game version?)\n",
               (unsigned long long)kCallSite);
        fflush(stdout);
        return;
    }

    g_plainCast = (CastFn)At(kPlainCast);
    g_bulletCast = (CastFn)At(kBulletCast);

    // Stub: mov [rip+0x0e], rbx ; jmp [rip+0] ; dq WindCast ; dq slot
    uint8_t* stub = AllocNear(site);
    if (!stub)
    {
        printf(TAG "not installed: no memory near the game's code\n");
        fflush(stdout);
        return;
    }
    static const uint8_t code[] = { 0x48, 0x89, 0x1D, 0x0E, 0x00, 0x00, 0x00, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
    memcpy(stub, code, sizeof(code));
    *(uint64_t*)(stub + 13) = (uint64_t)(uintptr_t)&WindCast;
    *(uint64_t*)(stub + 21) = 0;
    g_shotSlot = (uint8_t* volatile*)(stub + 21);
    FlushInstructionCache(GetCurrentProcess(), stub, 64);

    int64_t rel = (int64_t)(stub - (site + 5));
    if (rel < INT32_MIN || rel > INT32_MAX)
    {
        printf(TAG "not installed: the stub is out of reach\n");
        fflush(stdout);
        return;
    }
    DWORD old;
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old))
    {
        printf(TAG "not installed: VirtualProtect error %lu\n", GetLastError());
        fflush(stdout);
        return;
    }
    *(int32_t*)(site + 1) = (int32_t)rel;
    VirtualProtect(site, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 5);

    printf(TAG "installed: Twister, Whirlwind and Tornado now hit debris\n");
    fflush(stdout);
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved)
{
    (void)self;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) Install();
    return TRUE;
}
