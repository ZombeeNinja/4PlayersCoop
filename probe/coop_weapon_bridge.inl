// Included by the generated GTA VI profile, inside shvi's private namespace.
// Gives a ped one exact weapon (custom kits and presets included) and keeps what it already has.
//
// Scripts can only hand out loadouts by name (_GIVE_WEAPON_COLLECTION_TO_PED), and that native always
// clears the ped's weapons first. Inside the game a loadout is {name hash, item pointer array, count},
// looked up by hash, and a weapon item is a small object holding the weapon's hash. So: the plugin asks
// for the made-up loadout kLoadout, the lookup answers with a one-item loadout built here, and the
// "clear first" argument is switched off for it. The game does everything else itself, with one gap: it
// builds the add request from an item's preset or kit only, so for a plain weapon the request has no source
// and is dropped in silence. AddWeapon fills that in: the weapon's hash, or the gun object being picked up
// (the game then copies that very gun, attachments included).
//
// A plain weapon has one more trap: when the request also names the item id it is to get and an owner
// inventory, the game takes that for "copy this item out of that inventory", finds no such item, and gives
// up before it reads the hash. AddWeapon hides the owner until the game starts describing the weapon
// (DescribeWeapon). Guns P1 keeps in storage go the same way: they are described from the stored item, so
// the copy has its attachments, and the stored gun stays where it is.
//
// Cars hold no guns themselves. All a story character owns is in one inventory with an id of 0xC000000x
// (there can be a second one, a copy of it), and what a car trunk shows comes out of that.
std::size_t SehLiveItems(std::uintptr_t poolGlobal, std::uintptr_t* out, std::size_t max, bool* ok);
bool SehMakeRef(void (*fn)(void* obj, std::uint64_t* out, int mode), std::uintptr_t obj, std::uint64_t* out);

namespace coop_weapon_bridge {

constexpr std::uintptr_t kFindLoadoutRva = 0x011CF810;   // (hash) -> loadout*
constexpr std::uintptr_t kApplyLoadoutRva = 0x004DD290;  // (out, ped, hash, reason, clearFirst, ...)
constexpr std::uintptr_t kResolveItemRva = 0x016697A0;   // (item*) -> item database entry*, or null
constexpr std::uintptr_t kAddWeaponRva = 0x01819A70;     // (inventory, request*, transaction, out, out, callback*) -> bool
constexpr std::uintptr_t kObjectOfRefRva = 0x0133BBD0;   // (entity ref*) -> object*, or null for other entities
constexpr std::uintptr_t kWeaponOfIdRva = 0x04EAA5A0;    // (object id) -> the object's weapon data*, or null
constexpr std::uintptr_t kDescribeRva = 0x00216C50;      // (out description*, weapon hash)
constexpr std::uintptr_t kDescribeItemRva = 0x0120FDD0;  // (out description*, weapon item*)
constexpr std::uintptr_t kInventoriesRva = 0x0A922BD8;   // global: registry of all inventories
constexpr std::uintptr_t kPedOfRefRva = 0x0526E340;      // (entity ref*) -> ped*, or null for other entities
constexpr std::uintptr_t kPedStateOfIdRva = 0x051CADA0;  // (entity id) -> the ped's gameplay state*, or null
constexpr std::uintptr_t kTaskStateOfIdRva = 0x04FA1860;  // (entity id) -> the ped's task state*, null for far-off simple peds
constexpr std::uintptr_t kInWritheRva = 0x044F4190;       // (ped*) -> writhing; reads the task state without a null check
constexpr std::uintptr_t kWeaponStateOfIdRva = 0x04F3A1D0; // (entity id) -> the ped's weapon state*, or null
constexpr std::uintptr_t kGunInHandRva = 0x050975B0;     // (weapon state + 0x1410, slot) -> weapon data*, or null
constexpr std::uintptr_t kNoteShotRva = 0x01FDB910;      // writes the game clock to state+0x1848 at every shot
constexpr std::uintptr_t kPullTriggerRva = 0x04BDE9F0;    // what _SHOOT_TRIGGER_AT_COORDS does
constexpr std::uintptr_t kShotSoundRva = 0x010AA2F0;     // (weapon data*, sound info*): the sound of one bullet
constexpr std::uintptr_t kStillFiringRva = 0x01F718F0;   // (gun object*): whether its automatic fire sound goes on
constexpr std::uintptr_t kLoopShotRva = 0x01500580;      // (sound event*): a bullet for the automatic fire sound
constexpr std::uintptr_t kLoopOfRva = 0x00447D00;        // (id, mode, lock): the automatic fire sound of a gun, or null
constexpr std::uintptr_t kSoundFlagsRva = 0x010AAC60;    // (sound event*, weapon data*, owner*): how it is to be played
constexpr std::uintptr_t kReticleTickRva = 0x01F69E10;   // (crosshair*), every now and then
constexpr std::uintptr_t kReticleFlushRva = 0x01F69F10;  // (crosshair*, movie): hands what changed to the crosshair on screen
constexpr std::uintptr_t kReticleDirtyRva = 0x0076C100;  // (crosshair*, which values changed)
constexpr std::uint32_t kWeaponItemType = 0x4DD307D3u;   // item->IsA(this): a weapon
constexpr std::uintptr_t kWeaponItemTable = 0x063951D0;  // vtable of a plain weapon item
constexpr std::uint32_t kLoadout = 0xC00F6A11u;
constexpr std::uint32_t kTemplates[]{0xC0F8999Au, 0x80F1D872u, 0x301C9F50u, 0x859497C4u, 0x93FDDD81u};

struct Item {   // 0x30 bytes in the game
    std::uintptr_t table;
    std::uint64_t unknown8;
    std::uintptr_t condition;
    std::uint32_t weapon;     // used when the next two are zero
    std::uint32_t variant;
    std::uint32_t preset;
    std::int32_t ammo;
    std::uint32_t flags;
    std::uint32_t pad;
};
static_assert(sizeof(Item) == 0x30 && offsetof(Item, weapon) == 0x18 && offsetof(Item, flags) == 0x28);
struct Loadout {
    std::uint32_t hash;
    std::uint32_t pad;
    Item** items;
    std::uint16_t count;
    std::uint16_t capacity;
    std::uint32_t pad2;
};
static_assert(sizeof(Loadout) == 24);
constexpr int kMaxItems = 12;
struct Forged { Loadout loadout; Item* list[kMaxItems]; Item items[kMaxItems]; };

std::uintptr_t imageBase = 0;
Loadout* (*originalFind)(std::uint32_t) = nullptr;
void (*originalApply)(std::uintptr_t, std::uintptr_t, std::uint32_t, std::uint32_t, std::uintptr_t, std::uintptr_t,
                      std::uintptr_t, std::uintptr_t, std::uintptr_t) = nullptr;
// Set and read on the plugin's tick thread, which is also the thread the give runs on.
thread_local std::uint32_t t_weapons[kMaxItems]{};   // [0] is the new one, the rest are kept ones given again
thread_local std::uint32_t t_resolved[kMaxItems]{};
thread_local int t_count = 0;
thread_local bool t_clear = false;          // replace everything, as a stock loadout does
thread_local std::uintptr_t t_object = 0;   // gun object to copy for [0], instead of a fresh weapon
thread_local int t_first = 0;               // [0]: 0 the game never got to adding it, 1 added, -1 refused
thread_local int t_added = 0;
thread_local std::uintptr_t t_stored = 0;   // gun item in P1's storage to copy for [0]
thread_local std::uint32_t t_describe = 0;  // the weapon the game is about to describe for us (0: none)
thread_local std::uint32_t* t_ownerAt = nullptr;   // where the hidden owner goes back, and its value
thread_local std::uint32_t t_owner = 0;
void (*originalDescribe)(std::uintptr_t, std::uint32_t) = nullptr;
std::uintptr_t objectPool = 0;
void (*makeRef)(void*, std::uint64_t*, int) = nullptr;
bool (*originalAdd)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t) = nullptr;
Forged forged[16]{};
std::atomic<unsigned> nextForged{0};

bool CopyTemplate(const Loadout* source, Item* out) {
    __try {
        if (!source || !source->items) return false;
        for (unsigned i = 0; i < source->count && i < 16; ++i) {
            const Item* item = source->items[i];
            if (!item || item->table != imageBase + kWeaponItemTable) continue;
            *out = *item;
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

// The entry's weapon hash, or 0 when the game does not know this item.
std::uint32_t Resolve(const Item* item) {
    __try {
        const auto entry = reinterpret_cast<std::uintptr_t (*)(const Item*)>(imageBase + kResolveItemRva)(item);
        return entry ? *reinterpret_cast<const std::uint32_t*>(entry + 0x20) : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

Loadout* FindLoadout(std::uint32_t hash) {
    if (hash != kLoadout) return originalFind(hash);
    if (!t_count) return nullptr;
    auto& f = forged[nextForged.fetch_add(1, std::memory_order_relaxed) % std::size(forged)];
    Item item{};
    for (const std::uint32_t name : kTemplates)
        if (CopyTemplate(originalFind(name), &item)) break;
    item.table = imageBase + kWeaponItemTable;
    item.condition = 0;
    item.flags &= ~0x14u;   // "not for story characters", "full ammo"
    std::uint16_t count = 0;
    for (int i = 0; i < t_count; ++i) {
        const std::uint32_t weapon = t_weapons[i];
    // Plain weapon, preset and kit hashes live in different fields; keep the one the game accepts.
    std::uint32_t found = 0;
    for (int field = 0; field < 3 && !found; ++field) {
        item.weapon = field == 0 ? weapon : 0;
        item.preset = field == 1 ? weapon : 0;
        item.variant = field == 2 ? weapon : 0;
        found = Resolve(&item);
    }
    t_resolved[i] = found;
    if (!found) continue;
    item.ammo = i + 1;   // tells AddWeapon which one this is; the plugin hands out the ammo
    f.items[count] = item;
    f.list[count] = &f.items[count];
    ++count;
    }
    if (!count) return nullptr;
    f.loadout = {kLoadout, 0, f.list, count, count, 0};
    return &f.loadout;
}

void ApplyLoadout(std::uintptr_t out, std::uintptr_t ped, std::uint32_t hash, std::uint32_t reason,
                  std::uintptr_t clearFirst, std::uintptr_t a6, std::uintptr_t a7, std::uintptr_t a8, std::uintptr_t a9) {
    if (hash == kLoadout && !t_clear) clearFirst = 0;
    originalApply(out, ped, hash, reason, clearFirst, a6, a7, a8, a9);
}

bool DescribeStored(std::uintptr_t out, std::uintptr_t item) {
    __try {
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(imageBase + kDescribeItemRva)(out, item);
        return *reinterpret_cast<const std::uintptr_t*>(out) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void DescribeWeapon(std::uintptr_t out, std::uint32_t weapon) {
    if (t_describe && weapon == t_describe) {
        t_describe = 0;
        if (t_ownerAt) *t_ownerAt = t_owner;
        t_ownerAt = nullptr;
        if (t_stored && DescribeStored(out, t_stored)) return;
    }
    originalDescribe(out, weapon);
}

bool AddWeapon(std::uintptr_t inventory, std::uintptr_t request, std::uintptr_t transaction, std::uintptr_t out1,
               std::uintptr_t out2, std::uintptr_t callback) {
    int index = -1;
    if (t_count && request) index = *reinterpret_cast<const std::int32_t*>(request + 0x74) - 1;
    const bool ours = index >= 0 && index < t_count && t_resolved[index];
    if (ours) {
        *reinterpret_cast<std::int32_t*>(request + 0x74) = 0;
        const auto preset = reinterpret_cast<std::uint32_t*>(request + 0x60);
        const auto hash = reinterpret_cast<std::uint32_t*>(request + 0x64);
        const auto object = reinterpret_cast<std::uintptr_t*>(request + 0x50);
        if (t_object && index == 0) {
            *reinterpret_cast<std::uint8_t*>(request) = 0;
            *preset = 0;
            *hash = 0;
            *object = t_object;
        } else if (!*reinterpret_cast<const std::uint8_t*>(request) && !*preset && !*object && !*hash) {
            *hash = t_resolved[index];
            t_describe = *hash;
            t_ownerAt = reinterpret_cast<std::uint32_t*>(request + 0x6C);
            t_owner = *t_ownerAt;
            *t_ownerAt = 0;
        }
    }
    const std::uintptr_t stored = t_stored;
    if (index != 0) t_stored = 0;   // only the new gun comes out of the trunk
    const bool added = originalAdd(inventory, request, transaction, out1, out2, callback);
    t_stored = stored;
    t_describe = 0;
    if (t_ownerAt) {
        *t_ownerAt = t_owner;
        t_ownerAt = nullptr;
    }
    if (ours) {
        t_added += added ? 1 : 0;
        if (index == 0) t_first = added ? 1 : -1;
        static std::atomic<int> logged{0};
        if (!added && logged.fetch_add(1, std::memory_order_relaxed) < 40) {
            // How far it got: the slot is picked, then +0x80 bit 1 set, then +0x78, then the room check.
            const auto u32 = [request](int at) { return *reinterpret_cast<const std::uint32_t*>(request + at); };
            SHVI_LOG("coop weapons: %08X refused: slot %08X%08X flags %08X item %08X source %08X/%08X", t_resolved[index],
                     u32(0x44), u32(0x40), u32(0x80), u32(0x78), u32(0x60), u32(0x64));
        }
    }
    return added;
}

// What an object id stands for does not change; asking the game for thousands of objects every time took long.
struct KnownObject { std::uint32_t id = 0, weapon = 0; };
std::array<KnownObject, 16384> knownObjects{};   // tick thread only
std::uint64_t knownObjectsMs = 0;

std::uint32_t WeaponOfObject(std::uintptr_t object, bool remembered = false) {
    __try {
        const std::uint32_t id = *reinterpret_cast<const std::uint32_t*>(object + 0x9C);
        KnownObject& known = knownObjects[(id * 0x9E3779B1u) >> 18];
        if (remembered && id && known.id == id) return known.weapon;
        const auto weapon = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(imageBase + kWeaponOfIdRva)(id);
        const auto info = weapon ? *reinterpret_cast<const std::uintptr_t*>(weapon + 0x28) : 0;
        known = {id, info ? *reinterpret_cast<const std::uint32_t*>(info + 0x20) : 0};
        return known.weapon;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Every gun object in the world: refs gets two words each, weapons one. Only guns get a reference: the
// game has a few thousand of those in all, and asking for one per world object used them up and hung it.
std::int32_t WorldGuns(std::uint64_t* refs, std::uint32_t* weapons, std::int32_t max) {
    if (!imageBase || !objectPool || !makeRef || !refs || !weapons || max <= 0) return 0;
    static std::vector<std::uintptr_t> objects(16384);   // tick thread only
    bool ok = false;
    const std::size_t live = SehLiveItems(objectPool, objects.data(), objects.size(), &ok);
    if (!ok) return 0;
    if (GetTickCount64() - knownObjectsMs > 1500) {   // ids are handed out anew as things load and unload
        knownObjectsMs = GetTickCount64();
        knownObjects.fill({});
    }
    std::int32_t n = 0;
    for (std::size_t i = 0; i < live && i < objects.size() && n < max; ++i) {
        const std::uint32_t weapon = objects[i] ? WeaponOfObject(objects[i], true) : 0;
        if (!weapon || !SehMakeRef(makeRef, objects[i], refs + 2 * n)) continue;
        weapons[n++] = weapon;
    }
    static int lastLogged = -1;
    static int lines = 0;
    if ((lastLogged < 0 || std::abs(n - lastLogged) > 10) && lines < 40) {
        ++lines;
        lastLogged = n;
        SHVI_LOG("coop weapons: %d guns among %d objects", n, static_cast<int>(live));
    }
    return n;
}

// The weapon a loose gun object is (0: not a gun). arm: the next kLoadout copies this very object.
std::int32_t ObjectWeapon(std::uint64_t lo, std::uint64_t hi, std::int32_t arm) {
    if (!imageBase || !lo) return 0;
    __try {
        const std::uint64_t ref[2]{lo, hi};
        const auto object = reinterpret_cast<std::uintptr_t (*)(const std::uint64_t*)>(imageBase + kObjectOfRefRva)(ref);
        if (!object) return 0;
        const std::uint32_t hash = WeaponOfObject(object);
        if (arm && hash) t_object = object;
        return static_cast<std::int32_t>(hash);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Game clock (ms) at this ped's last shot; 0 when it never fired. The plugin times the game's own shooters
// with it to learn how fast each gun really is.
std::uintptr_t shotBase = 0;
std::int32_t LastShot(std::uint64_t lo, std::uint64_t hi) {
    if (!shotBase || !lo) return 0;
    __try {
        const std::uint64_t ref[2]{lo, hi};
        const auto ped = reinterpret_cast<std::uintptr_t (*)(const std::uint64_t*)>(shotBase + kPedOfRefRva)(ref);
        if (!ped) return 0;
        const auto state = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(shotBase + kPedStateOfIdRva)(
            *reinterpret_cast<const std::uint32_t*>(ped + 0x9C));
        return state ? *reinterpret_cast<const std::int32_t*>(state + 0x1848) : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Whether a ped lies wounded on the ground. The game's own IS_PED_IN_WRITHE faults on peds that are only
// simulated in outline (far away): they have no task state.
std::uintptr_t writheBase = 0;
std::int32_t PedWrithing(std::uint64_t lo, std::uint64_t hi) {
    if (!writheBase || !lo) return 0;
    __try {
        const std::uint64_t ref[2]{lo, hi};
        const auto ped = reinterpret_cast<std::uintptr_t (*)(const std::uint64_t*)>(writheBase + kPedOfRefRva)(ref);
        if (!ped) return 0;
        const auto state = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(writheBase + kTaskStateOfIdRva)(
            *reinterpret_cast<const std::uint32_t*>(ped + 0x9C));
        return state && (*reinterpret_cast<const std::uint8_t*>(state + 0xE5D) & 0x40) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// The same check for everybody else who asks, the game's own scripts first of all: one of them looks after
// people who were just shot, and a ped shot far away has no task state. The game then read through null.
bool (*originalInWrithe)(std::uintptr_t) = nullptr;
bool InWrithe(std::uintptr_t ped) {
    if (!ped) return false;
    const auto state = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(writheBase + kTaskStateOfIdRva)(
        *reinterpret_cast<const std::uint32_t*>(ped + 0x9C));
    return state && (*reinterpret_cast<const std::uint8_t*>(state + 0xE5D) & 0x40) != 0;
}

// P1's arms only stay up with the game believing that P1 aims, and then it draws its own crosshair in the
// middle of the screen, next to the mod's. While the plugin keeps asking, that crosshair is handed over
// see-through. Nothing in the game's own data changes, so it is back as soon as the asking stops.
std::atomic<std::uint64_t> reticleHiddenUntil{0};
std::atomic<int> reticleHides{0};
std::uintptr_t reticleBase = 0;
std::uintptr_t reticleShownAs[8]{};   // crosshairs currently handed over see-through
void (*originalReticleTick)(std::uintptr_t) = nullptr;
void (*originalReticleFlush)(std::uintptr_t, std::uintptr_t) = nullptr;
constexpr std::uint32_t kReticleAlpha = 0x400;
std::uintptr_t* ReticleMark(std::uintptr_t reticle) {
    for (auto& r : reticleShownAs) if (r == reticle) return &r;
    return nullptr;
}
void ReticleTick(std::uintptr_t reticle) {
    originalReticleTick(reticle);
    const bool hide = GetTickCount64() < reticleHiddenUntil.load(std::memory_order_relaxed);
    if (reticle && hide != (ReticleMark(reticle) != nullptr))
        reinterpret_cast<void (*)(std::uintptr_t, std::uint32_t)>(reticleBase + kReticleDirtyRva)(reticle, kReticleAlpha);
}
void ReticleFlush(std::uintptr_t reticle, std::uintptr_t movie) {
    const bool hide = GetTickCount64() < reticleHiddenUntil.load(std::memory_order_relaxed);
    std::uintptr_t* mark = ReticleMark(reticle);
    auto& changed = *reinterpret_cast<std::uint32_t*>(reticle + 0x14C);
    if (!hide) {
        if (mark) {
            *mark = 0;
            changed |= kReticleAlpha;
        }
        originalReticleFlush(reticle, movie);
        return;
    }
    if (!mark && (mark = ReticleMark(0)) != nullptr) *mark = reticle;
    auto& alpha = *reinterpret_cast<float*>(reticle + 0x15C);
    const float wanted = alpha;
    alpha = 0.0f;
    changed |= kReticleAlpha;
    originalReticleFlush(reticle, movie);
    alpha = wanted;
    reticleHides.fetch_add(1, std::memory_order_relaxed);
}
// Keeps the crosshair away for this many ms. Answers how often it has been hidden so far, -1: not possible.
std::int32_t HideReticle(std::int32_t ms) {
    if (!reticleBase) return -1;
    reticleHiddenUntil.store(ms > 0 ? GetTickCount64() + static_cast<std::uint64_t>(ms < 2000 ? ms : 2000) : 0,
                             std::memory_order_relaxed);
    return reticleHides.load(std::memory_order_relaxed);
}

// The gun in a ped's hand: its state in the low byte (0: ready; the game drops a trigger pull in any other
// state) and its own time between shots in milliseconds above it. -1: no gun, or not known.
std::uintptr_t gunBase = 0;
std::int32_t GunState(std::uint64_t lo, std::uint64_t hi) {
    if (!gunBase || !lo) return -1;
    __try {
        const std::uint64_t ref[2]{lo, hi};
        const auto ped = reinterpret_cast<std::uintptr_t (*)(const std::uint64_t*)>(gunBase + kPedOfRefRva)(ref);
        if (!ped) return -1;
        const auto state = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(gunBase + kWeaponStateOfIdRva)(
            *reinterpret_cast<const std::uint32_t*>(ped + 0x9C));
        if (!state) return -1;
        const auto gun = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, std::uint32_t)>(gunBase + kGunInHandRva)(state + 0x1410, 0);
        if (!gun) return -1;
        // Attachments included; the weapon type's plain value if that has not been worked out.
        const auto usable = [](float s) { return s >= 0.02f && s <= 5.0f; };
        float seconds = *reinterpret_cast<const float*>(gun + 0x11AC);
        if (!usable(seconds)) {
            const auto item = *reinterpret_cast<const std::uintptr_t*>(gun + 0x28);
            const auto kind = item ? *reinterpret_cast<const std::uintptr_t*>(item + 0x28) : 0;
            const auto info = kind ? *reinterpret_cast<const std::uintptr_t*>(kind + 0x10) : 0;
            seconds = info ? *reinterpret_cast<const float*>(info + 0x160) : 0.0f;
        }
        const std::int32_t ms = usable(seconds) ? static_cast<std::int32_t>(seconds * 1000.0f + 0.5f) : 0;
        return *reinterpret_cast<const std::uint8_t*>(gun + 0x1058) | ms << 8;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// The gun in a ped's hand: rounds in the magazine in the low half, the size of the magazine above. -1: not known.
std::int32_t GunRounds(std::uint64_t lo, std::uint64_t hi) {
    if (!gunBase || !lo) return -1;
    __try {
        const std::uint64_t ref[2]{lo, hi};
        const auto ped = reinterpret_cast<std::uintptr_t (*)(const std::uint64_t*)>(gunBase + kPedOfRefRva)(ref);
        if (!ped) return -1;
        const auto state = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(gunBase + kWeaponStateOfIdRva)(
            *reinterpret_cast<const std::uint32_t*>(ped + 0x9C));
        if (!state) return -1;
        const auto gun = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, std::uint32_t)>(gunBase + kGunInHandRva)(state + 0x1410, 0);
        if (!gun || !(*reinterpret_cast<const std::uint8_t*>(gun + 0x11CB) & 2)) return -1;   // no magazine
        const auto slot = *reinterpret_cast<const std::uint32_t*>(gun + 0x338);
        const auto slots = *reinterpret_cast<const std::uintptr_t*>(gun + 0x328);
        if (!slots || slot >= *reinterpret_cast<const std::uint16_t*>(gun + 0x330)) return -1;
        const auto left = *reinterpret_cast<const std::int32_t*>(slots + slot * 20ull + 0xC);
        const auto size = *reinterpret_cast<const std::int32_t*>(gun + 0x11A0);
        return left < 0 || left > 5000 || size <= 0 || size > 5000 ? -1 : left | size << 16;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// The sound of bullets fired with _SHOOT_TRIGGER_AT_COORDS. A gun that can fire bursts sounds only once per
// burst: the game counts the bullets (weapon data +0x73C) and keeps quiet for the rest. It also marks the
// sound as a burst (0x8000), which bars it from the automatic fire sound. The trigger call fires one bullet
// at a time, so that left every third bullet of a rifle to be heard, as a lone shot. For these bullets the
// count starts afresh and the mark is taken off; everybody else's guns are left alone.
thread_local int t_pulling = 0;
std::uintptr_t soundBase = 0;
std::uintptr_t (*originalPull)(void*, std::uintptr_t, const float*, std::int32_t, float, std::int32_t, float) = nullptr;
std::uintptr_t (*originalShotSound)(std::uintptr_t, std::uintptr_t) = nullptr;
std::uintptr_t (*originalSoundFlags)(std::uintptr_t, std::uintptr_t, std::uintptr_t) = nullptr;
std::uintptr_t PullTrigger(void* out, std::uintptr_t ped, const float* at, std::int32_t p4, float p5, std::int32_t slot, float p7) {
    ++t_pulling;
    __try {
        return originalPull(out, ped, at, p4, p5, slot, p7);
    } __finally {
        --t_pulling;
    }
}

// An automatic gun has one running fire sound. The first bullet starts it, and every frame the game asks whether
// the trigger is still held. It looks for that in the gun task of the one who carries the gun, which nobody has
// while the mod aims for them. So the sound was cut off a frame after each bullet, and while it faded out the next
// bullets were silent: one shot in three or four could be heard. For guns the mod fires, the answer comes from here.
struct ModFire {
    std::uintptr_t gun;      // weapon data
    std::uint16_t id;        // of its fire sound
    std::uint32_t lastMs, holdMs;
    bool told;
};
ModFire modFire[8]{};
SRWLOCK modFireLock = SRWLOCK_INIT;
std::uint8_t (*originalStillFiring)(std::uintptr_t) = nullptr;
std::uintptr_t (*originalLoopShot)(std::uintptr_t) = nullptr;
std::uintptr_t LoopOf(std::uint16_t id, std::uint8_t mode) {
    return id ? reinterpret_cast<std::uintptr_t (*)(std::uint32_t, std::uint32_t, std::uint32_t)>(soundBase + kLoopOfRva)(id, mode, 1) : 0;
}
void NoteModFire(std::uintptr_t gun) {
    const auto id = *reinterpret_cast<const std::uint16_t*>(gun + 0x318);
    const auto now = static_cast<std::uint32_t>(GetTickCount64());
    AcquireSRWLockExclusive(&modFireLock);
    ModFire* use = &modFire[0];
    for (auto& f : modFire) {
        if (f.gun == gun) { use = &f; break; }
        if (!f.gun || (use->gun && now - f.lastMs > now - use->lastMs)) use = &f;
    }
    if (use->gun != gun) *use = {gun, id, now, 140, false};
    else {
        // Until the next bullet is overdue: no longer, or the gun would be heard after the trigger is let go.
        const std::uint32_t gap = now - use->lastMs;
        use->holdMs = gap > 500 ? 140u : gap + 45 < 140 ? 140u : gap + 45;
        use->lastMs = now;
        use->id = id;
    }
    ReleaseSRWLockExclusive(&modFireLock);
}
std::uint8_t StillFiring(std::uintptr_t object) {
    const std::uint8_t answer = originalStillFiring(object);
    if (answer || !object) return answer;
    const auto gun = *reinterpret_cast<const std::uintptr_t*>(object + 0x290);   // the object knows its weapon data
    bool held = false, tell = false;
    std::uint16_t id = 0;
    const auto now = static_cast<std::uint32_t>(GetTickCount64());
    AcquireSRWLockExclusive(&modFireLock);
    for (auto& f : modFire)
        if (f.gun && (f.gun == gun || f.gun + 0x350 == object) && static_cast<std::int32_t>(now - f.lastMs) <= static_cast<std::int32_t>(f.holdMs)) {
            held = true;
            id = f.id;
            tell = !f.told;
            f.told = true;
        }
    ReleaseSRWLockExclusive(&modFireLock);
    if (!held) return answer;
    // It also ends when no bullet came for a number of frames; the mod's may come a frame later than the game's own.
    if (const auto loop = LoopOf(id, 0)) {
        auto& frames = *reinterpret_cast<std::int32_t*>(loop + 0xDC);
        if (tell) SHVI_LOG("coop weapons: automatic fire sound %u kept going (%d frames left)", id, frames);
        if (frames > 0 && frames < 4) frames = 4;
    }
    return 1;
}
std::uintptr_t LoopShot(std::uintptr_t event) {
    // A bullet while the sound is fading out: the game brings it back only for somebody with a gun task.
    if (event) {
        const auto id = *reinterpret_cast<const std::uint16_t*>(event + 0xE8);
        const auto now = static_cast<std::uint32_t>(GetTickCount64());
        bool mine = false;
        AcquireSRWLockShared(&modFireLock);
        for (const auto& f : modFire) mine = mine || (f.gun && id && f.id == id && static_cast<std::int32_t>(now - f.lastMs) <= static_cast<std::int32_t>(f.holdMs));
        ReleaseSRWLockShared(&modFireLock);
        if (mine)
            if (const auto loop = LoopOf(id, *reinterpret_cast<const std::uint8_t*>(event + 0xEB)))
                *reinterpret_cast<std::uint32_t*>(loop + 0xD4) = 0;
    }
    return originalLoopShot(event);
}
std::uintptr_t ShotSound(std::uintptr_t gun, std::uintptr_t info) {
    if (!t_pulling || !gun) return originalShotSound(gun, info);
    NoteModFire(gun);
    *reinterpret_cast<std::uint32_t*>(gun + 0x73C) = 0;
    const auto result = originalShotSound(gun, info);
    *reinterpret_cast<std::uint32_t*>(gun + 0x73C) = 0;
    return result;
}
// How this gun's sound is set up, once per gun, so that a wrong one can be told from the log.
void NoteSound(std::uintptr_t event, std::uintptr_t gun, std::uint32_t before, std::uint32_t after) {
    static std::uint32_t told[48]{};
    static int used = 0;
    __try {
        const auto item = *reinterpret_cast<const std::uintptr_t*>(gun + 0x28);
        const auto info = item ? *reinterpret_cast<const std::uintptr_t*>(item + 0x10) : 0;
        const auto kind = item ? *reinterpret_cast<const std::uintptr_t*>(item + 0x28) : 0;
        const auto kindInfo = kind ? *reinterpret_cast<const std::uintptr_t*>(kind + 0x10) : 0;
        const std::uint32_t weapon = item ? *reinterpret_cast<const std::uint32_t*>(item + 0x20) : 0;
        for (int i = 0; i < used; ++i) if (told[i] == weapon) return;
        if (used == 48) return;
        told[used++] = weapon;
        std::uint32_t burst = info ? *reinterpret_cast<const std::uint32_t*>(info + 0x40) : 0;
        if (!burst && kindInfo) burst = *reinterpret_cast<const std::uint32_t*>(kindInfo + 0x40);
        const auto sound = *reinterpret_cast<const std::uintptr_t*>(event + 0xB0);
        SHVI_LOG("coop weapons: sound of %08X: burst of %u, flags %X -> %X, mode %u, loop %d", weapon, burst, before, after,
                 *reinterpret_cast<const std::uint32_t*>(gun + 0x490), sound ? *reinterpret_cast<const std::int32_t*>(sound + 0x30) : -2);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
std::uintptr_t SoundFlags(std::uintptr_t event, std::uintptr_t gun, std::uintptr_t owner) {
    const auto result = originalSoundFlags(event, gun, owner);
    if (t_pulling && event && gun) {
        auto& flags = *reinterpret_cast<std::uint32_t*>(event + 0xA0);
        const std::uint32_t before = flags;
        flags &= ~0x8000u;
        NoteSound(event, gun, before, flags);
    }
    return result;
}

// Calls fn(item) for every item of an inventory until it returns false. The items are in a hash map of
// 16-slot groups: 16 control bytes (0x80 and up: free), then {id, id, item*} for each slot.
template <class Fn>
void EachItem(std::uintptr_t inventory, Fn fn) {
    const auto container = *reinterpret_cast<const std::uintptr_t*>(inventory + 0x10);
    if (!container) return;
    const auto groups = *reinterpret_cast<const std::uint32_t*>(container + 0x60);
    const auto data = *reinterpret_cast<const std::uintptr_t*>(container + 0x68);
    if (!data || groups > 4096) return;
    for (std::uint32_t g = 0; g < groups; ++g) {
        const std::uintptr_t group = data + g * 0x190ull;
        for (int s = 0; s < 16; ++s) {
            if (*reinterpret_cast<const std::uint8_t*>(group + s) >= 0x80) continue;
            const auto item = *reinterpret_cast<const std::uintptr_t*>(group + 0x10 + s * 24ull + 16);
            if (item && !fn(item)) return;
        }
    }
}

// The weapon an item is, or 0.
std::uint32_t WeaponOfItem(std::uintptr_t item) {
    const auto table = *reinterpret_cast<const std::uintptr_t*>(item);
    const auto isA = *reinterpret_cast<bool (*const*)(std::uintptr_t, std::uint32_t)>(table);
    if (!isA(item, kWeaponItemType)) return 0;
    const auto info = *reinterpret_cast<const std::uintptr_t*>(item + 0x78);
    const std::uint32_t weapon = info ? *reinterpret_cast<const std::uint32_t*>(info + 0x20) : 0;
    return weapon == 0xAFEF2A99u ? 0 : weapon;   // bare hands
}

// Guns in one inventory. ids gets two words each. items counts everything that is in there.
int GunsIn(std::uintptr_t inventory, std::uint64_t* ids, std::uint32_t* weapons, int max, int* items) {
    int n = 0;
    __try {
        EachItem(inventory, [&](std::uintptr_t item) {
            if (items) ++*items;
            const std::uint32_t weapon = WeaponOfItem(item);
            if (!weapon) return true;
            if (n < max) {
                if (ids) {
                    ids[2 * n] = *reinterpret_cast<const std::uint64_t*>(item + 0x20);
                    ids[2 * n + 1] = *reinterpret_cast<const std::uint64_t*>(item + 0x28);
                }
                if (weapons) weapons[n] = weapon;
            }
            return ++n < 2048;
        });
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

// Calls fn(id, inventory) for every inventory in the game until it returns false.
template <class Fn>
void EachInventory(Fn fn) {
    const auto registry = *reinterpret_cast<const std::uintptr_t*>(imageBase + kInventoriesRva);
    if (!registry) return;
    const auto groups = *reinterpret_cast<const std::uint32_t*>(registry + 0x77C8);
    const auto data = *reinterpret_cast<const std::uintptr_t*>(registry + 0x77D0);
    if (!data || groups > 4096) return;
    for (std::uint32_t g = 0; g < groups; ++g) {
        const std::uintptr_t group = data + g * 0x110ull;
        for (int s = 0; s < 16; ++s) {
            if (*reinterpret_cast<const std::uint8_t*>(group + s) >= 0x80) continue;
            const auto id = *reinterpret_cast<const std::uint32_t*>(group + 0x10 + s * 16ull);
            const auto inventory = *reinterpret_cast<const std::uintptr_t*>(group + 0x10 + s * 16ull + 8);
            if (inventory && !fn(id, inventory)) return;
        }
    }
}

// The inventory with everything P1 owns: P1's own when that is a story character's, else the first of those.
std::uintptr_t Storage(std::uint32_t pedInventory, std::uint32_t* storeId) {
    std::uintptr_t best = 0;
    std::uint32_t bestId = 0;
    __try {
        EachInventory([&](std::uint32_t id, std::uintptr_t inventory) {
            if (id >> 28 != 0xC) return true;
            if (!best || id == pedInventory || (bestId != pedInventory && id < bestId)) {
                best = inventory;
                bestId = id;
            }
            return id != pedInventory;
        });
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    if (storeId) *storeId = bestId;
    return best;
}

std::uint32_t KindOfItem(std::uintptr_t item) {
    const auto def = item ? *reinterpret_cast<const std::uintptr_t*>(item + 0x38) : 0;
    return def ? *reinterpret_cast<const std::uint32_t*>(def + 8) : 0;
}

// How the stored guns are filed (what they hang under, and in which slot), for the log.
void LogStorage(std::uint32_t pedInventory, std::uint32_t storeId, std::uintptr_t store, int guns) {
    struct Group { std::uint32_t above, parent, slot, flags, sample[4]; int count; };
    static Group groups[48];
    int used = 0;
    __try {
        EachItem(store, [&](std::uintptr_t item) {
            const std::uint32_t weapon = WeaponOfItem(item);
            if (!weapon) return true;
            const auto parent = *reinterpret_cast<const std::uintptr_t*>(item + 0x30);
            const auto above = parent ? *reinterpret_cast<const std::uintptr_t*>(parent + 0x30) : 0;
            const Group key{KindOfItem(above), KindOfItem(parent), *reinterpret_cast<const std::uint32_t*>(item + 0x40),
                            *reinterpret_cast<const std::uint8_t*>(item + 0x44), {}, 0};
            int i = 0;
            while (i < used && (groups[i].above != key.above || groups[i].parent != key.parent ||
                                groups[i].slot != key.slot || groups[i].flags != key.flags)) ++i;
            if (i == used) {
                if (used == 48) return true;
                groups[used++] = key;
            }
            if (groups[i].count < 4) groups[i].sample[groups[i].count] = weapon;
            ++groups[i].count;
            return true;
        });
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    SHVI_LOG("coop trunk: P1 inventory %08X, storage %08X with %d guns in %d groups", pedInventory, storeId, guns, used);
    for (int i = 0; i < used; ++i)
        SHVI_LOG("coop trunk:  under %08X/%08X slot %08X flags %02X: %d guns, %08X %08X %08X %08X", groups[i].above,
                 groups[i].parent, groups[i].slot, groups[i].flags, groups[i].count, groups[i].sample[0],
                 groups[i].sample[1], groups[i].sample[2], groups[i].sample[3]);
}

// The guns P1 owns; ids gets two words each.
std::int32_t StoredGuns(std::int32_t pedInventory, std::uint64_t* ids, std::uint32_t* weapons, std::int32_t max) {
    if (!imageBase || !ids || !weapons || max <= 0) return 0;
    std::uint32_t storeId = 0;
    const std::uintptr_t store = Storage(static_cast<std::uint32_t>(pedInventory), &storeId);
    const int n = store ? GunsIn(store, ids, weapons, max, nullptr) : 0;
    static int last = -1, logs = 0;
    if (n != last && logs < 5) {
        ++logs;
        last = n;
        LogStorage(static_cast<std::uint32_t>(pedInventory), storeId, store, n);
    }
    return n < max ? n : max;
}

// The next kLoadout copies this stored gun.
std::int32_t TakeStored(std::int32_t pedInventory, std::uint64_t id0, std::uint64_t id1) {
    if (!imageBase) return 0;
    t_stored = 0;
    const std::uintptr_t store = Storage(static_cast<std::uint32_t>(pedInventory), nullptr);
    if (!store) return 0;
    __try {
        EachItem(store, [&](std::uintptr_t item) {
            if (*reinterpret_cast<const std::uint64_t*>(item + 0x20) != id0 ||
                *reinterpret_cast<const std::uint64_t*>(item + 0x28) != id1 || !WeaponOfItem(item)) return true;
            t_stored = item;
            return false;
        });
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        t_stored = 0;
    }
    return t_stored ? 1 : 0;
}

// op 0: ready?  op 1: the next kLoadout gives this weapon.  op 2: the weapon that was found (0: not added).
// op 3: also give this one, and replace what the ped has.  op 4: how many the last one added.
std::int32_t Request(std::int32_t op, std::uint32_t weapon) {
    if (!imageBase) return 0;
    if (op == 1) {
        t_weapons[0] = weapon;
        t_count = 1;
        t_resolved[0] = 0;
        t_clear = false;
        t_object = 0;
        t_stored = 0;
        t_first = 0;
        t_added = 0;
    } else if (op == 3) {
        t_clear = true;
        if (weapon && t_count && t_count < kMaxItems) {
            t_resolved[t_count] = 0;
            t_weapons[t_count++] = weapon;
        }
    } else if (op == 4) {
        return t_added;
    } else if (op == 2) {
        static std::atomic<int> logged{0};
        if (logged.fetch_add(1, std::memory_order_relaxed) < 60)
            SHVI_LOG("coop weapons: %08X%s -> %08X, %s (%s, %d of %d)", t_weapons[0], t_object ? " (from the ground)" : t_stored ? " (from a trunk)" : "",
                     t_resolved[0], t_first > 0 ? "added" : t_first < 0 ? "refused by the inventory" : "never reached the inventory",
                     t_clear ? "whole set" : "on its own", t_added, t_count);
        t_count = 0;
        t_object = 0;
        t_stored = 0;
        return t_first > 0 ? static_cast<std::int32_t>(t_resolved[0]) : 0;
    }
    return 1;
}

template <class Table>
void Bind(Table& table, std::uintptr_t base, std::size_t size, std::uintptr_t pool,
          void (*refOf)(void*, std::uint64_t*, int)) {
    objectPool = pool;
    makeRef = refOf;
    constexpr std::uint8_t find[]{0x56, 0x57, 0x48, 0x83, 0xEC, 0x38, 0x85, 0xC9, 0x74, 0x53, 0x48, 0x8D, 0x74, 0x24};
    constexpr std::uint8_t apply[]{0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53,
                                   0x48, 0x81, 0xEC, 0x88, 0x00, 0x00, 0x00, 0x48, 0x8D, 0xAC, 0x24};
    constexpr std::uint8_t resolve[]{0x56, 0x57, 0x8B, 0x41, 0x1C, 0x85, 0xC0, 0x75, 0x6B, 0x8B, 0x41, 0x20};
    constexpr std::uint8_t add[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                                 0x48, 0x81, 0xEC, 0x58, 0x06, 0x00, 0x00};
    constexpr std::uint8_t objectOf[]{0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0xF6, 0xB6, 0x0F, 0xFF, 0x48, 0x85, 0xC0, 0x74};
    constexpr std::uint8_t weaponOf[]{0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x09,
                                      0x48, 0x8B, 0x80, 0x08, 0x1F, 0x00, 0x00};
    constexpr std::uint8_t describe[]{0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x89, 0xD6, 0x48, 0x89, 0xCF, 0x48, 0xC7, 0x01,
                                      0x00, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC1, 0x08, 0x31, 0xD2};
    constexpr std::uint8_t describeItem[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                                          0x48, 0x81, 0xEC, 0xB8, 0x01, 0x00, 0x00, 0x48, 0x89, 0xD7, 0x48, 0x89};
    table.template Bind<std::int32_t(std::int32_t, std::uint64_t*, std::uint32_t*, std::int32_t)>(
        shvi_engine_hash("VI_COOP_STORED_GUNS"), &StoredGuns);
    table.template Bind<std::int32_t(std::int32_t, std::uint64_t, std::uint64_t)>(shvi_engine_hash("VI_COOP_TAKE_STORED"),
                                                                                  &TakeStored);
    table.template Bind<std::int32_t(std::int32_t, std::uint32_t)>(shvi_engine_hash("VI_COOP_WEAPON_ITEM"), &Request);
    table.template Bind<std::int32_t(std::uint64_t, std::uint64_t, std::int32_t)>(shvi_engine_hash("VI_COOP_OBJECT_WEAPON"),
                                                                                 &ObjectWeapon);
    table.template Bind<std::int32_t(std::uint64_t*, std::uint32_t*, std::int32_t)>(shvi_engine_hash("VI_COOP_WORLD_GUNS"),
                                                                                     &WorldGuns);
    table.template Bind<std::int32_t(std::uint64_t, std::uint64_t)>(shvi_engine_hash("VI_COOP_LAST_SHOT"), &LastShot);
    constexpr std::uint8_t pedOf[]{0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB, 0x48, 0x85, 0xC0, 0x74, 0x1E};
    constexpr std::uint8_t stateOf[]{0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x06, 0x00, 0x75, 0x23};
    constexpr std::uint8_t noteShot[]{0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x68, 0x8B, 0x05};
    if (base && size >= kWeaponItemTable &&
        std::memcmp(reinterpret_cast<const void*>(base + kPedOfRefRva), pedOf, sizeof(pedOf)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kPedStateOfIdRva), stateOf, sizeof(stateOf)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kNoteShotRva), noteShot, sizeof(noteShot)) == 0) shotBase = base;
    table.template Bind<std::int32_t(std::uint64_t, std::uint64_t)>(shvi_engine_hash("VI_COOP_PED_WRITHING"), &PedWrithing);
    constexpr std::uint8_t taskOf[]{0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x06, 0x00, 0x75, 0x3A};
    constexpr std::uint8_t inWrithe[]{0x48, 0x83, 0xEC, 0x28, 0x48, 0x85, 0xC9, 0x74, 0x1B, 0x8B, 0x89, 0x9C, 0x00, 0x00, 0x00, 0xE8};
    constexpr std::uint8_t writheBit[]{0x8A, 0x80, 0x5D, 0x0E, 0x00, 0x00, 0x24, 0x40};
    if (base && size >= kWeaponItemTable &&
        std::memcmp(reinterpret_cast<const void*>(base + kPedOfRefRva), pedOf, sizeof(pedOf)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kTaskStateOfIdRva), taskOf, sizeof(taskOf)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kInWritheRva), inWrithe, sizeof(inWrithe)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kInWritheRva + 0x14), writheBit, sizeof(writheBit)) == 0) writheBase = base;
    table.template Bind<std::int32_t(std::uint64_t, std::uint64_t)>(shvi_engine_hash("VI_COOP_GUN_STATE"), &GunState);
    constexpr std::uint8_t inHand[]{0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0xE8, 0xC2, 0x00, 0x00, 0x00, 0x48, 0x85};
    if (base && size >= kWeaponItemTable &&
        std::memcmp(reinterpret_cast<const void*>(base + kPedOfRefRva), pedOf, sizeof(pedOf)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kWeaponStateOfIdRva), taskOf, sizeof(taskOf)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kGunInHandRva), inHand, sizeof(inHand)) == 0) gunBase = base;
    table.template Bind<std::int32_t(std::uint64_t, std::uint64_t)>(shvi_engine_hash("VI_COOP_GUN_ROUNDS"), &GunRounds);
    table.template Bind<std::int32_t(std::int32_t)>(shvi_engine_hash("VI_COOP_HIDE_RETICLE"), &HideReticle);
    const auto hook = [base](std::uintptr_t rva, void* to, void** original) {
        void* const at = reinterpret_cast<void*>(base + rva);
        auto status = MH_CreateHook(at, to, original);
        if (status == MH_OK) status = MH_EnableHook(at);
        return status == MH_OK;
    };
    if (writheBase)
        SHVI_LOG("coop weapons: wounded check for far-off people %s",
                 hook(kInWritheRva, reinterpret_cast<void*>(&InWrithe), reinterpret_cast<void**>(&originalInWrithe)) ? "made safe" : "could not be hooked");
    constexpr std::uint8_t pull[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                                  0x48, 0x81, 0xEC, 0xF8, 0x01, 0x00, 0x00, 0xC5, 0x78, 0x29, 0x84, 0x24};
    constexpr std::uint8_t shotSound[]{0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x01, 0x00, 0x00,
                                       0x48, 0x85, 0xC9, 0x0F, 0x84, 0xAB, 0x00, 0x00, 0x00, 0xF6, 0x81, 0xBC};
    constexpr std::uint8_t soundFlags[]{0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x89,
                                        0xD7, 0x48, 0x89, 0xCE, 0xC7, 0x81, 0xA0, 0x00, 0x00, 0x00, 0x00, 0x00};
    constexpr std::uint8_t stillFiring[]{0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xB1, 0xC8, 0x03, 0x00, 0x00, 0x48, 0x85, 0xF6, 0x75, 0x25, 0x48, 0x8B};
    constexpr std::uint8_t loopShot[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x8B, 0x51, 0x30, 0x48, 0x89, 0xCF};
    constexpr std::uint8_t loopOf[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x44, 0x89, 0xC3, 0x89, 0xD7, 0x89, 0xCE, 0x45, 0x84, 0xC0};
    if (base && size >= kWeaponItemTable &&
        std::memcmp(reinterpret_cast<const void*>(base + kStillFiringRva), stillFiring, sizeof(stillFiring)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kLoopShotRva), loopShot, sizeof(loopShot)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kLoopOfRva), loopOf, sizeof(loopOf)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kPullTriggerRva), pull, sizeof(pull)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kShotSoundRva), shotSound, sizeof(shotSound)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kSoundFlagsRva), soundFlags, sizeof(soundFlags)) == 0) {
        soundBase = base;
        if (!hook(kStillFiringRva, reinterpret_cast<void*>(&StillFiring), reinterpret_cast<void**>(&originalStillFiring)) ||
            !hook(kLoopShotRva, reinterpret_cast<void*>(&LoopShot), reinterpret_cast<void**>(&originalLoopShot)) ||
            !hook(kShotSoundRva, reinterpret_cast<void*>(&ShotSound), reinterpret_cast<void**>(&originalShotSound)) ||
            !hook(kSoundFlagsRva, reinterpret_cast<void*>(&SoundFlags), reinterpret_cast<void**>(&originalSoundFlags)) ||
            !hook(kPullTriggerRva, reinterpret_cast<void*>(&PullTrigger), reinterpret_cast<void**>(&originalPull))) {
            for (const auto rva : {kStillFiringRva, kLoopShotRva, kShotSoundRva, kSoundFlagsRva, kPullTriggerRva}) MH_DisableHook(reinterpret_cast<void*>(base + rva));
            soundBase = 0;
        }
    }
    SHVI_LOG("coop weapons: a sound for every bullet %s", soundBase ? "available" : "unavailable (signature mismatch)");
    constexpr std::uint8_t tick[]{0x56, 0x57, 0x48, 0x83, 0xEC, 0x48, 0xC5, 0xF8, 0x29, 0x7C, 0x24, 0x30, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x20};
    constexpr std::uint8_t flush[]{0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x81, 0x4C, 0x01, 0x00, 0x00, 0x48, 0x89, 0xD6, 0x48, 0x89, 0xCF};
    constexpr std::uint8_t dirty[]{0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0x81, 0x4C, 0x01, 0x00, 0x00, 0x48, 0x89, 0xCE, 0x89, 0xD7};
    constexpr std::uint8_t alphaOf[]{0xC5, 0xFA, 0x10, 0x97, 0x5C, 0x01, 0x00, 0x00};   // vmovss xmm2, [rdi+0x15C]
    if (base && size >= kWeaponItemTable &&
        std::memcmp(reinterpret_cast<const void*>(base + kReticleTickRva), tick, sizeof(tick)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kReticleFlushRva), flush, sizeof(flush)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kReticleFlushRva + 0x194), alphaOf, sizeof(alphaOf)) == 0 &&
        std::memcmp(reinterpret_cast<const void*>(base + kReticleDirtyRva), dirty, sizeof(dirty)) == 0) {
        reticleBase = base;
        if (!hook(kReticleTickRva, reinterpret_cast<void*>(&ReticleTick), reinterpret_cast<void**>(&originalReticleTick)) ||
            !hook(kReticleFlushRva, reinterpret_cast<void*>(&ReticleFlush), reinterpret_cast<void**>(&originalReticleFlush))) {
            MH_DisableHook(reinterpret_cast<void*>(base + kReticleTickRva));
            reticleBase = 0;
        }
    }
    SHVI_LOG("coop weapons: hiding the game's crosshair %s", reticleBase ? "available" : "unavailable (signature mismatch)");
    SHVI_LOG("coop weapons: gun readiness %s", gunBase ? "available" : "unavailable (signature mismatch)");
    SHVI_LOG("coop weapons: wounded check %s", writheBase ? "available" : "unavailable (signature mismatch)");
    SHVI_LOG("coop weapons: fire rate timing %s", shotBase ? "available" : "unavailable (signature mismatch)");
    if (!base || size < kWeaponItemTable ||
        std::memcmp(reinterpret_cast<const void*>(base + kFindLoadoutRva), find, sizeof(find)) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(base + kApplyLoadoutRva), apply, sizeof(apply)) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(base + kResolveItemRva), resolve, sizeof(resolve)) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(base + kAddWeaponRva), add, sizeof(add)) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(base + kDescribeRva), describe, sizeof(describe)) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(base + kDescribeItemRva), describeItem, sizeof(describeItem)) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(base + kObjectOfRefRva), objectOf, sizeof(objectOf)) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(base + kWeaponOfIdRva), weaponOf, sizeof(weaponOf)) != 0) {
        SHVI_LOG("coop weapons: signature mismatch, exact weapons unavailable");
        return;
    }
    imageBase = base;
    void* const targets[]{reinterpret_cast<void*>(base + kFindLoadoutRva), reinterpret_cast<void*>(base + kApplyLoadoutRva),
                          reinterpret_cast<void*>(base + kAddWeaponRva), reinterpret_cast<void*>(base + kDescribeRva)};
    auto status = MH_CreateHook(targets[0], reinterpret_cast<void*>(&FindLoadout), reinterpret_cast<void**>(&originalFind));
    if (status == MH_OK)
        status = MH_CreateHook(targets[1], reinterpret_cast<void*>(&ApplyLoadout), reinterpret_cast<void**>(&originalApply));
    if (status == MH_OK)
        status = MH_CreateHook(targets[2], reinterpret_cast<void*>(&AddWeapon), reinterpret_cast<void**>(&originalAdd));
    if (status == MH_OK)
        status = MH_CreateHook(targets[3], reinterpret_cast<void*>(&DescribeWeapon), reinterpret_cast<void**>(&originalDescribe));
    for (void* t : targets) if (status == MH_OK) status = MH_EnableHook(t);
    if (status != MH_OK) {
        for (void* t : targets) MH_DisableHook(t);
        imageBase = 0;
        SHVI_LOG("coop weapons: hook failed (%s)", MH_StatusToString(status));
        return;
    }
    SHVI_LOG("coop weapons: exact weapons available");
}

void Disable() {
    if (originalInWrithe) MH_DisableHook(reinterpret_cast<void*>(writheBase + kInWritheRva));
    if (soundBase)
        for (const auto rva : {kPullTriggerRva, kStillFiringRva, kLoopShotRva, kShotSoundRva, kSoundFlagsRva}) MH_DisableHook(reinterpret_cast<void*>(soundBase + rva));
    if (reticleBase) {
        MH_DisableHook(reinterpret_cast<void*>(reticleBase + kReticleTickRva));
        MH_DisableHook(reinterpret_cast<void*>(reticleBase + kReticleFlushRva));
    }
    if (!imageBase) return;
    MH_DisableHook(reinterpret_cast<void*>(imageBase + kFindLoadoutRva));
    MH_DisableHook(reinterpret_cast<void*>(imageBase + kApplyLoadoutRva));
    MH_DisableHook(reinterpret_cast<void*>(imageBase + kAddWeaponRva));
    MH_DisableHook(reinterpret_cast<void*>(imageBase + kDescribeRva));
    imageBase = 0;
}
}  // namespace coop_weapon_bridge
