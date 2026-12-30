// --- NPC boats (NpcBoatRules.h) ---------------------------------------------------------------------------
// Included into NpcDrive.inl: what the boat's brain sees of the water round it, and its armed crew.

// Water deep enough for the boat at `at` (x, y), at the height it floats on now.
bool DeepFor(RE::TESObjectCELL& cell, const Boat& boat, Vec3 at, float surface)
{
    at.z = surface;
    if (!OverLoadedGround(cell, at)) return false;
    const auto water = WaterSurface(cell, at, 200.0F);
    if (!water || std::abs(*water - surface) > 50.0F) return false;
    return !gunfire::Pick(&cell, at, at - kUp * (boat.draft + 2.0F * boat::kKeelClearance), false);
}

// How far a boat of `box` at `origin`, turned to `heading`, can go along `way` (level), up to `reach`.
// shortcut: soundings kSounding apart, so a shoal or post between them shows only from nearer; closer ones if boats ground.
float BoatRoom(RE::TESObjectCELL& cell, const Boat& boat, const Box& box, Vec3 origin, float heading, Vec3 way, float surface, float reach)
{
    constexpr float kSounding = 300.0F;
    static const std::uint64_t layers = [] {
        std::uint64_t bits = 0;
        for (const auto layer : {RE::COL_LAYER::kStatic, RE::COL_LAYER::kAnimStatic, RE::COL_LAYER::kTrees, RE::COL_LAYER::kProps, RE::COL_LAYER::kClutterLarge,
                 RE::COL_LAYER::kTerrain, RE::COL_LAYER::kGround})
            bits |= 1ULL << std::to_underlying(layer);
        return bits;
    }();
    const Vec3 side{way.y, -way.x, 0};
    const Vec3 local = RotateZ(-heading).ApplyInverse(way);
    const float across = local.x > 0 ? box.max.x : box.min.x, along = local.y > 0 ? box.max.y : box.min.y;
    const float skin = std::min(std::abs(local.x) > 1e-3F ? across / local.x : reach, std::abs(local.y) > 1e-3F ? along / local.y : reach);
    const Vec3 middle{origin.x, origin.y, surface};
    float room = reach;
    for (const Vec3 line : {Vec3{0, 0, 40}, Vec3{0, 0, 300}, Vec3{-boat.halfBeam, 0, 40}, Vec3{boat.halfBeam, 0, 40}}) {
        const Vec3 base = middle + side * line.x + kUp * line.z, from = base + way * (skin + 20.0F);
        if (const auto hit = PickOn(cell, from, base + way * reach, layers)) room = std::min(room, (*hit - base).Length());
    }
    for (float out = kSounding; out <= room; out += kSounding)
        for (const float off : {-boat.halfBeam - npcboat::kBeside, boat.halfBeam + npcboat::kBeside})
            if (!DeepFor(cell, boat, middle + way * out + side * off, surface)) return std::max(0.0F, out - 0.5F * kSounding);
    return room;
}

// None: nothing gets it free and there is land in reach, so the crew goes ashore.
std::optional<npcdrive::Controls> SteerBoat(NpcDrive& n, RE::TESObjectCELL& cell, RE::TESObjectREFR& ref, const Basis& chassis, Vec3 origin, float alongKmh,
    std::optional<Vec3> target, bool sight, float delta)
{
    const auto& boat = *n.d.config->boat;
    const auto& box = BoundsOf(*ref.GetObjectReference());
    const float heading = Heading(chassis.c1);
    const auto water = WaterSurface(cell, origin, WaterAbove(n.d.config, box));
    const auto feel = [&](int i) { return water ? BoatRoom(cell, boat, box, origin, heading, npcboat::BearingWay(i), *water, npcboat::Feel(boat)) : 0.0F; };
    if (!n.rooms) {
        n.rooms.emplace();
        for (int i = 0; i < npcboat::kBearings; ++i) (*n.rooms)[i] = feel(i);
    }
    n.bearing = (n.bearing + 1) % npcboat::kBearings;
    (*n.rooms)[n.bearing] = feel(n.bearing);
    sight |= std::ranges::any_of(n.d.passengers, &Drive::Passenger::sees);
    // A deck gun reaches farther than what the rest shoot.
    sight |= target && std::ranges::any_of(n.d.gunners, [&](const Drive::Gunner& g) {
        const auto nodes = NodesOf(ref, n.d.config->gunners[g.index]);
        const Vec3 from = nodes ? ToVec(nodes.muzzle->world.translate) : Vec3{};
        return nodes && (*target - from).Length() < n.d.config->gunners[g.index].range && !gunfire::Pick(&cell, from, *target, false);
    });
    const auto to = target ? std::optional(npcdrive::Level(*target - origin)) : std::nullopt;
    const auto keys = npcboat::Step(n.helm, {Unit(npcdrive::Level(chassis.c1)), alongKmh, to, sight}, *n.rooms, boat, delta);
    if (npcboat::GivesUp(n.helm)) {
        constexpr Box kRider{{-30, -30, 0}, {30, 30, 180}};
        n.dryExit = DryLand(cell, kRider, origin, heading, water.value_or(origin.z), boat::kExitReach);
        if (n.dryExit) return std::nullopt;
        n.helm = {};
    }
    npcdrive::Controls controls;
    controls.steer = keys.steer;
    controls.throttle = keys.throttle;
    return controls;
}

// The first gun aboard nobody mans.
std::optional<std::size_t> FreeStation(const Drive& d, RE::TESObjectREFR& ref)
{
    for (std::size_t i = 0; i < d.config->gunners.size(); ++i)
        if (d.assets->doorGuns[i].form && !std::ranges::contains(d.gunners, i, &Drive::Gunner::index) && NodesOf(ref, d.config->gunners[i])) return i;
    return std::nullopt;
}

// A raider takes the next free deck gun, else a deck to walk, else the next seat of the boat or car that lets them shoot.
void JoinCrew(NpcDrive& n, RE::Actor& actor, std::size_t slot)
{
    auto& d = n.d;
    const auto ref = d.handle.get();
    if (!ref || mods::Pending(*ref)) return;
    if (const auto station = FreeStation(d, *ref)) {
        const auto i = *station;
        Drive::Gunner gunner{i, actor.GetHandle()};
        gunner.poseSlot = slot;
        gunner.idle = GunnerStance();
        actor.DrawWeaponMagicHands(false);
        RestrainRider(actor);
        gunner.savedGroup = SetRiderGroup(actor, n.group);
        spdlog::info("vehicles: {:08X} mans deck gun {} (pose slot {})", actor.GetFormID(), i, slot);
        d.gunners.push_back(std::move(gunner));
        return;
    }
    static const decltype(Boat::walks) none;
    const auto& walks = d.config->boat ? d.config->boat->walks : none;
    const auto on = [&](std::size_t path) { return std::ranges::count_if(d.passengers, [&](const auto& p) { return p.deck && p.deck->path == path; }); };
    const auto paths = std::views::iota(std::size_t{0}, walks.size());
    if (const auto path = std::ranges::min_element(paths, {}, on); path != paths.end() && on(*path) < static_cast<std::ptrdiff_t>(deckwalk::kPerPath)) {
        Drive::Passenger rider{actor.GetHandle()};
        // The second starts at the far end.
        rider.deck.emplace(deckwalk::Walker{.path = *path, .at = on(*path) ? deckwalk::LengthOf(walks[*path]) : 0.0F, .wait = 2.0F});
        rider.deck->to = rider.deck->at;
        rider.seat = deckwalk::AlongPath(walks[*path], rider.deck->at).at;
        rider.npcSlot = slot;
        actor.DrawWeaponMagicHands(false);
        RestrainRider(actor);
        rider.savedGroup = SetRiderGroup(actor, n.group);
        spdlog::info("vehicles: {:08X} walks deck {} (pose slot {})", actor.GetFormID(), *path, slot);
        d.passengers.push_back(std::move(rider));
        return;
    }
    const auto& seats = d.config->seats;
    for (std::size_t i = 1; i < seats.size(); ++i) {
        const auto& seat = seats[i];
        if (seat.stand || !seat.gun || std::ranges::contains(d.passengers, i, &Drive::Passenger::ride)) continue;
        Drive::Passenger rider{actor.GetHandle(), d.seat + (seat.offset - seats[0].offset) * kHavokToGame};
        rider.ride = i;
        rider.npcSlot = slot;
        rider.facingDeg = seat.facingDeg;
        rider.footrest = seat.footrest;
        rider.floor = seat.floor;
        rider.idle = fusionframework::forms::LookupForm<RE::TESIdleForm>(0x000990, "B21_Vehicles.esp");
        actor.DrawWeaponMagicHands(false);
        RestrainRider(actor);
        rider.savedGroup = SetRiderGroup(actor, n.group);
        spdlog::info("vehicles: {:08X} joins the crew in seat {} (pose slot {})", actor.GetFormID(), i, slot);
        d.passengers.push_back(std::move(rider));
        return;
    }
}

// The driver is dead or gone: the first of the crew left alive takes the wheel, under way.
bool TakeHelm(NpcDrive& n)
{
    auto& d = n.d;
    const auto leaves = [&] {
        if (const auto old = ActorOf(n.rider)) {
            SetRestrained(*old, false);
            SetRiderGroup(*old, n.savedRiderGroup);
            if (auto* controller = ControllerOf(*old)) controller->fakeSupport = false;
        }
        pose::Clear(n.slot);
    };
    for (auto next = d.passengers.begin(); next != d.passengers.end(); ++next) {
        const auto actor = ActorOf(next->actor);
        if (!actor || actor->IsDead(true) || !actor->Get3D()) continue;
        leaves();
        PutGunAway(*next, *actor);
        pose::Clear(next->PoseSlot());
        n.rider = next->actor;
        n.savedRiderGroup = next->savedGroup;
        d.passengers.erase(next);
        spdlog::info("vehicles: {:08X} takes the wheel of {}", actor->GetFormID(), d.config->editorId);
        return true;
    }
    for (auto next = d.gunners.begin(); next != d.gunners.end(); ++next) {
        const auto actor = ActorOf(next->actor);
        if (!actor || actor->IsDead(true) || !actor->Get3D()) continue;
        leaves();
        ReleaseGunner(*next, actor.get());
        RestrainRider(*actor);
        n.rider = next->actor;
        n.savedRiderGroup = SetRiderGroup(*actor, n.group);
        n.idleWait = 0;
        d.gunners.erase(next);
        spdlog::info("vehicles: {:08X} leaves a deck gun for the wheel of {}", actor->GetFormID(), d.config->editorId);
        return true;
    }
    return false;
}

// The raiders' boats, over again past the last.
const RE::TESFurniture* RaiderBoat(std::size_t which)
{
    return fusionframework::forms::LookupForm<RE::TESFurniture>(kGangBoats[which % kGangBoats.size()], "B21_Vehicles.esp");
}

bool IsRaiderBoat(const RE::TESBoundObject* base)
{
    for (std::size_t i = 0; i < kGangBoats.size(); ++i)
        if (base && base == RaiderBoat(i)) return true;
    return false;
}

// One try at a start for a raider boat: open water out of the player's sight, with a clear run to within gun range.
std::optional<Vec3> GangBoatPlace(RE::PlayerCharacter& player, const RE::TESFurniture& base, float& heading)
{
    auto* cell = player.GetParentCell();
    const auto* config = VehicleConfig(base);
    if (!cell || !cell->worldSpace || !config || !config->boat) return std::nullopt;
    const Vec3 here = ToVec(player.data.location);
    const Vec3 out = RotateZ(Roll() * 2.0F * kPi).Apply(kForward);
    Vec3 at = here + out * (gang::kStartNear + (gang::kStartFar - gang::kStartNear) * Roll());
    if (!OverLoadedGround(*cell, at) || InSettlement(cell->worldSpace->cellMap.find(ExteriorCellKey(at))->second->GetLocation())) return std::nullopt;
    const auto water = WaterSurface(*cell, at, gang::kMostClimb, gang::kMostClimb);
    if (!water) return std::nullopt;
    const Box box = BoundsOf(base);
    heading = Heading(out * -1.0F);
    const Basis yaw = RotateZ(-heading);
    at.z = *water - config->boat->draft;
    if (!std::ranges::all_of(FootprintSamples(box), [&](Vec3 p) { return DeepFor(*cell, *config->boat, at + yaw.Apply(p), *water); }) ||
        !BoxClear(*cell, box, {at, yaw})) return std::nullopt;
    const Vec3 eye = gunfire::CameraPoint(0.0F), view = gunfire::CameraPoint(1.0F) - eye, shown = at + kUp * (0.5F * box.max.z);
    if (!gang::OutOfView(view, shown - eye) && !gunfire::Pick(cell, eye, shown)) return std::nullopt;
    const float distance = npcdrive::Level(here - at).Length();
    if (!npcboat::ReachesFrom(at, here, BoatRoom(*cell, *config->boat, box, at, heading, out * -1.0F, *water, distance))) return std::nullopt;
    return at;
}

// Its crew starts by its seats, the driver first and all well inboard: TendGang puts them in their places once they are loaded.
void PlaceGangBoat(RE::PlayerCharacter& player, const RE::TESFurniture& base, Vec3 at, float heading)
{
    const auto* config = VehicleConfig(base);
    if (!config || config->seats.empty() || base.markersArray.empty()) return;
    const auto boat = PlaceGangRef(base.GetFormID() & 0xFFFFFF, player, at, heading);
    if (!boat) return;
    const Vec3 helm = ToVec(base.markersArray[0].position);
    const int count = gang::CrewOf(Roll(), config->boat ? config->boat->walks.size() : 0);
    for (int i = 0; i < count; ++i) {
        GangMember m;
        m.bike = boat;
        const auto& seats = config->seats;
        Vec3 seat = helm + (seats[std::min<std::size_t>(i, seats.size() - 1)].offset - seats[0].offset) * kHavokToGame;
        seat.x *= 0.3F;
        m.rider = PlaceGangRef(kGangRider, player, at + RotateZ(-heading).Apply(seat), heading);
        gangMembers.push_back(m);
    }
    spdlog::info("vehicles: raider boat {:08X} with a crew of {} at {:.0f} {:.0f} {:.0f}", boat, count, at.x, at.y, at.z);
}
