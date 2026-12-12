#include "pch.h"

#include "Gunfire.h"
#include "GameIDs.h"
#include "NiBasis.h"

namespace vehicles::gunfire {
namespace {
// Projectile::Launch's argument (ProjectileLaunchData; the OG and AE Launch bodies read the same offsets).
// Defaults are ProjectileLaunchData's constructor's.
struct LaunchData {
    RE::NiPoint3 origin;
    RE::NiPoint3 contactNormal;
    RE::BGSProjectile* projectile = nullptr;
    RE::TESObjectREFR* shooter = nullptr;
    void* combatController = nullptr;
    RE::BGSObjectInstance weapon{nullptr, nullptr};
    RE::TESAmmo* ammo = nullptr;
    std::uint32_t equipIndex = 0xFFFF'FFFF;
    float angleZ = 0, angleX = 0, angleY = 0;
    RE::TESObjectREFR* homingTarget = nullptr;
    RE::TESObjectCELL* cell = nullptr;
    void* spell = nullptr;
    std::uint32_t castingSource = 4;
    void* poison = nullptr;
    std::int32_t area = 0;
    float power = 1.0F, scale = 1.0F, coneOfFireRadiusMult = 1.0F;
    std::int32_t targetLimb = -1;
    bool alwaysHit = false, noDamageOutsideCombat = false, autoAim = false, useOrigin = false, deferInitialization = false,
         tracer = false, forceConeOfFire = false, intentionalMiss = false, allow3D = true, penetrates = false, ignoreNearCollisions = false;
};
static_assert(sizeof(LaunchData) == 160 && offsetof(LaunchData, weapon) == 48 && offsetof(LaunchData, equipIndex) == 72);
static_assert(offsetof(LaunchData, cell) == 96 && offsetof(LaunchData, area) == 128 && offsetof(LaunchData, alwaysHit) == 148);
static_assert(offsetof(LaunchData, allow3D) == 156 && offsetof(LaunchData, ignoreNearCollisions) == 158);
}

void Launch(RE::TESObjectWEAP& weapon, RE::BGSProjectile& projectile, RE::TESObjectREFR& shooter, RE::TESObjectCELL* cell, Vec3 origin,
    Vec3 direction, std::optional<float> speed)
{
    auto& data = weapon.weaponData;
    LaunchData launch;
    launch.origin = ToNi(origin);
    launch.projectile = &projectile;
    launch.shooter = &shooter;
    launch.weapon = RE::BGSObjectInstance{&weapon, nullptr};
    launch.ammo = data.ammo;
    launch.equipIndex = 0;
    launch.angleZ = Heading(direction);
    launch.angleX = -std::asin(std::clamp(direction.z, -1.0F, 1.0F));
    launch.cell = cell;
    launch.useOrigin = true;
    launch.ignoreNearCollisions = true;
    using LaunchFn = std::uint32_t* (*)(std::uint32_t*, const LaunchData&);
    static REL::Relocation<LaunchFn> launchProjectile{ids::ProjectileLaunch};
    RE::ObjectRefHandle handle;
    static_assert(sizeof(handle) == sizeof(std::uint32_t));
    launchProjectile(reinterpret_cast<std::uint32_t*>(&handle), launch);
    // Projectile::CalcVelocityVector makes the velocity the PROJ's speed x speedMult along the launch angles; both are
    // set, so the shot moves at `speed` whether or not the engine works it out again.
    // shortcut: assumes a missile keeps a velocity set after launch; revisit if shots stop at the PROJ's own speed.
    const auto shot = handle.get();
    if (auto* p = shot ? shot->As<RE::Projectile>() : nullptr; p && speed && projectile.data.speed > 0) {
        p->speedMult = *speed / projectile.data.speed;
        p->velocity = ToNi(direction * *speed);
    }
    spdlog::debug("vehicles: fired {:08X} (projectile {:X})", projectile.GetFormID(), shot ? shot->GetFormID() : 0);
}

Vec3 CameraPoint(float distance)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!camera || !camera->cameraRoot) return kForward * distance;
    const auto& view = camera->cameraRoot->world;
    return ToVec(view.translate) + FromNi(view.rotate).c1 * distance;
}

namespace {
constexpr std::uint64_t Layer(RE::COL_LAYER layer) { return 1ULL << std::to_underlying(layer); }
constexpr std::uint64_t kGroundLayers = Layer(RE::COL_LAYER::kTerrain) | Layer(RE::COL_LAYER::kGround);

std::optional<float> PickLayers(RE::TESObjectCELL* cell, Vec3 start, Vec3 end, std::uint64_t layers)
{
    const auto hit = PickBody(cell, start, end, layers);
    return hit ? std::optional(hit->first) : std::nullopt;
}
}

std::optional<std::pair<float, std::uint32_t>> PickBody(RE::TESObjectCELL* cell, Vec3 start, Vec3 end, std::uint64_t layers)
{
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    auto* np = world ? world->m_worldNP.get() : nullptr;
    if (!np) return std::nullopt;
    const float length = (end - start).Length();
    if (!(length > 0.0F)) return std::nullopt;
    constexpr int kMostStrays = 8;
    constexpr float kPast = 0.5F;
    float from = 0.0F;  // how far along the whole line this pick starts, game units
    for (int i = 0; i <= kMostStrays && from < length; ++i) {
        RE::bhkPickData pick;
        pick.SetStartEnd(ToNi(start + (end - start) * (from / length)), ToNi(end));
        pick.allowFailedPicks = false;
        pick.customCollideLayers = layers;
        (void)cell->Pick(pick);
        // The pick's fraction is over the ray length, which is in castQuery's direction.w.
        const float rayLength = pick.castQuery.m_ray.m_direction.w;
        if (pick.pickFailed || !pick.result.hitResult.val() || !std::isfinite(rayLength) || rayLength <= 0.0F) return std::nullopt;
        const float fraction = pick.result.fraction.val() / rayLength;
        if (!std::isfinite(fraction) || fraction < 0.0F || fraction > 1.0F) return std::nullopt;
        const float along = from + (length - from) * fraction;
        const std::uint32_t id = pick.result.hitBodyInfo.bodyId.m_value;
        const auto& bodies = np->m_bodyManager.m_bodies;
        if (id >= static_cast<std::uint32_t>(bodies.size()) || LayerIn(layers, bodies[id].m_collisionFilterInfo))
            return std::pair{along / length, id};
        from = along + kPast;
    }
    return std::nullopt;
}

std::optional<float> Pick(RE::TESObjectCELL* cell, Vec3 start, Vec3 end, bool keyframed, bool props, bool trees)
{
    std::uint64_t layers = kGroundLayers | Layer(RE::COL_LAYER::kStatic);
    if (trees) layers |= Layer(RE::COL_LAYER::kTrees);
    if (props) layers |= Layer(RE::COL_LAYER::kProps);
    if (keyframed) layers |= Layer(RE::COL_LAYER::kAnimStatic);
    return PickLayers(cell, start, end, layers);
}

std::optional<float> PickGround(RE::TESObjectCELL* cell, Vec3 start, Vec3 end) { return PickLayers(cell, start, end, kGroundLayers); }

// The camera sits far behind and above the guns, so a fixed point down its line (underground when looking down) put
// the rounds hundreds of units short of the crosshair.
// shortcut: static surfaces only; an actor in the way is passed and the rounds meet the line at the ground just
// behind it. Add actor layers if fliers or close targets show the gap.
Vec3 SightPoint(RE::TESObjectCELL* cell, Vec3 guns, float range, bool keyframed)
{
    const Vec3 eye = CameraPoint(0.0F), look = (CameraPoint(range) - eye) * (1.0F / range);
    const auto line = SightLineOf(eye, look, guns, range);
    const auto hit = Pick(cell, line.start, line.end, keyframed);
    std::optional<float> ground;
    if (!hit && look.z < 0)
        if (const auto below = Pick(cell, guns, guns - kUp * range, keyframed)) ground = guns.z - range * *below;
    return SightTarget(line, look, guns, range, hit, ground);
}

void PlaySoundAt(RE::BGSSoundDescriptorForm* sound, const RE::NiPoint3& at)
{
    auto* audio = RE::BSAudioManager::GetSingleton();
    RE::BSSoundHandle handle;
    if (!sound || !audio || !audio->GetSoundHandle(handle, sound, 0.0F, 0x10)) return;
    handle.SetPosition(at);
    handle.Play();
}

RE::BSSoundHandle StartSound(RE::BGSSoundDescriptorForm* sound, RE::NiAVObject* follow)
{
    RE::BSSoundHandle handle;
    auto* audio = RE::BSAudioManager::GetSingleton();
    if (!sound || !audio || !audio->GetSoundHandle(handle, sound, 0.0F, 0x10)) return handle;
    if (follow) {
        handle.SetPosition(follow->world.translate);
        handle.SetObjectToFollow(follow);
    }
    handle.Play();
    return handle;
}

// BGSSoundDescriptor::DoGetIsLoop, vfunc 9 of the standard, compound and auto-weapon sound defs on OG and AE.
bool Loops(const RE::BGSSoundDescriptorForm* sound)
{
    const auto* impl = sound ? sound->impl : nullptr;
    if (!impl) return false;
    using IsLoop = bool (*)(const RE::BGSSoundDescriptor*);
    return reinterpret_cast<IsLoop>((*reinterpret_cast<void* const* const*>(impl))[9])(impl);
}
}
