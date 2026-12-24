#include "pch.h"

#include "RideGun.h"

#include "GameIDs.h"
#include "Gunfire.h"
#include "NiBasis.h"
#include "RideGunRules.h"

#include "fusionframework/FormLookup.h"
#include "fusionframework/Projectiles.h"

#include <mutex>
#include <unordered_map>

namespace vehicles::ridegun {
namespace {
constexpr std::uint32_t kRightHand = 0;

// Main thread only.
struct Rider {
    const RE::TESObjectWEAP::InstanceData* equipped = nullptr;
    std::uint32_t loaded = 0;
    float sinceShot = 1e3F;
    // Seconds left of a reload; 0 = none. What a whole one takes.
    float reload = 0, reloadSeconds = kReloadSeconds;
    // A two-handed gun's; none = a pistol.
    std::optional<longgun::Hold> stock;
    bool bolt = false;
    bool held = false;
    // An automatic's looping attack sound is on.
    bool looping = false;
};
std::unordered_map<std::uint32_t, Rider> riders;
// Where each raised gun aims (world), for the aim listener, which any thread may run.
std::mutex aimLock;
std::unordered_map<std::uint32_t, Vec3> aims;

const RE::TESObjectWEAP::InstanceData* DataOf(const RE::BGSObjectInstance& item)
{
    auto* weapon = item.object ? item.object->As<RE::TESObjectWEAP>() : nullptr;
    if (!weapon) return nullptr;
    return item.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(item.instanceData.get()) : &weapon->weaponData;
}

// A keyword on the gun's form, or put on its instance by a part (its grip makes a pipe gun a pistol or a rifle).
bool Has(const RE::BGSObjectInstance& item, std::uint32_t keyword, std::string_view plugin = longgun::kFallout4)
{
    const auto* form = fusionframework::forms::LookupForm<RE::BGSKeyword>(keyword, plugin);
    return form && static_cast<const RE::BGSKeywordForm*>(item.object->As<RE::TESObjectWEAP>())->HasKeyword(form, item.instanceData.get());
}

longgun::Traits TraitsOf(const RE::BGSObjectInstance& item)
{
    longgun::Traits t;
    const auto* data = DataOf(item);
    if (!data || data->type.get() != RE::WEAPON_TYPE::kGun) return t;
    t.gun = true;
    t.pistol = Has(item, 0x04A0A0);  // WeaponTypePistol
    if (t.pistol) return t;
    t.pistolGrip = Has(item, 0x01F948) || Has(item, 0x099831);  // AnimsGripPistol, AnimsLaserGripPistol
    t.heavy = Has(item, 0x04A0A3) || Has(item, 0x0AA937);  // WeaponTypeHeavyGun, AnimsGripShoulderFired
    t.explosive = Has(item, 0x04C922);  // WeaponTypeExplosive
    const auto* projectile = data->rangedData && data->rangedData->overrideProjectile ? data->rangedData->overrideProjectile
        : data->ammo ? data->ammo->data.projectile : nullptr;
    if (projectile && (projectile->data.flags & std::to_underlying(RE::BGSProjectile::BGSProjectileFlags::kExplosion)) && projectile->data.explosionType) {
        const auto& blast = projectile->data.explosionType->data;
        if (blast.damage > 0) t.blast = blast.outerRadius;
    }
    return t;
}

// The right hand's weapon and what it is to someone in a seat.
std::pair<std::optional<RE::BGSObjectInstance>, longgun::Kind> GunOf(RE::Actor& rider)
{
    auto* process = rider.currentProcess ? rider.currentProcess->middleHigh : nullptr;
    if (!process) return {std::nullopt, longgun::Kind::kNone};
    RE::BSAutoLock guard(process->equippedItemsLock);
    for (const auto& item : process->equippedItems) {
        if (item.equipIndex.index != kRightHand) continue;
        if (const auto kind = longgun::KindOf(TraitsOf(item.item)); kind != longgun::Kind::kNone) return {item.item, kind};
    }
    return {std::nullopt, longgun::Kind::kNone};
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
std::uint32_t Refill(RE::Actor& rider, const RE::BGSObjectInstance& gun, const RE::TESObjectWEAP::InstanceData& data)
{
    static REL::Relocation<bool (*)(RE::Actor*, const RE::BGSObjectInstance&)> takesRounds{ids::ActorShouldUseAmmo};
    if (!IsPlayer(rider) && !takesRounds(&rider, gun)) return data.ammoCapacity;
    return std::min<std::uint32_t>(data.ammoCapacity, rider.GetInventoryObjectCount(data.ammo));
}

std::uint32_t Rounds(RE::Actor& rider) { return rider.GetCurrentAmmoCount(RE::BGSEquipIndex{kRightHand}); }

// The gun's own shot: TESObjectWEAP::Fire, with Aim below pointing it.
void Fire(RE::Actor& rider, const RE::BGSObjectInstance& gun)
{
    using FireFn = void (*)(const RE::BGSObjectInstance&, RE::TESObjectREFR*, RE::BGSEquipIndex, RE::TESAmmo*, RE::AlchemyItem*);
    static REL::Relocation<FireFn> fire{RE::ID::TESObjectWEAP::Fire};
    // PlayerCharacter::UseAmmo starts the engine's reload when the magazine runs dry, on a seated, holstered player;
    // Trigger reloads instead.
    auto* player = IsPlayer(rider) ? RE::PlayerCharacter::GetSingleton() : nullptr;
    const bool autoReload = player && player->autoReload;
    if (player) player->autoReload = false;
    fire(gun, &rider, RE::BGSEquipIndex{kRightHand}, nullptr, nullptr);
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
    if (!fusionframework::projectiles::AfterAim(100, &Aim)) spdlog::error("vehicles: no projectile aim; riders cannot fire their own guns");
}

longgun::Kind Carried(RE::Actor& rider) { return GunOf(rider).second; }

std::optional<Vec3> Raise(RE::Actor& rider, std::optional<Vec3> target, Vec3 from, Vec3 forward, Vec3 right, float delta, bool bothHands)
{
    const auto [gun, kind] = target ? GunOf(rider) : std::pair{std::optional<RE::BGSObjectInstance>{}, longgun::Kind::kNone};
    if (!gun || (kind == longgun::Kind::kLong && !bothHands)) {
        Release(rider);
        return std::nullopt;
    }
    const auto id = rider.GetFormID();
    auto& r = riders[id];
    const auto* data = DataOf(*gun);
    if (r.equipped != data) {
        r = {};
        r.equipped = data;
        if (data->ammo) r.loaded = std::min(Rounds(rider), Refill(rider, *gun, *data));
        if (kind == longgun::Kind::kLong) {
            r.stock = longgun::HoldOf([&](std::uint32_t keyword, const char* plugin) { return Has(*gun, keyword, plugin); });
            r.bolt = data->flags.any(RE::WEAPON_FLAGS::kBoltAction);
            r.reloadSeconds = longgun::ReloadSeconds(data->rangedData ? data->rangedData->reloadSeconds : 0.0F, data->reloadSpeed);
        }
        spdlog::debug("vehicles: {:08X} raised {} {:08X}, {}/{} loaded", id, r.stock ? "long gun" : "pistol", gun->object->GetFormID(), r.loaded, data->ammoCapacity);
    }
    r.sinceShot += delta;
    if (r.reload > 0 && (r.reload -= delta) <= 0) {
        r.reload = 0;
        r.loaded = Refill(rider, *gun, *data);
        rider.SetCurrentAmmoCount(RE::BGSEquipIndex{kRightHand}, r.loaded);
        spdlog::debug("vehicles: {:08X} reloaded, {}/{} loaded", id, r.loaded, data->ammoCapacity);
    }
    Show(rider, true);
    const Vec3 toward = *target - from;
    const Vec3 at = from + AimWithin(toward, forward, right, r.stock ? longgun::kReach : kArmReach) * std::max(toward.Length(), 1.0F);
    const std::scoped_lock guard(aimLock);
    aims[id] = at;
    return at;
}

void Trigger(RE::Actor& rider, bool held, bool reload)
{
    const auto found = riders.find(rider.GetFormID());
    if (found == riders.end()) return;
    auto& r = found->second;
    const bool pressed = held && !r.held;
    r.held = held;
    const auto gun = GunOf(rider).first;
    const auto* data = gun ? DataOf(*gun) : nullptr;
    const bool ready = data && data == r.equipped && r.reload <= 0;
    if ((!ready || !held) && std::exchange(r.looping, false)) StopLoop(rider);
    if (!ready || (!held && !reload)) return;
    const auto startReload = [&] {
        if (!data->ammo || !Reloads(r.loaded, Refill(rider, *gun, *data), reload)) return false;
        if (std::exchange(r.looping, false)) StopLoop(rider);
        r.reload = r.reloadSeconds;
        spdlog::debug("vehicles: {:08X} reloading, {}/{} loaded", rider.GetFormID(), r.loaded, data->ammoCapacity);
        return true;
    };
    if (reload && startReload()) return;
    if (!held) return;
    const bool automatic = data->flags.any(RE::WEAPON_FLAGS::kAutomatic);
    if ((!automatic && !pressed) || r.sinceShot < longgun::ShotInterval(data->attackDelaySec, data->speed, automatic, r.bolt)) return;
    if (data->ammo) r.loaded = std::min(r.loaded, Refill(rider, *gun, *data));
    if (data->ammo && r.loaded == 0) {
        if (!startReload() && pressed) gunfire::PlaySoundAt(data->attackFailSound, rider.data.location, rider.IsPlayerRef());
        if (std::exchange(r.looping, false)) StopLoop(rider);
        return;
    }
    Fire(rider, *gun);
    // PlayerCharacter::UseAmmo may report the entire reserve as loaded after a holstered shot.
    if (data->ammo) {
        --r.loaded;
        if (Rounds(rider) != r.loaded) rider.SetCurrentAmmoCount(RE::BGSEquipIndex{kRightHand}, r.loaded);
    }
    spdlog::debug("vehicles: {:08X} fired {:08X} from the saddle, {} rounds", rider.GetFormID(), gun->object->GetFormID(), r.loaded);
    r.sinceShot = 0;
    r.looping = automatic;
    if (data->ammo && r.loaded == 0) startReload();
}

void Carry(RE::Actor& rider, bool shown)
{
    if (!rider.GetWeaponMagicDrawn()) Show(rider, shown);
}

ShotMotion Motion(const RE::Actor& rider, bool first)
{
    const auto found = riders.find(rider.GetFormID());
    if (found == riders.end()) return {};
    const auto& r = found->second;
    auto pose = FiringPose(r.sinceShot, first);
    if (r.reload > 0) {
        const auto move = ReloadPose(r.reload, first);
        pose.back += move.back;
        pose.lift += move.lift;
        pose.pitch += move.pitch;
        pose.roll = move.roll;
    }
    return pose;
}

std::optional<longgun::Hold> Stock(const RE::Actor& rider)
{
    const auto found = riders.find(rider.GetFormID());
    return found == riders.end() ? std::nullopt : found->second.stock;
}

longgun::Motion Handling(const RE::Actor& rider)
{
    const auto found = riders.find(rider.GetFormID());
    if (found == riders.end()) return {};
    const auto& r = found->second;
    return longgun::MotionAt(r.sinceShot, r.bolt, r.reload, r.reloadSeconds);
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
