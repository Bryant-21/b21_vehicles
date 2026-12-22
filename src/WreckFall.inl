// Wrecks coming down out of the air and off the water (rules: WreckRules.h). Part of Vehicles.cpp.

// What a falling wreck lands on and what holds one up: all that is solid but actors.
constexpr std::uint64_t kWreckLayers = [] {
    std::uint64_t layers = 0;
    for (const auto layer : {RE::COL_LAYER::kStatic, RE::COL_LAYER::kAnimStatic, RE::COL_LAYER::kTransparent, RE::COL_LAYER::kClutter, RE::COL_LAYER::kTrees,
             RE::COL_LAYER::kProps, RE::COL_LAYER::kTerrain, RE::COL_LAYER::kGround, RE::COL_LAYER::kDebrisLarge, RE::COL_LAYER::kClutterLarge})
        layers |= 1ULL << std::to_underlying(layer);
    return layers;
}();

struct FallingWreck {
    wreck::Fall fall;
    float heading = 0, age = 0;
    bool pilotLost = false;
    // The 3D whose bodies are held, and those Havok would move itself (a vanilla car hulk's shell, doors and wheels): keyframed
    // while they are carried down, let go at the bottom.
    RE::NiPointer<RE::NiAVObject> root;
    std::vector<RE::NiPointer<RE::bhkNPCollisionObject>> held;
};
// Main thread only. Not saved: a wreck saved on its way down loads hanging, and is set down then.
std::map<std::uint32_t, FallingWreck> fallingWrecks;
// The vehicles seen this session, whole or already tended: one wrecked since then falls, any other was loaded as a wreck and is set
// down at once.
std::unordered_set<std::uint32_t> seenVehicles;

void ForgetMechs();
void ForgetFalls()
{
    fallingWrecks.clear();
    ForgetMechs();
    seenVehicles.clear();
}

std::optional<Vec3> PickPast(RE::TESObjectCELL& cell, Vec3 from, Vec3 to, const RE::TESObjectREFR& self)
{
    constexpr int kMostPassed = 32;
    auto* world = cell.GetbhkWorld();
    auto* np = world ? world->m_worldNP.get() : nullptr;
    const Vec3 way = Unit(to - from);
    for (int i = 0; np && i < kMostPassed && Dot(to - from, way) > 0.0F; ++i) {
        std::uint32_t body = 0;
        const auto hit = PickOn(cell, from, to, kWreckLayers, &body);
        if (!hit) return std::nullopt;
        if (FindBodyIdRef(np, body) != &self) return hit;
        from = *hit + way;
    }
    return std::nullopt;
}

// A standing mech and an intact rotor disc reach well past the wreck. Probing there can leave it hanging over a road beside a wall.
Box WreckBox(const RE::TESObjectREFR& ref, const Config& config)
{
    const auto* form = (config.mech || config.rotor) && config.wreck ? fusionframework::forms::LookupForm<RE::TESBoundObject>(config.wreck->local, config.wreck->plugin) : nullptr;
    Box box = BoundsOf(form ? *form : *ref.GetObjectReference());
    if (form && config.mech) box.min.z = 0.0F;  // Its fists go into the ground.
    return box;
}

std::optional<wreck::Under> UnderWreck(const RE::TESObjectREFR& ref, const Config& config, Vec3 at, const Basis& axes, float heading)
{
    // From over the highest a vehicle flies to under the deepest sea.
    constexpr float kDeepest = 100000.0F;
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !cell->GetbhkWorld() || !base) return std::nullopt;
    const Basis yaw = RotateZ(-heading);
    return wreck::UnderWreck(LevelFootprint(WreckBox(ref, config), dock::IsAircraft(config)), yaw.ApplyInverse(axes.c2), [&](float x, float y, float top) -> std::optional<float> {
        const Vec3 over = at + yaw.Apply({x, y, 0});
        const auto hit = PickPast(*cell, over + kUp * top, over - kUp * kDeepest, ref);
        return hit ? std::optional(hit->z - at.z) : std::nullopt;
    }, config.rotor.has_value());
}

void SetWreck(RE::TESObjectREFR& ref, Vec3 at, const Basis& axes)
{
    const bool recell = ExteriorCell(ToVec(ref.data.location)) != ExteriorCell(at);
    ref.SetLocationOnReference(ToNi(at));
    ref.SetAngleOnReference(ToNi(RefAngles(axes)));
    ref.Update3DPosition(true);
    if (const auto* cell = ref.GetParentCell(); recell && cell && cell->IsExterior()) UpdateParentCell(&ref);
}

void HoldBodies(RE::hknpBSWorld* np, RE::NiAVObject& object, std::vector<RE::NiPointer<RE::bhkNPCollisionObject>>& held)
{
    auto* collision = Chassis(&object);
    const auto* body = np && collision ? collision->GetBody() : nullptr;
    if (body && body->m_motionId.m_value != 0 && havok::FromHalf(MotionOf(np, *body)->inverseInertia[3]) > 0.0F) {
        collision->SetMotionType(Preset::kKeyframed);
        held.emplace_back(collision);
    }
    if (auto* node = netimmerse_cast<RE::NiNode*>(&object))
        for (auto& child : node->children)
            if (child) HoldBodies(np, *child, held);
}

void LetGo(const RE::TESObjectREFR& ref, FallingWreck& w)
{
    // A model taken away since (repaired, unloaded) has no bodies left.
    if (ref.Get3D() != w.root.get()) return;
    for (auto& collision : w.held) collision->SetMotionType(Preset::kDynamic);
    w.held.clear();
}

bool IsLifted(const RE::TESObjectREFR& ref);
struct Cargo;
Cargo* CargoOf(const RE::TESObjectREFR& vehicle);

// Not one that stands on a ferry, which goes with the deck, or hangs on a hook.
bool MayFall(RE::TESObjectREFR& ref, bool pilotLost = false)
{
    const auto* config = ConfigOf(&ref);
    if (!config || !wreck::ComesDown(*config) || ref.IsDisabled() || ref.IsDeleted()) return false;
    if (!Destroyed(ref) && !(pilotLost && config->rotor && !owned::Owns(ref) && !(drive && drive->handle == ref.GetHandle()) && !MooringOf(ref))) return false;
    return !CargoOf(ref) && !IsLifted(ref);
}

// A wreck with nothing under it starts down at the vehicle's `velocity` (m/s). Whether it does, through the air.
bool LetFall(RE::TESObjectREFR& ref, Vec3 velocity, bool pilotLost = false)
{
    if (!MayFall(ref, pilotLost) || fallingWrecks.contains(ref.GetFormID())) return false;
    const auto& config = *ConfigOf(&ref);
    const auto* root = ref.Get3D();
    const Vec3 at = ToVec(ref.data.location);
    const Basis axes = root ? FromNi(root->world.rotate) : RefRotation(ToVec(ref.data.angle));
    const float heading = UprightHeading(axes);
    const auto under = UnderWreck(ref, config, at, axes, heading);
    if (!under || !under->hangs) return false;
    const bool wet = WaterSurface(*ref.GetParentCell(), at, WaterAbove(&config, BoundsOf(*ref.GetObjectReference())), 0.0F).has_value();
    seenVehicles.insert(ref.GetFormID());
    auto& w = fallingWrecks[ref.GetFormID()];
    w.heading = heading;
    w.fall = wreck::Begin(at, axes, velocity * kHavokToGame, -under->rest, ref.GetFormID() % 2 ? 1.0F : -1.0F, wet);
    // Start the fall before damage can swap out the 3D. A pilotless hull still falls if health is disabled or the swap is delayed.
    if (pilotLost && !Destroyed(ref)) {
        if (healthOn) DamageVehicle(ref.GetFormID(), (config.health + 1.0F) * durability.load(std::memory_order_relaxed) / config.damageTaken);
        w.pilotLost = !Destroyed(ref);
        spdlog::info("vehicles: pilot lost on {:08X}, destroyed: {}", ref.GetFormID(), !w.pilotLost);
    }
    spdlog::info("vehicles: the wreck of {} {:08X} {} from {:.0f} {:.0f} {:.0f}, {:.0f} over its rest", config.editorId, ref.GetFormID(), wet ? "sinks" : "falls",
        at.x, at.y, at.z, -under->rest);
    return !wet;
}

// Where the riders of a vehicle wrecked in the air get out: clear of its fall (BehindIt), on the ground where there is some that high.
// None with a wall in the way.
std::optional<Vec3> ClearOfFall(RE::TESObjectREFR& ref, Vec3 velocity)
{
    auto* cell = ref.GetParentCell();
    const auto* root = ref.Get3D();
    if (!cell || !root) return std::nullopt;
    const Box box = BoundsOf(*ref.GetObjectReference());
    const Vec3 origin = ToVec(ref.data.location), middle = origin + kUp * box.Middle().z;
    const Vec3 off = wreck::BehindIt(box, UprightHeading(FromNi(root->world.rotate)), velocity * kHavokToGame);
    if (PickPast(*cell, middle, middle + off, ref)) return std::nullopt;
    return PickPast(*cell, middle + off, origin + off, ref).value_or(origin + off);
}

// Every vehicle near the player, once a second (ScanWrecks), and a wreck as its 3D loads (Settle): one that hangs comes down. One loaded hanging
// (an older save, a save made as it fell) is set down at once, when the ground under all of it is loaded, and one loaded
// level on a slope (ScanWrecks levels its reference) is laid on the slope again. Any other stays where it is.
void WholeMech(std::uint32_t id);
bool FallingMech(std::uint32_t id);
void TendWreck(RE::TESObjectREFR& ref)
{
    const auto id = ref.GetFormID();
    if (!Destroyed(ref)) {
        seenVehicles.insert(id);
        if (const auto* config = ConfigOf(&ref); config->mech && !IsCreature(*config)) WholeMech(id);
        return;
    }
    if (!MayFall(ref) || FallingMech(id) || fallingWrecks.contains(id) || !ref.Get3D()) return;
    if (seenVehicles.contains(id)) {
        LetFall(ref, {});
        return;
    }
    const Vec3 at = ToVec(ref.data.location);
    const Basis axes = FromNi(ref.Get3D()->world.rotate);
    const float heading = UprightHeading(axes);
    const auto under = UnderWreck(ref, *ConfigOf(&ref), at, axes, heading);
    if (!under || !under->known) return;
    seenVehicles.insert(id);
    const bool level = ref.data.angle.x == 0.0F && ref.data.angle.y == 0.0F;
    const bool askew = level && under->smooth && std::abs(under->rest) < kRestBelow && under->axes.c2.z < kRestTiltCos;
    if (!under->hangs && !askew) return;
    SetWreck(ref, at + kUp * under->rest, Compose(RotateZ(-heading), under->axes));
    spdlog::info("vehicles: the wreck of {} {:08X} was loaded {}: set down from {:.0f} to {:.0f}", ConfigOf(&ref)->editorId, id, under->hangs ? "hanging" : "level on a slope",
        at.z, at.z + under->rest);
}

RE::BGSSoundDescriptorForm* MetalThud()
{
    static auto* const thud = fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(0x05CEF9, "Fallout4.esm");  // PHYGenericMetalLargeH
    return thud;
}

void Splash(const Config& config, Vec3 at)
{
    static REL::Relocation<void (*)(float, const RE::NiPoint3&)> splash{ids::PlaySplashEffects};
    splash(config.physics.mass, ToNi(at));
}

// Into a wall, a cliff or the edge of what is loaded, what falls goes no further that way.
void StopAtWalls(wreck::Fall& f, const RE::TESObjectREFR& ref, RE::TESObjectCELL& cell, const Box& box, float delta)
{
    const Vec3 level{f.velocity.x, f.velocity.y, 0};
    if (level.Length() <= 1.0F) return;
    const Vec3 middle = f.at + kUp * box.Middle().z, ahead = level * delta;
    const Vec3 nose = Unit(level) * ((box.max.y - box.min.y) * 0.5F);
    if (PickPast(cell, middle, middle + nose + ahead, ref) || (cell.IsExterior() && !OverLoadedGround(cell, f.at + ahead))) f.velocity.x = f.velocity.y = 0.0F;
}

void MeetWater(wreck::Fall& f, RE::TESObjectCELL& cell, const Config& config)
{
    // A frame's fall at its fastest and then some.
    constexpr float kOver = 500.0F;
    if (f.wet) return;
    if (const auto water = WaterSurface(cell, f.at, kOver, 0.0F)) {
        f.wet = true;
        Splash(config, {f.at.x, f.at.y, *water});
    }
}

// The wreck hits the ground at `speed` (game units a second). It hurts nobody: the blast that wrecked it has, and it is no second one.
void HitGround(RE::TESObjectREFR& ref, Vec3 at, float speed)
{
    // A fall of half a metre makes no noise, and only something big from high up bursts.
    constexpr float kHeard = 250.0F, kBursts = 1000.0F, kBig = 300.0F, kShakes = 4000.0F;
    if (speed < kHeard) return;
    static auto* const crash = fusionframework::forms::LookupForm<RE::BGSSoundDescriptorForm>(0x186775, "Fallout4.esm");  // QSTUFOCrashExplosion
    const bool bursts = speed >= kBursts && FootprintReach(BoundsOf(*ref.GetObjectReference())) >= kBig;
    PlaySoundAt(bursts ? crash : MetalThud(), ToNi(at));
    if (bursts) LaunchBurst(ref, at);
    const auto* player = RE::PlayerCharacter::GetSingleton();
    if (const float shake = LandingShake(speed * kGameToHavok); player && shake > 0.0F && (ToVec(player->data.location) - at).Length() < kShakes) ShakeCamera(shake, at);
}

// One frame of one wreck; true once it is down.
bool StepFall(std::uint32_t id, FallingWreck& w, float delta)
{
    // Its wreck's model may still be loading: it waits for it, and a wreck whose cell was unloaded is set down when it is back.
    constexpr float kLongest = 60.0F;
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
    if (!ref) return true;
    if (Destroyed(*ref)) w.pilotLost = false;
    if (!MayFall(*ref, w.pilotLost) || (w.pilotLost && DrivenByNpc(*ref)) || (w.age += delta) > kLongest) return LetGo(*ref, w), true;
    auto* root = ref->Get3D();
    auto* cell = ref->GetParentCell();
    if (!root || !cell) return false;
    if (w.root.get() != root) {
        w.held.clear();
        auto* world = cell->GetbhkWorld();
        HoldBodies(world ? world->m_worldNP.get() : nullptr, *root, w.held);
        w.root.reset(root);
    }
    auto& f = w.fall;
    const auto& config = *ConfigOf(ref);
    const auto under = UnderWreck(*ref, config, f.at, f.axes, w.heading);
    // The ground went (its cell unloaded): it stays where it is until it is loaded again.
    if (!under) return false;
    StopAtWalls(f, *ref, *cell, BoundsOf(*ref->GetObjectReference()), delta);
    MeetWater(f, *cell, config);
    const bool wet = f.wet;
    const auto hit = wreck::Step(f, f.at.z + under->rest, Compose(RotateZ(-w.heading), under->axes), delta);
    SetWreck(*ref, f.at, f.axes);
    if (!hit) return false;
    LetGo(*ref, w);
    if (!wet) HitGround(*ref, f.at, *hit);
    spdlog::info("vehicles: the wreck of {} {:08X} came down at {:.0f} {:.0f} {:.0f} after {:.1f} s", config.editorId, id, f.at.x, f.at.y, f.at.z, w.age);
    return true;
}

// A mech wrecked goes down by its death clip, played on whichever model is shown: its own until the engine has swapped it, then
// its wreck's, whose bones have the same names.
struct MechFall {
    mech::Fall fall;
    Walking shown;
    // Where it stood, and how it lies there (wreck::Under), eased in as it goes down.
    Vec3 at;
    float heading = 0;
    std::optional<wreck::Under> under;
    bool landed = false;
};
// Main thread only, and not saved: a wreck's model is down as it loads.
std::map<std::uint32_t, MechFall> mechFalls;
// The mechs near the player that are whole (ScanWrecks): one wrecked since falls.
std::set<std::uint32_t> wholeMechs;

void ForgetMechs()
{
    mechFalls.clear();
    wholeMechs.clear();
}
void WholeMech(std::uint32_t id) { wholeMechs.insert(id); }
bool FallingMech(std::uint32_t id) { return mechFalls.contains(id); }

// `w`: how its driver leaves it, as it is wrecked.
void MechWrecked(const RE::TESObjectREFR& ref, const mech::Walker& w)
{
    if (!wholeMechs.erase(ref.GetFormID())) return;
    auto& f = mechFalls[ref.GetFormID()];
    f.fall.stood = w;
    f.at = ToVec(ref.data.location);
    f.heading = ref.data.angle.z;
    spdlog::info("vehicles: {:08X} goes down", ref.GetFormID());
}

// One frame of one mech's fall; true once it is down.
bool StepMechFall(std::uint32_t id, MechFall& f, float delta)
{
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
    const auto* config = ref ? ConfigOf(ref) : nullptr;
    if (!config || !config->mech || !Destroyed(*ref) || ref->IsDisabled() || ref->IsDeleted()) return true;
    const auto& rig = AssetsOf(*config).rig;
    if (!rig) return true;
    auto* root = ref->Get3D();
    // Its wreck's model may still be loading.
    if (!root || !ref->GetParentCell()) return false;
    const Basis level = RotateZ(-f.heading);
    if (!f.under) f.under = UnderWreck(*ref, *config, f.at, level, f.heading);
    if (f.shown.root.get() != root) BindBones(f.shown, *rig, *root);
    const float down = mech::Step(f.fall, f.shown.walker, *rig, delta);
    // Its origin is between its feet, near the ground already. Where it is not (a cliff's edge) it stays level.
    constexpr float kNear = 100.0F;
    if (const auto& u = f.under; u && u->known && !u->hangs && std::abs(u->rest) < kNear)
        SetWreck(*ref, f.at + kUp * (u->rest * down), wreck::Toward(level, Compose(level, u->axes), down));
    PoseMech(f.shown, *rig, *config->mech);
    UpdateNode(root);
    if (f.fall.at >= mech::kFallLands && !std::exchange(f.landed, true)) HitGround(*ref, f.at, 600.0F);
    return f.fall.at >= rig->Named("death")->Seconds();
}

void StepMechFalls(float delta)
{
    for (const auto id : std::vector(wholeMechs.begin(), wholeMechs.end())) {
        const auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        if (!ref) wholeMechs.erase(id);
        else if (Destroyed(*ref)) {
            const auto* config = ConfigOf(ref);
            const auto rig = config ? AssetsOf(*config).rig : nullptr;
            // Parked: standing, its torso as it was left while its own model still shows.
            mech::Walker stood;
            if (auto* root = ref->Get3D(); rig && root && Chassis(root)) {
                Walking w;
                BindBones(w, *rig, *root);
                stood = w.walker;
            }
            MechWrecked(*ref, stood);
        }
    }
    std::erase_if(mechFalls, [delta](auto& one) { return StepMechFall(one.first, one.second, delta); });
}

void StepFalls(float delta)
{
    StepMechFalls(delta);
    std::erase_if(fallingWrecks, [delta](auto& one) { return StepFall(one.first, one.second, delta); });
}
