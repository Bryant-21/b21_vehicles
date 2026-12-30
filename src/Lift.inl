// Parked vehicles on a crane's hook and in the UFO's beam (rules: LiftRules.h). Part of Vehicles.cpp.
//
// A parked vehicle's body is keyframed, so Havok cannot swing it as it does loose things: it is set in its place every frame, as a
// ferry's cargo is. Its reference goes with it, and so its owner, paint, fuel, trunk and damage.

constexpr std::uint32_t kNoGroup = 0xFFFF'FFFF;

struct Resting {
    Vec3 at;
    Basis axes;
    bool onVehicle = false, afloat = false;
};

// On a tow truck's hook (Tow.inl).
struct TowState {
    std::uint32_t truck = 0;
    tow::Towed towed;
    bool down = false;
    float still = 0, fetchIn = 0;
    std::optional<Vec3> lastTruck;
    RE::NiPointer<RE::NiAVObject> truckRoot, root;
    // Its rolling wheels and how they were turned.
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, Basis>> wheels;
};

struct Lifted {
    std::uint32_t vehicle = 0;
    // The saucer whose beam has it: it can only be left once it stands, which is on top of its load (Pinned).
    std::uint32_t saucer = 0;
    // On the hook; else on its way down, and then `down` seconds on the ground: its body is held still a moment longer, or it
    // keeps the last frame's speed (Ferrying::still).
    bool held = true, falling = false;
    std::optional<float> down;
    lift::Hang hang;
    lift::Stand stand;
    // Its bounds with its trailer's.
    Box box;
    std::optional<Vec3> lastHook;
    Vec3 velocity;
    // Where it would come to rest, last known: it goes there when its 3D is lost (its cell unloaded) or the game is saved.
    Resting rest;
    float restIn = 0, age = 0;
    wreck::Fall fall;
    std::array<int, 2> grid{}, trailerGrid{};
    // Under a crane it shares the crane's collision group, so it never throws it; theirs, given back on letting go.
    std::uint32_t group = kNoGroup, trailerGroup = kNoGroup;
    // A save set its bodies on the ground: the next move warps them back instead of sweeping them up there.
    bool warp = false;
    FallingWreck parts;
    std::optional<TowState> tow;
};
// Main thread only, one held at most. A towed one is not `held`: it needs no driver. Not saved: a save has them standing on the ground (StandLifted).
std::vector<Lifted> lifted;

bool IsLifted(const RE::TESObjectREFR& ref) { return std::ranges::contains(lifted, ref.GetFormID(), &Lifted::vehicle); }

bool HoldsVehicle() { return std::ranges::contains(lifted, true, &Lifted::held); }

// The magnet's sole is kMinHang below its node. Only a contact reaches TakeLoad, so a roof stops the lines.
bool UpdateWinch(Drive& d, const Built& b, RE::TESObjectREFR& crane, float delta, bool pressed)
{
    constexpr float kPayout = 460.0F, kRetract = 540.0F, kCarry = 220.0F;
    const bool loaded = d.load || HoldsVehicle();
    if (pressed && !loaded) d.lowering = !d.lowering;
    const auto& frame = b.hook->parent->world;
    const float stowed = -b.hookRest.translate.z, reach = d.config->hook.reach;
    const float length = ToVec(b.hook->local.translate).Length();
    float drop = Approach(length, loaded ? kCarry : stowed, delta * (loaded ? lift::kHoistSpeed : kRetract));
    bool contact = false;
    if (d.lowering) {
        drop = std::min(length + delta * kPayout, reach - hook::kMinHang);
        const Vec3 start = ToVec(frame.translate);
        if (auto* cell = crane.GetParentCell()) {
            if (const auto hit = PickOn(*cell, start, start - kUp * (drop + hook::kMinHang), kWreckLayers | kHookLayers)) {
                drop = std::max(stowed, start.z - hit->z - hook::kMinHang);
                contact = true;
            }
        }
        if (contact || drop >= reach - hook::kMinHang) {
            d.lowering = false;
            if (!contact) Notify(i18n::Text("Nothing loose under the hook").c_str());
        }
    }
    // The four lines share the magnet's displacement. Their upper ends stay on the drums even in a bank.
    const Vec3 up = FromNi(frame.rotate).ApplyInverse(kUp);
    b.cables->local.rotate = ToNi(Basis{.c2 = up * (drop / stowed)});
    b.hook->local.translate = ToNi(up * -drop);
    UpdateNode(b.cables.get());
    UpdateNode(b.hook.get());
    return contact || (pressed && loaded);
}

// The hook lets go; StepLifted brings it down.
void ReleaseVehicle()
{
    for (auto& l : lifted) l.held = false;
}

RE::TESObjectREFR* TrailerBehind(RE::TESObjectREFR& ref)
{
    const auto* config = ConfigOf(&ref);
    return config && config->trailer ? TrailerOf(ref) : nullptr;
}

// The vehicle `ref` is, or whose trailer it is.
RE::TESObjectREFR* VehicleOf(RE::TESObjectREFR* ref)
{
    if (!ref || ConfigOf(ref)) return ref;
    for (const auto& [truck, trailer] : trailers)
        if (trailer == ref->GetHandle()) return RE::TESForm::GetFormByID<RE::TESObjectREFR>(truck);
    return nullptr;
}

// The first solid thing but small clutter from `from` to `to` that `passes(its reference)` does not let through.
template <class Passes>
std::optional<std::pair<Vec3, RE::TESObjectREFR*>> PickSolid(RE::TESObjectCELL& cell, Vec3 from, Vec3 to, Passes&& passes)
{
    constexpr int kMostPassed = 32;
    constexpr auto kSmall = 1ULL << std::to_underlying(RE::COL_LAYER::kClutter) | 1ULL << std::to_underlying(RE::COL_LAYER::kDebrisLarge) |
                            1ULL << std::to_underlying(RE::COL_LAYER::kClutterLarge);
    auto* world = cell.GetbhkWorld();
    auto* np = world ? world->m_worldNP.get() : nullptr;
    const Vec3 way = Unit(to - from);
    for (int i = 0; np && i < kMostPassed && Dot(to - from, way) > 0.0F; ++i) {
        std::uint32_t body = 0;
        const auto hit = PickOn(cell, from, to, kWreckLayers & ~kSmall, &body);
        if (!hit) return std::nullopt;
        auto* ref = FindBodyIdRef(np, body);
        if (!passes(ref)) return std::pair{*hit, ref};
        from = *hit + way;
    }
    return std::nullopt;
}

// What holds up a vehicle set down: not itself, nor anything that moves off and would leave it in the air.
bool HoldsUp(const RE::TESObjectREFR& self, RE::TESObjectREFR* under)
{
    auto* vehicle = VehicleOf(under);
    if (!vehicle) return true;
    const auto* config = ConfigOf(vehicle);
    return vehicle != &self && !config->airship && !config->mech && !PlayerDrives(*vehicle) && !NpcDriven(*vehicle) && !MooringOf(*vehicle) && !IsLifted(*vehicle);
}

// Where `ref` would stand or float if it were let go at `at`; not on the truck that tows it.
std::optional<Resting> RestOf(RE::TESObjectREFR& ref, const Config& config, Vec3 at, float heading, const RE::TESObjectREFR* towTruck = nullptr)
{
    constexpr float kDeepest = 100000.0F;
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !cell->GetbhkWorld() || !base) return std::nullopt;
    const Box bounds = BoundsOf(*base), box = LevelFootprint(bounds, dock::IsAircraft(config));
    const Basis yaw = RotateZ(-heading);
    bool onVehicle = false;
    const auto ground = [&](float x, float y, float top) -> std::optional<float> {
        const Vec3 over = at + yaw.Apply({x, y, 0});
        const auto hit = PickSolid(*cell, over + kUp * top, over - kUp * kDeepest, [&](RE::TESObjectREFR* under) { return !HoldsUp(ref, under) || (towTruck && VehicleOf(under) == towTruck); });
        if (!hit) return std::nullopt;
        // A ferry's deck is ground.
        auto* under = VehicleOf(hit->second);
        onVehicle = onVehicle || (under && !FerryConfig(*under));
        return hit->first.z - at.z;
    };
    const auto water = config.boat || config.hover ? WaterSurface(*cell, at, WaterAbove(&config, bounds), kDeepest) : std::nullopt;
    if (config.boat && water) {
        const auto bottom = ground(0, 0, box.max.z);
        if (const auto z = boat::FloatingZ(*config.boat, water, bottom ? std::optional(at.z + *bottom) : std::nullopt)) return Resting{{at.x, at.y, *z}, yaw, onVehicle, true};
    }
    const auto floor = [&](float x, float y, float top) {
        const auto under = ground(x, y, top);
        return config.hover && water ? std::optional(std::max(under.value_or(*water - at.z), *water - at.z)) : under;
    };
    const auto place = lift::RestUnder(box, floor, config.hover ? config.hover->height : 0.0F);
    if (!place) return std::nullopt;
    // A mech stands upright on a slope.
    return Resting{at + yaw.Apply(place->origin), config.mech ? yaw : Compose(yaw, place->axes), onVehicle};
}

// Every frame of the way: the vehicle and, straight behind it, its trailer.
void SetLifted(Lifted& l, RE::TESObjectREFR& ref)
{
    const bool warp = std::exchange(l.warp, false);
    const auto set = [warp](RE::TESObjectREFR& one, Vec3 at, const Basis& axes, std::array<int, 2>& grid) { warp ? SetWreck(one, at, axes) : SetCarried(one, at, axes, grid); };
    set(ref, l.stand.at, l.stand.axes, l.grid);
    if (auto* trailer = TrailerBehind(ref)) {
        const auto behind = ParkedPose(l.stand.at, l.stand.heading, *ConfigOf(&ref)->trailer);
        set(*trailer, behind.origin, behind.rotation, l.trailerGrid);
    }
}

// At once to where it would rest; with another vehicle standing there, onto clear ground (or water) beside that.
void SetDown(const Lifted& l, RE::TESObjectREFR& ref, const Config& config)
{
    auto rest = l.rest;
    auto* cell = ref.GetParentCell();
    if (!cell) {
        ref.SetLocationOnReference(ToNi(rest.at));
        return ref.SetAngleOnReference(ToNi(RefAngles(rest.axes)));
    }
    const auto* base = ref.GetObjectReference()->As<RE::TESFurniture>();
    const auto* player = RE::PlayerCharacter::GetSingleton();
    if (rest.onVehicle && base && player && cell->GetbhkWorld()) {
        GroundSearch stats;
        if (const auto beside = FindRoomBeside(*cell, *base, rest.at, l.stand.heading, ToVec(player->data.location), stats)) rest = {beside->origin, beside->axes};
    }
    MoveParked(ref, config, rest.at, RefAngles(rest.axes));
}

std::uint32_t JoinGroup(RE::TESObjectREFR* ref)
{
    auto* root = ref ? ref->Get3D() : nullptr;
    auto* collision = root ? Chassis(root) : nullptr;
    if (!collision || !collision->GetBody()) return kNoGroup;
    const std::uint32_t own = collision->GetBody()->m_collisionFilterInfo >> 16;
    RE::bhkWorld::SetCollisionGroup(root, kCameraGroup, true, true);
    return own;
}

void GiveBackGroups(Lifted& l, RE::TESObjectREFR& ref)
{
    const auto give = [](RE::TESObjectREFR* one, std::uint32_t& group) {
        if (const auto own = std::exchange(group, kNoGroup); own != kNoGroup && one && one->Get3D()) RE::bhkWorld::SetCollisionGroup(one->Get3D(), own, true, true);
    };
    give(&ref, l.group);
    give(TrailerBehind(ref), l.trailerGroup);
}

bool SomeoneIn(RE::TESObjectREFR& vehicle)
{
    if (NpcDriven(vehicle) || PlayerDrives(vehicle)) return true;
    const auto* lists = RE::ProcessLists::GetSingleton();
    return lists && std::ranges::any_of(lists->highActorHandles, [&](const RE::ActorHandle& handle) {
        const auto actor = handle.get();
        return actor && actor->currentProcess && actor->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal && actor->currentProcess->GetOccupiedFurniture() == vehicle.GetHandle();
    });
}

std::string RefusalText(lift::Refusal why)
{
    switch (why) {
    case lift::Refusal::kTooBig: return i18n::Text("It is too big to lift.");
    case lift::Refusal::kRidden: return i18n::Text("Someone is in it.");
    case lift::Refusal::kDocked: return i18n::Text("It is docked at the Airship.");
    case lift::Refusal::kCovered: return i18n::Text("Something is in the way.");
    case lift::Refusal::kTooHeavy: return i18n::Text("It is too heavy to lift.");
    case lift::Refusal::kNone: break;
    }
    return {};
}

// Takes the vehicle parked on the line from `start` to `end`, unless the loose thing at `loose` is nearer on it; `why` not.
bool TakeVehicle(const Drive& d, RE::TESObjectCELL& cell, RE::TESObjectREFR& crane, float hookHeading, Vec3 at, Vec3 start, Vec3 end, std::optional<Vec3> loose, std::string& why)
{
    bool covered = false;
    const auto hit = PickSolid(cell, start, end, [&](RE::TESObjectREFR* ref) {
        auto* vehicle = VehicleOf(ref);
        if (vehicle && vehicle != &crane) return false;
        covered = covered || !vehicle;
        return true;
    });
    auto* ref = hit ? VehicleOf(hit->second) : nullptr;
    if (!ref || ref->IsDisabled() || ref->IsDeleted() || !ref->Get3D() || garage::Reloading(*ref)) return false;
    if (loose && (*loose - start).Length() < (hit->first - start).Length()) return false;
    const auto& config = *ConfigOf(ref);
    auto* trailer = TrailerBehind(*ref);
    const Box box = lift::LoadBox(BoundsOf(*ref->GetObjectReference()), trailer ? &*config.trailer : nullptr, trailer ? BoundsOf(*trailer->GetObjectReference()) : Box{});
    if (const auto refusal = lift::RefusalOf(d.config->hook, config, box, SomeoneIn(*ref), MooringOf(*ref) != nullptr, covered, GodMode()); refusal != lift::Refusal::kNone) {
        if (why.empty()) why = RefusalText(refusal);
        spdlog::info("vehicles: the hook leaves {} {:08X}: refusal {}", config.editorId, ref->GetFormID(), std::to_underlying(refusal));
        return false;
    }
    const auto id = ref->GetFormID();
    Unload(*ref);
    if (trailer) Unload(*trailer);
    if (const auto falls = fallingWrecks.find(id); falls != fallingWrecks.end()) {
        LetGo(*ref, falls->second);
        fallingWrecks.erase(falls);
    }
    std::erase_if(lifted, [id](const Lifted& l) { return l.vehicle == id; });
    const auto frame = FrameOfRef(*ref);
    Lifted l{.vehicle = id, .hang = lift::Take(d.config->hook, at, hookHeading, box, frame.at, frame.axes), .box = box};
    l.stand = {frame.at, UprightHeading(frame.axes), frame.axes};
    l.rest = {frame.at, frame.axes};
    l.grid = ExteriorCell(frame.at);
    if (d.config->hook.beam) l.saucer = crane.GetFormID();
    if (trailer) l.trailerGrid = ExteriorCell(ToVec(trailer->data.location));
    if (!d.config->hook.beam && !Destroyed(*ref)) {
        l.group = JoinGroup(ref);
        l.trailerGroup = JoinGroup(trailer);
    }
    lifted.push_back(std::move(l));
    spdlog::info("vehicles: the hook took {} {:08X}{}", config.editorId, id, trailer ? " and its trailer" : "");
    return true;
}

// How far a load standing so must be raised to be clear of the ground under it.
float RaiseOf(RE::TESObjectREFR& ref, const Config& config, const lift::Stand& stand, const Box& bounds)
{
    auto* cell = ref.GetParentCell();
    const Box box = LevelFootprint(bounds, dock::IsAircraft(config));
    const auto samples = FootprintSamples(box);
    std::vector<float> solid;
    std::optional<float> land;
    for (const auto s : samples) {
        const Vec3 bottom = stand.at + stand.axes.Apply({s.x, s.y, box.min.z});
        if (const auto hit = PickSolid(*cell, bottom + kUp * (box.max.z - box.min.z), bottom, [&](RE::TESObjectREFR* under) { return !HoldsUp(ref, under); }))
            solid.push_back(hit->first.z - bottom.z);
        if (const auto top = LandscapeTop(ref, bottom)) land = std::max(land.value_or(*top - bottom.z), *top - bottom.z);
    }
    float raise = std::max(0.0F, lift::Floor(std::move(solid), samples.size(), land).value_or(0.0F));
    if (config.boat)
        if (const auto water = WaterSurface(*cell, stand.at, WaterAbove(&config, bounds), 0.0F)) raise = std::max(raise, *water - config.boat->draft - stand.at.z);
    return raise;
}

// The held vehicle under the hook at `at`, each driven frame of its carrier.
void CarryVehicle(const Drive& d, float hookHeading, Vec3 at, float delta)
{
    constexpr float kRestSeconds = 0.25F;
    const auto found = std::ranges::find(lifted, true, &Lifted::held);
    if (found == lifted.end()) return;
    auto& l = *found;
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(l.vehicle);
    // StepLifted sees to one that is gone.
    if (!ref || !ref->Get3D() || !ref->GetParentCell() || !ref->GetParentCell()->GetbhkWorld() || garage::Reloading(*ref)) return;
    const Vec3 moved = l.lastHook ? at - *l.lastHook : Vec3{};
    l.lastHook = at;
    if (lift::Jumped(moved.Length(), delta)) {
        l.held = false;
        spdlog::info("vehicles: the hook let go of {:08X}: it moved {:.0f} in a frame", l.vehicle, moved.Length());
        return Notify((d.config->hook.beam ? i18n::Text("The load slipped out of the beam") : i18n::Text("The load slipped off the hook")).c_str());
    }
    l.velocity = moved * (1.0F / delta);
    if (Destroyed(*ref) && l.parts.root.get() != ref->Get3D()) {
        l.parts.held.clear();
        HoldBodies(ref->GetParentCell()->GetbhkWorld()->m_worldNP.get(), *ref->Get3D(), l.parts.held);
        l.parts.root.reset(ref->Get3D());
    }
    const auto& config = *ConfigOf(ref);
    l.stand = lift::Step(l.hang, d.config->hook, at, hookHeading, l.box, delta);
    l.stand.at.z += RaiseOf(*ref, config, l.stand, l.box);
    if ((l.restIn -= delta) <= 0.0F) {
        l.restIn = kRestSeconds;
        if (const auto rest = RestOf(*ref, config, l.stand.at, l.stand.heading)) l.rest = *rest;
    }
    SetLifted(l, *ref);
}

// The fire key: not onto another vehicle.
void LetVehicleGo()
{
    const auto found = std::ranges::find(lifted, true, &Lifted::held);
    if (found == lifted.end()) return;
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(found->vehicle);
    const auto rest = ref ? RestOf(*ref, *ConfigOf(ref), found->stand.at, found->stand.heading) : std::nullopt;
    if (rest && rest->onVehicle) return Notify(i18n::Text("There is a vehicle under it.").c_str());
    found->held = false;
    Notify(i18n::Text("Load dropped").c_str());
}

// An airship's hook (its `hook`, a mod's part): the fire key takes the parked vehicle under it or lets it go. It has no Havok
// vehicle, which a crane finds loose things through, so it takes vehicles only. `hookDrop`: how far under the helm the load's
// bottom hangs, which the ship keeps off the ground.
void UpdateShipHook(Drive& d, RE::TESObjectREFR& ship, RE::NiAVObject& root, float delta)
{
    d.hookDrop = 0;
    const auto under = [&root](const RE::NiAVObject* node) {
        for (; node; node = node->parent)
            if (node == &root) return true;
        return false;
    };
    if (d.config->hook.node.empty()) return d.shipHook.reset();
    if (!under(d.shipHook.get())) d.shipHook.reset(root.GetObjectByName(RE::BSFixedString(d.config->hook.node)));
    if (!d.shipHook) return;
    const Vec3 at = ToVec(d.shipHook->world.translate);
    const float heading = Heading(FromNi(d.shipHook->world.rotate).c1);
    if (std::exchange(d.hookAsked, false)) {
        if (HoldsVehicle()) LetVehicleGo();
        else if (auto* cell = ship.GetParentCell()) {
            std::string why;
            bool took = false;
            for (const auto& [start, end] : hook::Picks(at, d.config->hook.reach))
                if ((took = TakeVehicle(d, *cell, ship, heading, at, start, end, std::nullopt, why))) break;
            Notify((took ? i18n::Text("Load hooked") : !why.empty() ? why : i18n::Text("Nothing loose under the hook")).c_str());
        }
    }
    CarryVehicle(d, heading, at, delta);
    if (const auto held = std::ranges::find(lifted, true, &Lifted::held); held != lifted.end())
        d.hookDrop = lift::Below(ToVec(root.world.translate).z - at.z, held->hang, held->box);
}

// Its saucer was left standing on it.
bool Pinned(const Lifted& l)
{
    const auto* saucer = l.saucer ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(l.saucer) : nullptr;
    return saucer && saucer->Get3D() && !Destroyed(*saucer) && !PlayerDrives(*saucer) && !MooringOf(*saucer) &&
           FootprintsOverlap(l.box, l.stand.at, l.stand.heading, BoundsOf(*saucer->GetObjectReference()), ToVec(saucer->data.location), saucer->data.angle.z, 0.0F);
}

// One frame of one vehicle off the ground; true once it is the hook's business no more.
bool StepLifted(Lifted& l, float delta)
{
    constexpr float kLongest = 60.0F, kHeard = 250.0F;
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(l.vehicle);
    if (!ref || ref->IsDeleted()) return true;
    if (garage::Reloading(*ref)) return false;
    if (ref->IsDisabled()) return true;
    const auto& config = *ConfigOf(ref);
    auto* cell = ref->GetParentCell();
    if (!ref->Get3D() || !cell || !cell->GetbhkWorld()) {
        spdlog::info("vehicles: {} {:08X} was unloaded in the air: set down", config.editorId, l.vehicle);
        SetDown(l, *ref, config);
        return true;
    }
    // Someone got in: it is theirs to drive, out of the air if need be.
    if (PlayerDrives(*ref) || NpcDriven(*ref)) return GiveBackGroups(l, *ref), true;
    if (l.held && drive && ((drive->built && drive->built->hook) || drive->shipHook)) return false;
    l.held = false;
    if (Destroyed(*ref)) {
        GiveBackGroups(l, *ref);
        LetGo(*ref, l.parts);
        // A mech's wreck does not fall by itself.
        if (!wreck::ComesDown(config)) return SetDown(l, *ref, config), true;
        LetFall(*ref, (l.falling ? l.fall.velocity : l.velocity) * kGameToHavok);
        return true;
    }
    if (l.down) {
        SetLifted(l, *ref);
        return (*l.down += delta) >= kSettled;
    }
    auto& f = l.fall;
    if (!l.falling && Pinned(l)) {
        // The saucer comes down to the ground first (Settle), then its load goes beside it.
        constexpr float kSaucerDown = 0.5F;
        if (l.age == 0.0F) Settle(l.saucer);
        if ((l.age += delta) < kSaucerDown) return false;
        if (const auto rest = RestOf(*ref, config, l.stand.at, l.stand.heading)) l.rest = *rest;
        l.rest.onVehicle = true;
        SetDown(l, *ref, config);
        return true;
    }
    if (!std::exchange(l.falling, true)) {
        GiveBackGroups(l, *ref);
        const bool wet = !config.boat && !config.hover && WaterSurface(*cell, l.stand.at, WaterAbove(&config, l.box), 0.0F);
        f = wreck::Begin(l.stand.at, l.stand.axes, l.velocity, 0.0F, 1.0F, wet);
    }
    const auto rest = RestOf(*ref, config, f.at, l.stand.heading);
    if (rest) l.rest = *rest;
    if (!rest || (l.age += delta) > kLongest) {
        SetDown(l, *ref, config);
        return true;
    }
    StopAtWalls(f, *ref, *cell, l.box, delta);
    if (!config.boat && !config.hover) MeetWater(f, *cell, config);
    const bool wet = f.wet;
    const auto hit = wreck::Step(f, rest->at.z, rest->axes, delta);
    l.stand.at = f.at;
    l.stand.axes = f.axes;
    SetLifted(l, *ref);
    if (!hit) return false;
    spdlog::info("vehicles: {} {:08X} was set down at {:.0f} {:.0f} {:.0f}{}", config.editorId, l.vehicle, f.at.x, f.at.y, f.at.z, rest->onVehicle ? ", on another vehicle" : "");
    if (rest->afloat && *hit >= kHeard) Splash(config, {f.at.x, f.at.y, f.at.z + config.boat->draft});
    else if (!wet && *hit >= kHeard) PlaySoundAt(MetalThud(), ToNi(f.at));
    if (rest->onVehicle) {
        SetDown(l, *ref, config);
        return true;
    }
    l.down = 0.0F;
    return false;
}

void StepTows(float delta);

void StepLifts(float delta)
{
    StepTows(delta);
    // Moved out: a step that sets one down or lets a wreck fall looks in `lifted` itself.
    for (auto& l : std::exchange(lifted, {}))
        if (l.tow || !StepLifted(l, delta)) lifted.push_back(std::move(l));
}

// Before a save: each stands in it where it would come to rest, so one saved in the air loads on the ground, whatever loads it.
// The next frame has them back in the air.
void StandLifted()
{
    auto kept = std::exchange(lifted, {});
    for (auto& l : kept) {
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(l.vehicle);
        if (!ref || ref->IsDeleted() || !ref->Get3D() || l.down) continue;
        if (const auto rest = RestOf(*ref, *ConfigOf(ref), l.falling ? l.fall.at : l.stand.at, l.stand.heading, l.tow ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(l.tow->truck) : nullptr))
            l.rest = *rest;
        SetDown(l, *ref, *ConfigOf(ref));
        l.warp = true;
    }
    lifted = std::move(kept);
}
