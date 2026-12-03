// Better Twisters: a PDPL plugin for Phantom Dust (PC, PDUWP.exe 1.3.25854.2), shipped with a skill pack
// (skills/better-twisters.sp4) that replaces Twister, Whirlwind and Tornado. The pack's versions break the debris in
// their path instead of being held back by it, and keep moving under a roof or ceiling.
//
// The skill pack can't carry that by itself: skill data says which bullet behaviour a skill uses, and what a behaviour
// does is the game's code. So the pack replaces the three skill records in place (same ids, a description saying
// "Breaks debris"), and this plugin changes behaviour 10 for a shot only while its skill has that description.
//
// How the game does it (addresses are PDUWP.exe's, image base 0x140000000):
// - A shot's skill record is DAT_1404bdc50 + id * 0x90. Record +0x52 == 0 and +0x7a == 10 picks bullet behaviour 10
//   (table 0x1403fb240 + 10 * 0x18): init FUN_140268590, update FUN_140268940. Only three skills use it:
//   record 111 Twister, 112 Whirlwind, 311 Tornado (in the file the record's first field is the name key: 111, 112,
//   314; in memory it's the text row, the key minus 1).
// - Each frame behaviour 10's update moves the shot, finds the ground under the new spot (FUN_140164330), then casts
//   straight up from the ground to the shot's height (+0x1c8) with FUN_140163680, the call at 0x140268bff. If that
//   cast hits anything, the shot goes back to last frame's spot (0x140268c08); if not, it sits on the ground there
//   (0x140268c22). So debris it runs into and a roof lower than the shot both hold it back the same way.
//
// The call at 0x140268bff goes to WindCast, which for the pack's skills:
// 1. Debris. FUN_140163680's stage query has no collision tag (DAT_1404beca8), so what it hits never hears about it.
//    Ordinary shots (FUN_14026ca50) cast with FUN_1401633b0 instead: same arguments and result, but its query
//    (DAT_1404bec68) carries the pdStageColPtr_PlayerBullet tag, with the shot's +0x60 as the tag's value; that is the
//    hit debris reacts to. They only do it with flag 0x400 (+0x24), which FUN_14026e860 sets on the PC that decides
//    hits (always offline; the shot owner's PC online). Behaviour 10 shots get 0x400 the same way. So WindCast calls
//    FUN_1401633b0 with 0x400, and FUN_140163680 without.
// 2. Roofs. The cast's hit normal comes back in its third argument ([rbp-0x9], y at [rbp-0x5]). Casting up from
//    inside something solid (debris, a wall) leaves through its top, a surface facing up; a roof or ceiling above the
//    shot faces down at it. So a hit whose normal points down counts as no hit, and the shot moves on under it.
//    Anything else holds it back as before.
// 3. Low debris. Pieces lower than the ground search's 7.5-unit step are stepped onto, never hit, so on the PC that
//    decides hits WindCast also casts along the shot's move, low and tagged, only to hit them (PathCast).
// Every other shot (and these skills without the pack) gets the game's own FUN_140163680 call.
#include <windows.h>
#include <appmodel.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <share.h>

#define TAG "[better-twisters] "

static const uint64_t kGhidraBase = 0x140000000ULL;
static const uint64_t kCallSite   = 0x140268bffULL; // FUN_140268940: CALL FUN_140163680 (the upward cast)
static const uint64_t kPlainCast  = 0x140163680ULL; // stage query without a tag: blocks, hits nothing
static const uint64_t kBulletCast = 0x1401633b0ULL; // stage query with the PlayerBullet tag: what ordinary shots use
static const uint64_t kSkillTable = 0x1404bdc50ULL; // pointer to the skill records (0x90 bytes each)
static const uint64_t kSkillData  = 0x1404c5240ULL; // the skill data (gsdata) block, where its text table is
static const char kMarker[] = "Breaks debris"; // in the pack's descriptions (pack/make_pack.py)

// The three skills (record ids). Checked against the record too: behaviour 10, as the game picks it.
static const int kSkills[] = { 111, 112, 311 }; // Twister, Whirlwind, Tornado

typedef int (*CastFn)(void* a1, void* hit, void* normal, void* from, void* to, void* a6, uint64_t tag, uint64_t players);

static CastFn g_plainCast;
static CastFn g_bulletCast;
static uint8_t* volatile* g_shotSlot; // the debris stub stores the shot (RBX at the call site) here

static uint8_t* At(uint64_t ghidra)
{
    return (uint8_t*)GetModuleHandleW(NULL) + (ghidra - kGhidraBase);
}

// PDPL doesn't keep plugins' console output, so the plugin writes its own log:
// LocalState\pdnetetter-twisters.log (the game's LocalState, found as pdnet finds it: USERPROFILE\AppData\Local// Packages\<package family>\LocalState), started anew at each game start.
static FILE* g_log;
static CRITICAL_SECTION g_logLock;

static void OpenLog(void)
{
    InitializeCriticalSection(&g_logLock);
    wchar_t family[256], profile[MAX_PATH], path[MAX_PATH * 2];
    UINT32 length = 256;
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    if (GetCurrentPackageFamilyName(&length, family) != ERROR_SUCCESS || !n || n >= MAX_PATH) return;
    swprintf_s(path, MAX_PATH * 2, L"%s\\AppData\\Local\\Packages\\%s\\LocalState\\pdnet\\better-twisters.log", profile, family);
    g_log = _wfsopen(path, L"w", _SH_DENYWR);
}

static void Log(const char* format, ...)
{
    if (!g_log) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    va_list args;
    va_start(args, format);
    EnterCriticalSection(&g_logLock);
    fprintf(g_log, "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    vfprintf(g_log, format, args);
    fputc('\n', g_log);
    fflush(g_log);
    LeaveCriticalSection(&g_logLock);
    va_end(args);
}

static void Say(const char* text)
{
    Log("%s", text);
}

// Whether the skill's description has kMarker in it: the mod's skill pack (skills/better-twisters.sp4) gives these
// three skills a new description with it, so the plugin changes them only while the pack's versions are in (a pack
// turned off in the Mods menu puts the game's own back, and they behave as the game's own again).
// The text is where SkillEditor's plugin writes it (src/text.c, save_skill_text): the skill data at 0x1404c5240,
// rows of { key, name, description } at +0x34018, the row count at +0x34008, a row's offsets counted from the row.
// The record's +0 is its row.
static int HasMarker(const uint8_t* record)
{
    int found = 0;
    __try
    {
        const uint8_t* data = At(kSkillData);
        uint32_t rows = *(const uint32_t*)(data + 0x34008);
        uint16_t row = *(const uint16_t*)record;
        if (row < rows)
        {
            const uint8_t* ptrs = data + 0x34018 + (size_t)row * 12;
            const char* desc = (const char*)ptrs + *(const uint32_t*)(ptrs + 8);
            size_t n = strnlen(desc, 512);
            size_t m = sizeof(kMarker) - 1;
            size_t i;
            for (i = 0; !found && i + m <= n; ++i) found = memcmp(desc + i, kMarker, m) == 0;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { found = 0; }
    return found;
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
        if (*(const int16_t*)(record + 0x52) != 0 || *(const int16_t*)(record + 0x7a) != 10) return 0;
        if (HasMarker(record)) return 1;
        static volatile LONG told;
        if (InterlockedExchange(&told, 1) == 0)
            Log("skill %d: no \"%s\" in its description - the pack's version isn't in, so it's left as the game's own",
                id, kMarker);
        return 0;
    }
    return 0;
}

// 3. Low debris ("trash"). Before the upward cast, behaviour 10 takes the highest floor-like surface from 7.5 units
//    above the shot to 7.5 below (FUN_140164330, untagged) as its ground, so a piece lower than that is stepped onto,
//    never hit, and the upward cast starts on top of it. Ordinary shots hit such pieces with the cast along their
//    path. So this adds some: tagged casts along this frame's move, at a few heights above the lower of last frame's
//    ground and this frame's (small props such as chairs, couches and boxes, category 2 type 1, have simple collision
//    shapes that may not reach the floor), lowest first, up to the first that hits. Only for what they tell what they
//    hit: the results are ignored, the shot moves as before.
//    - `from` (the upward cast's start) is this frame's ground + 1 at the new spot.
//    - Last frame's spot is +0x140; its y is last frame's ground + 1 + the shot's height (+0x1c8), as FUN_140268940
//      leaves it (+0x144 += height after copying +0x100).
// Heights above the ground for those casts. The twister is tall (its height, +0x1c8, grows from about 48 to 98), and
// props such as couches stand well off the floor (a 0.3.4 test log: an upward hit 12 units above the ground), so they
// go up its height. All of them run: a breakable counts hits from one query shape once per frame (FUN_1401fd6e0 skips
// a second hit from the same shape), so a prop that several of them cross still takes one hit.
static const float kPathHeights[] = { 0.5f, 4.0f, 10.0f, 18.0f, 28.0f, 40.0f };

// Lines in the log for testing, each kind with its own budget so one kind can't crowd out the others.
enum { kPathHit, kUpHit, kRoofHit, kFirst, kKinds };
static volatile LONG g_logBudget[kKinds] = { 150, 60, 5, 1 };
static void Note(int kind, const char* what, const uint8_t* shot, const float* at, float ny, float y)
{
    if (InterlockedDecrement(&g_logBudget[kind]) < 0) return;
    Log("%s: skill %d, at %.1f %.1f %.1f (cast at %.1f), normal y %.2f, shot height %.1f, flags %x", what,
        *(const int*)(shot + 0x14), at[0], at[1], at[2], y, ny, *(const float*)(shot + 0x1c8),
        *(const uint32_t*)(shot + 0x24));
}

static void PathCast(void* a1, const uint8_t* shot, const float* from, void* a6)
{
    const float* last = (const float*)(shot + 0x140);
    float height = *(const float*)(shot + 0x1c8);
    float lastGround = last[1] - height;
    float ground = (from[1] < lastGround ? from[1] : lastGround) - 1.0f;
    float dx = from[0] - last[0], dz = from[2] - last[2];
    float dy = from[1] - lastGround;
    // Nothing to do without a move; and not across a jump (a new shot, or put back somewhere else).
    if (dx * dx + dz * dz < 1e-6f || dx * dx + dz * dz > 50.0f * 50.0f || dy * dy > 50.0f * 50.0f) return;
    int i;
    for (i = 0; i < (int)(sizeof(kPathHeights) / sizeof(kPathHeights[0])); ++i)
    {
        if (i > 0 && kPathHeights[i] > height) break; // not above the twister itself
        float y = ground + kPathHeights[i];
        float start[4] = { last[0], y, last[2], 0.0f };
        float end[4] = { from[0], y, from[2], 0.0f };
        float hit[4] = { 0 }, normal[4] = { 0 };
        if (g_bulletCast(a1, hit, normal, start, end, a6, *(const uint32_t*)(shot + 0x60), 0))
            Note(kPathHit, "path hit", shot, hit, normal[1], kPathHeights[i]);
    }
}

static int WindCast(void* a1, void* hit, void* normal, void* from, void* to, void* a6, uint64_t tag, uint64_t players)
{
    uint8_t* shot = *g_shotSlot;
    if (!shot || !IsWindShot(shot)) return g_plainCast(a1, hit, normal, from, to, a6, tag, players);

    Note(kFirst, "first Better Twisters shot", shot, (const float*)from, 0.0f, 0.0f);
    int result;
    // 1. Debris: as FUN_14026ca50 does for ordinary shots, on the PC that decides hits (0x400): the tagged query, the
    //    shot's +0x60 as the tag's value. Players stay 0, as the original call had them.
    if ((*(const uint32_t*)(shot + 0x24) & 0x400) != 0)
    {
        PathCast(a1, shot, (const float*)from, a6);
        result = g_bulletCast(a1, hit, normal, from, to, a6, *(const uint32_t*)(shot + 0x60), players);
    }
    else
        result = g_plainCast(a1, hit, normal, from, to, a6, tag, players);
    if (result)
    {
        float ny = ((const float*)normal)[1];
        Note(ny < 0.0f ? kRoofHit : kUpHit, ny < 0.0f ? "upward cast hit a roof" : "upward cast hit", shot,
             (const float*)hit, ny, 0.0f);
    }
    // 2. Roofs: the hit normal is the third argument (lea r8,[rbp-9] at 0x140268bb9), y at +4. Facing down: a roof
    //    above the shot, counted as no hit.
    if (result && ((const float*)normal)[1] < 0.0f) result = 0;
    return result;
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

// The call at 0x140268bff goes to a stub that saves the shot (RBX) and jumps to WindCast.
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

static void Install(void)
{
    uint8_t* stubs = AllocNear(At(kCallSite));
    if (!stubs)
    {
        Say("not installed: no memory near the game's code");
        return;
    }
    int ok = InstallDebris(stubs);
    FlushInstructionCache(GetCurrentProcess(), stubs, 256);
    Say(ok ? "installed: the pack's Twister, Whirlwind and Tornado break debris and move under roofs"
           : "not installed (the game's code isn't what this mod expects: another game version?)");
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved)
{
    (void)self;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
    {
        OpenLog();
        Install();
    }
    return TRUE;
}
