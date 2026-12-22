// Car ferries (rules: FerryRules.h). Part of Vehicles.cpp.
//
// A ferry is moved as an airship is: its reference and 3D root by the plugin, its keyframed hull and ramps after them by the
// engine, so walkers ride its deck. What is parked on that deck is its cargo: set where it stood on the ferry every frame,
// its own body keyframed as any parked vehicle's, until someone gets in. Then, and while a ramp is down, the ferry lies still.

struct Ferrying {
    struct Ramp {
        bool down = false;
        float deg = ferry::kRampUp, rest = 0.0F;
        RE::NiPointer<RE::NiAVObject> node;
        RE::NiTransform hinge;
    };
    std::uint32_t ferry = 0;
    ferry::Motion motion;
    std::array<Ramp, 2> ramps;
    Helm helm;
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, float>> smoke;
    // The 3D the ramps and the helm were found in, still at rest then.
    RE::NiPointer<RE::NiAVObject> root;
    std::array<int, 2> grid{};
    std::unordered_map<std::string, RE::BSSoundHandle> loops;
    bool loopsRidden = false;
    std::vector<Vec3> wakeLast;
    // Someone else drives on it or its ramp, as the last look round it saw (kLookSeconds apart).
    bool npcAboard = false, toldBlocked = false;
    float lookIn = 0, motor = 0, sprayIn = 0;
    // Its engine_start and the seconds since, while the engine runs.
    std::optional<std::pair<RE::BSSoundHandle, float>> starting;
    // Seconds since it or a ramp last moved: what it carries is set down for a moment longer, so no body keeps the last move's speed.
    float still = 0;
};
std::vector<Ferrying> ferries;

struct Flatbed {
    Ferrying::Ramp ramp{.deg = ferry::kTruckRampUp};
    float lookIn = 0;
    bool toldBlocked = false;
};
std::unordered_map<std::uint32_t, Flatbed> flatbeds;

void TrackFlatbed(std::uint32_t truck) { flatbeds.try_emplace(truck); }

struct Cargo {
    // `ferry`: or the truck whose trailer it stands on (Carrier.inl).
    std::uint32_t ferry = 0, vehicle = 0;
    // In the ferry's frame.
    Vec3 at;
    Basis turn;
    std::array<int, 2> grid{};
    // On a trailer: that trailer, and its own collision group while the truck is driven.
    std::uint32_t trailer = 0, group = 0xFFFF'FFFF;
    // Its rider has let go of the throttle since it was parked there: the next push rides it off.
    bool rested = false;
};
std::vector<Cargo> cargo;

constexpr float kLookSeconds = 0.5F, kSettled = 1.0F;

const Ferry* FerryConfig(const RE::TESObjectREFR& ref)
{
    const auto* config = ConfigOf(&ref);
    return config && config->boat && config->boat->ferry ? &*config->boat->ferry : nullptr;
}

Cargo* CargoOf(const RE::TESObjectREFR& vehicle)
{
    const auto found = std::ranges::find(cargo, vehicle.GetFormID(), &Cargo::vehicle);
    return found != cargo.end() ? &*found : nullptr;
}

Ferrying& FerryOf(const RE::TESObjectREFR& ref)
{
    const auto found = std::ranges::find(ferries, ref.GetFormID(), &Ferrying::ferry);
    if (found != ferries.end()) return *found;
    ferries.push_back({.ferry = ref.GetFormID()});
    return ferries.back();
}

void HaltFerry(const RE::TESObjectREFR& ref)
{
    auto& f = FerryOf(ref);
    f.motion = {};
    for (auto& ramp : f.ramps) ramp.down = false;
}

struct Frame3D {
    Basis axes;
    Vec3 at;
    Vec3 ToWorld(Vec3 p) const { return at + axes.Apply(p); }
    Vec3 ToLocal(Vec3 p) const { return axes.ApplyInverse(p - at); }
};

Frame3D FrameOfRef(const RE::TESObjectREFR& ref)
{
    if (const auto* root = ref.Get3D()) return {FromNi(root->world.rotate), ToVec(root->world.translate)};
    return {RefRotation(ToVec(ref.data.angle)), ToVec(ref.data.location)};
}

std::optional<float> FerryDeck(Vec3 at, Vec3 not_)
{
    for (const auto& f : ferries) {
        const auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(f.ferry);
        const auto* config = ref && ref->Get3D() && !Destroyed(*ref) ? FerryConfig(*ref) : nullptr;
        if (!config || (ToVec(ref->data.location) - not_).Length() < 1.0F) continue;
        const auto frame = FrameOfRef(*ref);
        const Vec3 p = frame.ToLocal(at);
        if (const auto deck = ferry::DeckUnder(*config, p.x, p.y, p.z)) return frame.at.z + *deck;
    }
    for (const auto& [id, bed] : flatbeds) {
        auto* truck = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        const auto* config = ConfigOf(truck);
        const auto* trailer = config && HasTrailerRamp(*config) ? TrailerOf(*truck) : nullptr;
        if (!trailer || !trailer->Get3D() || (ToVec(truck->data.location) - not_).Length() < 1.0F) continue;
        const auto frame = FrameOfRef(*trailer);
        const auto& deck = *config->trailer->carry;
        const Vec3 local = frame.ToLocal(at) - deck.front;
        if (frame.axes.c2.z < 0.5F || local.z < 0) continue;
        const float drop = local.z / frame.axes.c2.z;
        const Vec3 p = local - frame.axes.ApplyInverse(kUp) * drop;
        if (std::abs(p.x) < deck.width * 0.5F && p.y <= 0 && p.y >= -deck.length) return at.z - drop;
    }
    return std::nullopt;
}

const RE::TESObjectREFR* FerryNear(Vec3 at)
{
    for (const auto& f : ferries) {
        const auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(f.ferry);
        if (ref && ref->Get3D() && !Destroyed(*ref) && FerryConfig(*ref) && (ToVec(ref->data.location) - at).Length() < ferry::Reach(*ConfigOf(ref)->boat)) return ref;
    }
    return nullptr;
}

std::optional<float> PickFerry(RE::TESObjectCELL& cell, Vec3 from, Vec3 to, const RE::TESObjectREFR& ferry)
{
    constexpr int kMostPassed = 24;
    auto* world = cell.GetbhkWorld();
    auto* np = world ? world->m_worldNP.get() : nullptr;
    const Vec3 start = from, way = Unit(to - from);
    for (int i = 0; np && i < kMostPassed && Dot(to - from, way) > 0.0F; ++i) {
        std::uint32_t body = 0;
        const auto hit = PickOn(cell, from, to, 1ULL << std::to_underlying(RE::COL_LAYER::kAnimStatic), &body);
        if (!hit) return std::nullopt;
        if (FindBodyIdRef(np, body) == &ferry) return (*hit - start).Length() / (to - start).Length();
        from = *hit + way;
    }
    return std::nullopt;
}

bool PlayerDrives(const RE::TESObjectREFR& ref)
{
    const auto driven = drive && !drive->standing ? drive->handle.get() : nullptr;
    return driven && driven.get() == &ref;
}

// The first thing solid from `from` to `to` that is neither the ferry itself, anything aboard it, nor an actor.
std::optional<Vec3> PickRoundFerry(RE::TESObjectCELL& cell, Vec3 from, Vec3 to, const RE::TESObjectREFR& ferry)
{
    constexpr int kMostPassed = 24;
    constexpr auto kSmall = 1ULL << std::to_underlying(RE::COL_LAYER::kClutter) | 1ULL << std::to_underlying(RE::COL_LAYER::kDebrisLarge) |
                            1ULL << std::to_underlying(RE::COL_LAYER::kClutterLarge);
    auto* world = cell.GetbhkWorld();
    auto* np = world ? world->m_worldNP.get() : nullptr;
    const Vec3 way = Unit(to - from);
    for (int i = 0; np && i < kMostPassed && Dot(to - from, way) > 0.0F; ++i) {
        std::uint32_t body = 0;
        const auto hit = PickOn(cell, from, to, kWreckLayers & ~kSmall, &body);
        if (!hit) return std::nullopt;
        const auto* ref = FindBodyIdRef(np, body);
        const auto* load = ref ? CargoOf(*ref) : nullptr;
        const auto* mooring = ref ? MooringOf(*ref) : nullptr;
        if (ref != &ferry && !(load && load->ferry == ferry.GetFormID()) && !(mooring && mooring->ship == ferry.GetFormID()) && !(ref && PlayerDrives(*ref))) return hit;
        from = *hit + way;
    }
    return std::nullopt;
}

// ferry::Trouble for the hull standing at `at`, by picks down round it and, for what is taller than they start (a bridge's pier),
// along its edges over the water.
float TroubleAt(RE::TESObjectREFR& ref, const Boat& boat, const Frame3D& at, int way)
{
    constexpr float kOverWater = 40.0F, kHit = 100.0F;
    const float top = std::max(700.0F, boat.ferry->deckMax.z + 100.0F);
    auto* cell = ref.GetParentCell();
    float sum = ferry::Trouble(ferry::HullPoints(boat, way), [&](float x, float y) -> std::optional<float> {
        const auto hit = PickRoundFerry(*cell, at.ToWorld({x, y, top}), at.ToWorld({x, y, 0}), ref);
        return hit ? std::optional(hit->z - at.at.z) : std::nullopt;
    });
    const float z = boat.draft + kOverWater, x = boat.halfBeam, y = boat.halfLength;
    for (const auto& [from, to] : std::array<std::pair<Vec3, Vec3>, 4>{{{{-x, -y, z}, {-x, y, z}}, {{x, -y, z}, {x, y, z}}, {{-x, y, z}, {x, y, z}}, {{-x, -y, z}, {x, -y, z}}}})
        if (PickRoundFerry(*cell, at.ToWorld(from), at.ToWorld(to), ref)) sum += kHit;
    return sum;
}

void PoseRamp(Ferrying::Ramp& ramp, const FerryRamp& config)
{
    if (!ramp.node) return;
    ramp.node->local.rotate = ToNi(Compose(RotateX((config.hinge.y > 0 ? 1.0F : -1.0F) * ramp.deg * kDegToRad), FromNi(ramp.hinge.rotate)));
    UpdateNode(ramp.node.get());
}

// The angle ramp `i` would rest at on what lies under it.
std::optional<float> RampFit(RE::TESObjectREFR& ref, const Boat& boat, std::size_t i)
{
    auto* cell = ref.GetParentCell();
    if (!cell || !cell->GetbhkWorld()) return std::nullopt;
    const auto& config = *boat.ferry;
    const auto frame = FrameOfRef(ref);
    const auto& hinge = config.ramps[i].hinge;
    const float end = hinge.y > 0 ? 1.0F : -1.0F, reach = 0.5F * config.rampLength;
    std::array<std::array<std::optional<float>, 3>, 3> heights;
    for (std::size_t row = 0; row < heights.size(); ++row)
        for (std::size_t column = 0; column < heights[row].size(); ++column) {
            const Vec3 at = frame.ToWorld(hinge + Vec3{ferry::kRampAcross[column] * config.rampHalfWidth, end * ferry::kRampAlong[row] * config.rampLength, 0});
            if (const auto hit = PickRoundFerry(*cell, at + kUp * reach, at - kUp * reach, ref)) heights[row][column] = hit->z - at.z;
        }
    return ferry::RampRest(config.rampLength, hinge.z - boat.draft, heights);
}

std::vector<RE::TESObjectREFR*> VehiclesRound(const RE::TESObjectREFR& ref)
{
    const float reach = ferry::Reach(*ConfigOf(&ref)->boat);
    std::vector<RE::TESObjectREFR*> out;
    if (auto* tes = RE::TES::GetSingleton())
        tes->ForEachReferenceInRange(ref.data.location, reach, [&](RE::TESObjectREFR* one) {
            if (one && one != &ref && one->Get3D() && !one->IsDeleted() && !one->IsDisabled())
                if (const auto* config = ConfigOf(one); config && ferry::Carries(*config)) out.push_back(one);
            return RE::BSContainer::ForEachResult::kContinue;
        });
    return out;
}

// `vehicle` as it stands on the ferry: where, and how turned.
std::pair<Vec3, Basis> OnFerry(const Frame3D& ferry, const RE::TESObjectREFR& vehicle)
{
    const auto frame = FrameOfRef(vehicle);
    return {ferry.ToLocal(frame.at), Compose(Transposed(ferry.axes), frame.axes)};
}

bool OnRamps(const Ferrying& f, const Ferry& config, const Frame3D& frame, const RE::TESObjectREFR& vehicle)
{
    const auto [at, turn] = OnFerry(frame, vehicle);
    const Box box = BoundsOf(*vehicle.GetObjectReference());
    for (std::size_t i = 0; i < f.ramps.size(); ++i)
        if (f.ramps[i].down && ferry::OnRamp(config, config.ramps[i], box, at, turn)) return true;
    return false;
}

// False where a vehicle stands on a ramp.
bool RaiseRamps(Ferrying& f, RE::TESObjectREFR& ref, const Ferry& config)
{
    const auto frame = FrameOfRef(ref);
    if (std::ranges::any_of(VehiclesRound(ref), [&](const RE::TESObjectREFR* one) { return OnRamps(f, config, frame, *one); })) {
        if (!std::exchange(f.toldBlocked, true)) Notify(i18n::Text("A vehicle is on the ramp.").c_str());
        return false;
    }
    for (auto& ramp : f.ramps) ramp.down = false;
    return true;
}

// The ramp key and the vehicle menu's entry: lowered ramps go up, else both come down, each onto what is under it.
void ToggleRamp(RE::TESObjectREFR& ref)
{
    const auto* config = FerryConfig(ref);
    if (!config || config->ramps.empty() || Destroyed(ref) || !ref.Get3D()) return;
    auto& f = FerryOf(ref);
    f.toldBlocked = false;
    if (f.ramps[0].down || f.ramps[1].down) return void(RaiseRamps(f, ref, *config));
    if (std::abs(f.motion.speed) > ferry::kRest) return Notify(i18n::Text("Stop to lower the ramps.").c_str());
    for (std::size_t i = 0; i < f.ramps.size(); ++i) {
        const auto rest = RampFit(ref, *ConfigOf(&ref)->boat, i);
        if (!rest) continue;
        f.ramps[i].rest = *rest;
        f.ramps[i].down = true;
        spdlog::info("vehicles: {:08X} lowers ramp {} to {:.1f} degrees", f.ferry, i, *rest);
    }
    if (!f.ramps[0].down && !f.ramps[1].down) return Notify(i18n::Text("There is no room to lower the ramps here.").c_str());
    f.motion = {};
}

void FerryLoop(Ferrying& f, const RE::TESObjectREFR& ref, const char* name, bool on, RE::NiAVObject* at, float pitch, int attenuation)
{
    const auto& assets = AssetsOf(*ConfigOf(&ref));
    const auto forms = assets.sounds.find(name);
    if (forms == assets.sounds.end()) return;
    const bool ridden = Driven(ref);
    auto loop = f.loops.find(name);
    if (!on) {
        if (loop == f.loops.end()) return;
        loop->second.Stop();
        f.loops.erase(loop);
        StartSound(forms->second.stop, at, ridden);
        return;
    }
    RehearLoops(f.loops, f.loopsRidden, ridden, assets, at);
    if (loop == f.loops.end()) loop = f.loops.emplace(name, StartSound(forms->second.start, at, ridden)).first;
    loop->second.SetFrequency(pitch);
    loop->second.SetStaticAttenuation(static_cast<std::uint16_t>(std::min(attenuation, 0xFFFF)));
}

// The engine's starter, and its smoke: a culled add-on node emits nothing, and what it has emitted drifts on.
void RunEngine(Ferrying& f, const RE::TESObjectREFR& ref, bool running, float delta)
{
    for (const auto& [emitter, size] : f.smoke) StackSmoke(*emitter, size, f.motor, running);
    if (!running) {
        if (f.starting) f.starting->first.Stop();
        f.starting.reset();
    } else if (f.starting) f.starting->second += delta;
    else if (const auto& sounds = AssetsOf(*ConfigOf(&ref)).sounds; sounds.contains("engine_start"))
        f.starting.emplace(StartSound(sounds.at("engine_start").start, ref.Get3D(), Driven(ref)), 0.0F);
}

void QuietFerry(Ferrying& f, const RE::TESObjectREFR& ref)
{
    RunEngine(f, ref, false, 0.0F);
    for (const char* name : {"motor", "idle", "water_idle", "water", "lift"}) FerryLoop(f, ref, name, false, ref.Get3D(), 1.0F, 0);
}

void FerrySounds(Ferrying& f, const RE::TESObjectREFR& ref, const Config& config, float throttle, bool running, float delta)
{
    auto* root = ref.Get3D();
    f.motor = Approach(f.motor, std::abs(throttle), delta / plane::kSpoolSeconds);
    const auto pitchOf = [&](const char* name, float share) {
        const auto sound = config.sounds.find(name);
        const auto range = sound != config.sounds.end() ? sound->second.pitch.value_or(std::array{1.0F, 1.0F}) : std::array{1.0F, 1.0F};
        return range[0] + (range[1] - range[0]) * share;
    };
    RunEngine(f, ref, running, delta);
    const auto start = config.sounds.find("engine_start");
    const float since = f.starting ? f.starting->second - LoopsAfter(start->second.loopsAfter) : 0.0F;
    const auto gains = CrossGains(EngineCross(f.motor, 0.0F));
    for (std::size_t i = 0; const char* name : {"idle", "motor"})
        FerryLoop(f, ref, name, running && since >= 0.0F, root, pitchOf(name, f.motor), GainAttenuation(gains[i++] * (f.starting ? LoopsFadeIn(since) : 1.0F)));
    const float share = WaterShare(f.motion.speed * 3.6F, *config.boat);
    for (const char* name : {"water_idle", "water"}) {
        const auto sound = config.sounds.find(name);
        if (sound == config.sounds.end()) continue;
        const int loud = sound->second.throttleDb ? ThrottleAttenuation(*sound->second.throttleDb, share) : 0;
        FerryLoop(f, ref, name, running || f.motion.speed != 0, root, pitchOf(name, share), GainAttenuation(UnderWayWaterGain(share) * WaterGainHere(root, config)) + loud);
    }
}

// The foam, spray and displaced water of a boat (InWater) round a hull either end of which may be its bow.
void FerryWake(Ferrying& f, RE::TESObjectREFR& ref, const Config& config, const Frame3D& frame, float water, float delta)
{
    const auto& boat = *config.boat;
    const float kmh = std::abs(f.motion.speed) * 3.6F;
    const Basis ahead = f.motion.speed < 0 ? Compose(frame.axes, RotateZ(kPi)) : frame.axes;
    marks::LayFoam(ref.GetFormID(), ref.GetParentCell(), wake::Heads(boat, ahead, frame.at, water, kmh));
    f.sprayIn = std::max(0.0F, f.sprayIn - delta);
    if (const float interval = wake::SprayInterval(kmh); boat.spray && interval > 0.0F && f.sprayIn <= 0.0F) {
        static REL::Relocation<void (*)(float, const RE::NiPoint3&)> splash{ids::PlaySplashEffects};
        const Vec3 stem = frame.at + ahead.Apply({0, boat.halfLength, 0});
        splash(wake::SpraySize(config.physics.mass, kmh, boat.topSpeedKmh), RE::NiPoint3{stem.x, stem.y, water});
        f.sprayIn = interval;
    }
    DisplaceWater(f.wakeLast, Box{{-boat.halfBeam, -boat.halfLength, 0}, {boat.halfBeam, boat.halfLength, 0}}, frame.axes, frame.at, water, kmh);
}

// One frame of its way, from and to `frame`. `walked`: no one is at its helm, so its body leads and the drawn ferry follows
// (HullPose), as under an airship's walkers.
void MoveFerry(Ferrying& f, RE::TESObjectREFR& ref, RE::NiAVObject& root, const Config& config, ferry::Controls controls, Frame3D& frame, float delta, bool walked)
{
    const auto& boat = *config.boat;
    auto* cell = ref.GetParentCell();
    const auto* base = ref.GetObjectReference();
    if (!cell || !cell->GetbhkWorld() || !base) return;
    controls.held = controls.held || std::ranges::any_of(f.ramps, [](const auto& ramp) { return ramp.down || ramp.deg < ferry::kRampUp - 5.0F; });
    const float heading = Heading(frame.axes.c1);
    const auto look = ferry::LookAhead(f.motion, controls, boat);
    const auto clear = [&](float along, float turn) {
        if (along == 0 && turn == 0) return true;
        const Vec3 bow{std::sin(heading), std::cos(heading), 0};
        const int way = turn != 0 ? 0 : along > 0 ? 1 : -1;
        if (along != 0 && !HasCellAt(ref, frame.at + bow * (along + std::copysign(boat.halfLength, along)))) return false;
        const float next = TroubleAt(ref, boat, {RotateZ(-(heading + turn)), frame.at + bow * along}, way);
        return next <= 0.0F || next <= TroubleAt(ref, boat, frame, way);
    };
    const bool both = clear(look.ahead, look.turn);
    const bool ahead = both || clear(look.ahead, 0.0F), turn = both || (look.turn != 0 && clear(0.0F, look.turn) && !(ahead && look.ahead != 0));
    const bool moved = f.motion.speed != 0 || f.motion.yaw != 0;
    f.motion = ferry::Step(f.motion, controls, boat, ahead, turn, delta);
    const bool moves = f.motion.speed != 0 || f.motion.yaw != 0;
    f.still = moves ? 0.0F : f.still + delta;
    if (walked && !moves) {
        if (moved) PushHull(ref, {}, 0.0F);
        return;
    }
    const auto water = WaterSurface(*cell, frame.at, WaterAbove(&config, BoundsOf(*base)));
    constexpr float kRise = 1.0F;  // m/s
    const float climb = water ? std::clamp((*water - boat.draft - frame.at.z) * kGameToHavok / std::max(delta, 1e-3F), -kRise, kRise) : 0.0F;
    const float turned = walked ? heading : heading + f.motion.yaw * delta;
    const Vec3 velocity = Vec3{std::sin(turned), std::cos(turned), 0} * f.motion.speed + kUp * climb;
    if (!walked) frame.at = frame.at + velocity * (kHavokToGame * delta);
    frame.axes = RotateZ(-turned);
    PlaceAirship(f.grid, ref, root, frame.at, turned);
    if (walked) PushHull(ref, velocity, f.motion.yaw);
    if (water) FerryWake(f, ref, config, frame, *water, delta);
}

// The ramps on their way up or down.
void MoveRamps(Ferrying& f, RE::TESObjectREFR& ref, const Ferry& config, float delta)
{
    auto* root = ref.Get3D();
    const bool fresh = f.root.get() != root;
    if (fresh) {
        f.root.reset(root);
        f.helm = {};
        if (auto* steering = root->GetObjectByName(RE::BSFixedString(ConfigOf(&ref)->rider.steeringNode))) {
            f.helm.steering.reset(steering);
            f.helm.steeringRest = steering->local;
            f.helm.steeringCentre = FromNi(root->world.rotate).ApplyInverse(ToVec(steering->world.translate) - ToVec(root->world.translate));
        }
        f.smoke.clear();
        auto* smoke = root->GetObjectByName(RE::BSFixedString(ConfigOf(&ref)->boat->smoke));
        if (auto* node = smoke ? smoke->IsNode() : nullptr)
            for (const auto& emitter : node->children)
                if (emitter) f.smoke.emplace_back(emitter.get(), emitter->local.scale);
        for (std::size_t i = 0; i < config.ramps.size(); ++i) {
            f.ramps[i].node.reset(root->GetObjectByName(RE::BSFixedString(config.ramps[i].node)));
            if (f.ramps[i].node) f.ramps[i].hinge = f.ramps[i].node->local;
            else spdlog::warn("vehicles: {:08X} has no ramp node {}", f.ferry, config.ramps[i].node);
            if (f.ramps[i].down) f.ramps[i].deg = f.ramps[i].rest;
        }
    }
    bool moving = false;
    for (std::size_t i = 0; i < config.ramps.size(); ++i) {
        auto& ramp = f.ramps[i];
        const float last = std::exchange(ramp.deg, Approach(ramp.deg, ramp.down ? ramp.rest : ferry::kRampUp, ferry::kRampDegPerS * delta));
        moving = moving || ramp.deg != last;
        if (fresh || ramp.deg != last || f.still < kSettled) PoseRamp(ramp, config.ramps[i]);
    }
    if (moving) f.still = 0.0F;
    FerryLoop(f, ref, "lift", moving, f.ramps[0].node.get(), 1.0F, 0);
}

// At the helm (Driving): W / S, A / D, the ramp key; a key held for way raises a lowered ramp first.
void SailFerry(Drive& d, RE::TESObjectREFR& ref, RE::NiAVObject& root, Basis& chassis, Vec3& origin, float& speedKmh, float delta)
{
    const auto& config = *d.config;
    auto& f = FerryOf(ref);
    if (d.unstuck.Step(delta, kUnstuckHoldSeconds) && d.unstuckCooldown <= 0.0F) {
        d.unstuckCooldown = kUnstuckCooldownSeconds;
        if (const auto place = FindOpenWater(ref, *config.boat, origin, Heading(chassis.c1))) {
            MoveParked(ref, config, place->origin, RefAngles(place->axes));
            chassis = place->axes;
            origin = place->origin;
            d.placed = false;
        } else Notify(i18n::Text("No open water nearby to move the boat to.").c_str());
    }
    d.helm = f.root.get() == &root ? std::optional(f.helm) : std::nullopt;
    auto controls = boat::ControlsOf(Analog(d.keys));
    StepSteer(d.steer, d.steerRate, controls.rudder, config.physics.steerSeconds, delta);
    const float load = std::max(std::abs(controls.throttle), std::abs(f.motion.speed) / ferry::TopSpeed(*config.boat));
    d.powered = !d.engineOff && (!config.fuel || fuel::Burn(ref, config.fuelRate, load, delta, config, &d.refuelDelay) > 0.0F);
    if (!d.powered) SetHeadlights(d, false, &root);
    if (controls.throttle != 0 && (f.ramps[0].down || f.ramps[1].down)) RaiseRamps(f, ref, *config.boat->ferry);
    else if (controls.throttle == 0) f.toldBlocked = false;
    Frame3D frame{chassis, origin};
    MoveFerry(f, ref, root, config, {controls.throttle, d.steer, d.powered, f.npcAboard}, frame, delta, false);
    chassis = frame.axes;
    origin = frame.at;
    FerrySounds(f, ref, config, load, d.powered, delta);
    d.throttle = load;
    d.wet = true;
    speedKmh = std::abs(f.motion.speed) * 3.6F;
}

// A vehicle nobody drives set at `at`, its 3D, its cell (`grid` is the last one) and its headlight with it.
void SetCarried(RE::TESObjectREFR& vehicle, Vec3 at, const Basis& axes, std::array<int, 2>& grid)
{
    auto* root = vehicle.Get3D();
    // A wreck's body is a static, which follows no node.
    if (root && Destroyed(vehicle)) return SetWreck(vehicle, at, axes);
    if (root) {
        root->local.translate = ToNi(at);
        root->local.rotate = ToNi(axes);
        UpdateNode(root);
    }
    vehicle.SetLocationOnReference(ToNi(at));
    vehicle.SetAngleOnReference(ToNi(RefAngles(axes)));
    if (const auto* cell = vehicle.GetParentCell(); cell && cell->IsExterior())
        if (const auto next = ExteriorCell(at); next != std::exchange(grid, next)) UpdateParentCell(&vehicle);
    if (const auto* config = ConfigOf(&vehicle)) MoveHeadlight(vehicle, *config, AssetsOf(*config), axes, at);
}

// `c` where it stands on its ferry, its 3D and its trailer's bodies after the reference; in another cell or worldspace, or not
// loaded, it is moved there as a docked aircraft is (StepMooring).
void SetCargo(Cargo& c, RE::TESObjectREFR& vehicle, const RE::TESObjectREFR& ferry, const Frame3D& frame, bool moving)
{
    const auto* cell = ferry.GetParentCell();
    auto* world = cell && !cell->IsInterior() ? cell->worldSpace : nullptr;
    if (!world) return;
    const Vec3 at = frame.ToWorld(c.at);
    const Basis axes = Compose(frame.axes, c.turn);
    const auto angles = ToNi(RefAngles(axes));
    const auto* held = vehicle.GetParentCell();
    if (!held || held->IsInterior() || held->worldSpace != world) {
        vehicle.SetAngleOnReference(angles);
        return MoveTo(vehicle, *world, at, angles);
    }
    const bool off = (ToVec(vehicle.data.location) - at).Length() > 0.05F;
    if (!moving && !off) return;
    if (off || !Destroyed(vehicle)) SetCarried(vehicle, at, axes, c.grid);
}

// The ferry is gone: everything aboard, docked on its deck too, goes to the nearest dry land that is clear, so nothing is lost with it.
void PutAshore(std::uint32_t ferry)
{
    constexpr float kShoreReach = 8000.0F;
    std::vector<std::uint32_t> aboard;
    for (const auto& c : cargo)
        if (c.ferry == ferry) aboard.push_back(c.vehicle);
    std::erase_if(cargo, [ferry](const Cargo& c) { return c.ferry == ferry; });
    std::erase_if(moorings, [&](Mooring& m) {
        if (m.ship != ferry) return false;
        PutPartsBack(m);
        aboard.push_back(m.vehicle);
        return true;
    });
    const auto* lost = RE::TESForm::GetFormByID<RE::TESObjectREFR>(ferry);
    const auto* lostConfig = lost ? ConfigOf(lost) : nullptr;
    const float deckReach = lostConfig && lostConfig->boat ? lostConfig->boat->halfLength + 300.0F : 1300.0F;
    std::size_t ashore = 0, adrift = 0;
    for (const auto id : aboard) {
        auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
        const auto* config = vehicle && !vehicle->IsDeleted() && !vehicle->IsDisabled() ? ConfigOf(vehicle) : nullptr;
        auto* cell = config ? vehicle->GetParentCell() : nullptr;
        if (!cell || !cell->GetbhkWorld()) continue;
        const Vec3 origin = ToVec(vehicle->data.location);
        const float heading = vehicle->data.angle.z;
        const Basis yaw = RotateZ(-heading);
        const Box box = BoundsOf(*vehicle->GetObjectReference());
        auto* np = cell->GetbhkWorld()->m_worldNP.get();
        // Parked vehicles count, so each finds a place of its own; the sinking ferry does not.
        const auto ground = [&](float x, float y, float top) -> std::optional<float> {
            Vec3 from = origin + yaw.Apply({x, y, 0}) + kUp * top;
            const Vec3 to = from - kUp * (top + kUnstuckDepth);
            for (int i = 0; i < 8; ++i) {
                std::uint32_t body = 0;
                const auto hit = PickOn(*cell, from, to, kWreckLayers, &body);
                if (!hit) return std::nullopt;
                const auto* ref = FindBodyIdRef(np, body);
                if (!ref || (ref != lost && ref != vehicle && !std::ranges::contains(aboard, ref->GetFormID()))) return hit->z - origin.z;
                // One set ashore already stands in the way; those still on the deck do not.
                if (ref != lost && ref != vehicle && (ToVec(ref->data.location) - ToVec(lost ? lost->data.location : vehicle->data.location)).Length() > deckReach) return hit->z - origin.z;
                from = *hit - kUp;
            }
            return std::nullopt;
        };
        const auto water = WaterSurface(*cell, origin, 1000.0F, kUnstuckDepth);
        const auto place = water ? ChooseDryLand(box, ground, *water - origin.z, kShoreReach) : std::nullopt;
        if (place) MoveParked(*vehicle, *config, origin + yaw.Apply(*place), {0, 0, heading});
        else if (!Destroyed(*vehicle)) Settle(id);
        ++(place ? ashore : adrift);
        if (PlayerDrives(*vehicle)) drive->placed = false;
        spdlog::info("vehicles: {} {:08X} {} as its ferry {:08X} is lost", config->editorId, id, place ? "is set ashore" : "finds no shore", ferry);
    }
    if (ashore) Notify(i18n::Format("The vehicles aboard were set ashore: {}.", ashore).c_str());
    if (adrift) Notify(i18n::Format("No shore near enough for {} of the vehicles aboard: look for them on the sea bed.", adrift).c_str());
}

// What stands on the deck now and is not aboard yet comes aboard, its trailer with it, and who drives there is seen.
void LookRound(Ferrying& f, const RE::TESObjectREFR& ref, const Ferry& config)
{
    const auto frame = FrameOfRef(ref);
    f.npcAboard = false;
    const auto add = [&](const RE::TESObjectREFR& one) {
        const auto [at, turn] = OnFerry(frame, one);
        cargo.push_back({f.ferry, one.GetFormID(), at, turn, ExteriorCell(ToVec(one.data.location))});
    };
    for (auto* one : VehiclesRound(ref)) {
        const bool npc = NpcDriven(*one);
        const bool on = ferry::OnDeck(config, OnFerry(frame, *one).first);
        if (npc) f.npcAboard = f.npcAboard || on || OnRamps(f, config, frame, *one);
        if (npc || !on || PlayerDrives(*one) || CargoOf(*one) || MooringOf(*one) || IsLifted(*one) || fallingWrecks.contains(one->GetFormID()) || FallingMech(one->GetFormID())) continue;
        add(*one);
        if (auto* trailer = ConfigOf(one)->trailer ? TrailerOf(*one) : nullptr; trailer && !CargoOf(*trailer)) add(*trailer);
        spdlog::info("vehicles: {} {:08X} is aboard {:08X}", ConfigOf(one)->editorId, one->GetFormID(), f.ferry);
    }
}

// One frame of a ferry and what it carries; true once it is gone. What is off its deck (reset, towed, driven away) is let go.
bool StepFerry(Ferrying& f, RE::PlayerCharacter& player, float delta)
{
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(f.ferry);
    // An unloaded temporary ferry may be out of the form table for now, what it carries with it.
    if (!ref) return false;
    const auto* config = ConfigOf(ref);
    if (garage::Reloading(*ref)) return false;
    if (!config || !config->boat || !config->boat->ferry || ref->IsDeleted() || ref->IsDisabled() || Destroyed(*ref)) {
        QuietFerry(f, *ref);
        PutAshore(f.ferry);
        return true;
    }
    const auto& ferry = *config->boat->ferry;
    auto* root = ref->Get3D();
    auto* cell = ref->GetParentCell();
    if (!root || !cell || cell->IsInterior() || !cell->GetbhkWorld() || !OverLoadedGround(*cell, ToVec(ref->data.location))) {
        f.motion = {};
        f.root.reset();
        f.helm = {};
        f.smoke.clear();
        for (auto& ramp : f.ramps) ramp.node.reset();
        QuietFerry(f, *ref);
    } else {
        Frame3D frame = FrameOfRef(*ref);
        const auto driven = drive && !drive->standing ? drive->handle.get() : nullptr;
        const bool helm = driven.get() == ref;
        const auto* load = driven ? CargoOf(*driven) : nullptr;
        const bool drivenAboard = !helm && driven && !MooringOf(*driven) && ((load && load->ferry == f.ferry) || ferry::OnDeck(ferry, OnFerry(frame, *driven).first) || OnRamps(f, ferry, frame, *driven));
        if (!helm) {
            // Getting on or off furniture the player is drawn to the spot in the world it had when they pressed (WaitingShip).
            const Vec3 stands = frame.ToLocal(ToVec(player.data.location));
            const bool waits = !drive && airship::WaitsFor(std::to_underlying(player.DoGetSitSleepState()), false) && std::abs(stands.x) < config->boat->halfBeam &&
                               std::abs(stands.y) < config->boat->halfLength;
            if (waits) PushHull(*ref, {}, 0.0F);
            else {
                const bool going = f.motion.speed != 0 || f.motion.yaw != 0;
                if (going) HullPose(*ref, {.speed = f.motion.speed, .yaw = f.motion.yaw}, frame.axes, frame.at);
                const float share = std::abs(f.motion.speed) / ferry::TopSpeed(*config->boat);
                const bool powered = !going || !config->fuel || fuel::Burn(*ref, config->fuelRate, share, delta, *config) > 0.0F;
                if (going || f.still < kSettled)
                    MoveFerry(f, *ref, *root, *config, {.powered = powered, .held = f.npcAboard || drivenAboard}, frame, delta, true);
                FerrySounds(f, *ref, *config, share, going && powered, delta);
                if (going) MoveHeadlight(*ref, *config, AssetsOf(*config), frame.axes, frame.at);
            }
        }
        MoveRamps(f, *ref, ferry, delta);
        if ((f.lookIn -= delta) <= 0.0F) {
            f.lookIn = kLookSeconds;
            LookRound(f, *ref, ferry);
        }
    }
    const auto frame = FrameOfRef(*ref);
    const bool lies = f.motion.speed == 0 && f.motion.yaw == 0, moving = f.still < kSettled;
    std::erase_if(cargo, [&](Cargo& c) {
        if (c.ferry != f.ferry) return false;
        auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(c.vehicle);
        if (!vehicle) return false;
        if (vehicle->IsDeleted() || vehicle->IsDisabled()) return !garage::Reloading(*vehicle);
        if (lies && (PlayerDrives(*vehicle) || NpcDriven(*vehicle))) {
            spdlog::info("vehicles: {:08X} is driven off its place aboard {:08X}", c.vehicle, f.ferry);
            return true;
        }
        SetCargo(c, *vehicle, *ref, frame, moving);
        return false;
    });
    // The trailer of one that has been driven off goes with it.
    std::erase_if(cargo, [&](const Cargo& c) {
        const auto driven = drive && !drive->standing ? drive->handle.get() : nullptr;
        const auto* trailer = driven && ConfigOf(driven.get()) && ConfigOf(driven.get())->trailer && !CargoOf(*driven) ? TrailerOf(*driven) : nullptr;
        return trailer && trailer->GetFormID() == c.vehicle;
    });
    return false;
}

void Ferries(RE::PlayerCharacter& player, float delta)
{
    std::erase_if(ferries, [&](Ferrying& f) { return StepFerry(f, player, delta); });
}

bool Laden(const RE::TESObjectREFR& ferry)
{
    const auto* config = ConfigOf(&ferry);
    if (config && config->trailer && config->trailer->carry) return std::ranges::contains(cargo, ferry.GetFormID(), &Cargo::ferry);
    return (FerryConfig(ferry) || (config && dock::HasDavits(*config))) &&
           (std::ranges::contains(cargo, ferry.GetFormID(), &Cargo::ferry) || std::ranges::contains(moorings, ferry.GetFormID(), &Mooring::ship));
}

bool ParkedOn(const RE::TESObjectREFR& ferry, const Box& box, const Spot& at, const RE::TESObjectREFR* self)
{
    return std::ranges::any_of(cargo, [&](const Cargo& c) {
        const auto* ref = c.ferry == ferry.GetFormID() ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(c.vehicle) : nullptr;
        return ref && ref != self && ref->GetObjectReference() &&
               FootprintsOverlap(box, at.at, at.heading, BoundsOf(*ref->GetObjectReference()), c.at, Heading(c.turn.c1), 1.0F);
    });
}

void Unload(const RE::TESObjectREFR& vehicle)
{
    std::erase_if(cargo, [id = vehicle.GetFormID()](const Cargo& c) { return c.vehicle == id; });
}

constexpr std::uint32_t kFerryRecord = 'FERY', kCargoRecord = 'DECK', kTruckRampRecord = 'TRMP';

void SaveFerries(const F4SE::SerializationInterface* serial)
{
    if (serial->OpenRecord(kFerryRecord, 1))
        for (const auto& f : ferries) {
            serial->WriteRecordData(f.ferry);
            for (const auto& ramp : f.ramps) serial->WriteRecordData(ramp.down ? ramp.rest : ferry::kRampUp);
        }
    if (!flatbeds.empty() && serial->OpenRecord(kTruckRampRecord, 1))
        for (const auto& [truck, bed] : flatbeds)
            if (bed.ramp.down) {
                serial->WriteRecordData(truck);
                serial->WriteRecordData(bed.ramp.rest);
            }
    if (serial->OpenRecord(kCargoRecord, 1))
        for (const auto& c : cargo) {
            const float heading = Heading(c.turn.c1);
            serial->WriteRecordData(c.ferry);
            serial->WriteRecordData(c.vehicle);
            for (const float value : {c.at.x, c.at.y, c.at.z, heading}) serial->WriteRecordData(value);
        }
}

bool LoadFerries(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kFerryRecord && type != kCargoRecord && type != kTruckRampRecord) return false;
    if (version != 1) return true;
    const auto form = [&]() -> std::optional<std::uint32_t> {
        std::uint32_t id = 0;
        return serial->ReadRecordData(id) == 4 ? serial->ResolveFormID(id) : std::nullopt;
    };
    const auto number = [&] {
        float value = 0;
        return serial->ReadRecordData(value) == 4 && std::isfinite(value) ? value : 0.0F;
    };
    if (type == kTruckRampRecord) {
        for (std::uint32_t read = 0; read + 8 <= length; read += 8) {
            const auto id = form();
            const float rest = number();
            if (!id || rest < ferry::kTruckRampDown || rest > ferry::kRampHighest) continue;
            auto& ramp = flatbeds[*id].ramp;
            ramp.down = true;
            ramp.deg = ramp.rest = rest;
        }
        return true;
    }
    if (type == kFerryRecord) {
        for (std::uint32_t read = 0; read + 12 <= length; read += 12) {
            const auto id = form();
            Ferrying f{.ferry = id.value_or(0)};
            for (auto& ramp : f.ramps) {
                const float rest = number();
                ramp.down = rest <= ferry::kRampHighest;
                if (ramp.down) ramp.deg = ramp.rest = std::max(rest, ferry::kRampDown);
            }
            if (id) ferries.push_back(std::move(f));
        }
        return true;
    }
    for (std::uint32_t read = 0; read + 24 <= length; read += 24) {
        const auto ferry = form(), vehicle = form();
        const float x = number(), y = number(), z = number(), heading = number();
        if (ferry && vehicle) cargo.push_back({*ferry, *vehicle, {x, y, z}, RotateZ(-heading)});
    }
    return true;
}

void RevertFerries()
{
    for (auto& f : ferries)
    {
        for (auto& [name, loop] : f.loops) loop.Stop();
        if (f.starting) f.starting->first.Stop();
    }
    ferries.clear();
    flatbeds.clear();
    cargo.clear();
}
