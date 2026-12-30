// --- Raider columns (ColumnRules.h) -------------------------------------------------------------------------
// Included into NpcDrive.inl: raiders in armored vehicles on a line another mod lays along a road (B21Vehicles_Api). Its
// functions come in on the main thread and take gangLock, as StepColumn does.

struct RaiderColumn {
    struct Vehicle {
        // 0: gone, or left behind (`lost`).
        std::uint32_t id = 0;
        // `last`: where it stops, as far behind the first as it started. `half` and `halfLength`: of its size.
        float right = 0, along = 0, last = 0, half = 0, halfLength = 0;
        bool lost = false;
        // The lost one it passes, and the lane it does that in, if there is one (LanePast).
        const Vehicle* passes = nullptr;
        std::optional<float> lane;
    };
    B21Vehicles_ColumnState state = B21Vehicles_ColumnNone;
    column::Line line;
    std::vector<Vehicle> vehicles;
    float kmh = 0, waited = 0;

    bool OnLine() const { return state == B21Vehicles_ColumnBoarding || state == B21Vehicles_ColumnDriving; }
};
RaiderColumn raiderColumn;
// The vehicles and raiders on the line, for the thread hits come in on.
std::vector<std::uint32_t> columnIds;
std::mutex columnIdsLock;

void HitColumn(std::uint32_t target)
{
    const std::scoped_lock guard(columnIdsLock);
    if (std::ranges::contains(columnIds, target)) columnRoused = true;
}

void EndColumn(B21Vehicles_ColumnState state)
{
    for (auto& n : npcDrives) n.onLine = false;
    // The caller still asks which of them were lost.
    raiderColumn = {.state = state, .vehicles = std::move(raiderColumn.vehicles)};
    const std::scoped_lock guard(columnIdsLock);
    columnIds.clear();
}

void TakeAwayColumnVehicle(RaiderColumn::Vehicle& v)
{
    std::erase_if(gangMembers, [&](GangMember& m) {
        if (m.bike != v.id) return false;
        auto* rider = GangRider(m);
        // A gunner shot on the way lies far behind, perhaps before the player: TendGang's, as any gang's dead.
        const bool dead = rider && rider->IsDead(true);
        RemoveMember(dead ? nullptr : rider, GangBike(m));
        m.bike = 0;
        return !dead;
    });
    v.id = 0;
}

// Its driver is dead or it is a wreck: it stays there with its dead, TendGang's as those of a beaten gang, and the living go,
// or one of them would take the wheel and hunt the player.
void LeaveBehind(RaiderColumn::Vehicle& v)
{
    {
        // What the player does to it later is no reason for the others to come back.
        const std::scoped_lock guard(columnIdsLock);
        std::erase_if(columnIds, [&](std::uint32_t id) {
            return id == v.id || std::ranges::any_of(gangMembers, [&](const GangMember& m) { return m.bike == v.id && m.rider == id; });
        });
    }
    for (auto& m : gangMembers) {
        auto* rider = m.bike == v.id ? GangRider(m) : nullptr;
        if (!rider || rider->IsDead(true)) continue;
        RemoveMember(rider, nullptr);
        m.rider = 0;
    }
    if (const auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(v.id)) {
        const auto lane = raiderColumn.line.At(v.along, 0);
        v.right = Dot(ToVec(ref->data.location) - lane.at, Vec3{lane.forward.y, -lane.forward.x, 0});
    }
    spdlog::info("vehicles: {:08X} lost its driver or is a wreck, left at {:.0f}, {:.0f} to the right", v.id, v.along, v.right);
    v.id = 0;
    v.lost = true;
}

// After loading a save of a column on the line. A vehicle without a living raider was lost before, and stays with its dead.
void RemoveColumnLeft()
{
    std::vector<std::uint32_t> ridden;
    for (const auto& m : gangMembers)
        if (const auto* rider = GangRider(m); rider && !rider->IsDead(true)) ridden.push_back(m.bike);
    std::erase_if(gangMembers, [&](const GangMember& m) {
        if (!std::ranges::contains(ridden, m.bike)) return false;
        RemoveMember(GangRider(m), GangBike(m));
        return true;
    });
}

void TakeAwayColumn()
{
    for (auto& v : raiderColumn.vehicles)
        if (v.id) TakeAwayColumnVehicle(v);
    EndColumn(B21Vehicles_ColumnNone);
}

const RE::TESFurniture* ColumnFurniture(std::uint32_t base)
{
    const auto* furniture = RE::TESForm::GetFormByID<RE::TESFurniture>(base);
    const auto* config = IsGangVehicle(furniture) ? VehicleConfig(*furniture) : nullptr;
    return config && npcdrive::Rideable(*config) ? furniture : nullptr;
}

std::size_t FreeNpcSlots()
{
    std::size_t count = 0;
    for (auto slot = FreeNpcSlot(); slot; slot = FreeNpcSlot(*slot + 1)) ++count;
    return count;
}

bool MayColumnCome(RE::PlayerCharacter& player, std::span<const std::uint32_t> bases)
{
    return raiderBikers && gangMembers.empty() && !raiderColumn.OnLine() && !bases.empty() && bases.size() <= FreeNpcSlots() &&
        std::ranges::all_of(bases, ColumnFurniture) && gang::MayRideIn(MomentOf(player));
}

bool CallColumn(const std::uint32_t* bases, std::uint32_t count)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !player->GetParentCell() || !bases) return false;
    const std::scoped_lock guard(gangLock);
    if (!MayColumnCome(*player, {bases, count})) return false;
    gangWait = std::max(gangWait, column::kCallHolds);
    return true;
}

// Deck, land or whatever else carries wheels at `at`, near enough to its height to be the road.
bool RoadUnder(RE::TESObjectCELL& cell, Vec3 at)
{
    return OverLoadedGround(cell, at) && gunfire::Pick(&cell, at + kUp * column::kRoadReach, at - kUp * column::kRoadReach, false, false, false);
}

// The lane in which `v` gets past `wreck`: nothing stands in it from where its nose comes up to the wreck until its tail is past.
std::optional<float> LanePast(RE::TESObjectCELL& cell, const column::Line& line, const RaiderColumn::Vehicle& v, const RaiderColumn::Vehicle& wreck)
{
    const float reach = 2.0F * v.halfLength + wreck.halfLength;
    return column::PassLane(v.right, v.half, [&](float right) {
        if (std::abs(right - wreck.right) < wreck.half) return false;
        Vec3 from = line.At(wreck.along - reach, right).at;
        for (float s = -reach; s < reach; s += column::kRoadStep) {
            const Vec3 to = line.At(wreck.along + std::min(s + column::kRoadStep, reach), right).at;
            if (!RoadUnder(cell, to) || ClearOfWalls(cell, from + kUp * kFeelHeight, to + kUp * kFeelHeight, true) < 1.0F) return false;
            from = to;
        }
        return true;
    });
}

std::optional<Vec3> ColumnPlace(RE::TESObjectCELL& cell, const RE::TESFurniture& furniture, const column::Line::Place& place)
{
    const Box box = BoundsOf(furniture);
    const auto& config = *VehicleConfig(furniture);
    const Basis yaw = RotateZ(-Heading(place.forward));
    if (!OverLoadedGround(cell, place.at)) return std::nullopt;
    const auto stands = PlaceOn(box, GroundUnder(&cell, place.at, yaw), {});
    if (!stands || std::abs(stands->origin.z) > column::kRoadReach) return std::nullopt;
    const Vec3 at = place.at + stands->origin;
    if (!BoxClear(cell, box, {at, Compose(yaw, stands->axes)}) ||
        Flooded(WaterSurface(cell, at, WaterAbove(&config, box)), at.z, FloodDepth(config, box.max.z))) return std::nullopt;
    return at;
}

void PaintRusty(RE::TESObjectREFR& vehicle, const Config& config)
{
    std::vector<std::size_t> rusty;
    for (std::size_t i = 0; i < config.paints.size(); ++i)
        if (config.paints[i].name.starts_with("Rusty")) rusty.push_back(i);
    if (!rusty.empty()) garage::SetPaint(vehicle, rusty[std::min(rusty.size() - 1, static_cast<std::size_t>(Roll() * static_cast<float>(rusty.size())))]);
}

// Plates that show from afar, in place of the parts PlaceGangRef rolled. The monowheel has none to take.
void ArmorColumnVehicle(RE::TESObjectREFR& vehicle, const Config& config, int level)
{
    const std::string_view kind = level < column::kHeavyFrom ? "b21_armor_medium_" : "b21_armor_heavy_";
    const auto choices = mods::Choices(mods::All(), "armor", config);
    if (const auto armor = std::ranges::find_if(choices, [&](const auto* mod) { return mod->id.starts_with(kind); }); armor != choices.end())
        mods::Set(vehicle, {(*armor)->id});
    if (config.key.local == kGangPickup) PaintRusty(vehicle, config);
}

bool SendColumn(const B21Vehicles_ColumnVehicle* vehicles, std::uint32_t count, const B21Vehicles_Point* points, std::uint32_t pointCount, float speed)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player ? player->GetParentCell() : nullptr;
    if (!cell || !vehicles || !count || !points) return false;
    const std::span asked(vehicles, count);
    std::vector<std::uint32_t> bases;
    for (const auto& v : asked) bases.push_back(v.base);
    RaiderColumn next{.state = B21Vehicles_ColumnBoarding, .kmh = speed / kHavokToGame * 3.6F};
    for (const auto& p : std::span(points, pointCount)) next.line.Add({p.x, p.y, p.z});
    const std::scoped_lock guard(gangLock);
    if (next.line.Length() <= 0 || !MayColumnCome(*player, bases)) return false;

    std::vector<Vec3> places;
    for (const auto& v : asked) {
        const auto at = ColumnPlace(*cell, *ColumnFurniture(v.base), next.line.At(v.along, v.right));
        if (!at) return false;
        places.push_back(*at);
    }
    const auto [last, first] = std::ranges::minmax(asked | std::views::transform(&B21Vehicles_ColumnVehicle::along));
    for (float along = last; along < std::min(first + column::kRoadAhead, next.line.Length()); along += column::kRoadStep)
        if (!RoadUnder(*cell, next.line.At(along, 0).at)) return false;

    const int level = player->GetLevel();
    std::size_t spare = FreeNpcSlots() - count;
    std::vector<std::uint32_t> ids;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& v = asked[i];
        const auto* furniture = ColumnFurniture(v.base);
        const auto& config = *VehicleConfig(*furniture);
        const float heading = Heading(next.line.At(v.along, v.right).forward);
        const auto id = PlaceGangRef(config.key.local, *player, places[i], heading);
        if (auto* vehicle = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id)) ArmorColumnVehicle(*vehicle, config, level);
        const Box box = BoundsOf(*furniture);
        next.vehicles.push_back({id, v.right, v.along, next.line.Length() - (first - v.along), 0.5F * (box.max.x - box.min.x), 0.5F * (box.max.y - box.min.y)});
        ids.push_back(id);
        // On the side towards the line: the other may be over a bridge's railing.
        const float side = v.right < 0 ? box.max.x + 50.0F : box.min.x - 50.0F;
        const auto gunners = std::min(column::GunnersIn(config), spare);
        spare -= gunners;
        for (std::size_t seat = 0; seat <= gunners; ++seat) {
            const Vec3 beside{side, -80.0F * static_cast<float>(seat), 0};
            gangMembers.push_back({.rider = PlaceGangRef(kGangRider, *player, places[i] + RotateZ(-heading).Apply(beside), heading), .bike = id});
            ids.push_back(gangMembers.back().rider);
        }
    }
    if (std::ranges::contains(ids, 0U)) {
        spdlog::warn("vehicles: incomplete raider column removed");
        RemoveGang();
        return false;
    }
    raiderColumn = std::move(next);
    gangWait = -1.0F;
    columnRoused = columnStuck = false;
    columnLost.clear();
    spdlog::info("vehicles: raider column of {} vehicles and {} raiders at {:.0f} {:.0f}, {:.0f} from the player", count, gangMembers.size(), places[0].x, places[0].y,
        (places[0] - ToVec(player->data.location)).Length());
    const std::scoped_lock idsGuard(columnIdsLock);
    columnIds = std::move(ids);
    return true;
}

B21Vehicles_ColumnState ColumnNow(float* along, std::uint32_t count)
{
    const std::scoped_lock guard(gangLock);
    const auto& c = raiderColumn;
    for (std::uint32_t i = 0; along && i < count; ++i) {
        const auto id = i < c.vehicles.size() && c.OnLine() ? c.vehicles[i].id : 0;
        const auto* ref = id ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(id) : nullptr;
        along[i] = i < c.vehicles.size() && c.vehicles[i].lost ? kB21VehiclesColumnLost
            : !id ? kB21VehiclesColumnGone
            : c.state == B21Vehicles_ColumnBoarding && !(ref && ref->Get3D()) ? kB21VehiclesColumnLoading : c.vehicles[i].along;
    }
    return c.state;
}

void DismissColumn()
{
    const std::scoped_lock guard(gangLock);
    if (raiderColumn.OnLine()) TakeAwayColumn();
}

// The haul goes into a raider's pockets: something in the trunk would make the vehicle the player's (GangBike). One who lives,
// if any, of the truck, if there is one, and rather its driver.
void GiveHaul(int level)
{
    RE::Actor* raider = nullptr;
    int best = -1;
    for (const auto& m : gangMembers) {
        auto* rider = GangRider(m);
        if (!rider) continue;
        const auto* bike = GangBike(m);
        const auto* config = bike ? ConfigOf(bike) : nullptr;
        const bool truck = config && config->key.local == kGangTruck;
        const bool drives = std::ranges::any_of(npcDrives, [handle = rider->GetHandle()](const NpcDrive& n) { return n.rider == handle; });
        const int rank = (rider->IsDead(true) ? 0 : 4) + (truck ? 2 : 0) + (drives ? 1 : 0);
        if (rank <= best) continue;
        best = rank;
        raider = rider;
    }
    if (!raider) return;
    const auto add = [&](std::uint32_t id, int count) {
        if (auto* item = fusionframework::forms::LookupForm<RE::TESBoundObject>(id, "Fallout4.esm"))
            raider->AddObjectToContainer(item, {}, count, nullptr, RE::ITEM_REMOVE_REASON::kNone);
    };
    const int tier = std::min(level / 20, 2);
    add(0x00000F, 300 + tier * 100);  // Caps
    add(0x023736, 3 + tier);          // Stimpaks
    add(0x075FE4, 1);                 // Fusion core
    add(0x0366C5, 2);                 // Jet
    add(0x03377D, 2);                 // Psycho
    add(0x033778, 1);                 // Buffout
}

// Each frame, before the drives' own (NpcFrame).
void StepColumn(RE::PlayerCharacter& player, float delta)
{
    const std::scoped_lock guard(gangLock);
    auto& c = raiderColumn;
    if (!c.OnLine()) return;
    auto& cell = *player.GetParentCell();
    const bool boarding = c.state == B21Vehicles_ColumnBoarding;
    // The mod that laid the line has no frame in the free camera. It still has to read where they are, in the first one after,
    // before any of them goes, or it draws them again where they were.
    const auto* camera = RE::PlayerCamera::GetSingleton();
    const bool unread = camera && camera->QCameraEquals(RE::CameraState::kFree);
    const auto driveOf = [](std::uint32_t id) {
        return std::ranges::find_if(npcDrives, [id](const NpcDrive& n) {
            const auto ref = n.d.handle.get();
            return ref && ref->GetFormID() == id;
        });
    };
    const auto driverless = std::exchange(columnLost, {});
    std::vector<RaiderColumn::Vehicle*> lost;
    bool seen = false;
    float nearest = std::numeric_limits<float>::max();
    const Vec3 eye = gunfire::CameraPoint(0.0F), view = gunfire::CameraPoint(1.0F) - eye;
    for (auto& v : c.vehicles) {
        if (!v.id) continue;
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(v.id);
        const auto n = driveOf(v.id);
        const auto rider = n != npcDrives.end() ? ActorOf(n->rider) : RE::NiPointer<RE::Actor>{};
        const bool loaded = ref && !ref->IsDisabled() && ref->Get3D() && (!rider || rider->Get3D());
        if (loaded) v.along = c.line.Along(ToVec(ref->data.location), v.along);
        const auto ahead = [&](float distance, float right) { return c.line.At(std::min(v.along + distance, v.last), right).at; };
        const bool leaves = !boarding && (!loaded || !RoadUnder(cell, ahead(column::kLookAhead, v.right)));
        if (leaves && !(loaded && unread)) {
            spdlog::info("vehicles: {:08X} leaves the loaded road at {:.0f} of {:.0f}", v.id, v.along, c.line.Length());
            TakeAwayColumnVehicle(v);
            continue;
        }
        const bool holds = boarding || leaves;
        // To hold, a point ahead but within kFollowArrive: the front wheels stay straight.
        Vec3 aim = ahead(holds ? 100.0F : column::kLookAhead, v.right);
        const RaiderColumn::Vehicle* wreck = nullptr;
        for (const auto& w : c.vehicles)
            if (!holds && w.lost && column::Passing(w.along - v.along, w.halfLength + v.halfLength) && (!wreck || w.along < wreck->along)) wreck = &w;
        if (wreck) {
            if (std::exchange(v.passes, wreck) != wreck) {
                v.lane = LanePast(cell, c.line, v, *wreck);
                spdlog::info("vehicles: {:08X} comes to the one lost at {:.0f}, {}", v.id, wreck->along,
                    v.lane ? std::format("passes {:.0f} to the right", *v.lane) : "no room to pass");
            }
            if (v.lane) aim = ahead(column::kPassLookAhead, *v.lane);
        }
        if (n != npcDrives.end()) {
            n->onLine = true;
            n->post = aim;
            n->lineKmh = c.kmh;
        }
        // A gunner may have the wheel by now. No drive at all: flooded, or raider encounters switched off.
        if (std::ranges::contains(driverless, v.id) || (!boarding && n == npcDrives.end())) lost.push_back(&v);
        if (!loaded) continue;
        const Vec3 shown = ToVec(ref->data.location) + kUp * 100.0F;
        nearest = std::min(nearest, (shown - ToVec(player.data.location)).Length());
        seen |= columnStuck && !gang::OutOfView(view, shown - eye) && !gunfire::Pick(&cell, eye, shown, false);
    }
    const auto empty = [&] { return std::ranges::all_of(c.vehicles, [](const auto& v) { return !v.id; }); };
    if (empty()) return EndColumn(B21Vehicles_ColumnNone);

    const auto next = column::NextFor(columnRoused.exchange(false), !lost.empty(), std::exchange(columnStuck, false),
        std::ranges::any_of(c.vehicles, &RaiderColumn::Vehicle::lost), seen, nearest, player.IsSneaking());
    if (next == column::Next::kFights) {
        spdlog::info("vehicles: raider column turns on the player from {:.0f} away{}", nearest, lost.empty() ? "" : ", a driver lost");
        if (boarding) GiveHaul(player.GetLevel());
        for (const auto& m : gangMembers)
            if (auto* rider = std::ranges::contains(lost, m.bike, &RaiderColumn::Vehicle::id) ? GangRider(m) : nullptr; rider && rider->Get3D() && !NpcRides(rider->GetHandle()))
                WakeRider(*rider, false);
        return EndColumn(B21Vehicles_ColumnFighting);
    }
    for (auto* v : lost) LeaveBehind(*v);
    if (empty()) return EndColumn(B21Vehicles_ColumnNone);
    if (next == column::Next::kLeaves && !unread) {
        spdlog::info("vehicles: raider column stuck {:.0f} from the player, removed", nearest);
        return TakeAwayColumn();
    }
    if (!boarding) return;
    const auto seated = [&](const GangMember& m) {
        auto* rider = GangRider(m);
        return !std::ranges::contains(c.vehicles, m.bike, &RaiderColumn::Vehicle::id) || (rider && NpcRides(rider->GetHandle()));
    };
    if (!std::ranges::all_of(gangMembers, seated)) {
        if ((c.waited += delta) < column::kBoardSeconds) return;
        spdlog::info("vehicles: raider column did not get seated, removed");
        return TakeAwayColumn();
    }
    c.state = B21Vehicles_ColumnDriving;
    GiveHaul(player.GetLevel());
    spdlog::info("vehicles: raider column sets off, {:.0f} from the player", nearest);
}
