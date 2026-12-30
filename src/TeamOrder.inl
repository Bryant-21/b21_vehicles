// A companion ordered into one vehicle (B21Vehicles_Api orderAboard; rules: NpcDriveRules.h). Included into NpcDrive.inl.

constexpr std::uint32_t kTeamOrderRecord = 'TORD';

std::optional<float> FloodWater(RE::TESObjectREFR& ref, const Config& config, const RE::TESFurniture& furniture);
bool IsTrain(std::uint32_t vehicle);

const char* NameOf(RE::Actor& actor)
{
    const char* name = actor.GetDisplayFullName();
    return name ? name : "";
}

bool Lost(RE::TESObjectREFR& ref) { return ref.IsDeleted() || ref.IsDisabled() || Destroyed(ref); }

// `lost`: they can never take it again, and do not look for another either.
void EndOrder(std::uint32_t member, bool lost)
{
    {
        const std::scoped_lock guard(teamOrdersLock);
        const auto order = teamOrders.find(member);
        if (order == teamOrders.end()) return;
        spdlog::info("vehicles: {:08X}'s order into {:08X} is over{}", member, order->second.vehicle, lost ? ", it is lost to them" : "");
        order->second.active = false;
        if (lost) teamOrders.erase(order);
    }
    if (!lost) return;
    static auto* drives = fusionframework::forms::LookupForm<RE::ActorValueInfo>(kTeamDrives, "B21_Teams.esp");
    if (auto* actor = RE::TESForm::GetFormByID<RE::Actor>(member); actor && drives) actor->SetActorValue(*drives, 0.0F);
}

bool MayOrder(std::uint32_t vehicle)
{
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(vehicle);
    return ref && !ref->IsDeleted() && !ref->IsDisabled() && ConfigOf(ref) && !IsTrain(vehicle) && !IsTraderTruck(*ref);
}

bool IsPerson(const RE::Actor& actor)
{
    static auto* person = fusionframework::forms::LookupForm<RE::BGSKeyword>(0x013794, "Fallout4.esm");
    return actor.race && actor.race->HasKeyword(person) && !RE::PowerArmor::ActorInPowerArmor(actor);
}

// Beside whoever drives it: a seat they fit on, or the back of a closed vehicle.
std::optional<std::size_t> FreeRide(const Drive& d, const RE::Actor& actor)
{
    if (d.passengers.size() + d.gunners.size() >= kMaxRiders) return std::nullopt;
    const auto full = [&](std::size_t i) { return std::ranges::contains(d.passengers, i, &Drive::Passenger::ride); };
    std::size_t taken = 0;
    while (full(taken + 1)) ++taken;
    return RideOf(*d.config, taken, IsPerson(actor), full, RE::PowerArmor::ActorInPowerArmor(actor));
}

NpcDrive* DriveOf(const RE::TESObjectREFR& ref)
{
    const auto found = std::ranges::find_if(npcDrives, [&](const NpcDrive& n) { return n.d.handle.get().get() == &ref; });
    return found == npcDrives.end() ? nullptr : &*found;
}

bool AtPlayersWheel(const RE::TESObjectREFR& ref) { return drive && drive->handle.get().get() == &ref; }

RE::NiPointer<RE::Actor> OrderedDriver(const RE::TESObjectREFR& ref)
{
    const auto* n = DriveOf(ref);
    return n && n->ordered ? ActorOf(n->rider) : nullptr;
}

npcdrive::OrderFacts FactsOf(RE::Actor& actor, RE::TESObjectREFR& ref)
{
    const auto& config = *ConfigOf(&ref);
    const auto* mates = DriveOf(ref);
    npcdrive::OrderFacts f;
    f.away = ref.IsDisabled() || ref.IsDeleted() || !Chassis(ref.Get3D()) || !SameSpace(actor.GetParentCell(), ref.GetParentCell()) ||
        MooringOf(ref) || IsLifted(ref) || CargoOf(ref) || (coasting && coasting->handle == ref.GetHandle());
    f.wreck = Destroyed(ref);
    f.theirs = !AtPlayersWheel(ref) && mates && !mates->follows;
    const auto* door = ref.GetLock();
    f.locked = door && (door->flags & std::to_underlying(RE::REFR_LOCK::Flags::kLocked));
    f.flooded = FloodWater(ref, config, *ref.GetObjectReference()->As<RE::TESFurniture>()).has_value();
    f.drivable = npcdrive::TeamDrivable(config);
    const auto* others = AtPlayersWheel(ref) ? &*drive : mates ? &mates->d : nullptr;
    f.seat = !others ? npcdrive::OrderSeat::kDriver : npcdrive::SeatFor(false, IsPerson(actor) && FreeStation(*others, ref), FreeRide(*others, actor).has_value());
    return f;
}

// Why they cannot go into it, said on the HUD; true: they can.
bool MayBoard(RE::Actor& actor, RE::TESObjectREFR& ref)
{
    auto facts = FactsOf(actor, ref);
    if (npcdrive::RefusalOf(facts) == npcdrive::OrderRefusal::kNone && facts.seat == npcdrive::OrderSeat::kDriver && ConfigOf(&ref)->fuel) {
        // As when the player gets in: it takes their fuel, and says so itself when they have none.
        fuel::Board(ref, *ConfigOf(&ref));
        const auto charge = fuel::Shown(ref);
        facts.dry = charge && *charge <= 0.0 && !GodMode();
    }
    const auto why = npcdrive::RefusalOf(facts);
    const std::string name = NameOf(actor);
    using enum npcdrive::OrderRefusal;
    switch (why) {
    case kNone: return true;
    case kAway: Notify(i18n::Format("{} can't get into that vehicle right now.", name).c_str()); break;
    case kWreck: Notify(i18n::Text("That vehicle is a wreck.").c_str()); break;
    case kTheirs: Notify(i18n::Text("Somebody else is using that vehicle.").c_str()); break;
    case kLocked: Notify(i18n::Text("That vehicle is locked.").c_str()); break;
    case kFlooded: Notify(i18n::Text("That vehicle is under water.").c_str()); break;
    case kKind: Notify(i18n::Format("{} can't drive this kind of vehicle.", name).c_str()); break;
    case kFull: Notify(i18n::Format("There is no free seat for {}.", name).c_str()); break;
    case kDry: break;
    }
    spdlog::info("vehicles: {:08X} cannot board {:08X} (reason {})", actor.GetFormID(), ref.GetFormID(), std::to_underlying(why));
    return false;
}

bool OrderAboard(std::uint32_t member, std::uint32_t vehicle)
{
    auto* actor = RE::TESForm::GetFormByID<RE::Actor>(member);
    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(vehicle);
    if (!actor || actor->IsDead(true) || !actor->Get3D() || !MayOrder(vehicle) || NpcRides(actor->GetHandle()) || (drive && Rides(*drive, actor->GetHandle())) ||
        !MayBoard(*actor, *ref)) return false;
    const std::scoped_lock guard(teamOrdersLock);
    teamOrders[member] = {.vehicle = vehicle, .active = true};
    teamOnFoot.erase(member);
    spdlog::info("vehicles: {:08X} ordered into {:08X}", member, vehicle);
    return true;
}

// The game's own walk to a place, as Command sends them. None ends it, unless the player is commanding them now.
void WalkTo(RE::Actor& actor, RE::TESObjectREFR* ref)
{
    auto* process = actor.currentProcess;
    auto* high = process ? process->high : nullptr;
    if (!high) return;
    if (ref) {
        if (high->doingCommand) return;
        static REL::Relocation<void (*)(RE::Actor*, RE::TESObjectREFR*, RE::COMMAND_TYPE)> walk{ids::ActorInitiateFavorPackage};
        walk(&actor, ref, RE::COMMAND_TYPE::kMove);
        high->doingCommand = true;
        return;
    }
    const auto* player = RE::PlayerCharacter::GetSingleton();
    if (!high->doingCommand || (player && player->actorDoingPlayerCommand == actor.GetHandle())) return;
    process->SetCommandType(RE::COMMAND_TYPE::kNone);
    high->doingCommand = false;
    using Evaluate = void (*)(RE::Actor*, bool, bool);
    static REL::Relocation<Evaluate> evaluate{ids::ActorEvaluatePackage};
    evaluate(&actor, false, false);
}

// Beside a companion's driver: at a gun, else on the seat FreeRide gives.
bool RideAlong(NpcDrive& n, RE::Actor& actor, RE::TESObjectREFR& ref, std::size_t slot)
{
    auto& d = n.d;
    if (IsPerson(actor) && FreeStation(d, ref)) {
        JoinCrew(n, actor, slot);
        return Rides(d, actor.GetHandle());
    }
    const auto ride = FreeRide(d, actor);
    if (!ride) return false;
    Drive::Passenger rider{actor.GetHandle(), d.seat, true};
    rider.ride = *ride;
    rider.npcSlot = slot;
    if (*ride != kInBack) {
        const auto& seat = d.config->seats[*ride];
        rider.seat = d.seat + (seat.offset - d.config->seats[0].offset) * kHavokToGame;
        rider.hidden = d.config->hideDriver && !seat.stand;
        rider.facingDeg = seat.facingDeg;
        if (!seat.stand && IsPerson(actor)) {
            rider.idle = DriverSit();
            if (seat.cargoFloor) rider.seat.z -= kSitHeight;
            rider.pillion = seat.feet.has_value();
            if (!rider.pillion) {
                rider.footrest = seat.footrest;
                rider.floor = seat.floor;
            }
        } else if (!seat.stand && !seat.cargoFloor) {
            rider.powerBench = RE::PowerArmor::ActorInPowerArmor(actor);
        }
    }
    actor.DrawWeaponMagicHands(false);
    RestrainRider(actor);
    rider.savedGroup = SetRiderGroup(actor, n.group);
    spdlog::info("vehicles: {:08X} rides along in {} (pose slot {})", actor.GetFormID(), *ride == kInBack ? "the back" : std::format("seat {}", *ride), slot);
    d.passengers.push_back(std::move(rider));
    return true;
}

void Board(RE::Actor& actor, RE::TESObjectREFR& ref, RE::PlayerCharacter& player)
{
    if (mods::Pending(ref)) return;
    if (!MayBoard(actor, ref)) return EndOrder(actor.GetFormID(), true);
    if (AtPlayersWheel(ref)) {
        BoardGunners(*drive, player);
        BoardPassengers(*drive, player, false);
        return;
    }
    const auto slot = FreeNpcSlot();
    if (!slot) return;
    if (auto* mates = DriveOf(ref)) {
        RideAlong(*mates, actor, ref, *slot);
        return;
    }
    if (auto n = BoardNpc(actor, ref, *slot)) {
        n->follows = n->ordered = true;
        npcDrives.push_back(std::move(*n));
    }
}

// A passenger or gunner of a companion's vehicle gets out; whoever drives stops first (NpcFrame).
void StepOut(RE::Actor& actor)
{
    const auto handle = actor.GetHandle();
    const auto n = std::ranges::find_if(npcDrives, [&](const NpcDrive& other) { return other.follows && Rides(other.d, handle); });
    if (n == npcDrives.end()) return;
    auto& d = n->d;
    for (auto& g : d.gunners)
        if (g.actor == handle) ReleaseGunner(g, &actor);
    for (auto& p : d.passengers)
        if (p.actor == handle) ReleasePassenger(p, actor);
    std::erase_if(d.gunners, [&](const Drive::Gunner& g) { return g.actor == handle; });
    std::erase_if(d.passengers, [&](const Drive::Passenger& p) { return p.actor == handle; });
    if (auto* controller = ControllerOf(actor)) controller->fakeSupport = false;
    const auto ref = d.handle.get();
    if (auto* root = ref ? ref->Get3D() : nullptr) {
        const auto place = ExitSpot(*ref, FromNi(root->world.rotate), ToVec(root->world.translate), d);
        if (place.way != ExitWay::kNone) actor.SetPosition(ToNi(place.spot), true);
    }
    WakeRider(actor, true);
}

// Every kGangScanSeconds: who is on the way walks on, boards or gives up, and an order the player has ended is over.
void ScanOrders(RE::PlayerCharacter& player)
{
    // The vehicle or its cell may still be loading.
    constexpr float kAwaySeconds = 5.0F;
    std::vector<std::pair<std::uint32_t, TeamOrder>> orders;
    {
        const std::scoped_lock guard(teamOrdersLock);
        for (const auto& [id, order] : teamOrders)
            if (order.active) orders.emplace_back(id, order);
    }
    for (auto& [id, order] : orders) {
        auto* actor = RE::TESForm::GetFormByID<RE::Actor>(id);
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(order.vehicle);
        if (!actor || actor->IsDead(true)) {
            EndOrder(id, true);
            continue;
        }
        const bool told = ToldToDrive(*actor);
        order.unheard = told ? 0.0F : order.unheard - kGangScanSeconds;
        if (!told && order.unheard <= 0) {
            EndOrder(id, false);
            WalkTo(*actor, nullptr);
            StepOut(*actor);
            continue;
        }
        const auto handle = actor->GetHandle();
        bool boards = false;
        if (!ref || Lost(*ref)) {
            // One at the wheel leaves by NpcFrame.
            if (std::ranges::contains(npcDrives, handle, &NpcDrive::rider)) continue;
            EndOrder(id, true);
            WalkTo(*actor, nullptr);
            continue;
        }
        const bool aboard = NpcRides(handle) || (drive && Rides(*drive, handle));
        auto* root = ref->Get3D();
        if (aboard) {
            order.away = 0;
            order.walk = {};
        } else if (!actor->Get3D() || !root || !SameSpace(actor->GetParentCell(), ref->GetParentCell()) || !SameSpace(player.GetParentCell(), ref->GetParentCell())) {
            if ((order.away += kGangScanSeconds) >= kAwaySeconds) {
                EndOrder(id, false);
                WalkTo(*actor, nullptr);
                continue;
            }
        } else if (told) {
            order.away = 0;
            const float away = npcdrive::FromHull(BoundsOf(*ref->GetObjectReference()),
                FromNi(root->world.rotate).ApplyInverse(ToVec(actor->data.location) - ToVec(root->world.translate)));
            const auto step = npcdrive::StepWalk(order.walk, away, actor->IsInCombat(), kGangScanSeconds);
            // With the player off already they do not walk after: they jump on, as those who follow do.
            boards = step == npcdrive::OrderStep::kBoard || ((LeaderRides(true) || AtPlayersWheel(*ref)) && away < kTeamBoardReach);
            if (!boards && step == npcdrive::OrderStep::kGiveUp) {
                Notify(i18n::Format("{} can't get to the vehicle.", NameOf(*actor)).c_str());
                EndOrder(id, true);
                WalkTo(*actor, nullptr);
                continue;
            }
            if (!boards) WalkTo(*actor, ref);
        }
        {
            const std::scoped_lock guard(teamOrdersLock);
            if (const auto kept = teamOrders.find(id); kept != teamOrders.end()) kept->second = order;
        }
        if (boards) {
            WalkTo(*actor, nullptr);
            Board(*actor, *ref, player);
        }
    }
}

void SaveOrders(const F4SE::SerializationInterface* serial)
{
    const std::scoped_lock guard(teamOrdersLock);
    if (teamOrders.empty() || !serial->OpenRecord(kTeamOrderRecord, 1)) return;
    for (const auto& [member, order] : teamOrders) {
        serial->WriteRecordData(member);
        serial->WriteRecordData(order.vehicle);
        serial->WriteRecordData(static_cast<std::uint32_t>(order.active));
    }
}

bool LoadOrders(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kTeamOrderRecord) return false;
    if (version != 1) return true;
    const std::scoped_lock guard(teamOrdersLock);
    std::array<std::uint32_t, 3> saved{};
    for (std::uint32_t i = 0; i < length / sizeof(saved) && serial->ReadRecordData(saved) == sizeof(saved); ++i) {
        const auto member = serial->ResolveFormID(saved[0]), vehicle = serial->ResolveFormID(saved[1]);
        if (member && vehicle) teamOrders[*member] = {.vehicle = *vehicle, .active = saved[2] != 0};
    }
    return true;
}

void RevertOrders()
{
    const std::scoped_lock guard(teamOrdersLock);
    teamOrders.clear();
}
