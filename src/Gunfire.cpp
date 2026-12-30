#include "pch.h"

#include "Gunfire.h"
#include "GameIDs.h"
#include "NiBasis.h"

// What BSAudioManager::GetSoundHandle has a sound descriptor fill in, one for each layer of a compound sound (OG and AE).
class RE::BSISoundDescriptor::Resolution {
public:
    std::byte file[0x14];
    // The low three bits: 1 placed by direction, 2 neither placed nor faded, 4 faded by distance alone.
    std::uint32_t flags;
    void* playback;
    const RE::BSISoundOutputModel* output;
    std::byte rest[0x30];
};
static_assert(sizeof(RE::BSISoundDescriptor::Resolution) == 0x58);

namespace vehicles::gunfire {
// The copy keeps the distance fade, reverb and level and puts half of every channel of a file in each front speaker: what
// the original's panning gives a sound dead ahead on two speakers.
const RE::BSISoundOutputModel* RiddenModel(const RE::BSISoundOutputModel* output)
{
    if (!output || !output->DoGetUsesHRTF()) return output;
    // SpeakerArrays: a mono file's speaker percentages, then a stereo file's left and right channels'.
    static std::uint8_t both[3][8]{{50, 50}, {50, 50}, {50, 50}};
    struct alignas(RE::BGSSoundOutput) Copy {
        std::byte bytes[sizeof(RE::BGSSoundOutput)];
    };
    // Sounds keep a pointer to theirs, so none is ever freed.
    static std::unordered_map<const RE::BSISoundOutputModel*, std::unique_ptr<Copy>> copies;
    auto& copy = copies[output];
    if (!copy) {
        copy = std::make_unique<Copy>();
        std::memcpy(copy.get(), static_cast<const RE::BGSSoundOutput*>(output), sizeof(Copy));
        auto* model = reinterpret_cast<RE::BGSSoundOutput*>(copy.get());
        model->speakerOutputArrays = reinterpret_cast<RE::BGSSoundOutput::SpeakerArrays*>(both);
        model->mode = static_cast<RE::BGSSoundOutput::SPEAKER_OUTPUT_MODE>(1);  // by the arrays, not by direction
    }
    return reinterpret_cast<const RE::BGSSoundOutput*>(copy.get());
}

namespace {
// A sound as its own record resolves it, but for the direction. BSSoundHandle::SetOutputModel would do for a plain
// sound, but gives every layer of a compound one the same model.
class RiddenSound final : public RE::BSISoundDescriptor {
public:
    explicit RiddenSound(const RE::BSISoundDescriptor& sound) : sound(sound) {}

    bool DoResolve(Resolution& resolution, float distance, ExtraResolutionData* data) const override
    {
        if (!sound.DoResolve(resolution, distance, data)) return false;
        Unplace(resolution);
        return true;
    }
    bool DoMultiResolve(RE::BSScrapArray<Resolution>& resolutions, ExtraResolutionData* data) const override
    {
        if (!sound.DoMultiResolve(resolutions, data)) return false;
        for (auto& resolution : resolutions) Unplace(resolution);
        return true;
    }
    bool DoAudibilityTest(float distance) const override { return sound.DoAudibilityTest(distance); }
    bool DoGetMultiResolves() const override { return sound.DoGetMultiResolves(); }

private:
    static void Unplace(Resolution& resolution)
    {
        if (!(resolution.flags & 1) || !resolution.output) return;
        resolution.flags = (resolution.flags & ~7U) | 4;
        resolution.output = RiddenModel(resolution.output);
    }

    const RE::BSISoundDescriptor& sound;
};

// The output models of a sound's layers, resolved as the engine does. It resolves to nothing, so no sound is made.
class LayerModels final : public RE::BSISoundDescriptor {
public:
    explicit LayerModels(const RE::BSISoundDescriptor& sound) : sound(sound) {}

    bool DoResolve(Resolution& resolution, float distance, ExtraResolutionData* data) const override
    {
        if (sound.DoResolve(resolution, distance, data)) models.push_back(resolution.output);
        return false;
    }
    bool DoMultiResolve(RE::BSScrapArray<Resolution>& resolutions, ExtraResolutionData* data) const override
    {
        if (sound.DoMultiResolve(resolutions, data))
            for (const auto& resolution : resolutions) models.push_back(resolution.output);
        return false;
    }
    bool DoAudibilityTest(float distance) const override { return sound.DoAudibilityTest(distance); }
    bool DoGetMultiResolves() const override { return sound.DoGetMultiResolves(); }

    // The loudest layer's volume: a layer can be one for far away alone, and the engine keeps them in no order.
    float VolumeAt(float distance) const
    {
        using Fn = float (*)(const RE::BSISoundOutputModel::BSIAttenuationCharacteristics*, float);
        static REL::Relocation<Fn> volume{ids::SoundVolumeFromDistance};
        float loudest = 0.0F;
        for (const auto* model : models) {
            const auto* fade = model && model->DoGetAttenuatesWithDistance() ? model->DoGetAttenuation() : nullptr;
            loudest = std::max(loudest, fade ? volume(fade, distance) : 1.0F);
        }
        return loudest;
    }

private:
    const RE::BSISoundDescriptor& sound;
    mutable std::vector<const RE::BSISoundOutputModel*> models;
};

void SetVolume(RE::BSSoundHandle& voice, float volume)
{
    static REL::Relocation<bool (*)(RE::BSSoundHandle*, float)> set{ids::SoundSetVolume};
    set(&voice, volume);
}

void SetFollowsListener(RE::BSSoundHandle& voice, bool on)
{
    static REL::Relocation<void (*)(RE::BSSoundHandle*, bool)> set{ids::SoundSetFollowsListener};
    set(&voice, on);
}

bool HandleFor(RE::BSSoundHandle& handle, RE::BGSSoundDescriptorForm* sound, bool ridden)
{
    auto* audio = RE::BSAudioManager::GetSingleton();
    if (!sound || !audio) return false;
    if (!ridden) return audio->GetSoundHandle(handle, sound, 0.0F, 0x10);
    RiddenSound unplaced{*sound};
    return audio->GetSoundHandle(handle, &unplaced, 0.0F, 0x10);
}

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

RE::ObjectRefHandle Launch(RE::TESObjectWEAP& weapon, RE::BGSProjectile& projectile, RE::TESObjectREFR& shooter, RE::TESObjectCELL* cell, Vec3 origin,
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
    return handle;
}

Vec3 CameraPoint(float distance)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!camera || !camera->cameraRoot) return kForward * distance;
    const auto& view = camera->cameraRoot->world;
    return ToVec(view.translate) + FromNi(view.rotate).c1 * distance;
}

namespace {
struct SpawnExplosionData {
    RE::BGSExplosion* explosion = nullptr;
    RE::TESObjectCELL* cell = nullptr;
    RE::TESObjectREFR* owner = nullptr;
    RE::TESObjectREFR* exploded = nullptr;
    RE::TESObjectREFR* spawner = nullptr;
    void* spell = nullptr;
    void* effect = nullptr;
    void* caster = nullptr;
    RE::NiPoint3 origin;
    alignas(16) RE::NiMatrix3 rotation;
    float scale = 1.0F;
};
static_assert(offsetof(SpawnExplosionData, origin) == 0x40);
static_assert(offsetof(SpawnExplosionData, rotation) == 0x50);
static_assert(offsetof(SpawnExplosionData, scale) == 0x80);
static_assert(sizeof(SpawnExplosionData) == 0x90);
}

void Explode(RE::BGSExplosion& explosion, RE::TESObjectCELL& cell, RE::TESObjectREFR* owner, RE::TESObjectREFR* spawner, Vec3 at, const Basis& facing)
{
    SpawnExplosionData data;
    data.explosion = &explosion;
    data.cell = &cell;
    data.owner = owner;
    data.spawner = spawner;
    data.origin = ToNi(at);
    data.rotation = ToNi(facing);
    static REL::Relocation<RE::Explosion* (*)(SpawnExplosionData&)> spawn{ids::SpawnExplosion};
    spawn(data);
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

std::optional<std::pair<float, std::uint32_t>> PickBody(RE::TESObjectCELL* cell, Vec3 start, Vec3 end, std::uint64_t layers, Vec3* normal)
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
        if (id >= static_cast<std::uint32_t>(bodies.size()) || LayerIn(layers, bodies[id].m_collisionFilterInfo)) {
            if (normal) *normal = {pick.result.normal.x, pick.result.normal.y, pick.result.normal.z};
            return std::pair{along / length, id};
        }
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

void PlaySoundAt(RE::BGSSoundDescriptorForm* sound, const RE::NiPoint3& at, bool ridden)
{
    RE::BSSoundHandle handle;
    if (!HandleFor(handle, sound, ridden)) return;
    handle.SetPosition(at);
    handle.Play();
}

RE::BSSoundHandle StartSound(RE::BGSSoundDescriptorForm* sound, RE::NiAVObject* follow, bool ridden, std::uint16_t fadeInMs)
{
    RE::BSSoundHandle handle;
    // Without a place it plays at the player's ears: a vehicle unloaded by a fast travel would stop its engine there.
    if (!follow && !ridden) return handle;
    if (!HandleFor(handle, sound, ridden)) return handle;
    if (follow) {
        handle.SetPosition(follow->world.translate);
        handle.SetObjectToFollow(follow);
    }
    if (fadeInMs) handle.FadeInPlay(fadeInMs);
    else handle.Play();
    return handle;
}

float HoldSound(RE::BSSoundHandle& voice, const RE::BGSSoundDescriptorForm* sound, float distance)
{
    // How far from the listener the engine plays a sound that follows them.
    constexpr float kAtListener = 70.0F;
    float share = 1.0F;
    if (auto* audio = RE::BSAudioManager::GetSingleton(); audio && sound) {
        const LayerModels layers{*sound};
        RE::BSSoundHandle none;
        audio->GetSoundHandle(none, &layers, 0.0F, 0x10);
        if (const float there = layers.VolumeAt(kAtListener); there > 0.0F) share = std::min(1.0F, layers.VolumeAt(distance) / there);
    }
    voice.ClearFollowedObject();
    // The audio thread may take these calls in two parts: a moment too quiet is not heard, one at full volume is.
    SetVolume(voice, share);
    SetFollowsListener(voice, true);
    return share;
}

void FollowSound(RE::BSSoundHandle& voice, const RE::NiAVObject& node)
{
    voice.SetPosition(node.world.translate);
    voice.SetObjectToFollow(&node);
    SetFollowsListener(voice, false);
    SetVolume(voice, 1.0F);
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
