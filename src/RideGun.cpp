#include "pch.h"

#include "RideGun.h"

#include "GameIDs.h"
#include "Gunfire.h"
#include "NiBasis.h"
#include "RideGunRules.h"

#include "fusionframework/Projectiles.h"

#include <mutex>
#include <unordered_map>

namespace vehicles::ridegun {
namespace {
constexpr std::uint32_t kRightHand = 0;

// Main thread only.
struct Rider {
    float sinceShot = 1e3F;
    // Seconds left of a reload; 0 = none.
    float reload = 0;
    bool held = false;
    // An automatic's looping attack sound is on.
    bool looping = false;
};
std::unordered_map<std::uint32_t, Rider> riders;
// Where each raised pistol aims (world), for the aim listener, which any thread may run.
std::mutex aimLock;
std::unordered_map<std::uint32_t, Vec3> aims;
RE::BGSKeyword* pistolKeyword = nullptr;

const RE::TESObjectWEAP::InstanceData* DataOf(const RE::BGSObjectInstance& item)
{
    auto* weapon = item.object ? item.object->As<RE::TESObjectWEAP>() : nullptr;
    if (!weapon) return nullptr;
    return item.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(item.instanceData.get()) : &weapon->weaponData;
}

// The right hand's weapon if it is a pistol: FO4's WeaponTypePistol, on the form or put on the instance by its grip.
std::optional<RE::BGSObjectInstance> PistolOf(RE::Actor& rider)
{
    auto* process = rider.currentProcess ? rider.currentProcess->middleHigh : nullptr;
    if (!process || !pistolKeyword) return std::nullopt;
    RE::BSAutoLock guard(process->equippedItemsLock);
    for (const auto& item : process->equippedItems) {
        if (item.equipIndex.index != kRightHand) continue;
        const auto* data = DataOf(item.item);
        const auto* keywords = item.item.object ? item.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (data && data->type.get() == RE::WEAPON_TYPE::kGun &&
            static_cast<const RE::BGSKeywordForm*>(keywords)->HasKeyword(pistolKeyword, item.item.instanceData.get()))
            return item.item;
    }
    return std::nullopt;
}

// A holstered weapon stays on the hand's WEAPON bone, which the engine hides; shown here while the pistol is up.
void Show(RE::Actor& rider, bool shown)
{
    static const RE::BSFixedString kWeaponBone{"WEAPON"};
    for (const bool first : {false, true}) {
        auto* root = rider.Get3D(first);
        auto* bone = root ? root->GetObjectByName(kWeaponBone) : nullptr;
        if (bone && bone->GetAppCulled() == shown) bone->SetAppCulled(!shown);
    }
}

// The engine stops an automatic's looping attack sound only when the hand leaves its automatic fire, which a rider's
// shots never enter: it played on after the trigger let go.
void StopLoop(RE::Actor& rider)
{
    static REL::Relocation<void (*)(RE::EquippedWeaponData*)> stop{ids::StopLoopingFireSounds};
    auto* process = rider.currentProcess ? rider.currentProcess->middleHigh : nullptr;
    if (!process) return;
    RE::BSAutoLock guard(process->equippedItemsLock);
    for (auto& item : process->equippedItems)
        if (item.equipIndex.index == kRightHand && item.data && item.item.object && item.item.object->Is(RE::ENUM_FORM_ID::kWEAP))
            stop(static_cast<RE::EquippedWeaponData*>(item.data.get()));
}

bool IsPlayer(const RE::Actor& rider) { return &rider == RE::PlayerCharacter::GetSingleton(); }

// Rounds a reload puts in the magazine: the player's from what they carry (a round in the magazine is still in the
// inventory), as a companion's whose shots take their own rounds (the engine's rule); any other NPC's whole.
std::uint32_t Refill(RE::Actor& rider, const RE::BGSObjectInstance& pistol, const RE::TESObjectWEAP::InstanceData& data)
{
    static REL::Relocation<bool (*)(RE::Actor*, const RE::BGSObjectInstance&)> takesRounds{ids::ActorShouldUseAmmo};
    if (!IsPlayer(rider) && !takesRounds(&rider, pistol)) return data.ammoCapacity;
    return std::min<std::uint32_t>(data.ammoCapacity, rider.GetInventoryObjectCount(data.ammo));
}

std::uint32_t Rounds(RE::Actor& rider) { return rider.GetCurrentAmmoCount(RE::BGSEquipIndex{kRightHand}); }

// The pistol's own shot: TESObjectWEAP::Fire, with Aim below pointing it.
void Fire(RE::Actor& rider, const RE::BGSObjectInstance& pistol)
{
    using FireFn = void (*)(const RE::BGSObjectInstance&, RE::TESObjectREFR*, RE::BGSEquipIndex, RE::TESAmmo*, RE::AlchemyItem*);
    static REL::Relocation<FireFn> fire{RE::ID::TESObjectWEAP::Fire};
    // PlayerCharacter::UseAmmo starts the engine's reload when the magazine runs dry, on a seated, holstered player;
    // Trigger reloads instead.
    auto* player = IsPlayer(rider) ? RE::PlayerCharacter::GetSingleton() : nullptr;
    const bool autoReload = player && player->autoReload;
    if (player) player->autoReload = false;
    fire(pistol, &rider, RE::BGSEquipIndex{kRightHand}, nullptr, nullptr);
    if (player) player->autoReload = autoReload;
}

// After the engine's aim (Projectile::SetOriginAndDirection, also run every frame for a beam): a raised pistol's shot
// leaves its muzzle toward the rider's aim. The engine would aim the player's along the camera from the crosshair's
// target and a seated NPC's at a combat aim it has none of.
bool Aim(RE::ProjectileLaunchData& data, bool aimed)
{
    if (!data.shooter || data.equipIndex.index != kRightHand) return aimed;
    std::optional<Vec3> at;
    {
        const std::scoped_lock guard(aimLock);
        if (const auto found = aims.find(data.shooter->GetFormID()); found != aims.end()) at = found->second;
    }
    if (!at) return aimed;
    const Vec3 way = Unit(*at - ToVec(data.origin));
    data.zAngle = Heading(way);
    data.xAngle = -std::asin(std::clamp(way.z, -1.0F, 1.0F));
    // The pistol is held beside the vehicle's own collision.
    data.ignoreNearCollisions = true;
    return true;
}
}

void Install()
{
    static bool installed = false;
    if (std::exchange(installed, true)) return;
    pistolKeyword = RE::TESDataHandler::GetSingleton()->LookupForm<RE::BGSKeyword>(0x04A0A0, "Fallout4.esm");
    if (!pistolKeyword || !fusionframework::projectiles::AfterAim(100, &Aim))
        spdlog::error("vehicles: no pistol keyword or projectile aim; riders cannot fire their own guns");
}

std::optional<Vec3> Raise(RE::Actor& rider, std::optional<Vec3> target, Vec3 from, Vec3 forward, Vec3 right, float delta)
{
    const auto pistol = target ? PistolOf(rider) : std::nullopt;
    if (!pistol) {
        Release(rider);
        return std::nullopt;
    }
    const auto id = rider.GetFormID();
    auto& r = riders[id];
    r.sinceShot += delta;
    if (r.reload > 0 && (r.reload -= delta) <= 0) {
        r.reload = 0;
        if (const auto* data = DataOf(*pistol)) rider.SetCurrentAmmoCount(RE::BGSEquipIndex{kRightHand}, Refill(rider, *pistol, *data));
    }
    Show(rider, true);
    const Vec3 toward = *target - from;
    const Vec3 at = from + AimWithin(toward, forward, right) * std::max(toward.Length(), 1.0F);
    const std::scoped_lock guard(aimLock);
    aims[id] = at;
    return at;
}

void Trigger(RE::Actor& rider, bool held)
{
    const auto found = riders.find(rider.GetFormID());
    if (found == riders.end()) return;
    auto& r = found->second;
    const bool pressed = held && !r.held;
    r.held = held;
    const auto pistol = PistolOf(rider);
    const auto* data = pistol ? DataOf(*pistol) : nullptr;
    if (!data || !held || r.reload > 0) {
        if (std::exchange(r.looping, false)) StopLoop(rider);
        return;
    }
    const bool automatic = data->flags.any(RE::WEAPON_FLAGS::kAutomatic);
    if ((!automatic && !pressed) || r.sinceShot < ShotInterval(data->attackDelaySec, data->speed, automatic)) return;
    if (data->ammo && Rounds(rider) == 0) {
        if (pressed) gunfire::PlaySoundAt(data->attackFailSound, rider.data.location, rider.IsPlayerRef());
        if (Refill(rider, *pistol, *data) > 0) r.reload = kReloadSeconds;
        if (std::exchange(r.looping, false)) StopLoop(rider);
        return;
    }
    Fire(rider, *pistol);
    r.sinceShot = 0;
    r.looping = automatic;
    if (data->ammo && Rounds(rider) == 0 && Refill(rider, *pistol, *data) > 0) {
        r.reload = kReloadSeconds;
        if (std::exchange(r.looping, false)) StopLoop(rider);
    }
}

void Release(RE::Actor& rider)
{
    const auto id = rider.GetFormID();
    const auto found = riders.find(id);
    if (found == riders.end()) return;
    if (found->second.looping) StopLoop(rider);
    riders.erase(found);
    {
        const std::scoped_lock guard(aimLock);
        aims.erase(id);
    }
    if (!rider.GetWeaponMagicDrawn()) Show(rider, false);
}
}
