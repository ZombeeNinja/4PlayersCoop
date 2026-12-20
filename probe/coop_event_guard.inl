// Included by the generated GTA VI profile, inside shvi's private namespace.
// Two crash reports (2026-12-18) end in the same place: the ped event loop hands an event to its
// response handler, and the event has already been destroyed (its memory holds the base class, or
// junk), so the next virtual call jumps nowhere. The game's own list drops destroyed events by
// itself and the loop looks the event up again afterwards, so skipping that one response is safe.
namespace coop_event_guard {

constexpr std::uintptr_t kRespondRva = 0x026B0510;   // (ped intelligence, event, bool): response to an event
constexpr std::uintptr_t kProcessRva = 0x00A76730;   // (ped intelligence): the per-ped event loop
constexpr std::uintptr_t kTextEnd = 0x05F40000;      // .text ends / .rdata starts
constexpr std::uintptr_t kRdataEnd = 0x067E2000;

std::uintptr_t imageBase = 0;
std::uintptr_t (*originalRespond)(std::uintptr_t, std::uintptr_t, std::uint8_t) = nullptr;
std::uintptr_t (*originalProcess)(std::uintptr_t) = nullptr;
std::atomic<int> processing{0};      // event loops running now, on any worker thread
std::atomic<bool> ticking{false};    // a plugin tick is running
thread_local bool t_ticking = false;
std::atomic<std::uint64_t> skipped{0}, caught{0}, overlaps{0};

// Three more places where the game crashed by itself (2026-12-18), each on something that had just gone.
constexpr std::uintptr_t kGunHandlingRva = 0x00327520;  // (gun handling data, ped): per-ped gun update
constexpr std::uintptr_t kHeldGunRva = 0x04DB7B80;      // (entity id) -> held gun*, its data at +0x20
constexpr std::uintptr_t kEnterStateRva = 0x00558E40;   // (owner, state): starts a ped's new state
constexpr std::uintptr_t kClearStateRva = 0x00558E80;   // (owner): what the game calls when there is no state
constexpr std::uintptr_t kDropHitsRva = 0x05ED1A50;     // (hit table, index): forgets one attacker's hits
void (*originalGunHandling)(std::uintptr_t, std::uintptr_t) = nullptr;
std::uintptr_t (*originalEnterState)(std::uintptr_t, std::uintptr_t) = nullptr;
void* originalDropHits = nullptr;
std::atomic<std::uint64_t> noGun{0}, noState{0};
alignas(8) volatile long emptyTable = 0;
long emptyTableSeen = 0;
bool lockKnown = false, markersKnown = false, friendlyKnown = false, stylesKnown = false, laddersKnown = false, removeKnown = false;

bool Code(std::uintptr_t p) { return p >= imageBase + 0x1000 && p < imageBase + kTextEnd; }

// No C++ objects in these frames (__try).
bool EventAlive(std::uintptr_t event) {
    __try {
        const auto table = *reinterpret_cast<const std::uintptr_t*>(event);
        if (table < imageBase + kTextEnd || table >= imageBase + kRdataEnd) return false;
        for (const std::size_t slot : {0x0u, 0x8u, 0x18u, 0xB8u, 0x1A0u})
            if (!Code(*reinterpret_cast<const std::uintptr_t*>(table + slot))) return false;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Only the virtual calls on the event itself: no game lock is held at these instructions.
int OnlyDeadEvent(const EXCEPTION_POINTERS* info) {
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    switch (reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress) - imageBase) {
    case 0x026B0520: case 0x026B0553: case 0x026B0594: case 0x026B059A:
    case 0x012F517A: case 0x012F518C: case 0x012F51C2: case 0x012F51C5: case 0x012F51C8:
        return EXCEPTION_EXECUTE_HANDLER;
    default:
        return EXCEPTION_CONTINUE_SEARCH;
    }
}

bool SehRespond(std::uintptr_t ped, std::uintptr_t event, std::uint8_t flag, std::uintptr_t* result) {
    __try {
        *result = originalRespond(ped, event, flag);
        return true;
    } __except (OnlyDeadEvent(GetExceptionInformation())) {
        return false;
    }
}

void Report(const char* what, std::uintptr_t ped, std::uint64_t count) {
    if (count <= 5 || count % 100 == 0)
        SHVI_LOG("coop event guard: %s (ped data %llX, %llu so far, %llu tick overlaps)", what,
                 static_cast<unsigned long long>(ped), static_cast<unsigned long long>(count),
                 static_cast<unsigned long long>(overlaps.load(std::memory_order_relaxed)));
}

std::uintptr_t Respond(std::uintptr_t ped, std::uintptr_t event, std::uint8_t flag) {
    if (!EventAlive(event)) {
        Report("skipped a destroyed event", ped, skipped.fetch_add(1, std::memory_order_relaxed) + 1);
        return 0;
    }
    std::uintptr_t result = 0;
    if (!SehRespond(ped, event, flag, &result))
        Report("an event was destroyed while being handled", ped, caught.fetch_add(1, std::memory_order_relaxed) + 1);
    return result;
}

// The held gun had no data yet (or any more): nothing to update this frame.
void GunHandling(std::uintptr_t data, std::uintptr_t ped) {
    const std::uintptr_t entity = ped & ~std::uintptr_t{15};
    if (entity) {
        const auto held = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(imageBase + kHeldGunRva)(
            *reinterpret_cast<const std::uint32_t*>(entity + 0x9C));
        if (held && !*reinterpret_cast<const std::uintptr_t*>(held + 0x20)) {
            Report("skipped a gun without data", entity, noGun.fetch_add(1, std::memory_order_relaxed) + 1);
            return;
        }
    }
    originalGunHandling(data, ped);
}

// Setting the new state up cancelled it. The game's own callers clear the owner when there is none.
std::uintptr_t EnterState(std::uintptr_t owner, std::uintptr_t state) {
    if (state) return originalEnterState(owner, state);
    Report("skipped a cancelled state", owner, noState.fetch_add(1, std::memory_order_relaxed) + 1);
    return reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(imageBase + kClearStateRva)(owner);
}

// Handling a hit emptied the table being walked. The only caller keeps its place in ebx and compares it
// with the table's new size next, so for an empty table ebx = 0 ends that loop the ordinary way.
void* MakeDropHits(void* original) {
    std::uint8_t code[]{0x48, 0x83, 0x79, 0x08, 0x00,                   // cmp qword ptr [rcx+8], 0
                        0x74, 0x0E,                                     // je empty
                        0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, // jmp original
                        0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,             // empty: mov rax, &emptyTable
                        0xF0, 0xFF, 0x00,                               // lock inc dword ptr [rax]
                        0x31, 0xDB,                                     // xor ebx, ebx
                        0xC3};                                          // ret
    const auto counter = reinterpret_cast<std::uintptr_t>(&emptyTable);
    std::memcpy(code + 13, &original, 8);
    std::memcpy(code + 23, &counter, 8);
    void* page = VirtualAlloc(nullptr, sizeof(code), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!page) return nullptr;
    std::memcpy(page, code, sizeof(code));
    DWORD old = 0;
    if (!VirtualProtect(page, sizeof(code), PAGE_EXECUTE_READ, &old)) return nullptr;
    FlushInstructionCache(GetCurrentProcess(), page, sizeof(code));
    return page;
}

void BindExtra(std::uintptr_t base) {
    constexpr std::uint8_t gun[]{0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x41, 0x10};
    constexpr std::uint8_t state[]{0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xD6, 0x48, 0x89, 0xCF, 0xE8, 0x2F};
    constexpr std::uint8_t hits[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                                  0x48, 0x83, 0xEC, 0x38, 0x89, 0xD3, 0x83, 0xE2};
    constexpr std::uint8_t held[]{0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15};
    const auto is = [&](std::uintptr_t rva, const auto& bytes) {
        return std::memcmp(reinterpret_cast<const void*>(base + rva), bytes, sizeof(bytes)) == 0;
    };
    constexpr std::uint8_t take[]{0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x69, 0x1C};
    constexpr std::uint8_t give[]{0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75, 0x2A, 0x49, 0xB8};
    constexpr std::uint8_t make[]{0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x4C, 0x89, 0xC3, 0x48, 0x89, 0xD7};
    constexpr std::uint8_t find[]{0x56, 0x48, 0x83, 0xEC, 0x20, 0x89, 0xCE, 0xE8};
    constexpr std::uint8_t friendly[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                                      0x48, 0x83, 0xEC, 0x38, 0x80, 0xBC, 0x24, 0xA8};
    constexpr std::uint8_t pedOf[]{0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB, 0x48, 0x85, 0xC0};
    lockKnown = is(0x00004B40, take) && is(0x04D9DAB0, give);
    friendlyKnown = lockKnown && is(0x04FE0120, friendly) && is(0x0526E340, pedOf);
    markersKnown = lockKnown && is(0x029E9930, make) && is(0x015446D0, find);
    constexpr std::uint8_t style[]{0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x8A, 0x81, 0x4B, 0x01, 0x00, 0x00, 0x89, 0xD6, 0x48, 0x89, 0xCF};
    constexpr std::uint8_t ladder[]{0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x80, 0x01, 0x00, 0x00, 0xC5, 0xF8, 0x29};
    constexpr std::uint8_t blank[]{0xC5, 0xFB, 0x10, 0x05, 0x88, 0xA4, 0x4D, 0x05, 0x48, 0x89, 0xC8};
    stylesKnown = markersKnown && is(0x00C1BB10, style);
    constexpr std::uint8_t drop[]{0x56, 0x48, 0x83, 0xEC, 0x20, 0x85, 0xD2, 0x74};
    removeKnown = markersKnown && is(0x001F13D0, drop);
    laddersKnown = lockKnown && is(0x02BF6FA0, ladder) && is(0x00C8C270, blank);
    SHVI_LOG("coop event guard: marker styles %s, ladder search %s", stylesKnown ? "available" : "unavailable",
             laddersKnown ? "available" : "unavailable");
    SHVI_LOG("coop event guard: script lock %s, map markers %s, friendly check %s", lockKnown ? "watched" : "unknown",
             markersKnown ? "available" : "unavailable", friendlyKnown ? "available" : "unavailable");
    int on = 0;
    const auto hook = [&](std::uintptr_t rva, void* detour, void** original) {
        void* const target = reinterpret_cast<void*>(base + rva);
        if (detour && MH_CreateHook(target, detour, original) == MH_OK && MH_EnableHook(target) == MH_OK) ++on;
    };
    if (is(kGunHandlingRva, gun) && is(kHeldGunRva, held))
        hook(kGunHandlingRva, reinterpret_cast<void*>(&GunHandling), reinterpret_cast<void**>(&originalGunHandling));
    if (is(kEnterStateRva, state))
        hook(kEnterStateRva, reinterpret_cast<void*>(&EnterState), reinterpret_cast<void**>(&originalEnterState));
    if (is(kDropHitsRva, hits)) {
        // The detour needs the trampoline's address inside it, which only exists once the hook is made:
        // go through a page whose jump is filled in afterwards, before the hook is switched on.
        void* const target = reinterpret_cast<void*>(base + kDropHitsRva);
        void* const page = MakeDropHits(nullptr);
        if (page && MH_CreateHook(target, page, &originalDropHits) == MH_OK) {
            DWORD old = 0;
            if (VirtualProtect(page, 64, PAGE_READWRITE, &old)) {
                std::memcpy(static_cast<std::uint8_t*>(page) + 13, &originalDropHits, 8);
                if (VirtualProtect(page, 64, PAGE_EXECUTE_READ, &old)) {
                    FlushInstructionCache(GetCurrentProcess(), page, 64);
                    if (MH_EnableHook(target) == MH_OK) ++on;
                }
            }
        }
    }
    SHVI_LOG("coop event guard: %d of 3 extra guards on", on);
}

// Keeps the mod's task commands and the event loop apart when they land on two threads at once.
// Every wait is short and bounded, so a thread that holds a game lock can never deadlock here.
template <class Busy>
void WaitBriefly(Busy busy, std::uint64_t limitUs) {
    if (!busy()) return;
    overlaps.fetch_add(1, std::memory_order_relaxed);
    const std::uint64_t until = NowUs() + limitUs;
    while (busy() && NowUs() < until) YieldProcessor();
}

std::uintptr_t Process(std::uintptr_t ped) {
    if (!t_ticking) WaitBriefly([] { return ticking.load(std::memory_order_acquire); }, 2000);
    processing.fetch_add(1, std::memory_order_acq_rel);
    const auto result = originalProcess(ped);
    processing.fetch_sub(1, std::memory_order_acq_rel);
    return result;
}

// Every native takes one game-wide script lock, and a native that faults never gives it back: the host
// survives the fault, but the game's next script waits forever (frozen picture, watchdog crash 30 s later).
// After each mod tick, give back whatever this thread still holds beyond what it held before.
constexpr std::uintptr_t kTakeLockRva = 0x00004B40;
constexpr std::uintptr_t kGiveLockRva = 0x04D9DAB0;
constexpr std::uintptr_t kScriptLockRva = 0x0AAD44E0;   // +0x10: how many times its owner has taken it

void TakeLock() { reinterpret_cast<void (*)(std::uintptr_t)>(imageBase + kTakeLockRva)(imageBase + kScriptLockRva); }
void GiveLock() { reinterpret_cast<void (*)(std::uintptr_t)>(imageBase + kGiveLockRva)(imageBase + kScriptLockRva); }

int LockDepth() {
    if (!lockKnown) return 0;
    TakeLock();
    const int depth = *reinterpret_cast<const volatile std::int32_t*>(imageBase + kScriptLockRva + 0x10) - 1;
    GiveLock();
    return depth;
}

// A map marker that belongs to no script. This is BLIP_ADD_FOR_COORDS up to the point where the marker
// exists, without the last step that signs it over to the running script (null for many of them).
constexpr std::uintptr_t kMakeMarkerRva = 0x029E9930;   // (resource*, style*, position*): marker id at +0x10
constexpr std::uintptr_t kFindMarkerRva = 0x015446D0;   // (id) -> marker or null
constexpr std::uintptr_t kMarkersPointer = 0x0999ABD0;

std::int32_t MapMarker(std::int32_t id, std::uint32_t style, float x, float y, float z) {
    if (!lockKnown || !markersKnown || !*reinterpret_cast<const std::uintptr_t*>(imageBase + kMarkersPointer)) return 0;
    const int before = LockDepth();
    std::int32_t live = 0;
    __try {
        TakeLock();
        if (id && reinterpret_cast<std::uintptr_t (*)(std::int32_t)>(imageBase + kFindMarkerRva)(id)) {
            live = id;
        } else {
            alignas(32) std::uint8_t resource[0x80]{};   // never destroyed: its count is what keeps the marker
            alignas(16) float at[4]{x, y, z, 0.0f};
            reinterpret_cast<void* (*)(void*, const std::uint32_t*, const float*)>(imageBase + kMakeMarkerRva)(resource, &style, at);
            std::memcpy(&live, resource + 0x10, sizeof(live));
        }
        GiveLock();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        live = 0;
        for (int held = LockDepth(); held > before; --held) GiveLock();
        SHVI_LOG("coop event guard: making a map marker faulted");
    }
    return live;
}

// Takes a marker made above off the map for good, the way the game drops its own: give back the use that was
// counted when it was made, then remove it. (A size of nothing did not hide it.)
std::int32_t MapRemove(std::int32_t id) {
    if (!removeKnown || !id) return 0;
    const int before = LockDepth();
    std::int32_t gone = 0;
    __try {
        TakeLock();
        const auto markers = *reinterpret_cast<const std::uintptr_t*>(imageBase + kMarkersPointer);
        const auto marker = markers ? reinterpret_cast<std::uintptr_t (*)(std::int32_t)>(imageBase + kFindMarkerRva)(id) : 0;
        if (marker) {
            _InterlockedExchangeAdd8(reinterpret_cast<char*>(marker + 0x149), -1);
            reinterpret_cast<void (*)(std::uintptr_t, std::int32_t)>(imageBase + 0x001F13D0)(markers, id);
        }
        gone = 1;
        GiveLock();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        gone = 0;
        removeKnown = false;
        for (int held = LockDepth(); held > before; --held) GiveLock();
        SHVI_LOG("coop event guard: removing a map marker faulted, not used again");
    }
    return gone;
}

// The check the game's own lock-on makes before it lets the player aim at somebody. 1 friendly, 0 not, -1 unknown.
constexpr std::uintptr_t kIsFriendlyRva = 0x04FE0120;   // (ped*, ped*, bool, bool, bool, bool use last answer)
constexpr std::uintptr_t kPedOfRefRva = 0x0526E340;     // (entity ref*) -> ped*, or null for anything else

std::int32_t IsFriendly(std::uint64_t lo, std::uint64_t hi, std::uint64_t otherLo, std::uint64_t otherHi) {
    if (!friendlyKnown) return -1;
    const int before = LockDepth();
    std::int32_t answer = -1;
    __try {
        alignas(16) std::uint64_t a[2]{lo, hi};
        alignas(16) std::uint64_t b[2]{otherLo, otherHi};
        const auto pedOf = reinterpret_cast<std::uintptr_t (*)(const std::uint64_t*)>(imageBase + kPedOfRefRva);
        TakeLock();
        const std::uintptr_t one = pedOf(a), two = one ? pedOf(b) : 0;
        if (one && two)
            answer = reinterpret_cast<bool (*)(std::uintptr_t, std::uintptr_t, bool, bool, bool, bool)>(imageBase + kIsFriendlyRva)(
                one, two, true, true, true, false) ? 1 : 0;
        GiveLock();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        answer = -1;
        friendlyKnown = false;
        for (int held = LockDepth(); held > before; --held) GiveLock();
        SHVI_LOG("coop event guard: the friendly check faulted, off for this session");
    }
    return answer;
}

// A mod tick that never ends freezes the game and leaves nothing in the log. After five seconds write down
// where its thread is stuck, so the cause can be read instead of guessed. Nothing is allocated or logged
// while the thread is stopped: it may be holding the very lock that would need.
std::atomic<std::uint64_t> tickStartMs{0};
std::atomic<unsigned long> tickThread{0};
std::uint64_t stuckStack[1024];

std::size_t CopyStack(std::uintptr_t from) {
    __try {
        std::memcpy(stuckStack, reinterpret_cast<const void*>(from), sizeof(stuckStack));
        return std::size(stuckStack);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

DWORD WINAPI WatchTicks(void*) {
    for (int reports = 0; reports < 3;) {
        Sleep(1000);
        const std::uint64_t started = tickStartMs.load(std::memory_order_acquire);
        if (!started || GetTickCount64() - started < 5000) continue;
        const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, tickThread.load());
        if (!thread) continue;
        alignas(16) CONTEXT at{};
        at.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
        std::size_t words = 0;
        if (SuspendThread(thread) != static_cast<DWORD>(-1)) {
            if (GetThreadContext(thread, &at)) words = CopyStack(at.Rsp);
            ResumeThread(thread);
        }
        CloseHandle(thread);
        if (tickStartMs.load(std::memory_order_acquire) != started) continue;   // it moved on after all
        ++reports;
        SHVI_LOG("coop event guard: a mod tick has been stuck for %llu ms at %llX (game base %llX)",
                 static_cast<unsigned long long>(GetTickCount64() - started), static_cast<unsigned long long>(at.Rip),
                 static_cast<unsigned long long>(imageBase));
        int lines = 0;
        for (std::size_t i = 0; i < words && lines < 40; ++i) {
            const std::uint64_t v = stuckStack[i];
            if (Code(v)) {
                SHVI_LOG("coop event guard:   game+%llX", static_cast<unsigned long long>(v - imageBase));
                ++lines;
                continue;
            }
            MEMORY_BASIC_INFORMATION info{};
            if (v < 0x10000 || !VirtualQuery(reinterpret_cast<const void*>(v), &info, sizeof(info)) ||
                info.Type != MEM_IMAGE || !(info.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) continue;
            char path[MAX_PATH]{};
            GetModuleFileNameA(static_cast<HMODULE>(info.AllocationBase), path, MAX_PATH);
            const char* name = std::strrchr(path, '\\');
            SHVI_LOG("coop event guard:   %s+%llX", name ? name + 1 : path,
                     static_cast<unsigned long long>(v - reinterpret_cast<std::uintptr_t>(info.AllocationBase)));
            ++lines;
        }
        while (tickStartMs.load(std::memory_order_acquire) == started) Sleep(1000);   // one report per freeze
    }
    return 0;
}

// The game's table of marker looks: sorted by name hash, 40 bytes each. An unknown one is not refused when
// a marker is made, the marker just stays invisible; so ask first.
constexpr std::uintptr_t kStylesPointer = 0x0999AA00, kStylesCount = 0x0999AA08;
constexpr std::uintptr_t kAddStyleRva = 0x00C1BB10;     // (marker, style hash): laid over what it looks like

// op 0: does this look exist (-1: the table is not there yet)? op 1: lay it over marker id.
std::int32_t MapStyle(std::int32_t op, std::int32_t id, std::uint32_t style) {
    if (!stylesKnown) return 0;
    const int before = LockDepth();
    std::int32_t result = 0;
    __try {
        TakeLock();
        const auto* table = *reinterpret_cast<const std::uint8_t* const*>(imageBase + kStylesPointer);
        const std::uint32_t count = *reinterpret_cast<const std::uint16_t*>(imageBase + kStylesCount);
        const auto hash = [&](std::uint32_t i) { return *reinterpret_cast<const std::uint32_t*>(table + i * 40u); };
        if (!table || !count) {
            result = -1;
        } else {
            for (std::uint32_t i = 0; i < count && !result; ++i) result = hash(i) == style;
            if (op == 1 && result) {
                const auto marker = reinterpret_cast<std::uintptr_t (*)(std::int32_t)>(imageBase + kFindMarkerRva)(id);
                if (marker) reinterpret_cast<void (*)(std::uintptr_t, std::uint32_t)>(imageBase + kAddStyleRva)(marker, style);
                else result = 0;
            }
            static bool listed = false;
            if (!std::exchange(listed, true)) {
                SHVI_LOG("coop event guard: the game has %u marker looks", count);
                for (std::uint32_t i = 0; i + 8 <= count && i < 960; i += 8)
                    SHVI_LOG("coop event guard:   %08X %08X %08X %08X %08X %08X %08X %08X", hash(i), hash(i + 1), hash(i + 2),
                             hash(i + 3), hash(i + 4), hash(i + 5), hash(i + 6), hash(i + 7));
            }
        }
        GiveLock();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result = 0;
        stylesKnown = false;
        for (int held = LockDepth(); held > before; --held) GiveLock();
        SHVI_LOG("coop event guard: marker styles faulted, not used again");
    }
    return result;
}

// Is there a ladder within radius of this point? The same search TASK_CLIMB_LADDER starts with (there within
// 10 m), so the order is only given when somebody stands at one.
std::int32_t LadderNear(float x, float y, float z, float radius) {
    if (!laddersKnown) return 0;
    const int before = LockDepth();
    std::int32_t found = 0;
    __try {
        TakeLock();
        alignas(32) std::uint8_t out[0x200]{};
        alignas(16) float at[4]{x, y, z, 0.0f};
        reinterpret_cast<void* (*)(void*)>(imageBase + 0x00C8C270)(out);
        *reinterpret_cast<std::uint64_t*>(out) = 0xFFFFFFFF0001FFFFull;
        *reinterpret_cast<std::uint32_t*>(out + 8) = 0;
        reinterpret_cast<void (*)(const float*, float, void*, void*)>(imageBase + 0x02BF6FA0)(at, radius, out, nullptr);
        found = *reinterpret_cast<const std::int32_t*>(out + 4) >= 0;
        GiveLock();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        found = 0;
        laddersKnown = false;
        for (int held = LockDepth(); held > before; --held) GiveLock();
        SHVI_LOG("coop event guard: the ladder search faulted, not used again");
    }
    return found;
}

template <class Table>
void BindMarkers(Table& table) {
    table.template Bind<std::int32_t(std::int32_t, std::int32_t, std::uint32_t)>(shvi_engine_hash("VI_COOP_MAP_STYLE"), &MapStyle);
    table.template Bind<std::int32_t(float, float, float, float)>(shvi_engine_hash("VI_COOP_LADDER_NEAR"), &LadderNear);
    table.template Bind<std::int32_t(std::int32_t)>(shvi_engine_hash("VI_COOP_MAP_REMOVE"), &MapRemove);
    table.template Bind<std::int32_t(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t)>(
        shvi_engine_hash("VI_COOP_IS_FRIENDLY"), &IsFriendly);
    if (imageBase)
        if (const HANDLE watcher = CreateThread(nullptr, 0, &WatchTicks, nullptr, 0, nullptr)) CloseHandle(watcher);
    table.template Bind<std::int32_t(std::int32_t, std::uint32_t, float, float, float)>(shvi_engine_hash("VI_COOP_MAP_MARKER"),
                                                                                        &MapMarker);
}

struct TickScope {
    int lockDepth = 0;

    TickScope() {
        if (const long n = emptyTable; n != emptyTableSeen) {
            emptyTableSeen = n;
            Report("a hit table was emptied while in use", 0, static_cast<std::uint64_t>(n));
        }
        t_ticking = true;
        tickThread.store(GetCurrentThreadId());
        tickStartMs.store(GetTickCount64(), std::memory_order_release);
        ticking.store(true, std::memory_order_release);
        if (imageBase) WaitBriefly([] { return processing.load(std::memory_order_acquire) > 0; }, 500);
        lockDepth = LockDepth();
    }
    ~TickScope() {
        if (const int held = LockDepth(); held > lockDepth) {
            for (int i = held; i > lockDepth; --i) GiveLock();
            SHVI_LOG("coop event guard: gave back the script lock a faulted call kept (%d)", held - lockDepth);
        }
        ticking.store(false, std::memory_order_release);
        tickStartMs.store(0, std::memory_order_release);
        t_ticking = false;
    }
};

void Bind(std::uintptr_t base, std::size_t size) {
    constexpr std::uint8_t respond[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                                     0x48, 0x83, 0xEC, 0x38, 0x48, 0x8B, 0x02, 0x44, 0x8A, 0xB9};
    constexpr std::uint8_t process[]{0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0xE8, 0x02, 0x04};
    if (!base || size < kRdataEnd ||
        std::memcmp(reinterpret_cast<const void*>(base + kRespondRva), respond, sizeof(respond)) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(base + kProcessRva), process, sizeof(process)) != 0) {
        SHVI_LOG("coop event guard: signature mismatch, not installed");
        return;
    }
    imageBase = base;
    void* const targets[]{reinterpret_cast<void*>(base + kRespondRva), reinterpret_cast<void*>(base + kProcessRva)};
    auto status = MH_CreateHook(targets[0], reinterpret_cast<void*>(&Respond), reinterpret_cast<void**>(&originalRespond));
    if (status == MH_OK)
        status = MH_CreateHook(targets[1], reinterpret_cast<void*>(&Process), reinterpret_cast<void**>(&originalProcess));
    if (status == MH_OK) status = MH_EnableHook(targets[0]);
    if (status == MH_OK) status = MH_EnableHook(targets[1]);
    if (status != MH_OK) {
        for (void* t : targets) MH_DisableHook(t);
        imageBase = 0;
        SHVI_LOG("coop event guard: hook failed (%s)", MH_StatusToString(status));
        return;
    }
    SHVI_LOG("coop event guard: installed");
    BindExtra(base);
}

void Disable() {
    if (!imageBase) return;
    MH_DisableHook(reinterpret_cast<void*>(imageBase + kRespondRva));
    MH_DisableHook(reinterpret_cast<void*>(imageBase + kProcessRva));
    for (const auto rva : {kGunHandlingRva, kEnterStateRva, kDropHitsRva}) MH_DisableHook(reinterpret_cast<void*>(imageBase + rva));
}
}  // namespace coop_event_guard
